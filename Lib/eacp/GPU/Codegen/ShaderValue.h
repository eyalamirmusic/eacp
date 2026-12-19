#pragma once

#include "Forward.h"
#include "ShaderGraph.h"
#include "ShaderTypes.h"

#include <cassert>
#include <concepts>
#include <initializer_list>
#include <numbers>
#include <type_traits>
#include <utility>

namespace eacp::GPU
{
namespace detail
{
struct ValueHandle
{
    template <typename Result>
    Result swizzle(ValueType type, const char* components) const
    {
        auto result = Result {};
        result.graph = graph;
        result.node = graph->addSwizzle(type, node, components);
        return result;
    }

    ShaderGraph* graph = nullptr;
    int node = -1;
};

constexpr int componentIndex(char component)
{
    switch (component)
    {
        case 'x':
            return 0;
        case 'y':
            return 1;
        case 'z':
            return 2;
        default:
            return 3;
    }
}

constexpr bool spellableAt(int width, const char* components)
{
    for (const auto* at = components; *at != '\0'; ++at)
        if (componentIndex(*at) >= width)
            return false;

    return true;
}

#include "SwizzleGrid.h"

template <typename One,
          typename Two,
          typename Three,
          typename Four,
          ValueType OneType,
          ValueType TwoType,
          ValueType ThreeType,
          ValueType FourType>
struct Family
{
    using Component = One;
    using Pair = Two;
    using Triple = Three;
    using Quad = Four;

    static constexpr ValueType componentType = OneType;
    static constexpr ValueType pairType = TwoType;
    static constexpr ValueType tripleType = ThreeType;
    static constexpr ValueType quadType = FourType;
};

using Floats = Family<Float,
                      Float2,
                      Float3,
                      Float4,
                      ValueType::Float,
                      ValueType::Float2,
                      ValueType::Float3,
                      ValueType::Float4>;

using UInts = Family<UInt,
                     UInt2,
                     UInt3,
                     UInt4,
                     ValueType::UInt,
                     ValueType::UInt2,
                     ValueType::UInt3,
                     ValueType::UInt4>;

using Ints = Family<Int,
                    Int2,
                    Int3,
                    Int4,
                    ValueType::Int,
                    ValueType::Int2,
                    ValueType::Int3,
                    ValueType::Int4>;

using Bools = Family<Bool,
                     Bool2,
                     Bool3,
                     Bool4,
                     ValueType::Bool,
                     ValueType::Bool2,
                     ValueType::Bool3,
                     ValueType::Bool4>;

using Halves = Family<Half,
                      Half2,
                      Half3,
                      Half4,
                      ValueType::Half,
                      ValueType::Half2,
                      ValueType::Half3,
                      ValueType::Half4>;

#define EACP_DECLARE_SWIZZLE_1(a)                                                   \
    typename Group::Component a() const                                             \
        requires(spellableAt(Width, #a));

#define EACP_DECLARE_SWIZZLE_2(a, b)                                                \
    typename Group::Pair a##b() const                                               \
        requires(spellableAt(Width, #a #b));

#define EACP_DECLARE_SWIZZLE_3(a, b, c)                                             \
    typename Group::Triple a##b##c() const                                          \
        requires(spellableAt(Width, #a #b #c));

#define EACP_DECLARE_SWIZZLE_4(a, b, c, d)                                          \
    typename Group::Quad a##b##c##d() const                                         \
        requires(spellableAt(Width, #a #b #c #d));

template <typename Group, int Width>
struct Swizzles : ValueHandle
{
    EACP_SWIZZLES(EACP_DECLARE_SWIZZLE_1,
                  EACP_DECLARE_SWIZZLE_2,
                  EACP_DECLARE_SWIZZLE_3,
                  EACP_DECLARE_SWIZZLE_4)
};

#undef EACP_DECLARE_SWIZZLE_1
#undef EACP_DECLARE_SWIZZLE_2
#undef EACP_DECLARE_SWIZZLE_3
#undef EACP_DECLARE_SWIZZLE_4
#undef EACP_SWIZZLES
#undef EACP_SWIZZLE_PAIR_ROW
#undef EACP_SWIZZLE_TRIPLE_COLUMN
#undef EACP_SWIZZLE_TRIPLE_ROW
#undef EACP_SWIZZLE_QUAD_ELEMENT
#undef EACP_SWIZZLE_QUAD_COLUMN
#undef EACP_SWIZZLE_QUAD_ROW
} // namespace detail

struct Float : detail::ValueHandle
{
};

struct UInt : detail::ValueHandle
{
};

struct Int : detail::ValueHandle
{
};

struct Bool : detail::ValueHandle
{
};

struct Float2 : detail::Swizzles<detail::Floats, 2>
{
};

struct Float3 : detail::Swizzles<detail::Floats, 3>
{
};

struct Float4 : detail::Swizzles<detail::Floats, 4>
{
};

struct UInt2 : detail::Swizzles<detail::UInts, 2>
{
};

struct UInt3 : detail::Swizzles<detail::UInts, 3>
{
};

struct UInt4 : detail::Swizzles<detail::UInts, 4>
{
};

struct Int2 : detail::Swizzles<detail::Ints, 2>
{
};

struct Int3 : detail::Swizzles<detail::Ints, 3>
{
};

struct Int4 : detail::Swizzles<detail::Ints, 4>
{
};

struct Bool2 : detail::Swizzles<detail::Bools, 2>
{
};

struct Bool3 : detail::Swizzles<detail::Bools, 3>
{
};

struct Bool4 : detail::Swizzles<detail::Bools, 4>
{
};

// WGSL's f16, refused without Device::supportsShaderFloat16(). Never mixes with a
// Float in one operation: cross with toHalf() and toFloat().
struct Half : detail::ValueHandle
{
};

struct Half2 : detail::Swizzles<detail::Halves, 2>
{
};

struct Half3 : detail::Swizzles<detail::Halves, 3>
{
};

struct Half4 : detail::Swizzles<detail::Halves, 4>
{
};

namespace detail
{
template <int Width, bool IsHalf = false>
struct FloatVectorOfWidth;

template <>
struct FloatVectorOfWidth<2>
{
    using type = Float2;
};

template <>
struct FloatVectorOfWidth<3>
{
    using type = Float3;
};

template <>
struct FloatVectorOfWidth<4>
{
    using type = Float4;
};

template <>
struct FloatVectorOfWidth<2, true>
{
    using type = Half2;
};

template <>
struct FloatVectorOfWidth<3, true>
{
    using type = Half3;
};

template <>
struct FloatVectorOfWidth<4, true>
{
    using type = Half4;
};

// Column-major: Columns columns, each a vector of Rows.
template <int Columns, int Rows, bool IsHalf = false>
struct MatrixHandle : ValueHandle
{
    static constexpr int columns = Columns;
    static constexpr int rows = Rows;
    static constexpr bool isHalf = IsHalf;
    using Column = typename FloatVectorOfWidth<Rows, IsHalf>::type;

    // A literal index is checked; an Int or a UInt is clamped into the columns.
    Column operator[](const Int& index) const { return columnAt(index.node); }
    Column operator[](const UInt& index) const { return columnAt(index.node); }

    Column operator[](int index) const
    {
        assert(index >= 0 && index < Columns
               && "eacp: a matrix has no column at that index");
        return columnAt(graph->addIntConstant(index));
    }

    Column columnAt(int indexNode) const
    {
        auto result = Column {};
        result.graph = graph;
        result.node = graph->addMatrixColumn(node, indexNode);
        return result;
    }
};
} // namespace detail

// WGSL's matCxR: a Float2x3 is two Float3 columns.
struct Float2x2 : detail::MatrixHandle<2, 2>
{
};

struct Float3x3 : detail::MatrixHandle<3, 3>
{
};

struct Float4x4 : detail::MatrixHandle<4, 4>
{
};

struct Float2x3 : detail::MatrixHandle<2, 3>
{
};

struct Float2x4 : detail::MatrixHandle<2, 4>
{
};

struct Float3x2 : detail::MatrixHandle<3, 2>
{
};

struct Float3x4 : detail::MatrixHandle<3, 4>
{
};

struct Float4x2 : detail::MatrixHandle<4, 2>
{
};

struct Float4x3 : detail::MatrixHandle<4, 3>
{
};

// WGSL's matCxR<f16>. None crosses as a uniform.
struct Half2x2 : detail::MatrixHandle<2, 2, true>
{
};

struct Half3x3 : detail::MatrixHandle<3, 3, true>
{
};

struct Half4x4 : detail::MatrixHandle<4, 4, true>
{
};

struct Half2x3 : detail::MatrixHandle<2, 3, true>
{
};

struct Half2x4 : detail::MatrixHandle<2, 4, true>
{
};

struct Half3x2 : detail::MatrixHandle<3, 2, true>
{
};

struct Half3x4 : detail::MatrixHandle<3, 4, true>
{
};

struct Half4x2 : detail::MatrixHandle<4, 2, true>
{
};

struct Half4x3 : detail::MatrixHandle<4, 3, true>
{
};

namespace detail
{
template <int Columns, int Rows, bool IsHalf = false>
struct MatrixOfShape;

#define EACP_MATRIX_SHAPE(Matrix, Columns, Rows, IsHalf)                            \
    template <>                                                                     \
    struct MatrixOfShape<Columns, Rows, IsHalf>                                     \
    {                                                                               \
        using type = Matrix;                                                        \
    };

EACP_MATRIX_SHAPE(Float2x2, 2, 2, false)
EACP_MATRIX_SHAPE(Float3x3, 3, 3, false)
EACP_MATRIX_SHAPE(Float4x4, 4, 4, false)
EACP_MATRIX_SHAPE(Float2x3, 2, 3, false)
EACP_MATRIX_SHAPE(Float2x4, 2, 4, false)
EACP_MATRIX_SHAPE(Float3x2, 3, 2, false)
EACP_MATRIX_SHAPE(Float3x4, 3, 4, false)
EACP_MATRIX_SHAPE(Float4x2, 4, 2, false)
EACP_MATRIX_SHAPE(Float4x3, 4, 3, false)
EACP_MATRIX_SHAPE(Half2x2, 2, 2, true)
EACP_MATRIX_SHAPE(Half3x3, 3, 3, true)
EACP_MATRIX_SHAPE(Half4x4, 4, 4, true)
EACP_MATRIX_SHAPE(Half2x3, 2, 3, true)
EACP_MATRIX_SHAPE(Half2x4, 2, 4, true)
EACP_MATRIX_SHAPE(Half3x2, 3, 2, true)
EACP_MATRIX_SHAPE(Half3x4, 3, 4, true)
EACP_MATRIX_SHAPE(Half4x2, 4, 2, true)
EACP_MATRIX_SHAPE(Half4x3, 4, 3, true)

#undef EACP_MATRIX_SHAPE
} // namespace detail

template <int Columns, int Rows>
using MatrixOf = typename detail::MatrixOfShape<Columns, Rows>::type;

template <int Columns, int Rows>
using HalfMatrixOf = typename detail::MatrixOfShape<Columns, Rows, true>::type;

template <int Columns, int Rows, bool IsHalf>
using MatrixOfFamily = typename detail::MatrixOfShape<Columns, Rows, IsHalf>::type;

template <int Width>
using FloatVectorOf = typename detail::FloatVectorOfWidth<Width>::type;

template <int Width>
using HalfVectorOf = typename detail::FloatVectorOfWidth<Width, true>::type;

template <int Width, bool IsHalf>
using VectorOfFamily = typename detail::FloatVectorOfWidth<Width, IsHalf>::type;

template <typename T>
concept ShaderMatrixLike = requires {
    T::columns;
    T::rows;
    T::isHalf;
} && std::derived_from<T, detail::MatrixHandle<T::columns, T::rows, T::isHalf>>;

template <ShaderMatrixLike T>
using MatrixBase = MatrixOfFamily<T::columns, T::rows, T::isHalf>;

// Bind with RenderPass::setFragmentTexture at the same slot.
struct Texture2D
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

Float4 sample(const Texture2D& texture, const Float2& coordinates);

// Bind a texture whose TextureDescriptor set `cube`; nothing checks that it did.
struct TextureCube
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// The direction need not be normalized.
Float4 sample(const TextureCube& texture, const Float3& direction);

// Render stage only. Bind the target with RenderPass::setFragmentDepthTexture,
// after the pass that wrote it has ended with DepthAction::Keep.
struct TextureDepth2D
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// Window-space depth: 0 at the near plane, 1 at the far one.
Float sample(const TextureDepth2D& texture, const Float2& coordinates);

// Bind with RenderPass::setFragmentTexture, as a Texture2D.
struct Texture2DArray
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// Every layer of a TwoDArray target's depth; bind with setFragmentDepthTexture.
struct TextureDepth2DArray
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// A Float layer rounds to the nearest even; one out of range is undefined on Metal.
Float4 sample(const Texture2DArray& texture,
              const Float2& coordinates,
              const Int& layer);
Float4 sample(const Texture2DArray& texture,
              const Float2& coordinates,
              const Float& layer);
Float4 sample(const Texture2DArray& texture, const Float2& coordinates, int layer);

Float sample(const TextureDepth2DArray& texture,
             const Float2& coordinates,
             const Int& layer);
Float sample(const TextureDepth2DArray& texture,
             const Float2& coordinates,
             const Float& layer);
Float sample(const TextureDepth2DArray& texture,
             const Float2& coordinates,
             int layer);

// 1 where `reference <= stored depth`, else 0; Linear averages the 2x2 footprint.
// Needs a texture declared with TextureCompare::LessEqual.
Float sampleCompare(const TextureDepth2D& texture,
                    const Float2& coordinates,
                    const Float& reference);
Float sampleCompare(const TextureDepth2DArray& texture,
                    const Float2& coordinates,
                    const Int& layer,
                    const Float& reference);
Float sampleCompare(const TextureDepth2DArray& texture,
                    const Float2& coordinates,
                    const Float& layer,
                    const Float& reference);
Float sampleCompare(const TextureDepth2DArray& texture,
                    const Float2& coordinates,
                    int layer,
                    const Float& reference);

Float4
    sample(const Texture2D& texture, const Float2& coordinates, const Float& level);

Float4 sample(const Texture2D& texture, const Float2& coordinates, float level);

// Unfiltered, in texels; outside the texture reads zero. A Float2 truncates.
Float4 fetch(const Texture2D& texture, const Int2& coordinates);

Float4 fetch(const Texture2D& texture, const Float2& coordinates);

// Write-only. Bind a TextureDescriptor::computeWrite texture with
// ComputePass::setOutputTexture; StorageTextures.h has the readable kinds.
struct WritableTexture2D
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

struct ThreadPosition
{
    UInt x;
    UInt y;
};

struct ThreadPosition3
{
    UInt x;
    UInt y;
    UInt z;
};

// Eight values: .low is elements 0..3 in address order, .high elements 4..7.
struct Float4Pair
{
    Float4 low;
    Float4 high;
};

// Sixteen values in address order: q.a.x is the first element, q.d.w the last.
struct Float4Quad
{
    Float4 a;
    Float4 b;
    Float4 c;
    Float4 d;
};

// Never bind one GPU::Buffer to an input and an output slot of the same kernel:
// to compute in place, declare one OutputBuffer and read it.
struct InputBuffer
{
    Float operator[](const UInt& index) const;

    Float operator[](unsigned index) const;

    // The index counts records: read4(i) is elements 4i..4i+3.
    Float2 read2(const UInt& index) const;
    Float3 read3(const UInt& index) const;
    Float4 read4(const UInt& index) const;
    Float2 read2(unsigned index) const;
    Float3 read3(unsigned index) const;
    Float4 read4(unsigned index) const;

    // readHalf counts halves, readHalf2 words, readHalf4 records of four halves.
    // Size the buffer in whole words.
    Float readHalf(const UInt& index) const;
    Float readHalf(unsigned index) const;
    Float2 readHalf2(const UInt& index) const;
    Float2 readHalf2(unsigned index) const;
    Float4 readHalf4(const UInt& index) const;
    Float4 readHalf4(unsigned index) const;

    // Indexed as the fp16 reads are: elements, words, records of four.
    Float readBFloat16(const UInt& index) const;
    Float readBFloat16(unsigned index) const;
    Float2 readBFloat16x2(const UInt& index) const;
    Float2 readBFloat16x2(unsigned index) const;
    Float4 readBFloat16x4(const UInt& index) const;
    Float4 readBFloat16x4(unsigned index) const;

    // readInt8 and readUInt8 count bytes, the x4 reads words. Values are the
    // stored integers, unscaled.
    Float readInt8(const UInt& index) const;
    Float readInt8(unsigned index) const;
    Float readUInt8(const UInt& index) const;
    Float readUInt8(unsigned index) const;
    Float4 readInt8x4(const UInt& index) const;
    Float4 readInt8x4(unsigned index) const;
    Float4 readUInt8x4(const UInt& index) const;
    Float4 readUInt8x4(unsigned index) const;

    // readInt8x8 counts records of eight bytes, readInt8x16 records of sixteen.
    Float4Pair readInt8x8(const UInt& index) const;
    Float4Pair readInt8x8(unsigned index) const;
    Float4Pair readUInt8x8(const UInt& index) const;
    Float4Pair readUInt8x8(unsigned index) const;
    Float4Quad readInt8x16(const UInt& index) const;
    Float4Quad readInt8x16(unsigned index) const;
    Float4Quad readUInt8x16(const UInt& index) const;
    Float4Quad readUInt8x16(unsigned index) const;

    // The index counts words; nibble 0 is the low four bits. Signed is [-8, 7].
    Float4Pair readInt4x8(const UInt& index) const;
    Float4Pair readInt4x8(unsigned index) const;
    Float4Pair readUInt4x8(const UInt& index) const;
    Float4Pair readUInt4x8(unsigned index) const;

    // The index counts records of sixteen nibbles.
    Float4Quad readInt4x16(const UInt& index) const;
    Float4Quad readInt4x16(unsigned index) const;
    Float4Quad readUInt4x16(const UInt& index) const;
    Float4Quad readUInt4x16(unsigned index) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

struct OutputBuffer
{
    // Sees this thread's earlier stores; another thread's only after the
    // dispatch, or past a storageBarrier() within its group.
    Float operator[](const UInt& index) const;
    Float operator[](unsigned index) const;

    // The index counts records, as the matching ShaderBuilder::write does.
    Float2 read2(const UInt& index) const;
    Float3 read3(const UInt& index) const;
    Float4 read4(const UInt& index) const;
    Float2 read2(unsigned index) const;
    Float3 read3(unsigned index) const;
    Float4 read4(unsigned index) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

struct UIntInputBuffer
{
    UInt operator[](const UInt& index) const;
    UInt operator[](unsigned index) const;

    // The index counts records: read4(i) is elements 4i..4i+3.
    UInt2 read2(const UInt& index) const;
    UInt3 read3(const UInt& index) const;
    UInt4 read4(const UInt& index) const;
    UInt2 read2(unsigned index) const;
    UInt3 read3(unsigned index) const;
    UInt4 read4(unsigned index) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

struct UIntOutputBuffer
{
    // Sees this thread's earlier stores, as OutputBuffer's subscript does.
    UInt operator[](const UInt& index) const;
    UInt operator[](unsigned index) const;

    // The index counts records, as the matching ShaderBuilder::write does.
    UInt2 read2(const UInt& index) const;
    UInt3 read3(const UInt& index) const;
    UInt4 read4(const UInt& index) const;
    UInt2 read2(unsigned index) const;
    UInt3 read3(unsigned index) const;
    UInt4 read4(unsigned index) const;

    UInt literal(unsigned value) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// WGSL's array<i32>, bound from int32s.
struct IntInputBuffer
{
    Int operator[](const UInt& index) const;
    Int operator[](unsigned index) const;

    Int2 read2(const UInt& index) const;
    Int3 read3(const UInt& index) const;
    Int4 read4(const UInt& index) const;
    Int2 read2(unsigned index) const;
    Int3 read3(unsigned index) const;
    Int4 read4(unsigned index) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

struct IntOutputBuffer
{
    Int operator[](const UInt& index) const;
    Int operator[](unsigned index) const;

    Int2 read2(const UInt& index) const;
    Int3 read3(const UInt& index) const;
    Int4 read4(const UInt& index) const;
    Int2 read2(unsigned index) const;
    Int3 read3(unsigned index) const;
    Int4 read4(unsigned index) const;

    Int literal(int value) const;
    UInt index(unsigned value) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// WGSL's array<f16>, bound from 16-bit words. On D3D a binding's offset and size
// must be an even number of halves.
struct HalfInputBuffer
{
    Half operator[](const UInt& index) const;
    Half operator[](unsigned index) const;

    Half2 read2(const UInt& index) const;
    Half3 read3(const UInt& index) const;
    Half4 read4(const UInt& index) const;
    Half2 read2(unsigned index) const;
    Half3 read3(unsigned index) const;
    Half4 read4(unsigned index) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

struct HalfOutputBuffer
{
    // Sees this thread's earlier stores, as OutputBuffer's subscript does.
    Half operator[](const UInt& index) const;
    Half operator[](unsigned index) const;

    Half2 read2(const UInt& index) const;
    Half3 read3(const UInt& index) const;
    Half4 read4(const UInt& index) const;
    Half2 read2(unsigned index) const;
    Half3 read3(unsigned index) const;
    Half4 read4(unsigned index) const;

    UInt index(unsigned value) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// Operated on through ShaderBuilder's atomic* calls. A later kernel reads it as a
// UIntInputBuffer, never an InputBuffer.
struct AtomicBuffer
{
    // Relaxed: settled once the dispatch has ended, not during it.
    UInt load(const UInt& index) const;

    UInt load(unsigned index) const;

    UInt literal(unsigned value) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// WGSL's atomic<i32>, bound from int32s: atomicMax and atomicMin compare signed.
struct IntAtomicBuffer
{
    Int load(const UInt& index) const;
    Int load(unsigned index) const;

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

template <typename T>
struct ValueTypeOf;

template <>
struct ValueTypeOf<Float>
{
    static constexpr ValueType value = ValueType::Float;
};

template <>
struct ValueTypeOf<Float2>
{
    static constexpr ValueType value = ValueType::Float2;
};

template <>
struct ValueTypeOf<Float3>
{
    static constexpr ValueType value = ValueType::Float3;
};

template <>
struct ValueTypeOf<Float4>
{
    static constexpr ValueType value = ValueType::Float4;
};

template <>
struct ValueTypeOf<Float2x2>
{
    static constexpr ValueType value = ValueType::Float2x2;
};

template <>
struct ValueTypeOf<Float3x3>
{
    static constexpr ValueType value = ValueType::Float3x3;
};

template <>
struct ValueTypeOf<Float4x4>
{
    static constexpr ValueType value = ValueType::Float4x4;
};

template <>
struct ValueTypeOf<Float2x3>
{
    static constexpr ValueType value = ValueType::Float2x3;
};

template <>
struct ValueTypeOf<Float2x4>
{
    static constexpr ValueType value = ValueType::Float2x4;
};

template <>
struct ValueTypeOf<Float3x2>
{
    static constexpr ValueType value = ValueType::Float3x2;
};

template <>
struct ValueTypeOf<Float3x4>
{
    static constexpr ValueType value = ValueType::Float3x4;
};

template <>
struct ValueTypeOf<Float4x2>
{
    static constexpr ValueType value = ValueType::Float4x2;
};

template <>
struct ValueTypeOf<Float4x3>
{
    static constexpr ValueType value = ValueType::Float4x3;
};

template <>
struct ValueTypeOf<UInt>
{
    static constexpr ValueType value = ValueType::UInt;
};

template <>
struct ValueTypeOf<UInt2>
{
    static constexpr ValueType value = ValueType::UInt2;
};

template <>
struct ValueTypeOf<UInt3>
{
    static constexpr ValueType value = ValueType::UInt3;
};

template <>
struct ValueTypeOf<UInt4>
{
    static constexpr ValueType value = ValueType::UInt4;
};

template <>
struct ValueTypeOf<Int>
{
    static constexpr ValueType value = ValueType::Int;
};

template <>
struct ValueTypeOf<Int2>
{
    static constexpr ValueType value = ValueType::Int2;
};

template <>
struct ValueTypeOf<Int3>
{
    static constexpr ValueType value = ValueType::Int3;
};

template <>
struct ValueTypeOf<Int4>
{
    static constexpr ValueType value = ValueType::Int4;
};

template <>
struct ValueTypeOf<Bool>
{
    static constexpr ValueType value = ValueType::Bool;
};

template <>
struct ValueTypeOf<Bool2>
{
    static constexpr ValueType value = ValueType::Bool2;
};

template <>
struct ValueTypeOf<Bool3>
{
    static constexpr ValueType value = ValueType::Bool3;
};

template <>
struct ValueTypeOf<Bool4>
{
    static constexpr ValueType value = ValueType::Bool4;
};

#define EACP_HALF_VALUE_TYPE(Handle)                                                \
    template <>                                                                     \
    struct ValueTypeOf<Handle>                                                      \
    {                                                                               \
        static constexpr ValueType value = ValueType::Handle;                       \
    };

EACP_HALF_VALUE_TYPE(Half)
EACP_HALF_VALUE_TYPE(Half2)
EACP_HALF_VALUE_TYPE(Half3)
EACP_HALF_VALUE_TYPE(Half4)
EACP_HALF_VALUE_TYPE(Half2x2)
EACP_HALF_VALUE_TYPE(Half3x3)
EACP_HALF_VALUE_TYPE(Half4x4)
EACP_HALF_VALUE_TYPE(Half2x3)
EACP_HALF_VALUE_TYPE(Half2x4)
EACP_HALF_VALUE_TYPE(Half3x2)
EACP_HALF_VALUE_TYPE(Half3x4)
EACP_HALF_VALUE_TYPE(Half4x2)
EACP_HALF_VALUE_TYPE(Half4x3)

#undef EACP_HALF_VALUE_TYPE

namespace detail
{
Float baseOf(const Float&);
Float2 baseOf(const Float2&);
Float3 baseOf(const Float3&);
Float4 baseOf(const Float4&);
Half baseOf(const Half&);
Half2 baseOf(const Half2&);
Half3 baseOf(const Half3&);
Half4 baseOf(const Half4&);

Float handleOf(const Float&);
Float2 handleOf(const Float2&);
Float3 handleOf(const Float3&);
Float4 handleOf(const Float4&);
UInt handleOf(const UInt&);
UInt2 handleOf(const UInt2&);
UInt3 handleOf(const UInt3&);
UInt4 handleOf(const UInt4&);
Int handleOf(const Int&);
Int2 handleOf(const Int2&);
Int3 handleOf(const Int3&);
Int4 handleOf(const Int4&);
Bool handleOf(const Bool&);
Bool2 handleOf(const Bool2&);
Bool3 handleOf(const Bool3&);
Bool4 handleOf(const Bool4&);
Half handleOf(const Half&);
Half2 handleOf(const Half2&);
Half3 handleOf(const Half3&);
Half4 handleOf(const Half4&);
} // namespace detail

template <typename T>
using ShaderHandle = decltype(detail::handleOf(std::declval<const T&>()));

template <typename T>
concept ShaderHandleLike = requires(const T& value) { detail::handleOf(value); };

template <typename T>
concept UIntValueLike =
    ShaderHandleLike<T> && isUnsignedInteger(ValueTypeOf<ShaderHandle<T>>::value);

template <typename T>
concept IntValueLike =
    ShaderHandleLike<T> && isSignedInteger(ValueTypeOf<ShaderHandle<T>>::value);

template <typename T>
concept BoolValueLike =
    ShaderHandleLike<T> && isBoolean(ValueTypeOf<ShaderHandle<T>>::value);

template <typename T>
concept UIntVectorLike =
    UIntValueLike<T> && ValueTypeOf<ShaderHandle<T>>::value != ValueType::UInt;

template <typename T>
concept IntVectorLike =
    IntValueLike<T> && ValueTypeOf<ShaderHandle<T>>::value != ValueType::Int;

template <typename T>
concept BoolVectorLike =
    BoolValueLike<T> && ValueTypeOf<ShaderHandle<T>>::value != ValueType::Bool;

template <typename T>
concept UIntScalarLike =
    UIntValueLike<T> && ValueTypeOf<ShaderHandle<T>>::value == ValueType::UInt;

template <typename T>
concept IntScalarLike =
    IntValueLike<T> && ValueTypeOf<ShaderHandle<T>>::value == ValueType::Int;

template <typename T, typename Other>
concept SameShaderHandle =
    ShaderHandleLike<Other> && std::same_as<ShaderHandle<T>, ShaderHandle<Other>>;

template <typename T>
concept ShaderValueLike = requires(const T& value) { detail::baseOf(value); };

template <typename T>
using ShaderBase = decltype(detail::baseOf(std::declval<const T&>()));

template <typename T>
concept NonFloatHandle = ShaderHandleLike<T> && !ShaderValueLike<T>;

template <typename T, typename Base>
concept ShaderShape = ShaderValueLike<T> && std::same_as<ShaderBase<T>, Base>;

template <typename T>
concept ShaderScalarLike = ShaderShape<T, Float> || ShaderShape<T, Half>;

template <typename T>
concept ShaderVectorLike = ShaderValueLike<T> && !ShaderScalarLike<T>;

template <typename T>
concept HalfValueLike =
    ShaderValueLike<T> && isHalf(ValueTypeOf<ShaderBase<T>>::value);

template <typename T>
concept FloatValueLike = ShaderValueLike<T> && !HalfValueLike<T>;

template <ShaderValueLike T>
using ShaderScalar = std::conditional_t<HalfValueLike<T>, Half, Float>;

template <typename S, typename T>
concept ScalarBeside = ShaderValueLike<T> && ShaderShape<S, ShaderScalar<T>>;

template <typename T, typename Other>
concept SameShaderShape =
    ShaderValueLike<Other> && ShaderShape<T, ShaderBase<Other>>;

namespace detail
{
template <typename T>
T binaryOp(char op, const ValueHandle& lhs, const ValueHandle& rhs)
{
    auto result = T {};
    result.graph = lhs.graph;
    result.node =
        lhs.graph->addBinary(ValueTypeOf<T>::value, op, lhs.node, rhs.node);
    return result;
}

template <typename T>
T binaryOp(const char* op, const ValueHandle& lhs, const ValueHandle& rhs)
{
    auto result = T {};
    result.graph = lhs.graph;
    result.node =
        lhs.graph->addBinary(ValueTypeOf<T>::value, op, lhs.node, rhs.node);
    return result;
}

int literalNodeBeside(const ValueHandle& value, float literal);

template <typename T>
T scalarOp(char op, const ValueHandle& lhs, float rhs)
{
    auto result = T {};
    result.graph = lhs.graph;
    result.node = lhs.graph->addBinary(
        ValueTypeOf<T>::value, op, lhs.node, literalNodeBeside(lhs, rhs));
    return result;
}

template <typename T>
T scalarOpLeft(char op, float lhs, const ValueHandle& rhs)
{
    auto result = T {};
    result.graph = rhs.graph;
    result.node = rhs.graph->addBinary(
        ValueTypeOf<T>::value, op, literalNodeBeside(rhs, lhs), rhs.node);
    return result;
}

template <typename T>
T unaryOp(char op, const ValueHandle& value)
{
    auto result = T {};
    result.graph = value.graph;
    result.node = value.graph->addUnary(ValueTypeOf<T>::value, op, value.node);
    return result;
}

ValueHandle constantOn(const ValueHandle& value, float literal);

ValueHandle uintConstantOn(const ValueHandle& value, unsigned literal);

ValueHandle intConstantOn(const ValueHandle& value, int literal);

ValueHandle boolConstantOn(const ValueHandle& value, bool literal);

template <typename T>
T construct(ShaderGraph& graph, ValueType type, std::initializer_list<int> nodes)
{
    auto result = T {};
    result.graph = &graph;
    result.node = graph.addConstruct(type, Vector<int>(nodes));
    return result;
}

template <typename T>
T call(const ValueHandle& argument, ValueType type, const char* name)
{
    auto result = T {};
    result.graph = argument.graph;
    result.node = argument.graph->addCall(type, name, argument.node);
    return result;
}

template <typename T>
T call2(const ValueHandle& a, const ValueHandle& b, ValueType type, const char* name)
{
    auto result = T {};
    result.graph = a.graph;
    auto args = Vector<int> {};
    args.add(a.node);
    args.add(b.node);
    result.node = a.graph->addCall(type, name, args);
    return result;
}

template <typename T>
T call3(const ValueHandle& a,
        const ValueHandle& b,
        const ValueHandle& c,
        ValueType type,
        const char* name)
{
    auto result = T {};
    result.graph = a.graph;
    auto args = Vector<int> {};
    args.add(a.node);
    args.add(b.node);
    args.add(c.node);
    result.node = a.graph->addCall(type, name, args);
    return result;
}

template <typename T>
ShaderBase<T> componentCall(const T& value, const char* name)
{
    return call<ShaderBase<T>>(value, ValueTypeOf<ShaderBase<T>>::value, name);
}

template <typename L, typename R>
ShaderBase<L> componentCall2(const L& a, const R& b, const char* name)
{
    return call2<ShaderBase<L>>(a, b, ValueTypeOf<ShaderBase<L>>::value, name);
}

template <typename T>
ShaderBase<T> componentCall2(const T& a, float b, const char* name)
{
    return call2<ShaderBase<T>>(
        a, constantOn(a, b), ValueTypeOf<ShaderBase<T>>::value, name);
}

template <typename T>
concept LiteralArgument = std::same_as<T, float>;

template <typename T>
concept IntrinsicArgument = ShaderValueLike<T> || LiteralArgument<T>;

void anchorAt(const ValueHandle*&, float);

template <ShaderValueLike T>
void anchorAt(const ValueHandle*& anchor, const T& value)
{
    if (anchor == nullptr)
        anchor = &value;
}

int argumentNode(const ValueHandle& anchor, float literal);

template <ShaderValueLike T>
int argumentNode(const ValueHandle&, const T& value)
{
    return value.node;
}

template <typename Result, IntrinsicArgument... Args>
Result intrinsic(const char* name, const Args&... arguments)
{
    const ValueHandle* anchor = nullptr;
    (anchorAt(anchor, arguments), ...);

    auto nodes = Vector<int> {};
    (nodes.add(argumentNode(*anchor, arguments)), ...);

    auto result = Result {};
    result.graph = anchor->graph;
    result.node =
        anchor->graph->addCall(ValueTypeOf<Result>::value, name, std::move(nodes));
    return result;
}
} // namespace detail

template <typename T, typename Shape>
concept ShapedBeside = detail::LiteralArgument<T> || SameShaderShape<T, Shape>
                       || ScalarBeside<T, Shape>;

Float toFloat(const UInt& value);

template <ShaderValueLike T>
ShaderBase<T> sin(const T& value)
{
    return detail::componentCall(value, "sin");
}

template <ShaderValueLike T>
ShaderBase<T> cos(const T& value)
{
    return detail::componentCall(value, "cos");
}

template <ShaderValueLike T>
ShaderBase<T> abs(const T& value)
{
    return detail::componentCall(value, "abs");
}

template <ShaderValueLike T>
ShaderBase<T> floor(const T& value)
{
    return detail::componentCall(value, "floor");
}

template <ShaderValueLike T>
ShaderBase<T> fract(const T& value)
{
    return detail::componentCall(value, "fract");
}

template <ShaderValueLike T>
ShaderBase<T> sqrt(const T& value)
{
    return detail::componentCall(value, "sqrt");
}

template <ShaderValueLike T>
ShaderBase<T> rsqrt(const T& value)
{
    return detail::componentCall(value, "rsqrt");
}

template <ShaderValueLike T>
ShaderBase<T> tan(const T& value)
{
    return detail::componentCall(value, "tan");
}

template <ShaderValueLike T>
ShaderBase<T> sinh(const T& value)
{
    return detail::componentCall(value, "sinh");
}

template <ShaderValueLike T>
ShaderBase<T> cosh(const T& value)
{
    return detail::componentCall(value, "cosh");
}

template <ShaderValueLike T>
ShaderBase<T> tanh(const T& value)
{
    return detail::componentCall(value, "tanh");
}

// tanh, exactly +/-1 past an argument of ten: use it where the argument is
// unbounded, as Metal's tanh(990) is NaN.
template <FloatValueLike T>
ShaderBase<T> saturatingTanh(const T& value)
{
    return detail::componentCall(value, "eacpSaturatingTanh");
}

template <ShaderValueLike T>
ShaderBase<T> asin(const T& value)
{
    return detail::componentCall(value, "asin");
}

template <ShaderValueLike T>
ShaderBase<T> acos(const T& value)
{
    return detail::componentCall(value, "acos");
}

template <ShaderValueLike T>
ShaderBase<T> atan(const T& value)
{
    return detail::componentCall(value, "atan");
}

template <ShaderValueLike L, ShapedBeside<L> R>
ShaderBase<L> atan2(const L& y, const R& x)
{
    return detail::intrinsic<ShaderBase<L>>("atan2", y, x);
}

template <ShaderValueLike R>
ShaderBase<R> atan2(float y, const R& x)
{
    return detail::intrinsic<ShaderBase<R>>("atan2", y, x);
}

// acosh below 1 and atanh outside (-1, 1) are undefined.
template <ShaderValueLike T>
ShaderBase<T> asinh(const T& value)
{
    return detail::componentCall(value, "asinh");
}

template <ShaderValueLike T>
ShaderBase<T> acosh(const T& value)
{
    return detail::componentCall(value, "acosh");
}

template <ShaderValueLike T>
ShaderBase<T> atanh(const T& value)
{
    return detail::componentCall(value, "atanh");
}

inline constexpr auto degreesPerRadian =
    static_cast<float>(180.0 / std::numbers::pi);
inline constexpr auto radiansPerDegree =
    static_cast<float>(std::numbers::pi / 180.0);

template <ShaderValueLike T>
ShaderBase<T> degrees(const T& angle)
{
    return angle * degreesPerRadian;
}

template <ShaderValueLike T>
ShaderBase<T> radians(const T& angle)
{
    return angle * radiansPerDegree;
}

// Rounded through binary16 and widened back, rounding as packHalf2 does; a
// magnitude past 65504 is undefined.
template <FloatValueLike T>
ShaderBase<T> quantizeToF16(const T& value)
{
    return detail::componentCall(value, "eacpQuantizeToF16");
}

template <ShaderValueLike T>
ShaderBase<T> exp(const T& value)
{
    return detail::componentCall(value, "exp");
}

template <ShaderValueLike T>
ShaderBase<T> exp2(const T& value)
{
    return detail::componentCall(value, "exp2");
}

template <ShaderValueLike T>
ShaderBase<T> log(const T& value)
{
    return detail::componentCall(value, "log");
}

template <ShaderValueLike T>
ShaderBase<T> log2(const T& value)
{
    return detail::componentCall(value, "log2");
}

template <FloatValueLike T>
ShaderBase<T> log10(const T& value)
{
    return detail::componentCall(value, "log10");
}

// float32 approximations, not libm-grade. erfc keeps the tail 1 - erf(x) loses.
template <FloatValueLike T>
ShaderBase<T> erf(const T& value)
{
    return detail::componentCall(value, "eacpErf");
}

template <FloatValueLike T>
ShaderBase<T> erfc(const T& value)
{
    return detail::componentCall(value, "eacpErfc");
}

template <ShaderValueLike T>
ShaderBase<T> sign(const T& value)
{
    return detail::componentCall(value, "sign");
}

template <ShaderValueLike T>
ShaderBase<T> ceil(const T& value)
{
    return detail::componentCall(value, "ceil");
}

template <ShaderValueLike T>
ShaderBase<T> trunc(const T& value)
{
    return detail::componentCall(value, "trunc");
}

// Exact halves go away from zero on Metal and to even elsewhere; floor(x + 0.5)
// pins them.
template <ShaderValueLike T>
ShaderBase<T> round(const T& value)
{
    return detail::componentCall(value, "round");
}

// Fragment stage only.
template <FloatValueLike T>
ShaderBase<T> dfdx(const T& value)
{
    return detail::componentCall(value, "dfdx");
}

template <FloatValueLike T>
ShaderBase<T> dfdy(const T& value)
{
    return detail::componentCall(value, "dfdy");
}

template <FloatValueLike T>
ShaderBase<T> fwidth(const T& value)
{
    return detail::componentCall(value, "fwidth");
}

template <ShaderValueLike L, ShapedBeside<L> R>
ShaderBase<L> min(const L& a, const R& b)
{
    return detail::intrinsic<ShaderBase<L>>("min", a, b);
}

template <ShaderValueLike R>
ShaderBase<R> min(float a, const R& b)
{
    return detail::intrinsic<ShaderBase<R>>("min", a, b);
}

template <ShaderValueLike L, ShapedBeside<L> R>
ShaderBase<L> max(const L& a, const R& b)
{
    return detail::intrinsic<ShaderBase<L>>("max", a, b);
}

template <ShaderValueLike R>
ShaderBase<R> max(float a, const R& b)
{
    return detail::intrinsic<ShaderBase<R>>("max", a, b);
}

template <ShaderValueLike L, ShapedBeside<L> R>
ShaderBase<L> pow(const L& base, const R& exponent)
{
    return detail::intrinsic<ShaderBase<L>>("pow", base, exponent);
}

template <ShaderValueLike R>
ShaderBase<R> pow(float base, const R& exponent)
{
    return detail::intrinsic<ShaderBase<R>>("pow", base, exponent);
}

// 0 where x < edge, 1 elsewhere.
template <typename E, ShaderValueLike T>
    requires ShapedBeside<E, T>
ShaderBase<T> step(const E& edge, const T& value)
{
    return detail::intrinsic<ShaderBase<T>>("step", edge, value);
}

template <ShaderValueLike E>
ShaderBase<E> step(const E& edge, float value)
{
    return detail::intrinsic<ShaderBase<E>>("step", edge, value);
}

template <ShaderVectorLike T>
ShaderScalar<T> length(const T& value)
{
    return detail::call<ShaderScalar<T>>(
        value, ValueTypeOf<ShaderScalar<T>>::value, "length");
}

template <ShaderVectorLike T>
ShaderBase<T> normalize(const T& value)
{
    return detail::componentCall(value, "normalize");
}

template <ShaderVectorLike L, SameShaderShape<L> R>
ShaderScalar<L> dot(const L& a, const R& b)
{
    return detail::call2<ShaderScalar<L>>(
        a, b, ValueTypeOf<ShaderScalar<L>>::value, "dot");
}

template <ShaderShape<Float3> L, SameShaderShape<L> R>
Float3 cross(const L& a, const R& b)
{
    return detail::call2<Float3>(a, b, ValueType::Float3, "cross");
}

template <ShaderShape<Half3> L, SameShaderShape<L> R>
Half3 cross(const L& a, const R& b)
{
    return detail::call2<Half3>(a, b, ValueType::Half3, "cross");
}

template <ShaderVectorLike L, SameShaderShape<L> R>
ShaderScalar<L> distance(const L& a, const R& b)
{
    return detail::call2<ShaderScalar<L>>(
        a, b, ValueTypeOf<ShaderScalar<L>>::value, "distance");
}

// The normal is taken as unit length.
template <ShaderVectorLike I, SameShaderShape<I> N>
ShaderBase<I> reflect(const I& incident, const N& normal)
{
    return detail::componentCall2(incident, normal, "reflect");
}

// Both vectors are taken as unit length; zero under total internal reflection.
template <ShaderVectorLike I, SameShaderShape<I> N, ScalarBeside<I> E>
ShaderBase<I> refract(const I& incident, const N& normal, const E& eta)
{
    return detail::call3<ShaderBase<I>>(
        incident, normal, eta, ValueTypeOf<ShaderBase<I>>::value, "refract");
}

template <ShaderVectorLike I, SameShaderShape<I> N>
ShaderBase<I> refract(const I& incident, const N& normal, float eta)
{
    return detail::call3<ShaderBase<I>>(incident,
                                        normal,
                                        detail::constantOn(incident, eta),
                                        ValueTypeOf<ShaderBase<I>>::value,
                                        "refract");
}

template <ShaderVectorLike N, SameShaderShape<N> I, SameShaderShape<N> R>
ShaderBase<N> faceforward(const N& normal, const I& incident, const R& reference)
{
    return detail::call3<ShaderBase<N>>(normal,
                                        incident,
                                        reference,
                                        ValueTypeOf<ShaderBase<N>>::value,
                                        "faceforward");
}

template <ShaderValueLike T, ShapedBeside<T> Low, ShapedBeside<T> High>
ShaderBase<T> clamp(const T& value, const Low& low, const High& high)
{
    return detail::intrinsic<ShaderBase<T>>("clamp", value, low, high);
}

template <ShaderValueLike Low, ShapedBeside<Low> High>
ShaderBase<Low> clamp(float value, const Low& low, const High& high)
{
    return detail::intrinsic<ShaderBase<Low>>("clamp", value, low, high);
}

template <ShaderValueLike High>
ShaderBase<High> clamp(float value, float low, const High& high)
{
    return detail::intrinsic<ShaderBase<High>>("clamp", value, low, high);
}

template <ShaderValueLike A, ShapedBeside<A> B, ShapedBeside<A> T>
ShaderBase<A> mix(const A& from, const B& to, const T& amount)
{
    return detail::intrinsic<ShaderBase<A>>("mix", from, to, amount);
}

template <ShaderValueLike B, ShapedBeside<B> T>
ShaderBase<B> mix(float from, const B& to, const T& amount)
{
    return detail::intrinsic<ShaderBase<B>>("mix", from, to, amount);
}

template <ShaderValueLike T>
ShaderBase<T> mix(float from, float to, const T& amount)
{
    return detail::intrinsic<ShaderBase<T>>("mix", from, to, amount);
}

// Metal and the CPU round once; D3D and Vulkan may round the product first.
template <ShaderValueLike A, ShapedBeside<A> B, ShapedBeside<A> C>
ShaderBase<A> fma(const A& a, const B& b, const C& c)
{
    return detail::intrinsic<ShaderBase<A>>("fma", a, b, c);
}

template <ShaderValueLike B, ShapedBeside<B> C>
ShaderBase<B> fma(float a, const B& b, const C& c)
{
    return detail::intrinsic<ShaderBase<B>>("fma", a, b, c);
}

template <ShaderValueLike C>
ShaderBase<C> fma(float a, float b, const C& c)
{
    return detail::intrinsic<ShaderBase<C>>("fma", a, b, c);
}

template <typename E0, typename E1, ShaderValueLike T>
    requires ShapedBeside<E0, T> && ShapedBeside<E1, T>
ShaderBase<T> smoothstep(const E0& edge0, const E1& edge1, const T& value)
{
    return detail::intrinsic<ShaderBase<T>>("smoothstep", edge0, edge1, value);
}

template <typename L, SameShaderShape<L> R>
ShaderBase<L> operator+(const L& lhs, const R& rhs)
{
    return detail::binaryOp<ShaderBase<L>>('+', lhs, rhs);
}

template <typename L, SameShaderShape<L> R>
ShaderBase<L> operator-(const L& lhs, const R& rhs)
{
    return detail::binaryOp<ShaderBase<L>>('-', lhs, rhs);
}

template <typename L, SameShaderShape<L> R>
ShaderBase<L> operator*(const L& lhs, const R& rhs)
{
    return detail::binaryOp<ShaderBase<L>>('*', lhs, rhs);
}

template <typename L, SameShaderShape<L> R>
ShaderBase<L> operator/(const L& lhs, const R& rhs)
{
    return detail::binaryOp<ShaderBase<L>>('/', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator-(const T& value)
{
    return detail::unaryOp<ShaderBase<T>>('-', value);
}

template <ShaderValueLike T>
ShaderBase<T> operator+(const T& lhs, float rhs)
{
    return detail::scalarOp<ShaderBase<T>>('+', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator+(float lhs, const T& rhs)
{
    return detail::scalarOpLeft<ShaderBase<T>>('+', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator-(const T& lhs, float rhs)
{
    return detail::scalarOp<ShaderBase<T>>('-', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator-(float lhs, const T& rhs)
{
    return detail::scalarOpLeft<ShaderBase<T>>('-', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator*(const T& lhs, float rhs)
{
    return detail::scalarOp<ShaderBase<T>>('*', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator*(float lhs, const T& rhs)
{
    return detail::scalarOpLeft<ShaderBase<T>>('*', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator/(const T& lhs, float rhs)
{
    return detail::scalarOp<ShaderBase<T>>('/', lhs, rhs);
}

template <ShaderValueLike T>
ShaderBase<T> operator/(float lhs, const T& rhs)
{
    return detail::scalarOpLeft<ShaderBase<T>>('/', lhs, rhs);
}

template <ShaderVectorLike T, ScalarBeside<T> S>
ShaderBase<T> operator+(const T& vector, const S& scalar)
{
    return detail::binaryOp<ShaderBase<T>>('+', vector, scalar);
}

template <ShaderScalarLike S, ShaderVectorLike T>
    requires ScalarBeside<S, T>
ShaderBase<T> operator+(const S& scalar, const T& vector)
{
    return detail::binaryOp<ShaderBase<T>>('+', scalar, vector);
}

template <ShaderVectorLike T, ScalarBeside<T> S>
ShaderBase<T> operator-(const T& vector, const S& scalar)
{
    return detail::binaryOp<ShaderBase<T>>('-', vector, scalar);
}

template <ShaderScalarLike S, ShaderVectorLike T>
    requires ScalarBeside<S, T>
ShaderBase<T> operator-(const S& scalar, const T& vector)
{
    return detail::binaryOp<ShaderBase<T>>('-', scalar, vector);
}

template <ShaderVectorLike T, ScalarBeside<T> S>
ShaderBase<T> operator*(const T& vector, const S& scalar)
{
    return detail::binaryOp<ShaderBase<T>>('*', vector, scalar);
}

template <ShaderScalarLike S, ShaderVectorLike T>
    requires ScalarBeside<S, T>
ShaderBase<T> operator*(const S& scalar, const T& vector)
{
    return detail::binaryOp<ShaderBase<T>>('*', scalar, vector);
}

template <ShaderVectorLike T, ScalarBeside<T> S>
ShaderBase<T> operator/(const T& vector, const S& scalar)
{
    return detail::binaryOp<ShaderBase<T>>('/', vector, scalar);
}

template <ShaderScalarLike S, ShaderVectorLike T>
    requires ScalarBeside<S, T>
ShaderBase<T> operator/(const S& scalar, const T& vector)
{
    return detail::binaryOp<ShaderBase<T>>('/', scalar, vector);
}

// Floored, x - y * floor(x / y): mod(-0.25, 1.0) is 0.75.
template <typename L, SameShaderShape<L> R>
ShaderBase<L> mod(const L& x, const R& y)
{
    return x - y * floor(x / y);
}

template <ShaderVectorLike T, ScalarBeside<T> S>
ShaderBase<T> mod(const T& x, const S& y)
{
    return x - y * floor(x / y);
}

template <ShaderValueLike T>
ShaderBase<T> mod(const T& x, float y)
{
    return x - y * floor(x / y);
}

namespace detail
{
Bool compare(const char* op, const ValueHandle& lhs, const ValueHandle& rhs);

template <typename Mask>
Mask compareWide(const char* op, const ValueHandle& lhs, const ValueHandle& rhs)
{
    auto result = Mask {};
    result.graph = lhs.graph;
    result.node =
        lhs.graph->addCompare(ValueTypeOf<Mask>::value, op, lhs.node, rhs.node);
    return result;
}
} // namespace detail

template <ShaderScalarLike T>
using ScalarComparison = Bool;

#define EACP_COMPARISON(name, spelling)                                             \
    template <ShaderScalarLike L, ShaderScalarLike R>                               \
        requires SameShaderShape<R, L>                                              \
    ScalarComparison<L> name(const L& lhs, const R& rhs)                            \
    {                                                                               \
        return detail::compare(spelling, lhs, rhs);                                 \
    }                                                                               \
                                                                                    \
    template <ShaderScalarLike L>                                                   \
    ScalarComparison<L> name(const L& lhs, float rhs)                               \
    {                                                                               \
        return detail::compare(spelling, lhs, detail::constantOn(lhs, rhs));        \
    }                                                                               \
                                                                                    \
    template <ShaderScalarLike R>                                                   \
    ScalarComparison<R> name(float lhs, const R& rhs)                               \
    {                                                                               \
        return detail::compare(spelling, detail::constantOn(rhs, lhs), rhs);        \
    }

EACP_COMPARISON(operator<, "<")
EACP_COMPARISON(operator<=, "<=")
EACP_COMPARISON(operator>, ">")
EACP_COMPARISON(operator>=, ">=")
EACP_COMPARISON(operator==, "==")
EACP_COMPARISON(operator!=, "!=")

#undef EACP_COMPARISON

// Componentwise; collapse the mask with any() or all() to branch on it.
#define EACP_VECTOR_COMPARISON_AT(name, spelling, Vector, Mask)                     \
    template <ShaderShape<Vector> L, SameShaderShape<L> R>                          \
    Mask name(const L& lhs, const R& rhs)                                           \
    {                                                                               \
        return detail::compareWide<Mask>(spelling, lhs, rhs);                       \
    }

#define EACP_HANDLE_VECTOR_COMPARISON_AT(name, spelling, Vector, Mask)              \
    template <SameShaderHandle<Vector> L, SameShaderHandle<L> R>                    \
    Mask name(const L& lhs, const R& rhs)                                           \
    {                                                                               \
        return detail::compareWide<Mask>(spelling, lhs, rhs);                       \
    }

#define EACP_VECTOR_COMPARISON(name, spelling)                                      \
    EACP_VECTOR_COMPARISON_AT(name, spelling, Float2, Bool2)                        \
    EACP_VECTOR_COMPARISON_AT(name, spelling, Float3, Bool3)                        \
    EACP_VECTOR_COMPARISON_AT(name, spelling, Float4, Bool4)                        \
    EACP_VECTOR_COMPARISON_AT(name, spelling, Half2, Bool2)                         \
    EACP_VECTOR_COMPARISON_AT(name, spelling, Half3, Bool3)                         \
    EACP_VECTOR_COMPARISON_AT(name, spelling, Half4, Bool4)                         \
    EACP_HANDLE_VECTOR_COMPARISON_AT(name, spelling, UInt2, Bool2)                  \
    EACP_HANDLE_VECTOR_COMPARISON_AT(name, spelling, UInt3, Bool3)                  \
    EACP_HANDLE_VECTOR_COMPARISON_AT(name, spelling, UInt4, Bool4)                  \
    EACP_HANDLE_VECTOR_COMPARISON_AT(name, spelling, Int2, Bool2)                   \
    EACP_HANDLE_VECTOR_COMPARISON_AT(name, spelling, Int3, Bool3)                   \
    EACP_HANDLE_VECTOR_COMPARISON_AT(name, spelling, Int4, Bool4)

EACP_VECTOR_COMPARISON(operator<, "<")
EACP_VECTOR_COMPARISON(operator<=, "<=")
EACP_VECTOR_COMPARISON(operator>, ">")
EACP_VECTOR_COMPARISON(operator>=, ">=")
EACP_VECTOR_COMPARISON(operator==, "==")
EACP_VECTOR_COMPARISON(operator!=, "!=")

#undef EACP_VECTOR_COMPARISON
#undef EACP_VECTOR_COMPARISON_AT
#undef EACP_HANDLE_VECTOR_COMPARISON_AT

Bool operator&&(const Bool& lhs, const Bool& rhs);

Bool operator||(const Bool& lhs, const Bool& rhs);

Bool operator!(const Bool& value);

Bool operator==(const Bool& lhs, const Bool& rhs);

Bool operator!=(const Bool& lhs, const Bool& rhs);

template <BoolValueLike T>
Bool all(const T& mask)
{
    return detail::call<Bool>(mask, ValueType::Bool, "all");
}

template <BoolValueLike T>
Bool any(const T& mask)
{
    return detail::call<Bool>(mask, ValueType::Bool, "any");
}

template <BoolVectorLike T>
ShaderHandle<T> operator!(const T& mask)
{
    return detail::unaryOp<ShaderHandle<T>>('!', mask);
}

namespace detail
{
template <typename Result>
Result selectOp(const ValueHandle& condition,
                const ValueHandle& whenTrue,
                const ValueHandle& whenFalse)
{
    auto result = Result {};
    result.graph = condition.graph;
    result.node = condition.graph->addSelect(
        ValueTypeOf<Result>::value, condition.node, whenTrue.node, whenFalse.node);
    return result;
}
} // namespace detail

// Both sides are evaluated; use an if where one must not run.
template <typename T, SameShaderShape<T> U>
ShaderBase<T> select(const Bool& condition, const T& whenTrue, const U& whenFalse)
{
    return detail::selectOp<ShaderBase<T>>(condition, whenTrue, whenFalse);
}

template <ShaderScalarLike T>
ShaderBase<T> select(const Bool& condition, const T& whenTrue, float whenFalse)
{
    return detail::selectOp<ShaderBase<T>>(
        condition, whenTrue, detail::constantOn(whenTrue, whenFalse));
}

template <ShaderScalarLike T>
ShaderBase<T> select(const Bool& condition, float whenTrue, const T& whenFalse)
{
    return detail::selectOp<ShaderBase<T>>(
        condition, detail::constantOn(whenFalse, whenTrue), whenFalse);
}

Float select(const Bool& condition, float whenTrue, float whenFalse);

template <NonFloatHandle T, SameShaderHandle<T> U>
ShaderHandle<T> select(const Bool& condition, const T& whenTrue, const U& whenFalse)
{
    return detail::selectOp<ShaderHandle<T>>(condition, whenTrue, whenFalse);
}

template <SameShaderHandle<UInt> T>
UInt select(const Bool& condition, const T& whenTrue, unsigned whenFalse)
{
    return detail::selectOp<UInt>(
        condition, whenTrue, detail::uintConstantOn(condition, whenFalse));
}

template <SameShaderHandle<UInt> T>
UInt select(const Bool& condition, unsigned whenTrue, const T& whenFalse)
{
    return detail::selectOp<UInt>(
        condition, detail::uintConstantOn(condition, whenTrue), whenFalse);
}

UInt select(const Bool& condition, unsigned whenTrue, unsigned whenFalse);

template <SameShaderHandle<Int> T>
Int select(const Bool& condition, const T& whenTrue, int whenFalse)
{
    return detail::selectOp<Int>(
        condition, whenTrue, detail::intConstantOn(condition, whenFalse));
}

template <SameShaderHandle<Int> T>
Int select(const Bool& condition, int whenTrue, const T& whenFalse)
{
    return detail::selectOp<Int>(
        condition, detail::intConstantOn(condition, whenTrue), whenFalse);
}

Int select(const Bool& condition, int whenTrue, int whenFalse);

template <SameShaderHandle<Bool> T>
Bool select(const Bool& condition, const T& whenTrue, bool whenFalse)
{
    return detail::selectOp<Bool>(
        condition, whenTrue, detail::boolConstantOn(condition, whenFalse));
}

template <SameShaderHandle<Bool> T>
Bool select(const Bool& condition, bool whenTrue, const T& whenFalse)
{
    return detail::selectOp<Bool>(
        condition, detail::boolConstantOn(condition, whenTrue), whenFalse);
}

Bool select(const Bool& condition, bool whenTrue, bool whenFalse);

// A mutable local, scoped where it is created; a read sees the statements before
// it. Non-copyable: take the value with get().
template <typename T>
struct Var
{
    Var(ShaderGraph& graphToUse, ValueType type, int initialValue)
        : graph(&graphToUse)
        , slot(graphToUse.addVariable(type, initialValue))
    {
    }

    Var(const Var&) = delete;
    Var(Var&&) = delete;

    T get() const
    {
        auto value = T {};
        value.graph = graph;
        value.node = graph->addVarRead(slot);
        return value;
    }

    operator T() const { return get(); }
    T operator()() const { return get(); }

    Var& operator=(const T& value)
    {
        graph->assign(slot, value.node);
        return *this;
    }

    template <ShaderShape<T> R>
    Var& operator=(const R& value)
    {
        graph->assign(slot, T(value).node);
        return *this;
    }

    Var& operator=(const Var& other) { return *this = other.get(); }

    Var& operator=(float value)
        requires std::same_as<T, Float>
    {
        graph->assign(slot, graph->addConstant(value));
        return *this;
    }

    Var& operator=(float value)
        requires std::same_as<T, Half>
    {
        graph->assign(slot, graph->addHalfConstant(value));
        return *this;
    }

    Var& operator=(bool value)
        requires std::same_as<T, Bool>
    {
        graph->assign(slot, graph->addBoolConstant(value));
        return *this;
    }

    Var& operator=(int value)
        requires std::same_as<T, Int>
    {
        graph->assign(slot, graph->addIntConstant(value));
        return *this;
    }

    Var& operator=(unsigned value)
        requires std::same_as<T, UInt>
    {
        graph->assign(slot, graph->addUIntConstant(value));
        return *this;
    }

    template <typename R>
    Var& operator+=(const R& value)
    {
        return *this = get() + value;
    }

    template <typename R>
    Var& operator-=(const R& value)
    {
        return *this = get() - value;
    }

    template <typename R>
    Var& operator*=(const R& value)
    {
        return *this = get() * value;
    }

    template <typename R>
    Var& operator/=(const R& value)
    {
        return *this = get() / value;
    }

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// Subtraction wraps below zero: guard a backwards step with max().
#define EACP_UINT_OPERATOR(name)                                                    \
    UInt name(const UInt& lhs, const UInt& rhs);                                    \
    UInt name(const UInt& lhs, unsigned rhs);                                       \
    UInt name(unsigned lhs, const UInt& rhs);

EACP_UINT_OPERATOR(operator+)
EACP_UINT_OPERATOR(operator-)
EACP_UINT_OPERATOR(operator*)
EACP_UINT_OPERATOR(operator/)
EACP_UINT_OPERATOR(operator%)
EACP_UINT_OPERATOR(operator&)
EACP_UINT_OPERATOR(operator|)
EACP_UINT_OPERATOR(operator^)
EACP_UINT_OPERATOR(operator<<)
EACP_UINT_OPERATOR(operator>>)

#undef EACP_UINT_OPERATOR

UInt operator~(const UInt& value);

#define EACP_UINT_VECTOR_OPERATOR(name, spelling)                                   \
    template <UIntVectorLike L, SameShaderHandle<L> R>                              \
    ShaderHandle<L> name(const L& lhs, const R& rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<L>>(spelling, lhs, rhs);               \
    }                                                                               \
                                                                                    \
    template <UIntVectorLike L, UIntScalarLike R>                                   \
    ShaderHandle<L> name(const L& lhs, const R& rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<L>>(spelling, lhs, rhs);               \
    }                                                                               \
                                                                                    \
    template <UIntScalarLike L, UIntVectorLike R>                                   \
    ShaderHandle<R> name(const L& lhs, const R& rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<R>>(spelling, lhs, rhs);               \
    }                                                                               \
                                                                                    \
    template <UIntVectorLike L>                                                     \
    ShaderHandle<L> name(const L& lhs, unsigned rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<L>>(                                   \
            spelling, lhs, detail::uintConstantOn(lhs, rhs));                       \
    }                                                                               \
                                                                                    \
    template <UIntVectorLike R>                                                     \
    ShaderHandle<R> name(unsigned lhs, const R& rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<R>>(                                   \
            spelling, detail::uintConstantOn(rhs, lhs), rhs);                       \
    }

EACP_UINT_VECTOR_OPERATOR(operator+, '+')
EACP_UINT_VECTOR_OPERATOR(operator-, '-')
EACP_UINT_VECTOR_OPERATOR(operator*, '*')
EACP_UINT_VECTOR_OPERATOR(operator/, '/')
EACP_UINT_VECTOR_OPERATOR(operator%, '%')
EACP_UINT_VECTOR_OPERATOR(operator&, '&')
EACP_UINT_VECTOR_OPERATOR(operator|, '|')
EACP_UINT_VECTOR_OPERATOR(operator^, '^')
EACP_UINT_VECTOR_OPERATOR(operator<<, "<<")
EACP_UINT_VECTOR_OPERATOR(operator>>, ">>")

#undef EACP_UINT_VECTOR_OPERATOR

template <UIntVectorLike T>
ShaderHandle<T> operator~(const T& value)
{
    return detail::unaryOp<ShaderHandle<T>>('~', value);
}

template <UIntVectorLike L, SameShaderHandle<L> R>
ShaderHandle<L> min(const L& a, const R& b)
{
    return detail::call2<ShaderHandle<L>>(
        a, b, ValueTypeOf<ShaderHandle<L>>::value, "min");
}

template <UIntVectorLike L, SameShaderHandle<L> R>
ShaderHandle<L> max(const L& a, const R& b)
{
    return detail::call2<ShaderHandle<L>>(
        a, b, ValueTypeOf<ShaderHandle<L>>::value, "max");
}

// Division and % truncate towards zero; mod() is the floored one, on floats.
#define EACP_INT_OPERATOR(name)                                                     \
    Int name(const Int& lhs, const Int& rhs);                                       \
    Int name(const Int& lhs, int rhs);                                              \
    Int name(int lhs, const Int& rhs);

EACP_INT_OPERATOR(operator+)
EACP_INT_OPERATOR(operator-)
EACP_INT_OPERATOR(operator*)
EACP_INT_OPERATOR(operator/)
EACP_INT_OPERATOR(operator%)
EACP_INT_OPERATOR(operator&)
EACP_INT_OPERATOR(operator|)
EACP_INT_OPERATOR(operator^)
EACP_INT_OPERATOR(operator<<)
EACP_INT_OPERATOR(operator>>)

#undef EACP_INT_OPERATOR

Int operator-(const Int& value);

Int operator~(const Int& value);

#define EACP_INT_VECTOR_OPERATOR(name, spelling)                                    \
    template <IntVectorLike L, SameShaderHandle<L> R>                               \
    ShaderHandle<L> name(const L& lhs, const R& rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<L>>(spelling, lhs, rhs);               \
    }                                                                               \
                                                                                    \
    template <IntVectorLike L, IntScalarLike R>                                     \
    ShaderHandle<L> name(const L& lhs, const R& rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<L>>(spelling, lhs, rhs);               \
    }                                                                               \
                                                                                    \
    template <IntScalarLike L, IntVectorLike R>                                     \
    ShaderHandle<R> name(const L& lhs, const R& rhs)                                \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<R>>(spelling, lhs, rhs);               \
    }                                                                               \
                                                                                    \
    template <IntVectorLike L>                                                      \
    ShaderHandle<L> name(const L& lhs, int rhs)                                     \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<L>>(                                   \
            spelling, lhs, detail::intConstantOn(lhs, rhs));                        \
    }                                                                               \
                                                                                    \
    template <IntVectorLike R>                                                      \
    ShaderHandle<R> name(int lhs, const R& rhs)                                     \
    {                                                                               \
        return detail::binaryOp<ShaderHandle<R>>(                                   \
            spelling, detail::intConstantOn(rhs, lhs), rhs);                        \
    }

EACP_INT_VECTOR_OPERATOR(operator+, '+')
EACP_INT_VECTOR_OPERATOR(operator-, '-')
EACP_INT_VECTOR_OPERATOR(operator*, '*')
EACP_INT_VECTOR_OPERATOR(operator/, '/')
EACP_INT_VECTOR_OPERATOR(operator%, '%')
EACP_INT_VECTOR_OPERATOR(operator&, '&')
EACP_INT_VECTOR_OPERATOR(operator|, '|')
EACP_INT_VECTOR_OPERATOR(operator^, '^')
EACP_INT_VECTOR_OPERATOR(operator<<, "<<")
EACP_INT_VECTOR_OPERATOR(operator>>, ">>")

#undef EACP_INT_VECTOR_OPERATOR

template <IntVectorLike T>
ShaderHandle<T> operator-(const T& value)
{
    return detail::unaryOp<ShaderHandle<T>>('-', value);
}

template <IntVectorLike T>
ShaderHandle<T> operator~(const T& value)
{
    return detail::unaryOp<ShaderHandle<T>>('~', value);
}

template <IntVectorLike L, SameShaderHandle<L> R>
ShaderHandle<L> min(const L& a, const R& b)
{
    return detail::call2<ShaderHandle<L>>(
        a, b, ValueTypeOf<ShaderHandle<L>>::value, "min");
}

template <IntVectorLike L, SameShaderHandle<L> R>
ShaderHandle<L> max(const L& a, const R& b)
{
    return detail::call2<ShaderHandle<L>>(
        a, b, ValueTypeOf<ShaderHandle<L>>::value, "max");
}

template <IntVectorLike T>
ShaderHandle<T> abs(const T& value)
{
    return detail::call<ShaderHandle<T>>(
        value, ValueTypeOf<ShaderHandle<T>>::value, "abs");
}

#define EACP_INT_COMPARISON(name)                                                   \
    Bool name(const Int& lhs, const Int& rhs);                                      \
    Bool name(const Int& lhs, int rhs);                                             \
    Bool name(int lhs, const Int& rhs);

EACP_INT_COMPARISON(operator<)
EACP_INT_COMPARISON(operator<=)
EACP_INT_COMPARISON(operator>)
EACP_INT_COMPARISON(operator>=)
EACP_INT_COMPARISON(operator==)
EACP_INT_COMPARISON(operator!=)

#undef EACP_INT_COMPARISON

#define EACP_UINT_COMPARISON(name)                                                  \
    Bool name(const UInt& lhs, const UInt& rhs);                                    \
    Bool name(const UInt& lhs, unsigned rhs);                                       \
    Bool name(unsigned lhs, const UInt& rhs);

EACP_UINT_COMPARISON(operator<)
EACP_UINT_COMPARISON(operator<=)
EACP_UINT_COMPARISON(operator>)
EACP_UINT_COMPARISON(operator>=)
EACP_UINT_COMPARISON(operator==)
EACP_UINT_COMPARISON(operator!=)

#undef EACP_UINT_COMPARISON

Int min(const Int& a, const Int& b);

Int min(const Int& a, int b);

Int min(int a, const Int& b);

Int max(const Int& a, const Int& b);

Int max(const Int& a, int b);

Int max(int a, const Int& b);

Int abs(const Int& value);

// WGSL's bit functions, componentwise, defined for every input on every backend.
template <typename T>
concept IntegerValueLike = UIntValueLike<T> || IntValueLike<T>;

template <typename T>
concept BitFieldArgument = UIntScalarLike<T> || std::integral<T>;

namespace detail
{
template <typename T>
ShaderHandle<T> bitCall(const T& value, const char* name)
{
    return call<ShaderHandle<T>>(value, ValueTypeOf<ShaderHandle<T>>::value, name);
}

template <std::integral T>
ValueHandle bitFieldOperand(const ValueHandle& anchor, T literal)
{
    return uintConstantOn(anchor, static_cast<unsigned>(literal));
}

template <UIntScalarLike T>
ValueHandle bitFieldOperand(const ValueHandle&, const T& value)
{
    return value;
}
} // namespace detail

template <IntegerValueLike T>
ShaderHandle<T> countOneBits(const T& value)
{
    return detail::bitCall(value, "eacpCountOneBits");
}

template <IntegerValueLike T>
ShaderHandle<T> reverseBits(const T& value)
{
    return detail::bitCall(value, "eacpReverseBits");
}

// 32 for a zero, as WGSL has it.
template <IntegerValueLike T>
ShaderHandle<T> countLeadingZeros(const T& value)
{
    return detail::bitCall(value, "eacpCountLeadingZeros");
}

template <IntegerValueLike T>
ShaderHandle<T> countTrailingZeros(const T& value)
{
    return detail::bitCall(value, "eacpCountTrailingZeros");
}

// The index of the highest set bit, or all ones (-1) for zero. On an Int it is
// the highest bit that differs from the sign bit, so -1 answers for -1 too.
template <IntegerValueLike T>
ShaderHandle<T> firstLeadingBit(const T& value)
{
    return detail::bitCall(value, "eacpFirstLeadingBit");
}

// The index of the lowest set bit, or all ones (-1) for zero.
template <IntegerValueLike T>
ShaderHandle<T> firstTrailingBit(const T& value)
{
    return detail::bitCall(value, "eacpFirstTrailingBit");
}

// Zero-filled on a UInt, sign-extended on an Int; offset and count are clamped
// into the word.
template <IntegerValueLike T, BitFieldArgument O, BitFieldArgument C>
ShaderHandle<T> extractBits(const T& value, const O& offset, const C& count)
{
    return detail::call3<ShaderHandle<T>>(value,
                                          detail::bitFieldOperand(value, offset),
                                          detail::bitFieldOperand(value, count),
                                          ValueTypeOf<ShaderHandle<T>>::value,
                                          "eacpExtractBits");
}

// `value` with `count` bits from `offset` replaced by the low bits of
// `newBits`, clamped as extractBits is; a count of zero leaves it unchanged.
template <IntegerValueLike T,
          SameShaderHandle<T> N,
          BitFieldArgument O,
          BitFieldArgument C>
ShaderHandle<T>
    insertBits(const T& value, const N& newBits, const O& offset, const C& count)
{
    const ShaderHandle<T>& base = value;
    const ShaderHandle<T>& bits = newBits;

    auto args = Vector<int> {};
    args.add(base.node);
    args.add(bits.node);
    args.add(detail::bitFieldOperand(base, offset).node);
    args.add(detail::bitFieldOperand(base, count).node);

    auto result = ShaderHandle<T> {};
    result.graph = base.graph;
    result.node = base.graph->addCall(
        ValueTypeOf<ShaderHandle<T>>::value, "eacpInsertBits", args);
    return result;
}

namespace detail
{
template <typename Result, typename T>
Result convertTo(const T& value)
{
    constexpr auto type = ValueTypeOf<Result>::value;
    return call<Result>(value, type, typeName(type));
}
} // namespace detail

Float toFloat(const Int& value);

// true is 1, false 0.
Int toInt(const Bool& value);

Float toFloat(const Bool& value);

// Truncates towards zero.
template <ShaderScalarLike T>
Int toInt(const T& value)
{
    return detail::convertTo<Int>(value);
}

Int toInt(const UInt& value);

UInt toUInt(const Int& value);

// The bits, not the value: 1.0f is 0x3f800000. Exact for every pattern.
UInt asUInt(const Float& value);

Float asFloat(const UInt& value);

// .x is the low sixteen bits, .y the high. Exact.
Float2 unpackHalf2(const UInt& bits);

// .x in the low sixteen bits. Metal rounds to nearest even, D3D towards zero, so
// a value fp16 cannot hold may differ by an ulp between them.
UInt packHalf2(const Float2& values);

// .x is the low sixteen bits, .y the high. Exact.
Float2 unpackBFloat16x2(const UInt& bits);

// .x in the low sixteen bits; nearest even, bit-identical on every backend.
UInt packBFloat16x2(const Float2& values);

// .x is the low byte, .w the high.
Float4 unpackInt8x4(const UInt& bits);

Float4 unpackUInt8x4(const UInt& bits);

// .x in the low byte. A value outside [-128, 127] wraps rather than saturating.
UInt packInt8x4(const Int4& values);

UInt packUInt8x4(const UInt4& values);

// WGSL's pack4x8unorm and kin, .x in the low bits; ties round up everywhere.
UInt packUnorm8x4(const Float4& values);

UInt packSnorm8x4(const Float4& values);

UInt packUnorm16x2(const Float2& values);

UInt packSnorm16x2(const Float2& values);

// A signed field clamps to -1, so -128 and -127 both read as -1.
Float4 unpackUnorm8x4(const UInt& bits);

Float4 unpackSnorm8x4(const UInt& bits);

Float2 unpackUnorm16x2(const UInt& bits);

Float2 unpackSnorm16x2(const UInt& bits);

Float4Pair unpackInt4x8(const UInt& bits);

Float4Pair unpackUInt4x8(const UInt& bits);

// Truncates towards zero.
template <ShaderScalarLike T>
UInt toUInt(const T& value)
{
    return detail::convertTo<UInt>(value);
}

template <ShaderShape<Float2> T>
Int2 toInt(const T& value)
{
    return detail::convertTo<Int2>(value);
}

template <ShaderShape<Float3> T>
Int3 toInt(const T& value)
{
    return detail::convertTo<Int3>(value);
}

template <ShaderShape<Float4> T>
Int4 toInt(const T& value)
{
    return detail::convertTo<Int4>(value);
}

template <SameShaderHandle<Int2> T>
Float2 toFloat(const T& value)
{
    return detail::convertTo<Float2>(value);
}

template <SameShaderHandle<Int3> T>
Float3 toFloat(const T& value)
{
    return detail::convertTo<Float3>(value);
}

template <SameShaderHandle<Int4> T>
Float4 toFloat(const T& value)
{
    return detail::convertTo<Float4>(value);
}

#define EACP_UINT_VECTOR_CONVERSIONS(Width)                                         \
    template <ShaderShape<Float##Width> T>                                          \
    UInt##Width toUInt(const T& value)                                              \
    {                                                                               \
        return detail::convertTo<UInt##Width>(value);                               \
    }                                                                               \
                                                                                    \
    template <SameShaderHandle<Int##Width> T>                                       \
    UInt##Width toUInt(const T& value)                                              \
    {                                                                               \
        return detail::convertTo<UInt##Width>(value);                               \
    }                                                                               \
                                                                                    \
    template <SameShaderHandle<UInt##Width> T>                                      \
    Int##Width toInt(const T& value)                                                \
    {                                                                               \
        return detail::convertTo<Int##Width>(value);                                \
    }                                                                               \
                                                                                    \
    template <SameShaderHandle<UInt##Width> T>                                      \
    Float##Width toFloat(const T& value)                                            \
    {                                                                               \
        return detail::convertTo<Float##Width>(value);                              \
    }                                                                               \
                                                                                    \
    template <ShaderShape<Float##Width> T>                                          \
    UInt##Width asUInt(const T& value)                                              \
    {                                                                               \
        return detail::call<UInt##Width>(                                           \
            value, ValueType::UInt##Width, "as_type<uint" #Width ">");              \
    }                                                                               \
                                                                                    \
    template <SameShaderHandle<UInt##Width> T>                                      \
    Float##Width asFloat(const T& value)                                            \
    {                                                                               \
        return detail::call<Float##Width>(                                          \
            value, ValueType::Float##Width, "as_type<float" #Width ">");            \
    }

EACP_UINT_VECTOR_CONVERSIONS(2)
EACP_UINT_VECTOR_CONVERSIONS(3)
EACP_UINT_VECTOR_CONVERSIONS(4)

#undef EACP_UINT_VECTOR_CONVERSIONS

// toHalf rounds to the nearest half; a magnitude past 65504 becomes infinity.
Half toHalf(const UInt& value);

Half toHalf(const Int& value);

Half toHalf(const Bool& value);

template <ShaderShape<Float> T>
Half toHalf(const T& value)
{
    return detail::convertTo<Half>(value);
}

template <ShaderShape<Half> T>
Float toFloat(const T& value)
{
    return detail::convertTo<Float>(value);
}

#define EACP_HALF_VECTOR_CONVERSIONS(Width)                                         \
    template <ShaderShape<Float##Width> T>                                          \
    Half##Width toHalf(const T& value)                                              \
    {                                                                               \
        return detail::convertTo<Half##Width>(value);                               \
    }                                                                               \
                                                                                    \
    template <SameShaderHandle<Int##Width> T>                                       \
    Half##Width toHalf(const T& value)                                              \
    {                                                                               \
        return detail::convertTo<Half##Width>(value);                               \
    }                                                                               \
                                                                                    \
    template <SameShaderHandle<UInt##Width> T>                                      \
    Half##Width toHalf(const T& value)                                              \
    {                                                                               \
        return detail::convertTo<Half##Width>(value);                               \
    }                                                                               \
                                                                                    \
    template <ShaderShape<Half##Width> T>                                           \
    Float##Width toFloat(const T& value)                                            \
    {                                                                               \
        return detail::convertTo<Float##Width>(value);                              \
    }                                                                               \
                                                                                    \
    template <ShaderShape<Half##Width> T>                                           \
    Int##Width toInt(const T& value)                                                \
    {                                                                               \
        return detail::convertTo<Int##Width>(value);                                \
    }                                                                               \
                                                                                    \
    template <ShaderShape<Half##Width> T>                                           \
    UInt##Width toUInt(const T& value)                                              \
    {                                                                               \
        return detail::convertTo<UInt##Width>(value);                               \
    }

EACP_HALF_VECTOR_CONVERSIONS(2)
EACP_HALF_VECTOR_CONVERSIONS(3)
EACP_HALF_VECTOR_CONVERSIONS(4)

#undef EACP_HALF_VECTOR_CONVERSIONS

// Elements may read a uniform or a varying, never a Var. A literal index is
// checked; an Int one past the end is undefined, so mask or clamp it.
template <typename T, int Size>
struct ConstantArray
{
    T operator[](const Int& index) const
    {
        auto result = T {};
        result.graph = graph;
        result.node = graph->addArrayRead(slot, index.node);
        return result;
    }

    T operator[](int index) const
    {
        assert(index >= 0 && index < Size
               && "eacp: constant-array index out of range");

        auto result = T {};
        result.graph = graph;
        result.node = graph->addArrayRead(slot, graph->addIntConstant(index));
        return result;
    }

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

namespace detail
{
template <typename T>
struct StoredHandleOf
{
    using type = ShaderHandle<T>;
};

template <ShaderMatrixLike T>
struct StoredHandleOf<T>
{
    using type = MatrixBase<T>;
};

template <typename T>
using StoredHandle = typename StoredHandleOf<T>::type;
} // namespace detail

template <typename T>
concept PrivateArrayIndex = std::same_as<T, int> || std::same_as<T, unsigned>
                            || SameShaderHandle<T, Int> || SameShaderHandle<T, UInt>;

// From privateArray(); zeroed unless given values. An Int or UInt index is
// clamped into [0, Size), a literal one checked. Non-copyable, as a Var is.
template <typename T, int Size>
struct PrivateArray
{
    static_assert(Size > 0, "eacp: a private array has at least one element");

    PrivateArray(ShaderGraph& graphToUse, int slotToUse)
        : graph(&graphToUse)
        , slot(slotToUse)
    {
    }

    PrivateArray(const PrivateArray&) = delete;
    PrivateArray(PrivateArray&&) = delete;

    template <PrivateArrayIndex Index>
    T operator[](const Index& index) const
    {
        auto result = T {};
        result.graph = graph;
        result.node = graph->addVarElementRead(slot, indexNode(index));
        return result;
    }

    template <PrivateArrayIndex Index>
    void set(const Index& index, const T& value) const
    {
        graph->assignElement(slot, indexNode(index), value.node);
    }

    template <PrivateArrayIndex Index>
    void set(const Index& index, float value) const
        requires std::same_as<T, Float>
    {
        graph->assignElement(slot, indexNode(index), graph->addConstant(value));
    }

    template <PrivateArrayIndex Index>
    void set(const Index& index, float value) const
        requires std::same_as<T, Half>
    {
        graph->assignElement(slot, indexNode(index), graph->addHalfConstant(value));
    }

    template <PrivateArrayIndex Index>
    void set(const Index& index, int value) const
        requires std::same_as<T, Int>
    {
        graph->assignElement(slot, indexNode(index), graph->addIntConstant(value));
    }

    template <PrivateArrayIndex Index>
    void set(const Index& index, unsigned value) const
        requires std::same_as<T, UInt>
    {
        graph->assignElement(slot, indexNode(index), graph->addUIntConstant(value));
    }

    template <PrivateArrayIndex Index>
    void set(const Index& index, bool value) const
        requires std::same_as<T, Bool>
    {
        graph->assignElement(slot, indexNode(index), graph->addBoolConstant(value));
    }

    static constexpr int size() { return Size; }

    ShaderGraph* graph = nullptr;
    int slot = -1;

private:
    int indexNode(int index) const
    {
        assert(index >= 0 && index < Size
               && "eacp: private-array index out of range");
        return graph->addIntConstant(index);
    }

    int indexNode(unsigned index) const
    {
        assert(index < (unsigned) Size && "eacp: private-array index out of range");
        return graph->addIntConstant((int) index);
    }

    template <ShaderHandleLike Index>
    int indexNode(const Index& index) const
    {
        return index.node;
    }
};

// Written with write(shared, index, value); another thread of the group sees a
// write only after barrier().
template <typename T>
struct Shared
{
    static_assert(!isHalf(ValueTypeOf<T>::value),
                  "eacp: threadgroup memory holds no f16 yet. Keep the tile in "
                  "Float and convert with toHalf() where it is read.");

    T operator[](const UInt& index) const
    {
        auto result = T {};
        result.graph = graph;
        result.node = graph->addSharedRead(slot, index.node);
        return result;
    }

    T operator[](unsigned index) const
    {
        auto result = T {};
        result.graph = graph;
        result.node = graph->addSharedRead(slot, graph->addUIntConstant(index));
        return result;
    }

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// Starts uninitialised: write() the elements and barrier() before the first
// atomic. Read through load().
template <typename T>
struct SharedAtomic
{
    static_assert(std::same_as<T, UInt> || std::same_as<T, Int>,
                  "eacp: a shared atomic holds UInt or Int");

    T load(const UInt& index) const
    {
        auto result = T {};
        result.graph = graph;
        result.node = graph->addSharedRead(slot, index.node);
        return result;
    }

    T load(unsigned index) const
    {
        auto result = T {};
        result.graph = graph;
        result.node = graph->addSharedRead(slot, graph->addUIntConstant(index));
        return result;
    }

    ShaderGraph* graph = nullptr;
    int slot = -1;
};

// Weak: exchanged may be false although oldValue equals the comparand, so retry.
template <typename T>
struct CompareExchangeResult
{
    T oldValue;
    Bool exchanged;
};

namespace detail
{
UInt atomicValueOf(const AtomicBuffer&);
Int atomicValueOf(const IntAtomicBuffer&);

template <typename T>
T atomicValueOf(const SharedAtomic<T>&);

constexpr MemorySpace atomicMemoryOf(const AtomicBuffer&)
{
    return MemorySpace::Buffer;
}

constexpr MemorySpace atomicMemoryOf(const IntAtomicBuffer&)
{
    return MemorySpace::Buffer;
}

template <typename T>
constexpr MemorySpace atomicMemoryOf(const SharedAtomic<T>&)
{
    return MemorySpace::Shared;
}
} // namespace detail

template <typename T>
concept AtomicStorage = requires(const T& target) { detail::atomicValueOf(target); };

template <AtomicStorage T>
using AtomicValue = decltype(detail::atomicValueOf(std::declval<const T&>()));

template <typename T>
class AtomicOperand
{
public:
    using Literal = std::conditional_t<std::same_as<T, Int>, int, unsigned>;

    template <typename V>
        requires std::convertible_to<const V&, T>
    AtomicOperand(const V& value)
        : node(static_cast<T>(value).node)
    {
    }

    AtomicOperand(Literal value)
        : literal(value)
    {
    }

    int nodeOn(ShaderGraph& graph) const
    {
        if (node >= 0)
            return node;

        if constexpr (std::same_as<T, Int>)
            return graph.addIntConstant(literal);
        else
            return graph.addUIntConstant(literal);
    }

private:
    int node = -1;
    Literal literal {};
};

using AtomicIndex = AtomicOperand<UInt>;

// An 8x8 tile held across a SIMD group. Every thread of the group must reach
// every operation on it, with the same offsets and strides.
struct SimdMatrix
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};

UInt min(const UInt& a, const UInt& b);

UInt min(const UInt& a, unsigned b);

UInt max(const UInt& a, const UInt& b);

UInt max(const UInt& a, unsigned b);

namespace detail
{
template <typename Result, typename A, typename B>
Result matrixMul(const A& a, const B& b)
{
    auto result = Result {};
    result.graph = a.graph;
    result.node = a.graph->addMul(ValueTypeOf<Result>::value, a.node, b.node);
    return result;
}
} // namespace detail

Float2 operator*(const Float2x2& matrix, const Float2& vector);

Float3 operator*(const Float3x3& matrix, const Float3& vector);

Float4 operator*(const Float4x4& matrix, const Float4& vector);

// The product against the matrix's rows: the transpose's matrix * vector.
Float2 operator*(const Float2& vector, const Float2x2& matrix);

Float3 operator*(const Float3& vector, const Float3x3& matrix);

Float4 operator*(const Float4& vector, const Float4x4& matrix);

Float2x2 operator*(const Float2x2& a, const Float2x2& b);

Float3x3 operator*(const Float3x3& a, const Float3x3& b);

Float4x4 operator*(const Float4x4& a, const Float4x4& b);

template <ShaderMatrixLike M>
    requires(M::columns != M::rows || M::isHalf)
VectorOfFamily<M::rows, M::isHalf>
    operator*(const M& matrix, const VectorOfFamily<M::columns, M::isHalf>& vector)
{
    return detail::matrixMul<VectorOfFamily<M::rows, M::isHalf>>(matrix, vector);
}

template <ShaderMatrixLike M>
    requires(M::columns != M::rows || M::isHalf)
VectorOfFamily<M::columns, M::isHalf>
    operator*(const VectorOfFamily<M::rows, M::isHalf>& vector, const M& matrix)
{
    return detail::matrixMul<VectorOfFamily<M::columns, M::isHalf>>(vector, matrix);
}

template <ShaderMatrixLike A, ShaderMatrixLike B>
    requires(A::isHalf == B::isHalf && A::columns == B::rows
             && (A::isHalf || !(A::columns == A::rows && B::columns == B::rows)))
MatrixOfFamily<B::columns, A::rows, A::isHalf> operator*(const A& a, const B& b)
{
    return detail::matrixMul<MatrixOfFamily<B::columns, A::rows, A::isHalf>>(a, b);
}

template <ShaderMatrixLike A, ShaderMatrixLike B>
    requires(A::isHalf == B::isHalf && A::columns == B::columns
             && A::rows == B::rows)
MatrixBase<A> operator+(const A& a, const B& b)
{
    return detail::binaryOp<MatrixBase<A>>('+', a, b);
}

template <ShaderMatrixLike A, ShaderMatrixLike B>
    requires(A::isHalf == B::isHalf && A::columns == B::columns
             && A::rows == B::rows)
MatrixBase<A> operator-(const A& a, const B& b)
{
    return detail::binaryOp<MatrixBase<A>>('-', a, b);
}

#define EACP_MATRIX_SCALE(Matrix, Scalar)                                           \
    template <ShaderShape<Scalar> S>                                                \
    Matrix operator*(const Matrix& matrix, const S& scalar)                         \
    {                                                                               \
        return detail::binaryOp<Matrix>('*', matrix, scalar);                       \
    }                                                                               \
                                                                                    \
    template <ShaderShape<Scalar> S>                                                \
    Matrix operator*(const S& scalar, const Matrix& matrix)                         \
    {                                                                               \
        return detail::binaryOp<Matrix>('*', scalar, matrix);                       \
    }                                                                               \
                                                                                    \
    Matrix operator*(const Matrix& matrix, float scalar);                           \
    Matrix operator*(float scalar, const Matrix& matrix);                           \
                                                                                    \
    template <ShaderShape<Scalar> S>                                                \
    Matrix operator/(const Matrix& matrix, const S& scalar)                         \
    {                                                                               \
        return detail::binaryOp<Matrix>('/', matrix, scalar);                       \
    }                                                                               \
                                                                                    \
    Matrix operator/(const Matrix& matrix, float scalar);

EACP_MATRIX_SCALE(Float2x2, Float)
EACP_MATRIX_SCALE(Float3x3, Float)
EACP_MATRIX_SCALE(Float4x4, Float)
EACP_MATRIX_SCALE(Float2x3, Float)
EACP_MATRIX_SCALE(Float2x4, Float)
EACP_MATRIX_SCALE(Float3x2, Float)
EACP_MATRIX_SCALE(Float3x4, Float)
EACP_MATRIX_SCALE(Float4x2, Float)
EACP_MATRIX_SCALE(Float4x3, Float)
EACP_MATRIX_SCALE(Half2x2, Half)
EACP_MATRIX_SCALE(Half3x3, Half)
EACP_MATRIX_SCALE(Half4x4, Half)
EACP_MATRIX_SCALE(Half2x3, Half)
EACP_MATRIX_SCALE(Half2x4, Half)
EACP_MATRIX_SCALE(Half3x2, Half)
EACP_MATRIX_SCALE(Half3x4, Half)
EACP_MATRIX_SCALE(Half4x2, Half)
EACP_MATRIX_SCALE(Half4x3, Half)

#undef EACP_MATRIX_SCALE

// From its columns, as Metal's float4x4(c0, c1, c2, c3).
Float2x2 float2x2(const Float2& c0, const Float2& c1);

Float3x3 float3x3(const Float3& c0, const Float3& c1, const Float3& c2);

Float4x4
    float4x4(const Float4& c0, const Float4& c1, const Float4& c2, const Float4& c3);

Float2x3 float2x3(const Float3& c0, const Float3& c1);

Float2x4 float2x4(const Float4& c0, const Float4& c1);

Float3x2 float3x2(const Float2& c0, const Float2& c1, const Float2& c2);

Float3x4 float3x4(const Float4& c0, const Float4& c1, const Float4& c2);

Float4x2
    float4x2(const Float2& c0, const Float2& c1, const Float2& c2, const Float2& c3);

Float4x3
    float4x3(const Float3& c0, const Float3& c1, const Float3& c2, const Float3& c3);

Float2x2 transpose(const Float2x2& matrix);

Float3x3 transpose(const Float3x3& matrix);

Float4x4 transpose(const Float4x4& matrix);

Float3x2 transpose(const Float2x3& matrix);

Float4x2 transpose(const Float2x4& matrix);

Float2x3 transpose(const Float3x2& matrix);

Float4x3 transpose(const Float3x4& matrix);

Float2x4 transpose(const Float4x2& matrix);

Float3x4 transpose(const Float4x3& matrix);

Float determinant(const Float2x2& matrix);

Float determinant(const Float3x3& matrix);

Float determinant(const Float4x4& matrix);

Half2x2 half2x2(const Half2& c0, const Half2& c1);

Half3x3 half3x3(const Half3& c0, const Half3& c1, const Half3& c2);

Half4x4 half4x4(const Half4& c0, const Half4& c1, const Half4& c2, const Half4& c3);

Half2x3 half2x3(const Half3& c0, const Half3& c1);

Half2x4 half2x4(const Half4& c0, const Half4& c1);

Half3x2 half3x2(const Half2& c0, const Half2& c1, const Half2& c2);

Half3x4 half3x4(const Half4& c0, const Half4& c1, const Half4& c2);

Half4x2 half4x2(const Half2& c0, const Half2& c1, const Half2& c2, const Half2& c3);

Half4x3 half4x3(const Half3& c0, const Half3& c1, const Half3& c2, const Half3& c3);

template <ShaderMatrixLike M>
    requires(M::isHalf)
HalfMatrixOf<M::rows, M::columns> transpose(const M& matrix)
{
    using Result = HalfMatrixOf<M::rows, M::columns>;
    return detail::call<Result>(matrix, ValueTypeOf<Result>::value, "transpose");
}

template <ShaderMatrixLike M>
    requires(M::isHalf && M::columns == M::rows)
Half determinant(const M& matrix)
{
    return detail::call<Half>(matrix, ValueType::Half, "determinant");
}

template <typename T>
concept ShaderComponent = FloatValueLike<T> || std::is_arithmetic_v<T>;

template <typename T>
concept HalfComponent = HalfValueLike<T> || std::is_arithmetic_v<T>;

namespace detail
{
template <typename T>
constexpr int componentsOf()
{
    if constexpr (std::is_arithmetic_v<T>)
        return 1;
    else
        return componentCount(ValueTypeOf<ShaderBase<T>>::value);
}

constexpr ShaderGraph* graphOf()
{
    return nullptr;
}

template <typename First, typename... Rest>
ShaderGraph* graphOf(const First& first, const Rest&... rest)
{
    if constexpr (std::is_arithmetic_v<First>)
        return graphOf(rest...);
    else
        return first.graph;
}

template <typename T>
int nodeOf(ShaderGraph& graph, const T& value, ValueType type)
{
    if constexpr (std::is_arithmetic_v<T>)
        return isHalf(type) ? graph.addHalfConstant((float) value)
                            : graph.addConstant((float) value);
    else
        return ShaderBase<T>(value).node;
}

template <typename Result, typename... Args>
Result constructFrom(ValueType type, const Args&... args)
{
    auto& graph = *graphOf(args...);

    auto nodes = Vector<int> {};
    (nodes.add(nodeOf(graph, args, type)), ...);

    auto result = Result {};
    result.graph = &graph;
    result.node = graph.addConstruct(type, std::move(nodes));
    return result;
}
} // namespace detail

template <int Width, typename... Args>
concept ComponentsFor = (ShaderComponent<Args> && ...)
                        && (detail::componentsOf<Args>() + ... + 0) == Width
                        && (ShaderValueLike<Args> || ...);

template <int Width, typename... Args>
concept HalfComponentsFor =
    (HalfComponent<Args> && ...) && (detail::componentsOf<Args>() + ... + 0) == Width
    && (ShaderValueLike<Args> || ...);

// Any mix of handles and literals filling the width, at least one a handle; an
// all-literal vector goes through constant().
template <typename... Args>
    requires ComponentsFor<2, Args...>
Float2 float2(const Args&... args)
{
    return detail::constructFrom<Float2>(ValueType::Float2, args...);
}

template <typename... Args>
    requires ComponentsFor<3, Args...>
Float3 float3(const Args&... args)
{
    return detail::constructFrom<Float3>(ValueType::Float3, args...);
}

template <typename... Args>
    requires ComponentsFor<4, Args...>
Float4 float4(const Args&... args)
{
    return detail::constructFrom<Float4>(ValueType::Float4, args...);
}

template <typename... Args>
    requires HalfComponentsFor<2, Args...>
Half2 half2(const Args&... args)
{
    return detail::constructFrom<Half2>(ValueType::Half2, args...);
}

template <typename... Args>
    requires HalfComponentsFor<3, Args...>
Half3 half3(const Args&... args)
{
    return detail::constructFrom<Half3>(ValueType::Half3, args...);
}

template <typename... Args>
    requires HalfComponentsFor<4, Args...>
Half4 half4(const Args&... args)
{
    return detail::constructFrom<Half4>(ValueType::Half4, args...);
}

namespace detail
{
template <typename T>
constexpr int handleComponentsOf()
{
    if constexpr (std::is_arithmetic_v<T>)
        return 1;
    else
        return componentCount(ValueTypeOf<ShaderHandle<T>>::value);
}

constexpr ShaderGraph* handleGraphOf()
{
    return nullptr;
}

template <typename First, typename... Rest>
ShaderGraph* handleGraphOf(const First& first, const Rest&... rest)
{
    if constexpr (std::is_arithmetic_v<First>)
        return handleGraphOf(rest...);
    else
        return first.graph;
}

template <ValueType Literals, typename T>
int componentNodeOf(ShaderGraph& graph, const T& value)
{
    if constexpr (!std::is_arithmetic_v<T>)
        return ShaderHandle<T>(value).node;
    else if constexpr (Literals == ValueType::UInt)
        return graph.addUIntConstant((unsigned) value);
    else if constexpr (Literals == ValueType::Int)
        return graph.addIntConstant((int) value);
    else
        return graph.addBoolConstant(value != 0);
}

template <typename Result, ValueType Literals, typename... Args>
Result buildFrom(const Args&... args)
{
    auto& graph = *handleGraphOf(args...);

    auto nodes = Vector<int> {};
    (nodes.add(componentNodeOf<Literals>(graph, args)), ...);

    auto result = Result {};
    result.graph = &graph;
    result.node = graph.addConstruct(ValueTypeOf<Result>::value, std::move(nodes));
    return result;
}
} // namespace detail

template <int Width, typename... Args>
concept UIntComponentsFor =
    ((UIntValueLike<Args> || std::is_integral_v<Args>) && ...)
    && (detail::handleComponentsOf<Args>() + ... + 0) == Width
    && (UIntValueLike<Args> || ...);

template <int Width, typename... Args>
concept IntComponentsFor = ((IntValueLike<Args> || std::is_integral_v<Args>) && ...)
                           && (detail::handleComponentsOf<Args>() + ... + 0) == Width
                           && (IntValueLike<Args> || ...);

template <int Width, typename... Args>
concept BoolComponentsFor =
    ((BoolValueLike<Args> || std::is_same_v<Args, bool>) && ...)
    && (detail::handleComponentsOf<Args>() + ... + 0) == Width
    && (BoolValueLike<Args> || ...);

template <typename... Args>
    requires UIntComponentsFor<2, Args...>
UInt2 uint2(const Args&... args)
{
    return detail::buildFrom<UInt2, ValueType::UInt>(args...);
}

template <typename... Args>
    requires UIntComponentsFor<3, Args...>
UInt3 uint3(const Args&... args)
{
    return detail::buildFrom<UInt3, ValueType::UInt>(args...);
}

template <typename... Args>
    requires UIntComponentsFor<4, Args...>
UInt4 uint4(const Args&... args)
{
    return detail::buildFrom<UInt4, ValueType::UInt>(args...);
}

template <typename... Args>
    requires IntComponentsFor<2, Args...>
Int2 int2(const Args&... args)
{
    return detail::buildFrom<Int2, ValueType::Int>(args...);
}

template <typename... Args>
    requires IntComponentsFor<3, Args...>
Int3 int3(const Args&... args)
{
    return detail::buildFrom<Int3, ValueType::Int>(args...);
}

template <typename... Args>
    requires IntComponentsFor<4, Args...>
Int4 int4(const Args&... args)
{
    return detail::buildFrom<Int4, ValueType::Int>(args...);
}

template <typename... Args>
    requires BoolComponentsFor<2, Args...>
Bool2 bool2(const Args&... args)
{
    return detail::buildFrom<Bool2, ValueType::Bool>(args...);
}

template <typename... Args>
    requires BoolComponentsFor<3, Args...>
Bool3 bool3(const Args&... args)
{
    return detail::buildFrom<Bool3, ValueType::Bool>(args...);
}

template <typename... Args>
    requires BoolComponentsFor<4, Args...>
Bool4 bool4(const Args&... args)
{
    return detail::buildFrom<Bool4, ValueType::Bool>(args...);
}
} // namespace eacp::GPU
