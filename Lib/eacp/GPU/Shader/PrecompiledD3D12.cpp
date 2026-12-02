#include "PrecompiledD3D12.h"
#include "PrecompiledNames.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/Core/Utils/Logging.h>

#include <atomic>
#include <cstring>
#include <set>
#include <string>

namespace eacp::GPU::Precompiled
{
namespace
{
constexpr auto headerSize = std::size_t {32};
constexpr auto totalSizeOffset = std::size_t {24};
constexpr auto partCountOffset = std::size_t {28};
constexpr auto partHeaderSize = std::size_t {8};

std::uint32_t readWord(const std::uint8_t* data, std::size_t offset)
{
    auto value = std::uint32_t {};
    std::memcpy(&value, data + offset, sizeof(value));
    return value;
}

bool isFourCc(const std::uint8_t* data, std::size_t offset, const char* fourCc)
{
    return std::memcmp(data + offset, fourCc, 4) == 0;
}

std::atomic<D3D12Format>& chosenFormat()
{
    static auto chosen = std::atomic {D3D12Format::dxil};
    return chosen;
}

void reportUnparseableFormat(const std::string& value, D3D12Format used)
{
    static auto mutex = Threads::Mutex {};
    static auto reported = std::set<std::string> {};

    {
        auto lock = Threads::ScopedLock {mutex};

        if (!reported.insert(value).second)
            return;
    }

    LOG("GPU: ",
        formatEnvironmentVariable,
        "='",
        value,
        "' is not a D3D12 shader format; expected dxil or dxbc. Preferring ",
        formatName(used),
        " instead");
}
} // namespace

std::string_view formatName(D3D12Format format)
{
    return format == D3D12Format::dxil ? "DXIL" : "DXBC";
}

std::string_view d3d12Suffix(D3D12Format format, ShaderStage stage)
{
    const auto dxil = format == D3D12Format::dxil;

    switch (stage)
    {
        case ShaderStage::Vertex:
            return dxil ? vertexDxilSuffix : vertexDxbcSuffix;
        case ShaderStage::Fragment:
            return dxil ? pixelDxilSuffix : pixelDxbcSuffix;
        case ShaderStage::Compute:
            return dxil ? computeDxilSuffix : computeDxbcSuffix;
    }

    return {};
}

std::optional<D3D12Format> containerFormat(const std::uint8_t* data,
                                           std::size_t size)
{
    if (data == nullptr || size < headerSize || !isFourCc(data, 0, "DXBC")
        || readWord(data, totalSizeOffset) != size)
        return std::nullopt;

    const auto partCount = std::size_t {readWord(data, partCountOffset)};

    if (partCount > (size - headerSize) / 4)
        return std::nullopt;

    auto dxil = false;
    auto dxbc = false;

    for (auto part = std::size_t {0}; part < partCount; ++part)
    {
        const auto offset = std::size_t {readWord(data, headerSize + part * 4)};

        if (offset > size || size - offset < partHeaderSize)
            return std::nullopt;

        const auto partSize = std::size_t {readWord(data, offset + 4)};

        if (partSize > size - offset - partHeaderSize)
            return std::nullopt;

        dxil = dxil || isFourCc(data, offset, "DXIL");
        dxbc =
            dxbc || isFourCc(data, offset, "SHEX") || isFourCc(data, offset, "SHDR");
    }

    if (dxil)
        return D3D12Format::dxil;

    if (dxbc)
        return D3D12Format::dxbc;

    return std::nullopt;
}

std::optional<D3D12Format> chooseFormat(bool supportsShaderModel6,
                                        bool hasDxil,
                                        bool hasDxbc,
                                        D3D12Format preferred)
{
    if (supportsShaderModel6 && hasDxil
        && (preferred == D3D12Format::dxil || !hasDxbc))
        return D3D12Format::dxil;

    if (hasDxbc)
        return D3D12Format::dxbc;

    return std::nullopt;
}

void setPreferredFormat(D3D12Format format)
{
    chosenFormat() = format;
}

D3D12Format getPreferredFormat()
{
    const auto chosen = chosenFormat().load();
    const auto value = getEnv(formatEnvironmentVariable);

    if (!value)
        return chosen;

    if (auto parsed = parseFormat(*value))
        return *parsed;

    reportUnparseableFormat(*value, chosen);
    return chosen;
}

std::optional<D3D12Format> parseFormat(std::string_view name)
{
    if (name == "dxil")
        return D3D12Format::dxil;

    if (name == "dxbc")
        return D3D12Format::dxbc;

    return std::nullopt;
}
} // namespace eacp::GPU::Precompiled
