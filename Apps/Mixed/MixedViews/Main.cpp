#include <eacp/CameraView/CameraView.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/WebView/WebView.h>
#include <algorithm>
#include <cmath>

#include <Gallery/Demo.h>
#include <Gallery/WebPage.h>

namespace MixedViewsDemo
{
using namespace eacp;

namespace
{
// The native GPU camera view, with overlay parameters driven live from the web
// sliders. tint washes the frame like a colour filter; the reticle is an
// AR-style marker whose size and orbit speed track their sliders. setMirrored
// (the camera view's own native control) is toggled from the web checkbox.
struct ControlledCameraView final : Cameras::CameraView
{
    void update(Threads::FrameTime frameTime) override
    {
        orbitPhase += orbitSpeed * static_cast<float>(frameTime.delta);

        if (autoQuitSeconds > 0.0 && frameTime.time >= autoQuitSeconds)
            Apps::quit();
    }

    void drawOverlay(Sprites::SpriteRenderer& sprites,
                     const Graphics::Rect& imageArea) override
    {
        auto area = (imageArea.w > 0.0f && imageArea.h > 0.0f) ? imageArea
                                                               : getLocalBounds();

        if (tintStrength > 0.0f)
            sprites.fillRect(
                area, Graphics::Color::fromHSV(tintHue, 0.85f, 1.0f, tintStrength));

        auto center = area.center();
        auto radius = 0.28f * std::min(area.w, area.h);
        auto bx = center.x + std::cos(orbitPhase) * radius;
        auto by = center.y + std::sin(orbitPhase) * radius;
        auto half = reticleSize * 0.5f;

        sprites.drawRect({bx - half, by - half, reticleSize, reticleSize},
                         {1.0f, 0.85f, 0.2f, 0.95f},
                         3.0f);
        sprites.drawLine({bx - half - 6.0f, by},
                         {bx + half + 6.0f, by},
                         {1.0f, 1.0f, 1.0f, 0.85f},
                         1.5f);
        sprites.drawLine({bx, by - half - 6.0f},
                         {bx, by + half + 6.0f},
                         {1.0f, 1.0f, 1.0f, 0.85f},
                         1.5f);
    }

    // Written from the web bridge (main thread), read here while rendering.
    float tintHue = 200.0f; // degrees
    float tintStrength = 0.0f; // overlay alpha, 0..1
    float reticleSize = 28.0f; // logical units
    float orbitSpeed = 1.2f; // radians / second
    float orbitPhase = 0.0f;
    double autoQuitSeconds = 0.0;
};

Graphics::WebView::Options transparentOptions()
{
    auto options = Graphics::WebView::Options {};
    options.transparentBackground = true;
    options.trustedOrigins = {"https://localhost"};
    return options;
}

// Stacks the native camera view under a full-window transparent WebView: the
// camera shows through everywhere the page is transparent, and the page's
// floating slider panel is the only opaque region.
struct MixedRoot final : Graphics::View
{
    MixedRoot()
    {
        addChildren({cameraView, controls});

        cameraView.setMirrored(true); // front-camera-style preview by default
        wireBridge();
    }

    void resized() override
    {
        auto bounds = getLocalBounds();
        cameraView.setBounds(bounds);
        controls.setBounds(bounds);
    }

    void wireBridge()
    {
        controls.addScriptMessageHandler(
            "tintHue",
            [this](const std::string& v)
            { cameraView.tintHue = Strings::parseFloatOr(v, cameraView.tintHue); });

        controls.addScriptMessageHandler(
            "tintStrength",
            [this](const std::string& v)
            { cameraView.tintStrength = Strings::parseFloatOr(v) / 100.0f; });

        controls.addScriptMessageHandler("reticleSize",
                                         [this](const std::string& v)
                                         {
                                             cameraView.reticleSize =
                                                 Strings::parseFloatOr(
                                                     v, cameraView.reticleSize);
                                         });

        controls.addScriptMessageHandler(
            "orbitSpeed",
            [this](const std::string& v)
            { cameraView.orbitSpeed = Strings::parseFloatOr(v) / 100.0f; });

        controls.addScriptMessageHandler("mirror",
                                         [this](const std::string& v)
                                         { cameraView.setMirrored(v == "1"); });

        controls.loadHTML(Gallery::webPage("MixedViewsPage"), "https://localhost/");
    }

    ControlledCameraView cameraView;
    Graphics::WebView controls {transparentOptions()};
};

struct MixedViewsApp
{
    MixedViewsApp()
    {
        root.cameraView.autoQuitSeconds =
            Strings::parseOr(getEnvValue("EACP_DEMO_AUTOQUIT_SECONDS"), 0.0);

        root.cameraView.attach(camera);
        beginCapture();
    }

    ~MixedViewsApp() { camera.stop(); }

    void startCamera()
    {
        auto config = Cameras::CameraConfig {};
        config.width = 1280;
        config.height = 720;
        camera.start(config);
    }

    void beginCapture()
    {
        switch (Cameras::Camera::permissionStatus())
        {
            case Cameras::PermissionStatus::Granted:
                startCamera();
                break;
            case Cameras::PermissionStatus::NotDetermined:
                Cameras::Camera::requestPermission(
                    [this](bool granted)
                    {
                        if (granted)
                            startCamera();
                    });
                break;
            default:
                Console::print("Camera access not granted; showing overlay only.");
                break;
        }
    }

    Cameras::Camera camera;
    MixedRoot root;
    Graphics::Window window {
        root,
        {.title = "eacp Mixed — Camera + transparent WebView controls",
         .width = 1280,
         .height = 720}};
};
} // namespace
} // namespace MixedViewsDemo

EACP_DEMO(MixedViews)
{
    return eacp::Apps::run<MixedViewsApp>();
}
