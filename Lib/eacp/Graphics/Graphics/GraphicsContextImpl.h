#pragma once

#include "../Primitives/GraphicUtils.h"
#include "GraphicsContext.h"
#include "../Primitives/Path.h"
#include "../Primitives/Font.h"

namespace eacp::Threads
{
template <typename T>
class Async;
}

namespace eacp::Graphics
{
class View;
class Image;

// A straight-alpha Image without web content; `scale` is pixels per point. An
// empty `bounds` yields an invalid Image.
Image renderLayerToImage(View& view, const Rect& bounds, float scale);

// With web content. Resolves on the main thread.
Threads::Async<Image>
    renderViewToImageAsync(View& view, const Rect& bounds, float scale);

class MacOSContext final : public Context
{
public:
    explicit MacOSContext(CGContextRef contextToUse, bool forSnapshot = false);
    ~MacOSContext() override;

    void saveState() override;
    void restoreState() override;

    void translate(float x, float y) override;
    void scale(float x, float y) override;
    void rotate(float angle) override;

    void fillRect(const Rect& r) override;
    void setColor(const Color& color) override;
    void fillRoundedRect(const Rect& r, float radius) override;

    void setCurrentPath(const Path& p);

    void fillPath(const Path& p) override;
    void setLineWidth(float width) override;
    void strokeRect(const Rect& r) override;
    void strokePath(const Path& p) override;
    void drawLine(const Point& start, const Point& end) override;

    void drawText(const std::string& text,
                  const Point& position,
                  const Font& font) override;

private:
    CGContextRef context;
    Color currentColor;
};
} // namespace eacp::Graphics
