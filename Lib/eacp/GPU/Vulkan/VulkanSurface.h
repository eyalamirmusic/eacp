#pragma once

#include "VulkanContext.h"

#include <eacp/Graphics/View/View-Linux.h>

namespace eacp::GPU
{
Vector<const char*> windowSystemSurfaceExtensions();

bool createWindowSystemSurface(VkInstance instance,
                               const Graphics::NativeSurfaceHandle& handle,
                               VkSurfaceKHR& surface);
} // namespace eacp::GPU
