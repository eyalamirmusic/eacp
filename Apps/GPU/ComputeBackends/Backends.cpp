#include "CoreMLBackend.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <span>

namespace ComputeBackendsDemo
{
namespace
{
class UnavailableBackend final : public Backend
{
public:
    explicit UnavailableBackend(const std::string& reasonToUse)
        : reason(reasonToUse)
    {
    }

    bool process(Span<const float>, const KernelParameters&, Span<float>) override
    {
        return false;
    }

    BackendState state() const override { return BackendState::Unavailable; }
    int latencyBlocks() const override { return 0; }
    std::uint64_t missedBlocks() const override { return 0; }
    std::string describe() const override { return "Unavailable: " + reason; }

private:
    std::string reason;
};

enum class CpuPath
{
    Generated,
    Interpreted
};

template <typename Kernel>
class CpuBackend final : public Backend
{
public:
    explicit CpuBackend(CpuPath path)
        : executor(kernel)
    {
        if (path == CpuPath::Interpreted)
            executor.setNativeKernel(nullptr);
    }

    bool process(Span<const float> input,
                 const KernelParameters& parameters,
                 Span<float> output) override
    {
        kernel.setParameters(parameters);

        auto count = (std::size_t) input.size();
        auto isBound =
            bindings.set(kernel.input, std::span {input.data(), count})
            && bindings.set(kernel.output,
                            std::span {output.data(), (std::size_t) output.size()});

        return isBound && executor.dispatch(bindings, (int) count);
    }

    BackendState state() const override
    {
        return executor.isValid() ? BackendState::Ready : BackendState::Unavailable;
    }

    int latencyBlocks() const override { return 0; }
    std::uint64_t missedBlocks() const override { return 0; }

    std::string describe() const override
    {
        if (!executor.isValid())
            return executor.reason();

        return executor.usesNativeKernel() ? "generated C++, in the callback"
                                           : "interpreter, in the callback";
    }

private:
    Kernel kernel;
    GPU::CpuCompute::Executor executor;
    GPU::CpuCompute::Bindings bindings;
};

template <typename Kernel>
class GpuBackend final : public Backend
{
public:
    explicit GpuBackend(const BlockFormat& format)
        : compute(optionsFor(format), setupFor(format))
    {
    }

    bool process(Span<const float> input,
                 const KernelParameters& parameters,
                 Span<float> output) override
    {
        return compute.process(bytesOf(input), parameters, bytesOf(output))
               == Threads::HandOffResult::Fresh;
    }

    std::optional<Time::Instant> lastResultFinished() const override
    {
        return compute.lastFreshFinished();
    }

    BackendState state() const override
    {
        if (compute.isRefused())
            return BackendState::Unavailable;

        return compute.isReady() ? BackendState::Ready : BackendState::Starting;
    }

    int latencyBlocks() const override { return workerLatencyBlocks; }
    std::uint64_t missedBlocks() const override { return compute.missedBlocks(); }

    std::string describe() const override
    {
        if (state() != BackendState::Ready)
            return "no GPU device";

        return Strings::format(
            "GPU, {} on a {} worker",
            compute.isPrepared() ? "prepared dispatch" : "compute pass",
            compute.isWorkerRealtime() ? "realtime" : "high-priority");
    }

private:
    using Compute = GPU::RealtimeCompute<Kernel, KernelParameters>;

    static GPU::RealtimeComputeOptions optionsFor(const BlockFormat& format)
    {
        return {.count = format.elements,
                .handOff = handOffOptionsFor(format, "ComputeBackends GPU")};
    }

    static typename Compute::Setup setupFor(const BlockFormat& format)
    {
        auto bytes = format.elements * (int) sizeof(float);

        return {
            .makeBuffers =
                [bytes](GPU::RealtimeComputeBuffers& buffers, Kernel& kernel)
            {
                kernel.input = buffers.make(bytes);
                kernel.output = buffers.make(bytes);
            },
            .setParameters = [](Kernel& kernel, const KernelParameters& parameters)
            { kernel.setParameters(parameters); },
            .input = &Kernel::input,
            .output = &Kernel::output};
    }

    Compute compute;
};

template <typename Kernel>
OwningPointer<Backend> makeBackendFor(BackendKind backend, const BlockFormat& format)
{
    switch (backend)
    {
        case BackendKind::Gpu:
            return makeOwned<GpuBackend<Kernel>>(format);
        case BackendKind::CpuGenerated:
            return makeOwned<CpuBackend<Kernel>>(CpuPath::Generated);
        case BackendKind::CpuInterpreted:
            return makeOwned<CpuBackend<Kernel>>(CpuPath::Interpreted);
        case BackendKind::CoreML:
            break;
    }

    return {};
}
} // namespace

const Vector<Named<KernelKind>>& allKernels()
{
    static const auto kernels = Vector<Named<KernelKind>> {
        {KernelKind::SoftClip, "Soft clip (light)"},
        {KernelKind::Saturation, "Saturation (tanh, sin)"},
        {KernelKind::Smoothing, "Smoothing (FIR)"},
        {KernelKind::OscillatorBank, "Oscillator bank (heavy)"}};
    return kernels;
}

const Vector<Named<CoreMLUnits>>& allCoreMLUnits()
{
    static const auto units = Vector<Named<CoreMLUnits>> {
        {CoreMLUnits::All, "All"},
        {CoreMLUnits::CpuAndGpu, "CPU + GPU"},
        {CoreMLUnits::CpuAndNeuralEngine, "CPU + Neural Engine"},
        {CoreMLUnits::Cpu, "CPU"}};
    return units;
}

const Vector<Named<BackendKind>>& allBackends()
{
    static const auto backends = []
    {
        auto available = Vector<Named<BackendKind>> {
            {BackendKind::Gpu, "GPU"},
            {BackendKind::CpuGenerated, "CPU, precompiled"},
            {BackendKind::CpuInterpreted, "CPU, interpreted"}};

        if (hasCoreML())
            available.add({BackendKind::CoreML, "Core ML"});

        return available;
    }();
    return backends;
}

std::string describeCost(KernelKind kernel, std::uint32_t cost)
{
    switch (kernel)
    {
        case KernelKind::SoftClip:
            break;
        case KernelKind::Saturation:
            return Strings::format("{} stages", cost);
        case KernelKind::Smoothing:
            return Strings::format("radius of {}", cost);
        case KernelKind::OscillatorBank:
            return Strings::format("{} partials", cost * partialsPerCost);
    }

    return "cost not used by this kernel";
}

bool hasCoreMLVersion(KernelKind kernel)
{
    return kernel == KernelKind::SoftClip || kernel == KernelKind::Saturation;
}

OwningPointer<Backend> makeBackend(const BackendChoice& choice,
                                   KernelKind kernel,
                                   const BlockFormat& format,
                                   const KernelParameters& initialParameters)
{
    if (choice.kind == BackendKind::CoreML)
        return makeCoreMLBackend(kernel, choice.units, format, initialParameters);

    switch (kernel)
    {
        case KernelKind::SoftClip:
            return makeBackendFor<SoftClipKernel>(choice.kind, format);
        case KernelKind::Saturation:
            return makeBackendFor<SaturationKernel>(choice.kind, format);
        case KernelKind::Smoothing:
            return makeBackendFor<SmoothingKernel>(choice.kind, format);
        case KernelKind::OscillatorBank:
            return makeBackendFor<OscillatorBankKernel>(choice.kind, format);
    }

    return {};
}

OwningPointer<Backend> makeUnavailableBackend(const std::string& reason)
{
    return makeOwned<UnavailableBackend>(reason);
}

Threads::RealtimeHandOffOptions handOffOptionsFor(const BlockFormat& format,
                                                  const std::string& workerName)
{
    auto blockBytes = format.elements * (int) sizeof(float);
    auto realtime =
        Threads::RealtimeOptions::forAudio(1, 1.0 / format.period.seconds());

    return {.inputBytes = blockBytes,
            .outputBytes = blockBytes,
            .latencyBlocks = workerLatencyBlocks,
            .thread = {.name = workerName, .realtime = realtime}};
}

Span<const std::uint8_t> bytesOf(Span<const float> samples)
{
    return {(const std::uint8_t*) samples.data(),
            (int) samples.size() * (int) sizeof(float)};
}

Span<std::uint8_t> bytesOf(Span<float> samples)
{
    return {(std::uint8_t*) samples.data(),
            (int) samples.size() * (int) sizeof(float)};
}

bool waitUntilReady(const Backend& backend)
{
    auto isSettled = [&] { return backend.state() != BackendState::Starting; };

    return Time::waitUntil(isSettled, Time::MS {10'000}, Time::MS {1})
           && backend.state() == BackendState::Ready;
}
} // namespace ComputeBackendsDemo
