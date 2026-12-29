#include "FakeV4l2-Linux.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Time.h>

#include <cmath>
#include <cstdio>

using namespace nano;

namespace CameraTests::CaptureTests
{
using Cameras::Camera;
using Cameras::CameraConfig;
using Cameras::CameraFrame;
using Cameras::PixelFormat;

constexpr auto width = 64;
constexpr auto height = 48;
constexpr auto red = Rgb {254, 0, 0};
constexpr auto waitBound = Time::MS {5000};

FakeFrame redYuyv(int = 0)
{
    return {solidPairs(width, height, width * 2, {76, 85, 76, 255})};
}

FakeFrame redJpeg(int = 0)
{
    return {solidJpeg422(width, height, 76, 85, 255)};
}

bool isRedFrame(const CameraFrame& frame)
{
    return frame.width() == width && frame.height() == height
           && frame.format() == PixelFormat::BGRA8
           && frame.bytesPerRow() == width * 4
           && isSolidBgra({frame.data(), width * height * 4}, width, height, red, 3);
}

struct FrameLog
{
    void attachTo(Camera& camera)
    {
        camera.setFrameCallback(
            [this](const CameraFrame& frame)
            {
                badFrames += isRedFrame(frame) ? 0 : 1;
                isOrdered = isOrdered && frame.timestampSeconds() > lastTimestamp;
                lastTimestamp = frame.timestampSeconds();
                ++frames;
            });
    }

    bool waitFor(int count)
    {
        return Time::waitUntil([&] { return frames.load() >= count; }, waitBound);
    }

    std::atomic<int> frames {0};
    std::atomic<int> badFrames {0};
    std::atomic<bool> isOrdered {true};
    std::atomic<double> lastTimestamp {0.0};
};

auto tMissing = test("LinuxCamera/startOnAMissingDeviceFails") = []
{
    auto fake = FakeV4l2 {};
    auto camera = Camera {};

    check(!camera.start({.deviceId = "/dev/v4l/by-id/none"}));
    check(!camera.start({.deviceId = "/dev/null"}));
    check(!camera.isRunning());

    fake.nodes.clear();
    check(!camera.start());
    camera.stop();
};

auto tDelivers = test("LinuxCamera/deliversFrames") = []
{
    for (auto isJpeg: {false, true})
    {
        for (auto discardLateFrames: {false, true})
        {
            auto fake = FakeV4l2 {};
            fake.modes[0].fourcc = isJpeg ? V4L2_PIX_FMT_MJPEG : V4L2_PIX_FMT_YUYV;
            fake.makeFrame = isJpeg ? redJpeg : redYuyv;
            auto log = FrameLog {};
            auto camera = Camera {};
            log.attachTo(camera);

            check(camera.start({.deviceId = FakeV4l2::link,
                                .discardLateFrames = discardLateFrames}));
            check(camera.isRunning());
            check(camera.start());
            check(log.waitFor(5));

            auto latest = Cameras::FramePixels {};
            check(camera.copyLatestFrame(latest));
            check(isSolidBgra(latest.data, width, height, red, 3));

            camera.stop();
            check(!camera.isRunning());
            check(!fake.isStreaming.load());
            check(log.badFrames.load() == 0);
            check(log.isOrdered.load());
            check(log.lastTimestamp.load() > 100.0);
            check(!camera.copyLatestFrame(latest));
        }
    }
};

auto tNv12Delivery = test("LinuxCamera/deliversNv12") = []
{
    auto fake = FakeV4l2 {};
    fake.makeFrame = redYuyv;
    auto camera = Camera {};
    check(camera.start({.pixelFormat = PixelFormat::NV12}));

    auto latest = Cameras::FramePixels {};
    check(
        Time::waitUntil([&] { return camera.copyLatestFrame(latest); }, waitBound));
    check(latest.format == PixelFormat::NV12);
    check(latest.fullRangeYuv);
    check(latest.yuvMatrix == Cameras::YuvMatrix::BT601);
    check(isSolidNv12(latest.data, width, height, 76, 85, 255, 0));
};

auto tCorrupt = test("LinuxCamera/dropsCorruptAndShortFrames") = []
{
    auto damagedBy = [](int number, FakeFrame frame)
    {
        if (number % 4 == 1)
            frame.flags = V4L2_BUF_FLAG_ERROR;

        if (number % 4 == 2)
            frame.bytes.resize(frame.bytes.size() / 2);

        if (number % 4 == 3)
            frame.bytes.clear();

        return frame;
    };

    for (auto isJpeg: {false, true})
    {
        auto fake = FakeV4l2 {};
        fake.modes[0].fourcc = isJpeg ? V4L2_PIX_FMT_MJPEG : V4L2_PIX_FMT_YUYV;
        fake.makeFrame = [&](int number)
        { return damagedBy(number, isJpeg ? redJpeg() : redYuyv()); };

        auto log = FrameLog {};
        auto camera = Camera {};
        log.attachTo(camera);

        check(camera.start());
        check(log.waitFor(5));
        camera.stop();
        check(log.badFrames.load() == 0);
        check(fake.framesMade.load() > 15);
    }
};

auto tInterrupted = test("LinuxCamera/retriesInterruptedCalls") = []
{
    auto fake = FakeV4l2 {};
    fake.isInterrupted = true;
    fake.makeFrame = redYuyv;
    auto log = FrameLog {};
    auto camera = Camera {};
    log.attachTo(camera);

    check(camera.start());
    check(log.waitFor(3));
};

auto tRefused = test("LinuxCamera/startOnABusyOrRefusedDeviceFails") = []
{
    auto fake = FakeV4l2 {};
    auto camera = Camera {};

    fake.formatError = EBUSY;
    check(!camera.start());

    fake.formatError = 0;
    fake.openError = EACCES;
    check(!camera.start({.deviceId = FakeV4l2::link}));

    fake.openError = 0;
    fake.makeFrame = redYuyv;
    check(camera.start());
};

auto tUnplugged = test("LinuxCamera/unpluggingStopsAndReplugStartsAgain") = []
{
    auto fake = FakeV4l2 {};
    fake.makeFrame = redYuyv;
    auto log = FrameLog {};
    auto camera = Camera {};
    log.attachTo(camera);

    check(camera.start());
    check(log.waitFor(2));

    fake.isUnplugged = true;
    check(Time::waitUntil([&] { return !camera.isRunning(); }, waitBound));
    check(!camera.start());

    fake.isUnplugged = false;
    auto framesBefore = log.frames.load();
    check(camera.start());
    check(log.waitFor(framesBefore + 2));
};

auto tStalled = test("LinuxCamera/stopWakesAStalledCapture") = []
{
    auto fake = FakeV4l2 {};
    fake.setInterval(0);
    auto camera = Camera {};
    check(camera.start());
    Time::sleep(Time::MS {20});

    auto watch = Time::Stopwatch {};
    camera.stop();
    check(watch.elapsedMilliseconds() < 1000.0);
    check(!fake.isStreaming.load());
};

auto tStopInCallback = test("LinuxCamera/stopFromACallback") = []
{
    auto fake = FakeV4l2 {};
    fake.makeFrame = redYuyv;
    auto camera = Camera {};
    auto frames = std::atomic<int> {0};

    camera.setFrameCallback(
        [&](const CameraFrame&)
        {
            ++frames;
            camera.stop();
        });

    for (auto round = 1; round <= 3; ++round)
    {
        check(camera.start());
        check(Time::waitUntil([&] { return !fake.isStreaming.load(); }, waitBound));
        check(!camera.isRunning());
        check(frames.load() == round);
    }

    camera.setFrameArrivedCallback([&] { camera.stop(); });
    check(camera.start());
    check(Time::waitUntil([&] { return !fake.isStreaming.load(); }, waitBound));
    camera.stop();
    check(frames.load() == 3);
};

auto tLate = test("LinuxCamera/slowConsumerKeepsOrder") = []
{
    auto fake = FakeV4l2 {};
    fake.makeFrame = redYuyv;
    auto camera = Camera {};
    auto last = std::atomic<double> {0.0};
    auto frames = std::atomic<int> {0};
    auto isOrdered = std::atomic<bool> {true};

    camera.setFrameCallback(
        [&](const CameraFrame& frame)
        {
            isOrdered = isOrdered && frame.timestampSeconds() > last;
            last = frame.timestampSeconds();
            Time::sleep(Time::MS {10});
            ++frames;
        });

    check(camera.start());
    check(Time::waitUntil([&] { return frames.load() >= 5; }, waitBound));
    camera.stop();
    check(isOrdered.load());
};

void streamFromRealCamera(PixelFormat format)
{
    auto camera = Camera {};
    auto frames = std::atomic<int> {0};
    auto badFrames = std::atomic<int> {0};
    auto first = std::atomic<double> {0.0};
    auto last = std::atomic<double> {0.0};
    auto mean = std::atomic<double> {0.0};
    auto deviation = std::atomic<double> {0.0};
    auto frameWidth = std::atomic<int> {0};
    auto frameHeight = std::atomic<int> {0};

    camera.setFrameCallback(
        [&](const CameraFrame& frame)
        {
            auto sum = 0.0;
            auto squares = 0.0;
            auto samples = 0;

            for (auto y = 0; y < frame.height(); y += 8)
            {
                for (auto x = 0; x < frame.width(); x += 8)
                {
                    auto level = (double) frame.data()[y * frame.bytesPerRow() + x];
                    sum += level;
                    squares += level * level;
                    ++samples;
                }
            }

            if (samples == 0 || frame.timestampSeconds() <= last)
                ++badFrames;

            frameWidth = frame.width();
            frameHeight = frame.height();
            mean = sum / samples;
            deviation = std::sqrt(std::max(0.0, squares / samples - mean * mean));

            if (frames == 0)
                first = frame.timestampSeconds();

            last = frame.timestampSeconds();
            ++frames;
        });

    auto now = Time::Instant::now().secondsSinceClockEpoch();
    check(camera.start({.pixelFormat = format}));
    check(Time::waitUntil([&] { return frames.load() >= 60; }, Time::MS {10000}));

    auto watch = Time::Stopwatch {};
    camera.stop();
    auto stopMilliseconds = watch.elapsedMilliseconds();

    std::printf("  camera: %dx%d, %d frames, %.1f fps, mean %.1f, deviation %.1f, "
                "stopped in %.1f ms\n",
                frameWidth.load(),
                frameHeight.load(),
                frames.load(),
                (frames - 1) / std::max(last - first, 1.0e-6),
                mean.load(),
                deviation.load(),
                stopMilliseconds);

    check(badFrames.load() == 0);
    check(first > now - 1.0 && first < now + 10.0);
}

struct RealCameraTest
{
    RealCameraTest()
    {
        constexpr auto name = "LinuxCamera/streamsFromARealCamera";

        if (!getEnvFlag("EACP_TEST_CAMERA"))
        {
            skippedTests().add({name, "opens a camera; set EACP_TEST_CAMERA=1"});
            return;
        }

        if (Camera::devices().empty())
        {
            skippedTests().add({name, "no camera on this machine"});
            return;
        }

        test(name, body);
    }

    static void body()
    {
        for (const auto& device: Camera::devices())
        {
            std::printf("  %s [%s]\n", device.name.c_str(), device.id.c_str());

            for (const auto& format: Camera::supportedFormats(device))
                std::printf("    %dx%d @ %.1f %s\n",
                            format.width,
                            format.height,
                            format.maxFrameRate,
                            format.pixelFormat == PixelFormat::NV12 ? "NV12"
                                                                    : "BGRA8");
        }

        streamFromRealCamera(PixelFormat::NV12);
        streamFromRealCamera(PixelFormat::BGRA8);
    }
};

auto tRealCamera = RealCameraTest {};
} // namespace CameraTests::CaptureTests
