#include <eacp/TestSupport/Pixels.h>
#include "Buffers.h"
#include "Common.h"
#include "DxcCommon.h"

#include <eacp/Core/Threads/EventLoop.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/Core/Utils/Zip.h>
#include <eacp/GPU/Dxc/DxcResource.h>
#include <eacp/Network/Network.h>

#include <cmath>
#include <optional>

// The opt-in DXC path. The first half needs neither the network nor the
// compiler: whatever the locator answers, a library that cannot have DXC still
// compiles through FXC and the status says why. The second half takes the
// real release, and only under EACP_TEST_DXC=1, since it is a 32 MB download
// on a machine that has never fetched it. Each case puts back the options it
// found, so a suite run under EACP_D3D12_DXC=1 stays under DXC.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace DxcTests
{
namespace
{
constexpr auto elementCount = 64;

constexpr QuadVertex fullScreenTriangle[] = {
    {{-1.f, -1.f}}, {{3.f, -1.f}}, {{-1.f, 3.f}}};

struct SquareKernel final : ComputeProgram
{
    SquareKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * input[i] + 1.0f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

// DXC warns on if ((a == b)), so each condition printed here is an equality.
struct EqualityBranchesKernel final : ComputeProgram
{
    EqualityBranchesKernel() { compile(); }

    void define() override
    {
        constexpr auto stopped = 1u;
        constexpr auto loopLimit = 8u;

        auto id = threadId();
        auto count = var(0u);
        auto stop = var(0u);

        auto countUntilTheId = [&]
        {
            count += 1u;
            ifThen(count.get() == id % loopLimit + 1u, [&] { stop = stopped; });
        };
        loop(stop.get() == 0u, countUntilTheId);

        auto counted = var(0u);
        auto increment = [&] { counted += 1u; };
        auto stopAtTheCount = [&] { breakLoopIf(counted.get() == count.get()); };
        loop(counted.get() < loopLimit, increment, stopAtTheCount);

        write(output, id, counted.get());
    }

    Uniform<UIntOutputBuffer> output;

    EACP_SHADER(output)
};

struct FlatShader final : ShaderProgram
{
    FlatShader() { compile(); }

    void define() override
    {
        auto position = vertexInput(&QuadVertex::position);

        setPosition(float4(position, 0.f, 1.f));
        setFragment(color);
    }

    Uniform<Float4> color;

    EACP_SHADER(color)
};

struct FlatView final : GPUView
{
    FlatView()
    {
        setSampleCount(1);

        shader.color = Array {0.25f, 0.5f, 0.75f, 1.f};
        shader.setVertices(fullScreenTriangle);
        shader.prepare(sampleCount());
    }

    void render(Frame& frame) override
    {
        auto pass = frame.beginPass({Graphics::Color::black()});
        pass.draw(shader);
    }

    FlatShader shader;
};

bool wantsTheRelease()
{
    return getEnvFlag("EACP_TEST_DXC");
}

// A SquareKernel compiled under the options of its construction, dispatchable
// again after they change.
struct PreparedSquares
{
    PreparedSquares()
    {
        kernel.input = input;
        kernel.output = output;
        kernel.prepare();
    }

    bool computes()
    {
        if (!kernel.isValid())
            return false;

        dispatchAndWait(kernel, elementCount);

        auto results = readBack<float>(output, elementCount);

        for (auto i = 0; i < elementCount; ++i)
            if (results[i] != values[i] * values[i] + 1.0f)
                return false;

        return true;
    }

    Vector<float> values = ramp(elementCount, 0.f, 0.5f);
    Buffer input = storageBufferOf(values);
    Buffer output = outputBuffer<float>(elementCount);
    SquareKernel kernel;
};

bool kernelComputesSquares()
{
    return PreparedSquares {}.computes();
}

// A loopback server giving every request the same answer, from the main
// thread's event loop, so nothing arrives before the test pumps it.
struct OneAnswerServer
{
    explicit OneAnswerServer(HTTP::Response answerToUse)
        : answer(std::move(answerToUse))
    {
        auto respond = [this](const HTTP::Request&)
        {
            ++requests;
            return answer;
        };

        check(server.listen(0, respond));
    }

    ~OneAnswerServer() { server.stop(); }

    OnlineResource::Info info() const
    {
        return {.name = "DXC",
                .url = Strings::format("http://127.0.0.1:{}/dxc.zip",
                                       server.boundPort())};
    }

    HTTP::Server server;
    HTTP::Response answer;
    int requests = 0;
};

HTTP::Response zipAnswer(std::string_view name)
{
    auto writer = Zip::Writer {};
    check(writer.add(name, "not a compiler"));
    auto archive = writer.finish();

    return HTTP::makePlainTextResponse(200,
                                       std::string(archive.begin(), archive.end()));
}

struct AsyncEnable
{
    void start(OnlineResource::Info info, FilePath directory)
    {
        Dxc::enableFromOnlineResourceAsync([this](const OnlineResource::Progress&)
                                           { ++progressCalls; },
                                           [this](const Dxc::Status& status)
                                           {
                                               ++doneCalls;
                                               done = status;
                                           },
                                           std::move(info),
                                           std::move(directory));
    }

    bool finishes(Time::MS budget = Time::MS {30000})
    {
        return Threads::runEventLoopUntil([this] { return doneCalls > 0; }, budget);
    }

    std::optional<Dxc::Status> done;
    int doneCalls = 0;
    int progressCalls = 0;
};

bool renderDrawsTheColour()
{
    auto view = FlatView {};

    if (!view.shader.pipeline().isValid())
        return false;

    view.setBounds({0.f, 0.f, 16.f, 16.f});
    auto image = view.renderToImage(1.f);

    if (!image.isValid())
        return false;

    return isNearColor(
        image.at(8, 8), Graphics::Color {0.25f, 0.5f, 0.75f, 1.f}, 0.01f);
}

void enableWithLocator(std::function<FilePath()> locate)
{
    Dxc::setOptions({.enabled = true, .locateLibrary = std::move(locate)});
}

// Under EACP_TEST_DXC=1 a compiler that will not load is a failure, not a
// skip: the suite would otherwise report DXC green having run none of it.
bool enableTheRelease(Vector<std::string> arguments = Dxc::Options {}.arguments)
{
    auto info = Dxc::releaseInfo();
    info.timeout = Time::MS {10 * 60 * 1000};
    Dxc::setOptions({.enabled = true,
                     .locateLibrary = Dxc::onlineResourceLocator(info),
                     .arguments = std::move(arguments)});

    const auto status = Dxc::load();
    const auto reason = "EACP_TEST_DXC=1 but DXC did not load: " + status.error;

    check(status.state == Dxc::State::loaded, reason);
    return status.state == Dxc::State::loaded;
}
} // namespace

auto tDefaultIsOff = test("Dxc/defaultOptionsLeaveItDisabled") = []
{
    auto restore = RestoreDxcOptions {};
    Dxc::setOptions({});

    check(!Dxc::isEnabled());
    check(Dxc::status().state == Dxc::State::disabled);
    check(Dxc::load().state == Dxc::State::disabled);
};

auto tNothingToLoad = test("Dxc/anEmptyLocationFallsBackToFxc") = []
{
    if (!Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};
    auto calls = 0;
    enableWithLocator(
        [&calls]
        {
            ++calls;
            return FilePath {};
        });

    check(Dxc::status().state == Dxc::State::notLoaded);

    const auto before = Dxc::status().compiledStages;

    check(kernelComputesSquares());
    check(renderDrawsTheColour());

    const auto after = Dxc::status();
    check(calls == 1);
    check(after.state == Dxc::State::failed);
    check(!after.error.empty());
    check(after.compiledStages == before);

    Dxc::setOptions({});
    check(Dxc::status().state == Dxc::State::disabled);
    check(Dxc::status().error.empty());
    check(kernelComputesSquares());
};

auto tNoCompilerThere = test("Dxc/aFolderWithoutTheCompilerSaysWhichDll") = []
{
    auto restore = RestoreDxcOptions {};
    enableWithLocator([] { return FilePath::tempDirectory(); });

    const auto status = Dxc::load();
    check(status.state == Dxc::State::failed);
    check(status.directory == FilePath::tempDirectory());
    check(contains(status.error, "dxcompiler.dll"));
    check(status.version.empty());
};

auto tThrowingLocator = test("Dxc/aLocatorThatThrowsKeepsItsMessage") = []
{
    auto restore = RestoreDxcOptions {};
    enableWithLocator([]() -> FilePath { throw std::runtime_error {"no network"}; });

    const auto status = Dxc::load();
    check(status.state == Dxc::State::failed);
    check(contains(status.error, "no network"));

    if (Device::shared().isValid())
        check(kernelComputesSquares());
};

auto tNewOptionsLocateAgain = test("Dxc/settingOptionsAgainLocatesAgain") = []
{
    auto restore = RestoreDxcOptions {};
    auto calls = 0;
    auto locate = [&calls]
    {
        ++calls;
        return FilePath {};
    };

    enableWithLocator(locate);
    Dxc::load();
    Dxc::load();
    check(calls == 1);

    enableWithLocator(locate);
    check(Dxc::status().state == Dxc::State::notLoaded);
    Dxc::load();
    check(calls == 2);
};

auto tRelease = test("Dxc/theReleaseCompilesKernelsAndPipelines") = []
{
    if (!wantsTheRelease() || !Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};

    if (!enableTheRelease())
        return;

    const auto loaded = Dxc::status();
    check(loaded.version.starts_with("1."));
    check(loaded.directory.fileName() == Dxc::architectureFolder());
    check(Files::exists(loaded.directory / "dxcompiler.dll"));

    check(kernelComputesSquares());
    check(renderDrawsTheColour());

    const auto after = Dxc::status();
    const auto reason = "DXC was dropped while compiling: " + after.error;
    check(after.state == Dxc::State::loaded, reason);
    check(after.compiledStages == loaded.compiledStages + 3);
};

auto tBrokenShader = test("Dxc/aShaderDxcRejectsLeavesTheLibraryInvalid") = []
{
    if (!wantsTheRelease() || !Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};

    if (!enableTheRelease())
        return;

    const auto before = Dxc::status().compiledStages;
    auto source = ShaderSource::hlsl(
        "[numthreads(64, 1, 1)] void computeMain(uint3 id : SV_DispatchThreadID)"
        " { undeclared[id.x] = 1; }");
    source.withCompute("computeMain");

    auto library = ShaderLibrary {Device::shared(), source};

    check(!library.isValid());
    check(Dxc::status().compiledStages == before);
    check(Dxc::status().state == Dxc::State::loaded);
};

auto tEqualityBranches = test("Dxc/anEqualityConditionCompilesWithoutAWarning") = []
{
    if (!wantsTheRelease() || !Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};

    if (!enableTheRelease())
        return;

    const auto before = Dxc::status().compiledStages;
    auto kernel = EqualityBranchesKernel {};
    const auto library = Device::shared().makeShaderLibrary(kernel.source());
    const auto& info = library.compilationInfo();

    check(library.isValid(), info.describe());
    check(Dxc::status().compiledStages == before + 1);
    check(info.messages.empty(), info.describe());
};

// Options::arguments reach the compile: the same source builds until a define
// passed through them takes the branch that does not.
auto tArguments = test("Dxc/argumentsReachTheCompiler") = []
{
    if (!wantsTheRelease() || !Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};
    auto source = ShaderSource::hlsl(testShaderFile("Dxc/arguments.hlsl"));
    source.withCompute("computeMain");

    if (!enableTheRelease({"-O1"}))
        return;

    check(ShaderLibrary {Device::shared(), source}.isValid());

    if (!enableTheRelease({"-O1", "-D", "EACP_DXC_BREAK"}))
        return;

    check(!ShaderLibrary {Device::shared(), source}.isValid());
};

// The options are untouched while the download runs, so a kernel built then
// compiles through FXC; the failed download leaves DXC failed with its reason
// and FXC still compiling.
auto tAsyncFailure = test("Dxc/aFailedAsyncDownloadKeepsCompilingThroughFxc") = []
{
    auto restore = RestoreDxcOptions {};
    Dxc::setOptions({});

    auto server = OneAnswerServer {HTTP::makePlainTextResponse(404, "none")};
    auto directory = TemporaryFile {"-dxc-async-failure"};
    auto enabling = AsyncEnable {};
    enabling.start(server.info(), directory.path());

    check(!Dxc::isEnabled());
    check(Dxc::status().state == Dxc::State::disabled);

    const auto hasDevice = Device::shared().isValid();
    const auto before = Dxc::status().compiledStages;

    if (hasDevice)
        check(kernelComputesSquares());

    check(enabling.finishes());
    check(enabling.doneCalls == 1);
    check(enabling.progressCalls >= 1);
    check(enabling.done && enabling.done->state == Dxc::State::failed);
    check(enabling.done && contains(enabling.done->error, "could not be fetched"));
    check(Dxc::status().state == Dxc::State::failed);

    if (hasDevice)
        check(kernelComputesSquares());

    check(Dxc::status().compiledStages == before);
};

// A release without the compiler in it: the first call downloads it and points
// the options at its bin/<arch>, the second finds it on disk and switches
// before returning, without asking the server.
auto tAsyncOnDisk = test("Dxc/anAsyncDownloadSwitchesToItsBinFolder") = []
{
    auto restore = RestoreDxcOptions {};
    Dxc::setOptions({});

    const auto bin = "bin/" + Dxc::architectureFolder() + "/readme.txt";
    auto server = OneAnswerServer {zipAnswer(bin)};
    auto directory = TemporaryFile {"-dxc-async-release"};
    const auto expected = Dxc::binaryDirectory(directory.path() / "dxc");

    auto downloading = AsyncEnable {};
    downloading.start(server.info(), directory.path());
    check(!Dxc::isEnabled());
    check(downloading.finishes());

    check(server.requests == 1);
    check(downloading.done && downloading.done->state == Dxc::State::failed);
    check(downloading.done && downloading.done->directory == expected);
    check(downloading.done && contains(downloading.done->error, "dxcompiler.dll"));

    Dxc::setOptions({});

    auto onDisk = AsyncEnable {};
    onDisk.start(server.info(), directory.path());
    check(Dxc::isEnabled());
    check(Dxc::getOptions().locateLibrary() == expected);
    check(onDisk.doneCalls == 0);
    check(onDisk.finishes());

    check(server.requests == 1);
    check(onDisk.doneCalls == 1);
    check(onDisk.done && onDisk.done->directory == expected);
};

// A kernel FXC built before the switch still dispatches after it, and the next
// one compiles through DXC.
auto tAsyncRelease = test("Dxc/theAsyncReleaseLeavesFxcKernelsWorking") = []
{
    if (!wantsTheRelease() || !Device::shared().isValid())
        return;

    auto restore = RestoreDxcOptions {};
    Dxc::setOptions({});

    auto builtByFxc = PreparedSquares {};
    check(builtByFxc.computes());

    auto info = Dxc::releaseInfo();
    info.timeout = Time::MS {10 * 60 * 1000};

    auto enabling = AsyncEnable {};
    enabling.start(info, Dxc::defaultDirectory());
    check(enabling.finishes(Time::MS {11 * 60 * 1000}));

    const auto reason = "EACP_TEST_DXC=1 but DXC did not load: "
                        + (enabling.done ? enabling.done->error : "no answer");
    check(enabling.done && enabling.done->state == Dxc::State::loaded, reason);

    if (!enabling.done || enabling.done->state != Dxc::State::loaded)
        return;

    check(builtByFxc.computes());
    check(kernelComputesSquares());

    const auto before = Dxc::status().compiledStages;
    auto library = ShaderLibrary {Device::shared(), SquareKernel {}.source()};
    check(library.isValid());
    check(Dxc::status().compiledStages == before + 1);
};
} // namespace DxcTests
