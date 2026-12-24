// GPUNoPumpTests' device is requested without these (CMake/Web/WebGPU.js), so
// its format cases meet a device that lacks them on any adapter: SwiftShader
// has none of them, a Metal or Vulkan adapter usually has all. Tier 2 brings
// tier 1 with it, so both are withheld. Without timestamp-query the timing case
// meets a device that times nothing.
Module['eacpWebGPUWithheldFeatures'] = [
    'timestamp-query',
    'texture-formats-tier1',
    'texture-formats-tier2',
    'rg11b10ufloat-renderable'
];
