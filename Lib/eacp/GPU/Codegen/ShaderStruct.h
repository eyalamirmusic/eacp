#pragma once

#include "MemberList.h"
#include "ShaderValue.h"

#include <cassert>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>

namespace eacp::GPU
{
// A struct with EACP_SHADER_STRUCT's member list.
template <typename T>
concept ShaderStructLike = requires {
    { T::shaderStructName } -> std::convertible_to<std::string_view>;
};

template <typename T>
concept ShaderValueMember = requires { ValueTypeOf<T>::value; };

struct StructMemberLayout
{
    std::string_view name;
    ValueType type = ValueType::Float;
    int offset = 0;
    int size = 0;
    int alignment = 1;
};

template <ShaderStructLike T>
struct StructLayout;

namespace detail
{
template <typename Pointer>
struct MemberPointerTraits;

template <typename Owner, typename Member>
struct MemberPointerTraits<Member Owner::*>
{
    using OwnerType = Owner;
    using MemberType = Member;
};

template <auto Pointer>
using MemberTypeOf = typename MemberPointerTraits<decltype(Pointer)>::MemberType;

template <typename M>
constexpr ValueType structMemberType()
{
    if constexpr (ShaderStructLike<M>)
        return ValueType::Struct;
    else
        return ValueTypeOf<M>::value;
}

template <typename M>
constexpr int structMemberAlignment()
{
    if constexpr (ShaderStructLike<M>)
        return StructLayout<M>::alignment;
    else
        return storageAlignment(ValueTypeOf<M>::value);
}

template <typename M>
constexpr int structMemberSize()
{
    if constexpr (ShaderStructLike<M>)
        return StructLayout<M>::size;
    else
        return storageSize(ValueTypeOf<M>::value);
}

template <typename M>
constexpr bool isStructMemberShareable()
{
    if constexpr (ShaderStructLike<M>)
        return StructLayout<M>::hostShareable;
    else
        return !isBoolean(ValueTypeOf<M>::value);
}

template <typename T>
struct StructMemberCounter
{
    template <typename M>
    constexpr void operator()(const char*, M T::*)
    {
        static_assert(ShaderStructLike<M> || ShaderValueMember<M>,
                      "eacp: a shader struct member is a value handle (a "
                      "scalar, vector or matrix) or another shader struct");
        ++count;
    }

    int count = 0;
};

template <typename T>
constexpr int structMemberCount()
{
    auto counter = StructMemberCounter<T> {};
    T::visitShaderStructMembers(counter);
    return counter.count;
}

template <typename T, int Count>
struct StructLayoutBuilder
{
    template <typename M>
    constexpr void operator()(const char* name, M T::*)
    {
        auto alignment = structMemberAlignment<M>();
        auto offset = storageRoundUp(cursor, alignment);
        auto size = structMemberSize<M>();

        members[index++] = StructMemberLayout {
            name, structMemberType<M>(), offset, size, alignment};

        cursor = offset + size;
        structAlignment = alignment > structAlignment ? alignment : structAlignment;
        shareable = shareable && isStructMemberShareable<M>();
    }

    Array<StructMemberLayout, Count> members {};
    int index = 0;
    int cursor = 0;
    int structAlignment = 1;
    bool shareable = true;
};

template <typename T>
constexpr auto buildStructLayout()
{
    auto builder = StructLayoutBuilder<T, structMemberCount<T>()> {};
    T::visitShaderStructMembers(builder);
    return builder;
}

template <typename T, auto Member>
struct StructMemberFinder
{
    template <typename M>
    constexpr void operator()(const char*, M T::* pointer)
    {
        if constexpr (std::is_same_v<M T::*, decltype(Member)>)
            if (pointer == Member)
                found = index;

        ++index;
    }

    int index = 0;
    int found = -1;
};

template <typename T>
struct StructFieldCounter
{
    template <typename M>
    constexpr void operator()(const char*, M T::*);

    int count = 0;
};

template <typename T>
constexpr int structFieldCount()
{
    auto counter = StructFieldCounter<T> {};
    T::visitShaderStructMembers(counter);
    return counter.count;
}

template <typename T>
template <typename M>
constexpr void StructFieldCounter<T>::operator()(const char*, M T::*)
{
    ++count;

    if constexpr (ShaderStructLike<M>)
        count += structFieldCount<M>();
}
} // namespace detail

// WGSL's storage layout of T, which every backend's buffers follow.
template <ShaderStructLike T>
struct StructLayout
{
    static constexpr int memberCount = detail::structMemberCount<T>();
    static_assert(memberCount > 0, "eacp: a shader struct has at least one member");

    static constexpr auto built = detail::buildStructLayout<T>();
    static constexpr Array<StructMemberLayout, memberCount> members = built.members;
    static constexpr int alignment = built.structAlignment;
    static constexpr int size = storageRoundUp(built.cursor, alignment);
    static constexpr int stride = size;
    static constexpr bool hostShareable = built.shareable;

    // Every member at every depth, a nested struct counted beside its own.
    static constexpr int fieldCount = detail::structFieldCount<T>();

    template <auto Member>
    static constexpr int indexOf()
    {
        auto finder = detail::StructMemberFinder<T, Member> {};
        T::visitShaderStructMembers(finder);
        return finder.found;
    }

    template <auto Member>
    static constexpr int offsetOf()
    {
        constexpr auto index = indexOf<Member>();
        static_assert(index >= 0, "eacp: that member is not in the struct's list");
        return members[index].offset;
    }
};

namespace detail
{
template <ShaderStructLike T>
int declareStruct(ShaderGraph& graph);

template <typename T>
struct StructDeclarer
{
    template <typename M>
    void operator()(const char* name, M T::*)
    {
        auto member = StructMember {};
        member.name = name;
        member.type = structMemberType<M>();
        member.offset = StructLayout<T>::members[index++].offset;

        if constexpr (ShaderStructLike<M>)
            member.structType = declareStruct<M>(graph);

        type.members.add(member);
    }

    ShaderGraph& graph;
    StructType& type;
    int index = 0;
};

template <ShaderStructLike T>
int declareStruct(ShaderGraph& graph)
{
    auto type = StructType {};
    type.name = std::string(T::shaderStructName);
    type.size = StructLayout<T>::size;
    type.alignment = StructLayout<T>::alignment;
    type.hostShareable = StructLayout<T>::hostShareable;

    auto declarer = StructDeclarer<T> {graph, type};
    T::visitShaderStructMembers(declarer);
    return graph.addStruct(type);
}

template <ShaderStructLike T, typename MakeLeaf>
void bindStructLeaves(T& value, ShaderGraph& graph, int& field, MakeLeaf& makeLeaf)
{
    auto bindMember = [&](const char*, auto pointer)
    {
        auto& member = value.*pointer;
        using M = std::remove_cvref_t<decltype(member)>;
        auto index = field++;

        if constexpr (ShaderStructLike<M>)
        {
            bindStructLeaves(member, graph, field, makeLeaf);
        }
        else
        {
            member.graph = &graph;
            member.node = makeLeaf(index);
        }
    };

    T::visitShaderStructMembers(bindMember);
}

template <ShaderStructLike T, typename MakeLeaf>
T makeStructValue(ShaderGraph& graph, MakeLeaf& makeLeaf)
{
    auto value = T {};
    auto field = 0;
    bindStructLeaves(value, graph, field, makeLeaf);
    return value;
}

template <ShaderStructLike T>
int structValueNode(ShaderGraph& graph, int structId, const T& value)
{
    auto members = Vector<int> {};
    auto which = 0;

    auto addMember = [&](const char*, auto pointer)
    {
        const auto& member = value.*pointer;
        using M = std::remove_cvref_t<decltype(member)>;

        if constexpr (ShaderStructLike<M>)
        {
            auto nested = graph.structType(structId).members[which].structType;
            members.add(structValueNode(graph, nested, member));
        }
        else
        {
            assert(member.graph == &graph && member.node >= 0
                   && "eacp: every member of a struct value is a value of this "
                      "shader - one left unset has nothing to store");
            members.add(member.node);
        }

        ++which;
    };

    T::visitShaderStructMembers(addMember);
    return graph.addStructConstruct(structId, members);
}

template <ShaderStructLike T, typename M>
int structFieldOf(M T::* target)
{
    auto field = 0;
    auto found = -1;

    auto visit = [&](const char*, auto pointer)
    {
        using P = decltype(pointer);
        using N = typename MemberPointerTraits<P>::MemberType;

        if constexpr (std::is_same_v<P, M T::*>)
            if (pointer == target)
                found = field;

        ++field;

        if constexpr (ShaderStructLike<N>)
            field += structFieldCount<N>();
    };

    T::visitShaderStructMembers(visit);
    assert(found >= 0 && "eacp: that member is not in the struct's list");
    return found;
}

template <ShaderStructLike T, typename M>
int structMemberNode(ShaderGraph& graph, int structId, int field, const M& value)
{
    if constexpr (ShaderStructLike<M>)
        return structValueNode(
            graph, graph.structType(structId).fields[field].structType, value);
    else
        return value.node;
}

template <ShaderStructLike T>
T structZero(ShaderGraph& graph)
{
    auto structId = declareStruct<T>(graph);
    auto makeZero = [&](int field)
    { return graph.addZero(graph.structType(structId).fields[field].type); };

    return makeStructValue<T>(graph, makeZero);
}

struct StructBufferHandle
{
    ShaderGraph* graph = nullptr;
    int slot = -1;
};
} // namespace detail

// Readable from every stage; bound from bytes laid out as StructLayout<T>
// (StructBufferData fills them).
template <ShaderStructLike T>
struct StructInputBuffer : detail::StructBufferHandle
{
    using Element = T;

    T operator[](const UInt& index) const { return element(index.node); }
    T operator[](unsigned index) const
    {
        return element(graph->addUIntConstant(index));
    }

private:
    T element(int indexNode) const
    {
        auto makeLeaf = [&](int field)
        { return graph->addBufferMemberRead(slot, indexNode, field); };

        return detail::makeStructValue<T>(*graph, makeLeaf);
    }
};

// Compute-only; written whole or a field at a time with ShaderBuilder::write.
template <ShaderStructLike T>
struct StructOutputBuffer : detail::StructBufferHandle
{
    using Element = T;

    T operator[](const UInt& index) const { return element(index.node); }
    T operator[](unsigned index) const
    {
        return element(graph->addUIntConstant(index));
    }

    // An index anchored on this buffer's own graph.
    UInt index(unsigned value) const
    {
        auto result = UInt {};
        result.graph = graph;
        result.node = graph->addUIntConstant(value);
        return result;
    }

private:
    T element(int indexNode) const
    {
        auto makeLeaf = [&](int field)
        { return graph->addBufferMemberRead(slot, indexNode, field); };

        return detail::makeStructValue<T>(*graph, makeLeaf);
    }
};

// Assigning writes the whole struct, set() one member.
template <ShaderStructLike T>
struct Var<T>
{
    Var(ShaderGraph& graphToUse, int structIdToUse, int initialValue)
        : graph(&graphToUse)
        , structId(structIdToUse)
        , slot(graphToUse.addStructVariable(structIdToUse, initialValue))
    {
    }

    Var(const Var&) = delete;
    Var(Var&&) = delete;

    T get() const
    {
        auto makeLeaf = [&](int field)
        { return graph->addVarMemberRead(slot, field); };
        return detail::makeStructValue<T>(*graph, makeLeaf);
    }

    operator T() const { return get(); }
    T operator()() const { return get(); }

    Var& operator=(const T& value)
    {
        graph->assign(slot, detail::structValueNode(*graph, structId, value));
        return *this;
    }

    Var& operator=(const Var& other) { return *this = other.get(); }

    template <typename M>
    void set(M T::* member, const M& value) const
    {
        auto field = detail::structFieldOf(member);
        graph->assignMember(
            slot,
            field,
            detail::structMemberNode<T>(*graph, structId, field, value));
    }

    ShaderGraph* graph = nullptr;
    int structId = -1;
    int slot = -1;
};

// The index is clamped on every access.
template <ShaderStructLike T, int Size>
struct PrivateArray<T, Size>
{
    static_assert(Size > 0, "eacp: a private array has at least one element");

    PrivateArray(ShaderGraph& graphToUse, int structIdToUse, int slotToUse)
        : graph(&graphToUse)
        , structId(structIdToUse)
        , slot(slotToUse)
    {
    }

    PrivateArray(const PrivateArray&) = delete;
    PrivateArray(PrivateArray&&) = delete;

    template <PrivateArrayIndex Index>
    T operator[](const Index& index) const
    {
        auto at = graph->clampVariableIndex(slot, indexNode(index));
        auto makeLeaf = [&](int field)
        { return graph->addVarElementMemberRead(slot, at, field); };

        return detail::makeStructValue<T>(*graph, makeLeaf);
    }

    template <PrivateArrayIndex Index>
    void set(const Index& index, const T& value) const
    {
        graph->assignElement(slot,
                             indexNode(index),
                             detail::structValueNode(*graph, structId, value));
    }

    template <PrivateArrayIndex Index, typename M>
    void set(const Index& index, M T::* member, const M& value) const
    {
        auto field = detail::structFieldOf(member);
        graph->assignElementMember(
            slot,
            graph->clampVariableIndex(slot, indexNode(index)),
            field,
            detail::structMemberNode<T>(*graph, structId, field, value));
    }

    static constexpr int size() { return Size; }

    ShaderGraph* graph = nullptr;
    int structId = -1;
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

namespace detail
{
template <typename M>
struct StructHostValue
{
    static constexpr auto type = ValueTypeOf<M>::value;
    using Scalar = std::conditional_t<
        isUnsignedInteger(type),
        std::uint32_t,
        std::conditional_t<isSignedInteger(type), std::int32_t, float>>;
    using Value = std::conditional_t<componentCount(type) == 1,
                                     Scalar,
                                     Array<Scalar, componentCount(type)>>;
};

void writeStorageValue(std::byte* at, ValueType type, const void* components);
void readStorageValue(const std::byte* at, ValueType type, void* components);
} // namespace detail

// 32 bits per component on the host; an f16 member is widened to float.
template <typename M>
using StructHostValue = typename detail::StructHostValue<M>::Value;

// Zeroed on construction. A nested member takes both pointers:
// set<&Outer::inner, &Inner::x>(i, value).
template <ShaderStructLike T>
class StructBufferData
{
public:
    static_assert(StructLayout<T>::hostShareable,
                  "eacp: a struct holding a Bool has no storage layout");

    static constexpr int stride = StructLayout<T>::stride;

    explicit StructBufferData(int elementsToHold)
        : elements(elementsToHold)
    {
        held.resize(elementsToHold * stride, std::byte {0});
    }

    int size() const { return elements; }

    template <auto Member>
    void set(int element, const StructHostValue<detail::MemberTypeOf<Member>>& value)
    {
        write(element,
              StructLayout<T>::template offsetOf<Member>(),
              ValueTypeOf<detail::MemberTypeOf<Member>>::value,
              value);
    }

    template <auto Outer, auto Inner>
    void set(int element, const StructHostValue<detail::MemberTypeOf<Inner>>& value)
    {
        write(element,
              nestedOffset<Outer, Inner>(),
              ValueTypeOf<detail::MemberTypeOf<Inner>>::value,
              value);
    }

    template <auto Member>
    StructHostValue<detail::MemberTypeOf<Member>> get(int element) const
    {
        return read<StructHostValue<detail::MemberTypeOf<Member>>>(
            element,
            StructLayout<T>::template offsetOf<Member>(),
            ValueTypeOf<detail::MemberTypeOf<Member>>::value);
    }

    template <auto Outer, auto Inner>
    StructHostValue<detail::MemberTypeOf<Inner>> get(int element) const
    {
        return read<StructHostValue<detail::MemberTypeOf<Inner>>>(
            element,
            nestedOffset<Outer, Inner>(),
            ValueTypeOf<detail::MemberTypeOf<Inner>>::value);
    }

    std::span<std::byte> bytes() { return {held.data(), (std::size_t) held.size()}; }

    std::span<const std::byte> bytes() const
    {
        return {held.data(), (std::size_t) held.size()};
    }

private:
    template <auto Outer, auto Inner>
    static constexpr int nestedOffset()
    {
        using Nested = detail::MemberTypeOf<Outer>;
        return StructLayout<T>::template offsetOf<Outer>()
               + StructLayout<Nested>::template offsetOf<Inner>();
    }

    template <typename Value>
    void write(int element, int offset, ValueType type, const Value& value)
    {
        assert(element >= 0 && element < elements && "eacp: no such element");
        detail::writeStorageValue(
            held.data() + element * stride + offset, type, &value);
    }

    template <typename Value>
    Value read(int element, int offset, ValueType type) const
    {
        assert(element >= 0 && element < elements && "eacp: no such element");
        auto value = Value {};
        detail::readStorageValue(
            held.data() + element * stride + offset, type, &value);
        return value;
    }

    int elements = 0;
    Vector<std::byte> held;
};
} // namespace eacp::GPU

// Place inside the struct after its members, listing them in layout order.
#define EACP_SHADER_STRUCT(Type, ...)                                               \
    using ShaderStructSelf = Type;                                                  \
    static constexpr std::string_view shaderStructName = #Type;                     \
    template <typename Visitor>                                                     \
    static constexpr void visitShaderStructMembers(Visitor& visitor)                \
    {                                                                               \
        EACP_GPU_MEMBERS(visitor, __VA_ARGS__)                                      \
    }
