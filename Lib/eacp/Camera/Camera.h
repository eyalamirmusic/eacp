#pragma once

#include <eacp/Core/Utils/Common.h>

namespace eacp::Graphics
{
class Image;
}

namespace eacp::Cameras
{
enum class PixelFormat
{
    BGRA8,
    NV12 // A luma plane, then a half-height interleaved CbCr plane.
};

enum class YuvMatrix
{
    BT601,
    BT709
};

// Android reports Denied for anything not yet granted.
enum class PermissionStatus
{
    Granted,
    Denied,
    NotDetermined,
    Restricted
};

// `id` is stable: pass it back as CameraConfig::deviceId.
struct CameraDevice
{
    std::string id;
    std::string name;
    bool isFrontFacing = false;
};

struct CameraFormat
{
    int width = 0;
    int height = 0;
    double maxFrameRate = 0.0;
    PixelFormat pixelFormat = PixelFormat::BGRA8;
};

// An unset deviceId is the system default; the size and rate are advisory.
struct CameraConfig
{
    std::optional<std::string> deviceId;
    int width = 1280;
    int height = 720;
    double frameRate = 30.0;
    PixelFormat pixelFormat = PixelFormat::BGRA8;
    bool discardLateFrames = true;
};

// A non-owning view: data() and nativeBuffer() are valid only during the callback.
class CameraFrame
{
public:
    CameraFrame(int width,
                int height,
                PixelFormat format,
                int bytesPerRow,
                double timestampSeconds,
                const std::uint8_t* data,
                void* nativeBuffer,
                int rotationDegrees = 0,
                YuvMatrix yuvMatrix = YuvMatrix::BT601,
                bool fullRangeYuv = true);

    constexpr int width() const { return frameWidth; }
    constexpr int height() const { return frameHeight; }
    constexpr PixelFormat format() const { return pixelFormat; }
    constexpr int bytesPerRow() const { return rowBytes; }
    constexpr double timestampSeconds() const { return timestamp; }

    // Clockwise quarter turn that shows the frame upright; 0 except on Android.
    constexpr int rotationDegrees() const { return rotation; }

    constexpr YuvMatrix yuvMatrix() const { return matrix; }
    constexpr bool fullRangeYuv() const { return fullRange; }

    // Rows bytesPerRow apart, possibly padded; null when unmapped.
    constexpr const std::uint8_t* data() const { return pixels; }

    // Null for BGRA8.
    const std::uint8_t* chromaPlane() const;

    // CVPixelBufferRef on Apple; null where the backend has none.
    constexpr void* nativeBuffer() const { return buffer; }

    // Packed RGBA, not rotated; empty when the frame has no readable pixels.
    Graphics::Image toImage() const;

    // Reuses `reuse`'s storage; leaves it empty on an unreadable frame.
    void toImage(Graphics::Image& reuse) const;

private:
    int frameWidth = 0;
    int frameHeight = 0;
    PixelFormat pixelFormat = PixelFormat::BGRA8;
    int rowBytes = 0;
    double timestamp = 0.0;
    const std::uint8_t* pixels = nullptr;
    void* buffer = nullptr;
    int rotation = 0;
    YuvMatrix matrix = YuvMatrix::BT601;
    bool fullRange = true;
};

// Called on the background capture thread, not the main thread.
using FrameCallback = std::function<void(const CameraFrame&)>;

// Tightly packed, stride width * 4 (BGRA8) or width (NV12).
struct FramePixels
{
    int width = 0;
    int height = 0;
    PixelFormat format = PixelFormat::BGRA8;
    Vector<std::uint8_t> data;
    std::uint64_t sequence = 0;
    int rotationDegrees = 0;
    YuvMatrix yuvMatrix = YuvMatrix::BT601;
    bool fullRangeYuv = true;
};

class Camera
{
public:
    Camera();
    ~Camera();

    Camera(const Camera&) = delete;
    Camera& operator=(const Camera&) = delete;

    static Vector<CameraDevice> devices();

    // Empty when the device can't be queried.
    static Vector<CameraFormat> supportedFormats(const CameraDevice& device);

    static PermissionStatus permissionStatus();

    // onResult runs on the main thread.
    static void requestPermission(std::function<void(bool)> onResult);

    // Before start(). {} clears it.
    void setFrameCallback(FrameCallback callback);

    // Runs on the capture thread; may be reassigned while running. {} clears it.
    void setFrameArrivedCallback(Callback callback);

    // Returns before frames arrive; false when the device can't be opened.
    bool start(const CameraConfig& config = {});
    void stop();
    bool isRunning() const;

    // AVCaptureSession* on Apple; null when not running.
    void* nativeSession() const;

    // Thread-safe. Retained: hand it back to releasePixelBuffer. Null before a frame.
    void* acquireLatestPixelBuffer();

    static void releasePixelBuffer(void* buffer);

    // Thread-safe. False when nothing newer than out.sequence.
    bool copyLatestFrame(FramePixels& out);

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::Cameras
