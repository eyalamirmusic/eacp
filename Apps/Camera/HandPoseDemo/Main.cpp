#include <eacp/CameraView/CameraView.h>
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/GPU/GPU.h>
#include <eacp/Vision/HandPose.h>

#include <Gallery/Demo.h>

namespace HandPoseDemoDemo
{
using namespace eacp;

namespace
{
// The live camera, mirrored like a webcam on the desktop (a phone's default
// camera faces away, so it is not), with each detected hand's bones and
// joints drawn over it: green for a left hand, orange for a right one, grey
// when the backend cannot tell. The hands arrive on the main thread and are
// drawn on the render pass, so they are handed over under a lock.
struct HandOverlayView final : Cameras::CameraView
{
    HandOverlayView() { setMirrored(isMirrored); }

    static constexpr bool isMirrored = !Platform::isIOS() && !Platform::isAndroid();

    void setHands(const Vector<Vision::Hand>& handsToUse)
    {
        auto lock = Threads::ScopedLock {mutex};
        hands = handsToUse;
    }

    void drawOverlay(Sprites::SpriteRenderer& sprites,
                     const Graphics::Rect& imageArea) override
    {
        auto lock = Threads::ScopedLock {mutex};

        for (const auto& hand: hands)
            drawHand(sprites, isMirrored ? hand.mirrored() : hand, imageArea);
    }

    static Graphics::Color colorFor(Vision::Chirality chirality)
    {
        switch (chirality)
        {
            case Vision::Chirality::left:
                return {0.3f, 1.0f, 0.45f, 0.95f};
            case Vision::Chirality::right:
                return {1.0f, 0.6f, 0.2f, 0.95f};
            default:
                return {0.8f, 0.8f, 0.8f, 0.95f};
        }
    }

    static Graphics::Point toView(Graphics::Point normalized,
                                  const Graphics::Rect& imageArea)
    {
        return {imageArea.x + normalized.x * imageArea.w,
                imageArea.y + normalized.y * imageArea.h};
    }

    static void drawHand(Sprites::SpriteRenderer& sprites,
                         const Vision::Hand& hand,
                         const Graphics::Rect& imageArea)
    {
        auto color = colorFor(hand.chirality);

        for (const auto& bone: Vision::getHandConnections())
        {
            const auto& from = hand[bone.from];
            const auto& to = hand[bone.to];

            if (from.confidence > 0.0f && to.confidence > 0.0f)
                sprites.drawLine(toView(from.position, imageArea),
                                 toView(to.position, imageArea),
                                 color,
                                 3.0f);
        }

        for (const auto& joint: hand.joints)
        {
            if (joint.confidence <= 0.0f)
                continue;

            auto center = toView(joint.position, imageArea);
            sprites.fillRect({center.x - 4.0f, center.y - 4.0f, 8.0f, 8.0f},
                             {1.0f, 1.0f, 1.0f, joint.confidence});
        }
    }

    Threads::Mutex mutex;
    Vector<Vision::Hand> hands;
};

struct HandPoseApp
{
    HandPoseApp()
    {
        if (!Vision::HandPoseDetector::isAvailable())
            LOG("Hand pose is not available on this platform; showing the camera only.");

        detector.onResult = [this](const Vision::HandPoseResult& result)
        { showResult(result); };

        camera.setFrameCallback([this](const Cameras::CameraFrame& frame)
                                { detector.process(frame); });

        view.attach(camera);
        beginCapture();
    }

    ~HandPoseApp()
    {
        camera.stop();
        camera.setFrameCallback({});
    }

    void showResult(const Vision::HandPoseResult& result)
    {
        if (!result.error.empty())
            LOG_ONCE("Hand pose failed: ", result.error);

        if (result.hands.size() != lastHandCount)
        {
            lastHandCount = result.hands.size();
            LOG("hands: ", lastHandCount);
        }

        view.setHands(result.hands);
    }

    void startCamera()
    {
        auto config = Cameras::CameraConfig {};
        config.width = 1280;
        config.height = 720;
        camera.start(config);
    }

    void beginCapture()
    {
        if (Cameras::Camera::permissionStatus()
            == Cameras::PermissionStatus::Granted)
        {
            startCamera();
            return;
        }

        Cameras::Camera::requestPermission(
            [this](bool granted)
            {
                if (granted)
                    startCamera();
                else
                    LOG("Camera access not granted.");
            });
    }

    Vision::HandPoseDetector detector {{.maxHands = 2}};
    Cameras::Camera camera;
    HandOverlayView view;
    Graphics::Window window {
        view, {.title = "eacp Hand Pose", .width = 1280, .height = 720}};
    int lastHandCount = 0;
};
} // namespace
} // namespace HandPoseDemoDemo

EACP_DEMO(HandPoseDemo)
{
    return eacp::Apps::run<HandPoseApp>();
}
