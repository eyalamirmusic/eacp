#pragma once

#include "LinuxCommon.h"

#include <eacp/Core/Threads/Mutex.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <stdexcept>
#include <sys/mman.h>
#include <sys/timerfd.h>

namespace CameraTests
{
using namespace eacp;

struct FakeMode
{
    std::uint32_t fourcc = V4L2_PIX_FMT_YUYV;
    int width = 0;
    int height = 0;
    Vector<int> rates;
};

struct FakeFrame
{
    Bytes bytes;
    std::uint32_t flags = 0;
};

// One camera behind V4l2::system() while it lives: a timer is its descriptor and
// a memory file its buffers. Destroy the Camera using it first.
class FakeV4l2
{
public:
    static constexpr auto path = "/dev/video7";
    static constexpr auto link = "/dev/v4l/by-id/usb-Fake_Cam-video-index0";
    static constexpr auto bufferBytes = 1 << 16;

    FakeV4l2()
        : timer(::timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC))
        , memory(::memfd_create("fake-v4l2", MFD_CLOEXEC))
        , previous(V4l2::system())
    {
        setCard("Fake Cam: Fake Cam");
        capability.capabilities = V4L2_CAP_DEVICE_CAPS | V4L2_CAP_VIDEO_CAPTURE
                                  | V4L2_CAP_META_CAPTURE | V4L2_CAP_STREAMING;
        capability.device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING;
        modes.add({V4L2_PIX_FMT_YUYV, 64, 48, {30}});

        if (::ftruncate(memory.get(), bufferBytes * mostBuffers) != 0)
            throw std::runtime_error("FakeV4l2: cannot size its memory file");

        setInterval(2);

        V4l2::system() = {
            .nodes = [this] { return nodes; },
            .open = [this](const char* wanted) { return open(wanted); },
            .control = [this](int, unsigned long request, void* argument)
            { return control(request, argument); },
            .map =
                [this](int, std::uint32_t offset, std::uint32_t bytes)
            {
                return ::mmap(
                    nullptr, bytes, PROT_READ, MAP_SHARED, memory.get(), offset);
            }};
    }

    ~FakeV4l2() { V4l2::system() = previous; }

    FakeV4l2(const FakeV4l2&) = delete;
    FakeV4l2& operator=(const FakeV4l2&) = delete;

    void setCard(const char* card)
    {
        std::strncpy(reinterpret_cast<char*>(capability.card),
                     card,
                     sizeof(capability.card) - 1);
    }

    // 0 delivers nothing.
    void setInterval(int milliseconds)
    {
        auto period = timespec {0, milliseconds * 1'000'000L};
        auto spec = itimerspec {period, period};
        ::timerfd_settime(timer.get(), 0, &spec, nullptr);
    }

    Vector<V4l2::Node> nodes {V4l2::Node {path, {link}}};
    v4l2_capability capability {};
    Vector<FakeMode> modes;
    v4l2_frmsize_stepwise sizeRange {};
    int openError = 0;
    int formatError = 0;
    bool isInterrupted = false;
    std::atomic<bool> isUnplugged {false};
    std::atomic<bool> isStreaming {false};
    std::atomic<int> framesMade {0};

    // On the capture thread, with the running frame number.
    std::function<FakeFrame(int)> makeFrame = [](int) { return FakeFrame {}; };

    v4l2_pix_format chosen {};

private:
    static constexpr auto mostBuffers = 4;

    static int failWith(int error)
    {
        errno = error;
        return -1;
    }

    int open(const char* wanted)
    {
        if (openError != 0)
            return failWith(openError);

        if (isUnplugged.load() || std::string {path} != wanted)
            return failWith(ENOENT);

        return ::fcntl(timer.get(), F_DUPFD_CLOEXEC, 0);
    }

    int control(unsigned long request, void* argument)
    {
        if (isInterrupted && (interruptions++ % 2) == 0)
            return failWith(EINTR);

        if (isUnplugged.load())
            return failWith(ENODEV);

        switch (request)
        {
            case VIDIOC_QUERYCAP:
                *static_cast<v4l2_capability*>(argument) = capability;
                return 0;
            case VIDIOC_ENUM_FMT:
                return enumerateFormat(*static_cast<v4l2_fmtdesc*>(argument));
            case VIDIOC_ENUM_FRAMESIZES:
                return enumerateSize(*static_cast<v4l2_frmsizeenum*>(argument));
            case VIDIOC_ENUM_FRAMEINTERVALS:
                return enumerateRate(*static_cast<v4l2_frmivalenum*>(argument));
            case VIDIOC_S_FMT:
                return setFormat(*static_cast<v4l2_format*>(argument));
            case VIDIOC_S_PARM:
                return 0;
            case VIDIOC_REQBUFS:
                static_cast<v4l2_requestbuffers*>(argument)->count = mostBuffers;
                queued.clear();
                return 0;
            case VIDIOC_QUERYBUF:
                return describe(*static_cast<v4l2_buffer*>(argument));
            case VIDIOC_QBUF:
                queued.add((int) static_cast<v4l2_buffer*>(argument)->index);
                return 0;
            case VIDIOC_DQBUF:
                return dequeue(*static_cast<v4l2_buffer*>(argument));
            case VIDIOC_STREAMON:
                isStreaming = true;
                return 0;
            case VIDIOC_STREAMOFF:
                isStreaming = false;
                return 0;
            default:
                return failWith(ENOTTY);
        }
    }

    int enumerateFormat(v4l2_fmtdesc& description) const
    {
        auto fourccs = Vector<std::uint32_t> {};

        for (const auto& mode: modes)
            fourccs.addIfNotThere(mode.fourcc);

        if ((int) description.index >= fourccs.size())
            return failWith(EINVAL);

        description.pixelformat = fourccs[(int) description.index];
        return 0;
    }

    int enumerateSize(v4l2_frmsizeenum& entry) const
    {
        if (sizeRange.max_width != 0)
        {
            if (entry.index != 0)
                return failWith(EINVAL);

            entry.type = V4L2_FRMSIZE_TYPE_STEPWISE;
            entry.stepwise = sizeRange;
            return 0;
        }

        auto index = (int) entry.index;

        for (const auto& mode: modes)
        {
            if (mode.fourcc != entry.pixel_format || index-- > 0)
                continue;

            entry.type = V4L2_FRMSIZE_TYPE_DISCRETE;
            entry.discrete = {(std::uint32_t) mode.width,
                              (std::uint32_t) mode.height};
            return 0;
        }

        return failWith(EINVAL);
    }

    int enumerateRate(v4l2_frmivalenum& entry) const
    {
        if (sizeRange.max_width != 0)
        {
            entry.type = V4L2_FRMIVAL_TYPE_CONTINUOUS;
            entry.stepwise = {{1, 60}, {1, 1}, {1, 1}};
            return 0;
        }

        for (const auto& mode: modes)
        {
            if (mode.fourcc != entry.pixel_format || mode.width != (int) entry.width
                || mode.height != (int) entry.height
                || (int) entry.index >= mode.rates.size())
                continue;

            entry.type = V4L2_FRMIVAL_TYPE_DISCRETE;
            entry.discrete = {1, (std::uint32_t) mode.rates[(int) entry.index]};
            return 0;
        }

        return failWith(EINVAL);
    }

    int setFormat(v4l2_format& format)
    {
        if (formatError != 0)
            return failWith(formatError);

        format.fmt.pix.colorspace = V4L2_COLORSPACE_JPEG;
        chosen = format.fmt.pix;
        return 0;
    }

    static int describe(v4l2_buffer& buffer)
    {
        buffer.length = bufferBytes;
        buffer.m.offset = buffer.index * bufferBytes;
        return 0;
    }

    int dequeue(v4l2_buffer& buffer)
    {
        auto ticks = std::uint64_t {0};

        if (queued.empty()
            || ::read(timer.get(), &ticks, sizeof(ticks)) != (ssize_t) sizeof(ticks))
            return failWith(EAGAIN);

        auto index = queued[0];
        queued.erase(queued.begin());

        auto number = framesMade++;
        auto frame = makeFrame(number);
        auto size = std::min((int) frame.bytes.size(), bufferBytes);
        auto written = ::pwrite(memory.get(),
                                frame.bytes.data(),
                                (std::size_t) size,
                                (off_t) index * bufferBytes);

        buffer.index = (std::uint32_t) index;
        buffer.bytesused = (std::uint32_t) std::max<ssize_t>(written, 0);
        buffer.flags = frame.flags | V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
        buffer.timestamp = {100 + number, 500'000};
        return 0;
    }

    Posix::UniqueFd timer;
    Posix::UniqueFd memory;
    V4l2::System previous;
    Vector<int> queued;
    int interruptions = 0;
};
} // namespace CameraTests
