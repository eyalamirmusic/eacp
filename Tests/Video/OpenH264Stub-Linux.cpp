#include <codec_api.h>
#include <codec_ver.h>

// Reports a usable version and then creates no codec, as the stub library some
// distributions install under OpenH264's name does.

OpenH264Version WelsGetCodecVersion()
{
    return g_stCodecVersion;
}

int WelsCreateSVCEncoder(ISVCEncoder** encoder)
{
    *encoder = nullptr;
    return 1;
}

void WelsDestroySVCEncoder(ISVCEncoder*) {}

long WelsCreateDecoder(ISVCDecoder** decoder)
{
    *decoder = nullptr;
    return 1;
}

void WelsDestroyDecoder(ISVCDecoder*) {}
