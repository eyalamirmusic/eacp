#include "ShaderTypeName.h"

#include <cxxabi.h>

#include <cstdlib>

namespace eacp::GPU
{
std::string getShaderTypeName(const std::type_info& type)
{
    auto status = 0;
    auto* demangled = abi::__cxa_demangle(type.name(), nullptr, nullptr, &status);

    if (status == 0 && demangled != nullptr)
    {
        auto name = std::string {demangled};
        std::free(demangled);
        return name;
    }

    std::free(demangled);
    return type.name();
}
} // namespace eacp::GPU
