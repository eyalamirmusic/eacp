#include "CodegenCommon.h"

#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Logging.h>
#include <eacp/Core/Utils/TemporaryFile.h>
#include <eacp/GPU/Shader/PrecompiledD3D12.h>

#include <cstring>
#include <initializer_list>
#include <optional>

// Which D3D12 format a container holds and which one a device loads, over
// hand-built containers, and the preference that picks between them:
// device-free, so every platform checks the rules the Windows runtime picks its
// blobs by.

namespace PrecompiledD3D12Tests
{
using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using Precompiled::D3D12Format;

void putWord(Vector<std::uint8_t>& bytes, std::size_t offset, std::uint32_t value)
{
    std::memcpy(bytes.data() + offset, &value, sizeof(value));
}

// "DXBC", a zero digest, version 1.0, the total size and the part table, then
// each part as its four-character code, a size of 4 and 4 bytes of payload.
Vector<std::uint8_t> containerOf(std::initializer_list<const char*> parts)
{
    constexpr auto headerSize = std::size_t {32};
    constexpr auto partSize = std::size_t {12};

    const auto count = parts.size();
    const auto tableEnd = headerSize + 4 * count;
    const auto total = tableEnd + partSize * count;

    auto bytes = Vector<std::uint8_t>(static_cast<int>(total));
    std::memcpy(bytes.data(), "DXBC", 4);
    putWord(bytes, 20, 1);
    putWord(bytes, 24, static_cast<std::uint32_t>(total));
    putWord(bytes, 28, static_cast<std::uint32_t>(count));

    auto index = std::size_t {0};

    for (const auto* part: parts)
    {
        const auto offset = tableEnd + partSize * index;
        putWord(bytes, headerSize + 4 * index, static_cast<std::uint32_t>(offset));
        std::memcpy(bytes.data() + offset, part, 4);
        putWord(bytes, offset + 4, 4);
        ++index;
    }

    return bytes;
}

std::optional<D3D12Format> formatOf(const Vector<std::uint8_t>& bytes)
{
    return Precompiled::containerFormat(bytes.data(),
                                        static_cast<std::size_t>(bytes.size()));
}

auto tReadsTheCodePart = test("PrecompiledD3D12/readsTheFormatFromTheCodePart") = []
{
    check(formatOf(containerOf({"DXIL"})) == D3D12Format::dxil);
    check(formatOf(containerOf({"SHEX"})) == D3D12Format::dxbc);
    check(formatOf(containerOf({"SHDR"})) == D3D12Format::dxbc);
    check(formatOf(containerOf({"RDEF", "ISGN", "OSGN", "SHEX", "STAT"}))
          == D3D12Format::dxbc);
    check(formatOf(containerOf({"SFI0", "ISG1", "PSV0", "HASH", "DXIL"}))
          == D3D12Format::dxil);
};

auto tRefusesWhatIsNoContainer =
    test("PrecompiledD3D12/refusesBytesThatAreNoContainerOfEither") = []
{
    check(!formatOf(containerOf({"RDEF", "ISGN"})));
    check(!formatOf(containerOf({})));
    check(!formatOf(Vector<std::uint8_t>(64)));
    check(!Precompiled::containerFormat(nullptr, 0));

    auto badMagic = containerOf({"SHEX"});
    badMagic[0] = 'X';
    check(!formatOf(badMagic));

    auto truncated = containerOf({"DXIL"});
    truncated.pop_back();
    check(!formatOf(truncated));

    auto partPastTheEnd = containerOf({"DXIL"});
    putWord(partPastTheEnd, 32, 4096);
    check(!formatOf(partPastTheEnd));

    auto oversizedPart = containerOf({"SHEX"});
    putWord(oversizedPart, 40, 4096);
    check(!formatOf(oversizedPart));

    auto tooManyParts = containerOf({"SHEX"});
    putWord(tooManyParts, 28, 1'000'000);
    check(!formatOf(tooManyParts));
};

auto tChoosesByTheDevice =
    test("PrecompiledD3D12/choosesDxilOnShaderModel6AndDxbcOtherwise") = []
{
    using Precompiled::chooseFormat;

    check(chooseFormat(true, true, true) == D3D12Format::dxil);
    check(chooseFormat(true, true, false) == D3D12Format::dxil);
    check(chooseFormat(true, false, true) == D3D12Format::dxbc);
    check(!chooseFormat(true, false, false));

    check(chooseFormat(false, true, true) == D3D12Format::dxbc);
    check(!chooseFormat(false, true, false));
    check(chooseFormat(false, false, true) == D3D12Format::dxbc);
    check(!chooseFormat(false, false, false));
};

auto tPreferringDxbc =
    test("PrecompiledD3D12/aDxbcPreferenceTakesDxbcOnShaderModel6Too") = []
{
    using Precompiled::chooseFormat;
    constexpr auto dxbc = D3D12Format::dxbc;

    check(chooseFormat(true, true, true, dxbc) == D3D12Format::dxbc);
    check(chooseFormat(true, true, false, dxbc) == D3D12Format::dxil);
    check(chooseFormat(true, false, true, dxbc) == D3D12Format::dxbc);
    check(!chooseFormat(true, false, false, dxbc));

    check(chooseFormat(false, true, true, dxbc) == D3D12Format::dxbc);
    check(!chooseFormat(false, true, false, dxbc));
    check(chooseFormat(false, false, true, dxbc) == D3D12Format::dxbc);

    for (auto preferred: {D3D12Format::dxil, D3D12Format::dxbc})
        check(!chooseFormat(false, true, false, preferred));
};

// The environment variable as the case wants it, and the app's preference
// back at DXIL, both put back afterwards.
struct ScopedFormatOverride
{
    explicit ScopedFormatOverride(std::optional<std::string_view> value)
        : previous(getEnv(Precompiled::formatEnvironmentVariable))
    {
        if (value)
            setEnv(Precompiled::formatEnvironmentVariable, *value);
        else
            unsetEnv(Precompiled::formatEnvironmentVariable);
    }

    ~ScopedFormatOverride()
    {
        Precompiled::setPreferredFormat(D3D12Format::dxil);

        if (previous)
            setEnv(Precompiled::formatEnvironmentVariable, *previous);
        else
            unsetEnv(Precompiled::formatEnvironmentVariable);
    }

    ScopedFormatOverride(const ScopedFormatOverride&) = delete;
    ScopedFormatOverride& operator=(const ScopedFormatOverride&) = delete;

    std::optional<std::string> previous;
};

auto tThePreference = test("PrecompiledD3D12/thePreferenceIsDxilUntilChanged") = []
{
    const auto scope = ScopedFormatOverride {std::nullopt};

    check(Precompiled::getPreferredFormat() == D3D12Format::dxil);

    Precompiled::setPreferredFormat(D3D12Format::dxbc);
    check(Precompiled::getPreferredFormat() == D3D12Format::dxbc);

    check(Precompiled::parseFormat("dxil") == D3D12Format::dxil);
    check(Precompiled::parseFormat("dxbc") == D3D12Format::dxbc);

    for (auto name: {"", "DXIL", "dxil ", "sm6", "fxc"})
        check(!Precompiled::parseFormat(name), name);
};

auto tTheEnvironmentPrefers =
    test("PrecompiledD3D12/theEnvironmentOverridesThePreference") = []
{
    const auto scope = ScopedFormatOverride {"dxbc"};

    Precompiled::setPreferredFormat(D3D12Format::dxil);
    check(Precompiled::getPreferredFormat() == D3D12Format::dxbc);
};

auto tAnUnreadablePreference =
    test("PrecompiledD3D12/anUnreadablePreferenceIsLoggedAndIgnored") = []
{
    const auto scope = ScopedFormatOverride {"spirv"};
    const auto log = TemporaryFile {".log"};
    setLogFile(log.path().str());

    Precompiled::setPreferredFormat(D3D12Format::dxbc);
    const auto preferred = Precompiled::getPreferredFormat();

    setLogFile({});
    const auto text = Files::readFile(log.path());

    check(preferred == D3D12Format::dxbc);
    check(contains(text, "EACP_D3D12_SHADER_FORMAT='spirv'"), text);
    check(contains(text, "expected dxil or dxbc"), text);
};

auto tNamesEachStage = test("PrecompiledD3D12/namesEachFormatsStagesApart") = []
{
    using Precompiled::d3d12Suffix;

    check(d3d12Suffix(D3D12Format::dxbc, ShaderStage::Vertex) == ".vs.dxbc");
    check(d3d12Suffix(D3D12Format::dxbc, ShaderStage::Fragment) == ".ps.dxbc");
    check(d3d12Suffix(D3D12Format::dxbc, ShaderStage::Compute) == ".cs.dxbc");
    check(d3d12Suffix(D3D12Format::dxil, ShaderStage::Vertex) == ".vs.dxil");
    check(d3d12Suffix(D3D12Format::dxil, ShaderStage::Fragment) == ".ps.dxil");
    check(d3d12Suffix(D3D12Format::dxil, ShaderStage::Compute) == ".cs.dxil");

    check(Precompiled::formatName(D3D12Format::dxbc) == "DXBC");
    check(Precompiled::formatName(D3D12Format::dxil) == "DXIL");
};
} // namespace PrecompiledD3D12Tests
