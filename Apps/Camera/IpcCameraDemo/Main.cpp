#include <eacp/CameraView/CameraView.h>
#include <eacp/GPU/GPU.h>
#include <eacp/Graphics/Menu/Menu.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/Network/Network.h>

#include <optional>
#include <string>

#include <Gallery/Demo.h>

// One camera, two processes. The first instance claims the channel name,
// opens the camera and shows it locally through CameraView's zero-copy
// path, then launches this same executable again; the second instance
// loses the claim and dials in as a viewer. Every fresh frame is shipped
// over the message channel as [u32 width][u32 height][BGRA bytes] and
// drawn on the viewer's GPU view with the same CPU-upload path Windows
// display uses. The pair exercises the whole pipeline: capture, zero-copy
// local display, IPC transport, remote texture upload.
//
// Frames ride the raw Messenger, not the RPC bridge: megabytes of pixels
// are exactly what the length-prefixed binary framing is for, and exactly
// what JSON is not.
namespace IpcCameraDemoDemo
{
using namespace eacp;
using namespace Graphics;

namespace
{
constexpr auto channelName = "com.eacp.ipccamdemo";
constexpr auto frameHeaderBytes = 8;

void appendU32(std::string& out, std::uint32_t value)
{
    for (auto shift = 0; shift < 32; shift += 8)
        out += (char) ((value >> shift) & 0xff);
}

std::uint32_t readU32(const char* bytes)
{
    auto value = std::uint32_t {0};

    for (auto index = 0; index < 4; ++index)
        value |= (std::uint32_t) (unsigned char) bytes[index] << (index * 8);

    return value;
}

std::string encodeFrame(const Cameras::CameraFrame& frame)
{
    auto width = frame.width();
    auto height = frame.height();
    auto rowBytes = width * 4;

    auto message = std::string {};
    message.reserve((std::size_t) (frameHeaderBytes + rowBytes * height));

    appendU32(message, (std::uint32_t) width);
    appendU32(message, (std::uint32_t) height);

    const auto* pixels = (const char*) frame.data();

    if (frame.bytesPerRow() == rowBytes)
        message.append(pixels, (std::size_t) (rowBytes * height));
    else
        for (auto row = 0; row < height; ++row)
            message.append(pixels + row * frame.bytesPerRow(),
                           (std::size_t) rowBytes);

    return message;
}

WindowOptions windowOptionsFor(bool isCamera)
{
    auto options = WindowOptions {};
    options.width = 960;
    options.height = 540;
    options.title = isCamera ? "IPC Camera - capturing" : "IPC Camera - Viewer";
    options.initialPosition = isCamera ? Point {80.f, 120.f} : Point {1060.f, 120.f};
    return options;
}
} // namespace

// The receiving end of the feed: whole BGRA frames arrive on the main
// thread and the next vsync uploads them into a persistent texture - the
// render body is CameraView::renderCpuUpload with the camera swapped for
// a remote peer.
struct RemoteFrameView final : GPU::GPUView
{
    RemoteFrameView()
    {
        setSampleCount(1);
        setContinuous(true);
    }

    void showFrame(int frameWidth, int frameHeight, std::string framedToUse)
    {
        width = frameWidth;
        height = frameHeight;
        framed = std::move(framedToUse);
        fresh = true;

        if (++framesShown % 30 == 0)
            Console::print(Strings::format(
                "viewer showed {} frames ({}x{})", framesShown, width, height));
    }

    void render(GPU::Frame& frame) override
    {
        auto bounds = getLocalBounds();
        auto size = Point {bounds.w, bounds.h};

        // A resize is a new logical size and nothing more: the pipelines the
        // renderer compiled are unaffected by it.
        if (!renderer.has_value())
            renderer.emplace(size, sampleCount());
        else
            renderer->setLogicalSize(size);

        if (fresh)
        {
            auto sizeChanged = !texture.has_value() || texture->width() != width
                               || texture->height() != height;

            if (sizeChanged)
            {
                auto descriptor = GPU::TextureDescriptor {};
                descriptor.width = width;
                descriptor.height = height;
                descriptor.format = GPU::TextureFormat::BGRA8Unorm;
                texture.emplace(GPU::Device::shared().makeTexture(descriptor));
            }

            texture->update((const std::uint8_t*) framed.data() + frameHeaderBytes);
            fresh = false;
        }

        auto pass = frame.beginPass({Color::black()});

        if (!texture.has_value() || !texture->isValid() || width <= 0)
            return;

        renderer->begin(pass);

        auto imageArea = Cameras::CameraView::computeImageArea(
            bounds.w, bounds.h, width, height, Cameras::CameraView::Fit::Contain);
        // Linear: the frame is fitted to the window by an arbitrary factor, so
        // the default Nearest would alias it.
        renderer->drawTexture(
            *texture,
            imageArea,
            false,
            false,
            Graphics::Color::white(),
            {GPU::TextureFilter::Linear, GPU::TextureAddressMode::Clamp});

        renderer->end();
    }

    int width = 0;
    int height = 0;

    // The whole framed message, kept as it arrived - taking it uncut is
    // what makes the handoff copy-free. Pixels start frameHeaderBytes in.
    std::string framed;
    bool fresh = false;
    int framesShown = 0;

    std::optional<Sprites::SpriteRenderer> renderer;
    std::optional<GPU::Texture> texture;
};

struct IpcCameraApp
{
    // Claiming the name is the role decision: winner captures, loser views.
    IpcCameraApp()
    {
        try
        {
            server.emplace(channelName);
        }
        catch (const IPC::Error&)
        {
        }

        if (server)
            becomeCamera();
        else
            becomeViewer();

        armAutoQuit();
    }

    ~IpcCameraApp()
    {
        if (camera)
            camera->stop();
    }

    void becomeCamera()
    {
        server->onClient = [this](IPC::Messenger& viewer)
        {
            {
                auto guard = Threads::ScopedLock {viewersMutex};
                viewers.add(&viewer);
            }

            updateCameraTitle();

            viewer.onDisconnected = [this, leaving = &viewer]
            {
                {
                    auto guard = Threads::ScopedLock {viewersMutex};
                    viewers.eraseIf([leaving](IPC::Messenger* candidate)
                                    { return candidate == leaving; });
                }

                updateCameraTitle();
            };
        };

        launchSecondInstance();

        camera.emplace();
        camera->setFrameCallback([this](const Cameras::CameraFrame& frame)
                                 { ship(frame); });
        cameraView.emplace();
        cameraView->setMirrored(true);
        cameraView->attach(*camera);

        window.emplace(windowOptionsFor(true));
        window->setContentView(*cameraView);

        installMenuBar();
        beginCapture();
    }

    // The same Camera menu CameraViewDemo builds: every device the system
    // reports, checkable, the mark following selectedDeviceId live. Only the
    // capturing instance installs it — the viewer owns no camera to pick.
    void installMenuBar()
    {
        auto cameraMenu = Menu {"Camera"};

        cameraMenu.add(MenuItem::withCheckableAction(
            "System Default",
            [this] { selectDevice({}); },
            [this] { return !selectedDeviceId.has_value(); }));

        cameraMenu.addSeparator();

        for (const auto& device: Cameras::Camera::devices())
            cameraMenu.add(MenuItem::withCheckableAction(
                device.name,
                [this, id = device.id] { selectDevice(id); },
                [this, id = device.id] { return selectedDeviceId == id; }));

        auto bar = MenuBar {};
        bar.add(standardApplicationMenu("IPC Camera"));
        bar.add(std::move(cameraMenu));

        setApplicationMenuBar(bar, *window);
    }

    // Restarting the session leaves everything downstream of it alone: the
    // view follows the Camera object, and the frame callback shipping to the
    // viewers outlives the session too — so the feed picks straight back up on
    // the new device without the client noticing a switch happened.
    void selectDevice(std::optional<std::string> deviceId)
    {
        if (selectedDeviceId == deviceId)
            return;

        selectedDeviceId = std::move(deviceId);
        Console::print(Strings::format("switching camera to {}",
                                       selectedDeviceId ? *selectedDeviceId
                                                        : "system default"));

        if (camera->isRunning())
        {
            camera->stop();
            startCamera();
        }
        else
        {
            beginCapture();
        }
    }

    void becomeViewer()
    {
        remoteView.emplace();
        window.emplace(windowOptionsFor(false));
        window->setContentView(*remoteView);

        link.emplace(channelName);
        link->onConnected = [this]
        { window->setTitle("IPC Camera - Viewer (live)"); };
        link->onDisconnected = [this]
        { window->setTitle("IPC Camera - Viewer (feed ended)"); };
        link->onMessage = [this](std::string message)
        { showFrame(std::move(message)); };
    }

    // Runs on the capture thread the moment a frame lands, so nothing
    // waits on a poll tick. Messenger::send is safe from any thread; the
    // mutex only fences the viewer list against arrivals and departures
    // on the main thread. A viewer that stops draining stalls this thread,
    // and the camera's discardLateFrames turns the stall into dropped
    // frames - latest wins.
    void ship(const Cameras::CameraFrame& frame)
    {
        if (frame.data() == nullptr || frame.width() <= 0 || frame.height() <= 0)
            return;

        auto guard = Threads::ScopedLock {viewersMutex};

        if (viewers.size() == 0)
            return;

        auto message = encodeFrame(frame);

        for (auto* viewer: viewers)
            viewer->send(message);

        if (++framesSent % 30 == 0)
            Console::print(Strings::format("camera shipped {} frames ({}x{})",
                                           framesSent,
                                           frame.width(),
                                           frame.height()));
    }

    void showFrame(std::string message)
    {
        auto messageBytes = (std::int64_t) message.size();

        if (messageBytes < frameHeaderBytes)
            return;

        auto width = (int) readU32(message.data());
        auto height = (int) readU32(message.data() + 4);
        auto expected = (std::int64_t) width * height * 4;

        if (width <= 0 || height <= 0 || messageBytes - frameHeaderBytes != expected)
            return;

        remoteView->showFrame(width, height, std::move(message));
    }

    void beginCapture()
    {
        switch (Cameras::Camera::permissionStatus())
        {
            case Cameras::PermissionStatus::Granted:
                startCamera();
                break;
            case Cameras::PermissionStatus::NotDetermined:
                // Headless runs (CI) must not summon the system permission
                // dialog; they simply show no image.
                if (!Apps::getAppEnvironment().headless)
                    Cameras::Camera::requestPermission(
                        [this](bool granted)
                        {
                            if (granted)
                                startCamera();
                        });
                break;
            default:
                Console::print("Camera access not granted; nothing to ship.");
                break;
        }
    }

    void startCamera()
    {
        auto config = Cameras::CameraConfig {};
        config.width = 1280;
        config.height = 720;
        config.deviceId = selectedDeviceId;
        camera->start(config);
    }

    void updateCameraTitle()
    {
        auto count = viewers.size();
        window->setTitle("IPC Camera - capturing (" + std::to_string(count)
                         + (count == 1 ? " viewer)" : " viewers)"));
    }

    void launchSecondInstance()
    {
        auto& arguments = Apps::getAppEnvironment().commandLineArgs;

        if (arguments.size() == 0)
            return;

        auto options = Processes::ProcessOptions {};
        options.executable = arguments[0];
        options.arguments = Gallery::relaunchArguments();
        options.captureOutput = false;
        child.emplace(std::move(options));
    }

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
                if (quitDeadline->expired())
                    Apps::quit();
            },
            4);
    }

    std::optional<IPC::MessageServer> server;
    Threads::Mutex viewersMutex;
    Vector<IPC::Messenger*> viewers;
    std::optional<Cameras::Camera> camera;
    std::optional<Cameras::CameraView> cameraView;
    // nullopt = system default. What the Camera menu's checkmarks read.
    std::optional<std::string> selectedDeviceId;
    int framesSent = 0;

    std::optional<IPC::Messenger> link;
    std::optional<RemoteFrameView> remoteView;

    std::optional<Window> window;
    std::optional<Processes::Process> child;
    std::optional<Threads::Timer> quitTimer;
    std::optional<Time::Deadline> quitDeadline;
};
} // namespace IpcCameraDemoDemo

EACP_DEMO(IpcCameraDemo)
{
    return Apps::run<IpcCameraApp>(argc, argv);
}
