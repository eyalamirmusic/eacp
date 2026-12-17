#include "DxcResource.h"

#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/ThreadUtils.h>

#include <stdexcept>

namespace eacp::GPU::Dxc
{
namespace
{
constexpr auto dxcReleaseTag = EACP_DXC_RELEASE_TAG;
constexpr auto dxcReleaseUrl = EACP_DXC_RELEASE_URL;

FilePath fetchRelease(const OnlineResource::Info& info, const FilePath& directory)
{
    if (!Threads::isMainThread())
        throw std::runtime_error {
            "the DXC release is fetched through OnlineResource, which runs on the "
            "main thread only, and the first shader was compiled on another; call "
            "Dxc::load() on the main thread before building shaders elsewhere"};

    auto result =
        OnlineResource::fetch({.info = info,
                               .directory = directory,
                               .freshness = OnlineResource::Freshness::trust});

    return binaryDirectory(result.path);
}

void enableUnpackedRelease(const FilePath& unpackedRelease)
{
    setOptions({.enabled = true,
                .locateLibrary = [folder = binaryDirectory(unpackedRelease)]
                { return folder; }});
}

std::string fetchFailure(const OnlineResource::Result& result)
{
    if (result.cancelled)
        return "the DXC release download was cancelled";

    return "the DXC release could not be fetched: " + result.error;
}

void enableFailedFetch(std::string reason)
{
    setOptions({.enabled = true,
                .locateLibrary = [reason = std::move(reason)]() -> FilePath
                { throw std::runtime_error {reason}; }});
}

// A copy already on disk is switched to at once, so a launch after the first
// compiles every shader through DXC. Called on Windows only.
[[maybe_unused]] void fetchReleaseAsync(
    std::function<void(const OnlineResource::Progress&)> onProgress,
    Callback finish,
    OnlineResource::Info info,
    FilePath directory)
{
    const auto trusted = OnlineResource::Freshness::trust;
    auto onDisk = OnlineResource {info, directory, trusted};

    if (onDisk.isAvailable())
    {
        enableUnpackedRelease(onDisk.path());
        Threads::callAsync(finish);
        return;
    }

    auto onFinished = [finish](const OnlineResource::Result& result)
    {
        if (result.ok)
            enableUnpackedRelease(result.path);
        else
            enableFailedFetch(fetchFailure(result));

        finish();
    };

    OnlineResource::fetchAsync({.info = std::move(info),
                                .directory = std::move(directory),
                                .freshness = trusted,
                                .onProgress = std::move(onProgress),
                                .onFinished = std::move(onFinished)});
}
} // namespace

OnlineResource::Info releaseInfo()
{
    return {.name = "DirectX Shader Compiler",
            .url = dxcReleaseUrl,
            .version = dxcReleaseTag};
}

FilePath defaultDirectory()
{
    return FilePath::appCacheDirectory("eacp", "DXC");
}

std::string architectureFolder()
{
    return std::string {Platform::architectureName()};
}

FilePath binaryDirectory(const FilePath& unpackedRelease)
{
    return unpackedRelease / "bin" / architectureFolder();
}

std::function<FilePath()> onlineResourceLocator(OnlineResource::Info info,
                                                FilePath directory)
{
    if constexpr (Platform::isWindows())
        return [release = std::move(info), folder = std::move(directory)]
        { return fetchRelease(release, folder); };
    else
        return [] { return FilePath {}; };
}

void enableFromOnlineResource(OnlineResource::Info info, FilePath directory)
{
    setOptions({.enabled = true,
                .locateLibrary =
                    onlineResourceLocator(std::move(info), std::move(directory))});
}

void enableFromOnlineResourceAsync(
    std::function<void(const OnlineResource::Progress&)> onProgress,
    std::function<void(const Status&)> onDone,
    OnlineResource::Info info,
    FilePath directory)
{
    auto finish = [onDone = std::move(onDone)] { onDone(load()); };

    if constexpr (Platform::isWindows())
        fetchReleaseAsync(std::move(onProgress),
                          std::move(finish),
                          std::move(info),
                          std::move(directory));
    else
    {
        setOptions({.enabled = true});
        Threads::callAsync(finish);
    }
}
} // namespace eacp::GPU::Dxc
