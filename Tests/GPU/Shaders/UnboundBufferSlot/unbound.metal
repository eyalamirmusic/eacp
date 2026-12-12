#include <metal_stdlib>
using namespace metal;

struct Params { float scale; uint count; };

kernel void computeMain(device const float* source [[buffer(0)]],
                        device float* target [[buffer(1)]],
                        device const float* neverBound [[buffer(2)]],
                        device float* neverBoundOutput [[buffer(3)]],
                        constant Params& params [[buffer(16)]],
                        uint gid [[thread_position_in_grid]])
{
    if (gid >= params.count) return;
    target[gid] = source[gid] * params.scale;
}
