#pragma once

#include <eacp/Sprites/SpriteRenderer.h>
#include <eacp/Video/Decode/Player.h>

#include <functional>

namespace eacp::Gallery
{
// A playhead strip for a Player, drawn through a VideoView's sprite renderer
// and fed the view's mouse events: a press or drag on it moves the playhead,
// with playback held while the bar is, as an editing timeline would. `area`
// is asked for on every use, so it follows the view's bounds.
class ScrubBar
{
public:
    ScrubBar(Video::Player& playerToUse, std::function<Graphics::Rect()> areaToUse);

    void draw(Sprites::SpriteRenderer& sprites) const;

    // True when the press landed on the bar, which then takes the drag.
    bool mouseDown(Graphics::Point position);
    void mouseDragged(Graphics::Point position);
    void mouseUp();

private:
    float progress() const;
    void scrubTo(float x);

    Video::Player& player;
    std::function<Graphics::Rect()> area = [] { return Graphics::Rect {}; };
    bool scrubbing = false;
    bool wasPlaying = false;
};

void togglePlayback(Video::Player& player);
} // namespace eacp::Gallery
