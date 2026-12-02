#include "ShaderTypeName.h"

#include <string_view>

namespace eacp::GPU
{
std::string getShaderTypeName(const std::type_info& type)
{
    auto name = std::string_view {type.name()};

    for (auto keyword: {std::string_view {"struct "}, std::string_view {"class "}})
        if (name.starts_with(keyword))
            name.remove_prefix(keyword.size());

    return std::string {name};
}
} // namespace eacp::GPU
