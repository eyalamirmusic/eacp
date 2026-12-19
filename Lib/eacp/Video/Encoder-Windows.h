#pragma once

#include <eacp/Core/Utils/WinInclude.h>

#include "Encoder.h"

#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include <eacp/Core/Threads/Mutex.h>

#include <cstdint>
#include <optional>

namespace eacp::Video
{

struct WindowsEncoder final : Encoder
{
    ~WindowsEncoder() override;

    bool begin(const FilePath& path, const EncoderSpec& spec) override;
    void appendImage(const Graphics::Image& image, double ptsSeconds) override;
    void appendAudio(const AudioBuffer& buffer, double ptsSeconds) override;
    bool acceptsAudio() const override;
    Threads::Async<void> finish() override;

    // `stride` in bytes. A source of another size than begin() opened is
    // cropped or padded with black.
    void appendBGRA(const std::uint8_t* rows,
                    int sourceWidth,
                    int sourceHeight,
                    int stride,
                    double ptsSeconds);

    bool configureStreams(const EncoderSpec& spec);
    bool configureAudioStream(const AudioSpec& spec);

    Microsoft::WRL::ComPtr<IMFSinkWriter> writer;
    DWORD streamIndex = 0;
    DWORD audioStreamIndex = 0;
    std::optional<AudioSpec> audioSpec;

    Threads::Mutex writeMutex;

    int width = 0;
    int height = 0;
    int fps = 60;
    bool comInitialized = false;
    bool mfStarted = false;

private:
    void writeVideoBuffer(IMFMediaBuffer* buffer, double ptsSeconds);
};

} // namespace eacp::Video
