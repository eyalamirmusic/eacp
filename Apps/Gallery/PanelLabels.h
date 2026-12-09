#pragma once

#include <eacp/Graphics/Graphics.h>

#include <string>

namespace eacp::Gallery
{
struct PanelLabel
{
    std::string name;
    std::string note;
};

// A transparent strip over a view split into equal columns, one per label: each
// name centred along the top and its note along the bottom, in Menlo, centred
// by an approximate character width. Needs the 2D tier (EACP_HAS_CONTEXT).
struct PanelLabels final : Graphics::View
{
    explicit PanelLabels(Vector<PanelLabel> labelsToUse);

    void paint(Graphics::Context& g) override;

    Vector<PanelLabel> labels;

    Graphics::Font nameFont {
        Graphics::FontOptions().withName("Menlo").withSize(15.f)};
    Graphics::Font noteFont {
        Graphics::FontOptions().withName("Menlo").withSize(11.f)};
};
} // namespace eacp::Gallery
