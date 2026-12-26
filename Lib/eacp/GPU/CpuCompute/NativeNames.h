#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <string>
#include <string_view>

namespace eacp::GPU::CpuCompute
{
// The variable names of one generated function.
class NativeNames
{
public:
    static constexpr int maxLength = 36;

    // A camel-case identifier made from `wanted`, numbered from 2 where it is
    // taken, a keyword, or a name NativeKernelSupport.h gives the function.
    std::string claim(std::string_view wanted);

    bool isTaken(std::string_view name) const;

private:
    Vector<std::string> claimed;
};
} // namespace eacp::GPU::CpuCompute
