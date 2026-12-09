#include <eacp/Camera/Camera.h>
#include <eacp/Graphics/Graphics.h>

#include <atomic>

#include <Gallery/Demo.h>

namespace CameraProbeDemo
{
using namespace eacp;

namespace
{
const char* toString(Cameras::PermissionStatus status)
{
    switch (status)
    {
        case Cameras::PermissionStatus::Granted:
            return "Granted";
        case Cameras::PermissionStatus::Denied:
            return "Denied";
        case Cameras::PermissionStatus::NotDetermined:
            return "NotDetermined";
        case Cameras::PermissionStatus::Restricted:
            return "Restricted";
    }

    return "Unknown";
}

// A cheap content hash over the readable pixels: proves data()/bytesPerRow map a
// live buffer (and that successive frames differ).
std::uint64_t checksum(const Cameras::CameraFrame& frame)
{
    const auto* data = frame.data();

    if (data == nullptr)
        return 0;

    auto sum = std::uint64_t {0};
    auto rowLength = frame.width() * 4;

    for (auto y = 0; y < frame.height(); ++y)
    {
        const auto* row = data + y * frame.bytesPerRow();

        for (auto i = 0; i < rowLength; ++i)
            sum += row[i];
    }

    return sum;
}

void captureFrames(const Cameras::CameraDevice& device)
{
    auto formats = Cameras::Camera::supportedFormats(device);
    Console::print(Strings::format(
        "Supported formats for '{}' ({}):", device.name, formats.size()));

    for (auto i = 0; i < formats.size() && i < 8; ++i)
        Console::print(Strings::format("  {}x{} @ {:.0f} fps",
                                       formats[i].width,
                                       formats[i].height,
                                       formats[i].maxFrameRate));

    Console::print("");

    auto camera = std::make_shared<Cameras::Camera>();
    auto frameCount = std::make_shared<std::atomic<int>>(0);
    auto savedFirst = std::make_shared<std::atomic<bool>>(false);

    camera->setFrameCallback(
        [frameCount, savedFirst](const Cameras::CameraFrame& frame)
        {
            auto n = ++(*frameCount);

            if (n <= 10)
                Console::print(Strings::format(
                    "  frame {:2}: {}x{}  stride={}  t={:.3f}s  checksum={}",
                    n,
                    frame.width(),
                    frame.height(),
                    frame.bytesPerRow(),
                    frame.timestampSeconds(),
                    checksum(frame)));

            if (!savedFirst->exchange(true))
            {
                auto image = frame.toImage();

                if (image.isValid())
                {
                    try
                    {
                        image.save("/tmp/eacp_camera_frame.png");
                        Console::print(Strings::format(
                            "  saved first frame -> /tmp/eacp_camera_frame.png"
                            " ({}x{})",
                            image.width(),
                            image.height()));
                    }
                    catch (...)
                    {
                        Console::print("  (failed to save first frame)");
                    }
                }
            }
        });

    if (!camera->start({}))
    {
        Console::print("Failed to start capture.");
        return;
    }

    Console::print("Capturing... (up to 10 frames or 8s)");
    Threads::runEventLoopUntil([frameCount] { return frameCount->load() >= 10; },
                               Time::MS {8000});

    camera->stop();
    Console::print("");
    Console::print(Strings::format("Done. Total frames: {}", frameCount->load()));
}

void runProbe()
{
    Console::print("eacp camera probe");
    Console::print("");

    auto devices = Cameras::Camera::devices();
    Console::print(Strings::format("Devices ({}):", devices.size()));

    for (const auto& device: devices)
        Console::print(Strings::format("  - {}  [{}]{}",
                                       device.name,
                                       device.id,
                                       device.isFrontFacing ? "  (front)" : ""));

    if (devices.empty())
        Console::print("  (none found)");

    Console::print("");

    auto status = Cameras::Camera::permissionStatus();
    Console::print(Strings::format("Permission: {}", toString(status)));
    Console::print("");

    if (status != Cameras::PermissionStatus::Granted)
    {
        Console::print(
            "Camera access not granted. Grant it in System Settings >\n"
            "Privacy & Security > Camera, then re-run to capture frames.");
        return;
    }

    if (devices.empty())
    {
        Console::print("No camera device available; nothing to capture.");
        return;
    }

    captureFrames(devices.front());
}
} // namespace
} // namespace CameraProbeDemo

EACP_DEMO(CameraProbe)
{
    return eacp::Apps::run(runProbe);
}
