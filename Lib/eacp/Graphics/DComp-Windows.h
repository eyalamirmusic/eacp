#pragma once

// Main thread only. Device tiers, device loss and sessions without a
// compositor: Docs/Architecture.md, "Windows devices".

#include "D2D-Windows.h"

#include <eacp/Core/Utils/Time.h>

#include <dcomp.h>

#include <cstdint>

struct ID3D11Device;
struct IDXGIDevice;

namespace eacp::Graphics
{

using Microsoft::WRL::ComPtr;

ID2D1Factory1* getD2DFactory();
IDWriteFactory* getDWriteFactory();
ID3D11Device* getD3DDevice();
IDXGIDevice* getDXGIDevice();
ID2D1Device* getD2DDevice();

// Null, and isCompositorInitialized() false, in a session with no desktop
// compositor; text and renderToImage still work.
IDCompositionDesktopDevice* getCompositionDevice();
bool isCompositorInitialized();

// Nothing reaches the screen until this. Commit once per render pass.
void commitComposition();

HRESULT insertVisualAtTop(IDCompositionVisual2* parent, IDCompositionVisual2* child);
HRESULT insertVisualAtBottom(IDCompositionVisual2* parent,
                             IDCompositionVisual2* child);

// Holders of a visual, surface or target rebuild them when this moves.
uint64_t getCompositionGeneration();

// True when `hr` was a device loss and a replacement device is live: drop the
// current frame. Every host then rebuilds and redraws.
bool handleDeviceLossIfNeeded(HRESULT hr);

// For a caller that needs a device in a process that may never pump the loop.
void retryDeviceRecoveryIfDue();

// For a new host. Schedules a callback per call, so not for a per-frame path.
void resumeDeviceRecovery();

namespace Detail
{
// Test seam: the next `count` passes through `point` fail with `hr`.
enum class DeviceFault
{
    CreateRenderingDevice,
    CreateCompositionDevice,
    SnapshotCreateDeviceContext,
    SnapshotEndDraw,
    Count
};

void injectDeviceFault(DeviceFault point, HRESULT hr, int count = 1);

HRESULT takeInjectedDeviceFault(DeviceFault point);

// Test seam: a failed recovery is retried after `first`, the delay doubling up
// to `longest`. Takes effect from the next failure; 500 ms and 30 s by default.
void setDeviceRecoveryRetryDelays(Time::MS first, Time::MS longest);
} // namespace Detail

} // namespace eacp::Graphics
