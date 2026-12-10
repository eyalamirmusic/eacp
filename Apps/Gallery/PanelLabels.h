#pragma once

#include <eacp/Graphics/Graphics.h>

#include <string>

namespace eacp::Gallery
{
struct PanelLabel
{
    std::string name;
    std::string note = {};
    std::string secondNote = {};
};

enum class PanelLabelAlignment
{
    Centred,
    Left
};

// A transparent strip over a view split into equal columns, one per label: each
// name along the top and its notes along the bottom (the second note, when there
// is one, below the first), in Menlo. Centred by an approximate character width,
// but never starting left of a small margin so an over-wide line stays readable,
// or left-aligned in each column. Needs the 2D tier (EACP_HAS_CONTEXT).
struct PanelLabels final : Graphics::View
{
    explicit PanelLabels(
        Vector<PanelLabel> labelsToUse,
        PanelLabelAlignment alignmentToUse = PanelLabelAlignment::Centred);

    void paint(Graphics::Context& g) override;

    Vector<PanelLabel> labels;
    PanelLabelAlignment alignment;

    Graphics::Font nameFont {
        Graphics::FontOptions().withName("Menlo").withSize(15.f)};
    Graphics::Font noteFont {
        Graphics::FontOptions().withName("Menlo").withSize(11.f)};
};
} // namespace eacp::Gallery
