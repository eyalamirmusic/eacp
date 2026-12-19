#pragma once

#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/FilePath.h>
#include <eacp/GPU/Shader/Fxc.h>
#include <eacp/GPU/Shader/PipelineConstants.h>
#include <eacp/GPU/Shader/ShaderSource.h>
#include <eacp/GPU/Spirv/SpirvCompiler.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace eacp::GPU::ShaderCompiler::Detail
{
// `log` holds the warnings on success and the errors on failure.
struct Blob
{
    bool succeeded = false;
    Vector<std::uint8_t> bytes;
    std::string log;
};

struct MetalSdk
{
    bool isMac() const;

    std::string name;
    std::string suffix;
    std::string versionFlag;
    std::string defaultMinimumOs;
};

std::optional<MetalSdk> findMetalSdk(std::string_view name);

bool isValidOsVersion(std::string_view version);

struct MetalTarget
{
    MetalSdk sdk;
    std::string minimumOs;
    std::string languageStandard;
};

MetalTarget metalTargetFor(const MetalSdk& sdk,
                           std::string_view minimumOs,
                           bool needsBFloat16,
                           bool needsRayQueries = false);

bool probeMetalToolchain(std::string_view sdk);

Blob compileMetal(const MetalTarget& target, const std::string& source);

// False, and a failed Blob, everywhere but Windows.
bool isDxbcAvailable();
Blob compileDxbc(const std::string& source,
                 const std::string& entry,
                 const char* profile,
                 Fxc::Optimization optimization,
                 const Vector<ShaderDefine>& defines = {});

// Never valid anywhere but Windows.
class DxilCompiler
{
public:
    DxilCompiler(const FilePath& directory, Vector<std::string> arguments);
    ~DxilCompiler();

    DxilCompiler(const DxilCompiler&) = delete;
    DxilCompiler& operator=(const DxilCompiler&) = delete;

    bool isValid() const;
    std::string error() const;
    std::string version() const;

    Blob compile(const std::string& source,
                 const std::string& entry,
                 ShaderStage stage,
                 const Vector<ShaderDefine>& defines = {}) const;

private:
    struct Native;
    std::unique_ptr<Native> native;
};

// Empty where eacp-spirv is not built.
Vector<Spirv::Target> spirvTargets();
Blob compileSpirv(Spirv::Stage stage,
                  Spirv::Target target,
                  const std::string& source);
} // namespace eacp::GPU::ShaderCompiler::Detail
