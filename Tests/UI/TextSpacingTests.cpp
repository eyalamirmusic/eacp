#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <cmath>
#include <string>
#include <utility>

// Letter spacing and font metrics as the UI tier reports them: Graphics while
// painting, ComponentHost and Component without a paint in hand. Spacing rides
// on the Font, so whichever of the three a component asks, measuring and
// drawing agree.
//
// The measuring tests self-skip when no font resolves, and the pixel test
// without a GPU device as well.

using namespace nano;
using namespace eacp;
using namespace eacp::UI;

namespace
{
constexpr auto sample = "Letters";
constexpr auto sampleGaps = 6.f;

bool isNear(float a, float b, float tolerance = 0.01f)
{
    return std::abs(a - b) <= tolerance;
}

Font uiFont(float spacing = 0.f)
{
    auto font = Font {defaultUIFontFamily(), 18.f};
    font.letterSpacing = spacing;

    return font;
}

bool fontResolves(Recorder& recorder)
{
    return recorder.g.lineHeight() > 0.f;
}

// Draws "HHHH" with its pen at a fixed place, spaced by what the test sets.
struct SpacedCaption final : Component
{
    void paint(UI::Graphics& g) override
    {
        g.setFont({Text::defaultMonospaceFamily(), 24.f});
        g.setLetterSpacing(spacing);
        g.setColour(Color::white());
        g.drawText("HHHH", {16.f, 44.f});
    }

    float spacing = 0.f;
};

// The first and last columns with ink on them, or {-1, -1} for none.
std::pair<int, int> inkColumns(const eacp::Graphics::Image& image)
{
    auto first = -1;
    auto last = -1;

    for (auto x = 0; x < image.width(); ++x)
        for (auto y = 0; y < image.height(); ++y)
            if (image.at(x, y).r > 0.35f && image.at(x, y).a > 0.35f)
            {
                if (first < 0)
                    first = x;

                last = x;
                break;
            }

    return {first, last};
}
} // namespace

// The painter's own letter spacing: measureText and drawText both take it from
// the font in force, so the advance drawn is the width measured.
auto tGraphicsSpacing =
    test("TextSpacing/graphicsMeasuresAndDrawsWithTheSpacing") = []
{
    auto recorder = Recorder {};

    if (!fontResolves(recorder))
        return;

    auto& g = recorder.g;
    g.setFont(uiFont());

    const auto plain = g.measureText(sample);

    g.setLetterSpacing(2.f);

    const auto spaced = g.measureText(sample);

    check(isNear(spaced, plain + 2.f * sampleGaps));
    check(g.getFont().letterSpacing == 2.f);
    check(isNear(g.drawText(sample, {0.f, 20.f}), spaced));

    // And it is state, so a restore puts the unspaced face back.
    {
        auto scope = UI::Graphics::ScopedState {g};
        g.setLetterSpacing(0.f);
        check(isNear(g.measureText(sample), plain));
    }

    check(isNear(g.measureText(sample), spaced));
};

// Descent through the painter is the face's descent, positive, and with ascent
// and leading it makes the line height; unlike lineHeight - ascent, which
// carries the line gap as well.
auto tGraphicsDescent = test("TextSpacing/graphicsDescentIsTheFaceMetric") = []
{
    auto recorder = Recorder {};

    if (!fontResolves(recorder))
        return;

    auto& g = recorder.g;
    g.setFont(uiFont());

    const auto metrics = g.fontMetrics();

    check(g.descent() == metrics.descent);
    check(g.ascent() == metrics.ascent);
    check(metrics.descent > 0.f);
    check(
        isNear(metrics.ascent + metrics.descent + metrics.leading, g.lineHeight()));
    check(g.descent() <= g.lineHeight() - g.ascent() + 0.01f);
};

// The host answers the same questions without a paint, and a component in it
// asks the host.
auto tHostMetrics = test("TextSpacing/hostAndComponentReportTheSameMetrics") = []
{
    auto recorder = Recorder {};

    if (!fontResolves(recorder))
        return;

    auto host = ComponentHost {};
    auto root = Component {};

    check(root.getFontMetrics(uiFont()).lineHeight() == 0.f,
          "no host, so no font to measure against");

    host.setRootComponent(root);

    const auto metrics = host.getFontMetrics(uiFont());

    check(metrics.descent > 0.f);
    check(host.getDescent(uiFont()) == metrics.descent);
    check(host.getAscent(uiFont()) == metrics.ascent);
    check(isNear(metrics.lineHeight(), host.getLineHeight(uiFont())));

    const auto fromComponent = root.getFontMetrics(uiFont());

    check(fromComponent.ascent == metrics.ascent);
    check(fromComponent.descent == metrics.descent);
    check(fromComponent.leading == metrics.leading);

    // Letter spacing reaches the host's measurement through the font alone.
    const auto plain = root.measureText(sample, uiFont());
    const auto spaced = root.measureText(sample, uiFont(1.5f));

    check(isNear(spaced, plain + 1.5f * sampleGaps));
    check(isNear(host.measureText(sample, uiFont(1.5f)), spaced));
};

// The whole path: a component's spaced caption, recorded and drawn, reaches
// exactly as much further right as the measurement says it should.
auto tSpacedInk = test("TextSpacing/drawnInkWidensByTheMeasuredSpacing") = []
{
    if (!hasDevice())
        return;

    auto recorder = Recorder {};

    if (!fontResolves(recorder))
        return;

    auto renderWith = [](float spacing)
    {
        auto host = ComponentHost {};
        auto caption = SpacedCaption {};

        caption.spacing = spacing;
        host.setBackgroundColour({0.f, 0.f, 0.f, 0.f});
        host.setBounds({0.f, 0.f, 256.f, 64.f});
        host.resized();
        host.setRootComponent(caption);
        caption.setBounds({0.f, 0.f, 256.f, 64.f});

        return host.renderToImage(1.f);
    };

    const auto plain = renderWith(0.f);
    const auto spaced = renderWith(5.f);

    if (!plain.isValid() || !spaced.isValid())
        return;

    const auto [plainLeft, plainRight] = inkColumns(plain);
    const auto [spacedLeft, spacedRight] = inkColumns(spaced);

    check(plainLeft >= 0 && spacedLeft >= 0);
    check(spacedLeft == plainLeft, "the first glyph does not move");
    check(std::abs((float) (spacedRight - plainRight) - 15.f) <= 1.f,
          "ink widened by " + std::to_string(spacedRight - plainRight)
              + " pixels, three gaps of 5 points expected");
};
