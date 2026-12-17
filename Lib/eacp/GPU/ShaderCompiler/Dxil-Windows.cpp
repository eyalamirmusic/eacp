#include "Backends.h"

#include <eacp/GPU/Shader/CompilationInfo.h>
#include <eacp/GPU/Shader/DxcLibrary-Windows.h>

#include <cstring>
#include <utility>

namespace eacp::GPU::ShaderCompiler::Detail
{
namespace
{
std::string_view dxcProfileFor(ShaderStage stage)
{
    switch (stage)
    {
        case ShaderStage::Vertex:
            return Dxc::Detail::vertexProfile;
        case ShaderStage::Fragment:
            return Dxc::Detail::pixelProfile;
        case ShaderStage::Compute:
            break;
    }

    return Dxc::Detail::computeProfile;
}
} // namespace

struct DxilCompiler::Native
{
    Native(const FilePath& directory, Vector<std::string> arguments)
        : compiler(directory, std::move(arguments))
    {
    }

    Dxc::Detail::Compiler compiler;
};

DxilCompiler::DxilCompiler(const FilePath& directory, Vector<std::string> arguments)
    : native(std::make_unique<Native>(directory, std::move(arguments)))
{
}

DxilCompiler::~DxilCompiler() = default;

bool DxilCompiler::isValid() const
{
    return native->compiler.isValid();
}

std::string DxilCompiler::error() const
{
    return native->compiler.error();
}

std::string DxilCompiler::version() const
{
    return native->compiler.version();
}

Blob DxilCompiler::compile(const std::string& source,
                           const std::string& entry,
                           ShaderStage stage,
                           const Vector<ShaderDefine>& defines) const
{
    auto messages = CompilationInfo {};
    auto object = native->compiler.compile(
        source, entry, dxcProfileFor(stage), stage, defines, messages);

    auto blob = Blob {};
    blob.log = messages.describe();

    if (object == nullptr)
        return blob;

    blob.bytes.resize(static_cast<int>(object->GetBufferSize()));
    std::memcpy(
        blob.bytes.data(), object->GetBufferPointer(), object->GetBufferSize());
    blob.succeeded = true;
    return blob;
}
} // namespace eacp::GPU::ShaderCompiler::Detail
