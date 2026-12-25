#include "RealtimeCompute.h"

#include "../Codegen/ComputeBufferVisitor.h"
#include "../CommandBuffer/CommandBuffer.h"

#include <eacp/Core/Utils/Logging.h>

#include <algorithm>

namespace eacp::GPU
{
namespace
{
class RealtimeComputeMemberCheck final : public ComputeBufferVisitor
{
public:
    RealtimeComputeMemberCheck(RealtimeComputeBuffers& buffersToUse,
                               const RealtimeComputeDispatch::Members& membersToUse)
        : buffers(buffersToUse)
        , members(membersToUse)
    {
    }

    void onBuffer(const BufferRange& member, int, BufferAccess access) override
    {
        const auto* owned = buffers.find(member.buffer);

        if (owned == nullptr || !owned->isValid())
            areAllOwned = false;

        if (&member == members.input)
            inputIsRead = access == BufferAccess::Read;

        if (&member == members.output)
            outputIsWritten = access != BufferAccess::Read;
    }

    RealtimeComputeBuffers& buffers;
    const RealtimeComputeDispatch::Members& members;
    bool areAllOwned = true;
    bool inputIsRead = false;
    bool outputIsWritten = false;
};

bool realtimeComputeCovers(const BufferRange& range, int bytes)
{
    return bytes > 0 && range.bytes == bytes && range.offset >= 0
           && range.offset + range.bytes <= range.buffer->size();
}
} // namespace

RealtimeComputeBuffers::RealtimeComputeBuffers(Device& deviceToUse)
    : owner(&deviceToUse)
{
}

Buffer& RealtimeComputeBuffers::make(std::int64_t bytes)
{
    return make(nullptr, bytes);
}

Buffer& RealtimeComputeBuffers::make(const void* data, std::int64_t bytes)
{
    return buffers.createNew(*owner, data, bytes, BufferUsage::Storage);
}

Device& RealtimeComputeBuffers::device() const
{
    return *owner;
}

Buffer* RealtimeComputeBuffers::find(const Buffer* buffer)
{
    const auto index = buffers.getIndexOfItem(buffer);
    return index < 0 ? nullptr : buffers[index].get();
}

RealtimeComputeDispatch::RealtimeComputeDispatch(
    RealtimeComputeBuffers& buffers,
    ComputeProgram& programToUse,
    const RealtimeComputeOptions& options,
    const Members& membersToUse)
    : device(&buffers.device())
    , program(&programToUse)
    , members(membersToUse)
    , count(options.count)
{
    if (const auto* reason = refusal(buffers, options))
    {
        LOG("eacp: a RealtimeCompute was refused: ", reason);
        return;
    }

    if (members.input != nullptr)
        source = buffers.find(members.input->buffer);

    prepare();
    valid = true;
}

const char*
    RealtimeComputeDispatch::refusal(RealtimeComputeBuffers& buffers,
                                     const RealtimeComputeOptions& options) const
{
    if (!device->isValid())
        return "the device is invalid";

    if (!program->isValid())
        return "the kernel's pipeline is invalid";

    if (program->dispatchRank() != DispatchRank::OneD)
        return "the kernel is not one-dimensional";

    if (count <= 0)
        return "the dispatch size is empty";

    if (members.output == nullptr)
        return "no output member is named";

    auto check = RealtimeComputeMemberCheck {buffers, members};
    program->visitMembers(check);

    if (!check.areAllOwned)
        return "a buffer member has no valid buffer from RealtimeComputeBuffers";

    if (!check.outputIsWritten)
        return "the kernel does not write the output member";

    if (!realtimeComputeCovers(*members.output, options.handOff.outputBytes))
        return "the output member does not cover exactly handOff.outputBytes";

    if (members.input == nullptr)
        return options.handOff.inputBytes > 0
                   ? "handOff.inputBytes is set, but no input member is named"
                   : nullptr;

    if (!check.inputIsRead)
        return "the input member is not a read-only buffer of the kernel";

    if (!realtimeComputeCovers(*members.input, options.handOff.inputBytes))
        return "the input member does not cover exactly handOff.inputBytes";

    return nullptr;
}

void RealtimeComputeDispatch::prepare()
{
    if (!PreparedCompute::isSupported(*device))
        return;

    prepared.emplace(*device, *program, count);

    if (!prepared->isValid())
    {
        prepared.reset();
        return;
    }

    if (members.input != nullptr)
        preparedInput = prepared->bytesOfInput(*members.input);

    preparedOutput = prepared->bytesOfOutput(*members.output);
}

bool RealtimeComputeDispatch::isValid() const
{
    return valid;
}

bool RealtimeComputeDispatch::isPrepared() const
{
    return prepared.has_value();
}

bool RealtimeComputeDispatch::run(const Threads::HandOffBlock& block)
{
    if (!valid)
        return false;

    return isPrepared() ? runPrepared(block) : runOrdinary(block);
}

bool RealtimeComputeDispatch::runPrepared(const Threads::HandOffBlock& block)
{
    std::copy(block.input.begin(), block.input.end(), preparedInput.begin());

    if (!prepared->submit())
        return false;

    while (!prepared->isComplete())
        Threads::spinPause();

    if (prepared->failed())
        return false;

    std::copy(preparedOutput.begin(), preparedOutput.end(), block.output.begin());
    return true;
}

bool RealtimeComputeDispatch::runOrdinary(const Threads::HandOffBlock& block)
{
    auto pool = ScopedAutoReleasePool {};

    if (source != nullptr)
        source->updateUnordered(
            block.input.data(), members.input->bytes, members.input->offset);

    auto commands = device->makeCommandBuffer();

    if (!commands.isValid())
        return false;

    {
        auto pass = commands.beginCompute();
        pass.dispatch(*program, count);
    }

    commands.submit();
    commands.wait();

    members.output->buffer->read(
        block.output.data(), members.output->bytes, members.output->offset);
    return true;
}

RealtimeComputeCpuDispatch::RealtimeComputeCpuDispatch(
    ComputeKernel& kernel,
    const CpuCompute::Bindings& hostBuffers,
    const RealtimeComputeOptions& options,
    const BindBlock& bindBlockToUse)
    : executor(kernel)
    , bindings(hostBuffers)
    , bindBlock(bindBlockToUse)
    , count(options.count)
{
    const auto reason = refusal(options.handOff);
    valid = reason.empty();

    if (!valid)
        LOG("eacp: a RealtimeCompute has no CPU fallback: ", reason);
}

std::string RealtimeComputeCpuDispatch::refusal(
    const Threads::RealtimeHandOffOptions& options)
{
    if (!executor.isValid())
        return executor.reason();

    if (executor.plan().rank() != DispatchRank::OneD)
        return "the kernel is not one-dimensional";

    if (count <= 0)
        return "the dispatch size is empty";

    if (options.inputBytes < 0 || options.outputBytes <= 0)
        return "the block size is empty";

    auto input = Vector<std::uint8_t> {};
    auto output = Vector<std::uint8_t> {};
    input.resize(options.inputBytes);
    output.resize(options.outputBytes);

    if (!bindBlock(bindings, {.input = input, .parameters = {}, .output = output}))
        return "the input or output member does not fit the block";

    if (!executor.prepareDispatch(bindings, count).isValid())
        return "a buffer member has no host memory from bindHostBuffers";

    return {};
}

bool RealtimeComputeCpuDispatch::isValid() const
{
    return valid;
}

void RealtimeComputeCpuDispatch::run(const Threads::HandOffBlock& block)
{
    if (!valid || !bindBlock(bindings, block) || !executor.dispatch(bindings, count))
        std::fill(block.output.begin(), block.output.end(), std::uint8_t {0});
}
} // namespace eacp::GPU
