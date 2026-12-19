#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <array>
#include <iterator>

#include "../Buffer/StreamingBuffers.h"
#include "../Device/Device.h"
#include "../Frame/RenderPass.h"
#include "Forward.h"
#include "GeneratedShader.h"
#include "PackedVertex.h"
#include "ShaderAuthoring.h"
#include "ShaderBuilder.h"
#include "ShaderMembers.h"
#include "ShaderTypes.h"
#include "ShaderValue.h"

namespace eacp::GPU
{
namespace detail
{
bool fitsStorageMember(const Texture& texture, const StorageTextureLayout& layout);

// Logs a mismatch once per process, naming the member.
bool fitsSamplerMember(const char* name, const Sampler& sampler, bool comparison);

bool isCubeType(TextureType type);
} // namespace detail

// A packed type overrides the default by declaring a static vertexFormat.
template <typename T>
struct VertexFormatOf
{
    static constexpr auto value =
        toVertexFormat(ValueTypeOf<typename ShaderValueOf<T>::type>::value);
};

template <typename T>
    requires requires { T::vertexFormat; }
struct VertexFormatOf<T>
{
    static constexpr auto value = T::vertexFormat;
};

template <typename M, typename Handle>
constexpr int expectedAttributeBytes()
{
    if constexpr (requires { M::vertexFormat; })
        return bytesPerAttribute(M::vertexFormat);
    else
        return (int) sizeof(typename CpuValueOf<Handle>::type);
}

// Derive, list uniform members with EACP_SHADER, write define(), and call
// compile() from the most-derived constructor.
class ShaderProgram : public ShaderAuthoring
{
public:
    ShaderProgram();
    virtual ~ShaderProgram();

    ShaderProgram(const ShaderProgram&) = delete;
    ShaderProgram& operator=(const ShaderProgram&) = delete;

    const ShaderSource& source() const;

    const VertexLayout& vertexLayout() const;

    const ShaderGraph& graph() const;

    const ShaderReflection& reflection() const;

    // V's size must match the vertex layout pulled from it in define().
    template <typename V, std::size_t N>
    void setVertices(const V (&data)[N])
    {
        setVertices(data, (int) N);
    }

    template <typename Range>
        requires requires(const Range& range) {
            std::data(range);
            std::size(range);
        }
    void setVertices(const Range& data)
    {
        setVertices(std::data(data), (int) std::size(data));
    }

    template <typename V>
    void setVertices(const V* data, int count)
    {
        assert((int) sizeof(V) == vertexLayout().stride
               && "vertex element size does not match the shader's vertex layout");

        vertexBufferData.emplace(
            Device::shared(), data, (std::int64_t) sizeof(V) * count);
        vertexCountValue = count;
    }

    template <std::size_t N>
    void setIndices(const std::uint32_t (&data)[N])
    {
        setIndices(data, (int) N);
    }

    template <std::size_t N>
    void setIndices(const std::uint16_t (&data)[N])
    {
        setIndices(data, (int) N);
    }

    void setIndices(const std::uint32_t* data, int count);
    void setIndices(const std::uint16_t* data, int count);

    // bufferIndex is the instanceInput() slot. Safe to call many times a frame:
    // each call gets storage no earlier draw is still reading.
    template <typename I, std::size_t N>
    void setInstances(int bufferIndex, const I (&data)[N])
    {
        setInstances(bufferIndex, data, (int) N);
    }

    template <typename I>
    void setInstances(int bufferIndex, const I* data, int count)
    {
        assert(bufferIndex >= 0 && bufferIndex < vertexLayout().buffers.size()
               && "instance buffer slot was not declared via instanceInput");
        assert((int) sizeof(I) == vertexLayout().buffers[bufferIndex].stride
               && "instance element size does not match the shader's "
                  "per-instance layout");

        if (instanceBuffers.size() <= bufferIndex)
        {
            instanceStreams.resize(bufferIndex + 1);
            instanceBuffers.resize(bufferIndex + 1);
        }

        auto& stream = instanceStreams[bufferIndex];

        if (!stream.has_value())
            stream.emplace(BufferUsage::Vertex);

        instanceBuffers[bufferIndex] =
            stream->write(data, (std::int64_t) sizeof(I) * count);
        instanceCountValue = count;
        setExternalInstanceBuffer(bufferIndex, nullptr);
    }

    // Borrows buffer, which must outlive the draw and match the slot's stride.
    void setInstanceBuffer(int bufferIndex, const Buffer& buffer, int count);

    // sampleCount and colorFormat must match the render target.
    void prepare(int sampleCount,
                 bool depth = false,
                 PrimitiveTopology topology = PrimitiveTopology::Triangles,
                 BlendMode blendMode = BlendMode::None,
                 PixelFormat colorFormat = PixelFormat::BGRA8Unorm);

    // The descriptor's library and vertex layout are ignored.
    void prepare(RenderPipelineDescriptor descriptor);

    // Replaces the descriptor's constants; refused values log and leave an
    // invalid pipeline.
    void prepare(RenderPipelineDescriptor descriptor,
                 const OverrideValues& overrides);

    // Touches no device; empty where prepare() would refuse the defaults.
    std::optional<RenderPipelineDescriptor>
        pipelineDescriptorFor(RenderPipelineDescriptor descriptor,
                              const ShaderLibrary& library) const;

    // Call after prepare(). Returns whether the pipeline is valid.
    bool specialize(const OverrideValues& overrides);

    bool fitsShaderFloat16(const Device& device) const;

    bool fitsSampleRateShading(const Device& device) const;

    bool fitsRayQueries(const Device& device) const;

    bool usesRayQueryFallback() const;

    const RenderPipeline& pipeline() const;

    // False before prepare().
    bool isPrecompiled() const;

    bool isPrecompiled(const OverrideValues& overrides) const;

    const Buffer& vertices() const;
    constexpr int vertexCount() const { return vertexCountValue; }

    // Call before vertices(), which needs a prior setVertices.
    bool hasVertices() const;

    bool hasIndices() const;
    const Buffer& indices() const;
    constexpr int indexCount() const { return indexCountValue; }
    constexpr IndexFormat indexFormat() const { return indexFormatValue; }

    const void* packedUniforms();

    int uniformByteSize() const;
    bool hasUniforms() const;

    bool vertexReadsUniforms() const;
    bool fragmentReadsUniforms() const;

    void bindTextures(RenderPass& pass);

    void bindBuffers(RenderPass& pass);

    constexpr bool isInstanced() const { return usesInstancing; }

    constexpr int instanceCount() const { return instanceCountValue; }

    void bindInstances(RenderPass& pass);

protected:
    void compile();

    template <typename C, typename M>
    typename ShaderValueOf<M>::type vertexInput(M C::* member)
    {
        using Handle = typename ShaderValueOf<M>::type;
        static_assert((int) sizeof(M) == expectedAttributeBytes<M, Handle>(),
                      "vertex field size does not match the format it declares");

        constexpr auto type = ValueTypeOf<Handle>::value;
        vertexLayoutData.attribute(VertexFormatOf<M>::value, memberOffset(member));
        vertexLayoutData.stride = (int) sizeof(C);

        auto added = builder.addVertexInput(type);

        auto handle = Handle {};
        handle.graph = added.graph;
        handle.node = added.node;
        return handle;
    }

    // bufferIndex starts at 1; slot 0 holds the per-vertex geometry.
    template <typename C, typename M>
    typename ShaderValueOf<M>::type instanceInput(M C::* member, int bufferIndex)
    {
        using Handle = typename ShaderValueOf<M>::type;
        static_assert((int) sizeof(M) == expectedAttributeBytes<M, Handle>(),
                      "instance field size does not match the format it declares");

        constexpr auto type = ValueTypeOf<Handle>::value;
        vertexLayoutData.attribute(
            VertexFormatOf<M>::value, memberOffset(member), bufferIndex);
        vertexLayoutData.buffer(bufferIndex, (int) sizeof(C), StepRate::PerInstance);
        usesInstancing = true;

        auto added = builder.addInstanceInput(type, bufferIndex);

        auto handle = Handle {};
        handle.graph = added.graph;
        handle.node = added.node;
        return handle;
    }

    Float varying(const Float& vertexValue);
    Float2 varying(const Float2& vertexValue);
    Float3 varying(const Float3& vertexValue);
    Float4 varying(const Float4& vertexValue);
    UInt varying(const UInt& vertexValue);

    Float varying(const Float& vertexValue, const Interpolation& interpolation);
    Float2 varying(const Float2& vertexValue, const Interpolation& interpolation);
    Float3 varying(const Float3& vertexValue, const Interpolation& interpolation);
    Float4 varying(const Float4& vertexValue, const Interpolation& interpolation);
    UInt varying(const UInt& vertexValue, const Interpolation& interpolation);

    Float4 fragmentCoordinate();
    UInt vertexId();
    UInt instanceId();
    Bool frontFacing();
    UInt sampleIndex();
    UInt sampleMask();

    Bool boolean(bool value);
    Int integer(int value);

    template <ShaderValueLike T, SameShaderShape<T>... Rest>
    ConstantArray<ShaderBase<T>, 1 + (int) sizeof...(Rest)>
        array(const T& first, const Rest&... rest)
    {
        return builder.array(first, rest...);
    }

    void discard();

    template <typename Body>
    void vertexStage(Body&& body)
    {
        builder.vertexStage(std::forward<Body>(body));
    }

    // Column-major, right-handed, [0, 1] depth.
    Float4x4 translate(float x, float y, float z);
    Float4x4 translate(const Float& x, const Float& y, const Float& z);
    Float4x4 rotateY(const Float& angle);
    Float4x4 rotateZ(const Float& angle);
    Float4x4 rotateX(float radians);

    Float4x4 perspective(const Float& aspect, float fovY, float nearZ, float farZ);

    void setPosition(const Float4& clipPosition);
    void setFragment(const Float4& color);

    template <FragmentOutputValue T>
    void setFragment(int target, const T& value)
    {
        builder.fragment(target, value);
    }

    template <FragmentOutputValue T>
    void setFragment(int target, const Var<T>& value)
    {
        builder.fragment(target, value);
    }

    void setFragmentDepth(const Float& depth);
    void setSampleMask(const UInt& mask);

    void setDiscardBelow(const Float& value, float threshold);

    virtual void reflectMembers(ShaderVisitor& visitor) = 0;

    virtual void define() = 0;

private:
    void packUniforms();

    void setExternalInstanceBuffer(int bufferIndex, const Buffer* buffer);

    BufferRange instanceBufferAt(int slot) const;

    void uploadIndices(const void* data,
                       int elementSize,
                       int count,
                       IndexFormat format);

    const GeneratedShader& activeShader() const;

    GeneratedShader generated;
    bool rayQueryFallback = false;

    const TopLevelAccelerationStructure* emptyScene = nullptr;
    VertexLayout vertexLayoutData;
    Vector<std::byte> uniformBytes;

    void useRefusedPipeline();

    struct Specialization
    {
        explicit Specialization(const RenderPipelineDescriptor& descriptor)
            : constants(descriptor.constants)
            , pipeline(Device::shared(), descriptor)
        {
        }

        PipelineConstants constants;
        RenderPipeline pipeline;
    };

    std::optional<Buffer> vertexBufferData;
    std::optional<Buffer> indexBufferData;
    std::shared_ptr<const ShaderLibrary> shaderLibrary;
    std::optional<RenderPipelineDescriptor> preparedDescriptor;
    OwnedVector<Specialization> specializations;
    std::optional<ShaderLibrary> refusedLibrary;
    std::optional<RenderPipeline> refusedPipeline;
    const RenderPipeline* currentPipeline = nullptr;

    bool usesInstancing = false;
    Vector<std::optional<StreamingBuffers>> instanceStreams;
    Vector<BufferRange> instanceBuffers;

    Vector<const Buffer*> externalInstanceBuffers;
    int instanceCountValue = 0;

    int vertexCountValue = 0;
    int indexCountValue = 0;
    IndexFormat indexFormatValue = IndexFormat::UInt32;
};
} // namespace eacp::GPU
