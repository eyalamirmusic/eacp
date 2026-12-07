#include "ShaderDialect.h"

#include "BuiltinCalls.h"

#include <eacp/Core/Utils/Format.h>

#include <algorithm>
#include <bit>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <span>
#include <string_view>

namespace eacp::GPU::ShaderEmission
{
// The n is for nan and inf.
constexpr auto floatLiteralMarkers = std::string_view {".en"};

std::string formatShaderFloatLiteral(float value)
{
    auto text = Strings::shortestRoundTrip(value);

    if (text.find_first_of(floatLiteralMarkers) == std::string::npos)
        text += ".0";

    return text;
}

std::string formatWgslFloatLiteral(float value, bool half)
{
    if (std::isfinite(value))
        return formatShaderFloatLiteral(value) + (half ? "h" : "");

    // Through a function, so the value is not a constant expression, which WGSL
    // refuses to evaluate to one that is not finite.
    auto bits = Strings::format("bitcast<f32>({}({}u))",
                                wgslRuntimeBitsHelper,
                                std::bit_cast<std::uint32_t>(value));

    return half ? Strings::format("f16({})", bits) : bits;
}

struct BuiltinRename
{
    std::string_view canonical;
    std::string_view renamed;
};

constexpr auto hlslPrefixRenames = Array<BuiltinRename, 2> {
    {"as_type<uint", "asuint"}, {"as_type<float", "asfloat"}};

constexpr auto glslPrefixRenames = Array<BuiltinRename, 2> {
    {"as_type<uint", "floatBitsToUint"}, {"as_type<float", "uintBitsToFloat"}};

constexpr auto bitcastPrefix = std::string_view {"as_type<"};

std::string_view findExactRename(std::span<const BuiltinRename> renames,
                                 const std::string& name)
{
    for (const auto& rename: renames)
        if (name == rename.canonical)
            return rename.renamed;

    return {};
}

std::string_view findPrefixRename(std::span<const BuiltinRename> renames,
                                  const std::string& name)
{
    for (const auto& rename: renames)
        if (name.starts_with(rename.canonical))
            return rename.renamed;

    return {};
}

std::string_view findBuiltinSpelling(Backend backend, const std::string& name)
{
    const auto* builtin = findBuiltin(name);

    if (builtin == nullptr)
        return {};

    switch (backend)
    {
        case Backend::Metal:
            return builtin->spellings.metal;
        case Backend::DirectX:
            return builtin->spellings.hlsl;
        case Backend::Vulkan:
            return builtin->spellings.glsl;
        case Backend::WebGPU:
            return builtin->spellings.wgsl;
    }

    return {};
}

std::string_view findRename(Backend backend,
                            std::span<const BuiltinRename> prefixed,
                            const std::string& name)
{
    if (auto renamed = findBuiltinSpelling(backend, name); !renamed.empty())
        return renamed;

    return findPrefixRename(prefixed, name);
}

// A constructor-style cast is recorded as a call under the target's canonical
// type name, so float2(v) leaves as vec2(v).
std::string_view findDialectRename(Backend backend, const std::string& name)
{
    if (backend == Backend::DirectX)
    {
        if (const auto* spelling = hlslTypeNameFor(name); spelling != nullptr)
            return spelling;

        return findRename(backend, hlslPrefixRenames, name);
    }

    if (backend == Backend::Metal)
        return findBuiltinSpelling(backend, name);

    if (backend == Backend::WebGPU)
    {
        if (const auto* spelling = wgslTypeNameFor(name); spelling != nullptr)
            return spelling;

        return findBuiltinSpelling(backend, name);
    }

    if (const auto* spelling = glslTypeNameFor(name); spelling != nullptr)
        return spelling;

    return findRename(backend, glslPrefixRenames, name);
}

bool isRoundedToHalf(const Expr& expr)
{
    if (!isHalf(expr.type))
        return false;

    if (expr.kind == ExprKind::Binary || expr.kind == ExprKind::Mul)
        return true;

    return expr.kind == ExprKind::Call
           && !hasBuiltinTrait(expr.text, BuiltinTraits::halfExact);
}

std::string getRoundHalfFunction(ValueType type)
{
    if (!isMatrix(type))
        return "eacpRoundHalf";

    return Strings::format(
        "eacpRoundHalf{}x{}", matrixRows(type), matrixColumns(type));
}

// as_type<uint2>(x) is bitcast<vec2<u32>>(x).
std::string getWgslBitcastName(const std::string& name)
{
    auto target = name.substr(bitcastPrefix.size());

    if (!target.empty() && target.back() == '>')
        target.pop_back();

    const auto* spelling = wgslTypeNameFor(target);
    return Strings::format("bitcast<{}>", spelling != nullptr ? spelling : target);
}

bool isWgslTypedHelper(const std::string& name, ValueType argument)
{
    if (hasBuiltinTrait(name, BuiltinTraits::wgslTypedHelper))
        return true;

    return isSignedInteger(argument)
           && hasBuiltinTrait(name, BuiltinTraits::wgslSignedTypedHelper);
}

std::string getWgslTypedHelperName(const std::string& name, ValueType argument)
{
    if (!isWgslTypedHelper(name, argument))
        return {};

    auto renamed = findBuiltinSpelling(Backend::WebGPU, name);
    auto base = renamed.empty() ? name : std::string(renamed);
    return Strings::format("{}_{}", base, typeName(argument));
}

std::string getWgslMatrixDivideName(ValueType matrix)
{
    return Strings::format("eacpMatrixDivide_{}", typeName(matrix));
}

std::string getCallName(Backend backend, const std::string& name)
{
    if (backend == Backend::WebGPU && name.starts_with(bitcastPrefix))
        return getWgslBitcastName(name);

    if (auto renamed = findDialectRename(backend, name); !renamed.empty())
        return std::string(renamed);

    return name;
}

constexpr auto glslComparisonFunctions =
    Array<BuiltinRename, 6> {{"<", "lessThan"},
                             {"<=", "lessThanEqual"},
                             {">", "greaterThan"},
                             {">=", "greaterThanEqual"},
                             {"==", "equal"},
                             {"!=", "notEqual"}};

// GLSL reserves the comparison operators for scalars. Empty for an operator
// with no componentwise function.
std::string_view getGlslComparisonFunction(const std::string& op)
{
    return findExactRename(glslComparisonFunctions, op);
}

// One static sampler per sampling configuration, shared by every texture.
std::string getHlslSamplerName(const TextureSampling& sampling)
{
    return Strings::format("samplerConfig{}", samplingIndex(sampling));
}

std::string_view getVectorComponentSuffix(int component)
{
    assert(component >= 0 && component < 4
           && "eacp: a vector has no component past .w");

    constexpr auto lanes = Array<std::string_view, 4> {".x", ".y", ".z", ".w"};
    return lanes[component];
}

// packed_float4 rather than float4: a BufferRange may start at any four-byte
// offset, and float4 needs sixteen-byte alignment.
std::string_view getMetalPackedVectorType(ValueType type)
{
    constexpr auto floats = Array<std::string_view, 3> {
        "packed_float2", "packed_float3", "packed_float4"};
    constexpr auto uints =
        Array<std::string_view, 3> {"packed_uint2", "packed_uint3", "packed_uint4"};
    constexpr auto ints =
        Array<std::string_view, 3> {"packed_int2", "packed_int3", "packed_int4"};
    constexpr auto halves =
        Array<std::string_view, 3> {"packed_half2", "packed_half3", "packed_half4"};

    auto width = std::clamp(componentCount(type), 2, 4) - 2;

    if (isSignedInteger(type))
        return ints[width];

    if (isHalf(type))
        return halves[width];

    return isUnsignedInteger(type) ? uints[width] : floats[width];
}

std::string
    getIndexReference(std::string_view name, DispatchRank rank, int component)
{
    if (rank == DispatchRank::OneD || component == allComponents)
        return std::string(name);

    return Strings::format("{}{}", name, getComponentSuffix(component));
}

std::string wrapInParentheses(const std::string& expression)
{
    return Strings::format("({})", expression);
}

std::string_view getDialectTypeName(Backend backend, ValueType type)
{
    if (backend == Backend::Vulkan)
        return glslTypeName(type);

    if (backend == Backend::WebGPU)
        return wgslTypeName(type);

    return backend == Backend::DirectX ? hlslTypeName(type) : typeName(type);
}

std::string_view getHalfLiteralSuffix(Backend backend)
{
    if (backend == Backend::Metal || backend == Backend::WebGPU)
        return "h";

    return backend == Backend::Vulkan ? "hf" : "";
}

std::string_view getMetalInterpolation(Interpolation interpolation)
{
    if (interpolation.type == InterpolationType::Flat)
        return " [[flat]]";

    const auto linear = interpolation.type == InterpolationType::Linear;

    switch (interpolation.sampling)
    {
        case InterpolationSampling::Centroid:
            return linear ? " [[centroid_no_perspective]]"
                          : " [[centroid_perspective]]";
        case InterpolationSampling::Sample:
            return linear ? " [[sample_no_perspective]]" : " [[sample_perspective]]";
        default:
            return linear ? " [[center_no_perspective]]" : std::string_view {};
    }
}

std::string_view getInterpolationTypeQualifier(Backend backend,
                                               InterpolationType type)
{
    if (type == InterpolationType::Flat)
        return backend == Backend::Vulkan ? "flat " : "nointerpolation ";

    return type == InterpolationType::Linear ? "noperspective " : "";
}

std::string_view getSamplingQualifier(InterpolationSampling sampling)
{
    if (sampling == InterpolationSampling::Centroid)
        return "centroid ";

    return sampling == InterpolationSampling::Sample ? "sample " : "";
}

std::string getAttributeSemantic(Backend backend, int index)
{
    if (backend == Backend::Vulkan)
        return {};

    if (backend == Backend::Metal)
        return Strings::format(" [[attribute({})]]", index);

    return Strings::format(" : TEXCOORD{}", index);
}

std::string
    getVaryingSemantic(Backend backend, int index, Interpolation interpolation)
{
    if (backend == Backend::Metal)
        return std::string {getMetalInterpolation(interpolation)};

    if (backend != Backend::DirectX)
        return {};

    return Strings::format(" : TEXCOORD{}", index);
}

std::string_view getPositionSemantic(Backend backend)
{
    if (backend == Backend::Vulkan)
        return {};

    if (backend == Backend::Metal)
        return " [[position]]";

    return " : SV_Position";
}

std::string getInterpolationQualifier(Backend backend, Interpolation interpolation)
{
    if (backend == Backend::Metal)
        return {};

    return std::string {getInterpolationTypeQualifier(backend, interpolation.type)}
           + std::string {getSamplingQualifier(interpolation.sampling)};
}

std::string getLocationLayout(int index)
{
    return Strings::format("layout(location = {}) ", index);
}

std::string getAttributeName(Backend backend, int slot)
{
    if (backend == Backend::Vulkan)
        return Strings::format("attr{}", slot);

    return Strings::format("input.a{}", slot);
}

std::string getVaryingName(Backend backend, int index)
{
    if (backend == Backend::Vulkan)
        return Strings::format("vary{}", index);

    return Strings::format("input.v{}", index);
}

std::string_view getComponentSuffix(int component)
{
    if (component == 0)
        return ".x";

    return component == 1 ? ".y" : ".z";
}

std::string_view getGridExtentName(int component)
{
    if (component == 0)
        return "width";

    return component == 1 ? "height" : "depth";
}

int getGridExtentCount(DispatchRank rank)
{
    if (rank == DispatchRank::OneD)
        return 1;

    return rank == DispatchRank::TwoD ? 2 : 3;
}

std::string_view getIndexSwizzle(DispatchRank rank)
{
    if (rank == DispatchRank::OneD)
        return ".x";

    return rank == DispatchRank::TwoD ? ".xy" : ".xyz";
}
} // namespace eacp::GPU::ShaderEmission
