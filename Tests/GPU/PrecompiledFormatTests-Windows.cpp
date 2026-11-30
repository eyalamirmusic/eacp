#include "Common.h"

#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/GPU/Shader/DxcCompiler-Windows.h>
#include <eacp/GPU/Shader/PrecompiledD3D12.h>
#include <eacp/GPU/Shader/PrecompiledShaders.h>
#include <eacp/GPU/ShaderCompiler/ShaderCompiler.h>
#include <eacp/GPU/Windows/D3D12Context.h>

#include <atomic>
#include <cstring>
#include <memory>
#include <optional>

// The build's two D3D12 formats meeting the device: the kernel is compiled by
// the build-time compiler into DXBC and, where the build precompiles DXIL
// (EACP_TEST_DXC_DIRECTORY), DXIL too, and the blobs are injected under the
// names a build embeds them by. Which one loads depends on whether the device
// has Shader Model 6.0, so each case checks the outcome that device must give.
// Each case scales by its own factor, so its kernel has its own key and the
// once-per-name log lines it looks for are its own.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace PrecompiledFormatTests
{
namespace
{
using Precompiled::D3D12Format;

struct ScaleKernel final : ComputeProgram
{
    explicit ScaleKernel(float factorToUse)
        : factor(factorToUse)
    {
        compile();
    }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * factor);
    }

    float factor;
    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};

struct Blob
{
    std::string name;
    Vector<std::uint8_t> bytes;
};

std::optional<FilePath> testDxcDirectory()
{
#ifdef EACP_TEST_DXC_DIRECTORY
    return FilePath {EACP_TEST_DXC_DIRECTORY};
#else
    return std::nullopt;
#endif
}

bool deviceSupportsShaderModel6()
{
    return Dxc::Detail::supportsShaderModel6(
        getD3D12Shared().deviceReference().get());
}

Vector<Blob> precompile(const ScaleKernel& kernel, bool dxbc, bool dxil)
{
    auto directory = TemporaryFile {};
    auto options = ShaderCompiler::Options {};
    options.outputDirectory = directory.path();
    options.metal = false;
    options.spirv = false;
    options.dxbc = dxbc;
    options.dxil = dxil;
    options.dxcDirectory = testDxcDirectory().value_or(FilePath {});

    auto visit = [&](const ShaderGraphVisitor& visitor) { visitor(kernel.graph()); };
    auto report = ShaderCompiler::compile(options, {visit});
    check(report.succeeded(), report.error);

    auto blobs = Vector<Blob> {};

    for (const auto& path: report.blobs)
    {
        const auto text = Files::readFile(path);
        auto bytes = Vector<std::uint8_t>(static_cast<int>(text.size()));
        std::memcpy(bytes.data(), text.data(), text.size());
        blobs.add({path.fileName(), std::move(bytes)});
    }

    return blobs;
}

std::string
    renamed(const std::string& name, std::string_view from, std::string_view to)
{
    return name.substr(0, name.size() - from.size()) + std::string {to};
}

struct InjectedShaders
{
    InjectedShaders(const Vector<Blob>& blobs, bool required)
    {
        Precompiled::clearForTesting();
        Precompiled::setRequiredForTesting(required);

        for (const auto& blob: blobs)
            Precompiled::setForTesting(blob.name, blob.bytes);
    }

    ~InjectedShaders() { Precompiled::clearForTesting(); }

    InjectedShaders(const InjectedShaders&) = delete;
    InjectedShaders& operator=(const InjectedShaders&) = delete;
};

struct LogCapture
{
    LogCapture() { setLogFile(file.path().str()); }

    ~LogCapture() { setLogFile({}); }

    LogCapture(const LogCapture&) = delete;
    LogCapture& operator=(const LogCapture&) = delete;

    bool saw(std::string_view text) const
    {
        return Files::readFile(file.path()).find(text) != std::string::npos;
    }

    TemporaryFile file {".log"};
};

struct RestoreDxcOptions
{
    RestoreDxcOptions()
        : saved(Dxc::getOptions())
    {
    }

    ~RestoreDxcOptions() { Dxc::setOptions(saved); }

    Dxc::Options saved;
};

bool scales(ScaleKernel& kernel)
{
    auto& device = Device::shared();
    const auto values = Vector<float> {1.f, 2.f, 3.f, 4.f};
    const auto bytes =
        (std::int64_t) values.getSize() * (std::int64_t) sizeof(float);

    auto input = device.makeBuffer(values.data(), bytes, BufferUsage::Storage);
    auto output = device.makeBuffer(bytes, BufferUsage::Storage);

    kernel.input = input;
    kernel.output = output;
    kernel.prepare();

    if (!kernel.isValid())
        return false;

    auto commands = device.makeCommandBuffer();

    {
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, values.size());
    }

    commands.commit();

    auto result = Vector<float>(values.size());
    output.read(result.data(), bytes);

    for (auto i = 0; i < values.size(); ++i)
        if (result[i] != values[i] * kernel.factor)
            return false;

    return true;
}
} // namespace

// Under the require flag only a blob can build the library, so a kernel that
// runs here ran from whichever format the device took.
auto tBothFormatsLoad =
    test("PrecompiledFormat/aBuildWithBothFormatsLoadsAndRuns") = []
{
    if (!Device::shared().isValid() || !testDxcDirectory())
        return;

    auto kernel = ScaleKernel {2.f};
    const auto injected = InjectedShaders {precompile(kernel, true, true), true};

    check(scales(kernel));
    check(kernel.isPrecompiled());
};

auto tDxilAloneNeedsShaderModel6 =
    test("PrecompiledFormat/dxilAloneLoadsOnlyOnAShaderModel6Device") = []
{
    if (!Device::shared().isValid() || !testDxcDirectory())
        return;

    auto kernel = ScaleKernel {3.f};
    const auto blobs = precompile(kernel, false, true);
    const auto log = LogCapture {};
    const auto injected = InjectedShaders {blobs, false};

    check(scales(kernel));

    if (deviceSupportsShaderModel6())
        check(kernel.isPrecompiled());
    else
    {
        check(!kernel.isPrecompiled());
        check(log.saw("DXIL needs Shader Model 6.0"));
    }
};

auto tTheOtherFormatIsRejected =
    test("PrecompiledFormat/dxilUnderADxbcNameIsRejectedAndTheSourceCompiled") = []
{
    if (!Device::shared().isValid() || !testDxcDirectory())
        return;

    auto kernel = ScaleKernel {5.f};
    const auto blobs = precompile(kernel, false, true);
    const auto name = renamed(blobs.front().name, ".cs.dxil", ".cs.dxbc");
    const auto log = LogCapture {};
    const auto injected = InjectedShaders {{{name, blobs.front().bytes}}, false};

    check(scales(kernel));
    check(!kernel.isPrecompiled());
    check(log.saw("holds DXIL, not DXBC"));
};

auto tADamagedDxilFallsBackToDxbc =
    test("PrecompiledFormat/aDamagedDxilFallsBackToTheDxbc") = []
{
    if (!Device::shared().isValid())
        return;

    auto kernel = ScaleKernel {7.f};
    auto blobs = precompile(kernel, true, false);
    const auto dxilName = renamed(blobs.front().name, ".cs.dxbc", ".cs.dxil");
    blobs.add({dxilName, Vector<std::uint8_t>(64)});

    const auto log = LogCapture {};
    const auto injected = InjectedShaders {blobs, true};

    check(scales(kernel));
    check(kernel.isPrecompiled());

    if (deviceSupportsShaderModel6())
        check(log.saw("loading DXBC instead"));
};

// With DXBC preferred the DXIL is never tried, so a damaged one goes unread.
auto tPreferringDxbcSkipsTheDxil =
    test("PrecompiledFormat/aDxbcPreferenceLoadsTheDxbcAndNeverReadsTheDxil") = []
{
    if (!Device::shared().isValid())
        return;

    Precompiled::setPreferredFormat(D3D12Format::dxbc);

    auto kernel = ScaleKernel {13.f};
    auto blobs = precompile(kernel, true, false);
    const auto dxilName = renamed(blobs.front().name, ".cs.dxbc", ".cs.dxil");
    blobs.add({dxilName, Vector<std::uint8_t>(64)});

    const auto log = LogCapture {};
    const auto injected = InjectedShaders {blobs, true};
    const auto ran = scales(kernel);

    Precompiled::setPreferredFormat(D3D12Format::dxil);

    check(ran);
    check(kernel.isPrecompiled());
    check(!log.saw("not a DXBC or DXIL container"));
};

// The locator is DXC's only way in, so a library that loads a blob, with DXC
// enabled, must leave it uncalled and the compiler unloaded.
auto tPrecompiledNeverLoadsDxc =
    test("PrecompiledFormat/aPrecompiledKernelNeverLocatesDxc") = []
{
    if (!Device::shared().isValid())
        return;

    const auto restore = RestoreDxcOptions {};
    auto located = std::make_shared<std::atomic<int>>(0);

    Dxc::setOptions({.enabled = true,
                     .locateLibrary = [located]
                     {
                         ++*located;
                         return FilePath {};
                     }});

    auto kernel = ScaleKernel {11.f};
    const auto blobs = precompile(kernel, true, testDxcDirectory().has_value());
    const auto injected = InjectedShaders {blobs, true};

    check(scales(kernel));
    check(kernel.isPrecompiled());
    check(located->load() == 0);
    check(Dxc::status().state == Dxc::State::notLoaded);
};
} // namespace PrecompiledFormatTests
