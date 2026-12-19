#include "TemporalUpscalerBackend.h"

namespace eacp::GPU
{
OwningPointer<TemporalUpscalerBackend>
    makeNativeTemporalUpscaler(Device&, const TemporalUpscalerDescriptor&)
{
    return {};
}
} // namespace eacp::GPU
