#pragma once

#include "../Component/Component.h"

#include <string>

namespace eacp::UI
{
// A component mixin for files dragged in from the OS; see the README's
// "Drag and drop". Paths are UTF-8, positions in the component's own space.
class FileDropTarget
{
public:
    virtual ~FileDropTarget() = default;

    virtual bool isInterestedInFileDrop(const Vector<std::string>& files) = 0;

    virtual void fileDragEnter(const Vector<std::string>&, Point) {}
    virtual void fileDragMove(const Vector<std::string>&, Point) {}
    virtual void fileDragExit(const Vector<std::string>&) {}

    // The last call a target gets: a dropped drag is not exited first.
    virtual void filesDropped(const Vector<std::string>& files, Point position) = 0;
};
} // namespace eacp::UI
