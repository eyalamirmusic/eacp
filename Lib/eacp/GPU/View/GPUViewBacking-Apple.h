#pragma once

#include "ContinuousRenderSwitch.h"

namespace eacp::GPU
{
class GPUView;

ViewVisibility platformViewVisibility(GPUView& view);

bool platformIsInLiveResize(GPUView& view);

// `changed` runs on the main thread when any window's occlusion state changes.
void* platformObserveWindowVisibility(const Callback& changed);
void platformStopObservingWindowVisibility(void* token);

// Both take the view's CAMetalLayer. A layer that cannot turn sync off stays
// synced.
void platformSetDisplaySync(void* metalLayer, bool synced);
bool platformHasDisplaySync(void* metalLayer);

double platformBackingScale(GPUView& view);

// 0 where the platform cannot tell.
double platformMaximumFramesPerSecond(GPUView& view);
} // namespace eacp::GPU
