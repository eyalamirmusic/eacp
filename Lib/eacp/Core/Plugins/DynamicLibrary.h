#pragma once

#include "../Utils/Common.h"
#include "../Utils/FilePath.h"

namespace eacp::Plugins
{
// Instances on one path share the image; the last close() unmaps it, so the
// module must be quiescent by then (prefer Plugins::unload).
class DynamicLibrary
{
public:
    DynamicLibrary() = default;
    explicit DynamicLibrary(const FilePath& path);
    ~DynamicLibrary();

    DynamicLibrary(DynamicLibrary&& other) noexcept;
    DynamicLibrary& operator=(DynamicLibrary&& other) noexcept;
    DynamicLibrary(const DynamicLibrary&) = delete;
    DynamicLibrary& operator=(const DynamicLibrary&) = delete;

    bool open(const FilePath& path);
    void close();

    [[nodiscard]] bool isOpen() const;
    [[nodiscard]] void* findSymbol(const std::string& name) const;

    // Empty after a successful open().
    [[nodiscard]] const std::string& lastError() const;

    template <typename FunctionType>
    FunctionType findFunction(const std::string& name) const
    {
        return reinterpret_cast<FunctionType>(findSymbol(name));
    }

    // Ready for findSymbol/findFunction. Empty on Linux.
    [[nodiscard]] Vector<std::string> getFunctionNames() const;

private:
    void* handle = nullptr;
    std::string path;
    std::string error;
};

// Main thread only. `quiesce` destroys what the module owns; the image unmaps
// on a later loop turn, if this was the last DynamicLibrary on its path.
void unload(DynamicLibrary library, const Callback& quiesce = [] {});
} // namespace eacp::Plugins
