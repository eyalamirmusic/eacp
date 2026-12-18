#pragma once

#include <eacp/Graphics/Primitives/Primitives.h>

namespace eacp::Graphics
{
class Image;
}

namespace eacp::Cameras
{
class CameraFrame;
}

namespace eacp::Vision
{
// Each joint's value is its MediaPipe Hands landmark index.
enum class HandJoint
{
    wrist,
    thumbCMC,
    thumbMCP,
    thumbIP,
    thumbTip,
    indexMCP,
    indexPIP,
    indexDIP,
    indexTip,
    middleMCP,
    middlePIP,
    middleDIP,
    middleTip,
    ringMCP,
    ringPIP,
    ringDIP,
    ringTip,
    littleMCP,
    littlePIP,
    littleDIP,
    littleTip
};

constexpr int handJointCount = 21;

std::string_view getJointName(HandJoint joint);
std::string_view getMediaPipeName(HandJoint joint);
std::optional<HandJoint> jointFromMediaPipeIndex(int index);

struct HandConnection
{
    HandJoint from = HandJoint::wrist;
    HandJoint to = HandJoint::wrist;
};

constexpr int handConnectionCount = 21;

// MediaPipe's HAND_CONNECTIONS, in its order.
const Array<HandConnection, handConnectionCount>& getHandConnections();

// Judged on the image as given: feed unmirrored frames, as Camera delivers.
enum class Chirality
{
    unknown,
    left,
    right
};

// position is normalized 0..1, top-left origin, in the upright unmirrored
// frame. confidence is 0..1; 0 means not placed, and position is then (0, 0).
struct HandJointPoint
{
    Graphics::Point position;
    float confidence = 0.0f;
};

struct Hand
{
    const HandJointPoint& operator[](HandJoint joint) const;
    HandJointPoint& operator[](HandJoint joint);

    // For drawing over a mirrored preview: x becomes 1 - x, chirality is kept.
    Hand mirrored() const;

    Chirality chirality = Chirality::unknown;

    // 0..1
    float confidence = 0.0f;

    Array<HandJointPoint, handJointCount> joints;
};

struct HandPoseResult
{
    // False where there is no hand-pose backend; hands is then empty.
    bool isSupported = false;

    Vector<Hand> hands;

    // The upright image's size, in pixels.
    int imageWidth = 0;
    int imageHeight = 0;

    // The camera frame's timestampSeconds; 0 for an Image.
    double timestampSeconds = 0.0;

    // Empty unless detection failed.
    std::string error;
};

struct HandPoseOptions
{
    // At least 1.
    int maxHands = 2;
};

bool isHandPoseAvailable();

// Any thread; blocks for the whole detection (tens of milliseconds).
HandPoseResult detectHands(const Graphics::Image& image,
                           const HandPoseOptions& options = {});

// A bottom-left-origin normalized point, in top-left origin.
Graphics::Point fromBottomLeftOrigin(Graphics::Point point);

// Turns a normalized buffer point clockwise by rotationDegrees, rounded down to
// a quarter turn: the turn CameraView draws.
Graphics::Point toUpright(Graphics::Point point, int rotationDegrees);

Graphics::Point mirrorHorizontally(Graphics::Point point);

// Main thread only, except process(). Stop the camera before destroying it.
class HandPoseDetector
{
public:
    explicit HandPoseDetector(const HandPoseOptions& optionsToUse = {});
    ~HandPoseDetector();

    HandPoseDetector(const HandPoseDetector&) = delete;
    HandPoseDetector& operator=(const HandPoseDetector&) = delete;

    static bool isAvailable() { return isHandPoseAvailable(); }

    void setOptions(const HandPoseOptions& optionsToUse);
    HandPoseOptions getOptions() const;

    // Any thread, the frame callback included; retains the frame's pixel
    // buffer. False when dropped because a detection is in flight.
    bool process(const Cameras::CameraFrame& frame);

    // Any thread; shares the image. False when dropped.
    bool process(const Graphics::Image& image);

    // True until the in-flight result has been delivered.
    bool isBusy() const;

    // Main thread, once per accepted frame.
    std::function<void(const HandPoseResult&)> onResult =
        [](const HandPoseResult&) {};

private:
    struct State;

    bool submit(std::function<HandPoseResult(const HandPoseOptions&)> detect);

    std::shared_ptr<State> state;
};
} // namespace eacp::Vision
