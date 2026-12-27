#include "CoreMLBackend.h"

#include <eacp/Core/Platform/ScopedAutoReleasePool.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/RealtimeHandOff.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/ML/ML.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <optional>

namespace ComputeBackendsDemo
{
namespace
{
constexpr auto inputName = "x";
constexpr auto driveName = "drive";
constexpr auto outputName = "y";

ML::ComputeUnits toMLUnits(CoreMLUnits units)
{
    switch (units)
    {
        case CoreMLUnits::All:
            return ML::ComputeUnits::all;
        case CoreMLUnits::CpuAndGpu:
            return ML::ComputeUnits::cpuAndGPU;
        case CoreMLUnits::CpuAndNeuralEngine:
            return ML::ComputeUnits::cpuAndNeuralEngine;
        case CoreMLUnits::Cpu:
            return ML::ComputeUnits::cpu;
    }

    return ML::ComputeUnits::all;
}

const char* deviceName(ML::ComputePlan::Device device)
{
    using Device = ML::ComputePlan::Device;

    switch (device)
    {
        case Device::cpu:
            return "CPU";
        case Device::gpu:
            return "GPU";
        case Device::neuralEngine:
            return "Neural Engine";
        case Device::unknown:
            return "undecided";
    }

    return "undecided";
}

std::string describeDevices(const ML::ComputePlan& plan)
{
    using Device = ML::ComputePlan::Device;
    auto text = std::string {};

    for (auto device:
         {Device::cpu, Device::gpu, Device::neuralEngine, Device::unknown})
    {
        auto isOnDevice = [device](const ML::ComputePlan::Op& op)
        { return op.device == device; };
        auto count = std::count_if(plan.ops.begin(), plan.ops.end(), isOnDevice);

        if (count == 0)
            continue;

        text += text.empty() ? "" : ", ";
        text += Strings::format("{} for {} of {} operations",
                                deviceName(device),
                                count,
                                plan.ops.size());
    }

    return text;
}

// The kernel's stage count when the graph is built, so one graph per count.
int stagesFor(KernelKind kernel, const KernelParameters& parameters)
{
    return kernel == KernelKind::Saturation ? (int) parameters.cost : 1;
}

ML::Package buildPackage(KernelKind kernel, int stages, int elements)
{
    auto graph = ML::Graph {};
    auto input = graph.input(inputName, {elements}, ML::DType::float16);
    auto drive = graph.input(driveName, {1}, ML::DType::float16);

    auto body = [&](const GPU::Float& dry, const GPU::Float& amount) -> GPU::Float
    {
        if (kernel == KernelKind::SoftClip)
            return softClip(dry, amount);

        auto shaped = dry;

        for (auto stage = 0; stage < stages; ++stage)
            shaped = saturationStage(dry, shaped, amount);

        return shaped;
    };

    graph.output(graph.apply(input, drive, body), outputName);
    return graph.build();
}

struct LoadedModel
{
    ML::Result load(KernelKind kernel, int elements, ML::ComputeUnits units)
    {
        auto options = ML::Options {};
        options.units = units;

        auto result = model.load(buildPackage(kernel, stages, elements), options);

        if (!result.ok)
            return result;

        input = ML::MultiArray::create({elements}, ML::DType::float16);
        drive = ML::MultiArray::create({1}, ML::DType::float16);
        output = ML::MultiArray::create({elements}, ML::DType::float16);
        inputs[inputName] = input;
        inputs[driveName] = drive;
        outputs[outputName] = output;

        // The first prediction of a model is far slower than the rest.
        return model.predict(inputs, outputs);
    }

    bool predict(Span<const float> samples, float driveValue, Span<std::uint8_t> to)
    {
        input.fromFloats(samples);
        drive.fromFloats(Span<const float> {&driveValue, 1});

        if (!model.predict(inputs, outputs).ok)
            return false;

        auto results = output.toFloats();
        auto bytes = (std::size_t) results.size() * sizeof(float);

        if (bytes != (std::size_t) to.size())
            return false;

        std::memcpy(to.data(), results.data(), bytes);
        return true;
    }

    int stages = 0;
    ML::Model model;
    ML::MultiArray input;
    ML::MultiArray drive;
    ML::MultiArray output;
    ML::Inputs inputs;
    ML::Outputs outputs;
};

// Loads models on a thread of its own, the latest stage count asked for
// winning. The callback thread calls none of it.
class ModelLoader
{
public:
    ModelLoader(KernelKind kernelToUse,
                ML::ComputeUnits unitsToUse,
                int elementsToUse,
                int initialStages)
        : kernel(kernelToUse)
        , units(unitsToUse)
        , elements(elementsToUse)
        , wantedStages(initialStages)
        , thread([this] { run(); }, {.name = "ComputeBackends Core ML Loader"})
    {
    }

    ~ModelLoader()
    {
        {
            auto lock = Threads::ScopedLock {mutex};
            isStopping = true;
        }

        changed.notifyAll();
        thread.join();
    }

    bool waitForFirstModel()
    {
        auto lock = Threads::ScopedLock {mutex};
        changed.wait(lock, [this] { return model != nullptr || !error.empty(); });
        return model != nullptr;
    }

    // Null, and a load started, until a model of this many stages is loaded.
    std::shared_ptr<LoadedModel> modelFor(int stages)
    {
        auto lock = Threads::ScopedLock {mutex};

        if (model != nullptr && model->stages == stages)
            return model;

        if (wantedStages != stages)
        {
            wantedStages = stages;
            changed.notifyAll();
        }

        return {};
    }

    std::shared_ptr<LoadedModel> current() const
    {
        auto lock = Threads::ScopedLock {mutex};
        return model;
    }

    // Empty unless the last load failed.
    std::string failure() const
    {
        auto lock = Threads::ScopedLock {mutex};
        return error;
    }

private:
    void run()
    {
        auto lock = Threads::ScopedLock {mutex};

        while (true)
        {
            changed.wait(
                lock, [this] { return isStopping || triedStages != wantedStages; });

            if (isStopping)
                return;

            triedStages = wantedStages;
            auto next = std::make_shared<LoadedModel>();
            next->stages = triedStages;

            lock.unlock();
            auto result = load(*next);
            lock.lock();

            error = result.ok ? std::string {} : "Core ML: " + result.error;

            if (result.ok)
                std::swap(model, next);

            changed.notifyAll();
        }
    }

    ML::Result load(LoadedModel& next) const
    {
        auto pool = ScopedAutoReleasePool {};
        return next.load(kernel, elements, units);
    }

    KernelKind kernel;
    ML::ComputeUnits units;
    int elements = 0;

    mutable Threads::Mutex mutex;
    Threads::ConditionVariable changed;
    std::shared_ptr<LoadedModel> model;
    std::string error;
    int wantedStages = 0;
    int triedStages = 0;
    bool isStopping = false;

    Threads::Thread thread;
};

class CoreMLBackend final : public Backend
{
public:
    CoreMLBackend(KernelKind kernelToUse,
                  CoreMLUnits units,
                  const BlockFormat& format,
                  const KernelParameters& initialParameters)
        : kernel(kernelToUse)
        , loader(kernelToUse,
                 toMLUnits(units),
                 format.elements,
                 stagesFor(kernelToUse, initialParameters))
        , handOff(handOffOptions(format), [this] { return makeProcessor(); })
    {
    }

    bool process(Span<const float> input,
                 const KernelParameters& parameters,
                 Span<float> output) override
    {
        auto parameterBytes = Span<const std::uint8_t> {
            (const std::uint8_t*) &parameters, (int) sizeof(parameters)};

        return handOff.exchange(bytesOf(input), parameterBytes, bytesOf(output))
               == Threads::HandOffResult::Fresh;
    }

    std::optional<Time::Instant> lastResultFinished() const override
    {
        return handOff.lastFreshFinished();
    }

    BackendState state() const override
    {
        if (!loader.failure().empty())
            return BackendState::Unavailable;

        return handOff.isReady() ? BackendState::Ready : BackendState::Starting;
    }

    int latencyBlocks() const override { return workerLatencyBlocks; }
    std::uint64_t missedBlocks() const override { return handOff.missedBlocks(); }

    std::string describe() const override
    {
        auto failure = loader.failure();

        if (!failure.empty())
            return failure;

        if (!handOff.isReady())
            return "Core ML, model still loading";

        return Strings::format("Core ML in fp16, on a {} worker",
                               handOff.isWorkerRealtime() ? "realtime"
                                                          : "high-priority");
    }

    std::string describePlan() const override
    {
        auto model = loader.current();

        if (model == nullptr)
            return "no model loaded";

        auto pool = ScopedAutoReleasePool {};
        auto plan = model->model.computePlan();
        return plan.isEmpty() ? "not given by this system" : describeDevices(plan);
    }

private:
    static Threads::RealtimeHandOffOptions handOffOptions(const BlockFormat& format)
    {
        auto options = handOffOptionsFor(format, "ComputeBackends Core ML");
        options.parameterBytes = (int) sizeof(KernelParameters);
        return options;
    }

    Threads::RealtimeHandOff::Processor makeProcessor()
    {
        if (!loader.waitForFirstModel())
            return {};

        return [this](const Threads::HandOffBlock& block) { return predict(block); };
    }

    // False, making the block a miss, while the model it needs is loading.
    bool predict(const Threads::HandOffBlock& block)
    {
        auto pool = ScopedAutoReleasePool {};
        auto parameters = KernelParameters {};
        std::memcpy(&parameters, block.parameters.data(), sizeof(parameters));

        auto model = loader.modelFor(stagesFor(kernel, parameters));

        if (model == nullptr)
            return false;

        auto samples =
            Span<const float> {(const float*) block.input.data(),
                               (int) (block.input.size() / sizeof(float))};

        return model->predict(samples, parameters.drive, block.output);
    }

    KernelKind kernel;
    ModelLoader loader;
    Threads::RealtimeHandOff handOff;
};
} // namespace

bool hasCoreML()
{
    return true;
}

OwningPointer<Backend> makeCoreMLBackend(KernelKind kernel,
                                         CoreMLUnits units,
                                         const BlockFormat& format,
                                         const KernelParameters& initialParameters)
{
    if (!hasCoreMLVersion(kernel))
        return makeUnavailableBackend("this kernel has no Core ML version");

    if (!ML::isSupported())
        return makeUnavailableBackend("this system is too old for Core ML programs");

    return makeOwned<CoreMLBackend>(kernel, units, format, initialParameters);
}
} // namespace ComputeBackendsDemo
