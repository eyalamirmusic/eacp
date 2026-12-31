#pragma once

#include "I420Frame-Linux.h"
#include "OpenH264-Linux.h"
#include "../Encoder.h"

#include <cstdint>
#include <memory>
#include <optional>

namespace eacp::Video
{
struct EncodedPicture
{
    // Annex B, ready for Mp4Muxer::appendVideo. Valid until the next encode().
    Span<const std::uint8_t> accessUnit;
    bool keyframe = false;
};

struct H264EncoderDestroyer
{
    void operator()(ISVCEncoder* encoder) const;

    void (*destroyEncoder)(ISVCEncoder* encoder) = nullptr;
};

using H264EncoderHandle = std::unique_ptr<ISVCEncoder, H264EncoderDestroyer>;

// One access unit out per picture in, in order. Not thread-safe.
class H264Encoder
{
public:
    H264Encoder() = default;
    H264Encoder(const H264Encoder&) = delete;
    H264Encoder& operator=(const H264Encoder&) = delete;

    // Whether there is an OpenH264 here that creates encoders. Any thread.
    static bool isAvailable();

    // Odd sizes round down to even. False, with the reason logged, when OpenH264
    // is missing or refuses the spec.
    bool begin(const VideoSpec& spec);

    // At least width() x height() pixels, opaque or composited over black. Times
    // rise from picture to picture. Nothing, with the reason logged, on failure;
    // the encoder takes no more pictures after one.
    std::optional<EncodedPicture>
        encode(const std::uint8_t* bgra, int bytesPerRow, double seconds);

    // The picture must be width() x height().
    std::optional<EncodedPicture> encode(const I420Frame& picture, double seconds);

    // Makes the next picture a keyframe.
    void requestKeyframe();

    bool isRunning() const { return encoder != nullptr; }
    int width() const { return converted.width; }
    int height() const { return converted.height; }

private:
    std::optional<EncodedPicture> fail(const std::string& reason);

    std::optional<OpenH264Library> library;
    H264EncoderHandle encoder;
    I420Frame converted;
    Vector<std::uint8_t> accessUnit;
};
} // namespace eacp::Video
