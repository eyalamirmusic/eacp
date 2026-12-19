#include "Backends.h"

#include <cstring>

namespace eacp::GPU::ShaderCompiler::Detail
{
Vector<Spirv::Target> spirvTargets()
{
    return {Spirv::Target::vulkan11Spirv13,
            Spirv::Target::vulkan11Spirv14,
            Spirv::Target::vulkan13Spirv16};
}

Blob compileSpirv(Spirv::Stage stage,
                  Spirv::Target target,
                  const std::string& source)
{
    const auto compiledTarget = Spirv::declaresRayQueries(source)
                                    ? Spirv::targetForRayQueries(target)
                                    : target;
    auto result = Spirv::compileGlsl(stage, source, compiledTarget);
    auto blob = Blob {};
    blob.log = result.log;

    if (!result.succeeded())
        return blob;

    auto byteCount = result.words.getSize() * sizeof(std::uint32_t);
    blob.bytes.resize(byteCount);
    std::memcpy(blob.bytes.data(), result.words.data(), byteCount);
    blob.succeeded = true;
    return blob;
}
} // namespace eacp::GPU::ShaderCompiler::Detail
