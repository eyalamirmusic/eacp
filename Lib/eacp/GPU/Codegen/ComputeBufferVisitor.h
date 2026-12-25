#pragma once

#include "ShaderMembers.h"

namespace eacp::GPU
{
// Hands every storage-buffer member of a kernel to one function.
class ComputeBufferVisitor : public ShaderVisitor
{
protected:
    // `member` is the kernel member's own value, so its address names the member.
    virtual void
        onBuffer(const BufferRange& member, int slot, BufferAccess access) = 0;

    void onUniform(const char*,
                   ValueType,
                   detail::ValueHandle&,
                   const void*) override;

    void onInputBuffer(const char*,
                       InputBuffer& handle,
                       const BufferRange& range) override;

    void onOutputBuffer(const char*,
                        OutputBuffer& handle,
                        const BufferRange& range) override;

    void onUIntInputBuffer(const char*,
                           UIntInputBuffer& handle,
                           const BufferRange& range) override;

    void onUIntOutputBuffer(const char*,
                            UIntOutputBuffer& handle,
                            const BufferRange& range) override;

    void onIntInputBuffer(const char*,
                          IntInputBuffer& handle,
                          const BufferRange& range) override;

    void onIntOutputBuffer(const char*,
                           IntOutputBuffer& handle,
                           const BufferRange& range) override;

    void onHalfInputBuffer(const char*,
                           HalfInputBuffer& handle,
                           const BufferRange& range) override;

    void onHalfOutputBuffer(const char*,
                            HalfOutputBuffer& handle,
                            const BufferRange& range) override;

    void onAtomicBuffer(const char*,
                        AtomicBuffer& handle,
                        const BufferRange& range) override;

    void onIntAtomicBuffer(const char*,
                           IntAtomicBuffer& handle,
                           const BufferRange& range) override;

    void onStructBuffer(const char*,
                        BufferAccess access,
                        detail::StructBufferHandle& handle,
                        int (*)(ShaderGraph&),
                        const BufferRange& range) override;
};
} // namespace eacp::GPU
