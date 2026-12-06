#pragma once

#include <CoreVideo/CoreVideo.h>

namespace eacp::Apple
{
class PixelBufferLock
{
public:
    explicit PixelBufferLock(CVPixelBufferRef bufferToLock,
                             CVPixelBufferLockFlags flagsToUse = 0) noexcept
        : buffer(bufferToLock)
        , flags(flagsToUse)
    {
        CVPixelBufferLockBaseAddress(buffer, flags);
    }

    ~PixelBufferLock() { CVPixelBufferUnlockBaseAddress(buffer, flags); }

    PixelBufferLock(const PixelBufferLock&) = delete;
    PixelBufferLock& operator=(const PixelBufferLock&) = delete;

    void* baseAddress() const noexcept
    {
        return CVPixelBufferGetBaseAddress(buffer);
    }

private:
    CVPixelBufferRef buffer;
    CVPixelBufferLockFlags flags;
};

inline PixelBufferLock lockForReading(CVPixelBufferRef buffer) noexcept
{
    return PixelBufferLock {buffer, kCVPixelBufferLock_ReadOnly};
}
} // namespace eacp::Apple
