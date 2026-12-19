#pragma once

#include "../Frame/ComputePass.h"
#include "ShaderAuthoring.h"
#include "ShaderMembers.h"

#include <cassert>
#include <cstdint>
#include <cstring>

namespace eacp::GPU
{
// A device-free compute kernel; ComputeProgram adds the pipeline and dispatch.
class ComputeKernel : public ShaderAuthoring
{
public:
    ComputeKernel();

    explicit ComputeKernel(ThreadGroupShape shape);

    virtual ~ComputeKernel();

    ComputeKernel(const ComputeKernel&) = delete;
    ComputeKernel& operator=(const ComputeKernel&) = delete;

    const ShaderSource& source() const;

    // source() for a kernel that traces no rays, and on WebGPU.
    const ShaderSource& rayQueryFallbackSource() const;

    const ShaderGraph& graph() const;

    const ShaderReflection& reflection() const;

    // The worst case across backends, scratch included.
    int threadgroupMemoryBytes() const;

    const void* packedUniforms(int count);

    const void* packedUniforms(int width, int height);

    const void* packedUniforms(int width, int height, int depth);

    DispatchRank dispatchRank() const;

    // Inside define(), call after the body asks for its thread index.
    ThreadGroupShape groupShape() const;

    static constexpr int groupWidth = ComputePass::threadGroupWidth;
    static constexpr int groupSize2D = ComputePass::threadGroupSize2D;
    static constexpr int groupSize3D = ComputePass::threadGroupSize3D;

    static constexpr int simdWidth = simdGroupWidth;
    static constexpr int simdMatrixWidth = simdMatrixSize;

    int uniformByteSize() const;

    void visitMembers(ShaderVisitor& visitor);

protected:
    void compile();

    UInt threadId();
    ThreadPosition threadPosition();
    ThreadPosition3 threadPosition3();

    UInt2 threadId2();
    UInt3 threadId3();

    UInt localId();
    ThreadPosition localPosition();
    ThreadPosition3 localPosition3();
    UInt groupId();
    ThreadPosition groupPosition();
    ThreadPosition3 groupPosition3();

    UInt2 localId2();
    UInt3 localId3();
    UInt2 groupId2();
    UInt3 groupId3();

    UInt gridCount();
    UInt gridWidth();
    UInt gridHeight();
    UInt gridDepth();

    UInt localIndex();
    UInt3 groupCount();
    UInt simdLaneIndex();
    UInt simdGroupSize();

    void barrier(BarrierMemory memory = BarrierMemory::Workgroup);
    void storageBarrier();

    template <typename T>
    Shared<T> shared(int count)
    {
        return builder.shared<T>(count);
    }

    template <typename T>
    auto moduleVar(const T& initialValue)
    {
        return builder.moduleVar(initialValue);
    }

    template <typename T, int Size>
    PrivateArray<T, Size> moduleArray()
    {
        return builder.moduleArray<T, Size>();
    }

    template <typename T, typename... Rest>
        requires(ShaderHandleLike<T> || ShaderMatrixLike<T>)
    PrivateArray<detail::StoredHandle<T>, 1 + (int) sizeof...(Rest)>
        moduleArray(const T& first, const Rest&... rest)
    {
        return builder.moduleArray(first, rest...);
    }

    // A barrier: every thread of the group has to reach it.
    template <typename T>
    T workgroupUniformLoad(const Shared<T>& array, const UInt& index)
    {
        return builder.workgroupUniformLoad(array, index);
    }

    template <typename T>
    T workgroupUniformLoad(const Shared<T>& array, unsigned index)
    {
        return builder.workgroupUniformLoad(array, index);
    }

    // A barrier: every thread of the group has to reach it.
    Float groupSum(const Float& value);
    Float groupMax(const Float& value);
    Float groupMin(const Float& value);

    UInt groupSum(const UInt& value);
    UInt groupMax(const UInt& value);
    UInt groupMin(const UInt& value);

    // One result per SIMD group; every thread of it has to reach the call.
    Float simdSum(const Float& value);
    Float simdMax(const Float& value);
    Float simdMin(const Float& value);

    UInt simdSum(const UInt& value);
    UInt simdMax(const UInt& value);
    UInt simdMin(const UInt& value);

    UInt simdGroupIndex();

    SimdMatrix simdMatrix(float fill = 0.f);

    SimdMatrix simdMatrix(const Shared<Float>& tile,
                          const UInt& offset,
                          const UInt& rowStride);

    SimdMatrix simdMatrix(const InputBuffer& buffer,
                          const UInt& offset,
                          const UInt& rowStride);

    SimdMatrix simdMatrix(const OutputBuffer& buffer,
                          const UInt& offset,
                          const UInt& rowStride);

    // offset and rowStride count 16-bit elements. Check fitsPackedSimdMatrix
    // first.
    SimdMatrix simdMatrixHalf(const InputBuffer& buffer,
                              const UInt& offset,
                              const UInt& rowStride);

    SimdMatrix simdMatrixBFloat16(const InputBuffer& buffer,
                                  const UInt& offset,
                                  const UInt& rowStride);

    void multiplyAccumulate(const SimdMatrix& accumulator,
                            const SimdMatrix& left,
                            const SimdMatrix& right);

    // Uninitialised: write it and barrier() before counting.
    template <typename T>
    SharedAtomic<T> sharedAtomic(int count)
    {
        return builder.sharedAtomic<T>(count);
    }

    // Returns the element's previous value.
    template <AtomicStorage Target>
    AtomicValue<Target> atomicAdd(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicAdd(target, index, value);
    }

    // Each returns the element's previous value; Max and Min are signed on Int.
    template <AtomicStorage Target>
    AtomicValue<Target> atomicSub(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicSub(target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicMax(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicMax(target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicMin(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicMin(target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicAnd(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicAnd(target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicOr(const Target& target,
                                 const AtomicIndex& index,
                                 const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicOr(target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target> atomicXor(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicXor(target, index, value);
    }

    template <AtomicStorage Target>
    AtomicValue<Target>
        atomicExchange(const Target& target,
                       const AtomicIndex& index,
                       const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicExchange(target, index, value);
    }

    template <AtomicStorage Target>
    CompareExchangeResult<AtomicValue<Target>>
        atomicCompareExchangeWeak(const Target& target,
                                  const AtomicIndex& index,
                                  const AtomicOperand<AtomicValue<Target>>& compare,
                                  const AtomicOperand<AtomicValue<Target>>& value)
    {
        return builder.atomicCompareExchangeWeak(target, index, compare, value);
    }

    void write(const OutputBuffer& buffer, const UInt& index, const Float& value);

    // index counts records of N floats, as InputBuffer::read2/3/4 does.
    void write(const OutputBuffer& buffer, const UInt& index, const Float2& value);

    void write(const OutputBuffer& buffer, const UInt& index, const Float3& value);

    void write(const OutputBuffer& buffer, const UInt& index, const Float4& value);

    // One store; the binding must be four-byte aligned.
    void write2(const OutputBuffer& buffer, const UInt& index, const Float2& value);

    void write3(const OutputBuffer& buffer, const UInt& index, const Float3& value);

    void write4(const OutputBuffer& buffer, const UInt& index, const Float4& value);

    // Read back with InputBuffer::readHalf2 at the same index.
    void writeHalf2(const OutputBuffer& buffer,
                    const UInt& index,
                    const Float2& value);

    // Read back with InputBuffer::readBFloat16x2 at the same index.
    void writeBFloat16x2(const OutputBuffer& buffer,
                         const UInt& index,
                         const Float2& value);

    // Read back with InputBuffer::readInt8x4 or readUInt8x4 at the same index.
    void writeInt8x4(const OutputBuffer& buffer,
                     const UInt& index,
                     const Int4& value);

    void writeUInt8x4(const OutputBuffer& buffer,
                      const UInt& index,
                      const UInt4& value);

    // Each mirrors the wide packed read of the same name, at its index.
    void writeHalf4(const OutputBuffer& buffer,
                    const UInt& index,
                    const Float4& value);

    void writeBFloat16x4(const OutputBuffer& buffer,
                         const UInt& index,
                         const Float4& value);

    void writeInt8x8(const OutputBuffer& buffer,
                     const UInt& index,
                     const Int4& low,
                     const Int4& high);

    void writeUInt8x8(const OutputBuffer& buffer,
                      const UInt& index,
                      const UInt4& low,
                      const UInt4& high);

    void writeInt8x16(const OutputBuffer& buffer,
                      const UInt& index,
                      const Int4& a,
                      const Int4& b,
                      const Int4& c,
                      const Int4& d);

    void writeUInt8x16(const OutputBuffer& buffer,
                       const UInt& index,
                       const UInt4& a,
                       const UInt4& b,
                       const UInt4& c,
                       const UInt4& d);

    // Visible to the rest of the group after the next barrier().
    template <typename T>
    void write(const Shared<T>& array, const UInt& index, const T& value)
    {
        builder.write(array, index, value);
    }

    // Element (r, c) lands at offset + r * rowStride + c.
    void write(const OutputBuffer& buffer,
               const UInt& offset,
               const UInt& rowStride,
               const SimdMatrix& value);

    void write(const Shared<Float>& tile,
               const UInt& offset,
               const UInt& rowStride,
               const SimdMatrix& value);

    void write(const UIntOutputBuffer& buffer, const UInt& index, const UInt& value);

    void write(const UIntOutputBuffer& buffer, const UInt& index, unsigned value);

    void write(const UIntOutputBuffer& buffer, unsigned index, const UInt& value);

    void write(const UIntOutputBuffer& buffer, unsigned index, unsigned value);

    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt2& value);

    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt3& value);

    void
        write(const UIntOutputBuffer& buffer, const UInt& index, const UInt4& value);

    void write2(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt2& value);

    void write3(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt3& value);

    void write4(const UIntOutputBuffer& buffer,
                const UInt& index,
                const UInt4& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, int value);

    void write(const IntOutputBuffer& buffer, unsigned index, const Int& value);

    void write(const IntOutputBuffer& buffer, unsigned index, int value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int2& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int3& value);

    void write(const IntOutputBuffer& buffer, const UInt& index, const Int4& value);

    void write2(const IntOutputBuffer& buffer, const UInt& index, const Int2& value);

    void write3(const IntOutputBuffer& buffer, const UInt& index, const Int3& value);

    void write4(const IntOutputBuffer& buffer, const UInt& index, const Int4& value);

    void write(const HalfOutputBuffer& buffer, const UInt& index, const Half& value);

    void write(const HalfOutputBuffer& buffer, const UInt& index, float value);

    void write(const HalfOutputBuffer& buffer, unsigned index, const Half& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half2& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half3& value);

    void
        write(const HalfOutputBuffer& buffer, const UInt& index, const Half4& value);

    template <ShaderStructLike T>
    void
        write(const StructOutputBuffer<T>& buffer, const UInt& index, const T& value)
    {
        builder.write(buffer, index, value);
    }

    template <ShaderStructLike T>
    void write(const StructOutputBuffer<T>& buffer, unsigned index, const T& value)
    {
        builder.write(buffer, index, value);
    }

    template <ShaderStructLike T, typename M>
    void write(const StructOutputBuffer<T>& buffer,
               const UInt& index,
               M T::* member,
               const M& value)
    {
        builder.write(buffer, index, member, value);
    }

    template <AtomicStorage Target>
    void write(const Target& target,
               const AtomicIndex& index,
               const AtomicOperand<AtomicValue<Target>>& value)
    {
        builder.write(target, index, value);
    }

    void write(const WritableTexture2D& texture,
               const UInt& x,
               const UInt& y,
               const Float4& color);

    template <TextureFormat Format, StorageAccess Access>
        requires(canStore(Access))
    void write(const StorageTexture2D<Format, Access>& texture,
               const TexelCoordinates2& coordinates,
               const StorageTexelOf<Format>& value)
    {
        builder.write(texture, coordinates, value);
    }

    template <TextureFormat Format, StorageAccess Access>
        requires(canStore(Access))
    void write(const StorageTexture2DArray<Format, Access>& texture,
               const TexelCoordinates2& coordinates,
               const TextureIndex& layer,
               const StorageTexelOf<Format>& value)
    {
        builder.write(texture, coordinates, layer, value);
    }

    template <TextureFormat Format, StorageAccess Access>
        requires(canStore(Access))
    void write(const StorageTexture3D<Format, Access>& texture,
               const TexelCoordinates3& coordinates,
               const StorageTexelOf<Format>& value)
    {
        builder.write(texture, coordinates, value);
    }

    virtual void reflectMembers(ShaderVisitor& visitor) = 0;

    virtual void define() = 0;

    const GeneratedShader& generatedShader() const;

private:
    const void* packWithExtents(const std::uint32_t* extents, int count);

    GeneratedShader generated;
    Vector<std::byte> uniformBytes;
};
} // namespace eacp::GPU
