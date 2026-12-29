#include "ShaderTypeName.h"

#include <cxxabi.h>

#include <cstdlib>

namespace eacp::GPU
{
std::string getShaderTypeName(const std::type_info& type)
{
    const auto* mangled = type.name();

    if (*mangled == '*')
        ++mangled;

    auto status = 0;
    auto* demangled = abi::__cxa_demangle(mangled, nullptr, nullptr, &status);

    if (status == 0 && demangled != nullptr)
    {
        auto name = std::string {demangled};
        std::free(demangled);
        return name;
    }

    std::free(demangled);
    return mangled;
}
} // namespace eacp::GPU
