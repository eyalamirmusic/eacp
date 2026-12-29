#include "FakeV4l2-Linux.h"

using namespace nano;

namespace CameraTests::V4l2DeviceTests
{
using Cameras::Camera;
using Cameras::CameraConfig;
using Cameras::PermissionStatus;
using Cameras::PixelFormat;

v4l2_capability nodeWith(std::uint32_t abilities)
{
    auto capability = v4l2_capability {};
    capability.capabilities = V4L2_CAP_DEVICE_CAPS | V4L2_CAP_VIDEO_CAPTURE
                              | V4L2_CAP_STREAMING | abilities;
    capability.device_caps = abilities;
    return capability;
}

auto tFiltering = test("V4l2Device/onlyStreamingCaptureNodesAreCameras") = []
{
    constexpr auto capture = V4L2_CAP_VIDEO_CAPTURE;
    constexpr auto streaming = V4L2_CAP_STREAMING;

    check(V4l2::capturesVideo(nodeWith(capture | streaming)));
    check(!V4l2::capturesVideo(nodeWith(capture)));
    check(!V4l2::capturesVideo(nodeWith(V4L2_CAP_META_CAPTURE | streaming)));
    check(!V4l2::capturesVideo(nodeWith(V4L2_CAP_VIDEO_OUTPUT | streaming)));
    check(
        !V4l2::capturesVideo(nodeWith(capture | V4L2_CAP_VIDEO_OUTPUT | streaming)));
    check(!V4l2::capturesVideo(nodeWith(capture | V4L2_CAP_VIDEO_M2M | streaming)));
    check(!V4l2::capturesVideo(nodeWith(V4L2_CAP_VIDEO_M2M_MPLANE | streaming)));

    auto withoutNodeCapabilities = v4l2_capability {};
    withoutNodeCapabilities.capabilities = capture | streaming;
    check(V4l2::capturesVideo(withoutNodeCapabilities));
};

auto tNames = test("V4l2Device/readableNames") = []
{
    check(V4l2::readableName("HD Webcam: HD Webcam") == "HD Webcam");
    check(V4l2::readableName("Integrated Camera: Integrated C")
          == "Integrated Camera");
    check(V4l2::readableName("Dock: Rear Camera") == "Dock: Rear Camera");
    check(V4l2::readableName("FaceTime HD Camera") == "FaceTime HD Camera");
};

auto tListing = test("V4l2Device/listsCamerasByPersistentId") = []
{
    auto fake = FakeV4l2 {};
    fake.nodes.add(V4l2::Node {"/dev/video8", {}});

    auto devices = Camera::devices();
    check(devices.size() == 1);
    check(devices[0].id == FakeV4l2::link);
    check(devices[0].name == "Fake Cam");
    check(!devices[0].isFrontFacing);

    fake.nodes = {V4l2::Node {FakeV4l2::path, {}},
                  V4l2::Node {FakeV4l2::path, {"/dev/v4l/by-path/a"}}};
    devices = Camera::devices();
    check(devices.size() == 2);
    check(devices[0].id == FakeV4l2::path);
    check(devices[1].id == "/dev/v4l/by-path/a");
    check(devices[1].name == "Fake Cam (2)");
};

auto tUnreadable = test("V4l2Device/skipsNodesWithNoReadableFormat") = []
{
    auto fake = FakeV4l2 {};
    fake.modes = {{V4L2_PIX_FMT_SBGGR10, 640, 480, {30}}};

    check(Camera::devices().empty());
    check(!Camera {}.start());
};

auto tPermission = test("V4l2Device/permissionFollowsWhatOpens") = []
{
    auto fake = FakeV4l2 {};
    check(Camera::permissionStatus() == PermissionStatus::Granted);

    fake.openError = EACCES;
    check(Camera::permissionStatus() == PermissionStatus::Denied);
    check(Camera::devices().empty());

    fake.nodes.clear();
    check(Camera::permissionStatus() == PermissionStatus::Granted);
};

auto tFormats = test("V4l2Device/formatsMergeEncodingsOfOneSize") = []
{
    auto fake = FakeV4l2 {};
    fake.modes = {{V4L2_PIX_FMT_YUYV, 1280, 720, {10, 5}},
                  {V4L2_PIX_FMT_MJPEG, 1280, 720, {15, 30}},
                  {V4L2_PIX_FMT_MJPEG, 640, 480, {60}}};

    auto formats = Camera::supportedFormats({.id = FakeV4l2::link});
    check(formats.size() == 4);
    check(formats[0].width == 1280 && formats[0].height == 720);
    check(formats[0].maxFrameRate == 30.0);
    check(formats[0].pixelFormat == PixelFormat::BGRA8);
    check(formats[1].width == 1280 && formats[1].pixelFormat == PixelFormat::NV12);
    check(formats[2].width == 640 && formats[2].maxFrameRate == 60.0);

    check(Camera::supportedFormats({.id = "/dev/none"}).empty());
};

auto tStepwise = test("V4l2Device/formatsOfASizeRange") = []
{
    auto fake = FakeV4l2 {};
    fake.sizeRange = {32, 2000, 16, 32, 1100, 8};

    auto formats = Camera::supportedFormats({.id = FakeV4l2::path});
    auto has = [&](int width, int height)
    {
        return EA::Vectors::countIf(formats,
                                    [&](const Cameras::CameraFormat& format)
                                    {
                                        return format.width == width
                                               && format.height == height
                                               && format.maxFrameRate == 60.0;
                                    })
               == 2;
    };

    check(has(640, 480));
    check(has(1280, 720));
    check(has(1920, 1080));
    check(has(2000, 1096));

    check(Camera {}.start({.width = 807, .height = 603}));
    check(fake.chosen.width == 800 && fake.chosen.height == 600);
};

constexpr auto uncompressed = std::uint32_t {V4L2_PIX_FMT_YUYV};
constexpr auto compressed = std::uint32_t {V4L2_PIX_FMT_MJPEG};

V4l2::Mode bestOf(const Vector<V4l2::Mode>& modes, const CameraConfig& config)
{
    return V4l2::rankModes(modes, config)[0];
}

auto tModeChoice = test("V4l2Device/modeChoice") = []
{
    auto webcam = Vector<V4l2::Mode> {{compressed, {1920, 1080}, 30.0},
                                      {compressed, {1280, 720}, 30.0},
                                      {compressed, {640, 480}, 30.0},
                                      {uncompressed, {1920, 1080}, 5.0},
                                      {uncompressed, {1280, 720}, 10.0},
                                      {uncompressed, {640, 480}, 30.0}};

    auto best = bestOf(webcam, {.width = 1280, .height = 720, .frameRate = 30.0});
    check(best.fourcc == compressed && best.size == V4l2::FrameSize {1280, 720});

    best = bestOf(webcam, {.width = 1280, .height = 720, .frameRate = 10.0});
    check(best.fourcc == uncompressed);

    best = bestOf(webcam, {.width = 700, .height = 500, .frameRate = 30.0});
    check(best.fourcc == uncompressed && best.size == V4l2::FrameSize {640, 480});

    best = bestOf(webcam, {.width = 1280, .height = 720, .frameRate = 60.0});
    check(best.fourcc == compressed);

    best = bestOf({{uncompressed, {640, 480}, 29.97},
                   {V4L2_PIX_FMT_NV12, {640, 480}, 0.0},
                   {compressed, {640, 480}, 30.0}},
                  {.width = 640, .height = 480, .frameRate = 30.0});
    check(best.fourcc == V4L2_PIX_FMT_NV12);
};
} // namespace CameraTests::V4l2DeviceTests
