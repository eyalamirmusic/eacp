#pragma once

#include "LogCapture.h"

#include <eacp/Core/Utils/Common.h>

#include <string>

#if defined(_WIN32)
#include "DebugLayerErrors-Windows.h"
// Frees the names far, near and small; FAR and NEAR stay the empty macros that
// Windows headers included later need.
#undef far
#undef near
#undef small
#undef FAR
#undef NEAR
#define FAR
#define NEAR
#endif

namespace eacp::Testing
{
// Has D3D12's debug layer also check the state of every resource a shader
// reads. Only before the process makes a device: a later call removes it.
inline void validateShaderReads()
{
#if defined(_WIN32) && !defined(NDEBUG)
    enableGPUBasedValidation();
#endif
}

// What D3D12's debug layer or, with EACP_VK_VALIDATION=1, Vulkan's validation
// layer reports of `work` on the shared device; empty when nothing. A Windows
// debug build without the debug layer is an error; a release build logs that it
// checked nothing. Metal's layer (MTL_DEBUG_LAYER=1) aborts by itself.
inline std::string validationErrorIn(const Callback& work)
{
#if defined(_WIN32)
    auto queue = debugLayerQueue();

    if (queue == nullptr)
    {
        work();
#if defined(NDEBUG)
        LOG("GPU validation not checked: no D3D12 debug layer in a release build");
        return {};
#else
        return "no D3D12 debug layer: install Windows' Graphics Tools";
#endif
    }

    auto& context = GPU::getD3D12Context(GPU::Device::shared());
    context.waitIdle();
    takeFirstError(queue.get());
    work();
    context.waitIdle();

    const auto error = takeFirstError(queue.get());
    return error.empty() ? error : "D3D12 debug layer: " + error;
#else
    const auto log = LogCapture {};
    work();
    return log.saw("VUID-") ? log.read() : std::string {};
#endif
}
} // namespace eacp::Testing
