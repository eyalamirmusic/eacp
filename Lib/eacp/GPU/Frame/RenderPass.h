#pragma once

#include "../Buffer/Buffer.h"
#include "IndirectDraw.h"
#include "OcclusionQueries.h"
#include "PassBinding.h"
#include "../RayTracing/AccelerationStructure.h"
#include "../Shader/ShaderSource.h"
#include "../Texture/Texture.h"

#include <eacp/Core/Utils/Containers.h>

namespace eacp::GPU
{
class RenderPipeline;
class Sampler;

// Ends on destruction. Obtained from Frame::beginPass.
class RenderPass
{
public:
    // Must outlive the pass it joins.
    struct Participant
    {
        virtual ~Participant() = default;

        // Called once as the pass ends, before the encoder closes, so drawing
        // here is still legal.
        virtual void flushInto(RenderPass& pass) = 0;
    };

    void addParticipant(Participant& participant);
    void removeParticipant(Participant& participant);

    // targetWidth and targetHeight are in pixels.
    explicit RenderPass(void* encoder,
                        int targetWidth = 0,
                        int targetHeight = 0,
                        OcclusionQueries* occlusionQueries = nullptr);
    ~RenderPass();

    RenderPass(const RenderPass&) = delete;
    RenderPass& operator=(const RenderPass&) = delete;

    // In target pixels, origin top-left, clamped to the target. Persists for the
    // rest of the pass.
    void setScissorRect(const Graphics::Rect& rect);

    void clearScissorRect();

    // In pixels; zero on a pass that was given no size.
    int targetWidth() const;
    int targetHeight() const;

    // In target pixels, origin top-left. A rect not wholly inside the target is
    // ignored. Persists for the rest of the pass.
    void setViewport(const Graphics::Rect& rect,
                     float nearDepth = 0.f,
                     float farDepth = 1.f);

    void clearViewport();

    void setPipeline(const RenderPipeline& pipeline);

    // Persists for the rest of the pass; zero until set.
    void setStencilReference(unsigned int value);

    void setVertexBuffer(const Buffer& buffer, int index = 0);
    void setVertexBuffer(const BufferRange& range, int index = 0);

    // `sampling` must match what the shader was compiled with.
    void setFragmentTexture(const Texture& texture,
                            int slot = 0,
                            TextureSampling sampling = {});

    void
        setFragmentTexture(const Texture& texture, int slot, const Sampler& sampler);

    // The pass that drew `renderTarget`'s depth must have ended with
    // DepthAction::Keep.
    void setFragmentDepthTexture(const Texture& renderTarget,
                                 int slot = 0,
                                 TextureSampling sampling = {});

    void setFragmentDepthTexture(const Texture& renderTarget,
                                 int slot,
                                 const Sampler& sampler);

    void setVertexTexture(const Texture& texture,
                          int slot = 0,
                          TextureSampling sampling = {});

    void setVertexTexture(const Texture& texture, int slot, const Sampler& sampler);

    void setVertexDepthTexture(const Texture& renderTarget,
                               int slot = 0,
                               TextureSampling sampling = {});

    void setVertexDepthTexture(const Texture& renderTarget,
                               int slot,
                               const Sampler& sampler);

    void setFragmentDepthTextureSlice(const Texture& renderTarget,
                                      int slice,
                                      int slot = 0,
                                      TextureSampling sampling = {});

    void setFragmentDepthTextureSlice(const Texture& renderTarget,
                                      int slice,
                                      int slot,
                                      const Sampler& sampler);

    void setVertexDepthTextureSlice(const Texture& renderTarget,
                                    int slice,
                                    int slot = 0,
                                    TextureSampling sampling = {});

    void setVertexDepthTextureSlice(const Texture& renderTarget,
                                    int slice,
                                    int slot,
                                    const Sampler& sampler);

    void setFragmentSampler(const Sampler& sampler, int slot);
    void setVertexSampler(const Sampler& sampler, int slot);

    void setVertexStorageBuffer(const Buffer& buffer, int slot = 0);
    void setFragmentStorageBuffer(const Buffer& buffer, int slot = 0);

    // range.offset must be a multiple of Device::storageBufferOffsetAlignment().
    void setVertexStorageBuffer(const BufferRange& range, int slot = 0);
    void setFragmentStorageBuffer(const BufferRange& range, int slot = 0);

    void setVertexAccelerationStructure(
        const TopLevelAccelerationStructure& structure, int slot);
    void setFragmentAccelerationStructure(
        const TopLevelAccelerationStructure& structure, int slot);

    void setVertexBytes(const void* data, int bytes, int slot = 0);
    void setFragmentBytes(const void* data, int bytes, int slot = 0);

    template <typename T>
    void setVertexUniform(const T& value, int slot = 0)
    {
        setVertexBytes(&value, (int) sizeof(T), slot);
    }

    template <typename T>
    void setFragmentUniform(const T& value, int slot = 0)
    {
        setFragmentBytes(&value, (int) sizeof(T), slot);
    }

    template <typename Program>
    void setVertexUniforms(Program& program, int slot = 0)
    {
        setVertexBytes(program.packedUniforms(), program.uniformByteSize(), slot);
    }

    template <typename Program>
    void setFragmentUniforms(Program& program, int slot = 0)
    {
        setFragmentBytes(program.packedUniforms(), program.uniformByteSize(), slot);
    }

    void draw(int vertexCount, int firstVertex = 0);

    void drawInstanced(int vertexCount,
                       int instanceCount,
                       int firstVertex = 0,
                       int firstInstance = 0);

    void drawIndexed(const Buffer& indices,
                     int indexCount,
                     IndexFormat format = IndexFormat::UInt32,
                     int firstIndex = 0,
                     int baseVertex = 0);

    void drawIndexed(const BufferRange& indices,
                     int indexCount,
                     IndexFormat format = IndexFormat::UInt32,
                     int firstIndex = 0,
                     int baseVertex = 0);

    void drawIndexedInstanced(const Buffer& indices,
                              int indexCount,
                              int instanceCount,
                              IndexFormat format = IndexFormat::UInt32,
                              int firstIndex = 0,
                              int firstInstance = 0,
                              int baseVertex = 0);

    void drawIndexedInstanced(const BufferRange& indices,
                              int indexCount,
                              int instanceCount,
                              IndexFormat format = IndexFormat::UInt32,
                              int firstIndex = 0,
                              int firstInstance = 0,
                              int baseVertex = 0);

    // `offset` is a multiple of four and leaves a whole record in the buffer.
    void drawIndirect(const Buffer& arguments, std::int64_t offset = 0);

    // A stride of zero means tightly packed.
    void drawIndirect(const Buffer& arguments,
                      std::int64_t offset,
                      int drawCount,
                      std::int64_t stride = 0);

    // Only where Device::supportsIndirectCount().
    void drawIndirectCount(const Buffer& arguments,
                           std::int64_t offset,
                           const Buffer& count,
                           std::int64_t countOffset,
                           int maxDrawCount,
                           std::int64_t stride = 0);

    void drawIndexedIndirect(const Buffer& indices,
                             IndexFormat format,
                             const Buffer& arguments,
                             std::int64_t offset = 0);

    void drawIndexedIndirect(const BufferRange& indices,
                             IndexFormat format,
                             const Buffer& arguments,
                             std::int64_t offset = 0);

    void drawIndexedIndirect(const BufferRange& indices,
                             IndexFormat format,
                             const Buffer& arguments,
                             std::int64_t offset,
                             int drawCount,
                             std::int64_t stride = 0);

    void drawIndexedIndirectCount(const BufferRange& indices,
                                  IndexFormat format,
                                  const Buffer& arguments,
                                  std::int64_t offset,
                                  const Buffer& count,
                                  std::int64_t countOffset,
                                  int maxDrawCount,
                                  std::int64_t stride = 0);

    // Binds the uniform block only to the stages that read it.
    template <typename Program>
    void setUniforms(Program& program, int slot = 0)
    {
        if (program.vertexReadsUniforms())
            setVertexUniforms(program, slot);

        if (program.fragmentReadsUniforms())
            setFragmentUniforms(program, slot);
    }

    // Binds what draw(program) would, with these vertices, and draws nothing.
    template <typename Program>
    void bind(Program& program, const Buffer& vertices)
    {
        setPipeline(program.pipeline());
        setVertexBuffer(vertices);
        setUniforms(program);

        program.bindTextures(*this);
        program.bindBuffers(*this);
    }

    template <typename Program>
    void bind(Program& program, const BufferRange& vertices)
    {
        setPipeline(program.pipeline());
        setVertexBuffer(vertices);
        setUniforms(program);

        program.bindTextures(*this);
        program.bindBuffers(*this);
    }

    template <typename Program>
    void bind(Program& program)
    {
        bind(program, program.vertices());
    }

    template <typename Program>
    void draw(Program& program)
    {
        bind(program);

        if (program.hasIndices())
            drawIndexed(
                program.indices(), program.indexCount(), program.indexFormat());
        else
            draw(program.vertexCount());
    }

    // For several ranges, bind() once and draw each instead.
    template <typename Program>
    void draw(Program& program,
              const Buffer& vertices,
              int vertexCount,
              int firstVertex = 0)
    {
        bind(program, vertices);
        draw(vertexCount, firstVertex);
    }

    template <typename Program>
    void drawInstanced(Program& program, int instanceCount, int firstInstance = 0)
    {
        bind(program);
        program.bindInstances(*this);

        if (program.hasIndices())
            drawIndexedInstanced(program.indices(),
                                 program.indexCount(),
                                 instanceCount,
                                 program.indexFormat(),
                                 0,
                                 firstInstance);
        else
            drawInstanced(program.vertexCount(), instanceCount, 0, firstInstance);
    }

    // One query open at a time, each index at most once per pass. Results are
    // readable once the frame has finished.
    void beginOcclusionQuery(int index,
                             OcclusionMode mode = OcclusionMode::SampleCount);

    void endOcclusionQuery();

    void end();

    // Metal buffer(uniformBase + slot) holds uniform block `slot`.
    static constexpr int uniformBase = 16;

    // Metal buffer(bufferBase + slot) holds storage buffer `slot`.
    static constexpr int bufferBase = 24;

    // D3D t(bufferRegisterBase + slot) holds storage buffer `slot`.
    static constexpr int bufferRegisterBase = 16;

    static constexpr int maxStageTextureSlots = 16;

    // D3D12 s(samplerRegisterBase + slot) holds the per-bind sampler of `slot`.
    static constexpr int samplerRegisterBase = 8;

private:
    void drainParticipants();

    // `slice` is read only for TexturePlane::DepthSlice.
    void bindNativeTexture(ShaderStage stage,
                           TexturePlane plane,
                           const Texture& texture,
                           int slice,
                           int slot,
                           const PassSampler& sampler);

    void bindNativeSampler(ShaderStage stage, const Sampler& sampler, int slot);

    void setNativeVertexAccelerationStructure(
        const TopLevelAccelerationStructure& structure, int slot);
    void setNativeFragmentAccelerationStructure(
        const TopLevelAccelerationStructure& structure, int slot);

    Vector<Participant*> participants;
    bool drained = false;

    struct UsedQuery
    {
        int index = 0;
        OcclusionMode mode = OcclusionMode::SampleCount;
    };

    void nativeBeginOcclusionQuery(int index, OcclusionMode mode);
    void nativeEndOcclusionQuery(int index, OcclusionMode mode);
    void resolveOcclusionQueries();

    OcclusionQueries* occlusionQueries = nullptr;
    Vector<UsedQuery> usedQueries;
    int openQuery = -1;

    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
