#include "ComputeBufferVisitor.h"

namespace eacp::GPU
{
void ComputeBufferVisitor::onUniform(const char*,
                                     ValueType,
                                     detail::ValueHandle&,
                                     const void*)
{
}

void ComputeBufferVisitor::onInputBuffer(const char*,
                                         InputBuffer& handle,
                                         const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Read);
}

void ComputeBufferVisitor::onOutputBuffer(const char*,
                                          OutputBuffer& handle,
                                          const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Write);
}

void ComputeBufferVisitor::onUIntInputBuffer(const char*,
                                             UIntInputBuffer& handle,
                                             const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Read);
}

void ComputeBufferVisitor::onUIntOutputBuffer(const char*,
                                              UIntOutputBuffer& handle,
                                              const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Write);
}

void ComputeBufferVisitor::onIntInputBuffer(const char*,
                                            IntInputBuffer& handle,
                                            const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Read);
}

void ComputeBufferVisitor::onIntOutputBuffer(const char*,
                                             IntOutputBuffer& handle,
                                             const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Write);
}

void ComputeBufferVisitor::onHalfInputBuffer(const char*,
                                             HalfInputBuffer& handle,
                                             const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Read);
}

void ComputeBufferVisitor::onHalfOutputBuffer(const char*,
                                              HalfOutputBuffer& handle,
                                              const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Write);
}

void ComputeBufferVisitor::onAtomicBuffer(const char*,
                                          AtomicBuffer& handle,
                                          const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Atomic);
}

void ComputeBufferVisitor::onIntAtomicBuffer(const char*,
                                             IntAtomicBuffer& handle,
                                             const BufferRange& range)
{
    onBuffer(range, handle.slot, BufferAccess::Atomic);
}

void ComputeBufferVisitor::onStructBuffer(const char*,
                                          BufferAccess access,
                                          detail::StructBufferHandle& handle,
                                          int (*)(ShaderGraph&),
                                          const BufferRange& range)
{
    onBuffer(range, handle.slot, access);
}
} // namespace eacp::GPU
