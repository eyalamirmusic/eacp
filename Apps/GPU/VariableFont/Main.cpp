#include <eacp/Graphics/Graphics.h>
#include <eacp/Sprites/Sprites.h>
#include <eacp/Text/Text.h>

#include <Gallery/Demo.h>
#include <ResEmbed/ResEmbed.h>

#include <algorithm>
#include <optional>
#include <string>

// A variable font, and what one is to the text tier.
//
// A family is normally cut into faces: a file per weight, and a request for
// 600 is answered by picking the file nearest it. A family has a handful of
// them, so nine weights come out as a handful of thicknesses with repeats
// between — which is the right column here. A variable font is one file with
// an axis instead: Inter's `wght` runs from 100 to 900 continuously, and a
// weight is a value set on the face rather than a sibling file to look for.
// That is the left column: nine rows, one file, no two the same.
//
// None of that reaches a caller. The whole of it is
// Text::registerMemoryFont(bytes, size) — which copies the bytes and hands
// back the family the platform filed the face under, not necessarily the name
// the file was known by — and then Text::Font::weight on every request. The
// rasterizer asks the face's own axes only for what matching a face could not
// supply, and the atlas keys on the variant, so two weights of one file are
// two cache entries and not one.
//
// The left and right arrows (or - and =) move the live row's weight. In steps
// of a hundred, because Font::variant() rounds a weight to the nearest of
// CSS's nine — Font.h's weightClass — and the atlas keys on that: 610 and 650
// are one entry and one thickness, so a hundred is the smallest step the tier
// draws differently.
//
// Inter's other axis, `opsz`, is set for the caller and never asked about:
// the rasterizer pins it to the point size, so a specimen set at 22 points is
// Inter's 22-point design on any display, rather than its display design on a
// Retina panel and its text design off one.
//
// The font is embedded — Inter, subset to printable ASCII, SIL Open Font
// License 1.1, see OFL.txt beside this file — so nothing is installed and
// nothing is read from disk.

namespace VariableFontDemo
{
using namespace eacp;

namespace
{
constexpr auto background = Graphics::Color {0.09f, 0.10f, 0.13f};
constexpr auto rowFill = Graphics::Color {1.f, 1.f, 1.f, 0.035f};
constexpr auto liveRowFill = Graphics::Color {0.35f, 0.55f, 0.95f, 0.16f};
constexpr auto heading = Graphics::Color {0.55f, 0.70f, 0.95f};
constexpr auto note = Graphics::Color::gray(0.62f);
constexpr auto ink = Graphics::Color::gray(0.88f);
constexpr auto failure = Graphics::Color {0.95f, 0.55f, 0.45f};

constexpr auto specimen = "Hamburgefonstiv 0123456789";
constexpr auto specimenPointSize = 22.f;
constexpr auto notePointSize = 13.f;

constexpr auto margin = 28.f;
constexpr auto labelColumnWidth = 54.f;
constexpr auto columnGap = 40.f;

// The nine CSS weights, which are also the nine the atlas can tell apart.
constexpr int weights[] = {100, 200, 300, 400, 500, 600, 700, 800, 900};
constexpr auto weightStep = 100;

// A family cut into faces, so the two mechanisms sit side by side. No name
// ships on both systems.
constexpr const char* staticFamily()
{
#if defined(_WIN32)
    return "Segoe UI";
#else
    return "Helvetica Neue";
#endif
}

// The embedded face, registered with the platform on the first ask and kept:
// registering is process-wide and the same bytes twice are one face.
const std::optional<Text::RegisteredFont>& embeddedFont()
{
    static const auto registered = []() -> std::optional<Text::RegisteredFont>
    {
        const auto file =
            ResEmbed::get("InterVariable-Subset.ttf", "VariableFontAssets");

        if (!file)
            return std::nullopt;

        // registerMemoryFont counts in an int, and an embedded font file is
        // tens of kilobytes, so the narrowing is named here rather than left
        // for the compiler to point out.
        return Text::registerMemoryFont(file.asRaw(), (int) file.size());
    }();

    return registered;
}

Text::Font specimenFont(const std::string& family, int weight)
{
    auto font = Text::Font {family, specimenPointSize};
    font.weight = weight;
    return font;
}

struct VariableFontView final : GPU::GPUView
{
    VariableFontView()
    {
        setSampleCount(1);
        setHandlesMouseEvents(true);

        if (const auto& registered = embeddedFont())
            notes = {{"registerMemoryFont: family \"" + registered->family
                          + "\", PostScript \"" + registered->postScriptName + "\"",
                      note},
                     {"One embedded file, nine weights: Font::weight is the whole "
                      "of the caller's side.",
                      note}};
        else
            notes = {{"registerMemoryFont refused the embedded bytes - no variable "
                      "face to show.",
                      failure},
                     {"The right-hand column is the platform's own family, which "
                      "needs no registering.",
                      note}};
    }

    void resized() override { repaint(); }
    void backingScaleChanged() override { repaint(); }

    void keyDown(const Graphics::KeyEvent& event) override
    {
        const auto code = event.keyCode;

        if (code == Graphics::KeyCode::RightArrow
            || code == Graphics::KeyCode::Equals)
            setLiveWeight(liveWeight + weightStep);
        else if (code == Graphics::KeyCode::LeftArrow
                 || code == Graphics::KeyCode::Minus)
            setLiveWeight(liveWeight - weightStep);
        else
            passKeyOn();
    }

    void setLiveWeight(int weight)
    {
        liveWeight = std::clamp(weight, weights[0], weights[std::size(weights) - 1]);
        repaint();
    }

    // The specimen is not the same width at every weight or in either family,
    // so the second column starts past the widest any row will be.
    void measureColumns()
    {
        auto widest = widestSpecimen(staticFamily());

        if (const auto& registered = embeddedFont())
            widest = std::max(widest, widestSpecimen(registered->family));

        staticColumn = specimenColumn + widest + columnGap;
    }

    float widestSpecimen(const std::string& family)
    {
        auto widest = 0.f;

        for (const auto weight: weights)
            widest = std::max(widest,
                              text.measure(specimen, specimenFont(family, weight)));

        return widest;
    }

    void drawRow(int weight, float top, float rowHeight, bool live)
    {
        const auto staticFont = specimenFont(staticFamily(), weight);
        const auto metrics = text.metrics(staticFont);
        const auto baseline =
            top + (rowHeight - metrics.lineHeight()) * 0.5f + metrics.ascent;

        sprites->fillRect({0.f, top, sprites->getLogicalSize().x, rowHeight},
                          live ? liveRowFill : rowFill);

        const auto label = Strings::toString(weight);
        const auto labelRight = margin + labelColumnWidth - columnGap * 0.4f;

        text.draw(label,
                  {labelRight - text.measure(label), baseline},
                  live ? heading : note);

        if (const auto& registered = embeddedFont())
            text.draw(specimen,
                      {specimenColumn, baseline},
                      ink,
                      specimenFont(registered->family, weight));

        text.draw(specimen, {staticColumn, baseline}, ink, staticFont);
    }

    void layOutFrame()
    {
        const auto noteHeight = text.lineHeight() * 1.5f;
        const auto noteAscent = text.ascent();
        const auto rowHeight =
            text.lineHeight(Text::Font {staticFamily(), specimenPointSize}) * 1.4f;

        auto y = margin;

        for (const auto& line: notes)
        {
            text.draw(line.text, {margin, y + noteAscent}, line.color);
            y += noteHeight;
        }

        y += noteHeight * 0.5f;

        const auto& registered = embeddedFont();
        const auto variableHeading =
            registered ? registered->family + " - one file, wght 100 to 900"
                       : std::string {"(not registered)"};

        text.draw(variableHeading, {specimenColumn, y + noteAscent}, heading);
        text.draw(std::string {staticFamily()} + " - the faces the family has",
                  {staticColumn, y + noteAscent},
                  heading);

        y += noteHeight;

        for (const auto weight: weights)
        {
            drawRow(weight, y, rowHeight, false);
            y += rowHeight;
        }

        y += noteHeight * 0.5f;

        text.draw("Live row - left and right arrows, or - and =, move it by 100",
                  {specimenColumn, y + noteAscent},
                  heading);

        y += noteHeight;

        drawRow(liveWeight, y, rowHeight, true);
    }

    void render(GPU::Frame& frame) override
    {
        const auto size = frame.logicalSize();
        auto pass = frame.beginPass({background});

        if (size.x <= 0.f || size.y <= 0.f)
            return;

        if (sprites)
            sprites->setLogicalSize(size);
        else
            sprites.emplace(size, sampleCount());

        text.setViewport(size, frame.backingScale());
        measureColumns();

        sprites->begin(pass);
        text.begin();

        layOutFrame();

        // The stripes are queued rather than drawn, and the pass would not
        // collect them until it ends - by which time the text would already be
        // under them.
        sprites->flush();
        text.flush(pass);
    }

    struct Note
    {
        std::string text;
        Graphics::Color color;
    };

    std::optional<Sprites::SpriteRenderer> sprites;
    Text::TextRenderer text {notePointSize};

    static constexpr float specimenColumn = margin + labelColumnWidth;
    float staticColumn = 0.f;

    Vector<Note> notes;
    int liveWeight = 400;
};

Graphics::WindowOptions windowOptions()
{
    auto options = Graphics::WindowOptions {};

    options.width = 880;
    options.height = 545;
    options.minWidth = 480;
    options.minHeight = 320;
    options.title = "Variable Font";
    options.backgroundColor = background;

    return options;
}

} // namespace
} // namespace VariableFontDemo

EACP_DEMO(VariableFont)
{
    return Graphics::runWindowedApp<VariableFontView>(windowOptions());
}
