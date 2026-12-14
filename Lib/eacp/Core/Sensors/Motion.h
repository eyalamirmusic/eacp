#pragma once

#include "../Maths/Vec.h"

#include <functional>
#include <optional>

// Device motion: how the device is held and how it is moving, fused from the
// accelerometer, gyroscope and (for the heading) magnetometer by the platform.
//
//     auto sensor = Motion::Sensor {};
//     sensor.onSample = [](const Motion::Sample& sample)
//     {
//         auto tilt = sample.deviceOrientation();   // alpha, beta, gamma
//         ...
//     };
//     sensor.start({.updateInterval = 1.0 / 60.0});
//
// iOS is the one backend: CoreMotion's device motion (CMMotionManager), which
// needs no Info.plist entry or permission prompt. Everywhere else, the iOS
// simulator included, isAvailable() is false, start() returns false and no
// sample ever arrives.
//
// Every value is in the device's own frame, the one CoreMotion and the web's
// DeviceOrientationEvent share: x to the right of the screen, y towards its top
// and z out of its face, all as held in its natural portrait orientation. The
// interface orientation does not change them: an app that rotates its interface
// to landscape and wants a tilt relative to the screen remaps the axes itself.
namespace eacp::Motion
{
// The rotation from the device's frame to the reference frame: identity when
// the device lies flat, face up, at the reference heading.
struct Quaternion
{
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
    double w = 1.0;
};

// Radians. pitch is about x (positive tilting the top up, -pi/2 to pi/2), roll
// about y (positive tilting the right edge down, -pi to pi) and yaw about z
// (counter-clockwise seen from above, -pi to pi), as CoreMotion reports them.
struct Attitude
{
    double roll = 0.0;
    double pitch = 0.0;
    double yaw = 0.0;
    Quaternion quaternion;
};

// Degrees, exactly as the web's DeviceOrientationEvent reports them: the
// intrinsic Z-X'-Y'' angles of the same rotation as the attitude.
// alpha: about z, [0, 360); beta: about x, [-180, 180), positive tilting the
// top up; gamma: about y, [-90, 90), positive tilting the right edge down.
// Lying flat face up at the reference heading is all three zero. Like the
// attitude's yaw, alpha is relative to the heading the device had when
// updates started, not to north.
struct DeviceOrientation
{
    double alpha = 0.0;
    double beta = 0.0;
    double gamma = 0.0;
};

struct Sample
{
    // Seconds on the platform's monotonic clock (since boot on iOS).
    double timestamp = 0.0;

    Attitude attitude;

    // Radians per second about x, y and z, with the gyroscope's bias removed.
    Maths::Vec3 rotationRate;

    // In g. gravity is the unit vector of gravity in the device's frame (z is -1
    // lying flat face up); userAcceleration is what the user adds on top of it.
    Maths::Vec3 gravity;
    Maths::Vec3 userAcceleration;

    DeviceOrientation deviceOrientation() const;
};

struct Options
{
    // Seconds between samples. The platform clamps it to what the hardware
    // does (100 Hz at most on current iPhones).
    double updateInterval = 1.0 / 60.0;
};

// Whether this device has device motion at all. False on the simulator and on
// every platform but iOS.
bool isAvailable();

// The DeviceOrientationEvent angles of an attitude quaternion; at the poles
// (beta at exactly +-90 with the device on its edge) alpha takes the whole
// rotation about the vertical and gamma is 0.
DeviceOrientation toDeviceOrientation(const Quaternion& quaternion);

class Sensor;

namespace Detail
{
// Each platform's: begins or ends delivering to a sensor.
bool startSensor(Sensor& sensor);
void stopSensor(Sensor& sensor);

// The backend's side: hands a sample to a running sensor.
void deliver(Sensor& sensor, const Sample& sample);
} // namespace Detail

// One subscription to device motion. Samples arrive on the main thread, through
// onSample and in latest(). Every Sensor shares one platform motion manager,
// running at the shortest interval any running Sensor asked for, so a Sensor
// may receive samples more often than it asked. Construct, start, stop and
// destroy it on the main thread; destroying it stops it.
class Sensor
{
public:
    Sensor() = default;
    ~Sensor();

    Sensor(const Sensor&) = delete;
    Sensor& operator=(const Sensor&) = delete;

    // Starts, or restarts with new options. False, and nothing will arrive,
    // where device motion is unavailable.
    bool start(const Options& optionsToUse = {});
    void stop();

    bool isRunning() const;
    const Options& getOptions() const;

    // The most recent sample since the last start(), if one has arrived.
    std::optional<Sample> latest() const;

    std::function<void(const Sample&)> onSample = [](const Sample&) {};

private:
    friend void Detail::deliver(Sensor& sensor, const Sample& sample);

    Options options;
    bool running = false;
    std::optional<Sample> last;
};
} // namespace eacp::Motion
