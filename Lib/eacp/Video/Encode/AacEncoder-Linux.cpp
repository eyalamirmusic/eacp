#include "AacEncoder-Linux.h"

#include <eacp/Core/Utils/Logging.h>

#include <cmnMemory.h>
#include <voAAC.h>

#include <algorithm>
#include <cmath>

namespace eacp::Video
{
namespace
{
constexpr auto lowestAacBitratePerChannel = 4'000;
constexpr auto highestAacBitratePerChannel = 160'000;
constexpr auto largestAacFrameBytesPerChannel = 6144 / 8;

const VO_AUDIO_CODECAPI& aacCodecApi()
{
    static const auto api = []
    {
        auto functions = VO_AUDIO_CODECAPI {};
        voGetAACEncAPI(&functions);
        return functions;
    }();

    return api;
}

// The codec keeps the pointer until it is closed.
VO_MEM_OPERATOR& aacCodecMemory()
{
    static auto memory = VO_MEM_OPERATOR {.Alloc = cmnMemAlloc,
                                          .Free = cmnMemFree,
                                          .Set = cmnMemSet,
                                          .Copy = cmnMemCopy,
                                          .Check = cmnMemCheck,
                                          .Compare = cmnMemCompare,
                                          .Move = cmnMemMove};
    return memory;
}

bool isEncodableAac(const AudioSpec& spec)
{
    return (spec.sampleRate == 44100 || spec.sampleRate == 48000)
           && (spec.numChannels == 1 || spec.numChannels == 2);
}

int aacBitrateFor(const AudioSpec& spec)
{
    return std::clamp(audioBitrateFor(spec),
                      lowestAacBitratePerChannel * spec.numChannels,
                      highestAacBitratePerChannel * spec.numChannels);
}

std::int16_t toPcm16(float sample)
{
    if (std::isnan(sample))
        return 0;

    auto clamped = std::clamp(sample, -1.f, 1.f);
    return static_cast<std::int16_t>(std::lround(clamped * 32767.f));
}
} // namespace

void AacCodecCloser::operator()(void* codec) const
{
    aacCodecApi().Uninit(codec);
}

bool AacEncoder::begin(const AudioSpec& specToUse)
{
    codec.reset();
    spec = specToUse;

    if (!isEncodableAac(spec))
    {
        LOGF("Video: AAC cannot encode {} channels at {} Hz",
             spec.numChannels,
             spec.sampleRate);
        return false;
    }

    auto memory = VO_CODEC_INIT_USERDATA {};
    memory.memflag = VO_IMF_USERMEMOPERATOR;
    memory.memData = &aacCodecMemory();

    auto created = VO_HANDLE {};

    if (aacCodecApi().Init(&created, VO_AUDIO_CodingAAC, &memory) != VO_ERR_NONE)
    {
        LOG("Video: the AAC encoder did not start");
        return false;
    }

    codec.reset(created);

    auto parameters = AACENC_PARAM {};
    parameters.sampleRate = spec.sampleRate;
    parameters.bitRate = aacBitrateFor(spec);
    parameters.nChannels = static_cast<short>(spec.numChannels);
    parameters.adtsUsed = VOAAC_RAWDATA;

    if (aacCodecApi().SetParam(codec.get(), VO_PID_AAC_ENCPARAM, &parameters)
        != VO_ERR_NONE)
    {
        LOGF("Video: the AAC encoder refused {} bits per second",
             parameters.bitRate);
        codec.reset();
        return false;
    }

    pending.clear();
    pending.resize(aacFrameLength * spec.numChannels, 0);
    output.resize(largestAacFrameBytesPerChannel * spec.numChannels);
    numPendingFrames = 0;
    numInputFrames = 0;
    nextFrameTime = 0;
    return true;
}

bool AacEncoder::encode(const AudioBuffer& source, const AacFrameCallback& onFrame)
{
    if (!isRunning())
        return false;

    if (!source.isValid())
        return true;

    auto consumed = 0;

    while (consumed < source.numFrames)
    {
        auto count =
            std::min(source.numFrames - consumed, aacFrameLength - numPendingFrames);
        buffer(source, consumed, count);
        consumed += count;

        if (numPendingFrames == aacFrameLength
            && !encodePending(aacFrameLength, onFrame))
            return false;
    }

    return true;
}

bool AacEncoder::finish(const AacFrameCallback& onFrame)
{
    if (!isRunning())
        return false;

    auto end = numInputFrames > 0 ? numInputFrames + aacPrimingFrames : 0;

    while (nextFrameTime < end)
    {
        std::fill(pending.begin() + numPendingFrames * spec.numChannels,
                  pending.end(),
                  std::int16_t {0});

        auto duration = std::min(end - nextFrameTime, std::int64_t {aacFrameLength});

        if (!encodePending(static_cast<std::uint32_t>(duration), onFrame))
            return false;
    }

    codec.reset();
    return true;
}

Vector<std::uint8_t> AacEncoder::audioSpecificConfig() const
{
    constexpr auto lowComplexity = 2;

    auto rateIndex = spec.sampleRate == 48000 ? 3 : 4;
    auto bits = lowComplexity << 11 | rateIndex << 7 | spec.numChannels << 3;

    return {static_cast<std::uint8_t>(bits >> 8), static_cast<std::uint8_t>(bits)};
}

void AacEncoder::buffer(const AudioBuffer& source, int firstFrame, int numFrames)
{
    auto numChannels = spec.numChannels;

    for (auto channel = 0; channel < numChannels; ++channel)
    {
        auto samples = source.channel(std::min(channel, source.numChannels - 1));
        auto* destination =
            pending.data() + numPendingFrames * numChannels + channel;

        for (auto frame = 0; frame < numFrames; ++frame)
            destination[frame * numChannels] = toPcm16(samples[firstFrame + frame]);
    }

    numPendingFrames += numFrames;
    numInputFrames += numFrames;
}

bool AacEncoder::encodePending(std::uint32_t duration,
                               const AacFrameCallback& onFrame)
{
    auto input = VO_CODECBUFFER {};
    input.Buffer = reinterpret_cast<VO_PBYTE>(pending.data());
    input.Length = static_cast<VO_U32>(pending.size()) * sizeof(std::int16_t);

    auto encoded = VO_CODECBUFFER {};
    encoded.Buffer = output.data();
    encoded.Length = static_cast<VO_U32>(output.size());

    auto info = VO_AUDIO_OUTPUTINFO {};
    auto& api = aacCodecApi();

    if (api.SetInputData(codec.get(), &input) != VO_ERR_NONE
        || api.GetOutputData(codec.get(), &encoded, &info) != VO_ERR_NONE)
    {
        LOG("Video: the AAC encoder failed");
        codec.reset();
        return false;
    }

    auto frame =
        EncodedAacFrame {.bytes = {output.data(), static_cast<int>(encoded.Length)},
                         .presentationTime = nextFrameTime,
                         .duration = duration};

    numPendingFrames = 0;
    nextFrameTime += aacFrameLength;
    onFrame(frame);
    return true;
}
} // namespace eacp::Video
