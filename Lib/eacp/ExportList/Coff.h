#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace eacp::ExportList
{
// The message names the file.
struct Error : std::runtime_error
{
    using std::runtime_error::runtime_error;
};

using Bytes = Span<const std::uint8_t>;

enum class Machine : std::uint16_t
{
    Unknown = 0,
    X64 = 0x8664,
    Arm64 = 0xAA64,
};

std::string_view machineName(Machine machine);

enum class ObjectFormat
{
    Coff,
    BigObj,
    Import,
    LinkTimeCode,
    Bitcode,
    Unknown,
};

ObjectFormat detectObjectFormat(Bytes bytes);

enum class SymbolKind
{
    Code,
    Data,
    ReadOnlyData,
};

// name views the object's bytes.
struct DefinedSymbol
{
    std::string_view name;
    SymbolKind kind = SymbolKind::Code;
    bool comdat = false;
};

using SymbolVisitor = std::function<void(const DefinedSymbol&)>;

// Throws Error for link-time code, bitcode, an unknown format or a corrupt
// table.
Machine readObjectSymbols(Bytes bytes,
                          std::string_view displayName,
                          const SymbolVisitor& visit);
} // namespace eacp::ExportList
