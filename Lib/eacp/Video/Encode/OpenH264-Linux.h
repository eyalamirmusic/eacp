#pragma once

#include <eacp/Core/Plugins/DynamicLibrary.h>

#include <optional>
#include <string>

class ISVCDecoder;
class ISVCEncoder;

namespace eacp::Video
{
constexpr auto openH264LibraryName = "libopenh264.so.8";

// Names the library file to open in place of openH264LibraryName.
constexpr auto openH264PathVariable = "EACP_OPENH264_LIBRARY";

struct OpenH264Release
{
    unsigned int major = 0;
    unsigned int minor = 0;
    unsigned int revision = 0;
};

// Whether a library of this release shares the ABI of the headers compiled in.
bool isCompatibleOpenH264(const OpenH264Release& release);

// Encoders and decoders must be destroyed before the OpenH264Library they came
// from.
struct OpenH264Library
{
    int (*createEncoder)(ISVCEncoder** encoder) = nullptr;
    void (*destroyEncoder)(ISVCEncoder* encoder) = nullptr;
    long (*createDecoder)(ISVCDecoder** decoder) = nullptr;
    void (*destroyDecoder)(ISVCDecoder* decoder) = nullptr;
    Plugins::DynamicLibrary image;
};

struct OpenH264LoadResult
{
    std::optional<OpenH264Library> library;

    // What was looked for and what was found, when there is no library.
    std::string problem;
};

OpenH264LoadResult loadOpenH264();

// A WelsTraceCallback.
void logOpenH264Message(void* context, int level, const char* message);
} // namespace eacp::Video
