#include "Common.h"

#include <eacp/Core/Sensors/Motion.h>

#include <cmath>
#include <numbers>

// The quaternion to DeviceOrientationEvent conversion against rotations built
// from known alpha/beta/gamma, and the sensor where there is no device motion,
// which is every platform the suite runs on (the iOS simulator included).

using namespace nano;
using namespace eacp;

namespace MotionTests
{
using Motion::DeviceOrientation;
using Motion::Quaternion;

Quaternion multiply(const Quaternion& a, const Quaternion& b)
{
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
            a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quaternion aboutAxis(double x, double y, double z, double degrees)
{
    auto half = degrees * std::numbers::pi / 360.0;
    auto s = std::sin(half);
    return {x * s, y * s, z * s, std::cos(half)};
}

// Rz(alpha) Rx(beta) Ry(gamma), the composition the W3C spec defines.
Quaternion fromAngles(double alpha, double beta, double gamma)
{
    return multiply(multiply(aboutAxis(0, 0, 1, alpha), aboutAxis(1, 0, 0, beta)),
                    aboutAxis(0, 1, 0, gamma));
}

bool near(double a, double b)
{
    return std::abs(a - b) < 1.e-6;
}

bool matches(const DeviceOrientation& angles,
             double alpha,
             double beta,
             double gamma)
{
    return near(angles.alpha, alpha) && near(angles.beta, beta)
           && near(angles.gamma, gamma);
}

auto tFlat = test("Motion/flatFaceUpIsAllZero") = []
{ check(matches(Motion::toDeviceOrientation({}), 0.0, 0.0, 0.0)); };

auto tSingleAxes = test("Motion/eachAxisIsItsOwnAngle") = []
{
    check(matches(Motion::toDeviceOrientation(aboutAxis(1, 0, 0, 30)), 0, 30, 0));
    check(matches(Motion::toDeviceOrientation(aboutAxis(0, 1, 0, 30)), 0, 0, 30));
    check(matches(Motion::toDeviceOrientation(aboutAxis(0, 0, 1, 30)), 30, 0, 0));
};

auto tAlphaWraps = test("Motion/alphaIsZeroTo360") = []
{ check(matches(Motion::toDeviceOrientation(aboutAxis(0, 0, 1, -30)), 330, 0, 0)); };

// Past vertical, beta keeps going and gamma stays within +-90, as a browser
// reports a phone tipped over towards its user.
auto tBetaPastVertical = test("Motion/betaGoesPast90") = []
{
    check(matches(Motion::toDeviceOrientation(aboutAxis(1, 0, 0, 120)), 0, 120, 0));
    check(
        matches(Motion::toDeviceOrientation(aboutAxis(1, 0, 0, -150)), 0, -150, 0));
};

// Rolled past 90 is the same rotation as flipped over with beta at -180.
auto tGammaPast90 = test("Motion/gammaPast90FlipsBeta") = []
{
    check(matches(
        Motion::toDeviceOrientation(aboutAxis(0, 1, 0, 120)), 180, -180, -60));
};

auto tComposed = test("Motion/composedAnglesComeBack") = []
{
    check(
        matches(Motion::toDeviceOrientation(fromAngles(40, 25, -15)), 40, 25, -15));
    check(
        matches(Motion::toDeviceOrientation(fromAngles(70, 150, 20)), 70, 150, 20));
    check(matches(
        Motion::toDeviceOrientation(fromAngles(300, -120, 80)), 300, -120, 80));
    check(matches(
        Motion::toDeviceOrientation(fromAngles(200, -40, -85)), 200, -40, -85));
};

auto tUnnormalised = test("Motion/quaternionNeedNotBeUnit") = []
{
    auto q = fromAngles(40, 25, -15);
    auto scaled = Quaternion {q.x * 3.0, q.y * 3.0, q.z * 3.0, q.w * 3.0};

    check(matches(Motion::toDeviceOrientation(scaled), 40, 25, -15));
    check(matches(Motion::toDeviceOrientation({0, 0, 0, 0}), 0, 0, 0));
};

auto tSampleAngles = test("Motion/sampleUsesItsQuaternion") = []
{
    auto sample = Motion::Sample {};
    sample.attitude.quaternion = fromAngles(10, 20, 30);

    check(matches(sample.deviceOrientation(), 10, 20, 30));
};

auto tUnavailable = test("Motion/unavailableSensorNeverRuns") = []
{
    if (Motion::isAvailable())
        return;

    auto sensor = Motion::Sensor {};
    auto received = 0;
    sensor.onSample = [&](const Motion::Sample&) { ++received; };

    check(!sensor.start({.updateInterval = 0.01}));
    check(!sensor.isRunning());
    check(near(sensor.getOptions().updateInterval, 0.01));

    Motion::Detail::deliver(sensor, {});
    pumpFor(Time::MS {50});

    check(received == 0);
    check(!sensor.latest().has_value());

    sensor.stop();
    check(!sensor.isRunning());
};
} // namespace MotionTests
