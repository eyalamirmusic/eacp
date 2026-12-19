#include "HooksFormat.h"

#include "../WebView/EventRegistry.h"

#include <Miro/Codegen.h>

namespace
{

using Miro::TypeExport::Context;
using Miro::TypeExport::Format;
using Miro::TypeExport::registerFormat;

EA::Span<const eacp::Graphics::EventEntry>
    eventsFor(const Miro::TypeExport::Context& ctx)
{
    if (!ctx.events.empty())
        return ctx.events;

    return eacp::Graphics::Detail::eventRegistry();
}

[[maybe_unused]] const auto hooksFormat = registerFormat(Format {
    "hooks",
    ".hooks.ts",
    [](const Context& ctx)
    {
        return eacp::Graphics::Codegen::formatHooksModule(
            ctx.typeRoots, ctx.commands, eventsFor(ctx), ctx.baseName);
    },
});

} // namespace
