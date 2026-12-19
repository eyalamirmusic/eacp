#pragma once

#include "../Pipeline/RenderPipeline.h"
#include "../Shader/CompilationInfo.h"
#include "../Shader/ShaderSource.h"
#include "Forward.h"
#include "ShaderTypeName.h"

#include <eacp/Core/Threads/Async.h>
#include <eacp/Core/Threads/Thread.h>

#include <concepts>
#include <memory>
#include <optional>
#include <typeinfo>

namespace eacp::GPU
{
class Device;
class ShaderLibrary;
struct ShaderSetDefinition;

template <typename Shader>
concept HasShaderSource = requires(const Shader& shader) {
    { shader.source() } -> std::convertible_to<const ShaderSource&>;
};

template <typename Shader>
concept PreparesRenderPipeline =
    HasShaderSource<Shader>
    && requires(Shader& shader,
                const RenderPipelineDescriptor& descriptor,
                const ShaderLibrary& library) {
           shader.prepare(descriptor);
           { shader.pipeline().isValid() } -> std::convertible_to<bool>;
           {
               shader.pipelineDescriptorFor(descriptor, library)
           } -> std::convertible_to<std::optional<RenderPipelineDescriptor>>;
       };

// Shaders are constructed on a worker thread, so their constructors must not
// touch a device. Add before start(); destroy on the main thread.
class ShaderWarmUp
{
public:
    enum class State
    {
        idle,
        recording,
        compiling,
        done,
        cancelled,
        failed
    };

    struct Progress
    {
        bool isFinished() const;

        State state = State::idle;

        // total is 0 until recording is over.
        int completed = 0;
        int total = 0;

        float fraction = 0.f;

        // Empty between shaders.
        std::string current;
    };

    struct Failure
    {
        std::string name;
        CompilationInfo compilation;
    };

    struct Timing
    {
        std::string name;
        Time::MS compile {0};
    };

    struct Result
    {
        bool succeeded() const;

        int total = 0;

        int compiled = 0;

        int alreadyCached = 0;

        int precompiled = 0;

        int pipelines = 0;

        Vector<Failure> failures;

        Vector<Timing> timings;

        bool cancelled = false;
        Time::MS elapsed {0};

        Time::MS recording {0};
    };

    struct Options
    {
        // On the main thread after each shader, and once more at the end.
        std::function<void(const Progress&)> onProgress = [](const Progress&) {};

        // A delay per shader, for debugging a progress screen.
        Time::MS simulatedCompileTime {0};
    };

    // Called on the worker.
    using SourceSink =
        std::function<void(const std::string& name, const ShaderSource& source)>;
    using Recipe = std::function<void(const SourceSink& sink)>;
    using GraphSource = std::function<void(const ShaderGraphVisitor& visitor)>;

    // deviceToUse must outlive this.
    ShaderWarmUp();
    explicit ShaderWarmUp(const Options& optionsToUse);
    explicit ShaderWarmUp(Device& deviceToUse);
    ShaderWarmUp(Device& deviceToUse, const Options& optionsToUse);
    ~ShaderWarmUp();

    ShaderWarmUp(const ShaderWarmUp&) = delete;
    ShaderWarmUp& operator=(const ShaderWarmUp&) = delete;

    // Built on the worker from a copy of args.
    template <HasShaderSource Shader, typename... Args>
    ShaderWarmUp& add(const Args&... args)
    {
        return addNamed<Shader>(getShaderTypeName(typeid(Shader)), args...);
    }

    template <HasShaderSource Shader, typename... Args>
    ShaderWarmUp& addNamed(const std::string& name, const Args&... args)
    {
        auto record = [name, args...](const SourceSink& sink)
        { sink(name, static_cast<const ShaderSource&>(Shader(args...).source())); };

        return addRecipe(record);
    }

    // Pass the descriptor the app will prepare() with; only the default
    // overrides' pipeline is built.
    template <PreparesRenderPipeline Shader, typename... Args>
    ShaderWarmUp& addWithPipeline(const RenderPipelineDescriptor& pipeline,
                                  const Args&... args)
    {
        return addNamedWithPipeline<Shader>(
            getShaderTypeName(typeid(Shader)), pipeline, args...);
    }

    template <PreparesRenderPipeline Shader, typename... Args>
    ShaderWarmUp& addNamedWithPipeline(const std::string& name,
                                       const RenderPipelineDescriptor& pipeline,
                                       const Args&... args)
    {
        auto record = [name, pipeline, args...](const RecordedSink& sink)
        {
            auto shader = std::make_shared<Shader>(args...);

            auto prepare = [shader, pipeline]
            {
                shader->prepare(pipeline);
                return shader->pipeline().isValid();
            };

            auto describe = [shader, pipeline](const ShaderLibrary& library)
            {
                return std::optional<RenderPipelineDescriptor> {
                    shader->pipelineDescriptorFor(pipeline, library)};
            };

            sink(Recorded {name, shader->source(), prepare, describe, true});
        };

        return addRecorded(record);
    }

    // True on Metal and D3D12 for a warm-up on Device::shared().
    bool buildsPipelines() const;

    ShaderWarmUp& add(const std::string& name, const ShaderSource& source);

    // Runs the set on the worker: do not run it elsewhere meanwhile.
    ShaderWarmUp& add(const ShaderSetDefinition& set,
                      const std::string& name = "set");

    ShaderWarmUp& addRegisteredSets();

    ShaderWarmUp& addGraphs(const std::string& name, const GraphSource& graphs);

    ShaderWarmUp& addRecipe(const Recipe& recipe);

    // Resolves once on the main thread, unless destroyed first.
    Threads::Async<Result> start();

    // The shader in flight still finishes.
    void cancel();

    bool isRunning() const;

    // From any thread.
    Progress progress() const;

    Device& device() const;

private:
    using PipelineDescription =
        std::function<std::optional<RenderPipelineDescriptor>(
            const ShaderLibrary& library)>;

    struct Recorded
    {
        std::string name;
        ShaderSource source;
        std::function<bool()> preparePipeline = [] { return true; };
        PipelineDescription describePipeline = [](const ShaderLibrary&)
        { return std::optional<RenderPipelineDescriptor> {}; };
        bool hasPipeline = false;
    };

    using RecordedSink = std::function<void(const Recorded& recorded)>;
    using RecordedRecipe = std::function<void(const RecordedSink& sink)>;

    ShaderWarmUp& addRecorded(const RecordedRecipe& recipe);

    struct Job;
    struct Run;

    Device& target;
    Options options;
    Vector<RecordedRecipe> recipes;
    std::shared_ptr<Job> job;
    Threads::Thread worker {Threads::ThreadOptions {.name = "EACP Shader WarmUp"}};
};
} // namespace eacp::GPU
