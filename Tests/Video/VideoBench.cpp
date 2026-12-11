#include <eacp/Core/App/Args.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Video/Decode/Decoder.h>

#include <algorithm>
#include <chrono>

// What PlayingHeavyContent cannot measure. That sample runs a real playback
// clock, so every rate it reports is pinned to the clip's frame rate by
// FrameStream's backpressure and every number is an answer to "does it keep
// up", never "by how much". This drives the Decoder directly: no queue, no
// clock, no renderer.
//
// Also times opening and seeking, which playback only ever pays once and so
// never shows.

using namespace eacp;

namespace
{
using Clock = std::chrono::steady_clock;

double millisSince(Clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// Everything open() does: parsing the container, creating a D3D11 device,
// instantiating the decoder and negotiating media types. Run twice, because the
// first one in a process also pays to load the graphics driver, and an app that
// opens clip after clip only pays that once.
OwningPointer<Video::Decoder> benchDecoderOpen(const FilePath& path,
                                               const char* label)
{
    auto start = Clock::now();

    auto decoder = Video::makeDecoder();
    auto opened = decoder->open(path);
    auto elapsed = millisSince(start);

    if (!opened)
    {
        Console::print(Strings::format(
            "  Decoder::open {:<5} FAILED ({:.1f} ms)", label, elapsed));
        return nullptr;
    }

    auto info = decoder->info();
    Console::print(Strings::format(
        "  Decoder::open {:<5} {:8.1f} ms   {}x{}  {:.0f} fps  {:.1f} s",
        label,
        elapsed,
        info.width,
        info.height,
        info.frameRate,
        info.duration));

    return decoder;
}

// Frames as fast as the decoder will produce them. This is the ceiling the
// playback benchmark hides.
void benchThroughput(Video::Decoder& decoder, int frames)
{
    auto frame = Video::VideoFrame {};
    auto decoded = 0;

    auto start = Clock::now();

    while (decoded < frames && decoder.nextFrame(frame))
        ++decoded;

    auto elapsed = millisSince(start);

    if (decoded == 0 || elapsed <= 0.0)
    {
        Console::print("  decode             no frames");
        return;
    }

    Console::print(
        Strings::format("  decode             {:8.1f} fps  ({} frames in {:.2f} s)",
                        decoded * 1000.0 / elapsed,
                        decoded,
                        elapsed / 1000.0));
}

// Seek plus the first frame after it, which is the latency a scrub bar feels.
// Accurate mode decodes forward from the keyframe and discards, so it is the
// slower of the two by construction; the gap between them is the cost of that.
void benchSeek(Video::Decoder& decoder, Video::SeekMode mode, const char* label)
{
    auto duration = decoder.info().duration;

    if (duration <= 0.0)
    {
        Console::print(Strings::format("  seek {:<9}     unknown duration", label));
        return;
    }

    constexpr auto seeks = 8;
    auto frame = Video::VideoFrame {};
    auto total = 0.0;
    auto worst = 0.0;

    for (auto i = 0; i < seeks; ++i)
    {
        // Spread across the file, avoiding both ends.
        auto target = duration * (0.1 + 0.8 * (double) i / (seeks - 1));

        auto start = Clock::now();
        decoder.seek(target, mode);
        decoder.nextFrame(frame);
        auto elapsed = millisSince(start);

        total += elapsed;
        worst = std::max(worst, elapsed);
    }

    Console::print(
        Strings::format("  seek {:<9}     {:8.1f} ms mean   {:.1f} ms worst",
                        label,
                        total / seeks,
                        worst));
}
} // namespace

int main(int argc, char* argv[])
{
    auto path = FilePath {};
    auto frames = 300;

    auto cli = Args::Parser {"VideoBench",
                             "Times opening, decoding and seeking a clip "
                             "through the Decoder directly."};
    cli.positional(path, "clip", "the video to decode").required();
    cli.positional(frames, "frames", "frames to time decoding")
        .atLeast(1)
        .defaultText("300");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    Console::print(path.str());

    benchDecoderOpen(path, "cold");
    auto decoder = benchDecoderOpen(path, "warm");

    if (decoder == nullptr)
        return 1;

    benchThroughput(*decoder, frames);
    benchSeek(*decoder, Video::SeekMode::Keyframe, "keyframe");
    benchSeek(*decoder, Video::SeekMode::Accurate, "accurate");

    Console::print("");
    return 0;
}
