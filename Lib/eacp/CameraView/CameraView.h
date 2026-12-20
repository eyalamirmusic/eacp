#pragma once

#include <eacp/Camera/Camera.h>
#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/GPU/Texture/Texture.h>
#include <eacp/GPU/View/GPUView.h>
#include <eacp/Sprites/Sprites.h>

#include <memory>
#include <optional>

namespace eacp::Cameras
{
// Draws a camera's live feed. It does not own the camera: keep the camera
// alive while attached, or detach() it first.
class CameraView : public GPU::GPUView
{
public:
    CameraView();
    ~CameraView() override;

    using Fit = Sprites::Fit;

    // Auto tries the zero-copy native buffer, then falls back to a CPU upload.
    enum class UploadMode
    {
        Auto,
        ZeroCopy,
        Copy
    };

    enum class RenderMode
    {
        // One render per camera frame; update() and drawOverlay follow its rate.
        OnFrameArrival,
        // One render per display refresh.
        Continuous
    };

    void attach(Camera& camera);
    void detach();

    void setFit(Fit fitToUse);
    void setMirrored(bool mirroredToUse);
    void setUploadMode(UploadMode mode);
    void setRenderMode(RenderMode mode);

    // Runs after the camera image, in the same pass. imageArea is in logical
    // points, and empty when no frame was drawn.
    virtual void drawOverlay(Sprites::SpriteRenderer& renderer,
                             const Graphics::Rect& imageArea);

    // The image's rect after a clockwise turn of rotationDegrees.
    static Graphics::Rect computeImageArea(float viewWidth,
                                           float viewHeight,
                                           int textureWidth,
                                           int textureHeight,
                                           Fit fit,
                                           int rotationDegrees = 0);

protected:
    void render(GPU::Frame& frame) override;

private:
    void applyRenderMode();
    Graphics::Rect
        imageAreaFor(int textureWidth, int textureHeight, int rotationDegrees) const;

    bool renderZeroCopy(Graphics::Rect& imageArea);
    bool renderCpuUpload(Graphics::Rect& imageArea);
    bool uploadLatestFrame();

    Camera* camera = nullptr;
    Fit fit = Fit::Cover;
    bool mirrored = false;
    UploadMode uploadMode = UploadMode::Auto;
    RenderMode renderMode = RenderMode::OnFrameArrival;

    Callback arrivalTick = [] {};
    Threads::AsyncScope async;

    Sprites::SpriteRenderer renderer;

    FramePixels scratch;
    std::optional<GPU::Texture> uploadTexture;
    std::optional<GPU::Texture> chromaTexture;
    PixelFormat uploadedFormat = PixelFormat::BGRA8;
};
} // namespace eacp::Cameras
