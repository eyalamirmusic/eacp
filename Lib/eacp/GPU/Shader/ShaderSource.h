#pragma once

#include "../Common.h"

namespace eacp::GPU
{
enum class ShaderBackend
{
    Metal,
    DirectX,
    Vulkan,
    WebGPU
};

enum class ShaderStage
{
    Vertex,
    Fragment,
    Compute
};

// Unset means the stock shape for the dispatch's rank: 64, 8x8 or 4x4x4.
struct ThreadGroupShape
{
    bool isSet() const;
    int threadCount() const;

    int x = 0;
    int y = 1;
    int z = 1;
};

// A dialect the shader was not written in stays empty.
struct ShaderDialects
{
    std::string msl;
    std::string hlsl;
    std::string glsl;
    std::string wgsl;
};

struct ShaderSource
{
    static ShaderSource msl(std::string sourceToUse);

    static ShaderSource hlsl(std::string sourceToUse);

    // Both stages share one string behind #ifdef EACP_VERTEX / EACP_FRAGMENT.
    static ShaderSource glsl(std::string sourceToUse);

    // Every resource in @group(0).
    static ShaderSource wgsl(std::string sourceToUse);

    // MSL on Apple, HLSL on Windows, GLSL on Linux and Android, WGSL on the web.
    static ShaderSource native(ShaderDialects dialects);

    ShaderSource& withVertex(std::string entry);

    // An empty entry makes a vertex-only source, with no fragment stage.
    ShaderSource& withFragment(std::string entry);

    ShaderSource& withCompute(std::string entry);

    bool isCompute() const;

    bool hasFragment() const;

    ShaderSource& withThreadGroup(ThreadGroupShape shape);

    // For a hand-written source that declares pipeline-overridable constants.
    ShaderSource& withPipelineConstants();

    ShaderBackend backend = ShaderBackend::Metal;
    std::string source;

    // For messages only; not part of Precompiled::keyFor.
    std::string name;
    std::string vertexEntry = "vertexMain";
    std::string fragmentEntry = "fragmentMain";
    std::string computeEntry;
    ThreadGroupShape threadGroup;
    bool hasPipelineConstants = false;

    // Set by a hand-written source that declares an inline ray query.
    bool usesRayQueries = false;
};
} // namespace eacp::GPU
