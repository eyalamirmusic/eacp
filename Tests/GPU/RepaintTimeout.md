# Linux GPUView loses an on-demand repaint after one Vulkan timeout

When a menu opens, its state can change while the window still shows the previous frame. A single `VK_TIMEOUT` from `vkAcquireNextImageKHR` is enough to reproduce the missed redraw in a bare `GPUView`.

**Expected behavior.** A visible, idle view should retry the pending repaint when an image becomes available, without waiting for another input event or spinning while the surface is unavailable.

**Observed on develop at `16565446869f`.** On AMD Renoir (RADV), NVIDIA RTX 2060 Max-Q (620.73.04) and Mesa llvmpipe, the test counted one acquisition attempt and no render for 2.5 seconds. A second explicit repaint rendered on all three. These are render callbacks and acquisition counts. The desktop was locked during the runs, so they give no measure of when a frame became visible.

## Reproduce

From the repository root on a Linux desktop with Vulkan and the normal build dependencies, run the following commands. The diagnostic is separate from the default test suite because it changes a process-wide volk function pointer.

```sh
cmake -S . -B build -G Ninja -DEACP_ENABLE_TESTS=ON -DEACP_ENABLE_EXAMPLES=OFF -DEACP_BUILD_WEBVIEW=OFF
cmake --build build --target RepaintTimeout
EACP_HEADLESS=0 EACP_WINDOW_SYSTEM=wayland ./build/Tests/GPU/RepaintTimeout
```

Keep the small window visible and undisturbed. Resizing or exposing it can cause an unrelated repaint. To select a specific Vulkan driver, set `VK_DRIVER_FILES` to its ICD JSON path for the last command.

The test first verifies that an ordinary repaint renders. It then returns `VK_TIMEOUT` immediately on exactly one acquisition, forwarding any retries to the real driver. The event loop continues running. After the wait, the test restores the driver entry point before requesting a control repaint if needed.

```text
Acquire attempts including the forced timeout: 1
FAIL: no retry in 2.5 s. A second repaint request rendered.
```

Exit 1 reproduces the missed retry. Exit 0 means the view rendered after a further acquisition without a second request from the test. Exit 2 means the setup or controls were inconclusive.

## Where the request goes

In [View-Linux.cpp](../../Lib/eacp/Graphics/View/View-Linux.cpp), the queued repaint clears `repaintPending` before calling `onRepaint`. In [GPUView-Linux.cpp](../../Lib/eacp/GPU/View/GPUView-Linux.cpp), that callback ignores the return value of `render()`. A timeout in `renderOneFrame()` returns false before drawing or calling `requestFrameCallback()`. The timer in `watchSkippedTick()` handles deliberately skipped ticks during continuous rendering.

## Separate driver observation

On Ubuntu 26.04.1 with Linux 7.0.0-48 and KWin 6.6.6, an application also saw real NVIDIA acquisition timeouts of 103–108 ms. A separate Vulkan program without a display connection found exported NVIDIA sync files still pending after the Vulkan fence signaled and the queue became idle in four runs. AMD completed 960 submissions. This may explain the initial stalls on that machine. The test above isolates how the view responds to a timeout regardless of its cause.
