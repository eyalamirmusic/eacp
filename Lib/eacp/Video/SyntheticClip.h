#pragma once

#include "Audio.h"

#include <eacp/Core/Utils/FilePath.h>
#include <eacp/Graphics/Primitives/Primitives.h>

#include <optional>

namespace eacp::Video
{
struct SyntheticClipOptions
{
    int width = 1920;
    int height = 1080;
    int fps = 30;
    double duration = 10.0;

    // Bits per second; 0 lets the encoder choose.
    int bitrate = 0;

    std::optional<AudioSpec> audio;

    bool operator==(const SyntheticClipOptions&) const = default;
};

Graphics::Color syntheticFrameColor(int index);

int syntheticFrameCount(const SyntheticClipOptions& options);

// Main thread only: pumps the event loop until the file is written.
bool writeSyntheticClip(const FilePath& path,
                        const SyntheticClipOptions& options = {});

// Returns an empty path if the clip could not be produced.
FilePath cachedSyntheticClip(const SyntheticClipOptions& options = {});
} // namespace eacp::Video
