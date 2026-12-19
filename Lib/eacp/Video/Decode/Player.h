#pragma once

#include "FrameStream.h"

namespace eacp::Video
{
// Owns no timer or thread: the caller drives it with advance() or
// setPosition().
class Player
{
public:
    explicit Player(FrameStream& streamToUse);

    void play();
    void pause();
    constexpr bool isPlaying() const { return playing; }

    // Clamped to positive.
    void setRate(double rateToUse);
    constexpr double rate() const { return playbackRate; }

    void setLooping(bool shouldLoop);
    constexpr bool isLooping() const { return looping; }

    void setPosition(double seconds);
    constexpr double position() const { return playhead; }

    // `delta` in real seconds, scaled by the rate; a no-op while paused.
    void advance(double delta);

    VideoFrame currentFrame();

    constexpr bool hasFinished() const { return finished; }

    constexpr FrameStream& stream() const { return source; }

private:
    double clampToDuration(double seconds) const;

    FrameStream& source;

    double playhead = 0.0;
    double playbackRate = 1.0;
    bool playing = false;
    bool looping = false;
    bool finished = false;
};
} // namespace eacp::Video
