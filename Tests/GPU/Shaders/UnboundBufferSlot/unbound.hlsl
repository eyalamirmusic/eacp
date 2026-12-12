StructuredBuffer<float> source : register(t0);
RWStructuredBuffer<float> target : register(u1);
StructuredBuffer<float> neverBound : register(t2);
RWStructuredBuffer<float> neverBoundOutput : register(u3);
cbuffer Params : register(b0) { float scale; uint count; };

[numthreads(64, 1, 1)]
void computeMain(uint3 gid : SV_DispatchThreadID)
{
    if (gid.x >= count) return;
    target[gid.x] = source[gid.x] * scale;
}
