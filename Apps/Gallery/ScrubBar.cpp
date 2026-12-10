#include "ScrubBar.h"

#include <algorithm>

namespace eacp::Gallery
{
ScrubBar::ScrubBar(Video::Player& playerToUse,
                   std::function<Graphics::Rect()> areaToUse)
    : player(playerToUse)
    , area(std::move(areaToUse))
{
}

float ScrubBar::progress() const
{
    auto duration = player.stream().info().duration;
    return duration > 0.0 ? (float) (player.position() / duration) : 0.0f;
}

void ScrubBar::draw(Sprites::SpriteRenderer& sprites) const
{
    auto bar = area();
    auto fraction = progress();

    sprites.fillRect(bar, {0.0f, 0.0f, 0.0f, 0.45f});

    auto played = bar;
    played.w = bar.w * fraction;
    sprites.fillRect(played, {0.25f, 0.7f, 1.0f, 0.9f});

    sprites.drawRect(bar, {1.0f, 1.0f, 1.0f, 0.35f}, 1.0f);

    // A dot on the playhead, so the position is readable even when the played
    // portion is too short to see.
    auto dot = Graphics::Rect {
        bar.x + bar.w * fraction - 3.0f, bar.y - 2.0f, 6.0f, bar.h + 4.0f};
    sprites.fillRect(dot, {1.0f, 1.0f, 1.0f, 0.95f});
}

bool ScrubBar::mouseDown(Graphics::Point position)
{
    if (!area().contains(position))
        return false;

    scrubbing = true;
    wasPlaying = player.isPlaying();
    player.pause();
    scrubTo(position.x);
    return true;
}

void ScrubBar::mouseDragged(Graphics::Point position)
{
    if (scrubbing)
        scrubTo(position.x);
}

void ScrubBar::mouseUp()
{
    if (!scrubbing)
        return;

    scrubbing = false;

    if (wasPlaying)
        player.play();
}

void ScrubBar::scrubTo(float x)
{
    auto bar = area();
    auto duration = player.stream().info().duration;

    if (bar.w <= 0.0f || duration <= 0.0)
        return;

    player.setPosition(duration * std::clamp((x - bar.x) / bar.w, 0.0f, 1.0f));
}

void togglePlayback(Video::Player& player)
{
    if (player.isPlaying())
        player.pause();
    else
        player.play();
}
} // namespace eacp::Gallery
