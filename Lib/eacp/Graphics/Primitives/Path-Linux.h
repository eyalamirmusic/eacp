#pragma once

#include "Path.h"

namespace eacp::Graphics
{

struct PathCommand
{
    enum class Verb
    {
        move,
        line,
        quad,
        cubic,
        close
    };

    int pointCount() const;

    Verb verb = Verb::move;

    // Control points first, the on-curve endpoint last.
    Point points[3] {};
};

// What Path::getHandle() points at on Linux.
struct PathGeometry
{
    Vector<PathCommand> commands;
};

const PathGeometry& getPathGeometry(const Path& path);

} // namespace eacp::Graphics
