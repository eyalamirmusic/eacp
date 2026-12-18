#pragma once

#include "Archive.h"
#include "Coff.h"

#include <eacp/Core/Utils/FilePath.h>

#include <string>
#include "NameIndex.h"

// What is listed and what is dropped: README.md beside this file.
namespace eacp::ExportList
{
enum class Filter
{
    HotReload,
    // Only the exclusions CMake's __create_def applies.
    Unfiltered,
};

enum class Verdict
{
    Export,
    ExportData,
    ExcludedByName,
    ReadOnlyData,
    ComdatData,
    StandardLibrary,
};

// Merged over every definition of one name across all the inputs.
struct SymbolFacts
{
    SymbolKind kind = SymbolKind::Code;
    bool comdat = true;
};

// The names CMake's __create_def never exports.
bool isExcludedName(std::string_view name);

// Not thread-safe.
bool isInStandardNamespace(std::string_view decoratedName);

// Without the type; an undecorated name comes back as is. Not thread-safe.
std::string undecorate(std::string_view decoratedName);

Verdict
    classifySymbol(std::string_view name, const SymbolFacts& facts, Filter filter);

struct Export
{
    std::string name;
    bool data = false;

    bool operator==(const Export&) const = default;
};

struct Statistics
{
    std::size_t files = 0;
    std::size_t objects = 0;
    std::size_t definitions = 0;
    std::size_t uniqueNames = 0;
    std::size_t excludedByName = 0;
    std::size_t readOnlyData = 0;
    std::size_t comdatData = 0;
    std::size_t standardLibrary = 0;
    std::size_t exported = 0;
};

// Every input must be for one machine.
class Collector
{
public:
    // An object or an archive.
    void addFile(const FilePath& path);
    void addBytes(Bytes bytes, const FilePath& displayPath);

    Machine machine() const { return inputMachine; }

    // Sorted by name.
    Vector<Export> exports(Filter filter, Statistics* statistics = nullptr) const;

    // Every defined name once, unordered.
    void forEachSymbol(
        const std::function<void(std::string_view, const SymbolFacts&)>& visit) const
    {
        for (const auto& entry: symbols.all())
            visit(entry.name, entry.value);
    }

private:
    void addObject(Bytes bytes, std::string_view displayName);
    void addArchive(Bytes bytes, const FilePath& path);
    void record(const DefinedSymbol& symbol);
    void checkMachine(Machine machine, std::string_view displayName);

    NameIndex<SymbolFacts> symbols;
    Machine inputMachine = Machine::Unknown;
    std::size_t fileCount = 0;
    std::size_t objectCount = 0;
    std::size_t definitionCount = 0;
};

std::string makeDefinitionFile(std::string_view imageName,
                               const Vector<Export>& exports);

// Answers whether it wrote; an unchanged file keeps its timestamp.
bool writeIfChanged(const FilePath& path, std::string_view text);

constexpr auto maximumExports = std::size_t {65535};

struct ExportLimits
{
    std::size_t warnAt = maximumExports / 4 * 3;
    std::size_t maximum = maximumExports;
};

enum class LimitStatus
{
    WithinLimit,
    NearLimit,
    OverLimit,
};

LimitStatus checkLimit(std::size_t count, const ExportLimits& limits = {});
} // namespace eacp::ExportList
