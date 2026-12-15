#include "Common.h"

namespace HandPoseTests
{
constexpr auto mediaPipeNames = Array<std::string_view, handJointCount> {
    "WRIST",
    "THUMB_CMC",
    "THUMB_MCP",
    "THUMB_IP",
    "THUMB_TIP",
    "INDEX_FINGER_MCP",
    "INDEX_FINGER_PIP",
    "INDEX_FINGER_DIP",
    "INDEX_FINGER_TIP",
    "MIDDLE_FINGER_MCP",
    "MIDDLE_FINGER_PIP",
    "MIDDLE_FINGER_DIP",
    "MIDDLE_FINGER_TIP",
    "RING_FINGER_MCP",
    "RING_FINGER_PIP",
    "RING_FINGER_DIP",
    "RING_FINGER_TIP",
    "PINKY_MCP",
    "PINKY_PIP",
    "PINKY_DIP",
    "PINKY_TIP",
};

// mediapipe.solutions.hands.HAND_CONNECTIONS, as landmark index pairs.
constexpr int mediaPipeConnections[handConnectionCount][2] = {
    {0, 1},   {1, 2},   {2, 3},   {3, 4},   {0, 5},   {5, 6},   {6, 7},
    {7, 8},   {5, 9},   {9, 10},  {10, 11}, {11, 12}, {9, 13},  {13, 14},
    {14, 15}, {15, 16}, {13, 17}, {0, 17},  {17, 18}, {18, 19}, {19, 20},
};

auto tJointOrder = test("HandPose/jointOrderIsMediaPipes") = []
{
    for (auto index = 0; index < handJointCount; ++index)
    {
        auto joint = jointFromMediaPipeIndex(index);
        check(joint.has_value());
        check((int) *joint == index);
        check(getMediaPipeName(*joint) == mediaPipeNames[index]);
    }

    check(!jointFromMediaPipeIndex(-1).has_value());
    check(!jointFromMediaPipeIndex(handJointCount).has_value());
};

auto tJointNames = test("HandPose/jointNames") = []
{
    check(getJointName(HandJoint::wrist) == "wrist");
    check(getJointName(HandJoint::thumbMCP) == "thumbMCP");
    check(getJointName(HandJoint::indexTip) == "indexTip");
    check(getJointName(HandJoint::littleTip) == "littleTip");
    check((int) HandJoint::littleTip == handJointCount - 1);
};

auto tConnections = test("HandPose/connectionsAreMediaPipes") = []
{
    const auto& connections = getHandConnections();

    for (auto index = 0; index < handConnectionCount; ++index)
    {
        check((int) connections[index].from == mediaPipeConnections[index][0]);
        check((int) connections[index].to == mediaPipeConnections[index][1]);
    }
};

auto tBottomLeft = test("HandPose/fromBottomLeftOrigin") = []
{
    check(pointEquals(fromBottomLeftOrigin({0.0f, 0.0f}), 0.0f, 1.0f));
    check(pointEquals(fromBottomLeftOrigin({0.25f, 0.9f}), 0.25f, 0.1f));
};

auto tUpright = test("HandPose/toUprightTurnsClockwise") = []
{
    auto topLeft = Graphics::Point {0.0f, 0.0f};
    auto topRight = Graphics::Point {1.0f, 0.0f};
    auto point = Graphics::Point {0.2f, 0.1f};

    check(pointEquals(toUpright(point, 0), 0.2f, 0.1f));

    // A clockwise quarter turn takes the buffer's top-left to the top-right.
    check(pointEquals(toUpright(topLeft, 90), 1.0f, 0.0f));
    check(pointEquals(toUpright(topRight, 90), 1.0f, 1.0f));
    check(pointEquals(toUpright(point, 90), 0.9f, 0.2f));

    check(pointEquals(toUpright(point, 180), 0.8f, 0.9f));

    check(pointEquals(toUpright(topLeft, 270), 0.0f, 1.0f));
    check(pointEquals(toUpright(point, 270), 0.1f, 0.8f));

    check(pointEquals(toUpright(point, -90), 0.1f, 0.8f));
    check(pointEquals(toUpright(point, 450), 0.9f, 0.2f));
};

auto tMirror = test("HandPose/mirroredFlipsPlacedJointsOnly") = []
{
    check(pointEquals(mirrorHorizontally({0.25f, 0.5f}), 0.75f, 0.5f));

    auto hand = Hand {};
    hand.chirality = Chirality::left;
    hand[HandJoint::indexTip] = {{0.25f, 0.5f}, 0.9f};

    auto flipped = hand.mirrored();

    check(flipped.chirality == Chirality::left);
    check(pointEquals(flipped[HandJoint::indexTip].position, 0.75f, 0.5f));
    check(Maths::nearlyEqual(flipped[HandJoint::indexTip].confidence, 0.9f));
    check(pointEquals(flipped[HandJoint::wrist].position, 0.0f, 0.0f));
    check(pointEquals(
        flipped.joints[(int) HandJoint::indexTip].position, 0.75f, 0.5f));
};

auto tAvailable = test("HandPose/availableOnAppleOnly") = []
{
    check(isHandPoseAvailable() == Platform::isApple());
    check(HandPoseDetector::isAvailable() == Platform::isApple());
};

auto tBlankImage = test("HandPose/blankImageHasNoHands") = []
{
    auto result = detectHands(makeBlankImage(256, 192));

    check(result.isSupported == Platform::isApple());
    check(result.hands.empty());
    check(result.error.empty());

    if (Platform::isApple())
    {
        check(result.imageWidth == 256);
        check(result.imageHeight == 192);
    }
};

auto tEmptyImage = test("HandPose/emptyImageIsAnError") = []
{
    auto result = detectHands(Graphics::Image {});

    check(result.hands.empty());
    check(result.error.empty() == !Platform::isApple());
};

auto tDetector = test("HandPose/detectorDropsFramesWhileBusy") = []
{
    auto detector = HandPoseDetector {{.maxHands = 1}};
    auto results = Vector<HandPoseResult> {};

    detector.onResult = [&](const HandPoseResult& result) { results.add(result); };

    auto image = makeBlankImage(128, 128);

    check(detector.process(image));
    check(detector.isBusy());
    check(!detector.process(image));

    check(Threads::runEventLoopUntil([&] { return !results.empty(); },
                                     Time::MS {10000}));

    check(results.size() == 1);
    check(results[0].isSupported == Platform::isApple());
    check(results[0].hands.empty());
    check(!detector.isBusy());

    check(detector.process(image));
    check(Threads::runEventLoopUntil([&] { return results.size() == 2; },
                                     Time::MS {10000}));
};

auto tDestroyed = test("HandPose/destroyedDetectorDropsItsResult") = []
{
    auto delivered = false;

    {
        auto detector = HandPoseDetector {};
        detector.onResult = [&](const HandPoseResult&) { delivered = true; };
        check(detector.process(makeBlankImage(64, 64)));
    }

    check(Threads::ThreadPool::shared().waitUntilIdleFor(Time::MS {10000}));
    Threads::runEventLoopFor(Time::MS {50});

    check(!delivered);
};

auto tOptions = test("HandPose/optionsRoundTrip") = []
{
    auto detector = HandPoseDetector {};
    check(detector.getOptions().maxHands == 2);

    detector.setOptions({.maxHands = 4});
    check(detector.getOptions().maxHands == 4);
};
} // namespace HandPoseTests
