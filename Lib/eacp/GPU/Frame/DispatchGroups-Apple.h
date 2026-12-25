#pragma once

#import <Metal/Metal.h>

#include "DispatchGroups.h"

namespace eacp::GPU::Detail
{
inline MTLSize metalSizeOf(ThreadGroupShape shape)
{
    return MTLSizeMake(
        (NSUInteger) shape.x, (NSUInteger) shape.y, (NSUInteger) shape.z);
}

inline void encodeGroups(id<MTLComputeCommandEncoder> encoder,
                         const DispatchGroups& groups)
{
    [encoder dispatchThreadgroups:metalSizeOf(groups.count)
            threadsPerThreadgroup:metalSizeOf(groups.threadsPerGroup)];
}
} // namespace eacp::GPU::Detail
