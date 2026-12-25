#include "Font.h"

#include <eacp/Core/Platform/Platform.h>

namespace eacp::Text
{
const char* defaultMonospaceFamily()
{
    if constexpr (Platform::isWindows())
        return "Consolas";
    else if constexpr (Platform::isLinux() || Platform::isWeb())
        return "DejaVu Sans Mono";
    else if constexpr (Platform::isAndroid())
        return "monospace";
    else
        return "Menlo";
}

bool supportsGlyphEngine(GlyphEngine engine)
{
    return engine == GlyphEngine::Platform || !Platform::isAndroid();
}

bool drawsAsCoreGraphics(GlyphEngine engine)
{
    return Platform::isApple()
           || (engine == GlyphEngine::Canvas && supportsGlyphEngine(engine));
}
} // namespace eacp::Text
