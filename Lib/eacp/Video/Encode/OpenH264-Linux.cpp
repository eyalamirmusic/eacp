#include "OpenH264-Linux.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>

#include <codec_api.h>
#include <codec_ver.h>

#include <type_traits>

namespace eacp::Video
{
namespace
{
// Releases before 2.6 lay out SFrameBSInfo and SEncParamExt differently.
constexpr auto oldestCompatibleMinor = 6u;

static_assert(std::is_same_v<decltype(OpenH264Library::createEncoder),
                             decltype(&WelsCreateSVCEncoder)>);
static_assert(std::is_same_v<decltype(OpenH264Library::destroyEncoder),
                             decltype(&WelsDestroySVCEncoder)>);
static_assert(std::is_same_v<decltype(OpenH264Library::createDecoder),
                             decltype(&WelsCreateDecoder)>);
static_assert(std::is_same_v<decltype(OpenH264Library::destroyDecoder),
                             decltype(&WelsDestroyDecoder)>);

OpenH264LoadResult failedLoad(const std::string& path, const std::string& found)
{
    return {.library = {},
            .problem = Strings::format(
                "looked for OpenH264 {}.{} or a later {}.x in {} ({} names another "
                "file): {}",
                OPENH264_MAJOR,
                oldestCompatibleMinor,
                OPENH264_MAJOR,
                path,
                openH264PathVariable,
                found)};
}
} // namespace

bool isCompatibleOpenH264(const OpenH264Release& release)
{
    return release.major == OPENH264_MAJOR && release.minor >= oldestCompatibleMinor;
}

OpenH264LoadResult loadOpenH264()
{
    auto path = getEnvValue(openH264PathVariable);

    if (path.empty())
        path = openH264LibraryName;

    auto library = OpenH264Library {};

    if (!library.image.open(path))
        return failedLoad(path, library.image.lastError());

    auto& image = library.image;
    auto getVersion =
        image.findFunction<decltype(&WelsGetCodecVersion)>("WelsGetCodecVersion");
    library.createEncoder =
        image.findFunction<decltype(&WelsCreateSVCEncoder)>("WelsCreateSVCEncoder");
    library.destroyEncoder = image.findFunction<decltype(&WelsDestroySVCEncoder)>(
        "WelsDestroySVCEncoder");
    library.createDecoder =
        image.findFunction<decltype(&WelsCreateDecoder)>("WelsCreateDecoder");
    library.destroyDecoder =
        image.findFunction<decltype(&WelsDestroyDecoder)>("WelsDestroyDecoder");

    if (getVersion == nullptr || library.createEncoder == nullptr
        || library.destroyEncoder == nullptr || library.createDecoder == nullptr
        || library.destroyDecoder == nullptr)
        return failedLoad(path, "found a library without OpenH264's functions");

    auto version = getVersion();
    auto release =
        OpenH264Release {version.uMajor, version.uMinor, version.uRevision};

    if (!isCompatibleOpenH264(release))
        return failedLoad(path,
                          Strings::format("found version {}.{}.{}",
                                          release.major,
                                          release.minor,
                                          release.revision));

    return {.library = std::move(library), .problem = {}};
}

void logOpenH264Message(void*, int, const char* message)
{
    LOG("Video: OpenH264: ", Strings::trim(message));
}
} // namespace eacp::Video
