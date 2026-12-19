#pragma once

#include <eacp/GPU/Shader/Dxc.h>
#include <eacp/Network/OnlineResource/OnlineResource.h>

// The DXC release as Dxc::Options::locateLibrary, fetched through
// OnlineResource. Off Windows the locator finds nothing.
namespace eacp::GPU::Dxc
{
OnlineResource::Info releaseInfo();

// <per-user cache root>/eacp/DXC.
FilePath defaultDirectory();

// "arm64" or "x64".
std::string architectureFolder();

FilePath binaryDirectory(const FilePath& unpackedRelease);

// The locator returns the release's bin/<arch> folder. Main thread only; it
// throws off the main thread or when the fetch fails.
std::function<FilePath()>
    onlineResourceLocator(OnlineResource::Info info = releaseInfo(),
                          FilePath directory = defaultDirectory());

// setOptions({.enabled = true, .locateLibrary = onlineResourceLocator(...)}).
void enableFromOnlineResource(OnlineResource::Info info = releaseInfo(),
                              FilePath directory = defaultDirectory());

// Shaders compile through FXC until the release is on disk. Both callbacks run
// on the main thread, onDone once with load()'s Status.
void enableFromOnlineResourceAsync(
    std::function<void(const OnlineResource::Progress&)> onProgress =
        [](const OnlineResource::Progress&) {},
    std::function<void(const Status&)> onDone = [](const Status&) {},
    OnlineResource::Info info = releaseInfo(),
    FilePath directory = defaultDirectory());
} // namespace eacp::GPU::Dxc
