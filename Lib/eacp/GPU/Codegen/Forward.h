#pragma once

#include <functional>

// Names from the shader codegen layer, for headers that mention them without
// needing the EDSL itself.

namespace eacp::GPU
{
class ShaderGraph;
class ShaderBuilder;
class ShaderProgram;
class ComputeKernel;
class ComputeProgram;

struct Float;
struct Float2;
struct Float3;
struct Float4;
struct UInt;
struct UInt2;
struct UInt3;
struct UInt4;
struct Int;
struct Int2;
struct Int3;
struct Int4;
struct Bool;
struct Bool2;
struct Bool3;
struct Bool4;
struct Float2x2;
struct Float3x3;
struct Float4x4;
struct Float2x3;
struct Float2x4;
struct Float3x2;
struct Float3x4;
struct Float4x2;
struct Float4x3;
struct Half;
struct Half2;
struct Half3;
struct Half4;
struct Half2x2;
struct Half3x3;
struct Half4x4;
struct Half2x3;
struct Half2x4;
struct Half3x2;
struct Half3x4;
struct Half4x2;
struct Half4x3;
struct HalfInputBuffer;
struct HalfOutputBuffer;

template <typename Signature>
struct ShaderFunction;

class OverrideValues;

// How a module hands over a shader whose program type is nested in a .cpp.
using ShaderGraphVisitor = std::function<void(const ShaderGraph&)>;

// A shader with one set of its override values, empty for the defaults: what a
// shader set shows the build, which precompiles D3D12 once per set.
using ShaderVariantVisitor =
    std::function<void(const ShaderGraph&, const OverrideValues&)>;
} // namespace eacp::GPU
