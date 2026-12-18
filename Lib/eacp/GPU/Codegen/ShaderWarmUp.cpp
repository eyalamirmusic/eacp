#include "ShaderWarmUp.h"

#include "../Device/Device.h"
#include "../Pipeline/RenderPipelineCache.h"
#include "../Shader/Dxc.h"
#include "../Shader/ShaderCompilation.h"
#include "../Shader/ShaderLibraryCache.h"
#include "ShaderBuilder.h"
#include "ShaderGraph.h"
#include "ShaderSets.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Strings.h>

#include <atomic>
#include <chrono>
#include <exception>

namespace eacp::GPU
{
namespace
{
std::string
    describeGraph(const std::string& name, int index, const ShaderGraph& graph)
{
    return Strings::concat(name,
                           " #",
                           index + 1,
                           " (",
                           graph.isCompute() ? "compute kernel" : "render shader",
                           ")");
}

// The form a program would compile on the shared device: the ray-query
// fallback's where that device takes it.
ShaderSource nativeSourceOf(const ShaderGraph& graph)
{
    const auto fallback = Device::shared().usesRayQueryFallback();
    return buildShader(graph, detail::nativeShaderBackend())
        .forRayQueries(fallback)
        .source;
}

ShaderWarmUp::Recipe graphRecipe(const std::string& name,
                                 const ShaderWarmUp::GraphSource& graphs)
{
    return [name, graphs](const ShaderWarmUp::SourceSink& sink)
    {
        auto index = 0;
        auto visitor = ShaderGraphVisitor {
            [&](const ShaderGraph& graph)
            {
                sink(describeGraph(name, index, graph), nativeSourceOf(graph));
                ++index;
            }};
        graphs(visitor);
    };
}

std::string describeException(const std::exception_ptr& thrown)
{
    try
    {
        std::rethrow_exception(thrown);
    }
    catch (const std::exception& error)
    {
        return error.what();
    }
    catch (...)
    {
        return "an exception that is not a std::exception";
    }
}

ShaderWarmUp::Failure recordingFailure(int recipe, const std::exception_ptr& thrown)
{
    auto failure = ShaderWarmUp::Failure {};
    failure.name = Strings::concat("recording #", recipe + 1);
    failure.compilation.add(
        CompilationMessageType::Error,
        Strings::concat("recording the shader threw: ", describeException(thrown)));
    return failure;
}

ShaderWarmUp::Failure pipelineFailure(const std::string& name)
{
    auto failure = ShaderWarmUp::Failure {};
    failure.name = name;
    failure.compilation.add(CompilationMessageType::Error,
                            "the library compiled but its pipeline did not build");
    return failure;
}

void loadDxcBeforeTheWorker()
{
    if (Dxc::isEnabled())
        Dxc::load();
}

Time::MS millisecondsSince(std::chrono::steady_clock::time_point started)
{
    const auto elapsed = std::chrono::steady_clock::now() - started;
    return Time::MS {
        std::chrono::duration_cast<std::chrono::milliseconds>(elapsed).count()};
}
} // namespace

bool ShaderWarmUp::Progress::isFinished() const
{
    return state == State::done || state == State::cancelled
           || state == State::failed;
}

bool ShaderWarmUp::Result::succeeded() const
{
    return !cancelled && failures.empty();
}

struct ShaderWarmUp::Job
{
    Progress progress() const
    {
        auto result = Progress {};
        result.state = state;
        result.completed = completed;
        result.total = total;

        if (result.state == State::done)
            result.fraction = 1.f;
        else if (result.total > 0)
            result.fraction = (float) result.completed / (float) result.total;

        auto lock = Threads::ScopedLock {mutex};
        result.current = current;
        return result;
    }

    void setCurrent(const std::string& name)
    {
        auto lock = Threads::ScopedLock {mutex};
        current = name;
    }

    void requestCancel()
    {
        auto lock = Threads::ScopedLock {mutex};
        cancelRequested = true;
        wake.notifyAll();
    }

    void waitUnlessCancelled(Time::MS duration)
    {
        if (duration.count <= 0)
            return;

        auto lock = Threads::ScopedLock {mutex};
        auto isCancelled = [this] { return cancelRequested.load(); };
        wake.waitFor(lock, duration, isCancelled);
    }

    void announceProgress(const std::shared_ptr<Job>& self)
    {
        auto deliver = [self]
        {
            if (!self->abandoned)
                self->onProgress(self->progress());
        };

        Threads::callAsync(deliver);
    }

    void finish(const std::shared_ptr<Job>& self, const Result& result)
    {
        auto deliver = [self, result]
        {
            if (self->abandoned)
                return;

            self->onProgress(self->progress());
            self->promise.resolve(result);
        };

        Threads::callAsync(deliver);
    }

    std::atomic<State> state {State::idle};
    std::atomic<int> completed {0};
    std::atomic<int> total {0};
    std::atomic<bool> cancelRequested {false};
    std::atomic<bool> abandoned {false};

    mutable Threads::Mutex mutex;
    Threads::ConditionVariable wake;
    std::string current;

    std::function<void(const Progress&)> onProgress = [](const Progress&) {};
    Threads::AsyncPromise<Result> promise;
};

struct ShaderWarmUp::Run
{
    void operator()() const
    {
        const auto started = std::chrono::steady_clock::now();
        auto result = ShaderWarmUp::Result {};
        auto sources = record(result);
        result.recording = millisecondsSince(started);

        job->total = sources.size();
        job->state = State::compiling;
        result.total = sources.size();

        compile(sources, result);

        result.elapsed = millisecondsSince(started);
        result.cancelled = job->cancelRequested && job->completed < job->total;

        job->setCurrent({});
        job->state = result.cancelled          ? State::cancelled
                     : result.failures.empty() ? State::done
                                               : State::failed;
        job->finish(job, result);
    }

    Vector<Recorded> record(ShaderWarmUp::Result& result) const
    {
        job->state = State::recording;
        auto sources = Vector<Recorded> {};

        auto sink = RecordedSink {
            [this, &sources](const Recorded& recorded)
            {
                if (recorded.hasPipeline && !buildPipelines)
                    sources.add(Recorded {recorded.name, recorded.source});
                else
                    sources.add(recorded);
            }};

        for (auto index = 0; index < recipes.size(); ++index)
        {
            if (job->cancelRequested)
                break;

            try
            {
                recipes[index](sink);
            }
            catch (...)
            {
                result.failures.add(
                    recordingFailure(index, std::current_exception()));
            }
        }

        return sources;
    }

    void compile(Vector<Recorded>& sources, ShaderWarmUp::Result& result) const
    {
        auto& cache = ShaderLibraryCache::of(*device);
        auto hold = [this] { job->waitUnlessCancelled(simulatedCompileTime); };

        for (auto& shader: sources)
        {
            if (job->cancelRequested)
                break;

            job->setCurrent(shader.name);

            const auto compileStarted = std::chrono::steady_clock::now();
            warm(shader, cache, hold, result);

            result.timings.add(
                Timing {shader.name, millisecondsSince(compileStarted)});

            ++job->completed;
            job->announceProgress(job);
        }
    }

    // A shader whose warnings are errors (setShaderWarningsAsErrors) throws
    // out of the cache; on the worker it is a failure like any other.
    void warm(Recorded& shader,
              ShaderLibraryCache& cache,
              const std::function<void()>& hold,
              ShaderWarmUp::Result& result) const
    {
        try
        {
            const auto warmed = cache.warm(*device, shader.source, hold);
            count(shader, warmed, result);

            if (warmed.valid && shader.hasPipeline)
                buildPipeline(shader, cache, result);
        }
        catch (const ShaderCompilationError& error)
        {
            ++result.compiled;
            result.failures.add(
                ShaderWarmUp::Failure {shader.name, error.compilation().info});
        }
    }

    void buildPipeline(Recorded& shader,
                       const ShaderLibraryCache& cache,
                       ShaderWarmUp::Result& result) const
    {
        if (pipelineBuilds(shader, cache))
            ++result.pipelines;
        else
            result.failures.add(pipelineFailure(shader.name));

        shader.preparePipeline = [] { return true; };
        shader.describePipeline = [](const ShaderLibrary&)
        { return std::optional<RenderPipelineDescriptor> {}; };
    }

    // Metal prepares the whole program and finds the pipeline in its own
    // cache afterwards; D3D12 builds the state into the RenderPipelineCache
    // from the library the warm-up just cached.
    bool pipelineBuilds(const Recorded& shader,
                        const ShaderLibraryCache& cache) const
    {
        if (!RenderPipelineCache::isSupported())
            return shader.preparePipeline();

        const auto library = cache.find(shader.source);

        if (library == nullptr)
            return false;

        const auto descriptor = shader.describePipeline(*library);
        return descriptor.has_value()
               && RenderPipelineCache::warm(*device, *descriptor);
    }

    static void count(const Recorded& shader,
                      const ShaderLibraryCache::Warmed& warmed,
                      ShaderWarmUp::Result& result)
    {
        if (warmed.compiledNow)
            ++result.compiled;
        else
            ++result.alreadyCached;

        if (warmed.valid && warmed.precompiled)
            ++result.precompiled;

        if (!warmed.valid)
            result.failures.add(
                ShaderWarmUp::Failure {shader.name, warmed.compilation});
    }

    std::shared_ptr<ShaderWarmUp::Job> job;
    Vector<RecordedRecipe> recipes;
    Device* device = nullptr;
    Time::MS simulatedCompileTime {0};
    bool buildPipelines = false;
};

ShaderWarmUp::ShaderWarmUp()
    : ShaderWarmUp(Device::shared(), Options {})
{
}

ShaderWarmUp::ShaderWarmUp(const Options& optionsToUse)
    : ShaderWarmUp(Device::shared(), optionsToUse)
{
}

ShaderWarmUp::ShaderWarmUp(Device& deviceToUse)
    : ShaderWarmUp(deviceToUse, Options {})
{
}

ShaderWarmUp::ShaderWarmUp(Device& deviceToUse, const Options& optionsToUse)
    : target(deviceToUse)
    , options(optionsToUse)
    , job(std::make_shared<Job>())
{
}

ShaderWarmUp::~ShaderWarmUp()
{
    job->requestCancel();
    worker.join();
    job->abandoned = true;
    job->promise.abandon();
}

ShaderWarmUp& ShaderWarmUp::add(const std::string& name, const ShaderSource& source)
{
    auto record = [name, source](const SourceSink& sink) { sink(name, source); };
    return addRecipe(record);
}

ShaderWarmUp& ShaderWarmUp::add(const ShaderSetDefinition& set,
                                const std::string& name)
{
    auto graphs = [&set](const ShaderGraphVisitor& visitor) { set.run(visitor); };
    return addGraphs(name, graphs);
}

ShaderWarmUp& ShaderWarmUp::addRegisteredSets()
{
    const auto& sets = ShaderSets::registered();

    for (auto index = 0; index < sets.size(); ++index)
        add(*sets[index], Strings::concat("shader set ", index + 1));

    return *this;
}

ShaderWarmUp& ShaderWarmUp::addGraphs(const std::string& name,
                                      const GraphSource& graphs)
{
    return addRecipe(graphRecipe(name, graphs));
}

ShaderWarmUp& ShaderWarmUp::addRecipe(const Recipe& recipe)
{
    auto recorded = [recipe](const RecordedSink& sink)
    {
        auto toRecorded =
            SourceSink {[&sink](const std::string& name, const ShaderSource& source)
                        { sink(Recorded {name, source}); }};

        recipe(toRecorded);
    };

    return addRecorded(recorded);
}

ShaderWarmUp& ShaderWarmUp::addRecorded(const RecordedRecipe& recipe)
{
    recipes.add(recipe);
    return *this;
}

bool ShaderWarmUp::buildsPipelines() const
{
    const auto backend = detail::nativeShaderBackend();

    return (backend == ShaderBackend::Metal || backend == ShaderBackend::DirectX)
           && &target == &Device::shared();
}

Threads::Async<ShaderWarmUp::Result> ShaderWarmUp::start()
{
    if (isRunning())
    {
        auto refused = Threads::AsyncPromise<Result> {};
        refused.reject("the shader warm-up is already running");
        return refused.get();
    }

    worker.join();
    job->abandoned = true;
    job->promise.abandon();

    job = std::make_shared<Job>();
    job->onProgress = options.onProgress;
    job->state = State::recording;

    loadDxcBeforeTheWorker();
    ShaderLibraryCache::of(target).followBackendGeneration(target);
    RenderPipelineCache::follow(target);

    auto run =
        Run {job, recipes, &target, options.simulatedCompileTime, buildsPipelines()};

    if (Platform::hasThreads())
        worker.start(run);
    else
        Threads::callAsync(run);

    return job->promise.get();
}

void ShaderWarmUp::cancel()
{
    job->requestCancel();
}

bool ShaderWarmUp::isRunning() const
{
    const auto state = job->state.load();
    return state == State::recording || state == State::compiling;
}

ShaderWarmUp::Progress ShaderWarmUp::progress() const
{
    return job->progress();
}

Device& ShaderWarmUp::device() const
{
    return target;
}
} // namespace eacp::GPU
