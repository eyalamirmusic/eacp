#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <array>
#include <bit>
#include <cstring>

#include "../Buffer/Buffer.h"
#include "../Texture/Sampler.h"
#include "MemberList.h"
#include "RayQuery.h"
#include "ShaderBuilder.h"
#include "ShaderTypes.h"
#include "ShaderValue.h"

namespace eacp::GPU
{
template <typename T>
struct CpuValueOf;

template <>
struct CpuValueOf<Float>
{
    using type = float;
};

template <>
struct CpuValueOf<Float2>
{
    using type = Array<float, 2>;
};

template <>
struct CpuValueOf<Float3>
{
    using type = Array<float, 3>;
};

template <>
struct CpuValueOf<Float4>
{
    using type = Array<float, 4>;
};

// A matrix is its columns one after another, tightly packed.
template <>
struct CpuValueOf<Float4x4>
{
    using type = Array<float, 16>;
};

template <>
struct CpuValueOf<Float2x2>
{
    using type = Array<float, 4>;
};

template <>
struct CpuValueOf<Float3x3>
{
    using type = Array<float, 9>;
};

template <>
struct CpuValueOf<Float2x3>
{
    using type = Array<float, 6>;
};

template <>
struct CpuValueOf<Float2x4>
{
    using type = Array<float, 8>;
};

template <>
struct CpuValueOf<Float3x2>
{
    using type = Array<float, 6>;
};

template <>
struct CpuValueOf<Float3x4>
{
    using type = Array<float, 12>;
};

template <>
struct CpuValueOf<Float4x2>
{
    using type = Array<float, 8>;
};

template <>
struct CpuValueOf<Float4x3>
{
    using type = Array<float, 12>;
};

template <>
struct CpuValueOf<UInt>
{
    using type = std::uint32_t;
};

template <>
struct CpuValueOf<Int>
{
    using type = std::int32_t;
};

template <>
struct CpuValueOf<UInt2>
{
    using type = Array<std::uint32_t, 2>;
};

template <>
struct CpuValueOf<UInt3>
{
    using type = Array<std::uint32_t, 3>;
};

template <>
struct CpuValueOf<UInt4>
{
    using type = Array<std::uint32_t, 4>;
};

template <>
struct CpuValueOf<Int2>
{
    using type = Array<std::int32_t, 2>;
};

template <>
struct CpuValueOf<Int3>
{
    using type = Array<std::int32_t, 3>;
};

template <>
struct CpuValueOf<Int4>
{
    using type = Array<std::int32_t, 4>;
};

// A type opts in with a `using ShaderValue = Float3;` member or with
// EACP_SHADER_VALUE.
template <typename T>
struct ShaderValueOf
{
};

template <typename T>
    requires requires { typename T::ShaderValue; }
struct ShaderValueOf<T>
{
    using type = typename T::ShaderValue;
};

template <>
struct ShaderValueOf<float>
{
    using type = Float;
};

template <>
struct ShaderValueOf<float[2]>
{
    using type = Float2;
};

template <>
struct ShaderValueOf<float[3]>
{
    using type = Float3;
};

template <>
struct ShaderValueOf<float[4]>
{
    using type = Float4;
};

template <>
struct ShaderValueOf<std::array<float, 2>>
{
    using type = Float2;
};

template <>
struct ShaderValueOf<std::array<float, 3>>
{
    using type = Float3;
};

template <>
struct ShaderValueOf<std::array<float, 4>>
{
    using type = Float4;
};

template <>
struct ShaderValueOf<std::array<float, 16>>
{
    using type = Float4x4;
};

template <>
struct ShaderValueOf<Array<float, 2>>
{
    using type = Float2;
};

template <>
struct ShaderValueOf<Array<float, 3>>
{
    using type = Float3;
};

template <>
struct ShaderValueOf<Array<float, 4>>
{
    using type = Float4;
};

template <>
struct ShaderValueOf<Array<float, 16>>
{
    using type = Float4x4;
};

template <typename V, typename T>
concept ShaderValueIs = requires { typename ShaderValueOf<V>::type; }
                        && std::same_as<typename ShaderValueOf<V>::type, T>;

template <typename C, typename M>
int memberOffset(M C::* member)
{
    auto object = C {};
    return (int) (reinterpret_cast<const std::byte*>(&(object.*member))
                  - reinterpret_cast<const std::byte*>(&object));
}

// Also assignable from any type whose ShaderValueOf is T.
template <typename T>
struct Uniform : T
{
    static_assert(!isHalf(ValueTypeOf<T>::value),
                  "eacp: an f16 cannot be a uniform. Send a Float and convert "
                  "with toHalf() - see ShaderBuilder::uniform.");

    using Cpu = typename CpuValueOf<T>::type;

    Uniform& operator=(const Cpu& newValue)
    {
        value = newValue;
        return *this;
    }

    template <ShaderValueIs<T> V>
    Uniform& operator=(const V& subValue)
    {
        static_assert(sizeof(V) == sizeof(Cpu),
                      "uniform sub-type size does not match its shader value type");
        value = std::bit_cast<Cpu>(subValue);
        return *this;
    }

    Cpu value {};
};

// Stores a pointer: the texture must outlive the draw.
template <>
struct Uniform<Texture2D> : Texture2D
{
    constexpr Uniform& operator=(const Texture& newTexture)
    {
        value = &newTexture;
        return *this;
    }

    Uniform& operator=(Texture&&) = delete;

    const Texture* value = nullptr;

    // Set before compile().
    TextureSampling sampling {};
};

// The texture must be made with TextureDescriptor::cube (Texture::isCube).
template <>
struct Uniform<TextureCube> : TextureCube
{
    constexpr Uniform& operator=(const Texture& newTexture)
    {
        value = &newTexture;
        return *this;
    }

    Uniform& operator=(Texture&&) = delete;

    const Texture* value = nullptr;

    TextureSampling sampling {};
};

// Assigned the render target whose depth it samples, made with
// TextureDescriptor::sampleableDepth; any other binds nothing.
template <>
struct Uniform<TextureDepth2D> : TextureDepth2D
{
    constexpr Uniform& operator=(const Texture& newRenderTarget)
    {
        value = &newRenderTarget;
        return *this;
    }

    Uniform& operator=(Texture&&) = delete;

    const Texture* value = nullptr;

    TextureSampling sampling {};
};

// A depth array is assigned the TwoDArray render target whose depth it samples.
template <>
struct Uniform<Texture2DArray> : Texture2DArray
{
    constexpr Uniform& operator=(const Texture& newTexture)
    {
        value = &newTexture;
        return *this;
    }

    Uniform& operator=(Texture&&) = delete;

    const Texture* value = nullptr;

    TextureSampling sampling {};
};

template <>
struct Uniform<TextureDepth2DArray> : TextureDepth2DArray
{
    constexpr Uniform& operator=(const Texture& newRenderTarget)
    {
        value = &newRenderTarget;
        return *this;
    }

    Uniform& operator=(Texture&&) = delete;

    const Texture* value = nullptr;

    TextureSampling sampling {};
};

// A depth kind is assigned the Cube or CubeArray render target it samples.
template <typename Handle>
struct TextureMember : Handle
{
    constexpr TextureMember& operator=(const Texture& newTexture)
    {
        value = &newTexture;
        return *this;
    }

    TextureMember& operator=(Texture&&) = delete;

    const Texture* value = nullptr;

    TextureSampling sampling {};
};

template <>
struct Uniform<Texture3D> : TextureMember<Texture3D>
{
    using TextureMember::operator=;
};

template <>
struct Uniform<TextureCubeArray> : TextureMember<TextureCubeArray>
{
    using TextureMember::operator=;
};

template <>
struct Uniform<TextureDepthCube> : TextureMember<TextureDepthCube>
{
    using TextureMember::operator=;
};

template <>
struct Uniform<TextureDepthCubeArray> : TextureMember<TextureDepthCubeArray>
{
    using TextureMember::operator=;
};

// A Buffer binds whole, a BufferRange from its offset; the buffer must outlive
// the dispatch.
template <>
struct Uniform<InputBuffer> : InputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

template <>
struct Uniform<OutputBuffer> : OutputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

// The buffer holds uint32s.
template <>
struct Uniform<UIntInputBuffer> : UIntInputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

template <>
struct Uniform<UIntOutputBuffer> : UIntOutputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

// The buffer holds int32s.
template <>
struct Uniform<IntInputBuffer> : IntInputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

template <>
struct Uniform<IntOutputBuffer> : IntOutputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

// The buffer holds IEEE binary16s; on D3D a range's offset and size are whole
// 4-byte words.
template <>
struct Uniform<HalfInputBuffer> : HalfInputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

template <>
struct Uniform<HalfOutputBuffer> : HalfOutputBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

// The buffer is laid out as StructLayout<T> (StructBufferData fills it).
template <ShaderStructLike T>
struct Uniform<StructInputBuffer<T>> : StructInputBuffer<T>
{
    Uniform& operator=(const Buffer& newBuffer)
    {
        value = BufferRange::of(newBuffer);
        return *this;
    }

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

template <ShaderStructLike T>
struct Uniform<StructOutputBuffer<T>> : StructOutputBuffer<T>
{
    Uniform& operator=(const Buffer& newBuffer)
    {
        value = BufferRange::of(newBuffer);
        return *this;
    }

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

// The buffer holds uint32s.
template <>
struct Uniform<AtomicBuffer> : AtomicBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

// The buffer holds int32s.
template <>
struct Uniform<IntAtomicBuffer> : IntAtomicBuffer
{
    Uniform& operator=(const Buffer& newBuffer);

    constexpr Uniform& operator=(const BufferRange& newRange)
    {
        value = newRange;
        return *this;
    }

    Uniform& operator=(Buffer&&) = delete;

    BufferRange value {};
};

// The texture must be made with TextureDescriptor::computeWrite.
template <>
struct Uniform<WritableTexture2D> : WritableTexture2D
{
    constexpr Uniform& operator=(const Texture& newTexture)
    {
        value = &newTexture;
        return *this;
    }

    Uniform& operator=(Texture&&) = delete;

    const Texture* value = nullptr;
};

// A texture of another format or shape binds nothing; Write and ReadWrite need
// TextureDescriptor::computeWrite.
template <TextureKind Kind, TextureFormat Format, StorageAccess Access>
struct Uniform<StorageTexture<Kind, Format, Access>>
    : StorageTexture<Kind, Format, Access>
{
    constexpr Uniform& operator=(const Texture& newTexture)
    {
        value = &newTexture;
        return *this;
    }

    Uniform& operator=(Texture&&) = delete;

    const Texture* value = nullptr;
};

// Stores a pointer: the structure must outlive the dispatch or draw. One
// unassigned or not yet built binds an empty scene, which every ray misses.
template <>
struct Uniform<AccelerationStructure> : AccelerationStructure
{
    constexpr Uniform& operator=(const TopLevelAccelerationStructure& structure)
    {
        value = &structure;
        return *this;
    }

    Uniform& operator=(TopLevelAccelerationStructure&&) = delete;

    const TopLevelAccelerationStructure* value = nullptr;
};

// Holds the handle, so a temporary is fine. A comparison member binds only a
// sampler with a CompareFunction, a plain member only one without.
template <>
struct Uniform<SamplerBinding> : SamplerBinding
{
    Uniform& operator=(const Sampler& newSampler)
    {
        value = newSampler;
        return *this;
    }

    Sampler value;
};

template <>
struct Uniform<ComparisonSamplerBinding> : ComparisonSamplerBinding
{
    Uniform& operator=(const Sampler& newSampler)
    {
        value = newSampler;
        return *this;
    }

    Sampler value;
};

class ShaderVisitor
{
public:
    virtual ~ShaderVisitor();

    template <typename T>
    void operator()(const char* name, Uniform<T>& member)
    {
        onUniform(name, ValueTypeOf<T>::value, member, &member.value);
    }

    void operator()(const char* name, Uniform<Texture2D>& member);

    void operator()(const char* name, Uniform<TextureCube>& member);

    void operator()(const char* name, Uniform<TextureDepth2D>& member);

    void operator()(const char* name, Uniform<Texture2DArray>& member);

    void operator()(const char* name, Uniform<TextureDepth2DArray>& member);

    void operator()(const char* name, Uniform<Texture3D>& member);

    void operator()(const char* name, Uniform<TextureCubeArray>& member);

    void operator()(const char* name, Uniform<TextureDepthCube>& member);

    void operator()(const char* name, Uniform<TextureDepthCubeArray>& member);

    void operator()(const char* name, Uniform<InputBuffer>& member);

    void operator()(const char* name, Uniform<OutputBuffer>& member);

    void operator()(const char* name, Uniform<UIntInputBuffer>& member);

    void operator()(const char* name, Uniform<UIntOutputBuffer>& member);

    void operator()(const char* name, Uniform<IntInputBuffer>& member);

    void operator()(const char* name, Uniform<IntOutputBuffer>& member);

    void operator()(const char* name, Uniform<HalfInputBuffer>& member);

    void operator()(const char* name, Uniform<HalfOutputBuffer>& member);

    void operator()(const char* name, Uniform<AtomicBuffer>& member);

    void operator()(const char* name, Uniform<IntAtomicBuffer>& member);

    void operator()(const char* name, Uniform<WritableTexture2D>& member);

    void operator()(const char* name, Uniform<SamplerBinding>& member);

    void operator()(const char* name, Uniform<ComparisonSamplerBinding>& member);

    void operator()(const char* name, Uniform<AccelerationStructure>& member);

    template <TextureKind Kind, TextureFormat Format, StorageAccess Access>
    void operator()(const char* name,
                    Uniform<StorageTexture<Kind, Format, Access>>& member)
    {
        onStorageTexture(name, member.layout, member, member.value);
    }

    template <ShaderStructLike T>
    void operator()(const char* name, Uniform<StructInputBuffer<T>>& member)
    {
        onStructBuffer(name,
                       BufferAccess::Read,
                       member,
                       detail::declareStruct<T>,
                       member.value);
    }

    template <ShaderStructLike T>
    void operator()(const char* name, Uniform<StructOutputBuffer<T>>& member)
    {
        onStructBuffer(name,
                       BufferAccess::Write,
                       member,
                       detail::declareStruct<T>,
                       member.value);
    }

protected:
    virtual void onUniform(const char* name,
                           ValueType type,
                           detail::ValueHandle& handle,
                           const void* data) = 0;

    virtual void onTexture(const char*, Texture2D&, const Texture*, TextureSampling);
    virtual void
        onCubeTexture(const char*, TextureCube&, const Texture*, TextureSampling);
    virtual void onDepthTexture(const char*,
                                TextureDepth2D&,
                                const Texture*,
                                TextureSampling);
    virtual void onArrayTexture(const char*,
                                Texture2DArray&,
                                const Texture*,
                                TextureSampling);
    virtual void onDepthArrayTexture(const char*,
                                     TextureDepth2DArray&,
                                     const Texture*,
                                     TextureSampling);

    // A depth kind's texture is the render target whose plane it reads.
    virtual void onTextureOfKind(const char*,
                                 TextureKind kind,
                                 detail::TextureHandle&,
                                 const Texture*,
                                 TextureSampling);
    virtual void onInputBuffer(const char*, InputBuffer&, const BufferRange&);
    virtual void onOutputBuffer(const char*, OutputBuffer&, const BufferRange&);
    virtual void
        onUIntInputBuffer(const char*, UIntInputBuffer&, const BufferRange&);
    virtual void
        onUIntOutputBuffer(const char*, UIntOutputBuffer&, const BufferRange&);
    virtual void onIntInputBuffer(const char*, IntInputBuffer&, const BufferRange&);
    virtual void
        onIntOutputBuffer(const char*, IntOutputBuffer&, const BufferRange&);
    virtual void
        onHalfInputBuffer(const char*, HalfInputBuffer&, const BufferRange&);
    virtual void
        onHalfOutputBuffer(const char*, HalfOutputBuffer&, const BufferRange&);
    virtual void onAtomicBuffer(const char*, AtomicBuffer&, const BufferRange&);
    virtual void
        onIntAtomicBuffer(const char*, IntAtomicBuffer&, const BufferRange&);

    // `declare` adds the struct to a graph.
    virtual void onStructBuffer(const char*,
                                BufferAccess access,
                                detail::StructBufferHandle&,
                                int (*declare)(ShaderGraph&),
                                const BufferRange&);
    virtual void onWritableTexture(const char*, WritableTexture2D&, const Texture*);
    virtual void onStorageTexture(const char*,
                                  const StorageTextureLayout&,
                                  detail::TextureHandle&,
                                  const Texture*);

    virtual void onSampler(const char*,
                           detail::SamplerHandle&,
                           bool comparison,
                           const Sampler&);

    // Null where none was assigned.
    virtual void onAccelerationStructure(const char*,
                                         AccelerationStructure&,
                                         const TopLevelAccelerationStructure*);
};

class ShaderBuildVisitor final : public ShaderVisitor
{
public:
    explicit ShaderBuildVisitor(ShaderBuilder& builderToUse);

    void onUniform(const char*,
                   ValueType type,
                   detail::ValueHandle& handle,
                   const void*) override;

    void onTexture(const char*,
                   Texture2D& handle,
                   const Texture*,
                   TextureSampling sampling) override;

    void onCubeTexture(const char*,
                       TextureCube& handle,
                       const Texture*,
                       TextureSampling sampling) override;

    void onDepthTexture(const char*,
                        TextureDepth2D& handle,
                        const Texture*,
                        TextureSampling sampling) override;

    void onArrayTexture(const char*,
                        Texture2DArray& handle,
                        const Texture*,
                        TextureSampling sampling) override;

    void onDepthArrayTexture(const char*,
                             TextureDepth2DArray& handle,
                             const Texture*,
                             TextureSampling sampling) override;

    void onTextureOfKind(const char*,
                         TextureKind kind,
                         detail::TextureHandle& handle,
                         const Texture*,
                         TextureSampling sampling) override;

    void
        onInputBuffer(const char*, InputBuffer& handle, const BufferRange&) override;

    void onOutputBuffer(const char*,
                        OutputBuffer& handle,
                        const BufferRange&) override;

    void onUIntInputBuffer(const char*,
                           UIntInputBuffer& handle,
                           const BufferRange&) override;

    void onUIntOutputBuffer(const char*,
                            UIntOutputBuffer& handle,
                            const BufferRange&) override;

    void onIntInputBuffer(const char*,
                          IntInputBuffer& handle,
                          const BufferRange&) override;

    void onIntOutputBuffer(const char*,
                           IntOutputBuffer& handle,
                           const BufferRange&) override;

    void onHalfInputBuffer(const char*,
                           HalfInputBuffer& handle,
                           const BufferRange&) override;

    void onHalfOutputBuffer(const char*,
                            HalfOutputBuffer& handle,
                            const BufferRange&) override;

    void onAtomicBuffer(const char*,
                        AtomicBuffer& handle,
                        const BufferRange&) override;

    void onIntAtomicBuffer(const char*,
                           IntAtomicBuffer& handle,
                           const BufferRange&) override;

    void onStructBuffer(const char*,
                        BufferAccess access,
                        detail::StructBufferHandle& handle,
                        int (*declare)(ShaderGraph&),
                        const BufferRange&) override;

    void onWritableTexture(const char*,
                           WritableTexture2D& handle,
                           const Texture*) override;

    void onStorageTexture(const char*,
                          const StorageTextureLayout& layout,
                          detail::TextureHandle& handle,
                          const Texture*) override;

    void onSampler(const char*,
                   detail::SamplerHandle& handle,
                   bool comparison,
                   const Sampler&) override;

    void onAccelerationStructure(const char*,
                                 AccelerationStructure& handle,
                                 const TopLevelAccelerationStructure*) override;

private:
    ShaderBuilder& builder;
};

// Call finish() after the walk and any appended tail.
class ShaderUploadVisitor final : public ShaderVisitor
{
public:
    explicit ShaderUploadVisitor(Vector<std::byte>& bytesToFill);

    void onUniform(const char*,
                   ValueType type,
                   detail::ValueHandle&,
                   const void* data) override;

    void finish();

private:
    Vector<std::byte>& bytes;
    int cursor = 0;
    int blockAlignment = 1;
};
} // namespace eacp::GPU

// Lists the program's members; place inside the class after them.
#define EACP_SHADER(...)                                                            \
    void reflectMembers(eacp::GPU::ShaderVisitor& visitor) override                 \
    {                                                                               \
        EACP_GPU_FIELDS(visitor, __VA_ARGS__)                                       \
    }

// Place at namespace scope after Type is defined.
#define EACP_SHADER_VALUE(Type, Handle)                                             \
    template <>                                                                     \
    struct eacp::GPU::ShaderValueOf<Type>                                           \
    {                                                                               \
        using type = eacp::GPU::Handle;                                             \
    };

#include "MathValues.h"
