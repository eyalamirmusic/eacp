#include "ShaderValue.h"

#include "SwizzleGrid.h"

#include <cassert>

namespace eacp::GPU
{
namespace detail
{
#define EACP_DEFINE_SWIZZLE_1(a)                                                    \
    template <typename Group, int Width>                                            \
    typename Group::Component Swizzles<Group, Width>::a() const                     \
        requires(spellableAt(Width, #a))                                            \
    {                                                                               \
        return swizzle<typename Group::Component>(Group::componentType, #a);        \
    }

#define EACP_DEFINE_SWIZZLE_2(a, b)                                                 \
    template <typename Group, int Width>                                            \
    typename Group::Pair Swizzles<Group, Width>::a##b() const                       \
        requires(spellableAt(Width, #a #b))                                         \
    {                                                                               \
        return swizzle<typename Group::Pair>(Group::pairType, #a #b);               \
    }

#define EACP_DEFINE_SWIZZLE_3(a, b, c)                                              \
    template <typename Group, int Width>                                            \
    typename Group::Triple Swizzles<Group, Width>::a##b##c() const                  \
        requires(spellableAt(Width, #a #b #c))                                      \
    {                                                                               \
        return swizzle<typename Group::Triple>(Group::tripleType, #a #b #c);        \
    }

#define EACP_DEFINE_SWIZZLE_4(a, b, c, d)                                           \
    template <typename Group, int Width>                                            \
    typename Group::Quad Swizzles<Group, Width>::a##b##c##d() const                 \
        requires(spellableAt(Width, #a #b #c #d))                                   \
    {                                                                               \
        return swizzle<typename Group::Quad>(Group::quadType, #a #b #c #d);         \
    }

EACP_SWIZZLES(EACP_DEFINE_SWIZZLE_1,
              EACP_DEFINE_SWIZZLE_2,
              EACP_DEFINE_SWIZZLE_3,
              EACP_DEFINE_SWIZZLE_4)

#undef EACP_DEFINE_SWIZZLE_1
#undef EACP_DEFINE_SWIZZLE_2
#undef EACP_DEFINE_SWIZZLE_3
#undef EACP_DEFINE_SWIZZLE_4
#undef EACP_SWIZZLES
#undef EACP_SWIZZLE_PAIR_ROW
#undef EACP_SWIZZLE_TRIPLE_COLUMN
#undef EACP_SWIZZLE_TRIPLE_ROW
#undef EACP_SWIZZLE_QUAD_ELEMENT
#undef EACP_SWIZZLE_QUAD_COLUMN
#undef EACP_SWIZZLE_QUAD_ROW

template struct Swizzles<Floats, 2>;
template struct Swizzles<Floats, 3>;
template struct Swizzles<Floats, 4>;
template struct Swizzles<UInts, 2>;
template struct Swizzles<UInts, 3>;
template struct Swizzles<UInts, 4>;
template struct Swizzles<Ints, 2>;
template struct Swizzles<Ints, 3>;
template struct Swizzles<Ints, 4>;
template struct Swizzles<Bools, 2>;
template struct Swizzles<Bools, 3>;
template struct Swizzles<Bools, 4>;
template struct Swizzles<Halves, 2>;
template struct Swizzles<Halves, 3>;
template struct Swizzles<Halves, 4>;
} // namespace detail

Float4 sample(const Texture2D& texture, const Float2& coordinates)
{
    auto result = Float4 {};
    result.graph = texture.graph;
    result.node = texture.graph->addSample(texture.slot, coordinates.node);
    return result;
}

Float4 sample(const TextureCube& texture, const Float3& direction)
{
    auto result = Float4 {};
    result.graph = texture.graph;
    result.node = texture.graph->addSample(texture.slot, direction.node);
    return result;
}

Float sample(const TextureDepth2D& texture, const Float2& coordinates)
{
    assert(texture.graph->textureSampling(texture.slot).compare
           == TextureCompare::None);

    auto result = Float {};
    result.graph = texture.graph;
    result.node = texture.graph->addDepthSample(texture.slot, coordinates.node);
    return result;
}

namespace
{
template <typename Result, typename Texture>
Result
    layerSampleOf(const Texture& texture, const Float2& coordinates, int layerNode)
{
    auto result = Result {};
    result.graph = texture.graph;
    result.node =
        texture.graph->addLayerSample(texture.slot, coordinates.node, layerNode);
    return result;
}

template <typename Texture>
void assertCompares(const Texture& texture, bool compares)
{
    assert((texture.graph->textureSampling(texture.slot).compare
            != TextureCompare::None)
           == compares);
    (void) texture;
    (void) compares;
}

Float compareSampleOf(const TextureDepth2DArray& texture,
                      const Float2& coordinates,
                      int layerNode,
                      const Float& reference)
{
    assertCompares(texture, true);

    auto result = Float {};
    result.graph = texture.graph;
    result.node = texture.graph->addCompareSample(
        texture.slot, coordinates.node, layerNode, reference.node);
    return result;
}
} // namespace

Float4 sample(const Texture2DArray& texture,
              const Float2& coordinates,
              const Int& layer)
{
    return layerSampleOf<Float4>(texture, coordinates, layer.node);
}

Float4 sample(const Texture2DArray& texture,
              const Float2& coordinates,
              const Float& layer)
{
    return layerSampleOf<Float4>(texture, coordinates, layer.node);
}

Float4 sample(const Texture2DArray& texture, const Float2& coordinates, int layer)
{
    return layerSampleOf<Float4>(
        texture, coordinates, texture.graph->addIntConstant(layer));
}

Float sample(const TextureDepth2DArray& texture,
             const Float2& coordinates,
             const Int& layer)
{
    assertCompares(texture, false);
    return layerSampleOf<Float>(texture, coordinates, layer.node);
}

Float sample(const TextureDepth2DArray& texture,
             const Float2& coordinates,
             const Float& layer)
{
    assertCompares(texture, false);
    return layerSampleOf<Float>(texture, coordinates, layer.node);
}

Float sample(const TextureDepth2DArray& texture,
             const Float2& coordinates,
             int layer)
{
    assertCompares(texture, false);
    return layerSampleOf<Float>(
        texture, coordinates, texture.graph->addIntConstant(layer));
}

Float sampleCompare(const TextureDepth2D& texture,
                    const Float2& coordinates,
                    const Float& reference)
{
    assertCompares(texture, true);

    auto result = Float {};
    result.graph = texture.graph;
    result.node = texture.graph->addCompareSample(
        texture.slot, coordinates.node, reference.node);
    return result;
}

Float sampleCompare(const TextureDepth2DArray& texture,
                    const Float2& coordinates,
                    const Int& layer,
                    const Float& reference)
{
    return compareSampleOf(texture, coordinates, layer.node, reference);
}

Float sampleCompare(const TextureDepth2DArray& texture,
                    const Float2& coordinates,
                    const Float& layer,
                    const Float& reference)
{
    return compareSampleOf(texture, coordinates, layer.node, reference);
}

Float sampleCompare(const TextureDepth2DArray& texture,
                    const Float2& coordinates,
                    int layer,
                    const Float& reference)
{
    return compareSampleOf(
        texture, coordinates, texture.graph->addIntConstant(layer), reference);
}

Float4
    sample(const Texture2D& texture, const Float2& coordinates, const Float& level)
{
    auto result = Float4 {};
    result.graph = texture.graph;
    result.node =
        texture.graph->addSample(texture.slot, coordinates.node, level.node);
    return result;
}

Float4 sample(const Texture2D& texture, const Float2& coordinates, float level)
{
    auto result = Float4 {};
    result.graph = texture.graph;
    result.node = texture.graph->addSample(
        texture.slot, coordinates.node, texture.graph->addConstant(level));
    return result;
}

Float4 fetch(const Texture2D& texture, const Int2& coordinates)
{
    auto result = Float4 {};
    result.graph = texture.graph;
    result.node = texture.graph->addFetch(texture.slot, coordinates.node);
    return result;
}

Float4 fetch(const Texture2D& texture, const Float2& coordinates)
{
    auto result = Float4 {};
    result.graph = texture.graph;
    result.node = texture.graph->addFetch(texture.slot, coordinates.node);
    return result;
}

namespace detail
{
UInt bufferIndex(ShaderGraph* graph, unsigned index)
{
    auto result = UInt {};
    result.graph = graph;
    result.node = graph->addUIntConstant(index);
    return result;
}

int recordBase(ShaderGraph* graph, const UInt& index, int count)
{
    return graph->addBinary(
        ValueType::UInt, '*', index.node, graph->addUIntConstant((unsigned) count));
}

template <typename T>
T readBufferElement(ShaderGraph* graph, int slot, const UInt& index)
{
    auto result = T {};
    result.graph = graph;
    result.node = graph->addBufferRead(slot, index.node);
    return result;
}

template <typename T>
T readBufferVector(
    ShaderGraph* graph, int slot, const UInt& index, ValueType type, int count)
{
    auto base = recordBase(graph, index, count);

    auto components = Vector<int> {};

    for (auto i = 0; i < count; ++i)
    {
        auto element = i == 0
                           ? base
                           : graph->addBinary(ValueType::UInt,
                                              '+',
                                              base,
                                              graph->addUIntConstant((unsigned) i));

        components.add(graph->addBufferRead(slot, element));
    }

    auto result = T {};
    result.graph = graph;
    result.node = graph->addConstruct(type, std::move(components));
    return result;
}

template <typename T>
T readBufferVectorLoad(
    ShaderGraph* graph, int slot, const UInt& index, ValueType type, int count)
{
    auto result = T {};
    result.graph = graph;
    result.node =
        graph->addBufferVectorRead(slot, recordBase(graph, index, count), type);

    return result;
}

int literalNodeBeside(const ValueHandle& value, float literal)
{
    if (isHalf(value.graph->expr(value.node).type))
        return value.graph->addHalfConstant(literal);

    return value.graph->addConstant(literal);
}

ValueHandle constantOn(const ValueHandle& value, float literal)
{
    return {value.graph, literalNodeBeside(value, literal)};
}

ValueHandle uintConstantOn(const ValueHandle& value, unsigned literal)
{
    return {value.graph, value.graph->addUIntConstant(literal)};
}

ValueHandle intConstantOn(const ValueHandle& value, int literal)
{
    return {value.graph, value.graph->addIntConstant(literal)};
}

ValueHandle boolConstantOn(const ValueHandle& value, bool literal)
{
    return {value.graph, value.graph->addBoolConstant(literal)};
}

void anchorAt(const ValueHandle*&, float) {}

int argumentNode(const ValueHandle& anchor, float literal)
{
    return literalNodeBeside(anchor, literal);
}
} // namespace detail

Half HalfInputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<Half>(graph, slot, index);
}

Half HalfInputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

Half2 HalfInputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVectorLoad<Half2>(
        graph, slot, index, ValueType::Half2, 2);
}

Half3 HalfInputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVectorLoad<Half3>(
        graph, slot, index, ValueType::Half3, 3);
}

Half4 HalfInputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVectorLoad<Half4>(
        graph, slot, index, ValueType::Half4, 4);
}

Half2 HalfInputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

Half3 HalfInputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

Half4 HalfInputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

Half HalfOutputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<Half>(graph, slot, index);
}

Half HalfOutputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

Half2 HalfOutputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVector<Half2>(graph, slot, index, ValueType::Half2, 2);
}

Half3 HalfOutputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVector<Half3>(graph, slot, index, ValueType::Half3, 3);
}

Half4 HalfOutputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVector<Half4>(graph, slot, index, ValueType::Half4, 4);
}

Half2 HalfOutputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

Half3 HalfOutputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

Half4 HalfOutputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

UInt HalfOutputBuffer::index(unsigned value) const
{
    return detail::bufferIndex(graph, value);
}

Half toHalf(const UInt& value)
{
    return detail::convertTo<Half>(value);
}

Half toHalf(const Int& value)
{
    return detail::convertTo<Half>(value);
}

Half toHalf(const Bool& value)
{
    return detail::convertTo<Half>(value);
}

Half2x2 half2x2(const Half2& c0, const Half2& c1)
{
    return detail::construct<Half2x2>(
        *c0.graph, ValueType::Half2x2, {c0.node, c1.node});
}

Half3x3 half3x3(const Half3& c0, const Half3& c1, const Half3& c2)
{
    return detail::construct<Half3x3>(
        *c0.graph, ValueType::Half3x3, {c0.node, c1.node, c2.node});
}

Half4x4 half4x4(const Half4& c0, const Half4& c1, const Half4& c2, const Half4& c3)
{
    return detail::construct<Half4x4>(
        *c0.graph, ValueType::Half4x4, {c0.node, c1.node, c2.node, c3.node});
}

Half2x3 half2x3(const Half3& c0, const Half3& c1)
{
    return detail::construct<Half2x3>(
        *c0.graph, ValueType::Half2x3, {c0.node, c1.node});
}

Half2x4 half2x4(const Half4& c0, const Half4& c1)
{
    return detail::construct<Half2x4>(
        *c0.graph, ValueType::Half2x4, {c0.node, c1.node});
}

Half3x2 half3x2(const Half2& c0, const Half2& c1, const Half2& c2)
{
    return detail::construct<Half3x2>(
        *c0.graph, ValueType::Half3x2, {c0.node, c1.node, c2.node});
}

Half3x4 half3x4(const Half4& c0, const Half4& c1, const Half4& c2)
{
    return detail::construct<Half3x4>(
        *c0.graph, ValueType::Half3x4, {c0.node, c1.node, c2.node});
}

Half4x2 half4x2(const Half2& c0, const Half2& c1, const Half2& c2, const Half2& c3)
{
    return detail::construct<Half4x2>(
        *c0.graph, ValueType::Half4x2, {c0.node, c1.node, c2.node, c3.node});
}

Half4x3 half4x3(const Half3& c0, const Half3& c1, const Half3& c2, const Half3& c3)
{
    return detail::construct<Half4x3>(
        *c0.graph, ValueType::Half4x3, {c0.node, c1.node, c2.node, c3.node});
}

Float InputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<Float>(graph, slot, index);
}

Float InputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

Float2 InputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVectorLoad<Float2>(
        graph, slot, index, ValueType::Float2, 2);
}

Float3 InputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVectorLoad<Float3>(
        graph, slot, index, ValueType::Float3, 3);
}

Float4 InputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVectorLoad<Float4>(
        graph, slot, index, ValueType::Float4, 4);
}

Float2 InputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

Float3 InputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

Float4 InputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

Float OutputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<Float>(graph, slot, index);
}

Float OutputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

Float2 OutputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVector<Float2>(
        graph, slot, index, ValueType::Float2, 2);
}

Float3 OutputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVector<Float3>(
        graph, slot, index, ValueType::Float3, 3);
}

Float4 OutputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVector<Float4>(
        graph, slot, index, ValueType::Float4, 4);
}

Float2 OutputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

Float3 OutputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

Float4 OutputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

UInt UIntInputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<UInt>(graph, slot, index);
}

UInt UIntInputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

UInt2 UIntInputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVectorLoad<UInt2>(
        graph, slot, index, ValueType::UInt2, 2);
}

UInt3 UIntInputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVectorLoad<UInt3>(
        graph, slot, index, ValueType::UInt3, 3);
}

UInt4 UIntInputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVectorLoad<UInt4>(
        graph, slot, index, ValueType::UInt4, 4);
}

UInt2 UIntInputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

UInt3 UIntInputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

UInt4 UIntInputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

UInt UIntOutputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<UInt>(graph, slot, index);
}

UInt UIntOutputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

UInt2 UIntOutputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVector<UInt2>(graph, slot, index, ValueType::UInt2, 2);
}

UInt3 UIntOutputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVector<UInt3>(graph, slot, index, ValueType::UInt3, 3);
}

UInt4 UIntOutputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVector<UInt4>(graph, slot, index, ValueType::UInt4, 4);
}

UInt2 UIntOutputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

UInt3 UIntOutputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

UInt4 UIntOutputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

UInt UIntOutputBuffer::literal(unsigned value) const
{
    return detail::bufferIndex(graph, value);
}

Int IntInputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<Int>(graph, slot, index);
}

Int IntInputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

Int2 IntInputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVectorLoad<Int2>(
        graph, slot, index, ValueType::Int2, 2);
}

Int3 IntInputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVectorLoad<Int3>(
        graph, slot, index, ValueType::Int3, 3);
}

Int4 IntInputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVectorLoad<Int4>(
        graph, slot, index, ValueType::Int4, 4);
}

Int2 IntInputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

Int3 IntInputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

Int4 IntInputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

Int IntOutputBuffer::operator[](const UInt& index) const
{
    return detail::readBufferElement<Int>(graph, slot, index);
}

Int IntOutputBuffer::operator[](unsigned index) const
{
    return (*this)[detail::bufferIndex(graph, index)];
}

Int2 IntOutputBuffer::read2(const UInt& index) const
{
    return detail::readBufferVector<Int2>(graph, slot, index, ValueType::Int2, 2);
}

Int3 IntOutputBuffer::read3(const UInt& index) const
{
    return detail::readBufferVector<Int3>(graph, slot, index, ValueType::Int3, 3);
}

Int4 IntOutputBuffer::read4(const UInt& index) const
{
    return detail::readBufferVector<Int4>(graph, slot, index, ValueType::Int4, 4);
}

Int2 IntOutputBuffer::read2(unsigned index) const
{
    return read2(detail::bufferIndex(graph, index));
}

Int3 IntOutputBuffer::read3(unsigned index) const
{
    return read3(detail::bufferIndex(graph, index));
}

Int4 IntOutputBuffer::read4(unsigned index) const
{
    return read4(detail::bufferIndex(graph, index));
}

Int IntOutputBuffer::literal(int value) const
{
    auto result = Int {};
    result.graph = graph;
    result.node = graph->addIntConstant(value);
    return result;
}

UInt IntOutputBuffer::index(unsigned value) const
{
    return detail::bufferIndex(graph, value);
}

UInt AtomicBuffer::load(const UInt& index) const
{
    auto result = UInt {};
    result.graph = graph;
    result.node = graph->addAtomicLoad(slot, index.node);
    return result;
}

UInt AtomicBuffer::load(unsigned index) const
{
    return load(literal(index));
}

UInt AtomicBuffer::literal(unsigned value) const
{
    auto result = UInt {};
    result.graph = graph;
    result.node = graph->addUIntConstant(value);
    return result;
}

Int IntAtomicBuffer::load(const UInt& index) const
{
    auto result = Int {};
    result.graph = graph;
    result.node = graph->addAtomicLoad(slot, index.node);
    return result;
}

Int IntAtomicBuffer::load(unsigned index) const
{
    return load(detail::bufferIndex(graph, index));
}

Float toFloat(const UInt& value)
{
    return detail::call<Float>(value, ValueType::Float, "float");
}

namespace detail
{
Bool compare(const char* op, const ValueHandle& lhs, const ValueHandle& rhs)
{
    auto result = Bool {};
    result.graph = lhs.graph;
    result.node = lhs.graph->addCompare(op, lhs.node, rhs.node);
    return result;
}
} // namespace detail

Bool operator&&(const Bool& lhs, const Bool& rhs)
{
    return detail::compare("&&", lhs, rhs);
}

Bool operator||(const Bool& lhs, const Bool& rhs)
{
    return detail::compare("||", lhs, rhs);
}

Bool operator!(const Bool& value)
{
    return detail::unaryOp<Bool>('!', value);
}

Bool operator==(const Bool& lhs, const Bool& rhs)
{
    return detail::compare("==", lhs, rhs);
}

Bool operator!=(const Bool& lhs, const Bool& rhs)
{
    return detail::compare("!=", lhs, rhs);
}

Float select(const Bool& condition, float whenTrue, float whenFalse)
{
    return detail::selectOp<Float>(condition,
                                   detail::constantOn(condition, whenTrue),
                                   detail::constantOn(condition, whenFalse));
}

UInt select(const Bool& condition, unsigned whenTrue, unsigned whenFalse)
{
    return detail::selectOp<UInt>(condition,
                                  detail::uintConstantOn(condition, whenTrue),
                                  detail::uintConstantOn(condition, whenFalse));
}

Int select(const Bool& condition, int whenTrue, int whenFalse)
{
    return detail::selectOp<Int>(condition,
                                 detail::intConstantOn(condition, whenTrue),
                                 detail::intConstantOn(condition, whenFalse));
}

Bool select(const Bool& condition, bool whenTrue, bool whenFalse)
{
    return detail::selectOp<Bool>(condition,
                                  detail::boolConstantOn(condition, whenTrue),
                                  detail::boolConstantOn(condition, whenFalse));
}

UInt operator~(const UInt& value)
{
    return detail::unaryOp<UInt>('~', value);
}

Int operator-(const Int& value)
{
    return detail::unaryOp<Int>('-', value);
}

Int operator~(const Int& value)
{
    return detail::unaryOp<Int>('~', value);
}

Int min(const Int& a, const Int& b)
{
    return detail::call2<Int>(a, b, ValueType::Int, "min");
}

Int min(const Int& a, int b)
{
    return detail::call2<Int>(a, detail::intConstantOn(a, b), ValueType::Int, "min");
}

Int min(int a, const Int& b)
{
    return detail::call2<Int>(detail::intConstantOn(b, a), b, ValueType::Int, "min");
}

Int max(const Int& a, const Int& b)
{
    return detail::call2<Int>(a, b, ValueType::Int, "max");
}

Int max(const Int& a, int b)
{
    return detail::call2<Int>(a, detail::intConstantOn(a, b), ValueType::Int, "max");
}

Int max(int a, const Int& b)
{
    return detail::call2<Int>(detail::intConstantOn(b, a), b, ValueType::Int, "max");
}

Int abs(const Int& value)
{
    return detail::call<Int>(value, ValueType::Int, "abs");
}

Float toFloat(const Int& value)
{
    return detail::convertTo<Float>(value);
}

Int toInt(const Bool& value)
{
    return detail::convertTo<Int>(value);
}

Float toFloat(const Bool& value)
{
    return detail::convertTo<Float>(value);
}

Int toInt(const UInt& value)
{
    return detail::convertTo<Int>(value);
}

UInt toUInt(const Int& value)
{
    return detail::convertTo<UInt>(value);
}

UInt asUInt(const Float& value)
{
    return detail::intrinsic<UInt>("as_type<uint>", value);
}

Float asFloat(const UInt& value)
{
    return detail::call<Float>(value, ValueType::Float, "as_type<float>");
}

Float2 unpackHalf2(const UInt& bits)
{
    auto arguments = Vector<int> {};
    arguments.add(bits.node);

    auto result = Float2 {};
    result.graph = bits.graph;
    result.node = bits.graph->addCall(
        ValueType::Float2, "eacpUnpackHalf2", std::move(arguments));

    return result;
}

UInt packHalf2(const Float2& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackHalf2");
}

Float InputBuffer::readHalf(const UInt& index) const
{
    return detail::call2<Float>(
        asUInt((*this)[index / 2u]), index % 2u, ValueType::Float, "eacpReadHalf");
}

Float InputBuffer::readHalf(unsigned index) const
{
    return detail::call2<Float>(asUInt((*this)[index / 2u]),
                                detail::bufferIndex(graph, index % 2u),
                                ValueType::Float,
                                "eacpReadHalf");
}

Float2 InputBuffer::readHalf2(const UInt& index) const
{
    return unpackHalf2(asUInt((*this)[index]));
}

Float2 InputBuffer::readHalf2(unsigned index) const
{
    return readHalf2(detail::bufferIndex(graph, index));
}

Float2 unpackBFloat16x2(const UInt& bits)
{
    auto arguments = Vector<int> {};
    arguments.add(bits.node);

    auto result = Float2 {};
    result.graph = bits.graph;
    result.node = bits.graph->addCall(
        ValueType::Float2, "eacpUnpackBFloat16x2", std::move(arguments));

    return result;
}

UInt packBFloat16x2(const Float2& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackBFloat16x2");
}

Float InputBuffer::readBFloat16(const UInt& index) const
{
    return detail::call2<Float>(asUInt((*this)[index / 2u]),
                                index % 2u,
                                ValueType::Float,
                                "eacpReadBFloat16");
}

Float InputBuffer::readBFloat16(unsigned index) const
{
    return detail::call2<Float>(asUInt((*this)[index / 2u]),
                                detail::bufferIndex(graph, index % 2u),
                                ValueType::Float,
                                "eacpReadBFloat16");
}

Float2 InputBuffer::readBFloat16x2(const UInt& index) const
{
    return unpackBFloat16x2(asUInt((*this)[index]));
}

Float2 InputBuffer::readBFloat16x2(unsigned index) const
{
    return readBFloat16x2(detail::bufferIndex(graph, index));
}

Float4 unpackInt8x4(const UInt& bits)
{
    return detail::call<Float4>(bits, ValueType::Float4, "eacpUnpackInt8x4");
}

Float4 unpackUInt8x4(const UInt& bits)
{
    return detail::call<Float4>(bits, ValueType::Float4, "eacpUnpackUInt8x4");
}

UInt packInt8x4(const Int4& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackInt8x4");
}

UInt packUInt8x4(const UInt4& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackUInt8x4");
}

UInt packUnorm8x4(const Float4& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackUnorm8x4");
}

UInt packSnorm8x4(const Float4& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackSnorm8x4");
}

UInt packUnorm16x2(const Float2& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackUnorm16x2");
}

UInt packSnorm16x2(const Float2& values)
{
    return detail::call<UInt>(values, ValueType::UInt, "eacpPackSnorm16x2");
}

Float4 unpackUnorm8x4(const UInt& bits)
{
    return detail::call<Float4>(bits, ValueType::Float4, "eacpUnpackUnorm8x4");
}

Float4 unpackSnorm8x4(const UInt& bits)
{
    return detail::call<Float4>(bits, ValueType::Float4, "eacpUnpackSnorm8x4");
}

Float2 unpackUnorm16x2(const UInt& bits)
{
    return detail::call<Float2>(bits, ValueType::Float2, "eacpUnpackUnorm16x2");
}

Float2 unpackSnorm16x2(const UInt& bits)
{
    return detail::call<Float2>(bits, ValueType::Float2, "eacpUnpackSnorm16x2");
}

Float4Pair unpackInt4x8(const UInt& bits)
{
    return {
        detail::call<Float4>(bits, ValueType::Float4, "eacpUnpackInt4x4"),
        detail::call<Float4>(bits >> 16u, ValueType::Float4, "eacpUnpackInt4x4")};
}

Float4Pair unpackUInt4x8(const UInt& bits)
{
    return {
        detail::call<Float4>(bits, ValueType::Float4, "eacpUnpackUInt4x4"),
        detail::call<Float4>(bits >> 16u, ValueType::Float4, "eacpUnpackUInt4x4")};
}

Float InputBuffer::readInt8(const UInt& index) const
{
    return detail::call2<Float>(
        asUInt((*this)[index / 4u]), index % 4u, ValueType::Float, "eacpReadInt8");
}

Float InputBuffer::readInt8(unsigned index) const
{
    return detail::call2<Float>(asUInt((*this)[index / 4u]),
                                detail::bufferIndex(graph, index % 4u),
                                ValueType::Float,
                                "eacpReadInt8");
}

Float InputBuffer::readUInt8(const UInt& index) const
{
    return detail::call2<Float>(
        asUInt((*this)[index / 4u]), index % 4u, ValueType::Float, "eacpReadUInt8");
}

Float InputBuffer::readUInt8(unsigned index) const
{
    return detail::call2<Float>(asUInt((*this)[index / 4u]),
                                detail::bufferIndex(graph, index % 4u),
                                ValueType::Float,
                                "eacpReadUInt8");
}

Float4 InputBuffer::readInt8x4(const UInt& index) const
{
    return unpackInt8x4(asUInt((*this)[index]));
}

Float4 InputBuffer::readInt8x4(unsigned index) const
{
    return readInt8x4(detail::bufferIndex(graph, index));
}

Float4 InputBuffer::readUInt8x4(const UInt& index) const
{
    return unpackUInt8x4(asUInt((*this)[index]));
}

Float4 InputBuffer::readUInt8x4(unsigned index) const
{
    return readUInt8x4(detail::bufferIndex(graph, index));
}

Float4Pair InputBuffer::readInt4x8(const UInt& index) const
{
    return unpackInt4x8(asUInt((*this)[index]));
}

Float4Pair InputBuffer::readInt4x8(unsigned index) const
{
    return readInt4x8(detail::bufferIndex(graph, index));
}

Float4Pair InputBuffer::readUInt4x8(const UInt& index) const
{
    return unpackUInt4x8(asUInt((*this)[index]));
}

Float4Pair InputBuffer::readUInt4x8(unsigned index) const
{
    return readUInt4x8(detail::bufferIndex(graph, index));
}

Float4Pair InputBuffer::readInt8x8(const UInt& index) const
{
    auto words = read2(index);

    return {unpackInt8x4(asUInt(words.x())), unpackInt8x4(asUInt(words.y()))};
}

Float4Pair InputBuffer::readInt8x8(unsigned index) const
{
    return readInt8x8(detail::bufferIndex(graph, index));
}

Float4Pair InputBuffer::readUInt8x8(const UInt& index) const
{
    auto words = read2(index);

    return {unpackUInt8x4(asUInt(words.x())), unpackUInt8x4(asUInt(words.y()))};
}

Float4Pair InputBuffer::readUInt8x8(unsigned index) const
{
    return readUInt8x8(detail::bufferIndex(graph, index));
}

Float4Quad InputBuffer::readInt8x16(const UInt& index) const
{
    auto words = read4(index);

    return {unpackInt8x4(asUInt(words.x())),
            unpackInt8x4(asUInt(words.y())),
            unpackInt8x4(asUInt(words.z())),
            unpackInt8x4(asUInt(words.w()))};
}

Float4Quad InputBuffer::readInt8x16(unsigned index) const
{
    return readInt8x16(detail::bufferIndex(graph, index));
}

Float4Quad InputBuffer::readUInt8x16(const UInt& index) const
{
    auto words = read4(index);

    return {unpackUInt8x4(asUInt(words.x())),
            unpackUInt8x4(asUInt(words.y())),
            unpackUInt8x4(asUInt(words.z())),
            unpackUInt8x4(asUInt(words.w()))};
}

Float4Quad InputBuffer::readUInt8x16(unsigned index) const
{
    return readUInt8x16(detail::bufferIndex(graph, index));
}

Float4Quad InputBuffer::readInt4x16(const UInt& index) const
{
    auto words = read2(index);
    auto first = unpackInt4x8(asUInt(words.x()));
    auto second = unpackInt4x8(asUInt(words.y()));

    return {first.low, first.high, second.low, second.high};
}

Float4Quad InputBuffer::readInt4x16(unsigned index) const
{
    return readInt4x16(detail::bufferIndex(graph, index));
}

Float4Quad InputBuffer::readUInt4x16(const UInt& index) const
{
    auto words = read2(index);
    auto first = unpackUInt4x8(asUInt(words.x()));
    auto second = unpackUInt4x8(asUInt(words.y()));

    return {first.low, first.high, second.low, second.high};
}

Float4Quad InputBuffer::readUInt4x16(unsigned index) const
{
    return readUInt4x16(detail::bufferIndex(graph, index));
}

UInt min(const UInt& a, const UInt& b)
{
    return detail::call2<UInt>(a, b, ValueType::UInt, "min");
}

UInt min(const UInt& a, unsigned b)
{
    return detail::call2<UInt>(
        a, detail::uintConstantOn(a, b), ValueType::UInt, "min");
}

UInt max(const UInt& a, const UInt& b)
{
    return detail::call2<UInt>(a, b, ValueType::UInt, "max");
}

UInt max(const UInt& a, unsigned b)
{
    return detail::call2<UInt>(
        a, detail::uintConstantOn(a, b), ValueType::UInt, "max");
}

Float2 operator*(const Float2x2& matrix, const Float2& vector)
{
    return detail::matrixMul<Float2>(matrix, vector);
}

Float3 operator*(const Float3x3& matrix, const Float3& vector)
{
    return detail::matrixMul<Float3>(matrix, vector);
}

Float4 operator*(const Float4x4& matrix, const Float4& vector)
{
    return detail::matrixMul<Float4>(matrix, vector);
}

Float2 operator*(const Float2& vector, const Float2x2& matrix)
{
    return detail::matrixMul<Float2>(vector, matrix);
}

Float3 operator*(const Float3& vector, const Float3x3& matrix)
{
    return detail::matrixMul<Float3>(vector, matrix);
}

Float4 operator*(const Float4& vector, const Float4x4& matrix)
{
    return detail::matrixMul<Float4>(vector, matrix);
}

Float2x2 operator*(const Float2x2& a, const Float2x2& b)
{
    return detail::matrixMul<Float2x2>(a, b);
}

Float3x3 operator*(const Float3x3& a, const Float3x3& b)
{
    return detail::matrixMul<Float3x3>(a, b);
}

Float4x4 operator*(const Float4x4& a, const Float4x4& b)
{
    return detail::matrixMul<Float4x4>(a, b);
}

Float2x2 float2x2(const Float2& c0, const Float2& c1)
{
    return detail::construct<Float2x2>(
        *c0.graph, ValueType::Float2x2, {c0.node, c1.node});
}

Float3x3 float3x3(const Float3& c0, const Float3& c1, const Float3& c2)
{
    return detail::construct<Float3x3>(
        *c0.graph, ValueType::Float3x3, {c0.node, c1.node, c2.node});
}

Float4x4
    float4x4(const Float4& c0, const Float4& c1, const Float4& c2, const Float4& c3)
{
    return detail::construct<Float4x4>(
        *c0.graph, ValueType::Float4x4, {c0.node, c1.node, c2.node, c3.node});
}

Float2x2 transpose(const Float2x2& matrix)
{
    return detail::call<Float2x2>(matrix, ValueType::Float2x2, "transpose");
}

Float3x3 transpose(const Float3x3& matrix)
{
    return detail::call<Float3x3>(matrix, ValueType::Float3x3, "transpose");
}

Float4x4 transpose(const Float4x4& matrix)
{
    return detail::call<Float4x4>(matrix, ValueType::Float4x4, "transpose");
}

Float2x3 float2x3(const Float3& c0, const Float3& c1)
{
    return detail::construct<Float2x3>(
        *c0.graph, ValueType::Float2x3, {c0.node, c1.node});
}

Float2x4 float2x4(const Float4& c0, const Float4& c1)
{
    return detail::construct<Float2x4>(
        *c0.graph, ValueType::Float2x4, {c0.node, c1.node});
}

Float3x2 float3x2(const Float2& c0, const Float2& c1, const Float2& c2)
{
    return detail::construct<Float3x2>(
        *c0.graph, ValueType::Float3x2, {c0.node, c1.node, c2.node});
}

Float3x4 float3x4(const Float4& c0, const Float4& c1, const Float4& c2)
{
    return detail::construct<Float3x4>(
        *c0.graph, ValueType::Float3x4, {c0.node, c1.node, c2.node});
}

Float4x2
    float4x2(const Float2& c0, const Float2& c1, const Float2& c2, const Float2& c3)
{
    return detail::construct<Float4x2>(
        *c0.graph, ValueType::Float4x2, {c0.node, c1.node, c2.node, c3.node});
}

Float4x3
    float4x3(const Float3& c0, const Float3& c1, const Float3& c2, const Float3& c3)
{
    return detail::construct<Float4x3>(
        *c0.graph, ValueType::Float4x3, {c0.node, c1.node, c2.node, c3.node});
}

Float3x2 transpose(const Float2x3& matrix)
{
    return detail::call<Float3x2>(matrix, ValueType::Float3x2, "transpose");
}

Float4x2 transpose(const Float2x4& matrix)
{
    return detail::call<Float4x2>(matrix, ValueType::Float4x2, "transpose");
}

Float2x3 transpose(const Float3x2& matrix)
{
    return detail::call<Float2x3>(matrix, ValueType::Float2x3, "transpose");
}

Float4x3 transpose(const Float3x4& matrix)
{
    return detail::call<Float4x3>(matrix, ValueType::Float4x3, "transpose");
}

Float2x4 transpose(const Float4x2& matrix)
{
    return detail::call<Float2x4>(matrix, ValueType::Float2x4, "transpose");
}

Float3x4 transpose(const Float4x3& matrix)
{
    return detail::call<Float3x4>(matrix, ValueType::Float3x4, "transpose");
}

Float determinant(const Float2x2& matrix)
{
    return detail::call<Float>(matrix, ValueType::Float, "determinant");
}

Float determinant(const Float3x3& matrix)
{
    return detail::call<Float>(matrix, ValueType::Float, "determinant");
}

Float determinant(const Float4x4& matrix)
{
    return detail::call<Float>(matrix, ValueType::Float, "determinant");
}

Float4 InputBuffer::readHalf4(const UInt& index) const
{
    auto words = read2(index);

    return float4(unpackHalf2(asUInt(words.x())), unpackHalf2(asUInt(words.y())));
}

Float4 InputBuffer::readHalf4(unsigned index) const
{
    return readHalf4(detail::bufferIndex(graph, index));
}

Float4 InputBuffer::readBFloat16x4(const UInt& index) const
{
    auto words = read2(index);

    return float4(unpackBFloat16x2(asUInt(words.x())),
                  unpackBFloat16x2(asUInt(words.y())));
}

Float4 InputBuffer::readBFloat16x4(unsigned index) const
{
    return readBFloat16x4(detail::bufferIndex(graph, index));
}

#define EACP_DEFINE_UINT_OPERATOR(name, spelling)                                   \
    UInt name(const UInt& lhs, const UInt& rhs)                                     \
    {                                                                               \
        return detail::binaryOp<UInt>(spelling, lhs, rhs);                          \
    }                                                                               \
                                                                                    \
    UInt name(const UInt& lhs, unsigned rhs)                                        \
    {                                                                               \
        return detail::binaryOp<UInt>(                                              \
            spelling, lhs, detail::uintConstantOn(lhs, rhs));                       \
    }                                                                               \
                                                                                    \
    UInt name(unsigned lhs, const UInt& rhs)                                        \
    {                                                                               \
        return detail::binaryOp<UInt>(                                              \
            spelling, detail::uintConstantOn(rhs, lhs), rhs);                       \
    }

EACP_DEFINE_UINT_OPERATOR(operator+, '+')
EACP_DEFINE_UINT_OPERATOR(operator-, '-')
EACP_DEFINE_UINT_OPERATOR(operator*, '*')
EACP_DEFINE_UINT_OPERATOR(operator/, '/')
EACP_DEFINE_UINT_OPERATOR(operator%, '%')
EACP_DEFINE_UINT_OPERATOR(operator&, '&')
EACP_DEFINE_UINT_OPERATOR(operator|, '|')
EACP_DEFINE_UINT_OPERATOR(operator^, '^')
EACP_DEFINE_UINT_OPERATOR(operator<<, "<<")
EACP_DEFINE_UINT_OPERATOR(operator>>, ">>")

#undef EACP_DEFINE_UINT_OPERATOR

#define EACP_DEFINE_INT_OPERATOR(name, spelling)                                    \
    Int name(const Int& lhs, const Int& rhs)                                        \
    {                                                                               \
        return detail::binaryOp<Int>(spelling, lhs, rhs);                           \
    }                                                                               \
                                                                                    \
    Int name(const Int& lhs, int rhs)                                               \
    {                                                                               \
        return detail::binaryOp<Int>(                                               \
            spelling, lhs, detail::intConstantOn(lhs, rhs));                        \
    }                                                                               \
                                                                                    \
    Int name(int lhs, const Int& rhs)                                               \
    {                                                                               \
        return detail::binaryOp<Int>(                                               \
            spelling, detail::intConstantOn(rhs, lhs), rhs);                        \
    }

EACP_DEFINE_INT_OPERATOR(operator+, '+')
EACP_DEFINE_INT_OPERATOR(operator-, '-')
EACP_DEFINE_INT_OPERATOR(operator*, '*')
EACP_DEFINE_INT_OPERATOR(operator/, '/')
EACP_DEFINE_INT_OPERATOR(operator%, '%')
EACP_DEFINE_INT_OPERATOR(operator&, '&')
EACP_DEFINE_INT_OPERATOR(operator|, '|')
EACP_DEFINE_INT_OPERATOR(operator^, '^')
EACP_DEFINE_INT_OPERATOR(operator<<, "<<")
EACP_DEFINE_INT_OPERATOR(operator>>, ">>")

#undef EACP_DEFINE_INT_OPERATOR

#define EACP_DEFINE_INT_COMPARISON(name, spelling)                                  \
    Bool name(const Int& lhs, const Int& rhs)                                       \
    {                                                                               \
        return detail::compare(spelling, lhs, rhs);                                 \
    }                                                                               \
                                                                                    \
    Bool name(const Int& lhs, int rhs)                                              \
    {                                                                               \
        return detail::compare(spelling, lhs, detail::intConstantOn(lhs, rhs));     \
    }                                                                               \
                                                                                    \
    Bool name(int lhs, const Int& rhs)                                              \
    {                                                                               \
        return detail::compare(spelling, detail::intConstantOn(rhs, lhs), rhs);     \
    }

EACP_DEFINE_INT_COMPARISON(operator<, "<")
EACP_DEFINE_INT_COMPARISON(operator<=, "<=")
EACP_DEFINE_INT_COMPARISON(operator>, ">")
EACP_DEFINE_INT_COMPARISON(operator>=, ">=")
EACP_DEFINE_INT_COMPARISON(operator==, "==")
EACP_DEFINE_INT_COMPARISON(operator!=, "!=")

#undef EACP_DEFINE_INT_COMPARISON

#define EACP_DEFINE_UINT_COMPARISON(name, spelling)                                 \
    Bool name(const UInt& lhs, const UInt& rhs)                                     \
    {                                                                               \
        return detail::compare(spelling, lhs, rhs);                                 \
    }                                                                               \
                                                                                    \
    Bool name(const UInt& lhs, unsigned rhs)                                        \
    {                                                                               \
        return detail::compare(spelling, lhs, detail::uintConstantOn(lhs, rhs));    \
    }                                                                               \
                                                                                    \
    Bool name(unsigned lhs, const UInt& rhs)                                        \
    {                                                                               \
        return detail::compare(spelling, detail::uintConstantOn(rhs, lhs), rhs);    \
    }

EACP_DEFINE_UINT_COMPARISON(operator<, "<")
EACP_DEFINE_UINT_COMPARISON(operator<=, "<=")
EACP_DEFINE_UINT_COMPARISON(operator>, ">")
EACP_DEFINE_UINT_COMPARISON(operator>=, ">=")
EACP_DEFINE_UINT_COMPARISON(operator==, "==")
EACP_DEFINE_UINT_COMPARISON(operator!=, "!=")

#undef EACP_DEFINE_UINT_COMPARISON

#define EACP_DEFINE_MATRIX_SCALE(Matrix)                                            \
    Matrix operator*(const Matrix& matrix, float scalar)                            \
    {                                                                               \
        return detail::scalarOp<Matrix>('*', matrix, scalar);                       \
    }                                                                               \
                                                                                    \
    Matrix operator*(float scalar, const Matrix& matrix)                            \
    {                                                                               \
        return detail::scalarOpLeft<Matrix>('*', scalar, matrix);                   \
    }                                                                               \
                                                                                    \
    Matrix operator/(const Matrix& matrix, float scalar)                            \
    {                                                                               \
        return detail::scalarOp<Matrix>('/', matrix, scalar);                       \
    }

EACP_DEFINE_MATRIX_SCALE(Float2x2)
EACP_DEFINE_MATRIX_SCALE(Float3x3)
EACP_DEFINE_MATRIX_SCALE(Float4x4)
EACP_DEFINE_MATRIX_SCALE(Float2x3)
EACP_DEFINE_MATRIX_SCALE(Float2x4)
EACP_DEFINE_MATRIX_SCALE(Float3x2)
EACP_DEFINE_MATRIX_SCALE(Float3x4)
EACP_DEFINE_MATRIX_SCALE(Float4x2)
EACP_DEFINE_MATRIX_SCALE(Float4x3)
EACP_DEFINE_MATRIX_SCALE(Half2x2)
EACP_DEFINE_MATRIX_SCALE(Half3x3)
EACP_DEFINE_MATRIX_SCALE(Half4x4)
EACP_DEFINE_MATRIX_SCALE(Half2x3)
EACP_DEFINE_MATRIX_SCALE(Half2x4)
EACP_DEFINE_MATRIX_SCALE(Half3x2)
EACP_DEFINE_MATRIX_SCALE(Half3x4)
EACP_DEFINE_MATRIX_SCALE(Half4x2)
EACP_DEFINE_MATRIX_SCALE(Half4x3)

#undef EACP_DEFINE_MATRIX_SCALE
} // namespace eacp::GPU
