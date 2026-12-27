#pragma once

#include "CallbackEngine.h"

#include <eacp/UI/UI.h>

namespace ComputeBackendsDemo
{
// The last blocks as bars on a log scale, coloured by backend, whatever
// sessions they belong to.
class HistoryGraph final : public UI::Component
{
public:
    void add(const BlockRecord& record);

    void paint(UI::Graphics& g) override;

private:
    struct Block
    {
        BlockRecord record;
        bool hasMissedDeadline = false;
        bool hasMissedBlock = false;
    };

    void paintLegend(UI::Graphics& g, UI::Rect area, int shownBlocks) const;
    void paintScale(UI::Graphics& g, const UI::Rect& plot) const;
    void paintBlock(UI::Graphics& g,
                    const Block& block,
                    const UI::Rect& plot,
                    float x) const;

    Vector<Block> blocks;
};
} // namespace ComputeBackendsDemo
