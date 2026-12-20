#pragma once

#import <Foundation/Foundation.h>

#if __has_include(<MetalFX/MetalFX.h>)
#import <MetalFX/MetalFX.h>
#define EACP_HAS_METALFX 1
#else
#define EACP_HAS_METALFX 0
#endif

namespace eacp::GPU
{
// MetalFX is loaded at run time rather than linked, as the iOS simulator SDK
// has no MetalFX.framework. Nil where the system has no MetalFX.
Class metalFXTemporalScalerDescriptorClass();
} // namespace eacp::GPU
