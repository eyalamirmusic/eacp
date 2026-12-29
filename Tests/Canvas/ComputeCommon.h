#pragma once

#include <eacp/CanvasGPU/ComputeCanvas.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/GPU/Device/Device.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>

namespace CanvasComputeCommon
{
// Aborts before any device is made or listed when EACP_CANVAS_REQUIRE_ADAPTER
// names the Basic Render Driver and EACP_D3D12_WARP is not true: only that
// variable keeps D3D12 from making a device on a hardware adapter, and
// requireAdapter can check the name only once a device exists.
inline void requireWarpForBasicRenderDriver()
{
    auto required = eacp::getEnvValue("EACP_CANVAS_REQUIRE_ADAPTER");

    if (required.find("Basic Render Driver") == std::string::npos)
        return;

    if (eacp::getEnvBool("EACP_D3D12_WARP").value_or(false))
        return;

    std::fprintf(stderr,
                 "EACP_CANVAS_REQUIRE_ADAPTER is \"%s\" but EACP_D3D12_WARP is "
                 "not true: aborting before any GPU device is made\n",
                 required.c_str());
    std::fflush(stderr);
    std::abort();
}

// Prints the GPU adapter before anything draws on it; when
// EACP_CANVAS_REQUIRE_ADAPTER names an adapter, aborts on any other.
inline void requireAdapter()
{
    static const auto checked = []
    {
        requireWarpForBasicRenderDriver();

        auto name = eacp::CanvasGPU::ComputeCanvas::deviceName();
        std::fprintf(stderr, "adapter %s\n", name.c_str());
        std::fflush(stderr);

        if (auto required = eacp::getEnv("EACP_CANVAS_REQUIRE_ADAPTER");
            required && name != *required)
        {
            std::fprintf(stderr, "adapter is not %s: aborting\n", required->c_str());
            std::fflush(stderr);
            std::abort();
        }

        return true;
    }();

    (void) checked;
}

// Ends the process at once, without tearing down the device, so that a run
// whose device failed stops instead of drawing on.
[[noreturn]] inline void stopOnDeviceFailure(std::string_view scene,
                                             std::string_view what)
{
    std::fflush(stdout);
    std::fprintf(stderr,
                 "%.*s: the compute canvas or its device failed (%.*s): "
                 "stopping\n",
                 (int) scene.size(),
                 scene.data(),
                 (int) what.size(),
                 what.data());
    std::fflush(stderr);
    std::_Exit(3);
}

// Stops the run when the device it started on is no longer valid or was
// rebuilt; the first call, after requireAdapter, notes the device.
inline void requireSameDevice(std::string_view scene)
{
    auto& device = eacp::GPU::Device::shared();
    static const auto generation = device.backendGeneration();

    if (!device.isValid())
        stopOnDeviceFailure(scene, "the device is no longer valid");

    if (device.backendGeneration() != generation)
        stopOnDeviceFailure(scene, "the device was rebuilt");
}
} // namespace CanvasComputeCommon
