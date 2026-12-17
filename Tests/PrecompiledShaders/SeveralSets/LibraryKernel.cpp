#include "LibraryKernel.h"

namespace SeveralShaderSets
{
const ShaderSource& getLibraryKernelSource()
{
    static const auto kernel = LibraryKernel {};
    return kernel.source();
}
} // namespace SeveralShaderSets
