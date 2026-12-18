#pragma once

#include "SVGAttributes.h"
#include "SVGElement.h"

#include <eacp/GPUWidgets/Path/PathRasterizer.h>
#include <eacp/UI/Component/Component.h>
#include <eacp/UI/Render/Gradient.h>

namespace eacp::SVG
{
// An SVG document drawn as one component; see README.md for what it supports.
class SVGComponent : public UI::Component
{
public:
    SVGComponent();
    ~SVGComponent() override;

    // Copies the markup; it is rebuilt against the component's size on resize.
    void setDocument(const SVGElement& root);

    // The viewBox, or else the document's width and height.
    Graphics::Rect getViewBox() const;

    PreserveAspectRatio getAspectRatio() const;

    // Document units onto this component's points.
    GPUWidgets::AffineTransform documentToComponent() const;

    float getDocumentWidth() const;
    float getDocumentHeight() const;

    void resized() override;
    void paint(UI::Graphics& g) override;

    // Masks, not elements: a filled and stroked element counts twice.
    int getShapeCount() const;

    // Containers faded as a whole, each drawn into a texture of its own.
    int getOpacityGroupCount() const;

    // Distinct clip regions; a group's clip counts once for all its children.
    int getClipCount() const;

    // Clips that took a mask; the rest are scissor rects.
    int getClipMaskCount() const;

    // Shapes the coverage atlas had no room for, missing from the picture.
    int getDroppedShapeCount() const;

    // Shapes drawn as triangles instead of atlas masks.
    int getMeshedShapeCount() const;

    // Area of every mask, in this component's points squared.
    float getTotalMaskArea() const;

    // Area of the masks that went into the atlas, in points squared.
    float getAtlasMaskArea() const;

    // Distinct (family, size, style) faces the document's text uses.
    int getFontCount() const;

    int getImageCount() const;

private:
    struct ClipState;
    struct Shape;
    enum class TextAnchor;
    struct TextRun;
    struct Clip;
    struct Drawable;
    struct OpacityGroup;
    struct Style;
    struct EmbeddedImage;
    struct ImageRun;

    void rebuild();
    void clearContent();

    void paintDrawables(UI::Graphics& g, const Vector<Drawable>& drawables);

    void buildElementContent(const SVGElement& element,
                             const Style& style,
                             int depth);

    void buildOpacityGroup(const SVGElement& element,
                           const Style& style,
                           int depth,
                           float opacity);

    Graphics::Rect boundsOf(const Vector<Drawable>& drawables) const;

    static void applyPresentationAttributes(Style& style, const SVGElement& element);

    void buildElement(const SVGElement& element,
                      const Style& inherited,
                      int useDepth);
    void buildShapes(const SVGElement& element, const Style& style, int depth);
    void buildTextRun(const SVGElement& element, const Style& style);
    void buildImage(const SVGElement& element, const Style& style);

    void buildPatternFill(const SVGElement& element,
                          const GPUWidgets::Path& fillPath,
                          const Style& style,
                          int depth);

    EmbeddedImage* embeddedImageFor(const SVGElement& element);
    int addClipRegion(const GPUWidgets::Path& path, GPUWidgets::FillRule rule);

    void buildUse(const SVGElement& element, const Style& style, int depth);
    void
        buildNestedSvg(const SVGElement& element, const Style& inherited, int depth);

    void buildSymbol(const SVGElement& symbol,
                     const SVGElement& useSite,
                     const Style& inherited,
                     int depth);

    const SVGElement* findElementById(const std::string& id) const;

    void addShape(const GPUWidgets::Path& path,
                  const Graphics::Color& colour,
                  GPUWidgets::FillRule rule,
                  const ClipState& clip,
                  const UI::Gradient& gradient = {});

    ClipState resolveClips(const Style& style, const Graphics::Rect& objectBounds);

    int findOrAddClip(const std::string& reference,
                      const GPUWidgets::AffineTransform& transform,
                      const Viewport& viewport,
                      const Graphics::Rect& objectBounds);

    UI::Gradient gradientFor(const std::string& reference,
                             const Graphics::Rect& objectBounds,
                             const GPUWidgets::AffineTransform& transform) const;

    SVGElement documentRoot;
    Graphics::Rect viewBox;
    PreserveAspectRatio aspectRatio;
    float documentWidth = 0.f;
    float documentHeight = 0.f;

    std::unordered_map<std::string, const SVGElement*> elementsById;

    Vector<Drawable> order;

    Vector<Drawable>* output = &order;

    OwnedVector<Shape> shapes;
    OwnedVector<OpacityGroup> groups;
    OwnedVector<Clip> clips;
    Vector<TextRun> texts;
    Vector<ImageRun> images;

    OwnedVector<EmbeddedImage> embeddedImages;
    std::unordered_map<const SVGElement*, int> embeddedImageIndex;
};
} // namespace eacp::SVG
