#include "RubberBand.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace eacp::UI
{
namespace
{
// UIScrollView's, as measured: the share of the finger's travel the content
// keeps as it leaves its end.
constexpr auto pullStiffness = 0.55;

// Per second: the square root of a stiffness of 100 on a unit mass.
constexpr auto springRate = 10.0;

// Shares of the viewport's length.
constexpr auto furthestDisplacement = 0.95;
constexpr auto furthestOvershoot = 0.25;

// Points, and points per second.
constexpr auto restingDistance = 0.1;
constexpr auto restingSpeed = 10.0;

// A critically damped spring pushed from rest peaks at speed / (rate * e).
double speedPeakingAt(double distance)
{
    return distance * springRate * std::numbers::e;
}
} // namespace

void RubberBand::configure(bool givesAtStart, bool givesAtEnd, float viewportLength)
{
    atStart = givesAtStart;
    atEnd = givesAtEnd;
    length = std::max(0.0, (double) viewportLength);

    if (!givesTowards(displacement != 0.0 ? displacement : velocity))
    {
        clear();
        return;
    }

    auto furthest = furthestDisplacement * length;
    displacement = std::clamp(displacement, -furthest, furthest);
}

float RubberBand::takeBack(float travel)
{
    if (displacement * travel >= 0.0)
        return travel;

    auto left = travelBehind(std::abs(displacement)) - std::abs(travel);

    if (left > 0.0)
    {
        displacement = std::copysign(resisted(left), displacement);
        return 0.f;
    }

    displacement = 0.0;
    return (float) std::copysign(left, travel);
}

void RubberBand::pull(float travel)
{
    if (travel == 0.f || !givesTowards(travel))
        return;

    auto total = travelBehind(std::abs(displacement)) + std::abs(travel);
    auto distance = std::min(resisted(total), furthestDisplacement * length);
    displacement = std::copysign(distance, travel);
}

void RubberBand::hold()
{
    velocity = 0.0;
    springing = false;
}

void RubberBand::letGo(float fingerSpeed)
{
    spring(contentSpeed(fingerSpeed));
}

void RubberBand::overshoot(float speed)
{
    if (givesTowards(speed))
        spring(speed);
}

std::optional<RubberBand::Return> RubberBand::advance(double seconds)
{
    if (!springing || seconds <= 0.0)
        return {};

    auto drift = velocity + springRate * displacement;

    if (displacement * drift < 0.0)
    {
        auto secondsToEnd = -displacement / drift;

        if (secondsToEnd <= seconds)
        {
            auto speed = drift * std::exp(-springRate * secondsToEnd);
            clear();
            return Return {(float) speed, seconds - secondsToEnd};
        }
    }

    auto kept = std::exp(-springRate * seconds);
    displacement = (displacement + drift * seconds) * kept;
    velocity = drift * kept - springRate * displacement;

    if (isAtRest())
        clear();

    return {};
}

void RubberBand::clear()
{
    displacement = 0.0;
    hold();
}

bool RubberBand::isHeld() const
{
    return displacement != 0.0 && !springing;
}

bool RubberBand::isSpringing() const
{
    return springing;
}

float RubberBand::getDisplacement() const
{
    return (float) displacement;
}

bool RubberBand::givesTowards(double direction) const
{
    return length > 0.0 && (direction < 0.0 ? atStart : atEnd);
}

double RubberBand::resisted(double travel) const
{
    return length * (1.0 - 1.0 / (travel * pullStiffness / length + 1.0));
}

double RubberBand::travelBehind(double distance) const
{
    return distance * length / (pullStiffness * (length - distance));
}

double RubberBand::contentSpeed(double fingerSpeed) const
{
    auto slack = 1.0 - std::abs(displacement) / length;
    return fingerSpeed * pullStiffness * slack * slack;
}

void RubberBand::spring(double speed)
{
    auto room = length - std::abs(displacement);
    auto fastest = speedPeakingAt(furthestOvershoot * room);
    auto outward = displacement * speed >= 0.0;

    velocity = outward ? std::clamp(speed, -fastest, fastest) : speed;
    springing = true;

    if (isAtRest())
        clear();
}

bool RubberBand::isAtRest() const
{
    return std::abs(displacement) < restingDistance
           && std::abs(velocity) < restingSpeed;
}
} // namespace eacp::UI
