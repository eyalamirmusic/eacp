#include "Common.h"

#include <eacp/Video/Encode/OpenH264-Linux.h>

std::string VideoTests::findOpenH264Problem()
{
    auto loaded = Video::loadOpenH264();

    if (!loaded.library)
        return loaded.problem;

    auto* encoder = static_cast<ISVCEncoder*>(nullptr);

    if (loaded.library->createEncoder(&encoder) != 0 || encoder == nullptr)
        return "the OpenH264 found is a stub";

    loaded.library->destroyEncoder(encoder);

    auto* decoder = static_cast<ISVCDecoder*>(nullptr);

    if (loaded.library->createDecoder(&decoder) != 0 || decoder == nullptr)
        return "the OpenH264 found is a stub";

    loaded.library->destroyDecoder(decoder);
    return {};
}
