#include "Camera.h"

#include "V4l2Device-Linux.h"
#include "V4l2Frames-Linux.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Time.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <poll.h>
#include <sys/mman.h>

namespace eacp::Cameras
{
namespace
{
constexpr auto wantedBufferCount = 4u;
constexpr auto fewestBuffers = 2u;
constexpr auto mostBuffers = 32u;
constexpr auto mostConsecutiveErrors = 30;

struct MappedBuffer
{
    MappedBuffer(int fd, std::uint32_t offset, std::uint32_t bytes)
        : address(V4l2::system().map(fd, offset, bytes))
        , size(bytes)
    {
    }

    ~MappedBuffer()
    {
        if (isValid())
            ::munmap(address, size);
    }

    MappedBuffer(const MappedBuffer&) = delete;
    MappedBuffer& operator=(const MappedBuffer&) = delete;

    bool isValid() const { return address != MAP_FAILED; }

    void* address;
    std::size_t size;
};

struct LatestFrame
{
    // Swaps, so `frame` keeps the previous storage; the returned pixels stay
    // valid until the next publish.
    const std::uint8_t* publish(V4l2::PackedFrame& frame)
    {
        auto lock = Threads::ScopedLock {mutex};

        std::swap(latest.pixels, frame.pixels);
        latest.width = frame.width;
        latest.height = frame.height;
        latest.format = frame.format;
        latest.encoding = frame.encoding;
        ++sequence;
        return latest.pixels.data();
    }

    bool copyInto(FramePixels& out)
    {
        auto lock = Threads::ScopedLock {mutex};

        if (latest.width <= 0 || sequence == out.sequence)
            return false;

        out.width = latest.width;
        out.height = latest.height;
        out.format = latest.format;
        out.data = latest.pixels;
        out.sequence = sequence;
        out.rotationDegrees = 0;
        out.yuvMatrix = latest.encoding.matrix;
        out.fullRangeYuv = latest.encoding.fullRange;
        return true;
    }

    void clear()
    {
        auto lock = Threads::ScopedLock {mutex};
        latest.width = 0;
        latest.height = 0;
    }

    Threads::Mutex mutex;
    V4l2::PackedFrame latest;
    std::uint64_t sequence = 0;
};

struct CaptureContext
{
    void setFrameArrived(const Callback& callbackToUse)
    {
        auto lock = Threads::ScopedLock {callbacksMutex};
        frameArrived = callbackToUse;
    }

    void setFrameCallback(const FrameCallback& callbackToUse)
    {
        auto lock = Threads::ScopedLock {callbacksMutex};
        frameCallback = callbackToUse;
    }

    void notifyFrameArrived()
    {
        auto arrived = Callback {};

        {
            auto lock = Threads::ScopedLock {callbacksMutex};
            arrived = frameArrived;
        }

        arrived();
    }

    void deliver(const CameraFrame& frame)
    {
        auto callback = FrameCallback {};

        {
            auto lock = Threads::ScopedLock {callbacksMutex};
            callback = frameCallback;
        }

        callback(frame);
    }

    LatestFrame latest;

    Threads::Mutex callbacksMutex;
    Callback frameArrived = [] {};
    FrameCallback frameCallback = [](const CameraFrame&) {};
};

std::string lastError()
{
    return std::strerror(errno);
}

double timestampOf(const v4l2_buffer& buffer)
{
    auto clock = buffer.flags & V4L2_BUF_FLAG_TIMESTAMP_MASK;

    if (clock != V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC)
        return Time::Instant::now().secondsSinceClockEpoch();

    return (double) buffer.timestamp.tv_sec
           + (double) buffer.timestamp.tv_usec * 1.0e-6;
}

// One open, streaming device. Closing it releases the camera.
class CaptureStream
{
public:
    ~CaptureStream()
    {
        if (isStreaming)
        {
            auto type = (int) V4L2_BUF_TYPE_VIDEO_CAPTURE;
            V4l2::control(fd.get(), VIDIOC_STREAMOFF, &type);
        }
    }

    bool open(const CameraConfig& config)
    {
        auto node = V4l2::findNode(config.deviceId);

        if (!node.has_value())
            return fail("no such camera");

        fd = V4l2::openNode(node->path);

        if (!fd)
            return fail("cannot open " + node->path + ": " + lastError());

        if (!V4l2::isCamera(fd.get()))
            return fail(node->path + " delivers no video this can read");

        if (!chooseMode(config) || !mapBuffers())
            return false;

        auto type = (int) V4L2_BUF_TYPE_VIDEO_CAPTURE;

        if (V4l2::control(fd.get(), VIDIOC_STREAMON, &type) != 0)
            return fail("cannot start streaming: " + lastError());

        isStreaming = true;
        return true;
    }

    int descriptor() const { return fd.get(); }

    enum class Result
    {
        Frame,
        Damaged,
        NoFrame,
        Lost
    };

    // The newest ready frame, or the oldest where every one is wanted.
    Result take(bool onlyNewest, v4l2_buffer& taken)
    {
        auto best = Result::NoFrame;
        auto attempts = onlyNewest ? buffers.size() : 1;

        for (auto attempt = 0; attempt < attempts; ++attempt)
        {
            auto next = v4l2_buffer {};
            auto result = dequeue(next);

            if (result == Result::Lost)
                return Result::Lost;

            if (result == Result::NoFrame)
                break;

            if (result == Result::Damaged)
            {
                best = best == Result::Frame ? best : Result::Damaged;
                continue;
            }

            if (best == Result::Frame && !giveBack(taken))
                return Result::Lost;

            taken = next;
            best = Result::Frame;
        }

        return best;
    }

    bool giveBack(const v4l2_buffer& taken) { return enqueue(taken.index); }

    // Valid until the buffer is given back.
    V4l2::RawFrame frameIn(const v4l2_buffer& taken) const
    {
        const auto& buffer = *buffers[(int) taken.index];
        auto bytes = std::min((std::size_t) taken.bytesused, buffer.size);

        auto frame = layout;
        frame.data = {static_cast<const std::uint8_t*>(buffer.address), (int) bytes};
        return frame;
    }

private:
    static bool fail(const std::string& reason)
    {
        LOG("Camera: ", reason);
        return false;
    }

    bool chooseMode(const CameraConfig& config)
    {
        auto wantedSize = V4l2::FrameSize {config.width, config.height};
        auto modes = V4l2::readModes(fd.get(), {&wantedSize, 1});

        for (const auto& mode: V4l2::rankModes(modes, config))
        {
            if (applyMode(mode.fourcc, mode.size))
            {
                applyFrameRate(config.frameRate);
                return true;
            }

            if (errno == EBUSY)
                return fail("another program is using the camera");
        }

        return modes.empty() ? keepCurrentMode(config) : fail("no usable mode");
    }

    bool keepCurrentMode(const CameraConfig& config)
    {
        auto format = v4l2_format {};
        format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

        if (V4l2::control(fd.get(), VIDIOC_G_FMT, &format) != 0
            || !applyMode(format.fmt.pix.pixelformat,
                          {(int) format.fmt.pix.width, (int) format.fmt.pix.height}))
            return fail(errno == EBUSY ? "another program is using the camera"
                                       : "no usable mode");

        applyFrameRate(config.frameRate);
        return true;
    }

    bool applyMode(std::uint32_t fourcc, V4l2::FrameSize size)
    {
        auto format = v4l2_format {};
        format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        format.fmt.pix.pixelformat = fourcc;
        format.fmt.pix.width = (std::uint32_t) size.width;
        format.fmt.pix.height = (std::uint32_t) size.height;
        format.fmt.pix.field = V4L2_FIELD_ANY;

        errno = 0;
        return V4l2::control(fd.get(), VIDIOC_S_FMT, &format) == 0
               && V4l2::describeRawFrame(format.fmt.pix, layout);
    }

    void applyFrameRate(double frameRate)
    {
        constexpr auto fractionScale = 1000.0;

        if (!(frameRate >= 1.0) || frameRate > 1000.0)
            return;

        auto parameters = v4l2_streamparm {};
        parameters.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        parameters.parm.capture.timeperframe = {
            (std::uint32_t) fractionScale,
            (std::uint32_t) std::lround(frameRate * fractionScale)};
        V4l2::control(fd.get(), VIDIOC_S_PARM, &parameters);
    }

    bool mapBuffers()
    {
        auto request = v4l2_requestbuffers {};
        request.count = wantedBufferCount;
        request.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        request.memory = V4L2_MEMORY_MMAP;

        if (V4l2::control(fd.get(), VIDIOC_REQBUFS, &request) != 0)
            return fail(errno == EBUSY ? "another program is using the camera"
                                       : "no buffers: " + lastError());

        if (request.count < fewestBuffers || request.count > mostBuffers)
            return fail("unusable buffer count");

        for (auto index = 0u; index < request.count; ++index)
        {
            auto buffer = describeBuffer(index);

            if (V4l2::control(fd.get(), VIDIOC_QUERYBUF, &buffer) != 0)
                return fail("cannot describe a buffer: " + lastError());

            auto& mapped =
                buffers.createNew(fd.get(), buffer.m.offset, buffer.length);

            if (!mapped.isValid() || !enqueue(index))
                return fail("cannot map a buffer: " + lastError());
        }

        return true;
    }

    static v4l2_buffer describeBuffer(std::uint32_t index)
    {
        auto buffer = v4l2_buffer {};
        buffer.index = index;
        buffer.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buffer.memory = V4L2_MEMORY_MMAP;
        return buffer;
    }

    bool enqueue(std::uint32_t index)
    {
        auto buffer = describeBuffer(index);
        return V4l2::control(fd.get(), VIDIOC_QBUF, &buffer) == 0;
    }

    Result dequeue(v4l2_buffer& buffer)
    {
        buffer = describeBuffer(0);

        if (V4l2::control(fd.get(), VIDIOC_DQBUF, &buffer) == 0)
        {
            consecutiveErrors = 0;

            if (buffer.index >= (std::uint32_t) buffers.size())
                return Result::Lost;

            if ((buffer.flags & V4L2_BUF_FLAG_ERROR) == 0)
                return Result::Frame;

            return enqueue(buffer.index) ? Result::Damaged : Result::Lost;
        }

        if (Posix::wouldBlock(errno))
            return Result::NoFrame;

        auto isTransient = errno == EIO;
        return isTransient && ++consecutiveErrors < mostConsecutiveErrors
                   ? Result::Damaged
                   : Result::Lost;
    }

    Posix::UniqueFd fd;
    OwnedVector<MappedBuffer> buffers;
    V4l2::RawFrame layout;
    bool isStreaming = false;
    int consecutiveErrors = 0;
};
} // namespace

struct Camera::Native
{
    ~Native() { stop(); }

    bool start(const CameraConfig& config)
    {
        if (running.load())
            return true;

        if (isCaptureThread())
            return false;

        worker.join();
        wake.drain();
        stopRequested.store(false);

        if (!wake.isValid())
            return false;

        stream = std::make_unique<CaptureStream>();

        if (!stream->open(config))
        {
            stream.reset();
            return false;
        }

        running.store(true);
        worker.start(
            [this, config]
            {
                capture(config);
                stream.reset();
            });
        return true;
    }

    void stop()
    {
        stopRequested.store(true);
        running.store(false);
        wake.signal();

        if (!isCaptureThread())
            worker.join();

        context.latest.clear();
    }

    bool isCaptureThread() const
    {
        return worker.isJoinable() && worker.isCurrentThread();
    }

    void capture(const CameraConfig& config)
    {
        while (!stopRequested.load())
        {
            if (waitForFrame() && deliverNext(config))
                continue;

            if (!stopRequested.load())
            {
                LOG("Camera: the device stopped delivering; stopping");
                running.store(false);
            }

            return;
        }
    }

    bool waitForFrame()
    {
        pollfd watched[] = {{stream->descriptor(), POLLIN, 0},
                            {wake.readFd(), POLLIN, 0}};

        if (Posix::retryOnEintr([&] { return ::poll(watched, 2, -1); }) < 0)
            return false;

        deviceFailed = (watched[0].revents & (POLLERR | POLLHUP | POLLNVAL)) != 0;
        return true;
    }

    // False once the device is gone.
    bool deliverNext(const CameraConfig& config)
    {
        if (stopRequested.load())
            return true;

        auto taken = v4l2_buffer {};
        auto result = stream->take(config.discardLateFrames, taken);

        if (result == CaptureStream::Result::NoFrame)
            return !deviceFailed;

        if (result != CaptureStream::Result::Frame)
            return result == CaptureStream::Result::Damaged;

        auto isReadable =
            converter.convert(stream->frameIn(taken), config.pixelFormat, packed);

        if (!stream->giveBack(taken))
            return false;

        if (isReadable)
            publish(timestampOf(taken));

        return true;
    }

    void publish(double timestampSeconds)
    {
        if (stopRequested.load())
            return;

        const auto* pixels = context.latest.publish(packed);
        context.notifyFrameArrived();

        if (stopRequested.load())
            return;

        auto isNv12 = packed.format == PixelFormat::NV12;
        context.deliver(CameraFrame(packed.width,
                                    packed.height,
                                    packed.format,
                                    isNv12 ? packed.width : packed.width * 4,
                                    timestampSeconds,
                                    pixels,
                                    nullptr,
                                    0,
                                    packed.encoding.matrix,
                                    packed.encoding.fullRange));
    }

    CaptureContext context;
    std::unique_ptr<CaptureStream> stream;
    V4l2::FrameConverter converter;
    V4l2::PackedFrame packed;
    bool deviceFailed = false;

    Posix::WakePipe wake;
    std::atomic<bool> running {false};
    std::atomic<bool> stopRequested {false};
    Threads::Thread worker {{.name = "Camera Capture"}};
};

Camera::Camera()
    : impl()
{
}

Camera::~Camera() = default;

Vector<CameraDevice> Camera::devices()
{
    return V4l2::listDevices();
}

Vector<CameraFormat> Camera::supportedFormats(const CameraDevice& device)
{
    return V4l2::listFormats(device.id);
}

PermissionStatus Camera::permissionStatus()
{
    return V4l2::accessStatus();
}

void Camera::requestPermission(std::function<void(bool)> onResult)
{
    if (!onResult)
        onResult = [](bool) {};

    Threads::callAsync(
        [onResult] { onResult(permissionStatus() == PermissionStatus::Granted); });
}

void Camera::setFrameCallback(FrameCallback callback)
{
    if (!callback)
        callback = [](const CameraFrame&) {};

    impl->context.setFrameCallback(callback);
}

void Camera::setFrameArrivedCallback(Callback callback)
{
    if (!callback)
        callback = [] {};

    impl->context.setFrameArrived(callback);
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
