#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/WinInclude.h>

#include "Camera.h"

#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Capture.Frames.h>
#include <winrt/Windows.Media.Capture.h>
#include <winrt/Windows.Media.MediaProperties.h>

#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <limits>

struct __declspec(uuid("5b0d3235-4dba-4d44-865e-8f1d0e4fd04d"))
IMemoryBufferByteAccess : ::IUnknown
{
    virtual HRESULT __stdcall GetBuffer(uint8_t** value, uint32_t* capacity) = 0;
};

namespace eacp::Cameras
{
namespace capture = winrt::Windows::Media::Capture;
namespace frames = winrt::Windows::Media::Capture::Frames;
namespace imaging = winrt::Windows::Graphics::Imaging;
namespace enumeration = winrt::Windows::Devices::Enumeration;
namespace mediaprops = winrt::Windows::Media::MediaProperties;

namespace
{
constexpr auto timeSpanTicksPerSecond = 1e7;

double secondsOf(winrt::Windows::Foundation::TimeSpan span)
{
    return (double) span.count() / timeSpanTicksPerSecond;
}

void ensureApartment()
{
    try
    {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    }
    catch (const winrt::hresult_error&)
    {
    }
}

bool isUncompressedSubtype(const winrt::hstring& subtype)
{
    auto name = Strings::narrow(subtype);
    return Strings::equalsCaseInsensitive(name, "NV12")
           || Strings::equalsCaseInsensitive(name, "YUY2");
}

frames::MediaFrameFormat
    chooseUncompressedFormat(const frames::MediaFrameSource& source,
                             const CameraConfig& config)
{
    auto best = frames::MediaFrameFormat {nullptr};
    auto bestScore = std::numeric_limits<int>::max();

    for (auto const& format: source.SupportedFormats())
    {
        auto video = format.VideoFormat();

        if (video == nullptr || !isUncompressedSubtype(format.Subtype()))
            continue;

        auto score = std::abs((int) video.Width() - config.width)
                     + std::abs((int) video.Height() - config.height);

        if (score < bestScore)
        {
            bestScore = score;
            best = format;
        }
    }

    return best;
}
} // namespace

struct LatestFrame
{
    void set(const std::uint8_t* base, int width, int height, int stride)
    {
        auto lock = Threads::ScopedLock {mutex};

        data.resize(width * height * 4);
        auto rowBytes = width * 4;

        for (auto y = 0; y < height; ++y)
            std::memcpy(data.data() + y * rowBytes,
                        base + y * stride,
                        (std::size_t) rowBytes);

        frameWidth = width;
        frameHeight = height;
        ++sequence;
    }

    bool copyInto(FramePixels& out)
    {
        auto lock = Threads::ScopedLock {mutex};

        if (frameWidth <= 0 || sequence == out.sequence)
            return false;

        out.width = frameWidth;
        out.height = frameHeight;
        out.format = PixelFormat::BGRA8;
        out.data = data;
        out.sequence = sequence;
        return true;
    }

    Threads::Mutex mutex;
    Vector<std::uint8_t> data;
    int frameWidth = 0;
    int frameHeight = 0;
    std::uint64_t sequence = 0;
};

struct CaptureContext
{
    void setFrameArrived(Callback callbackToUse)
    {
        auto lock = Threads::ScopedLock {arrivedMutex};
        frameArrived = std::move(callbackToUse);
    }

    void notifyFrameArrived()
    {
        auto arrived = Callback {};

        {
            auto lock = Threads::ScopedLock {arrivedMutex};
            arrived = frameArrived;
        }

        arrived();
    }

    FrameCallback callback;
    LatestFrame latest;

    Threads::Mutex arrivedMutex;
    Callback frameArrived = [] {};
};

struct Camera::Native
{
    ~Native() { stop(); }

    void setFrameCallback(FrameCallback cb) { context.callback = std::move(cb); }

    bool start(const CameraConfig& config)
    {
        if (worker.isJoinable())
            return true;

        stopRequested.store(false);
        worker.start([this, config] { runCapture(config); });
        return true;
    }

    void runCapture(const CameraConfig& config)
    {
        ensureApartment();

        try
        {
            mediaCapture = capture::MediaCapture();

            auto settings = capture::MediaCaptureInitializationSettings();
            settings.StreamingCaptureMode(capture::StreamingCaptureMode::Video);
            settings.MemoryPreference(capture::MediaCaptureMemoryPreference::Cpu);
            settings.SharingMode(capture::MediaCaptureSharingMode::ExclusiveControl);

            if (config.deviceId.has_value())
                settings.VideoDeviceId(winrt::to_hstring(*config.deviceId));

            mediaCapture.InitializeAsync(settings).get();

            auto colorSource = frames::MediaFrameSource {nullptr};

            for (auto const& entry: mediaCapture.FrameSources())
            {
                auto source = entry.Value();

                if (source.Info().SourceKind()
                    == frames::MediaFrameSourceKind::Color)
                {
                    colorSource = source;
                    break;
                }
            }

            if (!colorSource)
                return;

            if (auto format = chooseUncompressedFormat(colorSource, config))
                colorSource.SetFormatAsync(format).get();

            reader = mediaCapture.CreateFrameReaderAsync(colorSource).get();
            reader.AcquisitionMode(
                frames::MediaFrameReaderAcquisitionMode::Realtime);
            frameToken = reader.FrameArrived([this](auto const& sender, auto const&)
                                             { onFrame(sender); });

            if (reader.StartAsync().get()
                != frames::MediaFrameReaderStartStatus::Success)
            {
                running.store(false);
                reader = nullptr;
                mediaCapture = nullptr;
                return;
            }

            running.store(true);
        }
        catch (const winrt::hresult_error&)
        {
            running.store(false);
            reader = nullptr;
            mediaCapture = nullptr;
            return;
        }

        {
            auto lock = Threads::ScopedLock {stopMutex};
            stopCondition.wait(lock, [this] { return stopRequested.load(); });
        }

        try
        {
            if (reader)
            {
                if (frameToken)
                    reader.FrameArrived(frameToken);

                reader.StopAsync().get();
            }
        }
        catch (const winrt::hresult_error&)
        {
        }

        reader = nullptr;
        mediaCapture = nullptr;
        running.store(false);
    }

    void onFrame(const frames::MediaFrameReader& sender)
    {
        auto frame = sender.TryAcquireLatestFrame();

        if (!frame)
            return;

        auto videoFrame = frame.VideoMediaFrame();

        if (!videoFrame)
            return;

        auto bitmap = videoFrame.SoftwareBitmap();

        if (!bitmap)
            return;

        if (bitmap.BitmapPixelFormat() != imaging::BitmapPixelFormat::Bgra8)
            bitmap = imaging::SoftwareBitmap::Convert(
                bitmap, imaging::BitmapPixelFormat::Bgra8);

        auto width = bitmap.PixelWidth();
        auto height = bitmap.PixelHeight();

        auto buffer = bitmap.LockBuffer(imaging::BitmapBufferAccessMode::Read);
        auto plane = buffer.GetPlaneDescription(0);
        auto reference = buffer.CreateReference();

        std::uint8_t* bytes = nullptr;
        std::uint32_t capacity = 0;
        auto access = reference.as<IMemoryBufferByteAccess>();

        if (FAILED(access->GetBuffer(&bytes, &capacity)) || bytes == nullptr)
            return;

        const auto* base = bytes + plane.StartIndex;
        auto stride = (int) plane.Stride;

        auto timestampSeconds = 0.0;
        auto relative = frame.SystemRelativeTime();

        if (relative)
            timestampSeconds = secondsOf(relative.Value());

        context.latest.set(base, width, height, stride);
        context.notifyFrameArrived();

        if (context.callback)
        {
            auto cameraFrame = CameraFrame(width,
                                           height,
                                           PixelFormat::BGRA8,
                                           stride,
                                           timestampSeconds,
                                           base,
                                           nullptr);
            context.callback(cameraFrame);
        }
    }

    void stop()
    {
        if (!worker.isJoinable())
            return;

        {
            auto lock = Threads::ScopedLock {stopMutex};
            stopRequested.store(true);
        }

        stopCondition.notifyAll();
        worker.join();
        running.store(false);
    }

    CaptureContext context;
    capture::MediaCapture mediaCapture {nullptr};
    frames::MediaFrameReader reader {nullptr};
    winrt::event_token frameToken {};
    Threads::Thread worker {{.name = "Camera Capture"}};
    Threads::Mutex stopMutex;
    Threads::ConditionVariable stopCondition;
    std::atomic<bool> running {false};
    std::atomic<bool> stopRequested {false};
};

Camera::Camera()
    : impl()
{
}

Camera::~Camera() = default;

Vector<CameraDevice> Camera::devices()
{
    auto result = Vector<CameraDevice> {};

    auto worker = Threads::Thread(
        [&result]
        {
            ensureApartment();

            try
            {
                auto found = enumeration::DeviceInformation::FindAllAsync(
                                 enumeration::DeviceClass::VideoCapture)
                                 .get();

                for (auto const& device: found)
                {
                    auto info = CameraDevice {};
                    info.id = Strings::narrow(device.Id());
                    info.name = Strings::narrow(device.Name());
                    info.isFrontFacing = false;
                    result.push_back(std::move(info));
                }
            }
            catch (...)
            {
            }
        },
        {.name = "Camera Enumerate"});

    worker.join();

    return result;
}

Vector<CameraFormat> Camera::supportedFormats(const CameraDevice&)
{
    return {};
}

PermissionStatus Camera::permissionStatus()
{
    return PermissionStatus::Granted;
}

void Camera::requestPermission(std::function<void(bool)> onResult)
{
    Threads::callAsync(
        [onResult]
        {
            if (onResult)
                onResult(true);
        });
}

void Camera::setFrameCallback(FrameCallback callback)
{
    impl->setFrameCallback(std::move(callback));
}

void Camera::setFrameArrivedCallback(Callback callback)
{
    if (!callback)
        callback = [] {};

    impl->context.setFrameArrived(std::move(callback));
}

bool Camera::start(const CameraConfig& config)
{
    return impl->start(config);
}

void Camera::stop()
{
    impl->stop();
}

bool Camera::isRunning() const
{
    return impl->running.load();
}

void* Camera::nativeSession() const
{
    return nullptr;
}

void* Camera::acquireLatestPixelBuffer()
{
    return nullptr;
}

void Camera::releasePixelBuffer(void*) {}

bool Camera::copyLatestFrame(FramePixels& out)
{
    return impl->context.latest.copyInto(out);
}
} // namespace eacp::Cameras
