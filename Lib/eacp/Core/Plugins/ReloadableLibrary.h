#pragma once

#include "DynamicLibrary.h"

namespace eacp::Plugins
{
namespace Detail
{
// Advises a restart where the message names a symbol the process lacks.
std::string explainedLoadError(const std::string& loaderError);
} // namespace Detail

// Main thread only. Every pointer from the image is invalid after the next
// successful reload(). Docs/HotReload.md, "The lower layers".
class ReloadableLibrary
{
public:
    using ValidateFunc = std::function<std::string(const DynamicLibrary& image)>;

    ReloadableLibrary(const FilePath& builtPathToUse,
                      const FilePath& stagingDirectoryToUse,
                      const std::string& requiredSymbolToUse = {});
    ~ReloadableLibrary();

    ReloadableLibrary(const ReloadableLibrary&) = delete;
    ReloadableLibrary& operator=(const ReloadableLibrary&) = delete;
    ReloadableLibrary(ReloadableLibrary&&) = delete;
    ReloadableLibrary& operator=(ReloadableLibrary&&) = delete;

    // False leaves the current image untouched.
    bool reload();

    [[nodiscard]] bool isOpen() const;

    // Empty after a successful reload().
    [[nodiscard]] const std::string& lastError() const;

    // 0 before the first successful reload, one more per success.
    [[nodiscard]] int getGeneration() const;

    [[nodiscard]] const FilePath& getBuiltPath() const;

    [[nodiscard]] const FilePath& getLoadedPath() const;

    template <typename FunctionType>
    FunctionType findFunction(const std::string& name) const
    {
        return library.findFunction<FunctionType>(name);
    }

    [[nodiscard]] void* findSymbol(const std::string& name) const;

    ValidateFunc validate = [](const DynamicLibrary&) { return std::string {}; };

    // Empty means builtPath with .pdb.
    FilePath symbolsPath;

private:
    FilePath nextStagedPath() const;
    void removeStaleCopies();

    FilePath builtPath;
    FilePath stagingDirectory;
    std::string requiredSymbol;
    FilePath loadedPath;
    DynamicLibrary library;
    Vector<FilePath> stagedCopies;
    std::string error;
    int generation = 0;
};
} // namespace eacp::Plugins
