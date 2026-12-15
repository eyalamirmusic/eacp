#include "HandPose.h"
#include "HandPoseNative.h"

#include <eacp/Camera/Camera.h>
#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Threads/ThreadPool.h>
#include <eacp/Graphics/Image/Image.h>

#include <atomic>

namespace eacp::Vision
{
namespace
{
struct JointNames
{
    std::string_view name;
    std::string_view mediaPipeName;
};

constexpr auto jointNames = Array<JointNames, handJointCount> {
    {"wrist", "WRIST"},
    {"thumbCMC", "THUMB_CMC"},
    {"thumbMCP", "THUMB_MCP"},
    {"thumbIP", "THUMB_IP"},
    {"thumbTip", "THUMB_TIP"},
    {"indexMCP", "INDEX_FINGER_MCP"},
    {"indexPIP", "INDEX_FINGER_PIP"},
    {"indexDIP", "INDEX_FINGER_DIP"},
    {"indexTip", "INDEX_FINGER_TIP"},
    {"middleMCP", "MIDDLE_FINGER_MCP"},
    {"middlePIP", "MIDDLE_FINGER_PIP"},
    {"middleDIP", "MIDDLE_FINGER_DIP"},
    {"middleTip", "MIDDLE_FINGER_TIP"},
    {"ringMCP", "RING_FINGER_MCP"},
    {"ringPIP", "RING_FINGER_PIP"},
    {"ringDIP", "RING_FINGER_DIP"},
    {"ringTip", "RING_FINGER_TIP"},
    {"littleMCP", "PINKY_MCP"},
    {"littlePIP", "PINKY_PIP"},
    {"littleDIP", "PINKY_DIP"},
    {"littleTip", "PINKY_TIP"},
};

int jointIndex(HandJoint joint)
{
    return (int) joint;
}

int quarterTurns(int rotationDegrees)
{
    return (((rotationDegrees % 360) + 360) % 360) / 90;
}

HandPoseResult turnUpright(HandPoseResult result, int rotationDegrees)
{
    if (quarterTurns(rotationDegrees) % 2 == 1)
        std::swap(result.imageWidth, result.imageHeight);

    for (auto& hand: result.hands)
        for (auto& joint: hand.joints)
            if (joint.confidence > 0.0f)
                joint.position = toUpright(joint.position, rotationDegrees);

    return result;
}
} // namespace

std::string_view getJointName(HandJoint joint)
{
    return jointNames[jointIndex(joint)].name;
}

std::string_view getMediaPipeName(HandJoint joint)
{
    return jointNames[jointIndex(joint)].mediaPipeName;
}

std::optional<HandJoint> jointFromMediaPipeIndex(int index)
{
    if (index < 0 || index >= handJointCount)
        return std::nullopt;

    return (HandJoint) index;
}

const Array<HandConnection, handConnectionCount>& getHandConnections()
{
    using enum HandJoint;

    static constexpr auto connections = Array<HandConnection, handConnectionCount> {
        {wrist, thumbCMC},      {thumbCMC, thumbMCP},   {thumbMCP, thumbIP},
        {thumbIP, thumbTip},    {wrist, indexMCP},      {indexMCP, indexPIP},
        {indexPIP, indexDIP},   {indexDIP, indexTip},   {indexMCP, middleMCP},
        {middleMCP, middlePIP}, {middlePIP, middleDIP}, {middleDIP, middleTip},
        {middleMCP, ringMCP},   {ringMCP, ringPIP},     {ringPIP, ringDIP},
        {ringDIP, ringTip},     {ringMCP, littleMCP},   {wrist, littleMCP},
        {littleMCP, littlePIP}, {littlePIP, littleDIP}, {littleDIP, littleTip},
    };

    return connections;
}

const HandJointPoint& Hand::operator[](HandJoint joint) const
{
    return joints[jointIndex(joint)];
}

HandJointPoint& Hand::operator[](HandJoint joint)
{
    return joints[jointIndex(joint)];
}

Hand Hand::mirrored() const
{
    auto result = *this;

    for (auto& joint: result.joints)
        if (joint.confidence > 0.0f)
            joint.position = mirrorHorizontally(joint.position);

    return result;
}

bool isHandPoseAvailable()
{
    return Native::isAvailable();
}

HandPoseResult detectHands(const Graphics::Image& image,
                           const HandPoseOptions& options)
{
    return Native::detect(image, options);
}

Graphics::Point fromBottomLeftOrigin(Graphics::Point point)
{
    return {point.x, 1.0f - point.y};
}

Graphics::Point toUpright(Graphics::Point point, int rotationDegrees)
{
    switch (quarterTurns(rotationDegrees))
    {
        case 1:
            return {1.0f - point.y, point.x};
        case 2:
            return {1.0f - point.x, 1.0f - point.y};
        case 3:
            return {point.y, 1.0f - point.x};
        default:
            return point;
    }
}

Graphics::Point mirrorHorizontally(Graphics::Point point)
{
    return {1.0f - point.x, point.y};
}

struct HandPoseDetector::State
{
    HandPoseOptions getOptions() const
    {
        auto lock = Threads::ScopedLock {mutex};
        return options;
    }

    void setOptions(const HandPoseOptions& optionsToUse)
    {
        auto lock = Threads::ScopedLock {mutex};
        options = optionsToUse;
    }

    bool tryClaim() { return !busy.exchange(true); }
    void release() { busy.store(false); }

    void deliver(const HandPoseResult& result)
    {
        release();

        if (owner != nullptr)
            owner->onResult(result);
    }

    mutable Threads::Mutex mutex;
    HandPoseOptions options;
    std::atomic<bool> busy {false};

    // Read and cleared on the main thread only.
    HandPoseDetector* owner = nullptr;
};

HandPoseDetector::HandPoseDetector(const HandPoseOptions& optionsToUse)
    : state(std::make_shared<State>())
{
    state->options = optionsToUse;
    state->owner = this;
}

HandPoseDetector::~HandPoseDetector()
{
    state->owner = nullptr;
}

void HandPoseDetector::setOptions(const HandPoseOptions& optionsToUse)
{
    state->setOptions(optionsToUse);
}

HandPoseOptions HandPoseDetector::getOptions() const
{
    return state->getOptions();
}

bool HandPoseDetector::isBusy() const
{
    return state->busy.load();
}

bool HandPoseDetector::process(const Cameras::CameraFrame& frame)
{
    if (!state->tryClaim())
        return false;

    auto pending = Native::prepare(frame);
    auto rotation = frame.rotationDegrees();
    auto timestamp = frame.timestampSeconds();

    return submit(
        [pending, rotation, timestamp](const HandPoseOptions& options)
        {
            auto result = turnUpright(pending(options), rotation);
            result.timestampSeconds = timestamp;
            return result;
        });
}

bool HandPoseDetector::process(const Graphics::Image& image)
{
    if (!state->tryClaim())
        return false;

    return submit([image](const HandPoseOptions& options)
                  { return Native::detect(image, options); });
}

bool HandPoseDetector::submit(
    std::function<HandPoseResult(const HandPoseOptions&)> detect)
{
    auto result = std::make_shared<HandPoseResult>();
    auto task = Threads::PoolTask {};

    task.work = [state = state, result, detect]
    { *result = detect(state->getOptions()); };

    task.onMainThread = [state = state, result] { state->deliver(*result); };
    task.onCancelled = [state = state] { state->release(); };

    if (Threads::ThreadPool::shared().submit(std::move(task)))
        return true;

    state->release();
    return false;
}
} // namespace eacp::Vision
