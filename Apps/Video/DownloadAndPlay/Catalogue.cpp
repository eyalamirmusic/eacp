#include "Catalogue.h"

#include <ResEmbed/ResEmbed.h>

namespace DownloadAndPlayDemo
{
namespace
{
Catalogue loadCatalogue()
{
    // Embedded at build time by res_embed_add, so the app carries its own data
    // and there is no file to ship alongside the binary or find at runtime.
    if (auto resource = ResEmbed::get("Clips.json", "DownloadAndPlayClips"))
        return Miro::createFromJSONString<Catalogue>(resource.toStringView());

    eacp::logMessage("Clips.json resource missing — the catalogue is empty.");
    return {};
}
} // namespace

const Catalogue& catalogue()
{
    static const Catalogue loaded = loadCatalogue();
    return loaded;
}
} // namespace DownloadAndPlayDemo
