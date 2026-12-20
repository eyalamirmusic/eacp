#pragma once

#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/GPU/Texture/Texture.h>
#include <eacp/GPU/View/GPUView.h>
#include <eacp/Sprites/Sprites.h>
#include <eacp/Video/Decode/VideoFrame.h>

namespace eacp::Video
{
class Player;
class FrameStream;

using Graphics::Color;
using Graphics::Point;
using Graphics::Rect;

// Draws a Player or a FrameStream on the GPU; see README.md. The view owns
// neither: keep them alive while attached, or detach().
class VideoView : public GPU::GPUView
{
public:
    VideoView();
    ~VideoView() override;

    using Fit = Sprites::Fit;

    // Auto prefers the zero-copy path and falls back to a CPU upload.
    enum class UploadMode
    {
        Auto,
        ZeroCopy,
        Copy
    };

    // Advances `player` once per display refresh; the view renders continuously.
    void attach(Player& player);

    // Draws `stream` at the time last given to setTime(), on demand.
    void attach(FrameStream& stream);

    void detach();

    // Ignored while a Player is attached.
    void setTime(double seconds);
    double time() const;

    void setFit(Fit fitToUse);
    void setMirrored(bool mirroredToUse);
    void setUploadMode(UploadMode mode);

    // Called in the video's render pass after the frame. imageArea is in
    // logical points, and empty when no frame was drawn.
    virtual void drawOverlay(GPU::RenderPass& pass,
                             Sprites::SpriteRenderer& renderer,
                             const Rect& imageArea);

    // False also when nothing was drawn.
    bool lastFrameWasZeroCopy() const;

    // Where a frame's top-left corner and its +u and +v axes land in `area`,
    // as SpriteRenderer::drawTextureQuad takes them.
    struct Placement
    {
        Point origin;
        Point edgeX;
        Point edgeY;
    };

    static Placement
        computePlacement(const Rect& area, int rotationDegrees, bool mirrored);

    // Width and height are swapped for a quarter-turn rotation.
    static Point
        displaySize(int textureWidth, int textureHeight, int rotationDegrees);

protected:
    void render(GPU::Frame& frame) override;
    void update(Threads::FrameTime frameTime) override;

private:
    void repaintWhenFrameArrives();
    Rect imageAreaFor(int textureWidth, int textureHeight) const;

    void drawFrameTexture(const GPU::Texture& texture, Rect& imageArea);

    bool drawZeroCopy(const VideoFrame& frame, Rect& imageArea);
    bool drawUpload(const VideoFrame& frame, Rect& imageArea);

    Player* player = nullptr;
    FrameStream* stream = nullptr;

    double playhead = 0.0;
    Fit fit = Fit::Contain;
    bool mirrored = false;
    int trackRotationDegrees = 0;

    bool zeroCopyLastFrame = false;
    UploadMode uploadMode = UploadMode::Auto;

    Sprites::SpriteRenderer renderer;

    std::optional<GPU::Texture> uploadTexture;
    std::optional<GPU::Texture> chromaTexture;
    FramePixelFormat uploadedFormat = FramePixelFormat::BGRA8;
    const void* uploadedPixels = nullptr;

    Threads::AsyncScope async;
};
} // namespace eacp::Video
