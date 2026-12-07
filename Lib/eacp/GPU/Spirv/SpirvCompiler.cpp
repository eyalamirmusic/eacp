#include "SpirvCompiler.h"

#include <SPIRV/GlslangToSpv.h>
#include <glslang/Public/ResourceLimits.h>
#include <glslang/Public/ShaderLang.h>

namespace eacp::GPU::Spirv
{
bool CompileResult::succeeded() const
{
    return !words.empty();
}

namespace
{
constexpr auto glslVersion = 450;

// glslang's "input semantics version", not a GLSL version: 100 is the only
// value its GLSL front end recognises.
constexpr auto inputSemanticsVersion = 100;

EShLanguage toLanguage(Stage stage)
{
    switch (stage)
    {
        case Stage::Fragment:
            return EShLangFragment;
        case Stage::Compute:
            return EShLangCompute;
        case Stage::Vertex:
            break;
    }

    return EShLangVertex;
}

// A preamble is processed before the source without shifting its line numbers.
const char* stagePreamble(Stage stage)
{
    switch (stage)
    {
        case Stage::Vertex:
            return "#define EACP_VERTEX 1\n";
        case Stage::Fragment:
            return "#define EACP_FRAGMENT 1\n";
        case Stage::Compute:
            break;
    }

    return "";
}

// The column beside the line in every diagnostic (`0:12:5:`), which is what
// a ShaderLibrary's compilation info reads; it changes only the log's text.
EShMessages spirvMessages()
{
    return static_cast<EShMessages>(EShMsgSpvRules | EShMsgVulkanRules
                                    | EShMsgDisplayErrorColumn);
}

void appendTo(std::string& log, const char* text)
{
    if (text == nullptr || *text == '\0')
        return;

    log += text;

    if (log.back() != '\n')
        log += '\n';
}

// Never finalized: FinalizeProcess frees the symbol tables under any thread
// still inside glslang.
void initializeGlslang()
{
    [[maybe_unused]] static const auto initialised = []
    {
        glslang::InitializeProcess();
        return true;
    }();
}

glslang::EShTargetClientVersion clientVersion(Target target)
{
    return target == Target::vulkan13Spirv16 ? glslang::EShTargetVulkan_1_3
                                             : glslang::EShTargetVulkan_1_1;
}

glslang::EShTargetLanguageVersion spirvVersion(Target target)
{
    switch (target)
    {
        case Target::vulkan11Spirv13:
            return glslang::EShTargetSpv_1_3;
        case Target::vulkan11Spirv14:
            return glslang::EShTargetSpv_1_4;
        case Target::vulkan13Spirv16:
            break;
    }

    return glslang::EShTargetSpv_1_6;
}

std::string warmUpSource()
{
    return "#version 450\n"
           "layout(local_size_x = 1) in;\n"
           "void main() {}\n";
}
} // namespace

CompileResult compileGlsl(Stage stage, const std::string& source, Target target)
{
    initializeGlslang();

    auto result = CompileResult {};

    const auto language = toLanguage(stage);
    auto shader = glslang::TShader {language};

    const auto* text = source.c_str();
    shader.setStrings(&text, 1);
    shader.setPreamble(stagePreamble(stage));
    shader.setEntryPoint("main");
    shader.setEnvInput(glslang::EShSourceGlsl,
                       language,
                       glslang::EShClientVulkan,
                       inputSemanticsVersion);
    shader.setEnvClient(glslang::EShClientVulkan, clientVersion(target));
    shader.setEnvTarget(glslang::EShTargetSpv, spirvVersion(target));

    const auto parsed =
        shader.parse(GetDefaultResources(), glslVersion, false, spirvMessages());

    // A successful parse's log is its warnings.
    appendTo(result.log, shader.getInfoLog());

    if (!parsed)
    {
        appendTo(result.log, shader.getInfoDebugLog());
        return result;
    }

    auto program = glslang::TProgram {};
    program.addShader(&shader);

    const auto linked = program.link(spirvMessages());
    appendTo(result.log, program.getInfoLog());

    if (!linked)
    {
        appendTo(result.log, program.getInfoDebugLog());
        return result;
    }

    auto logger = spv::SpvBuildLogger {};
    auto options = glslang::SpvOptions {};
    options.disableOptimizer = true;

    auto words = std::vector<unsigned int> {};
    glslang::GlslangToSpv(
        *program.getIntermediate(language), words, &logger, &options);

    appendTo(result.log, logger.getAllMessages().c_str());

    result.words.reserve(words.size());

    for (auto word: words)
        result.words.add(word);

    return result;
}

void warmUp()
{
    [[maybe_unused]] static const auto warmedUp = []
    {
        compileGlsl(Stage::Compute, warmUpSource());
        return true;
    }();
}
} // namespace eacp::GPU::Spirv
