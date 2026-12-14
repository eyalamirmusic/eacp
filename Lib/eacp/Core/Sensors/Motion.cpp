#include "Motion.h"

#include "../Maths/Constants.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace eacp::Motion
{
namespace
{
constexpr auto pi = std::numbers::pi;

// Row-major, the device-to-reference rotation the quaternion stands for: the
// matrix DeviceOrientationEvent's angles compose as Rz(alpha) Rx(beta) Ry(gamma).
struct RotationMatrix
{
    double m[3][3] {};
};

Quaternion normalized(const Quaternion& q)
{
    auto length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);

    if (length <= 0.0)
        return {};

    return {q.x / length, q.y / length, q.z / length, q.w / length};
}

RotationMatrix toMatrix(const Quaternion& quaternion)
{
    auto [x, y, z, w] = normalized(quaternion);
    auto r = RotationMatrix {};

    r.m[0][0] = 1.0 - 2.0 * (y * y + z * z);
    r.m[0][1] = 2.0 * (x * y - z * w);
    r.m[0][2] = 2.0 * (x * z + y * w);
    r.m[1][0] = 2.0 * (x * y + z * w);
    r.m[1][1] = 1.0 - 2.0 * (x * x + z * z);
    r.m[1][2] = 2.0 * (y * z - x * w);
    r.m[2][0] = 2.0 * (x * z - y * w);
    r.m[2][1] = 2.0 * (y * z + x * w);
    r.m[2][2] = 1.0 - 2.0 * (x * x + y * y);

    return r;
}

double safeAsin(double value)
{
    return std::asin(std::clamp(value, -1.0, 1.0));
}

// Upside down (the screen facing the floor) beta leaves [-90, 90] and gamma
// stays inside it: beta is mirrored through 180 degrees.
double flippedBeta(double sinBeta)
{
    auto beta = -safeAsin(sinBeta);
    return beta + (beta >= 0.0 ? -pi : pi);
}

double wrapped(double angle, double low, double high)
{
    auto span = high - low;
    auto result = std::fmod(angle - low, span);

    if (result < 0.0)
        result += span;

    return result + low;
}
} // namespace

// The W3C Device Orientation spec's own conversion from a rotation matrix to
// its Z-X'-Y'' angles, choosing gamma in [-90, 90) and beta in [-180, 180).
DeviceOrientation toDeviceOrientation(const Quaternion& quaternion)
{
    auto matrix = toMatrix(quaternion);
    const auto& r = matrix.m;
    auto alpha = 0.0;
    auto beta = 0.0;
    auto gamma = 0.0;

    if (r[2][2] > 0.0)
    {
        alpha = std::atan2(-r[0][1], r[1][1]);
        beta = safeAsin(r[2][1]);
        gamma = std::atan2(-r[2][0], r[2][2]);
    }
    else if (r[2][2] < 0.0)
    {
        alpha = std::atan2(r[0][1], -r[1][1]);
        beta = flippedBeta(r[2][1]);
        gamma = std::atan2(r[2][0], -r[2][2]);
    }
    else if (r[2][0] > 0.0)
    {
        alpha = std::atan2(-r[0][1], r[1][1]);
        beta = safeAsin(r[2][1]);
        gamma = -pi / 2.0;
    }
    else if (r[2][0] < 0.0)
    {
        alpha = std::atan2(r[0][1], -r[1][1]);
        beta = flippedBeta(r[2][1]);
        gamma = -pi / 2.0;
    }
    else
    {
        alpha = std::atan2(r[1][0], r[0][0]);
        beta = r[2][1] > 0.0 ? pi / 2.0 : -pi / 2.0;
        gamma = 0.0;
    }

    return {wrapped(Maths::degrees(alpha), 0.0, 360.0),
            wrapped(Maths::degrees(beta), -180.0, 180.0),
            wrapped(Maths::degrees(gamma), -90.0, 90.0)};
}

DeviceOrientation Sample::deviceOrientation() const
{
    return toDeviceOrientation(attitude.quaternion);
}

Sensor::~Sensor()
{
    stop();
}

bool Sensor::start(const Options& optionsToUse)
{
    stop();

    options = optionsToUse;
    last.reset();
    running = Detail::startSensor(*this);

    return running;
}

void Sensor::stop()
{
    if (!running)
        return;

    Detail::stopSensor(*this);
    running = false;
}

bool Sensor::isRunning() const
{
    return running;
}

const Options& Sensor::getOptions() const
{
    return options;
}

std::optional<Sample> Sensor::latest() const
{
    return last;
}

void Detail::deliver(Sensor& sensor, const Sample& sample)
{
    if (!sensor.running)
        return;

    sensor.last = sample;
    sensor.onSample(sample);
}
} // namespace eacp::Motion
