#pragma once

#include "Kernels.h"

#include <eacp/Core/Threads/RealtimeHandOff.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Time.h>

#include <cstdint>
#include <optional>
#include <string>

namespace ComputeBackendsDemo
{
enum class KernelKind
{
    SoftClip,
    Saturation,
    Smoothing,
    OscillatorBank
};

enum class BackendKind
{
    Gpu,
    CpuGenerated,
    CpuInterpreted,
    CoreML
};

// What Core ML may place a model on.
enum class CoreMLUnits
{
    All,
    CpuAndGpu,
    CpuAndNeuralEngine,
    Cpu
};

template <typename Kind>
struct Named
{
    Kind kind {};
    std::string name;
};

const Vector<Named<KernelKind>>& allKernels();
const Vector<Named<CoreMLUnits>>& allCoreMLUnits();

// Those this build has.
const Vector<Named<BackendKind>>& allBackends();

// The work a cost stands for, such as "512 partials".
std::string describeCost(KernelKind kernel, std::uint32_t cost);
bool hasCoreMLVersion(KernelKind kernel);

struct BlockFormat
{
    int elements = 512;
    Time::Nanoseconds period;
};

enum class BackendState
{
    Starting,
    Ready,
    Unavailable
};

// Runs one kernel over the blocks of one callback thread.
class Backend
{
public:
    virtual ~Backend() = default;

    // Callback thread; never allocates, locks or blocks. False when the output
    // is not a result of latencyBlocks() calls ago, there being none yet.
    virtual bool process(Span<const float> input,
                         const KernelParameters& parameters,
                         Span<float> output) = 0;

    // Callback thread. When a worker finished the last result process() gave; empty
    // for a backend that computes in the callback.
    virtual std::optional<Time::Instant> lastResultFinished() const { return {}; }

    // Any thread, like all below.
    virtual BackendState state() const = 0;
    virtual int latencyBlocks() const = 0;
    virtual std::uint64_t missedBlocks() const = 0;
    virtual std::string describe() const = 0;

    // Where Core ML plans to run the kernel, for that backend alone. May block
    // as long as loading its model did.
    virtual std::string describePlan() const { return "-"; }
};

struct BackendChoice
{
    BackendKind kind = BackendKind::CpuGenerated;

    // Read for BackendKind::CoreML alone.
    CoreMLUnits units = CoreMLUnits::All;
};

// Allocates, and may start threads. A first block with other parameters than
// initialParameters may be a miss.
OwningPointer<Backend> makeBackend(const BackendChoice& choice,
                                   KernelKind kernel,
                                   const BlockFormat& format,
                                   const KernelParameters& initialParameters);

OwningPointer<Backend> makeUnavailableBackend(const std::string& reason);

constexpr auto workerLatencyBlocks = 1;

// For a backend that computes on a worker; without parameterBytes.
Threads::RealtimeHandOffOptions handOffOptionsFor(const BlockFormat& format,
                                                  const std::string& workerName);

Span<const std::uint8_t> bytesOf(Span<const float> samples);
Span<std::uint8_t> bytesOf(Span<float> samples);

// Sleeps the calling thread until the backend is ready; false if it never is.
bool waitUntilReady(const Backend& backend);
} // namespace ComputeBackendsDemo
