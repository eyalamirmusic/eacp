#include "PassBinding.h"

#include "../Device/Device.h"
#include "../Texture/Sampler.h"

namespace eacp::GPU
{
void* PassSampler::native() const
{
    return sampler != nullptr ? sampler->nativeSampler()
                              : Device::shared().nativeSampler(sampling);
}
} // namespace eacp::GPU
