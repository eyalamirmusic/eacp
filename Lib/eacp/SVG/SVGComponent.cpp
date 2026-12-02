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
// What a clip-path came to for one drawable: the region multiplying its
// coverage, and the rectangle everything rectangular about its clips
// intersected to.
//
// Both, and not one or the other. The rectangle is what a rectangular clip
// is exactly, what an outer clip contributes when an inner one already holds
// the mask, what a clip the atlas refused falls back to, and the only thing
// that reaches the text renderer.
struct SVGComponent::ClipState
{
    int maskIndex = -1;
    Graphics::Rect rect;
    bool hasRect = false;

    bool isEmpty() const { return maskIndex < 0 && !hasRect; }
};

// One filled region: the mask a kernel rasterized for it and the colour it
// is multiplied by. A stroke is one of these too, its geometry being the
// region the pen covers rather than the pen's path.
struct SVGComponent::Shape
{
    explicit Shape(UI::Component& owner)
        : mask(owner)
    {
    }

    UI::PathShape mask;
    Graphics::Color colour;
    ClipState clip;

    // The gradient the colour is replaced by, empty for the usual case.
    // Resolved when the shape was built rather than at paint time, because
    // placing one needs the geometry: a gradient in bounding-box units means
    // something different for every element it paints.
    UI::Gradient gradient;

    // The geometry's own bounds, kept because the mask's are only known once
    // a kernel has rasterized it and this has to be readable before that.
    Graphics::Rect maskBounds;
};

enum class SVGComponent::TextAnchor
{
    Start,
    Middle,
    End
};

// A string placed on its baseline, in this component's points. The anchor is
// resolved at paint time rather than here, because resolving it needs the
// width of the glyphs that will actually be drawn and only the renderer
// knows that.
struct SVGComponent::TextRun
{
    std::string text;
    Graphics::Point baseline;
    Graphics::Color colour;
    TextAnchor anchor = TextAnchor::Start;

    // The face, in the size the transform left it at. A value rather than an
    // index into a table of renderers: one atlas holds every face the
    // document uses, so there is no table and nothing to keep in step with
    // it across a rebuild.
    UI::Font font;

    // Only the rectangle of it ever applies. See ClipState.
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

// A clip region the document referenced, built once however many drawables
// it cuts.
//
// Shared where a group's clip-path covers twenty children, which is the
// usual way a document writes one: the region is the same mask at the same
// place for every one of them, so the twenty are one entry here. That is not
// true of <use>, whose instances differ by a transform, and it stops being
// true here for the same reason -- a clip in bounding-box units is placed
// against each element it clips, so those do not share.
struct SVGComponent::Clip
{
    explicit Clip(UI::Component& owner)
        : mask(owner)
    {
    }

    std::string reference;
    GPUWidgets::AffineTransform transform;
    Graphics::Rect objectBounds;

    // Part of what two askers have to agree on before they share a region,
    // since a clipPath written in percentages resolves to different geometry
    // under two viewports however alike everything else about them is.
    Viewport viewport;

    // Unused for a clip that came out a rectangle, which needs no mask: the
    // bounds below are the whole of it, and a scissor rect draws them for
    // nothing.
    UI::PathShape mask;
    bool isRectangle = false;

    Graphics::Rect bounds;
};

// Document order, which is paint order: SVG has no z-index and later
// elements cover earlier ones. Shapes, text runs and groups live in their
// own vectors because neither a PathShape nor a Layer can be moved -- each
// registers with its component in its constructor -- so this is what keeps
// them interleaved the way the markup had them.
struct SVGComponent::Drawable
{
    enum class Kind
    {
        Shape,
        Text,
        Image,

        // A group composited as a unit rather than drawn shape by shape,
        // which is what a container's own opacity means. See OpacityGroup.
        Group
    };

    Kind kind = Kind::Shape;
    int index = 0;
};

// A container the document asked to fade as a whole: its content, and the
// texture that content is rendered into so the fade can be applied once.
//
// The distinction is the whole feature. Multiplying a group's opacity into
// each of its children's colours -- which is what this module did before --
// fades the children; the format means the
// group. They agree exactly until two shapes inside it overlap, and there
// the first shows the seam between them and the second does not.
//
// Built innermost-first, because a layer may hold another and UI::Layer
// renders them in the order they registered.
struct SVGComponent::OpacityGroup
{
    explicit OpacityGroup(UI::Component& owner)
        : layer(owner)
    {
    }

    UI::Layer layer;
    Vector<Drawable> content;
};

// Everything an element inherits from the tree above it.
//
// The whole reason it exists: reading fill straight off the element with no
// walk to the parent means a `<g fill="red">` colours nothing and every child
// of it comes out black. Most real documents set fill on a group, which
// makes that one bug enough to render an illustration in the wrong colours from
// end to end.
struct SVGComponent::Style
{
    // A clip-path an element asked for, and the space it was asked for in.
    struct ClipReference
    {
        std::string reference;
        GPUWidgets::AffineTransform transform;

        // Which includes the viewport, a clipPath's own geometry being as free
        // to write itself in percentages as anything else is.
        Viewport viewport;

        int region = -1;
    };

    Graphics::Color fill = Graphics::Color::black();
    Graphics::Color stroke = Graphics::Color::black();
    bool hasFill = true;
    bool hasStroke = false;
    bool visible = true;

    // The id a `fill="url(#id)"` names, empty for the usual case of a colour.
    // Inherited like the colour it stands in for, so a group can paint its
    // children with one gradient.
    std::string fillReference;
    std::string strokeReference;

    // Multiplied into the colours, which is what an element's own opacity is.
    // A *container's* is not this: it composites the group through a layer and
    // never reaches here, so what this carries is only ever the product of the
    // element's own and whatever an enclosing group left opaque.
    float opacity = 1.f;
    float fillOpacity = 1.f;
    float strokeOpacity = 1.f;

    GPUWidgets::FillRule fillRule = GPUWidgets::FillRule::NonZero;

    // Width in the document's units, converted when the region is built.
    GPUWidgets::StrokeStyle strokeStyle;

    // Cut into the centre line before it is stroked, and therefore in the
    // document's units too.
    GPUWidgets::DashPattern dash;

    std::string fontFamily = UI::defaultUIFontFamily();
    float fontSize = 16.f;
    bool bold = false;
    bool italic = false;

    // The document's units onto this component's points, composed down the
    // tree. Baked into the geometry rather than applied to anything at draw
    // time, which is what lets the whole document be one component.
    GPUWidgets::AffineTransform transform;

    // The nearest viewport, in the units the element is written in: the root's
    // viewBox, and whatever a nested <svg> or a <symbol> replaced it with on the
    // way down. What every percentage below here is a percentage of.
    Viewport viewport;

    // The clip-paths in force, outermost first, each with the transform that was
    // in force where it was written -- a clip belongs to the space of the
    // element carrying it, and a child adding a transform of its own does not
    // move the clip it inherited.
    //
    // Carried rather than resolved on the spot because a clip in bounding-box
    // units cannot be resolved without the geometry it is about to cut, and that
    // does not exist while the style is being read. Resolving late is also what
    // shares one region between every child of a clipped group.
    //
    // clip-path is not an inherited property, and this is not it being inherited
    // -- an element's clip applies to the element, which for a container is
    // everything drawn inside it. Reading the attribute per element and adding
    // to the copy is exactly that scope.
    Vector<ClipReference> clips;
};

namespace
{
// Path's own default: the tolerance that holds a flattened curve inside a tenth
// of a device pixel at the usual 2x. Read off a default-constructed path rather
// than restated, so the two cannot drift.
float fillFlatness()
{
    return GPUWidgets::Path {}.getFlatness();
}

// Ten times tighter, for geometry about to be stroked. Offsetting a polyline
// amplifies whatever error the flattening left in it, and both edges of the
// stroke carry it -- see the note on strokeToFill, which measured the
// difference.
float strokeFlatness()
{
    return fillFlatness() * 0.1f;
}

// The first name of a font-family list, unquoted. "Georgia, 'Times New Roman',
// serif" is one face and two fallbacks, and the tier below has no way to be
// handed a fallback chain.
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

// A paint: a colour, or the id of a gradient the document defined elsewhere.
//
// The reference is remembered rather than resolved, because resolving it needs
// the shape -- a gradient in bounding-box units is placed against the geometry
// it fills, which does not exist yet while the style is being read.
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

// The referenced element's own coordinates, before a <use> places it. A
// <symbol> and a nested <svg> bring a viewBox and are therefore instantiated
// into whatever box the use site asks for; everything else is drawn where it
// was authored.
bool isViewportTag(const std::string& tag)
{
    return tag == "symbol" || tag == "svg";
}

// A <use> may name an element that contains the <use>, which the specification
// forbids and nothing in a file prevents. Eight levels is past anything an
// honest document nests and short enough that a cycle costs nothing.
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

// An element's own opacity, which is not a thing that inherits: it applies to
// the element, and for a container that means to the group rather than to each
// child. Read here rather than folded into the style, because those two are
// different pictures and only the caller knows which it is looking at.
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

    // A stroke width belongs to neither axis, so a percentage of it is one of
    // the viewport's diagonal over root two.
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

    // Inherited one at a time rather than as a pair, since a document sets one
    // on a group and the other on a child. Numeric weights count as bold from
    // 600 up, which is where the format puts the boundary.
    auto weight = read("font-weight");
    if (!weight.empty())
        style.bold = weight == "bold" || weight == "bolder"
                     || (Strings::isAsciiDigit(weight.front())
                         && parseNumberOr(weight, 0.f) >= 600.f);

    auto slant = read("font-style");
    if (!slant.empty())
        style.italic = slant == "italic" || slant == "oblique";

    auto visibility = read("visibility");
    if (!visibility.empty() && visibility != "inherit")
        style.visible = visibility == "visible";

    // Read off the attribute and not through the declarations, unlike everything
    // above it. SVG 1.1 has no transform *property*, and the CSS one that came
    // later writes its arguments differently enough - lengths with units,
    // angles with them too - that reading it here would be reading a grammar
    // parseTransformMatrix does not implement.
    auto transform = element.attr("transform");
    if (!transform.empty())
    {
        // The element's own transform maps its coordinates into its parent's,
        // so it applies before everything inherited.
        style.transform = parseTransformMatrix(transform).then(style.transform);
    }

    // After the transform, because the region a clip-path names is in the space
    // the element establishes rather than the one it sits in: a group that
    // translates carries its clip with it.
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

    // Into the copy, not the argument: these outlive the call and the caller's
    // element does not have to.
    elementsById.clear();
    collectIds(documentRoot, elementsById);

    // A root width of "100%" is a fraction of a viewport the document is not
    // being handed one of yet, so it says nothing about how big the drawing is
    // and is passed over exactly as a missing width would be -- which leaves the
    // viewBox's own extent, or the 300x150 the format falls back to.
    auto declaresWidth = namesAnIntrinsicLength(root.attr("width"));
    auto declaresHeight = namesAnIntrinsicLength(root.attr("height"));

    documentWidth = declaresWidth ? root.numAttr("width", 300.f) : 300.f;
    documentHeight = declaresHeight ? root.numAttr("height", 150.f) : 150.f;

    aspectRatio = parsePreserveAspectRatio(root.attr("preserveAspectRatio"));

    auto numbers = parseNumberList(root.attr("viewBox"));

    if (numbers.size() >= 4)
    {
        viewBox = {numbers[0], numbers[1], numbers[2], numbers[3]};

        // The origin is subtracted, not ignored. Reading only the third and
        // fourth numbers renders viewBox="10 20 100 100" shifted by (10, 20)
        // and nothing says so.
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

// Every mask in the document, built against the size the component is now.
//
// A resize therefore costs the whole document again -- flattening on the CPU and
// one compute dispatch on the GPU. That is the shape of the tier rather than an
// oversight: coverage is rasterized in device pixels, so a mask built for one
// size is the wrong mask for another, and the alternative is a document that
// goes soft as it grows.
void SVGComponent::rebuild()
{
    clearContent();

    auto area = getLocalBounds();

    if (area.w > 0.f && area.h > 0.f && !documentRoot.tag.empty())
    {
        auto style = Style {};
        style.transform = documentToComponent();

        // The viewBox is the viewport in the units the document is written in,
        // and it is the document's own size where there is no viewBox -- so a
        // percentage at the top level is a fraction of whatever this component
        // is showing, however the two are fitted together.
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
                                int depth)
{
    if (!isDisplayed(element))
        return;

    auto style = inherited;
    applyPresentationAttributes(style, element);

    auto own = elementOpacity(element);

    // A shape or a string has nothing to composite with: its opacity is its
    // colour's, exactly, and multiplying it in costs nothing and needs no
    // texture. Only a container is a *group*, and only a group that is actually
    // being faded is worth one.
    auto leaf =
        isShapeTag(element.tag) || element.tag == "text" || element.tag == "image";

    if (leaf || own >= 1.f)
    {
        style.opacity *= own;
        buildElementContent(element, style, depth);
        return;
    }

    buildOpacityGroup(element, style, depth, own);
}

// A container drawn into a texture of its own so the fade lands on the group
// rather than on each child of it.
//
// The children are built with the *inherited* opacity and not the group's, which
// is the whole point: their own alpha is what they were authored with, and the
// group's is applied once where the layer is composited.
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

    // Made here rather than before the content, because a layer may hold another
    // and UI::Layer renders them in the order they registered -- so the inner
    // one, whose own content is already built, has to exist first.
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

    // A nested <svg> met where it stands is a viewport of its own: placed by
    // its x and y, its viewBox mapped onto its width and height - the box's
    // own size when it gives none - the way a <use> of it maps the box onto
    // the use site. A sprite sheet is a document of these, one icon each, and
    // was drawn as a plain group: every icon at the scale it was authored in,
    // over every other.
    if (element.tag == "svg" && &element != &documentRoot)
    {
        buildNestedSvg(element, style, depth);
        return;
    }

    // Which is also what makes <defs> and <symbol> draw nothing where they
    // stand: neither is a container here, so neither is descended into except
    // through the <use> that names it.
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
            // The geometry's bounds and not the mask's, which only exist once a
            // kernel has rasterized one -- grown by a point, since a mask is the
            // geometry snapped out to whole device pixels and a mesh carries a
            // feather half a pixel wide.
            const auto& shape = *shapes[item.index];

            include(shape.maskBounds.inset(-1.f));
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

        // A run of text, whose extent is the width of glyphs nobody has measured
        // yet: only the renderer holding them can say, and it is not asked until
        // paint time. So the group takes the whole component rather than a box
        // that might cut the string.
        return area;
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

    // A use is the referenced element inside a group carrying the use's own
    // attributes, with x and y translating *within* that group -- so the
    // translation is the first thing the referenced geometry meets and the use's
    // transform, already folded into style, is applied to the result.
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

    // Built again rather than shared. A PathShape holds the mask a kernel
    // rasterized at one size and one place, so two use sites of one symbol are
    // two masks however identical the markup was -- which is the tier's cost for
    // an instanced document, and the reason a use of a big shape is as expensive
    // as writing it out.
    buildElement(*target, useStyle, depth + 1);
}

void SVGComponent::buildSymbol(const SVGElement& symbol,
                               const SVGElement& useSite,
                               const Style& inherited,
                               int depth)
{
    auto style = inherited;
    applyPresentationAttributes(style, symbol);

    // The use site's own width and height are lengths in the space the use was
    // written in, which is the viewport outside the one the symbol establishes.
    auto outer = inherited.viewport;

    auto sizeFrom = [&](const std::string& name, LengthAxis axis, float fallback)
    { return lengthAttr(useSite, name, outer, axis, fallback); };

    auto numbers = parseNumberList(symbol.attr("viewBox"));

    if (numbers.size() >= 4)
    {
        auto box = Graphics::Rect {numbers[0], numbers[1], numbers[2], numbers[3]};

        // The use site says how big the symbol is drawn. Said nothing, it is
        // drawn at the size it was authored, which is the box itself.
        auto viewport =
            Graphics::Rect {0.f,
                            0.f,
                            sizeFrom("width", LengthAxis::Horizontal, box.w),
                            sizeFrom("height", LengthAxis::Vertical, box.h)};

        auto fit = parsePreserveAspectRatio(symbol.attr("preserveAspectRatio"));

        style.transform = viewBoxTransform(box, viewport, fit).then(style.transform);

        // The children are written in the box's own units, so it is the box and
        // not the size it was fitted into that their percentages are of.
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

    // Its own x, y, width and height are lengths in the viewport it sits in, and
    // are read before the one it establishes replaces that.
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

    // A degenerate transform collapses the document to nothing, and dividing the
    // flatness by it would ask for an unbounded number of segments on the way.
    auto scale = style.transform.getScaleFactor();

    if (scale <= 0.f)
        return;

    auto fillPath =
        style.hasFill
            ? buildGeometry(element, style.viewport, fillFlatness() / scale)
            : GPUWidgets::Path {};

    // Built a second time rather than shared with the fill, at a tolerance ten
    // times tighter. The two masks are different regions anyway, so there is
    // nothing to share but the polyline, and the polyline a fill can afford is
    // not one a stroke can.
    auto strokePath =
        style.hasStroke && style.strokeStyle.width > 0.f
            ? buildGeometry(element, style.viewport, strokeFlatness() / scale)
            : GPUWidgets::Path {};

    // The element's own bounding box, which a clip in bounding-box units is
    // placed against -- the geometry's and not the stroked region's, the format
    // meaning the box the shape was authored as. Resolved once for both, so an
    // element that is filled and stroked is two masks under one clip rather than
    // two clips.
    auto objectBounds =
        !fillPath.isEmpty() ? fillPath.getBounds() : strokePath.getBounds();

    auto clip = resolveClips(style, objectBounds);

    // A clipPath that resolved to a region of nothing: the element is not drawn
    // at all, which is what an empty clip means and is different from having no
    // clip.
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
        // PathShape::setStroke would do this, but it strokes what it is given
        // and this has to stroke in the document's units and transform the
        // region afterwards -- see buildGeometry. The result fills non-zero
        // whatever the element's fill-rule said, because it is a union of
        // overlapping contours and even-odd would read every overlap as a hole.
        //
        // Dashed before stroking, since a dash cuts the centre line and the
        // stroke has replaced it. Free when nothing asked for one: dashPath
        // hands an empty pattern its path straight back.
        auto region = GPUWidgets::strokeToFill(
            GPUWidgets::dashPath(strokePath, style.dash), style.strokeStyle);

        // Against the *centre line's* bounds and not the stroked region's,
        // because that is the bounding box the format means: a gradient in
        // bounding-box units is placed by the geometry, and a stroke growing it
        // by half a pen width would shift the shading with the width.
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

    // SVG's y on a text element is the baseline, which is exactly what
    // Graphics::drawText's pen wants, so it is used as given rather than
    // guessed at from the font size.
    //
    // Only the origin is transformed. A rotated transform rotates where the text
    // sits and not the text, because a glyph is an axis-aligned quad out of an
    // atlas; text on a path is the same missing feature seen from the other end.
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

    // Only the rectangular part of it will ever be applied -- a glyph is drawn
    // by a renderer that samples no mask -- but the bounds of a shaped clip
    // still cut the string, which is the difference between a clipped caption
    // being trimmed and it running out of the region entirely.
    //
    // The box is empty because a run's own is not known here: it is the extent
    // of glyphs the renderer has not measured yet. A clip in bounding-box units
    // is therefore not applied to text at all, rather than applied against a box
    // of nothing, which would erase it.
    run.clip = resolveClips(style, {});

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
    // Only where the region is actually placed against it. In user space the
    // box is not read at all, and keying on it there would give a group's clip
    // one region per child -- which is the whole thing this sharing exists to
    // avoid.
    auto placedAgainstBox = clipUsesBoundingBox(reference, elementsById);

    // A box of nothing to place it against: text, whose extent is the
    // renderer's business, or geometry that came to nothing. Left unclipped
    // rather than clipped to a point.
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

    // Not a clipPath, or a reference to nothing at all: ignored, and the element
    // draws unclipped. A clipPath that *is* one and holds no geometry is the
    // other case entirely, and falls through to an entry whose bounds are empty
    // -- so everything under it is clipped away.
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

    // A rectangle is a scissor rect: exact, free of the atlas, and the only kind
    // of clip that reaches the glyphs. Worth testing for rather than assuming
    // away, because the commonest clip in any document is a viewport and every
    // viewport is one.
    if (auto rectangle = asAxisAlignedRect(path))
    {
        clip.isRectangle = true;
        clip.bounds = *rectangle;

        return clips.size() - 1;
    }

    clip.bounds = path.getBounds();

    // Never the mesh route. A mesh carries its coverage in its own vertices and
    // leaves nothing for another shape to sample, and a clip is only a clip
    // because something else can read it.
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

        // Every clip narrows the rectangle, whether or not its own shape is the
        // one that survives as a mask. That is what makes nesting exact wherever
        // the outer clips are rectangles, and bounded wherever they are not.
        result.rect =
            result.hasRect ? result.rect.intersection(clip.bounds) : clip.bounds;
        result.hasRect = true;

        // And the innermost shaped one takes the mask, there being one to take:
        // a fragment reads a single region, so an outer shape has already given
        // what it can give above.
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

// The document, or one composited group of it -- the same walk either way, since
// a group's content is a list of drawables like any other and the only thing
// that differs is which Graphics it lands in.
void SVGComponent::paintDrawables(UI::Graphics& g, const Vector<Drawable>& drawables)
{
    auto drawShape = [&](const Shape& shape)
    {
        g.setColour(shape.colour);

        // Set per shape rather than kept across them, because each one's
        // gradient is placed against its own geometry. A document with no
        // gradients never touches either call after the first.
        if (shape.gradient.isEmpty())
            g.clearGradient();
        else
            g.setGradient(shape.gradient);

        g.fillPath(shape.mask);
    };

    auto drawText = [&](const TextRun& run)
    {
        // Set per run rather than only when it changes, because a face costs
        // nothing to change: every one the document uses is in the same atlas,
        // so this is an assignment and not a batch break.
        g.setFont(run.font);

        // Resolved here rather than when the run was built, because the offset
        // an anchor needs is the width of the glyphs that are about to be drawn
        // and only the renderer holding them can say what that is.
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
            // One quad of a texture the host filled before the frame's pass
            // opened, faded by the group's own opacity -- which is what makes
            // the overlaps inside it come out as they were drawn.
            g.drawLayer(groups[item.index]->layer);
            return;
        }

        drawShape(*shapes[item.index]);
    };

    for (auto& item: drawables)
    {
        // A group carries no clip of its own: the clip an element inherited is
        // resolved where its geometry is, so every drawable inside the group has
        // it already.
        const auto* clip =
            item.kind == Drawable::Kind::Text    ? &texts[item.index].clip
            : item.kind == Drawable::Kind::Shape ? &shapes[item.index]->clip
            : item.kind == Drawable::Kind::Image ? &images[item.index].clip
                                                 : nullptr;

        // Only where there is one. A clip costs a batch break each way, and a
        // document without them should pay nothing at all -- which also means
        // the run of shapes under one clip stays one draw, since the state does
        // not go up and down between them.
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
