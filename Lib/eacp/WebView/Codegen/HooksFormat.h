#pragma once

#include "../WebView/EventRegistry.h"

#include <Miro/CommandExport/CommandEntry.h>
#include <Miro/TypeTree/TypeTree.h>

namespace eacp::Graphics::Codegen
{

// A TypeScript module with one React hook per event. typeRoots must hold every
// event payload's TypeNode.
std::string formatHooksModule(Span<Miro::TypeTree::TypeNode> typeRoots,
                              Span<const Miro::CommandExport::CommandEntry> commands,
                              Span<const EventEntry> events,
                              std::string_view baseName);

} // namespace eacp::Graphics::Codegen
