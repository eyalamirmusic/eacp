#include "SVGComponent.h"

#include "NumberReader.h"
#include "SVGAttributes.h"
#include "SVGClip.h"
#include "SVGGeometry.h"
#include "SVGGradient.h"
#include "SVGPathParser.h"

#include <eacp/Core/Utils/Base64.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPUWidgets/Path/PathStroker.h>
#include <eacp/Graphics/Image/Image.h>
#include <eacp/UI/Host/ComponentHost.h>
#include <eacp/UI/Render/Layer.h>
#include <eacp/UI/Render/PathShape.h>

#include <algorithm>
#include <cmath>

namespace eacp::SVG
{
struct SVGComponent::ClipState
{
    int maskIndex = -1;
    Graphics::Rect rect;
    bool hasRect = false;

    bool isEmpty() const { return maskIndex < 0 && !hasRect; }
};

struct SVGComponent::Shape
{
    explicit Shape(UI::Component& owner)
        : mask(owner)
    {
    }

    UI::PathShape mask;
    Graphics::Color colour;
    ClipState clip;
    UI::Gradient gradient;
    Graphics::Rect maskBounds;
};

enum class SVGComponent::TextAnchor
{
    Start,
    Middle,
    End
};

struct SVGComponent::TextRun
{
    std::string text;
    Graphics::Point baseline;
    Graphics::Color colour;
    TextAnchor anchor = TextAnchor::Start;
    UI::Font font;
    ClipState clip;
};

struct SVGComponent::EmbeddedImage
{
    Graphics::Image pixels;
    UI::ImageRef texture;
    int width = 0;
    int height = 0;
};

struct SVGComponent::ImageRun
{
    EmbeddedImage* image = nullptr;
    Graphics::Rect source;
    Graphics::Rect dest;
    float opacity = 1.f;
    ClipState clip;
};

struct SVGComponent::Clip
{
    explicit Clip(UI::Component& owner)
        : mask(owner)
    {
    }

    std::string reference;
    GPUWidgets::AffineTransform transform;
    Graphics::Rect objectBounds;
    Viewport viewport;

    UI::PathShape mask;
    bool isRectangle = false;

    Graphics::Rect bounds;
};

struct SVGComponent::Drawable
{
    enum class Kind
    {
        Shape,
        Text,
        Image,
        Group
    };

    Kind kind = Kind::Shape;
    int index = 0;
};

struct SVGComponent::OpacityGroup
{
    explicit OpacityGroup(UI::Component& owner)
        : layer(owner)
    {
    }

    UI::Layer layer;
    Vector<Drawable> content;
};

struct SVGComponent::Style
{
    struct ClipReference
    {
        std::string reference;
        GPUWidgets::AffineTransform transform;
        Viewport viewport;

        int region = -1;
    };

    Graphics::Color fill = Graphics::Color::black();
    Graphics::Color stroke = Graphics::Color::black();
    bool hasFill = true;
    bool hasStroke = false;
    bool visible = true;

    std::string fillReference;
    std::string strokeReference;

    float opacity = 1.f;
    float fillOpacity = 1.f;
    float strokeOpacity = 1.f;

    GPUWidgets::FillRule fillRule = GPUWidgets::FillRule::NonZero;

    // Document units.
    GPUWidgets::StrokeStyle strokeStyle;
    GPUWidgets::DashPattern dash;

    std::string fontFamily = UI::defaultUIFontFamily();
    float fontSize = 16.f;
    bool bold = false;
    bool italic = false;

    // Document units onto this component's points.
    GPUWidgets::AffineTransform transform;
    Viewport viewport;

    // Outermost first.
    Vector<ClipReference> clips;
};

namespace
{
float fillFlatness()
{
    return GPUWidgets::Path {}.getFlatness();
}

float strokeFlatness()
{
    return fillFlatness() * 0.1f;
}

std::string firstFontFamily(const std::string& value)
{
    auto first = std::string_view {value}.substr(0, value.find(','));

    return std::string {Strings::trimmedView(first, " \t\n\v\f\r'\"")};
}

GPUWidgets::FillRule parseFillRule(const std::string& value)
{
    return value == "evenodd" ? GPUWidgets::FillRule::EvenOdd
                              : GPUWidgets::FillRule::NonZero;
}

GPUWidgets::LineCap parseLineCap(const std::string& value)
{
    if (value == "round")
        return GPUWidgets::LineCap::Round;
    if (value == "square")
        return GPUWidgets::LineCap::Square;

    return GPUWidgets::LineCap::Butt;
}

GPUWidgets::LineJoin parseLineJoin(const std::string& value)
{
    if (value == "round")
        return GPUWidgets::LineJoin::Round;
    if (value == "bevel")
        return GPUWidgets::LineJoin::Bevel;

    return GPUWidgets::LineJoin::Miter;
}

void applyPaint(const std::string& value,
                Graphics::Color& colour,
                std::string& reference,
                bool& present)
{
    if (value.empty())
        return;

    auto referenced = parsePaintReference(value);

    if (!referenced.empty())
    {
        reference = referenced;
        present = true;
        return;
    }

    reference.clear();

    auto parsed = parseColor(value);
    present = !parsed.isNone;

    if (present)
        colour = parsed.color;
}

void applyNumber(const std::string& value, float& target)
{
    if (!value.empty())
        target = parseNumberOr(value, target);
}

void applyLength(const std::string& value,
                 const Viewport& viewport,
                 LengthAxis axis,
                 float& target)
{
    if (!value.empty())
        target = parseLength(value, viewport, axis, target);
}

bool isContainerTag(const std::string& tag)
{
    return tag == "g" || tag == "svg";
}

bool isViewportTag(const std::string& tag)
{
    return tag == "symbol" || tag == "svg";
}

constexpr int maxUseDepth = 8;

constexpr int maxPatternTiles = 256;

bool isDisplayed(const SVGElement& element)
{
    return !Strings::equalsCaseInsensitive(PropertyReader {element}("display"),
                                           "none");
}

Graphics::Image decodeDataUri(const std::string& href)
{
    if (href.rfind("data:", 0) != 0)
        return {};

    auto comma = href.find(',');

    if (comma == std::string::npos)
        return {};

    auto header = Strings::toLower(href.substr(5, comma - 5));

    if (header.rfind("image/", 0) != 0
        || header.find(";base64") == std::string::npos)
        return {};

    auto text = std::string {};
    text.reserve(href.size() - comma);

    for (auto i = comma + 1; i < href.size(); ++i)
        if (!Strings::isAsciiSpace(href[i]))
            text += href[i];

    while (text.size() % 4 != 0)
        text += '=';

    auto bytes = Base64::decode(text);

    if (!bytes.has_value() || bytes->empty())
        return {};

    return Graphics::Image::decode(
        reinterpret_cast<const std::uint8_t*>(bytes->data()),
        static_cast<int>(bytes->size()));
}

float boxFraction(const SVGElement& element, const std::string& name)
{
    return parseLength(element.attr(name), {1.f, 1.f}, LengthAxis::Horizontal, 0.f);
}

float elementOpacity(const SVGElement& element)
{
    auto value = PropertyReader {element}("opacity");

    if (value.empty())
        return 1.f;

    return std::clamp(parseNumberOr(value, 1.f), 0.f, 1.f);
}

void applyDashPattern(const std::string& value, GPUWidgets::DashPattern& dash)
{
    if (value.empty())
        return;

    dash.lengths = Strings::equalsCaseInsensitive(value, "none")
                       ? Vector<float> {}
                       : parseNumberList(value);
}
} // namespace

void SVGComponent::applyPresentationAttributes(Style& style,
                                               const SVGElement& element)
{
    auto read = PropertyReader {element};

    applyPaint(read("fill"), style.fill, style.fillReference, style.hasFill);
    applyPaint(read("stroke"), style.stroke, style.strokeReference, style.hasStroke);

    applyLength(read("stroke-width"),
                style.viewport,
                LengthAxis::Diagonal,
                style.strokeStyle.width);

    applyNumber(read("stroke-miterlimit"), style.strokeStyle.miterLimit);
    applyNumber(read("stroke-dashoffset"), style.dash.offset);
    applyNumber(read("fill-opacity"), style.fillOpacity);
    applyNumber(read("stroke-opacity"), style.strokeOpacity);
    applyNumber(read("font-size"), style.fontSize);

    applyDashPattern(read("stroke-dasharray"), style.dash);

    auto fillRule = read("fill-rule");
    if (!fillRule.empty())
        style.fillRule = parseFillRule(fillRule);

    auto cap = read("stroke-linecap");
    if (!cap.empty())
        style.strokeStyle.cap = parseLineCap(cap);

    auto join = read("stroke-linejoin");
    if (!join.empty())
        style.strokeStyle.join = parseLineJoin(join);

    auto family = read("font-family");
    if (!family.empty())
        style.fontFamily = firstFontFamily(family);

    constexpr auto lightestBoldWeight = 600.f;

    auto weight = read("font-weight");
    if (!weight.empty())
        style.bold = weight == "bold" || weight == "bolder"
                     || (Strings::isAsciiDigit(weight.front())
                         && parseNumberOr(weight, 0.f) >= lightestBoldWeight);

    auto slant = read("font-style");
    if (!slant.empty())
        style.italic = slant == "italic" || slant == "oblique";

    auto visibility = read("visibility");
    if (!visibility.empty() && visibility != "inherit")
        style.visible = visibility == "visible";

    auto transform = element.attr("transform");
    if (!transform.empty())
        style.transform = parseTransformMatrix(transform).then(style.transform);

    auto clip = parsePaintReference(read("clip-path"));

    if (!clip.empty())
        style.clips.add({clip, style.transform, style.viewport});
}

SVGComponent::SVGComponent() = default;
SVGComponent::~SVGComponent() = default;

Graphics::Rect SVGComponent::getViewBox() const
{
    return viewBox;
}

PreserveAspectRatio SVGComponent::getAspectRatio() const
{
    return aspectRatio;
}

float SVGComponent::getDocumentWidth() const
{
    return documentWidth;
}

float SVGComponent::getDocumentHeight() const
{
    return documentHeight;
}

int SVGComponent::getShapeCount() const
{
    return shapes.size();
}

int SVGComponent::getOpacityGroupCount() const
{
    return groups.size();
}

int SVGComponent::getClipCount() const
{
    return clips.size();
}

int SVGComponent::getImageCount() const
{
    return images.size();
}

void SVGComponent::setDocument(const SVGElement& root)
{
    documentRoot = root;

    embeddedImages.clear();
    embeddedImageIndex.clear();

    elementsById.clear();
    collectIds(documentRoot, elementsById);

    auto declaresWidth = namesAnIntrinsicLength(root.attr("width"));
    auto declaresHeight = namesAnIntrinsicLength(root.attr("height"));

    documentWidth = declaresWidth ? root.numAttr("width", 300.f) : 300.f;
    documentHeight = declaresHeight ? root.numAttr("height", 150.f) : 150.f;

    aspectRatio = parsePreserveAspectRatio(root.attr("preserveAspectRatio"));

    auto numbers = parseNumberList(root.attr("viewBox"));

    if (numbers.size() >= 4)
    {
        viewBox = {numbers[0], numbers[1], numbers[2], numbers[3]};

        if (!declaresWidth)
            documentWidth = viewBox.w;

        if (!declaresHeight)
            documentHeight = viewBox.h;
    }
    else
    {
        viewBox = {0.f, 0.f, documentWidth, documentHeight};
    }

    rebuild();
    repaint();
}

GPUWidgets::AffineTransform SVGComponent::documentToComponent() const
{
    return viewBoxTransform(viewBox, getLocalBounds(), aspectRatio);
}

void SVGComponent::clearContent()
{
    order.clear();
    output = &order;
    shapes.clear();
    groups.clear();
    clips.clear();
    texts.clear();
    images.clear();
}

void SVGComponent::rebuild()
{
    clearContent();

    auto area = getLocalBounds();

    if (area.w > 0.f && area.h > 0.f && !documentRoot.tag.empty())
    {
        auto style = Style {};
        style.transform = documentToComponent();
        style.viewport = {viewBox.w, viewBox.h};

        buildElement(documentRoot, style, 0);
    }
}

void SVGComponent::resized()
{
    rebuild();
}

void SVGComponent::buildElement(const SVGElement& element,
                                const Style& inherited,
                                int useDepth)
{
    if (!isDisplayed(element))
        return;

    auto style = inherited;
    applyPresentationAttributes(style, element);

    auto own = elementOpacity(element);

    auto leaf =
        isShapeTag(element.tag) || element.tag == "text" || element.tag == "image";

    if (leaf || own >= 1.f)
    {
        style.opacity *= own;
        buildElementContent(element, style, useDepth);
        return;
    }

    buildOpacityGroup(element, style, useDepth, own);
}

void SVGComponent::buildOpacityGroup(const SVGElement& element,
                                     const Style& style,
                                     int depth,
                                     float opacity)
{
    auto content = Vector<Drawable> {};
    auto* enclosing = output;

    output = &content;
    buildElementContent(element, style, depth);
    output = enclosing;

    if (content.empty())
        return;

    // After the content: UI::Layer renders layers in registration order.
    auto& group = groups.createNew(*this);

    group.content = std::move(content);
    group.layer.setOpacity(opacity);
    group.layer.setBounds(boundsOf(group.content));

    auto index = groups.size() - 1;

    group.layer.onPaint = [this, index](UI::Graphics& g)
    { paintDrawables(g, groups[index]->content); };

    output->add({Drawable::Kind::Group, index});
}

void SVGComponent::buildElementContent(const SVGElement& element,
                                       const Style& style,
                                       int depth)
{
    if (isShapeTag(element.tag))
    {
        buildShapes(element, style, depth);
        return;
    }

    if (element.tag == "text")
    {
        buildTextRun(element, style);
        return;
    }

    if (element.tag == "image")
    {
        buildImage(element, style);
        return;
    }

    if (element.tag == "use")
    {
        buildUse(element, style, depth);
        return;
    }

    if (element.tag == "svg" && &element != &documentRoot)
    {
        buildNestedSvg(element, style, depth);
        return;
    }

    if (!isContainerTag(element.tag))
        return;

    for (auto& child: element.children)
        buildElement(child, style, depth);
}

Graphics::Rect SVGComponent::boundsOf(const Vector<Drawable>& drawables) const
{
    auto area = getLocalBounds();
    auto result = Graphics::Rect {};
    auto found = false;

    auto include = [&](const Graphics::Rect& rect)
    {
        if (!found)
        {
            result = rect;
            found = true;
            return;
        }

        auto left = std::min(result.x, rect.x);
        auto top = std::min(result.y, rect.y);

        result = {left,
                  top,
                  std::max(result.right(), rect.right()) - left,
                  std::max(result.bottom(), rect.bottom()) - top};
    };

    for (const auto& item: drawables)
    {
        if (item.kind == Drawable::Kind::Shape)
        {
            constexpr auto pixelSnapAndFeatherMargin = 1.f;
            const auto& shape = *shapes[item.index];

            include(shape.maskBounds.inset(-pixelSnapAndFeatherMargin));
            continue;
        }

        if (item.kind == Drawable::Kind::Group)
        {
            include(groups[item.index]->layer.getBounds());
            continue;
        }

        if (item.kind == Drawable::Kind::Image)
        {
            include(images[item.index].dest);
            continue;
        }

        auto textExtentIsUnknownUntilPaint = area;
        return textExtentIsUnknownUntilPaint;
    }

    return found ? result.intersection(area) : Graphics::Rect {};
}

const SVGElement* SVGComponent::findElementById(const std::string& id) const
{
    if (id.empty())
        return nullptr;

    auto found = elementsById.find(id);

    return found != elementsById.end() ? found->second : nullptr;
}

void SVGComponent::buildUse(const SVGElement& element, const Style& style, int depth)
{
    if (depth >= maxUseDepth)
        return;

    auto* target = findElementById(hrefId(element));

    if (target == nullptr)
        return;

    auto useStyle = style;
    useStyle.transform =
        GPUWidgets::AffineTransform::translation(
            lengthAttr(element, "x", style.viewport, LengthAxis::Horizontal),
            lengthAttr(element, "y", style.viewport, LengthAxis::Vertical))
            .then(useStyle.transform);

    if (isViewportTag(target->tag))
    {
        buildSymbol(*target, element, useStyle, depth + 1);
        return;
    }

    buildElement(*target, useStyle, depth + 1);
}

void SVGComponent::buildSymbol(const SVGElement& symbol,
                               const SVGElement& useSite,
                               const Style& inherited,
                               int depth)
{
    auto style = inherited;
    applyPresentationAttributes(style, symbol);

    auto outer = inherited.viewport;

    auto sizeFrom = [&](const std::string& name, LengthAxis axis, float fallback)
    { return lengthAttr(useSite, name, outer, axis, fallback); };

    auto numbers = parseNumberList(symbol.attr("viewBox"));

    if (numbers.size() >= 4)
    {
        auto box = Graphics::Rect {numbers[0], numbers[1], numbers[2], numbers[3]};

        auto viewport =
            Graphics::Rect {0.f,
                            0.f,
                            sizeFrom("width", LengthAxis::Horizontal, box.w),
                            sizeFrom("height", LengthAxis::Vertical, box.h)};

        auto fit = parsePreserveAspectRatio(symbol.attr("preserveAspectRatio"));

        style.transform = viewBoxTransform(box, viewport, fit).then(style.transform);
        style.viewport = {box.w, box.h};
    }
    else
    {
        style.viewport = {sizeFrom("width", LengthAxis::Horizontal, outer.width),
                          sizeFrom("height", LengthAxis::Vertical, outer.height)};
    }

    for (auto& child: symbol.children)
        buildElement(child, style, depth);
}

void SVGComponent::buildNestedSvg(const SVGElement& element,
                                  const Style& inherited,
                                  int depth)
{
    auto style = inherited;
    auto outer = inherited.viewport;

    auto lengthOf = [&](const std::string& name, LengthAxis axis, float fallback)
    { return lengthAttr(element, name, outer, axis, fallback); };

    style.transform = GPUWidgets::AffineTransform::translation(
                          lengthOf("x", LengthAxis::Horizontal, 0.f),
                          lengthOf("y", LengthAxis::Vertical, 0.f))
                          .then(style.transform);

    auto numbers = parseNumberList(element.attr("viewBox"));

    if (numbers.size() >= 4)
    {
        auto box = Graphics::Rect {numbers[0], numbers[1], numbers[2], numbers[3]};
        auto viewport =
            Graphics::Rect {0.f,
                            0.f,
                            lengthOf("width", LengthAxis::Horizontal, box.w),
                            lengthOf("height", LengthAxis::Vertical, box.h)};
        auto fit = parsePreserveAspectRatio(element.attr("preserveAspectRatio"));

        style.transform = viewBoxTransform(box, viewport, fit).then(style.transform);

        style.viewport = {box.w, box.h};
    }
    else
    {
        style.viewport = {lengthOf("width", LengthAxis::Horizontal, outer.width),
                          lengthOf("height", LengthAxis::Vertical, outer.height)};
    }

    for (auto& child: element.children)
        buildElement(child, style, depth);
}

void SVGComponent::buildShapes(const SVGElement& element,
                               const Style& style,
                               int depth)
{
    if (!style.visible)
        return;

    auto scale = style.transform.getScaleFactor();

    if (scale <= 0.f)
        return;

    auto fillPath =
        style.hasFill
            ? buildGeometry(element, style.viewport, fillFlatness() / scale)
            : GPUWidgets::Path {};

    auto strokePath =
        style.hasStroke && style.strokeStyle.width > 0.f
            ? buildGeometry(element, style.viewport, strokeFlatness() / scale)
            : GPUWidgets::Path {};

    auto objectBounds =
        !fillPath.isEmpty() ? fillPath.getBounds() : strokePath.getBounds();

    auto clip = resolveClips(style, objectBounds);

    if (clip.hasRect && clip.rect.isEmpty())
        return;

    auto* pattern = findElementById(style.fillReference);

    if (pattern != nullptr && pattern->tag == "pattern")
        buildPatternFill(*pattern, fillPath, style, depth);
    else if (!fillPath.isEmpty())
        addShape(
            fillPath.transformed(style.transform),
            style.fill.withAlpha(style.fill.a * style.opacity * style.fillOpacity),
            style.fillRule,
            clip,
            gradientFor(style.fillReference, objectBounds, style.transform));

    if (!strokePath.isEmpty())
    {
        auto region = GPUWidgets::strokeToFill(
            GPUWidgets::dashPath(strokePath, style.dash), style.strokeStyle);

        addShape(region.transformed(style.transform),
                 style.stroke.withAlpha(style.stroke.a * style.opacity
                                        * style.strokeOpacity),
                 GPUWidgets::FillRule::NonZero,
                 clip,
                 gradientFor(style.strokeReference,
                             strokePath.getBounds(),
                             style.transform));
    }
}

void SVGComponent::buildTextRun(const SVGElement& element, const Style& style)
{
    if (!style.visible || element.textContent.empty())
        return;

    auto scale = style.transform.getScaleFactor();
    auto pointSize = style.fontSize * scale;

    if (pointSize <= 0.f)
        return;

    auto run = TextRun {};
    run.text = element.textContent;
    run.baseline = style.transform.apply(
        {lengthAttr(element, "x", style.viewport, LengthAxis::Horizontal),
         lengthAttr(element, "y", style.viewport, LengthAxis::Vertical)});

    run.colour =
        style.hasFill
            ? style.fill.withAlpha(style.fill.a * style.opacity * style.fillOpacity)
            : Graphics::Color::black(0.f);

    auto anchor = element.attr("text-anchor");

    if (anchor == "middle")
        run.anchor = TextAnchor::Middle;
    else if (anchor == "end")
        run.anchor = TextAnchor::End;

    run.font = {
        style.fontFamily, pointSize, Text::toFontStyle(style.bold, style.italic)};

    auto unmeasuredTextBounds = Graphics::Rect {};
    run.clip = resolveClips(style, unmeasuredTextBounds);

    if (run.clip.hasRect && run.clip.rect.isEmpty())
        return;

    texts.add(run);
    output->add({Drawable::Kind::Text, texts.size() - 1});
}

SVGComponent::EmbeddedImage*
    SVGComponent::embeddedImageFor(const SVGElement& element)
{
    auto found = embeddedImageIndex.find(&element);

    if (found == embeddedImageIndex.end())
    {
        auto href = element.attr("href");

        if (href.empty())
            href = element.attr("xlink:href");

        auto& entry = embeddedImages.createNew();

        entry.pixels = decodeDataUri(href);
        entry.width = entry.pixels.width();
        entry.height = entry.pixels.height();

        found =
            embeddedImageIndex.emplace(&element, embeddedImages.size() - 1).first;
    }

    auto* entry = &*embeddedImages[found->second];

    return entry->width > 0 && entry->height > 0 ? entry : nullptr;
}

void SVGComponent::buildImage(const SVGElement& element, const Style& style)
{
    if (!style.visible || style.opacity <= 0.f)
        return;

    auto* embedded = embeddedImageFor(element);

    if (embedded == nullptr)
        return;

    auto natural =
        Graphics::Rect {0.f, 0.f, (float) embedded->width, (float) embedded->height};

    auto port = Graphics::Rect {
        lengthAttr(element, "x", style.viewport, LengthAxis::Horizontal),
        lengthAttr(element, "y", style.viewport, LengthAxis::Vertical),
        lengthAttr(
            element, "width", style.viewport, LengthAxis::Horizontal, natural.w),
        lengthAttr(
            element, "height", style.viewport, LengthAxis::Vertical, natural.h)};

    if (port.isEmpty())
        return;

    auto fit = parsePreserveAspectRatio(element.attr("preserveAspectRatio"));
    auto placement = viewBoxTransform(natural, port, fit).then(style.transform);

    if (placement.getDeterminant() == 0.f)
        return;

    auto dest = style.transform.apply(port).intersection(placement.apply(natural));

    if (dest.isEmpty())
        return;

    auto clip = resolveClips(style, port);

    if (clip.hasRect && clip.rect.isEmpty())
        return;

    images.add(
        {embedded, placement.inverted().apply(dest), dest, style.opacity, clip});
    output->add({Drawable::Kind::Image, images.size() - 1});
}

void SVGComponent::buildPatternFill(const SVGElement& element,
                                    const GPUWidgets::Path& fillPath,
                                    const Style& style,
                                    int depth)
{
    if (fillPath.isEmpty() || depth >= maxUseDepth)
        return;

    auto box = fillPath.getBounds();

    auto length = [&](const std::string& name, LengthAxis axis)
    { return lengthAttr(element, name, style.viewport, axis); };

    auto tile = element.attr("patternUnits") == "userSpaceOnUse"
                    ? Graphics::Rect {length("x", LengthAxis::Horizontal),
                                      length("y", LengthAxis::Vertical),
                                      length("width", LengthAxis::Horizontal),
                                      length("height", LengthAxis::Vertical)}
                    : Graphics::Rect {box.x + box.w * boxFraction(element, "x"),
                                      box.y + box.h * boxFraction(element, "y"),
                                      box.w * boxFraction(element, "width"),
                                      box.h * boxFraction(element, "height")};

    if (tile.isEmpty())
        return;

    auto content = GPUWidgets::AffineTransform {};
    auto numbers = parseNumberList(element.attr("viewBox"));

    if (numbers.size() >= 4)
        content = viewBoxTransform(
            {numbers[0], numbers[1], numbers[2], numbers[3]},
            {0.f, 0.f, tile.w, tile.h},
            parsePreserveAspectRatio(element.attr("preserveAspectRatio")));
    else if (element.attr("patternContentUnits") == "objectBoundingBox")
        content = GPUWidgets::AffineTransform::scaling(box.w, box.h);

    auto patternTransform = parseTransformMatrix(element.attr("patternTransform"));

    if (patternTransform.getDeterminant() == 0.f)
        return;

    auto patternToComponent = patternTransform.then(style.transform);
    auto covered = patternTransform.inverted().apply(box);

    auto firstColumn = (int) std::floor((covered.x - tile.x) / tile.w);
    auto lastColumn = (int) std::ceil((covered.right() - tile.x) / tile.w);
    auto firstRow = (int) std::floor((covered.y - tile.y) / tile.h);
    auto lastRow = (int) std::ceil((covered.bottom() - tile.y) / tile.h);

    if ((long long) (lastColumn - firstColumn) * (lastRow - firstRow)
        > maxPatternTiles)
        return;

    auto shape =
        addClipRegion(fillPath.transformed(style.transform), style.fillRule);

    for (auto row = firstRow; row < lastRow; ++row)
    {
        for (auto column = firstColumn; column < lastColumn; ++column)
        {
            auto cell = Graphics::Rect {tile.x + tile.w * (float) column,
                                        tile.y + tile.h * (float) row,
                                        tile.w,
                                        tile.h};

            auto cellPath = GPUWidgets::Path {};
            cellPath.addRect(cell);

            auto tileStyle = Style {};
            tileStyle.viewport = style.viewport;
            tileStyle.opacity = style.opacity * style.fillOpacity;
            tileStyle.transform =
                content
                    .then(GPUWidgets::AffineTransform::translation(cell.x, cell.y))
                    .then(patternToComponent);
            tileStyle.clips = style.clips;
            tileStyle.clips.add(
                {{},
                 {},
                 {},
                 addClipRegion(cellPath.transformed(patternToComponent),
                               GPUWidgets::FillRule::NonZero)});
            tileStyle.clips.add({{}, {}, {}, shape});

            for (auto& child: element.children)
                buildElement(child, tileStyle, depth + 1);
        }
    }
}

void SVGComponent::addShape(const GPUWidgets::Path& path,
                            const Graphics::Color& colour,
                            GPUWidgets::FillRule rule,
                            const ClipState& clip,
                            const UI::Gradient& gradient)
{
    auto& shape = shapes.createNew(*this);

    shape.colour = colour;
    shape.gradient = gradient;
    shape.clip = clip;
    shape.maskBounds = path.getBounds();
    shape.mask.setPath(path, rule);

    output->add({Drawable::Kind::Shape, shapes.size() - 1});
}

int SVGComponent::findOrAddClip(const std::string& reference,
                                const GPUWidgets::AffineTransform& transform,
                                const Viewport& viewport,
                                const Graphics::Rect& objectBounds)
{
    auto placedAgainstBox = clipUsesBoundingBox(reference, elementsById);

    if (placedAgainstBox && (objectBounds.w <= 0.f || objectBounds.h <= 0.f))
        return -1;

    auto placementBounds = placedAgainstBox ? objectBounds : Graphics::Rect {};

    auto matches = [&](const Clip& clip)
    {
        return clip.reference == reference && clip.transform == transform
               && clip.viewport == viewport
               && UI::sameRect(clip.objectBounds, placementBounds);
    };

    for (auto i = 0; i < clips.size(); ++i)
        if (matches(*clips[i]))
            return i;

    auto scale = transform.getScaleFactor();

    if (scale <= 0.f)
        return -1;

    auto region = resolveClipPath(
        reference, elementsById, placementBounds, viewport, fillFlatness() / scale);

    if (!region.resolved)
        return -1;

    auto index = addClipRegion(region.path.transformed(transform), region.rule);
    auto& clip = *clips[index];

    clip.reference = reference;
    clip.transform = transform;
    clip.objectBounds = placementBounds;
    clip.viewport = viewport;

    return index;
}

int SVGComponent::addClipRegion(const GPUWidgets::Path& path,
                                GPUWidgets::FillRule rule)
{
    auto& clip = clips.createNew(*this);

    if (auto rectangle = asAxisAlignedRect(path))
    {
        clip.isRectangle = true;
        clip.bounds = *rectangle;

        return clips.size() - 1;
    }

    clip.bounds = path.getBounds();
    clip.mask.setBacking(UI::PathShape::Backing::Mask);
    clip.mask.setPath(path, rule);

    return clips.size() - 1;
}

SVGComponent::ClipState
    SVGComponent::resolveClips(const Style& style,
                               const Graphics::Rect& objectBounds)
{
    auto result = ClipState {};

    for (const auto& reference: style.clips)
    {
        auto index = reference.region >= 0 ? reference.region
                                           : findOrAddClip(reference.reference,
                                                           reference.transform,
                                                           reference.viewport,
                                                           objectBounds);

        if (index < 0)
            continue;

        const auto& clip = *clips[index];

        result.rect =
            result.hasRect ? result.rect.intersection(clip.bounds) : clip.bounds;
        result.hasRect = true;

        if (!clip.isRectangle)
            result.maskIndex = index;
    }

    return result;
}

UI::Gradient
    SVGComponent::gradientFor(const std::string& reference,
                              const Graphics::Rect& objectBounds,
                              const GPUWidgets::AffineTransform& transform) const
{
    if (reference.empty())
        return {};

    return resolveGradient(
        reference, elementsById, objectBounds, viewBox, transform);
}

int SVGComponent::getFontCount() const
{
    auto distinct = Vector<UI::Font> {};

    for (auto& run: texts)
    {
        auto seen = false;

        for (auto& font: distinct)
            seen =
                seen
                || (font.style == run.font.style && Text::sameFace(font, run.font));

        if (!seen)
            distinct.add(run.font);
    }

    return distinct.size();
}

float SVGComponent::getTotalMaskArea() const
{
    auto total = 0.f;

    for (auto& shape: shapes)
        total += shape->maskBounds.w * shape->maskBounds.h;

    return total;
}

float SVGComponent::getAtlasMaskArea() const
{
    auto total = 0.f;

    for (auto& shape: shapes)
        if (!shape->mask.isMeshed())
            total += shape->maskBounds.w * shape->maskBounds.h;

    return total;
}

int SVGComponent::getDroppedShapeCount() const
{
    auto count = 0;

    for (auto& shape: shapes)
        if (shape->mask.wasDropped())
            ++count;

    return count;
}

int SVGComponent::getClipMaskCount() const
{
    auto count = 0;

    for (auto& clip: clips)
        if (!clip->isRectangle)
            ++count;

    return count;
}

int SVGComponent::getMeshedShapeCount() const
{
    auto count = 0;

    for (auto& shape: shapes)
        if (shape->mask.isMeshed())
            ++count;

    return count;
}

void SVGComponent::paint(UI::Graphics& g)
{
    paintDrawables(g, order);
}

void SVGComponent::paintDrawables(UI::Graphics& g, const Vector<Drawable>& drawables)
{
    auto drawShape = [&](const Shape& shape)
    {
        g.setColour(shape.colour);

        if (shape.gradient.isEmpty())
            g.clearGradient();
        else
            g.setGradient(shape.gradient);

        g.fillPath(shape.mask);
    };

    auto drawText = [&](const TextRun& run)
    {
        g.setFont(run.font);

        auto x = run.baseline.x;

        if (run.anchor == TextAnchor::Middle)
            x -= g.measureText(run.text) * 0.5f;
        else if (run.anchor == TextAnchor::End)
            x -= g.measureText(run.text);

        g.setColour(run.colour);
        g.drawText(run.text, {x, run.baseline.y});
    };

    auto drawImage = [&](const ImageRun& run)
    {
        auto& image = *run.image;

        if (image.texture == nullptr && image.pixels.isValid()
            && getHost() != nullptr)
        {
            image.texture = getHost()->getImageCache().get(image.pixels);
            image.pixels = {};
        }

        g.drawImage(image.texture, run.source, run.dest, run.opacity);
    };

    auto applyClip = [&](const ClipState& clip)
    {
        if (clip.hasRect)
            g.reduceClipRegion(clip.rect);

        if (clip.maskIndex >= 0)
            g.reduceClipToShape(clips[clip.maskIndex]->mask);
    };

    auto draw = [&](const Drawable& item)
    {
        if (item.kind == Drawable::Kind::Text)
        {
            drawText(texts[item.index]);
            return;
        }

        if (item.kind == Drawable::Kind::Image)
        {
            drawImage(images[item.index]);
            return;
        }

        if (item.kind == Drawable::Kind::Group)
        {
            g.drawLayer(groups[item.index]->layer);
            return;
        }

        drawShape(*shapes[item.index]);
    };

    for (auto& item: drawables)
    {
        const auto* clip =
            item.kind == Drawable::Kind::Text    ? &texts[item.index].clip
            : item.kind == Drawable::Kind::Shape ? &shapes[item.index]->clip
            : item.kind == Drawable::Kind::Image ? &images[item.index].clip
                                                 : nullptr;

        if (clip == nullptr || clip->isEmpty())
        {
            draw(item);
            continue;
        }

        auto scope = UI::Graphics::ScopedState {g};
        applyClip(*clip);

        draw(item);
    }
}
} // namespace eacp::SVG
