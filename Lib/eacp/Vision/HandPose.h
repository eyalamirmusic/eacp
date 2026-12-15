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
// The 21 joints of a hand, in MediaPipe Hands' landmark order: the value of
// each is its MediaPipe index (WRIST = 0 ... PINKY_TIP = 20), so code ported
// from a MediaPipe landmark array indexes Hand::joints the same way.
// getMediaPipeName gives MediaPipe's name for each, and the comments give
// Vision's (VNHumanHandPoseObservationJointName...), which calls the thumb's
// MCP joint "MP" and the pinky "little".
enum class HandJoint
{
    wrist, // WRIST, Wrist
    thumbCMC, // THUMB_CMC, ThumbCMC
    thumbMCP, // THUMB_MCP, ThumbMP
    thumbIP, // THUMB_IP, ThumbIP
    thumbTip, // THUMB_TIP, ThumbTip
    indexMCP, // INDEX_FINGER_MCP, IndexMCP
    indexPIP, // INDEX_FINGER_PIP, IndexPIP
    indexDIP, // INDEX_FINGER_DIP, IndexDIP
    indexTip, // INDEX_FINGER_TIP, IndexTip
    middleMCP, // MIDDLE_FINGER_MCP, MiddleMCP
    middlePIP, // MIDDLE_FINGER_PIP, MiddlePIP
    middleDIP, // MIDDLE_FINGER_DIP, MiddleDIP
    middleTip, // MIDDLE_FINGER_TIP, MiddleTip
    ringMCP, // RING_FINGER_MCP, RingMCP
    ringPIP, // RING_FINGER_PIP, RingPIP
    ringDIP, // RING_FINGER_DIP, RingDIP
    ringTip, // RING_FINGER_TIP, RingTip
    littleMCP, // PINKY_MCP, LittleMCP
    littlePIP, // PINKY_PIP, LittlePIP
    littleDIP, // PINKY_DIP, LittleDIP
    littleTip // PINKY_TIP, LittleTip
};

constexpr int handJointCount = 21;

// "wrist", "thumbCMC", ... "littleTip": the enumerator's own name.
std::string_view getJointName(HandJoint joint);

// "WRIST", "THUMB_CMC", ... "PINKY_TIP": MediaPipe's HandLandmark name.
std::string_view getMediaPipeName(HandJoint joint);

// The joint a MediaPipe landmark index (0-20) names, or nullopt out of range.
std::optional<HandJoint> jointFromMediaPipeIndex(int index);

// Two joints a bone joins: MediaPipe's HAND_CONNECTIONS, in its order.
struct HandConnection
{
    HandJoint from = HandJoint::wrist;
    HandJoint to = HandJoint::wrist;
};

constexpr int handConnectionCount = 21;

const Array<HandConnection, handConnectionCount>& getHandConnections();

// Which hand it is, as the backend judges it from the image as given. A
// mirrored image (a selfie preview) shows a left hand as a right one, so feed
// the detector unmirrored frames, which is what Camera delivers. MediaPipe
// Hands labels its input as if it were mirrored: on an unmirrored image its
// "Left" is this API's right, and the reverse.
enum class Chirality
{
    unknown,
    left,
    right
};

// A joint's place in the image, normalized to 0..1 on both axes with the
// origin at the top-left and y growing downward (eacp's y-down convention,
// and MediaPipe's x and y). The image is the frame turned upright by its
// rotationDegrees and not mirrored. confidence is 0..1; 0 means the backend
// did not place this joint, and position is then (0, 0).
struct HandJointPoint
{
    Graphics::Point position;
    float confidence = 0.0f;
};

struct Hand
{
    const HandJointPoint& operator[](HandJoint joint) const;
    HandJointPoint& operator[](HandJoint joint);

    // The hand as a horizontally mirrored image shows it (x becomes 1 - x),
    // for drawing over a mirrored preview. Chirality is kept: the hand is
    // still the one it was.
    Hand mirrored() const;

    Chirality chirality = Chirality::unknown;

    // 0..1, how sure the backend is that this is a hand.
    float confidence = 0.0f;

    // Indexed by HandJoint, MediaPipe's landmark order.
    Array<HandJointPoint, handJointCount> joints;
};

struct HandPoseResult
{
    // False where there is no hand-pose backend: hands is then always empty.
    bool isSupported = false;

    Vector<Hand> hands;

    // The upright image's size in pixels (a quarter-turned frame's width and
    // height swapped), for turning normalized positions into pixels.
    int imageWidth = 0;
    int imageHeight = 0;

    // The camera frame's timestampSeconds; 0 for an Image.
    double timestampSeconds = 0.0;

    // Why detection failed, when it did; empty otherwise and where it is
    // unsupported.
    std::string error;
};

struct HandPoseOptions
{
    // The most hands to report, at least 1.
    int maxHands = 2;
};

// Whether this platform has a hand-pose backend: Vision on macOS and iOS.
bool isHandPoseAvailable();

// Detects hands in an image, blocking the calling thread for the whole
// detection (tens of milliseconds): call it off the main thread, or use
// HandPoseDetector. Any thread. Where unavailable it returns at once with
// isSupported false.
HandPoseResult detectHands(const Graphics::Image& image,
                           const HandPoseOptions& options = {});

// Coordinate helpers, pure, exposed for testing and for backends to share.
//
// A bottom-left-origin normalized point (Vision's, Core Graphics') in the
// top-left-origin convention above.
Graphics::Point fromBottomLeftOrigin(Graphics::Point point);

// A normalized point in a frame's buffer, as the camera delivered it, in the
// upright image: the buffer turned clockwise by rotationDegrees (0, 90, 180 or
// 270; anything else is taken modulo 360 and rounded down to a quarter turn),
// the turn CameraFrame::rotationDegrees asks for and CameraView draws.
Graphics::Point toUpright(Graphics::Point point, int rotationDegrees);

// x becomes 1 - x.
Graphics::Point mirrorHorizontally(Graphics::Point point);

// Runs detection on a shared pool thread and delivers each result on the main
// thread through onResult. One detection at a time: a frame offered while one
// is in flight (until its result has been delivered) is dropped, so a camera
// faster than the detector costs nothing but the skipped frames.
//
// Construct, configure and destroy it on the main thread. process() may be
// called from any thread, the camera's frame callback included; stop the
// camera (or clear its frame callback) before destroying the detector. A
// result still in flight when it is destroyed is dropped. Where unavailable,
// each accepted frame is answered with an empty result with isSupported
// false.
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

    // Offers a camera frame, from inside the frame callback. The frame's
    // pixel buffer (CVPixelBuffer on Apple) is retained, not copied, for the
    // detection. Returns false when the frame was dropped because a detection
    // is in flight.
    bool process(const Cameras::CameraFrame& frame);

    // Offers an image, which is shared rather than copied. False when dropped.
    bool process(const Graphics::Image& image);

    // Whether a detection is in flight, its result not yet delivered.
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
