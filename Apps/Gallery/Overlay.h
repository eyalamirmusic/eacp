#pragma once

#include "PanelLabels.h"

namespace eacp::Gallery
{
// A view whose children all fill it, stacked in the order they were added: the
// first at the bottom, so a GPU view added before a transparent 2D one shows
// through it everywhere the second draws nothing.
struct Overlay : Graphics::View
{
    void resized() override
    {
        for (auto* child: getSubviews())
            child->setBounds(getLocalBounds());
    }
};

// A demo's whole app when it is one view with its panels named over it: the
// view, PanelLabels on top of it, and the window holding both.
template <typename ViewType>
struct WithPanelLabels
{
    WithPanelLabels(const Vector<PanelLabel>& labelsToUse,
                    const Graphics::WindowOptions& options)
        : labels(labelsToUse)
        , window(root, options)
    {
        root.addSubview(view);
        root.addSubview(labels);
    }

    Overlay root;
    ViewType view;
    PanelLabels labels;
    Graphics::Window window;
};

// `return Gallery::runWithPanelLabels<MyView>({{"name", "note"}, ...}, options);`
template <typename ViewType>
int runWithPanelLabels(const Vector<PanelLabel>& labels,
                       const Graphics::WindowOptions& options)
{
    return Apps::run<WithPanelLabels<ViewType>>(labels, options);
}
} // namespace eacp::Gallery
