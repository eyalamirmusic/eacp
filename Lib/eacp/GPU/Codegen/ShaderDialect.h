#pragma once

#include "ShaderGraph.h"

#include <string>
#include <string_view>

namespace eacp::GPU::ShaderEmission
{
enum class Backend
{
    Metal,
    DirectX,
    Vulkan,
    WebGPU
};

std::string_view getDialectTypeName(Backend backend, ValueType type);
std::string formatShaderFloatLiteral(float value);

// WGSL has no spelling for an infinity or a NaN, so one is its bits, passed
// through the helper below.
std::string formatWgslFloatLiteral(float value, bool half);
inline constexpr auto wgslRuntimeBitsHelper = std::string_view {"eacpRuntimeBits"};

// What makes a float literal an f16 one: MSL's and WGSL's 0.5h, GLSL's 0.5hf
// (from GL_EXT_shader_explicit_arithmetic_types_float16). HLSL holds f16 in
// float, and the literal is already a value a half holds.
std::string_view getHalfLiteralSuffix(Backend backend);

// MSL's interpolation attribute, written after the member name; nothing for
// perspective at the centre, which is what a member is without one.
std::string_view getMetalInterpolation(Interpolation interpolation);

std::string_view getInterpolationTypeQualifier(Backend backend,
                                               InterpolationType type);
std::string_view getSamplingQualifier(InterpolationSampling sampling);
std::string getAttributeSemantic(Backend backend, int index);

// Metal writes the interpolation after the member name, as part of the semantic.
std::string
    getVaryingSemantic(Backend backend, int index, Interpolation interpolation);

std::string_view getPositionSemantic(Backend backend);

// HLSL's and GLSL's modifiers ahead of the member: the type's, then the
// sampling's, so `noperspective centroid` in both.
std::string getInterpolationQualifier(Backend backend, Interpolation interpolation);

std::string getLocationLayout(int index);

// GLSL names stage I/O attrN and varyN: aN and vN are taken by other locals.
std::string getAttributeName(Backend backend, int slot);
std::string getVaryingName(Backend backend, int index);

// Whether HLSL rounds a node's value to f16 where it is computed: HLSL holds a
// Half in float, so every arithmetic result of the f16 family - an operator, a
// product, a built-in, a conversion into it - goes to f16 bits and back,
// which is what makes it the value Metal's half and GLSL's float16_t hold. A
// built-in whose result is already a half of its arguments is left alone.
bool isRoundedToHalf(const Expr& expr);

// FXC converts a float4 to a float2x2 as readily as it passes it as a float4,
// so a matrix overload sharing the vectors' name makes their calls ambiguous:
// each matrix rounds under a name of its own, eacpRoundHalf2x4 for a float2x4.
std::string getRoundHalfFunction(ValueType type);

std::string getCallName(Backend backend, const std::string& name);

// WGSL has no overloading, so a helper defined per argument type is named after
// it: eacpErf_float2 for eacpErf of a float2. Empty for a call that is not one.
std::string getWgslTypedHelperName(const std::string& name, ValueType argument);
bool isWgslTypedHelper(const std::string& name);

// WGSL divides no matrix by a scalar, so it is a helper per matrix type that
// divides each column.
std::string getWgslMatrixDivideName(ValueType matrix);
bool isGenTypeCall(const std::string& name);
bool isMetalGenTypeCall(const std::string& name);
std::string_view getGlslComparisonFunction(const std::string& op);

std::string getHlslSamplerName(const TextureSampling& sampling);
std::string_view getComponentSuffix(int component);
std::string_view getVectorComponentSuffix(int component);
std::string_view getMetalPackedVectorType(ValueType type);

std::string
    getIndexReference(std::string_view name, DispatchRank rank, int component);

std::string_view getGridExtentName(int component);
int getGridExtentCount(DispatchRank rank);
std::string_view getIndexSwizzle(DispatchRank rank);

std::string wrapInParentheses(const std::string& expression);

// What follows the offset added to an index for the next element: an unsigned
// literal, which C-family dialects convert to the index's own type; WGSL
// converts nothing, so it takes a bare one, which becomes either.
constexpr std::string_view getIndexOffsetSuffix(Backend backend)
{
    return backend == Backend::WebGPU ? "" : "u";
}
} // namespace eacp::GPU::ShaderEmission
