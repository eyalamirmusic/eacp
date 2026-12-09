#include <eacp/CameraView/CameraView.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/GPU.h>
#include <eacp/Graphics/Menu/Menu.h>
#include <algorithm>
#include <cmath>

#include <optional>
#include <string>

#include <Gallery/Demo.h>

namespace CameraViewDemoDemo
{
using namespace eacp;

namespace
{
Graphics::WindowOptions makeOptions()
{
    auto options = Graphics::WindowOptions {};
    options.width = 1280;
    options.height = 720;
    options.title = "eacp Camera";
    options.flags = {Graphics::WindowFlags::Titled,
                     Graphics::WindowFlags::Closable,
                     Graphics::WindowFlags::Miniaturizable,
                     Graphics::WindowFlags::Resizable};
    return options;
}

// The camera view plus an animated overlay drawn in the same GPU pass — standing
// in for AI results (landmarks, boxes). It also self-reports render progress so
// the display path can be checked without eyes on the window.
struct DemoCameraView final : Cameras::CameraView
{
    void update(Threads::FrameTime frameTime) override { elapsed = frameTime.time; }

    void drawOverlay(Sprites::SpriteRenderer& sprites,
                     const Graphics::Rect& imageArea) override
    {
        ++overlayTicks;

        if (imageArea.w > 0.0f && imageArea.h > 0.0f)
            ++framesWithImage;

        auto bounds = getLocalBounds();
        auto center = bounds.center();
        auto radius = 0.25f * std::min(bounds.w, bounds.h);

        // A box orbiting the centre: animated, proving the overlay composites
        // over the live camera texture in one pass.
        auto bx = center.x + std::cos((float) elapsed) * radius;
        auto by = center.y + std::sin((float) elapsed) * radius;
        sprites.fillRect({bx - 12.0f, by - 12.0f, 24.0f, 24.0f},
                         {1.0f, 0.85f, 0.2f, 0.85f});

        sprites.drawLine({center.x - 24.0f, center.y},
                         {center.x + 24.0f, center.y},
                         {1.0f, 1.0f, 1.0f, 0.9f},
                         2.0f);
        sprites.drawLine({center.x, center.y - 24.0f},
                         {center.x, center.y + 24.0f},
                         {1.0f, 1.0f, 1.0f, 0.9f},
                         2.0f);
        sprites.drawRect(bounds, {0.2f, 1.0f, 0.45f, 0.8f}, 3.0f);

        if (overlayTicks % 30 == 0)
            LOG("render tick ",
                overlayTicks,
                "  (frames with camera image: ",
                framesWithImage,
                ")");
    }

    double elapsed = 0.0;
    int overlayTicks = 0;
    int framesWithImage = 0;
};

struct CameraApp
{
    CameraApp()
    {
        // Force the CPU-upload display path (Windows uses it) for verification.
        if (getEnvValue("EACP_DEMO_UPLOAD_MODE") == "copy")
            view.setUploadMode(Cameras::CameraView::UploadMode::Copy);

        view.attach(camera);
        installMenuBar();
        beginCapture();
        armAutoQuit();
    }

    ~CameraApp() { camera.stop(); }

    // The Camera menu: every device the system reports, checkable, with the
    // mark following selectedDeviceId live (no rebuild on switch). Exercises
    // MenuItem::withCheckableAction against real hardware.
    void installMenuBar()
    {
        auto cameraMenu = Graphics::Menu {"Camera"};

        cameraMenu.add(Graphics::MenuItem::withCheckableAction(
            "System Default",
            [this] { selectDevice({}); },
            [this] { return !selectedDeviceId.has_value(); }));

        cameraMenu.addSeparator();

        for (const auto& device: Cameras::Camera::devices())
            cameraMenu.add(Graphics::MenuItem::withCheckableAction(
                device.name,
                [this, id = device.id] { selectDevice(id); },
                [this, id = device.id] { return selectedDeviceId == id; }));

        auto bar = Graphics::MenuBar {};
        bar.add(Graphics::standardApplicationMenu("eacp Camera"));
        bar.add(std::move(cameraMenu));

        Graphics::setApplicationMenuBar(bar, window);
    }

    void selectDevice(std::optional<std::string> deviceId)
    {
        if (selectedDeviceId == deviceId)
            return;

        selectedDeviceId = std::move(deviceId);
        LOG("switching camera to ",
            selectedDeviceId ? *selectedDeviceId : std::string {"system default"});

        // The view stays attached across the restart: it follows the Camera
        // object, not the capture session.
        if (camera.isRunning())
        {
            camera.stop();
            startCamera();
        }
        else
        {
            beginCapture();
        }
    }

    // The device start() opens with no id: Android takes the first back
    // camera, which is what a phone preview wants.
    bool startsOnFrontCamera() const
    {
        auto devices = Cameras::Camera::devices();

        for (const auto& device: devices)
        {
            auto chosen = selectedDeviceId ? device.id == *selectedDeviceId
                                           : !device.isFrontFacing;

            if (chosen)
                return device.isFrontFacing;
        }

        return devices.size() > 0 && devices[0].isFrontFacing;
    }

    // Desktop previews are mirrored like a webcam; on a phone only the front
    // camera is.
    bool shouldMirror() const
    {
        if (!Platform::isAndroid())
            return true;

        return startsOnFrontCamera();
    }

    void startCamera()
    {
        auto config = Cameras::CameraConfig {};
        config.width = 1280;
        config.height = 720;
        config.deviceId = selectedDeviceId;
        view.setMirrored(shouldMirror());
        camera.start(config);
    }

    // Without frames the default on-arrival mode never renders; fall back to
    // the display link so the overlay still animates.
    void showOverlayOnly()
    {
        LOG("Camera access not granted; showing overlay only.");
        view.setRenderMode(Cameras::CameraView::RenderMode::Continuous);
    }

    void beginCapture()
    {
        if (Cameras::Camera::permissionStatus()
            == Cameras::PermissionStatus::Granted)
        {
            startCamera();
            return;
        }

        // Asked whatever the status: Android reports Denied until the user
        // says yes, and elsewhere a decided request answers at once.
        auto onAnswer = [this](bool granted)
        {
            if (granted)
                startCamera();
            else
                showOverlayOnly();
        };

        Cameras::Camera::requestPermission(onAnswer);
    }

    // Timer-driven, not render-driven, so it fires even when no camera ever
    // delivers a frame.
    void armAutoQuit()
    {
        auto seconds =
            Strings::parseOr(getEnvValue("EACP_DEMO_AUTOQUIT_SECONDS"), 0.0);

        if (seconds <= 0.0)
            return;

        quitDeadline.emplace(Time::MS {(std::int64_t) (seconds * 1000.0)});
        quitTimer.emplace(
            [this]
            {
                if (!quitDeadline->expired())
                    return;

                LOG("auto-quit: ",
                    view.overlayTicks,
                    " ticks, ",
                    view.framesWithImage,
                    " with image");
                Apps::quit();
            },
            100);
    }

    Cameras::Camera camera;
    DemoCameraView view;
    Graphics::Window window {view, makeOptions()};
    // nullopt = system default. What the Camera menu's checkmarks read.
    std::optional<std::string> selectedDeviceId;
    std::optional<Threads::Timer> quitTimer;
    std::optional<Time::Deadline> quitDeadline;
};
} // namespace
} // namespace CameraViewDemoDemo

EACP_DEMO(CameraViewDemo)
{
    return eacp::Apps::run<CameraApp>();
}
