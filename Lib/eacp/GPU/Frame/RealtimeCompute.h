#pragma once

#include "PreparedCompute.h"

#include "../CpuCompute/Executor.h"
#include "../Device/Device.h"

#include <eacp/Core/Platform/ScopedAutoReleasePool.h>
#include <eacp/Core/Threads/RealtimeHandOff.h>

#include <atomic>
#include <concepts>
#include <cstddef>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>

namespace eacp::GPU
{
struct RealtimeComputeOptions
{
    // Threads per dispatch.
    int count = 0;

    // inputBytes and outputBytes are the caller's to set, and each must equal
    // the bytes its kernel member covers; parameterBytes is ignored.
    Threads::RealtimeHandOffOptions handOff;

    // Answers every due block that has no result by running the kernel on it on
    // the CPU inside process(), in place of handOff.onMiss. A kernel the CPU
    // cannot run is logged and leaves handOff.onMiss in force.
    bool cpuOnMiss = false;
};

// Owns every buffer a RealtimeCompute's kernel binds. Worker thread only.
class RealtimeComputeBuffers
{
public:
    explicit RealtimeComputeBuffers(Device& deviceToUse);

    // The reference stays valid as long as the RealtimeCompute does.
    Buffer& make(std::int64_t bytes);
    Buffer& make(const void* data, std::int64_t bytes);

    Device& device() const;

    // Null for a buffer that was not made here.
    Buffer* find(const Buffer* buffer);

private:
    Device* owner = nullptr;
    OwnedVector<Buffer> buffers;
};

// RealtimeCompute's half that does not depend on the kernel's type. Worker
// thread only; the buffers and the program must outlive it.
class RealtimeComputeDispatch
{
public:
    struct Members
    {
        const BufferRange* input = nullptr;
        const BufferRange* output = nullptr;
    };

    // A refusal logs its reason and leaves this invalid.
    RealtimeComputeDispatch(RealtimeComputeBuffers& buffers,
                            ComputeProgram& programToUse,
                            const RealtimeComputeOptions& options,
                            const Members& membersToUse);

    bool isValid() const;
    bool isPrepared() const;

    // Waits for the GPU. False when the block failed.
    bool run(const Threads::HandOffBlock& block);

private:
    const char* refusal(RealtimeComputeBuffers& buffers,
                        const RealtimeComputeOptions& options) const;
    void prepare();
    bool runPrepared(const Threads::HandOffBlock& block);
    bool runOrdinary(const Threads::HandOffBlock& block);

    Device* device = nullptr;
    ComputeProgram* program = nullptr;
    Members members;
    int count = 0;
    bool valid = false;

    Buffer* source = nullptr;
    std::optional<PreparedCompute> prepared;
    Span<std::uint8_t> preparedInput;
    Span<const std::uint8_t> preparedOutput;
};

// Runs a RealtimeCompute's kernel on the calling thread, on the block's own
// memory. The kernel must outlive it.
class RealtimeComputeCpuDispatch
{
public:
    // Binds the block's input and output; false when it cannot.
    using BindBlock =
        std::function<bool(CpuCompute::Bindings&, const Threads::HandOffBlock&)>;

    // hostBuffers binds the kernel's other buffers. A refusal logs its reason
    // and leaves this invalid.
    RealtimeComputeCpuDispatch(ComputeKernel& kernel,
                               const CpuCompute::Bindings& hostBuffers,
                               const RealtimeComputeOptions& options,
                               const BindBlock& bindBlockToUse);

    bool isValid() const;

    // Never allocates, locks or logs.
    void run(const Threads::HandOffBlock& block);

private:
    std::string refusal(const Threads::RealtimeHandOffOptions& options);

    CpuCompute::Executor executor;
    CpuCompute::Bindings bindings;
    BindBlock bindBlock;
    int count = 0;
    bool valid = false;
};

namespace detail
{
template <typename Element, typename Member, typename Byte>
bool bindHostElements(CpuCompute::Bindings& bindings,
                      const Member& member,
                      Span<Byte> bytes)
{
    using HostElement =
        std::conditional_t<std::is_const_v<Byte>, const Element, Element>;
    using Elements = std::span<HostElement>;

    if constexpr (requires(Elements elements) { bindings.set(member, elements); })
    {
        const auto size = static_cast<std::size_t>(bytes.size());

        if (size % sizeof(Element) != 0)
            return false;

        auto* first = reinterpret_cast<HostElement*>(bytes.data());
        return bindings.set(member, Elements {first, size / sizeof(Element)});
    }
    else
    {
        return false;
    }
}

template <typename Member, typename Byte>
bool bindHostBytes(CpuCompute::Bindings& bindings,
                   const Member& member,
                   Span<Byte> bytes)
{
    if (bytes.size() == 0)
        return false;

    if constexpr (std::derived_from<Member, StructBufferHandle>)
        return bindHostElements<std::byte>(bindings, member, bytes);
    else
        return bindHostElements<float>(bindings, member, bytes)
               || bindHostElements<std::uint32_t>(bindings, member, bytes)
               || bindHostElements<std::int32_t>(bindings, member, bytes)
               || bindHostElements<std::uint16_t>(bindings, member, bytes);
}
} // namespace detail

// Names one buffer member of a kernel, as in &MyKernel::input, or none.
template <typename Kernel>
class RealtimeComputeMember
{
public:
    RealtimeComputeMember() = default;

    template <typename Owner, typename Member>
        requires std::derived_from<Kernel, Owner> && BufferMember<Uniform<Member>>
    RealtimeComputeMember(Uniform<Member> Owner::* member)
        : rangeOf([member](const Kernel& kernel) { return &(kernel.*member).value; })
        , bindRead(
              [member](CpuCompute::Bindings& bindings,
                       const Kernel& kernel,
                       Span<const std::uint8_t> bytes)
              {
                  return detail::bindHostBytes<Member>(
                      bindings, kernel.*member, bytes);
              })
        , bindWritten(
              [member](CpuCompute::Bindings& bindings,
                       const Kernel& kernel,
                       Span<std::uint8_t> bytes)
              {
                  return detail::bindHostBytes<Member>(
                             bindings, kernel.*member, bytes)
                         && bindings.slot((kernel.*member).slot).access
                                != BufferAccess::Read;
              })
    {
    }

    // Null when no member is named.
    const BufferRange* rangeIn(const Kernel& kernel) const
    {
        return rangeOf(kernel);
    }

    // True with nothing bound when no member is named and there are no bytes.
    bool bindInput(CpuCompute::Bindings& bindings,
                   const Kernel& kernel,
                   Span<const std::uint8_t> bytes) const
    {
        return bindRead(bindings, kernel, bytes);
    }

    // False when no member is named, or one the kernel only reads.
    bool bindOutput(CpuCompute::Bindings& bindings,
                    const Kernel& kernel,
                    Span<std::uint8_t> bytes) const
    {
        return bindWritten(bindings, kernel, bytes);
    }

private:
    std::function<const BufferRange*(const Kernel&)> rangeOf =
        [](const Kernel&) -> const BufferRange* { return nullptr; };

    std::function<bool(
        CpuCompute::Bindings&, const Kernel&, Span<const std::uint8_t>)>
        bindRead =
            [](CpuCompute::Bindings&, const Kernel&, Span<const std::uint8_t> bytes)
    { return bytes.size() == 0; };

    std::function<bool(CpuCompute::Bindings&, const Kernel&, Span<std::uint8_t>)>
        bindWritten = [](CpuCompute::Bindings&, const Kernel&, Span<std::uint8_t>)
    { return false; };
};

// Runs a compute kernel over the blocks of one realtime caller, on a worker
// thread that alone touches the GPU.
template <typename Kernel, typename Parameters>
    requires std::derived_from<Kernel, ComputeProgram>
             && std::is_trivially_copyable_v<Parameters>
             && std::is_default_constructible_v<Parameters>
class RealtimeCompute
{
public:
    struct Setup
    {
        // Once, on the worker thread. Every buffer the kernel binds must come
        // from the first argument.
        std::function<void(RealtimeComputeBuffers&, Kernel&)> makeBuffers =
            [](RealtimeComputeBuffers&, Kernel&) {};

        // With cpuOnMiss only: once, on the constructing thread, to bind host
        // memory that outlives the RealtimeCompute for every buffer but the
        // input and output. The kernel is the CPU's own, not makeBuffers'.
        std::function<void(CpuCompute::Bindings&, Kernel&)> bindHostBuffers =
            [](CpuCompute::Bindings&, Kernel&) {};

        // Before each dispatch, to assign the kernel's uniforms. On the worker
        // thread and, with cpuOnMiss, at the same time inside process(), where
        // it must not allocate, lock or throw.
        std::function<void(Kernel&, const Parameters&)> setParameters =
            [](Kernel&, const Parameters&) {};

        // Unset for a kernel that takes no input.
        RealtimeComputeMember<Kernel> input;
        RealtimeComputeMember<Kernel> output;
    };

    RealtimeCompute(const RealtimeComputeOptions& options, const Setup& setup)
        : cpuFallback(options.cpuOnMiss
                          ? std::make_unique<CpuFallback>(options, setup)
                          : nullptr)
        , handOff(handOffOptions(options.handOff),
                  [this, options, setup] { return makeProcessor(options, setup); })
    {
    }

    // Any thread. Stays false where threads do not exist.
    [[nodiscard]] bool isReady() const noexcept { return handOff.isReady(); }

    // Any thread. True once the setup was refused, with the reason logged; it
    // will never be ready, and the miss policy answers every block.
    [[nodiscard]] bool isRefused() const noexcept
    {
        return state.load(std::memory_order_acquire) == State::Refused;
    }

    // Any thread. Whether the worker runs a PreparedCompute; settled once ready.
    [[nodiscard]] bool isPrepared() const noexcept
    {
        return state.load(std::memory_order_acquire) == State::Prepared;
    }

    // Any thread. Whether the CPU answers the blocks the GPU does not: cpuOnMiss
    // was set and the kernel can run there. Fixed at construction.
    [[nodiscard]] bool isCpuFallbackActive() const noexcept
    {
        return cpuFallback != nullptr && cpuFallback->dispatch.isValid();
    }

    // One realtime thread; never allocates, locks or blocks. The spans may
    // overlap; one of another size than the options' is cut or zero-padded.
    Threads::HandOffResult process(Span<const std::uint8_t> input,
                                   const Parameters& parameters,
                                   Span<std::uint8_t> output)
    {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&parameters);
        return handOff.exchange(input, {bytes, sizeof(Parameters)}, output);
    }

    // The thread that calls process(). When the worker had the output of the last
    // Fresh result back from the GPU; empty before the first.
    [[nodiscard]] std::optional<Time::Instant> lastFreshFinished() const noexcept
    {
        return handOff.lastFreshFinished();
    }

    // Any thread; see RealtimeHandOff.
    [[nodiscard]] std::uint64_t missedBlocks() const noexcept
    {
        return handOff.missedBlocks();
    }

    [[nodiscard]] std::uint64_t droppedBlocks() const noexcept
    {
        return handOff.droppedBlocks();
    }

    [[nodiscard]] bool isWorkerRealtime() const
    {
        return handOff.isWorkerRealtime();
    }

    [[nodiscard]] bool isWorkerAsleep() const noexcept
    {
        return handOff.isWorkerAsleep();
    }

private:
    enum class State
    {
        Starting,
        Refused,
        Ordinary,
        Prepared
    };

    struct Worker
    {
        Worker(const RealtimeComputeOptions& options, const Setup& setup)
            : buffers(device)
            , setParameters(setup.setParameters)
            , dispatch(buffers,
                       prepareKernel(setup),
                       options,
                       {setup.input.rangeIn(kernel), setup.output.rangeIn(kernel)})
        {
        }

        Kernel& prepareKernel(const Setup& setup)
        {
            if (device.isValid())
            {
                kernel.prepare(device);
                setup.makeBuffers(buffers, kernel);
            }

            return kernel;
        }

        bool process(const Threads::HandOffBlock& block)
        {
            setParameters(kernel, parametersOf(block));
            return dispatch.run(block);
        }

        State state() const
        {
            if (!dispatch.isValid())
                return State::Refused;

            return dispatch.isPrepared() ? State::Prepared : State::Ordinary;
        }

        Device device;
        RealtimeComputeBuffers buffers;
        Kernel kernel;
        std::function<void(Kernel&, const Parameters&)> setParameters;
        RealtimeComputeDispatch dispatch;
    };

    struct CpuFallback
    {
        CpuFallback(const RealtimeComputeOptions& options, const Setup& setup)
            : setParameters(setup.setParameters)
            , dispatch(kernel,
                       hostBuffers(setup),
                       options,
                       [this, input = setup.input, output = setup.output](
                           CpuCompute::Bindings& bindings,
                           const Threads::HandOffBlock& block)
                       {
                           return input.bindInput(bindings, kernel, block.input)
                                  && output.bindOutput(
                                      bindings, kernel, block.output);
                       })
        {
        }

        CpuCompute::Bindings hostBuffers(const Setup& setup)
        {
            auto bindings = CpuCompute::Bindings {};
            setup.bindHostBuffers(bindings, kernel);
            return bindings;
        }

        void process(const Threads::HandOffBlock& block)
        {
            setParameters(kernel, parametersOf(block));
            dispatch.run(block);
        }

        Kernel kernel;
        std::function<void(Kernel&, const Parameters&)> setParameters;
        RealtimeComputeCpuDispatch dispatch;
    };

    static Parameters parametersOf(const Threads::HandOffBlock& block)
    {
        auto parameters = Parameters {};
        std::memcpy(&parameters, block.parameters.data(), sizeof(Parameters));
        return parameters;
    }

    Threads::RealtimeHandOffOptions
        handOffOptions(Threads::RealtimeHandOffOptions options)
    {
        options.parameterBytes = (int) sizeof(Parameters);

        if (isCpuFallbackActive())
        {
            options.onMiss = Threads::HandOffMiss::Fallback;
            options.fallback = [this](const Threads::HandOffBlock& block)
            { cpuFallback->process(block); };
        }

        return options;
    }

    Threads::RealtimeHandOff::Processor
        makeProcessor(const RealtimeComputeOptions& options, const Setup& setup)
    {
        try
        {
            auto pool = ScopedAutoReleasePool {};
            auto worker = std::make_shared<Worker>(options, setup);
            state.store(worker->state(), std::memory_order_release);

            if (!worker->dispatch.isValid())
                return {};

            return [worker](const Threads::HandOffBlock& block)
            { return worker->process(block); };
        }
        catch (...)
        {
            state.store(State::Refused, std::memory_order_release);
            throw;
        }
    }

    std::atomic<State> state {State::Starting};
    std::unique_ptr<CpuFallback> cpuFallback;
    Threads::RealtimeHandOff handOff;
};
} // namespace eacp::GPU
