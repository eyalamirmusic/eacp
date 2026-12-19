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

std::string formatWgslFloatLiteral(float value, bool half);
inline constexpr auto wgslRuntimeBitsHelper = std::string_view {"eacpRuntimeBits"};

std::string_view getHalfLiteralSuffix(Backend backend);

// Empty for perspective at the centre.
std::string_view getMetalInterpolation(Interpolation interpolation);

std::string_view getInterpolationTypeQualifier(Backend backend,
                                               InterpolationType type);
std::string_view getSamplingQualifier(InterpolationSampling sampling);
std::string getAttributeSemantic(Backend backend, int index);

std::string
    getVaryingSemantic(Backend backend, int index, Interpolation interpolation);

std::string_view getPositionSemantic(Backend backend);

std::string getInterpolationQualifier(Backend backend, Interpolation interpolation);

std::string getLocationLayout(int index);

std::string getAttributeName(Backend backend, int slot);
std::string getVaryingName(Backend backend, int index);

// Whether HLSL rounds this node's f16 result through f16 bits where computed.
bool isRoundedToHalf(const Expr& expr);

// eacpRoundHalf2x4 for a float2x4.
std::string getRoundHalfFunction(ValueType type);

std::string getCallName(Backend backend, const std::string& name);

// eacpErf_float2 for eacpErf of a float2; empty for a call that is not one.
std::string getWgslTypedHelperName(const std::string& name, ValueType argument);
bool isWgslTypedHelper(const std::string& name, ValueType argument);

std::string getWgslMatrixDivideName(ValueType matrix);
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

constexpr std::string_view getIndexOffsetSuffix(Backend backend)
{
    return backend == Backend::WebGPU ? "" : "u";
}
} // namespace eacp::GPU::ShaderEmission
