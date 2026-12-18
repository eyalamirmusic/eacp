#include "DxcCompiler-Windows.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/ThreadUtils.h>
#include <eacp/Core/Utils/Singleton.h>

#include <d3dcompiler.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>

// dxcompiler.dll is loaded by path (DxcLibrary-Windows.h) and reached only
// through DxcCreateInstance, so nothing links dxcompiler.lib and a machine
// without the compiler builds and runs the same binary.

namespace eacp::GPU::Dxc
{
namespace
{
winrt::com_ptr<ID3DBlob> dxcCopyToBlob(IDxcBlob& object)
{
    winrt::com_ptr<ID3DBlob> blob;

    if (FAILED(D3DCreateBlob(object.GetBufferSize(), blob.put())))
        return nullptr;

    std::memcpy(
        blob->GetBufferPointer(), object.GetBufferPointer(), object.GetBufferSize());
    return blob;
}

// The process-wide state. Immortal, so the compiler is never unloaded under a
// static destructor that still compiles.
struct DxcRegistry
{
    Threads::Mutex mutex;
    Threads::ConditionVariable changed;

    Options options;
    State state = State::disabled;

    // Bumped by every setOptions, so a load the options were replaced under
    // keeps nothing it found.
    std::uint64_t generation = 0;
    std::optional<std::uint64_t> loadingThread;

    std::shared_ptr<const Detail::Compiler> compiler;
    FilePath directory;
    std::string version;
    std::string error;
    bool reportedReentry = false;

    std::atomic<int> compiledStages {0};
};

DxcRegistry& dxcRegistry()
{
    return Singleton::getImmortal<DxcRegistry>();
}

Status dxcStatusLocked(const DxcRegistry& registry)
{
    return {.state = registry.state,
            .version = registry.version,
            .directory = registry.directory,
            .error = registry.error,
            .compiledStages = registry.compiledStages.load()};
}

void dxcFailLocked(DxcRegistry& registry, std::string reason)
{
    LOG("DXC: not used, shaders compile through FXC: ", reason);

    registry.state = State::failed;
    registry.error = std::move(reason);
    registry.compiler = nullptr;
}

struct DxcLocated
{
    FilePath directory;
    std::shared_ptr<const Detail::Compiler> compiler;
    std::string error;
};

DxcLocated dxcLocateAndLoad(const Options& options)
{
    auto located = DxcLocated {};

    try
    {
        located.directory = options.locateLibrary();
    }
    catch (const std::exception& e)
    {
        located.error = Strings::concat("locateLibrary threw: ", e.what());
        return located;
    }
    catch (...)
    {
        located.error = "locateLibrary threw";
        return located;
    }

    if (located.directory.empty())
    {
        located.error = "locateLibrary found no compiler";
        return located;
    }

    auto compiler =
        std::make_shared<Detail::Compiler>(located.directory, options.arguments);

    if (compiler->isValid())
        located.compiler = std::move(compiler);
    else
        located.error = compiler->error();

    return located;
}

// Waits out a load running on another thread. A load running on this one is
// locateLibrary pumping the event loop into another compile, which can only
// be answered from where things stand.
bool dxcWaitForLoad(DxcRegistry& registry, Threads::ScopedLock& lock)
{
    while (registry.state == State::loading)
    {
        if (registry.loadingThread == Threads::currentThreadId())
            return false;

        registry.changed.wait(lock);
    }

    return true;
}

void dxcKeepLoadLocked(DxcRegistry& registry, DxcLocated located)
{
    registry.loadingThread = {};
    registry.directory = located.directory;

    if (located.compiler == nullptr)
        dxcFailLocked(registry, located.error);
    else
    {
        registry.state = State::loaded;
        registry.compiler = std::move(located.compiler);
        registry.version = registry.compiler->version();
        LOG("DXC: ", registry.version, " loaded from ", registry.directory.str());
    }

    registry.changed.notifyAll();
}

// A load the options were replaced under is dropped, and the new options are
// loaded or waited for in its place.
void dxcLoadLocked(DxcRegistry& registry, Threads::ScopedLock& lock)
{
    while (dxcWaitForLoad(registry, lock) && registry.state == State::notLoaded)
    {
        const auto generation = registry.generation;
        const auto options = registry.options;

        registry.state = State::loading;
        registry.loadingThread = Threads::currentThreadId();

        lock.unlock();
        auto located = dxcLocateAndLoad(options);
        lock.lock();

        if (generation == registry.generation)
        {
            dxcKeepLoadLocked(registry, std::move(located));
            return;
        }
    }
}
} // namespace

void setOptions(Options options)
{
    auto& registry = dxcRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};

    registry.state = options.enabled ? State::notLoaded : State::disabled;
    registry.options = std::move(options);
    ++registry.generation;
    registry.loadingThread = {};
    registry.compiler = nullptr;
    registry.directory = {};
    registry.version.clear();
    registry.error.clear();
    registry.reportedReentry = false;
    registry.changed.notifyAll();
}

Options getOptions()
{
    auto& registry = dxcRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    return registry.options;
}

bool isEnabled()
{
    auto& registry = dxcRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    return registry.options.enabled;
}

Status load()
{
    auto& registry = dxcRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    dxcLoadLocked(registry, lock);
    return dxcStatusLocked(registry);
}

Status status()
{
    auto& registry = dxcRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    return dxcStatusLocked(registry);
}

bool Detail::supportsShaderModel6(ID3D12Device* device)
{
    if (device == nullptr)
        return false;

    auto model = D3D12_FEATURE_DATA_SHADER_MODEL {D3D_SHADER_MODEL_6_0};

    if (FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))))
        return false;

    return model.HighestShaderModel >= D3D_SHADER_MODEL_6_0;
}

bool Detail::supportsRayQueries(ID3D12Device* device)
{
    if (device == nullptr)
        return false;

    auto options = D3D12_FEATURE_DATA_D3D12_OPTIONS5 {};

    if (FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_D3D12_OPTIONS5, &options, sizeof(options)))
        || options.RaytracingTier < D3D12_RAYTRACING_TIER_1_1)
        return false;

    auto model = D3D12_FEATURE_DATA_SHADER_MODEL {D3D_SHADER_MODEL_6_5};

    if (FAILED(device->CheckFeatureSupport(
            D3D12_FEATURE_SHADER_MODEL, &model, sizeof(model))))
        return false;

    return model.HighestShaderModel >= D3D_SHADER_MODEL_6_5;
}

// The device is asked first, so a device without Shader Model 6.0 never makes
// the locator run: on a machine that has never fetched the release, that would
// be a download for nothing.
std::shared_ptr<const Detail::Compiler> Detail::compilerFor(ID3D12Device* device)
{
    auto& registry = dxcRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};

    if (!registry.options.enabled || registry.state == State::failed)
        return nullptr;

    if (!supportsShaderModel6(device))
    {
        if (registry.state != State::loading)
            dxcFailLocked(registry,
                          "the D3D12 device does not support Shader Model 6.0");

        return nullptr;
    }

    dxcLoadLocked(registry, lock);

    if (registry.state == State::loading)
    {
        if (!registry.reportedReentry)
            LOG("DXC: a shader built while locateLibrary runs compiles through FXC");

        registry.reportedReentry = true;
        return nullptr;
    }

    if (registry.state != State::loaded)
        return nullptr;

    return registry.compiler;
}

winrt::com_ptr<ID3DBlob> Detail::compile(const Compiler& compiler,
                                         const std::string& source,
                                         const std::string& entry,
                                         std::string_view profile,
                                         ShaderStage stage,
                                         const Vector<ShaderDefine>& defines,
                                         CompilationInfo& messages)
{
    auto object = compiler.compile(source, entry, profile, stage, defines, messages);

    if (object == nullptr)
        return nullptr;

    ++dxcRegistry().compiledStages;
    return dxcCopyToBlob(*object);
}
} // namespace eacp::GPU::Dxc
