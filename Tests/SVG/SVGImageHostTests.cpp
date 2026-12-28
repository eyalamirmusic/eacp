#include "Common.h"

#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/Device/Device.h>
#include <eacp/SVG/SVGImageHost.h>

#include <eacp/TestSupport/Pixels.h>

#include <functional>
#include <string>

using namespace nano;
using namespace eacp::Testing;
using namespace eacp;

namespace SVGImageHostTests
{
namespace
{
struct Picture
{
    std::string name;
    std::string markup;
    int width = 0;
    int height = 0;

    Graphics::Image expected;
};

std::string svg(int width, int height, const std::string& body)
{
    return Strings::concat(R"(<svg xmlns="http://www.w3.org/2000/svg" width=")",
                           width,
                           R"(" height=")",
                           height,
                           R"(">)",
                           body,
                           "</svg>");
}

const auto icon = svg(
    16,
    16,
    R"(<path fill="#24292f" d="M8 0c4.42 0 8 3.58 8 8a8 8 0 0 1-5.5 7.6)"
    R"(c-.4.1-.5-.2-.5-.4v-2.2c0-.7-.3-1.3-.6-1.6A8 8 0 0 1 8 0z"/>)"
    R"(<circle cx="5.3" cy="6.1" r="2.4" fill="none" stroke="#1a7f37"/>)");

const auto gradients = svg(
    100,
    100,
    R"(<defs><linearGradient id="a"><stop offset="0" stop-color="red"/>)"
    R"(<stop offset="1" stop-color="blue"/></linearGradient>)"
    R"(<radialGradient id="b"><stop offset="0.2" stop-color="lime"/>)"
    R"(<stop offset="1" stop-color="black" stop-opacity="0.3"/>)"
    R"(</radialGradient></defs>)"
    R"svg(<rect width="100" height="55" fill="url(#a)"/>)svg"
    R"svg(<circle cx="50" cy="60" r="35" fill="url(#b)"/>)svg");

const auto otherGradient = svg(
    40,
    40,
    R"(<defs><linearGradient id="a"><stop offset="0" stop-color="yellow"/>)"
    R"(<stop offset="1" stop-color="purple"/></linearGradient></defs>)"
    R"svg(<circle cx="20" cy="20" r="17" fill="url(#a)"/>)svg");

const auto clipped = svg(
    60,
    60,
    R"svg(<defs><clipPath id="c"><circle cx="30" cy="30" r="22"/></clipPath>)svg"
    R"svg(</defs><g clip-path="url(#c)"><rect width="60" height="60" )svg"
    R"svg(fill="teal"/><path d="M0 0L60 60L0 60z" fill="orange"/></g>)svg");

const auto words = svg(
    120,
    40,
    R"(<text x="4" y="26" font-size="20" fill="navy">Reused</text>)"
    R"(<text x="116" y="36" font-size="9" text-anchor="end">host 012</text>)");

const auto otherWords = svg(
    90,
    30,
    R"(<text x="3" y="22" font-size="17" font-weight="bold">Reuse?</text>)");

const auto fadedGroup = svg(
    50,
    50,
    R"(<g opacity="0.4"><circle cx="18" cy="25" r="15" fill="red"/>)"
    R"(<circle cx="32" cy="25" r="15" fill="blue"/></g>)");

const auto embeddedImage = svg(
    40,
    40,
    R"(<image width="40" height="40" href="data:image/png;base64,)"
    "iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAIAAAD91JpzAAAAEklEQVR42mP4z8DAAMIM/4EA"
    R"(AB/uBfvxq7p3AAAAAElFTkSuQmCC"/>)");

std::string manyCircles(int columns)
{
    auto body = std::string {};

    for (auto row = 0; row < columns; ++row)
        for (auto column = 0; column < columns; ++column)
            body += Strings::concat(R"(<circle cx=")",
                                    column * 10 + 5,
                                    R"(" cy=")",
                                    row * 10 + 5,
                                    R"(" r=")",
                                    (float) (30 + row * columns + column) * 0.07f,
                                    R"(" fill="#3b82f6" fill-opacity="0.5"/>)");

    return svg(columns * 10, columns * 10, body);
}

Graphics::Image renderInAHostOfItsOwn(const Picture& picture)
{
    auto document = SVG::SVGComponent {};
    auto host = UI::ComponentHost {};

    host.setBackgroundColour({0.f, 0.f, 0.f, 0.f});
    host.setBounds({0.f, 0.f, (float) picture.width, (float) picture.height});
    host.resized();
    host.setRootComponent(document);
    document.setDocument(documentFrom(picture.markup));

    return host.renderToImage(1.f);
}

Graphics::Image render(const Picture& picture)
{
    return SVG::renderToImage(
        std::string_view {picture.markup}, picture.width, picture.height);
}

Vector<Picture> makePictures()
{
    auto pictures = Vector<Picture> {{"icon", icon, 32, 32},
                                     {"wide icon", icon, 61, 17},
                                     {"gradients", gradients, 200, 180},
                                     {"other gradient", otherGradient, 24, 24},
                                     {"clipped", clipped, 60, 60},
                                     {"large clipped", clipped, 231, 231},
                                     {"words", words, 120, 40},
                                     {"other words", otherWords, 180, 60},
                                     {"faded group", fadedGroup, 50, 50},
                                     {"embedded image", embeddedImage, 40, 40},
                                     {"many circles", manyCircles(12), 240, 240},
                                     {"in its own host", gradients, 300, 300}};

    for (auto& picture: pictures)
        picture.expected = renderInAHostOfItsOwn(picture);

    return pictures;
}

struct PaintedWith final : UI::Component
{
    void paint(UI::Graphics& g) override
    {
        g.setColour(UI::Color {1.f, 0.f, 0.f, 1.f});
        g.fillRect(getLocalBounds());
        whilePainting();
    }

    std::function<void()> whilePainting = [] {};
};

Graphics::Image renderWhile(UI::ComponentHost& host, std::function<void()> body)
{
    auto root = PaintedWith {};
    root.whilePainting = std::move(body);
    host.setRootComponent(root);
    return host.renderToImage(1.f);
}
} // namespace

auto tEveryOrder =
    test("SVGImageHost/everyPictureAfterEveryOtherMatchesAHostOfItsOwn") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    const auto pictures = makePictures();

    for (const auto& before: pictures)
    {
        for (const auto& picture: pictures)
        {
            render(before);
            const auto message =
                Strings::concat(picture.name, " after ", before.name);
            check(render(picture) == picture.expected, message);
        }
    }
};

auto tKeepsOneHost = test("SVGImageHost/isKeptFromOnePictureToTheNext") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    SVG::Detail::releaseKeptImageHost();
    render({"icon", icon, 32, 32});

    auto* kept = SVG::Detail::findKeptImageHost();
    check(kept != nullptr);

    if (kept == nullptr)
        return;

    constexpr auto mark = 7;
    kept->setAnimationMaxFps(mark);

    for (const auto& picture: makePictures())
        render(picture);

    kept = SVG::Detail::findKeptImageHost();
    check(kept != nullptr && kept->getAnimationMaxFps() == mark,
          "the host that drew the first picture drew the last");

    SVG::Detail::releaseKeptImageHost();
};

auto tHoldsNothing = test("SVGImageHost/holdsNothingOfThePictureItDrew") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    SVG::Detail::releaseKeptImageHost();
    render({"icon", icon, 32, 32});

    auto* kept = SVG::Detail::findKeptImageHost();
    check(kept != nullptr);

    if (kept == nullptr)
        return;

    const auto emptyAtlasSize = kept->getAtlasSize();

    for (const auto& picture: makePictures())
    {
        render(picture);
        kept = SVG::Detail::findKeptImageHost();

        check(kept != nullptr, picture.name);

        if (kept == nullptr)
            return;

        check(kept->getRootComponent() == nullptr, picture.name);
        check(kept->getAtlasSize() == emptyAtlasSize, picture.name);
        check(kept->getCachedImageCount() == 0, picture.name);
        check(!kept->isAnimating() && !kept->isContinuous(), picture.name);
    }
};

auto tDropsAHostWithLargeBuffers =
    test("SVGImageHost/isNotKeptAfterAPictureOfVeryManyShapes") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    const auto crowded = Picture {"crowded", manyCircles(40), 200, 200};

    render({"icon", icon, 32, 32});
    check(render(crowded) == renderInAHostOfItsOwn(crowded));
    check(SVG::Detail::findKeptImageHost() == nullptr);
};

auto tInsideAnother = test("SVGImageHost/aPictureDrawnInsideAnotherMatches") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    const auto pictures = makePictures();
    auto outer = Graphics::Image {};
    auto inner = Vector<Graphics::Image> {};

    {
        auto lease = SVG::Detail::ImageHostLease {30, 30};
        check(SVG::Detail::findKeptImageHost() == nullptr);

        outer = renderWhile(lease.getHost(),
                            [&]
                            {
                                for (const auto& picture: pictures)
                                    inner.add(render(picture));
                            });
        lease.keepHost();
    }

    check(isRed(outer.at(15, 15)) && isOpaque(outer.at(15, 15)));
    check(inner.size() == pictures.size());

    for (auto index = 0; index < inner.size(); ++index)
        check(inner[index] == pictures[index].expected, pictures[index].name);

    check(SVG::Detail::findKeptImageHost() != nullptr);
    check(render(pictures[0]) == pictures[0].expected, "and once both are done");
};

auto tInsideAComponent =
    test("SVGImageHost/aPictureDrawnWhileAComponentPaintsMatches") = []
{
    if (!GPU::Device::shared().isValid())
        return;

    const auto picture = makePictures()[0];
    render(picture);

    auto host = UI::ComponentHost {};
    host.setBounds({0.f, 0.f, 20.f, 20.f});
    host.resized();

    auto inner = Graphics::Image {};
    auto outer = renderWhile(host, [&] { inner = render(picture); });

    check(inner == picture.expected);
    check(isRed(outer.at(10, 10)));
};
} // namespace SVGImageHostTests
