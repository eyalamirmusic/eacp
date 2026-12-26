#pragma once

#include <optional>

namespace eacp::UI
{
// How far one axis is pulled past an end of its content: negative past the start.
class RubberBand
{
public:
    // The spring brought the content back to its end still moving.
    struct Return
    {
        float speed = 0.f;
        double secondsLeft = 0.0;
    };

    // An end that stops giving lets go of its displacement at once.
    void configure(bool givesAtStart, bool givesAtEnd, float viewportLength);

    // The part of the finger's travel left once the displacement is used up.
    float takeBack(float travel);

    void pull(float travel);

    void hold();

    // From where it is held, with the finger's speed.
    void letGo(float fingerSpeed);

    // From the end itself, with the content's speed.
    void overshoot(float speed);

    std::optional<Return> advance(double seconds);

    void clear();

    bool isHeld() const;
    bool isSpringing() const;
    float getDisplacement() const;

private:
    bool givesTowards(double direction) const;
    double resisted(double travel) const;
    double travelBehind(double distance) const;
    double contentSpeed(double fingerSpeed) const;
    void spring(double speed);
    bool isAtRest() const;

    bool atStart = false;
    bool atEnd = false;
    double length = 0.0;

    double displacement = 0.0;
    double velocity = 0.0;
    bool springing = false;
};
} // namespace eacp::UI
