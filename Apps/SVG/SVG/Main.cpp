#include <eacp/SVG/SVG.h>
#include <eacp/UI/UI.h>

#include <Gallery/Demo.h>
#include <ResEmbed/ResEmbed.h>

namespace SVGDemo
{
using namespace eacp;

namespace
{
struct DocumentView final : UI::ComponentHost
{
    DocumentView()
    {
        setBackgroundColour(Graphics::Color::white());
        loadDocument();
        setRootComponent(document);
    }

    void loadDocument()
    {
        auto file = ResEmbed::get("example.svg", "SVGDemoAssets");

        if (!file)
        {
            LOG("SVG: example.svg is not embedded");
            return;
        }

        auto parsed = SVG::parseXML(file.toStringView());

        if (!parsed.has_value())
        {
            LOG("SVG: example.svg did not parse");
            return;
        }

        document.setDocument(*parsed);
    }

    SVG::SVGComponent document;
};
} // namespace
} // namespace SVGDemo

EACP_DEMO(SVG)
{
    return Graphics::runWindowedApp<DocumentView>(
        {.title = "eacp SVG", .width = 400, .height = 400});
}
