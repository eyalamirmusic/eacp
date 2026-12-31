#include "H264Encoder-Linux.h"

#include <eacp/Core/Utils/Logging.h>

#include <codec_api.h>

#include <algorithm>
#include <cmath>

namespace eacp::Video
{
namespace
{
constexpr auto smallestSide = 16;
constexpr auto secondsBetweenKeyframes = 2;
constexpr auto defaultFps = 60;

// OpenH264's own range stops at 42 and overshoots the bitrate on noisy pictures.
constexpr auto finestQuantizer = 12;
constexpr auto coarsestQuantizer = 51;

// OpenH264 plans its bitrate for no more frames per second than this.
constexpr auto highestPlannedFps = 60;

void routeErrorsToLog(ISVCEncoder& encoder)
{
    auto level = static_cast<int>(WELS_LOG_ERROR);
    auto callback = WelsTraceCallback {logOpenH264Message};

    encoder.SetOption(ENCODER_OPTION_TRACE_LEVEL, &level);
    encoder.SetOption(ENCODER_OPTION_TRACE_CALLBACK, &callback);
}

int plannedBitrate(int bitrate, int fps)
{
    auto plannedFps = std::min(fps, highestPlannedFps);
    return static_cast<int>(std::int64_t {bitrate} * plannedFps / fps);
}

void describeColour(SSpatialLayerConfig& layer)
{
    layer.bVideoSignalTypePresent = true;
    layer.uiVideoFormat = VF_UNDEF;
    layer.bFullRange = false;
    layer.bColorDescriptionPresent = true;
    layer.uiColorPrimaries = CP_BT709;
    layer.uiTransferCharacteristics = TRC_BT709;
    layer.uiColorMatrix = CM_BT709;
}

SEncParamExt makeParameters(ISVCEncoder& encoder, const VideoSpec& spec)
{
    auto fps = spec.fps > 0 ? spec.fps : defaultFps;
    auto bitrate = plannedBitrate(spec.bitrate, fps);

    auto parameters = SEncParamExt {};
    encoder.GetDefaultParams(&parameters);

    parameters.iUsageType = CAMERA_VIDEO_REAL_TIME;
    parameters.iPicWidth = spec.width;
    parameters.iPicHeight = spec.height;
    parameters.iTargetBitrate = bitrate;
    parameters.iRCMode = RC_BITRATE_MODE;
    parameters.iMinQp = finestQuantizer;
    parameters.iMaxQp = coarsestQuantizer;
    parameters.fMaxFrameRate = static_cast<float>(fps);
    parameters.uiIntraPeriod =
        static_cast<unsigned int>(fps * secondsBetweenKeyframes);
    parameters.eSpsPpsIdStrategy = CONSTANT_ID;
    parameters.iEntropyCodingModeFlag = 1;
    parameters.bEnableFrameSkip = false;

    auto& layer = parameters.sSpatialLayers[0];
    layer.iVideoWidth = spec.width;
    layer.iVideoHeight = spec.height;
    layer.fFrameRate = static_cast<float>(fps);
    layer.iSpatialBitrate = bitrate;
    layer.uiProfileIdc = PRO_HIGH;
    describeColour(layer);

    return parameters;
}

void appendLayer(const SLayerBSInfo& layer, Vector<std::uint8_t>& out)
{
    auto size = 0;

    for (auto nal = 0; nal < layer.iNalCount; ++nal)
        size += layer.pNalLengthInByte[nal];

    out.addFrom(Span<const std::uint8_t> {layer.pBsBuf, size});
}

H264EncoderHandle createEncoder(const OpenH264Library& library)
{
    auto* created = static_cast<ISVCEncoder*>(nullptr);

    if (library.createEncoder(&created) != 0 || created == nullptr)
        return {};

    return {created, H264EncoderDestroyer {library.destroyEncoder}};
}
} // namespace

void H264EncoderDestroyer::operator()(ISVCEncoder* encoder) const
{
    encoder->Uninitialize();
    destroyEncoder(encoder);
}

bool H264Encoder::isAvailable()
{
    auto loaded = loadOpenH264();
    return loaded.library && createEncoder(*loaded.library) != nullptr;
}

bool H264Encoder::begin(const VideoSpec& spec)
{
    encoder.reset();
    library.reset();

    auto evenSpec = spec;
    evenSpec.width &= ~1;
    evenSpec.height &= ~1;

    if (evenSpec.width < smallestSide || evenSpec.height < smallestSide
        || spec.bitrate <= 0)
    {
        LOGF("Video: OpenH264 cannot encode {}x{} at {} bits per second",
             spec.width,
             spec.height,
             spec.bitrate);
        return false;
    }

    auto loaded = loadOpenH264();

    if (!loaded.library)
    {
        LOG("Video: no H.264 encoder: ", loaded.problem);
        return false;
    }

    library = std::move(loaded.library);

    encoder = createEncoder(*library);

    if (!encoder)
    {
        fail("the library found creates no encoder, as a stub build of it does");
        return false;
    }

    routeErrorsToLog(*encoder);

    auto parameters = makeParameters(*encoder, evenSpec);

    if (encoder->InitializeExt(&parameters) != cmResultSuccess)
    {
        fail(Strings::format("it refused {}x{} at {} bits per second",
                             evenSpec.width,
                             evenSpec.height,
                             spec.bitrate));
        return false;
    }

    converted = I420Frame {evenSpec.width, evenSpec.height};
    return true;
}

std::optional<EncodedPicture>
    H264Encoder::encode(const std::uint8_t* bgra, int bytesPerRow, double seconds)
{
    if (!isRunning())
        return {};

    convertBgraToI420(bgra, bytesPerRow, converted);
    return encode(converted, seconds);
}

std::optional<EncodedPicture> H264Encoder::encode(const I420Frame& picture,
                                                  double seconds)
{
    if (!isRunning())
        return {};

    if (picture.width != width() || picture.height != height())
        return fail(Strings::format("a {}x{} picture does not fit a {}x{} video",
                                    picture.width,
                                    picture.height,
                                    width(),
                                    height()));

    auto source = SSourcePicture {};
    source.iColorFormat = videoFormatI420;
    source.iPicWidth = picture.width;
    source.iPicHeight = picture.height;
    source.iStride[0] = picture.width;
    source.iStride[1] = picture.chromaWidth();
    source.iStride[2] = picture.chromaWidth();
    source.pData[0] = const_cast<std::uint8_t*>(picture.luma.data());
    source.pData[1] = const_cast<std::uint8_t*>(picture.cb.data());
    source.pData[2] = const_cast<std::uint8_t*>(picture.cr.data());
    source.uiTimeStamp = std::llround(seconds * 1000.0);

    auto info = SFrameBSInfo {};
    auto result = encoder->EncodeFrame(&source, &info);

    if (result != cmResultSuccess)
        return fail(Strings::format("encoding failed with error {}", result));

    accessUnit.clear();

    for (auto layer = 0; layer < info.iLayerNum; ++layer)
        appendLayer(info.sLayerInfo[layer], accessUnit);

    if (info.eFrameType == videoFrameTypeSkip || accessUnit.empty())
        return fail(Strings::format("it skipped the picture at {} s", seconds));

    return EncodedPicture {.accessUnit = accessUnit,
                           .keyframe = info.eFrameType == videoFrameTypeIDR};
}

void H264Encoder::requestKeyframe()
{
    if (isRunning())
        encoder->ForceIntraFrame(true);
}

std::optional<EncodedPicture> H264Encoder::fail(const std::string& reason)
{
    LOG("Video: OpenH264: ", reason);
    encoder.reset();
    library.reset();
    return {};
}
} // namespace eacp::Video
