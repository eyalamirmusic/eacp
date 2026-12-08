#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

// The built-in calls a graph records by name (an ExprKind::Call's text), and
// what the emitters and the CPU executor need to know of each. A conversion
// (a call under a type's name) and a bitcast (as_type<...>) are not here: they
// are recognised by their shape.

namespace eacp::GPU
{
enum class Builtin : std::uint8_t
{
    Sin,
    Cos,
    Tan,
    Asin,
    Acos,
    Atan,
    Sinh,
    Cosh,
    Tanh,
    Asinh,
    Acosh,
    Atanh,
    Exp,
    Exp2,
    Log,
    Log2,
    Log10,
    Sqrt,
    Rsqrt,
    Floor,
    Ceil,
    Trunc,
    Round,
    Fract,
    Sign,
    Abs,
    Min,
    Max,
    Pow,
    Atan2,
    Step,
    Clamp,
    Mix,
    Smoothstep,
    Fma,
    Dot,
    Length,
    Distance,
    Normalize,
    Cross,
    Reflect,
    Refract,
    FaceForward,
    Transpose,
    Determinant,
    All,
    Any,
    Dfdx,
    Dfdy,
    Fwidth,
    Erf,
    Erfc,
    SaturatingTanh,
    QuantizeToF16,
    CountOneBits,
    ReverseBits,
    CountLeadingZeros,
    CountTrailingZeros,
    FirstLeadingBit,
    FirstTrailingBit,
    ExtractBits,
    InsertBits,
    UnpackHalf2,
    PackHalf2,
    ReadHalf,
    UnpackBFloat16x2,
    PackBFloat16x2,
    ReadBFloat16,
    ReadInt8,
    ReadUInt8,
    UnpackInt8x4,
    UnpackUInt8x4,
    UnpackInt4x4,
    UnpackUInt4x4,
    PackInt8x4,
    PackUInt8x4,
    PackUnorm8x4,
    PackSnorm8x4,
    PackUnorm16x2,
    PackSnorm16x2,
    UnpackUnorm8x4,
    UnpackSnorm8x4,
    UnpackUnorm16x2,
    UnpackSnorm16x2
};

// What kind of function a builtin is, which is how the CPU executor decodes it.
enum class BuiltinForm : std::uint8_t
{
    // A function of one float vector, componentwise.
    Math,
    Absolute,
    MinMax,

    // Componentwise over float vectors, a scalar argument widened.
    Broadcast,

    // Over float vectors as wholes.
    Geometric,
    MatrixFunction,
    BoolReduction,

    // Only a fragment shader has these.
    Derivative,

    // eacp's own helpers: per component at any float width, over the
    // integers at any width, or of the one signature the shader defines.
    ComponentHelper,
    BitHelper,
    PackedHelper
};

namespace BuiltinTraits
{
enum : std::uint8_t
{
    none = 0,

    // An f16 result already a half of the arguments, which HLSL leaves
    // unrounded (isRoundedToHalf).
    halfExact = 1 << 0,

    // GLSL takes a scalar beside a vector only in a few trailing positions, so
    // the scalar arguments of these are widened; MSL's fma takes one type
    // throughout. HLSL promotes a scalar itself.
    glslWidensScalars = 1 << 1,
    metalWidensScalars = 1 << 2,

    // WGSL has no overloading, so these are helpers defined once per argument
    // type and named after it (getWgslTypedHelperName).
    wgslTypedHelper = 1 << 3,

    // WGSL's own function on an unsigned argument, but a typed helper as
    // above on a signed one.
    wgslSignedTypedHelper = 1 << 4
};
} // namespace BuiltinTraits

// A dialect's name for the builtin, where it is not the canonical one.
struct BuiltinSpellings
{
    std::string_view metal = {};
    std::string_view hlsl = {};
    std::string_view glsl = {};
    std::string_view wgsl = {};
};

struct BuiltinInfo
{
    Builtin id;
    std::string_view name;
    int arguments;
    BuiltinForm form;
    std::uint8_t traits = BuiltinTraits::none;
    BuiltinSpellings spellings = {};
};

inline constexpr auto builtinCount =
    static_cast<std::size_t>(Builtin::UnpackSnorm16x2) + 1;

// HLSL's fma is double-only; mad is its float multiply-add. The inverse
// hyperbolics are helpers there (ShaderHelpers.cpp); Metal's own asinh, under
// the fast math its library compiles with, cancels for a negative argument, so
// it is a helper there too. GLSL has no log10.
//
// Most of eacp's bit and packing helpers are WGSL's own functions under their
// own names. Chrome on Metal lowers WGSL's asinh to Metal's, so it is a helper
// on WGSL too; the normalized packs stay helpers there, as Chrome on Metal
// rounds them differently from WGSL's formula (ShaderWgslHelpers.cpp), and so
// is a signed extractBits, whose count of zero gives -1 for a negative value
// there rather than 0.
inline constexpr auto builtinTable = []
{
    using namespace BuiltinTraits;
    using enum Builtin;
    using enum BuiltinForm;

    constexpr auto exact = halfExact;
    constexpr auto genType = glslWidensScalars;
    constexpr auto typed = wgslTypedHelper;
    constexpr auto signedTyped = wgslSignedTypedHelper;
    constexpr auto wgsl = [](std::string_view name)
    { return BuiltinSpellings {.wgsl = name}; };

    return std::array<BuiltinInfo, builtinCount> {{
        {Sin, "sin", 1, Math},
        {Cos, "cos", 1, Math},
        {Tan, "tan", 1, Math},
        {Asin, "asin", 1, Math},
        {Acos, "acos", 1, Math},
        {Atan, "atan", 1, Math},
        {Sinh, "sinh", 1, Math},
        {Cosh, "cosh", 1, Math},
        {Tanh, "tanh", 1, Math},
        {Asinh,
         "asinh",
         1,
         Math,
         typed,
         {.metal = "eacpAsinh", .hlsl = "eacpAsinh", .wgsl = "eacpAsinh"}},
        {Acosh, "acosh", 1, Math, none, {.hlsl = "eacpAcosh"}},
        {Atanh, "atanh", 1, Math, none, {.hlsl = "eacpAtanh"}},
        {Exp, "exp", 1, Math},
        {Exp2, "exp2", 1, Math},
        {Log, "log", 1, Math},
        {Log2, "log2", 1, Math},
        {Log10, "log10", 1, Math, typed, {.glsl = "eacpLog10", .wgsl = "eacpLog10"}},
        {Sqrt, "sqrt", 1, Math},
        {Rsqrt,
         "rsqrt",
         1,
         Math,
         none,
         {.glsl = "inversesqrt", .wgsl = "inverseSqrt"}},
        {Floor, "floor", 1, Math, exact},
        {Ceil, "ceil", 1, Math, exact},
        {Trunc, "trunc", 1, Math, exact},
        {Round, "round", 1, Math, exact},
        {Fract, "fract", 1, Math, none, {.hlsl = "frac"}},
        {Sign, "sign", 1, Math, exact},
        {Abs, "abs", 1, Absolute, exact},
        {Min, "min", 2, MinMax, exact | genType},
        {Max, "max", 2, MinMax, exact | genType},
        {Pow, "pow", 2, Broadcast, genType},
        {Atan2, "atan2", 2, Broadcast, genType, {.glsl = "atan"}},
        {Step, "step", 2, Broadcast, genType},
        {Clamp, "clamp", 3, Broadcast, exact | genType},
        {Mix, "mix", 3, Broadcast, genType, {.hlsl = "lerp"}},
        {Smoothstep, "smoothstep", 3, Broadcast, genType},
        {Fma, "fma", 3, Broadcast, genType | metalWidensScalars, {.hlsl = "mad"}},
        {Dot, "dot", 2, Geometric},
        {Length, "length", 1, Geometric},
        {Distance, "distance", 2, Geometric},
        {Normalize, "normalize", 1, Geometric},
        {Cross, "cross", 2, Geometric},
        {Reflect, "reflect", 2, Geometric},
        {Refract, "refract", 3, Geometric},
        {FaceForward, "faceforward", 3, Geometric, none, {.wgsl = "faceForward"}},
        {Transpose, "transpose", 1, MatrixFunction, exact},
        {Determinant, "determinant", 1, MatrixFunction},
        {All, "all", 1, BoolReduction},
        {Any, "any", 1, BoolReduction},
        {Dfdx,
         "dfdx",
         1,
         Derivative,
         none,
         {.hlsl = "ddx", .glsl = "dFdx", .wgsl = "dpdx"}},
        {Dfdy,
         "dfdy",
         1,
         Derivative,
         none,
         {.hlsl = "ddy", .glsl = "dFdy", .wgsl = "dpdy"}},
        {Fwidth, "fwidth", 1, Derivative},
        {Erf, "eacpErf", 1, ComponentHelper, typed},
        {Erfc, "eacpErfc", 1, ComponentHelper, typed},
        {SaturatingTanh, "eacpSaturatingTanh", 1, ComponentHelper, typed},
        {QuantizeToF16,
         "eacpQuantizeToF16",
         1,
         ComponentHelper,
         none,
         wgsl("quantizeToF16")},
        {CountOneBits, "eacpCountOneBits", 1, BitHelper, none, wgsl("countOneBits")},
        {ReverseBits, "eacpReverseBits", 1, BitHelper, none, wgsl("reverseBits")},
        {CountLeadingZeros,
         "eacpCountLeadingZeros",
         1,
         BitHelper,
         none,
         wgsl("countLeadingZeros")},
        {CountTrailingZeros,
         "eacpCountTrailingZeros",
         1,
         BitHelper,
         none,
         wgsl("countTrailingZeros")},
        {FirstLeadingBit,
         "eacpFirstLeadingBit",
         1,
         BitHelper,
         none,
         wgsl("firstLeadingBit")},
        {FirstTrailingBit,
         "eacpFirstTrailingBit",
         1,
         BitHelper,
         none,
         wgsl("firstTrailingBit")},
        {ExtractBits,
         "eacpExtractBits",
         3,
         BitHelper,
         signedTyped,
         wgsl("extractBits")},
        {InsertBits, "eacpInsertBits", 4, BitHelper, none, wgsl("insertBits")},
        {UnpackHalf2,
         "eacpUnpackHalf2",
         1,
         PackedHelper,
         none,
         wgsl("unpack2x16float")},
        {PackHalf2, "eacpPackHalf2", 1, PackedHelper, none, wgsl("pack2x16float")},
        {ReadHalf, "eacpReadHalf", 2, PackedHelper},
        {UnpackBFloat16x2, "eacpUnpackBFloat16x2", 1, PackedHelper},
        {PackBFloat16x2, "eacpPackBFloat16x2", 1, PackedHelper},
        {ReadBFloat16, "eacpReadBFloat16", 2, PackedHelper},
        {ReadInt8, "eacpReadInt8", 2, PackedHelper},
        {ReadUInt8, "eacpReadUInt8", 2, PackedHelper},
        {UnpackInt8x4, "eacpUnpackInt8x4", 1, PackedHelper},
        {UnpackUInt8x4, "eacpUnpackUInt8x4", 1, PackedHelper},
        {UnpackInt4x4, "eacpUnpackInt4x4", 1, PackedHelper},
        {UnpackUInt4x4, "eacpUnpackUInt4x4", 1, PackedHelper},
        {PackInt8x4, "eacpPackInt8x4", 1, PackedHelper},
        {PackUInt8x4, "eacpPackUInt8x4", 1, PackedHelper},
        {PackUnorm8x4, "eacpPackUnorm8x4", 1, PackedHelper},
        {PackSnorm8x4, "eacpPackSnorm8x4", 1, PackedHelper},
        {PackUnorm16x2, "eacpPackUnorm16x2", 1, PackedHelper},
        {PackSnorm16x2, "eacpPackSnorm16x2", 1, PackedHelper},
        {UnpackUnorm8x4, "eacpUnpackUnorm8x4", 1, PackedHelper},
        {UnpackSnorm8x4, "eacpUnpackSnorm8x4", 1, PackedHelper},
        {UnpackUnorm16x2, "eacpUnpackUnorm16x2", 1, PackedHelper},
        {UnpackSnorm16x2, "eacpUnpackSnorm16x2", 1, PackedHelper},
    }};
}();

constexpr bool isBuiltinTableInEnumOrder()
{
    for (auto index = 0; index < static_cast<int>(builtinTable.size()); ++index)
        if (builtinTable[index].id != static_cast<Builtin>(index)
            || builtinTable[index].name.empty())
            return false;

    return true;
}

static_assert(isBuiltinTableInEnumOrder());

constexpr const BuiltinInfo& getBuiltinInfo(Builtin id)
{
    return builtinTable[static_cast<std::size_t>(id)];
}

constexpr std::string_view getBuiltinName(Builtin id)
{
    return getBuiltinInfo(id).name;
}

// Null for a name that is no builtin's: a conversion, a bitcast, or a call
// the table does not know.
constexpr const BuiltinInfo* findBuiltin(std::string_view name)
{
    for (const auto& info: builtinTable)
        if (info.name == name)
            return &info;

    return nullptr;
}

constexpr bool hasBuiltinTrait(std::string_view name, std::uint8_t trait)
{
    const auto* info = findBuiltin(name);
    return info != nullptr && (info->traits & trait) != 0;
}

constexpr bool isBuiltinOfForm(const BuiltinInfo* info, BuiltinForm form)
{
    return info != nullptr && info->form == form;
}

constexpr bool isBuiltinOfForm(std::string_view name, BuiltinForm form)
{
    return isBuiltinOfForm(findBuiltin(name), form);
}
} // namespace eacp::GPU
