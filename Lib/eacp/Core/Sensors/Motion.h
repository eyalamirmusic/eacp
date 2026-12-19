#pragma once

#include "../Maths/Vec.h"

#include <functional>
#include <optional>

// Every value is in the device's portrait frame, whatever the interface
// orientation.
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

// Radians, as CoreMotion reports them: pitch about x, roll about y, yaw about z.
struct Attitude
{
    double roll = 0.0;
    double pitch = 0.0;
    double yaw = 0.0;
    Quaternion quaternion;
};

// Degrees, as the web's DeviceOrientationEvent reports them.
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

    // In g.
    Maths::Vec3 gravity;
    Maths::Vec3 userAcceleration;

    DeviceOrientation deviceOrientation() const;
};

struct Options
{
    // Seconds, clamped by the platform to what the hardware does.
    double updateInterval = 1.0 / 60.0;
};

// False on the iOS simulator and on every platform but iOS.
bool isAvailable();

DeviceOrientation toDeviceOrientation(const Quaternion& quaternion);

class Sensor;

namespace Detail
{
bool startSensor(Sensor& sensor);
void stopSensor(Sensor& sensor);

void deliver(Sensor& sensor, const Sample& sample);
} // namespace Detail

// Main thread only; samples arrive on the main thread, possibly more often than
// asked when another Sensor runs at a shorter interval.
class Sensor
{
public:
    Sensor() = default;
    ~Sensor();

    Sensor(const Sensor&) = delete;
    Sensor& operator=(const Sensor&) = delete;

    // Restarts a running sensor with the new options.
    bool start(const Options& optionsToUse = {});
    void stop();

    bool isRunning() const;
    const Options& getOptions() const;

    // Reset by start().
    std::optional<Sample> latest() const;

    std::function<void(const Sample&)> onSample = [](const Sample&) {};

private:
    friend void Detail::deliver(Sensor& sensor, const Sample& sample);

    Options options;
    bool running = false;
    std::optional<Sample> last;
};
} // namespace eacp::Motion
