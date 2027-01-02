# GPU

Metal on Apple platforms, D3D12 on Windows, Vulkan on Linux and Android and WebGPU on the
web, behind one API — and a shader EDSL that makes a shader a C++ struct rather than a string
literal per backend. The same kernel the EDSL records also runs with no device
at all: `CpuCompute/` interprets it on the calling thread ("Running a kernel on
the CPU" below), and `Lib/eacp/ML` lifts tensor-level compute written against
the same `Buffer`s into a Core ML program that the Apple Neural Engine can run
(`Lib/eacp/ML/README.md`).

Everything here is main-thread only, like the rest of eacp, and every public
type hides its backend behind a `Pimpl`, so nothing Metal or D3D leaks into a
header an app includes.

More precisely: everything belongs to the thread that made the `Device` it came
from, and `Device::shared()` belongs to the main thread whichever thread asked
for it first — every `GPUView` and every `Frame` drives that one from there. A
worker that wants the GPU without queueing behind the main thread makes a
`Device` of its own (`auto worker = GPU::Device();`) and keeps the whole chain —
buffers, pipelines, command buffers — on that thread; reaching `Device::shared()`
from there to compile a kernel is allowed and does not move its ownership.
`Device::assertOwningThread()` is the rule as a debug assertion, and creating a
buffer, reading or updating one, beginning a frame, and submitting, waiting on
or reading back a command buffer all call it. It is one thread-id compare behind
an `assert`, so a release build pays for nothing but the call.

State that is only valid on one `Device` — a kernel prepared for it — goes in
`device.perDevice<T>()`: one `T` per `Device`, made on first use and destroyed
with it, before the backend device. It is safe to ask for from any thread.

## Choosing a GPU

On a machine with more than one GPU — a laptop whose integrated GPU drives the
display beside a discrete one — the GPU is chosen once per process, when the
first `Device` comes up. Call `GPU::setPowerPreference` before that:

```cpp
GPU::setPowerPreference(GPU::PowerPreference::HighPerformance);
```

| Preference | Takes |
| --- | --- |
| `SystemDefault` (the default) | The first usable GPU in the system's order — on Linux the display GPU, unless `DRI_PRIME` or the driver's offload variables put another first |
| `HighPerformance` | Discrete, then integrated, then virtual |
| `LowPower` | Integrated, then discrete, then virtual |

A CPU device (lavapipe) is taken only when no GPU qualifies, and between two
of the same kind the earlier one wins. A call after the GPU was chosen has no
effect and logs a warning. `EACP_GPU_POWER=default|low|high` (any case)
overrides the call, and `EACP_VK_SOFTWARE=1` overrides both.
`getPowerPreference()` answers what the choice uses, the variable included.

Only Vulkan honours it so far; Metal, D3D12 and WebGPU store it and ignore it.

## The pieces

| | |
| --- | --- |
| `Device` | The process-wide device and queue. `Device::shared()`, and `isValid()` on a machine with no GPU |
| `GPUView` | A `View` that owns a swapchain and hands you a `Frame` each tick, or on demand from inside another view's render (`renderFrame`) |
| `Frame` | One frame's command buffer. Presents and commits on destruction; `Frame::Redirect` points it at a texture |
| `RenderPass` | Records draws. Ends its encoder on destruction |
| `Buffer` | Vertex, index and storage buffers |
| `Texture` | 2D textures: uploaded, wrapped zero-copy from a camera or video buffer ("A texture over a pixel buffer"), or rendered into |
| `RenderPipeline` | A compiled pipeline state |
| `CommandBuffer` / `ComputePass` | The compute path — off-screen, blocking or not; `Frame::beginCompute` puts one on a frame |
| `PreparedCompute` | One dispatch set up once and submitted again and again, with no allocation of eacp's own per submission. Metal only so far |
| `RealtimeCompute` | A kernel run on the GPU by a worker thread for an audio callback, which neither allocates nor locks ("A kernel behind an audio callback") |
| `Codegen/` | The shader EDSL and the MSL / HLSL / GLSL emitters, plus `ComputeKernel`, the device-free half of a `ComputeProgram` |
| `CpuCompute/` | `eacp-cpu-compute`: the interpreter that runs a recorded compute kernel on the CPU, allocation-free, on the calling thread, and the generator of native C++ to run in its place |
| `Spirv/` | `eacp-spirv`: glslang wrapped as a GLSL-to-SPIR-V compiler, built where the Vulkan backend ships it |
| `Dxc/` | `eacp-gpu-dxc`: the official DXC release fetched through `OnlineResource`, for the opt-in run-time DXIL compile on D3D12 ("Compiling with DXC at run time") |
| `Vulkan/` | The Linux backend — see "Linux" below |

## A shader

`define()` records a graph of value handles. Nothing in it is text: the emitters
turn that one source into MSL, into HLSL and into GLSL 450 (compiled to SPIR-V
by glslang on Linux), so the three backends cannot drift apart on a shader an
app wrote once.

```cpp
#include <eacp/GPU/GPU.h>

using namespace eacp;
using namespace eacp::GPU;

struct Vertex
{
    float position[2];
};

EACP_SHADER_VALUE(Vertex, Float2)

struct Waves final : ShaderProgram
{
    Waves() { compile(); }

    void define() override
    {
        auto position = vertexInput(&Vertex::position);
        auto uv = varying(position);

        setPosition(float4(position, 0.f, 1.f));
        setFragment(float4(0.5f + 0.5f * sin(uv.x() * 8.f + time), uv.y(), 0.f, 1.f));
    }

    Uniform<Float> time;

    EACP_SHADER(time)
};
```

`compile()` runs from the most-derived constructor: it walks the uniform members
that `EACP_SHADER` names and then calls `define()` through the vtable. After
that, `prepare(sampleCount)` builds the library and the pipeline, and
`pass.draw(shader)` binds everything and issues the draw.

The uniform block is bound only to the stage that reads one. Which stage that is
comes from the same walk the emitter declares the block from, so a bind cannot
disagree with the signature it is aimed at — and a stage that never declared it
is not bound at all, which is what Metal's validation layer otherwise reports as
an unused binding. App code that takes `draw(program)` apart to draw its own
geometry should call `pass.setUniforms(program)` rather than the two per-stage
setters, for the same reason.

### The CPU types a shader value is fed from

A vertex field or a uniform can be any CPU type whose shape the shader layer
knows. `float`, `float[N]` and `std::array<float, N>` are built in; a type of
your own says so with `EACP_SHADER_VALUE` (or a `using ShaderValue = Float3;`
member), and `Core/Maths` arrives already registered — `Maths::Vec2`, `Vec3`,
`Vec4` and a column-major `Maths::Mat4`, all packed exactly as the float2 /
float3 / float4 / float4x4 they stand for.

That is the whole point of them: the same value does the CPU-side geometry and
crosses to the GPU with nothing to repack or transpose.

```cpp
using namespace eacp::Maths;

struct Vertex
{
    Vec3 position;
    Vec3 normal;
};

// ... in the view:
auto view = Mat4::lookAt(eye, {0.f, 0.f, 0.f}, {0.f, 1.f, 0.f});
auto projection = Mat4::perspective(aspect, radians(50.f), 0.1f, 200.f);

shader.viewProjection = projection * view;   // Uniform<Float4x4>
shader.lightDirection = normalize(eye);      // Uniform<Float3>
```

`Mat4` is right-handed with a `[0, 1]` depth range — what both backends clip
against, and what `ShaderProgram::perspective` builds — so a matrix assembled on
the CPU and one assembled inside `define()` mean the same thing. Apps/GPU has
both: `Teapot` and `Maze` send scalars and let the shader build the matrices,
`CubeMap` and `StencilShadows` build them here and send the result.

### Vertex formats past the packed five

The EDSL's packed field types (`UNorm8x4`, `Float16x2`, `Float16x4`,
`SNorm16x2`, `SNorm16x4`, in `Codegen/PackedVertex.h`) are the short list, and
each one still reads as a float in `define()`. A hand-written shader — or a
renderer translating someone else's layout, which is what the bgfx backend does
with `AttribType` — names its attributes in a `VertexLayout` instead, and has
the rest of what mesh formats ship: every 8- and 16-bit integer at one, two or
four components, normalised (`UByte2Norm`, `Byte4Norm`, `UShort4Norm`,
`ShortNorm`, ...) or not (`UByte4`, `Short2`, `UShort`, ...), a lone `Half`,
`UInt1010102Norm`, and the 32-bit `UInt`/`Int` at one to four.

```cpp
descriptor.vertexLayout.attribute(VertexFormat::Float3, 0)          // position
    .attribute(VertexFormat::Byte4Norm, 12)                          // packed normal
    .attribute(VertexFormat::UByte4, 16)                             // bone indices
    .attribute(VertexFormat::UByte4Norm, 20);                        // bone weights
descriptor.vertexLayout.stride = 24;
```

**A format without `Norm` is an integer, and the shader declares it as one**:
`uint4 indices [[attribute(2)]]`, `uint4 indices : TEXCOORD2`,
`layout(location = 2) in uvec4 indices` — `int` for the signed ones.
`isIntegerVertexFormat` says which formats those are. That is what D3D12 and
Vulkan hold a pipeline to, a UINT format feeding a float input being undefined
there; Metal also converts an integer format into a float input (`UByte4` as
`float4` reads 0..255), which a shader meant for one backend may lean on and one
meant for three must not. The other way round — a `Norm` format into a `uint4`
— Metal refuses outright, which is the pipeline `29-debugdraw` lost.

A format with fewer components than the shader declares fills in 0, 0, 1, on
every backend. There is still no three-component format below 32 bits, D3D12
having none: pad to four, which is the size bgfx gives such an attribute anyway.
`UInt1010102Norm` holds x, y and z in ten bits each from the lowest and w in the
top two, all normalised; Metal has no integer form of it, so neither does eacp.
`VertexFormatTests` draws every format into an RGBA32F target and reads each
value back exactly.

### Integer vertex attributes

An integer field is a vertex input like any other, and reads as an integer in
`define()`. `UInt8x4`, `UInt16x4` and `UInt32x4` (`Codegen/PackedVertex.h`)
hold four unsigned components of one, two or four bytes, as `UByte4`, `UShort4`
and `UInt4`, and each is a `UInt4` in the shader — what a skinned mesh's joint
indices are stored in, glTF's `JOINTS_0` as `UNSIGNED_BYTE` or
`UNSIGNED_SHORT`:

```cpp
struct SkinnedVertex
{
    float position[3];
    GPU::UInt8x4 joints;      // 4 bytes, UInt4 in define()
    GPU::UNorm8x4 weights;    // 4 bytes, Float4 in define()
};

// in define():
auto joints = vertexInput(&SkinnedVertex::joints);
auto firstJoint = joints.x();   // a UInt, ready to index with
```

The input is declared `uint4` in MSL and HLSL, `uvec4` in GLSL and
`vec4<u32>` in WGSL, so the format and the declaration agree on every backend.
Any field whose `ShaderValue` is an integer type without a `vertexFormat` of its
own — a `UInt`, an `Int3`, a `UInt4` — is laid out as the 32-bit integer
format of that shape. An integer attribute the fragment stage reads directly is
carried across flat, as an integer varying always is.

### Naming the pipeline's state

`prepare` also takes a `RenderPipelineDescriptor`, which is the form to reach for
once more than one of these is not the shader's own choice:

```cpp
auto descriptor = RenderPipelineDescriptor {};
descriptor.sampleCount = sampleCount();
descriptor.depth = true;
descriptor.blendMode = BlendMode::AlphaBlend;
descriptor.cullMode = CullMode::Back;

program.prepare(descriptor);
```

The program fills in its own library and vertex layout, so those two fields are
ignored. The positional `prepare(sampleCount, depth, topology, blend, format)`
still exists and means exactly the same thing; it just says less at the call
site, and the fields past `depth` are usually the *target's* answers rather than
the shader's.

### Blending past the four named modes

`BlendMode`'s presets are what a UI, a sprite or a glyph wants. What they do not
cover is content whose *author* chose the equation — a material system, where
"modulate by what is behind me" is something written in a file that the renderer
has to honour rather than approximate. `blend` takes the equation itself and
wins over `blendMode` when set:

```cpp
auto blend = BlendState {};
blend.enabled = true;
blend.sourceColor = BlendFactor::DestinationColor;   // `blend filter`
blend.destinationColor = BlendFactor::Zero;
blend.sourceAlpha = BlendFactor::DestinationAlpha;
blend.destinationAlpha = BlendFactor::Zero;

descriptor.blend = blend;
```

`blendStateFor(mode)` writes a preset out in the same terms, and is what both
backends build from — so a preset means one thing, stated once.

`colorWriteMask` is beside it and independent of it: which channels reach the
attachment after the blend. `ColorWriteMask::none()` is a pass that updates the
depth or stencil plane and leaves the picture alone, which is what a shadow
volume being counted needs; per-channel masking has no workaround at all and is
why the field exists rather than the trick that used to stand in for it.

### Face culling, and which way round front is

`CullMode::None` is the default: both faces rasterise, which is what a mesh whose
winding is not known to be consistent needs. Under `Front` or `Back` a
wrongly-wound triangle does not draw wrongly — it does not draw at all.

**A triangle whose vertices run counter-clockwise in clip space — the space
`setPosition` writes, with y up — is front-facing.** That is glTF's convention,
and it is stated here in clip space rather than in the image because the viewport
flips y on the way and reverses the answer.

It is worth stating at all because both backends' own defaults read "clockwise is
front-facing", which is the opposite of the convention above. What they do not
differ on is what winding means: clip-space y is up and the framebuffer origin is
top left on each, so the NDC-to-screen mapping reverses winding by the same
amount on both and one convention is spelled the same way twice —
`MTLWindingCounterClockwise` on one side, `FrontCounterClockwise = TRUE` on the
other. `Tests/GPU/CullModeTests.cpp` is what fails if either drifts.

### What the EDSL has

- `Float`, `Float2/3/4`, and the float matrices of every shape WGSL has:
  `Float2x2`, `Float3x3`, `Float4x4` and the non-square `Float2x3`, `Float2x4`,
  `Float3x2`, `Float3x4`, `Float4x2`, `Float4x3` (WGSL's `matCxR`: C columns of
  R rows, so a `Float2x3` is two `Float3` columns). Built from their columns
  (`float2x3(c0, c1)`), a column read with `m[i]` (an `int` literal checked, an
  `Int` or `UInt` clamped into the columns as a private array's index is),
  transposed — which turns a `Float2x3` into a `Float3x2` — and their
  determinant taken where square; multiplied by a vector on either side, which
  is a different product each way, by any matrix whose rows match their
  columns, summed and differenced with one of their own shape, and scaled by a
  scalar. MSL and GLSL name them columns first (`float2x3`, `mat2x3`); HLSL rows
  first, so a `Float2x3` is a `float3x2` there, built from the rows of the
  transposed shape and transposed as the square ones are, and a column is a
  row of its `transpose()`. There is no `inverse`, and that is the languages
  rather than this: GLSL has one, MSL and HLSL do not
- `Half`, `Half2/3/4` and `Half2x2` … `Half4x3` — WGSL's `f16`, a float family
  of its own (see "f16" below): the same operators, swizzles, matrix products
  and built-ins, never mixed with `Float` in one operation, crossed with
  `toHalf` / `toFloat`
- `Int` and `Int2/3/4` — signed, with `%`, the bitwise set, the shifts, the
  comparisons, and the explicit crossings `toInt` / `toFloat`
- `Bool` and `Bool2/3/4` — what a comparison yields, collapsed by `any()` /
  `all()`, compared with each other, and crossed into a number with `toInt` /
  `toFloat`. Comparing two vectors is the operator itself, componentwise,
  because that is what both shading languages give a pair of vectors
- `UInt` for the compute thread id, a buffer index, an element of an integer
  buffer, and the slot an atomic add reserved — compared against each other and
  against unsigned literals, and carrying the whole integer operator set the
  signed scalar does: `%`, the bitwise set, the shifts and `~`, each against
  another `UInt` or an unsigned literal on either side. `unsignedInteger(n)` is
  the literal itself as a handle, the unsigned sibling of `constant`, `boolean`
  and `integer`
- `UInt2/3/4` — the unsigned vectors, carrying that same set componentwise
  wherever the signed ones carry theirs, arithmetic wrapping at 2^32 rather than
  overflowing a sign, plus the crossings `toUInt` / `toInt` / `toFloat` and the
  bitcasts `asUInt` / `asFloat`. The integer types are vertex attributes too,
  read whole rather than widened to float (see "Integer vertex attributes")
- Every swizzle of up to four components, on all four families, as one node
- The intrinsic set, spelled the way the languages underneath spell it —
  `rsqrt`, `atan2`, `mix` — rather than the way GLSL does, and taking a float
  literal in any argument position: `smoothstep(0.0, w, d)` mixes a literal edge
  with a computed one, `min(0.0, g)` puts the literal first, `step(d, 0.0)`
  second. A literal is anchored on the graph whichever argument is a handle
  brought, so which positions accept one is not a question the EDSL has an
  opinion about
- The transcendentals a network's activations are written out of: `sinh`,
  `cosh`, `tanh` and `log10`, which both languages have natively, and `erf` /
  `erfc`, which neither has at all — those two are emitted as a polynomial held
  to under 6e-7 absolute, so a shader can spell the exact GELU rather than the
  tanh approximation of it. The origin is exact, which the polynomial on its own
  is not: `erf` is odd across it bit for bit and zero at it, `erfc` is one
  there, and the two sum to one
- `saturatingTanh`, which is `tanh` with its two tails answered rather than
  computed: exactly ±1 from an argument of ten outward, the native builtin
  inside it.
  What the native one does with a large argument is the driver's business, and
  eacp compiles its Metal library with no `MTLCompileOptions` — so fast math is
  on, `tanh` is evaluated through `exp`, and `tanh(990)` comes back NaN. A tanh
  GELU cubes its input on the way in, so an activation of thirty arrives as
  exactly that argument. Float32 resolves nothing between `tanh(9.011)` and one,
  so every argument answered with a constant is one whose correctly rounded tanh
  is that constant: it is a repair of the tails, not a different function. Reach
  for it wherever the argument is not bounded by construction
- The rest of WGSL's scalar built-ins: `asinh` / `acosh` / `atanh`, `fma`,
  `degrees` / `radians`, `quantizeToF16`; the bit functions `countOneBits`,
  `reverseBits`, `countLeadingZeros`, `countTrailingZeros`,
  `firstLeadingBit`, `firstTrailingBit`, `extractBits` and `insertBits` on
  `Int`, `UInt` and their vectors, the offset and count a `UInt` or a
  literal; and the normalized packs `packUnorm8x4`, `packSnorm8x4`,
  `packUnorm16x2`, `packSnorm16x2` with their `unpack…` twins (WGSL's
  `pack4x8unorm` and the rest). Each keeps WGSL's meaning where the dialects
  part: a bit field's offset is clamped to 32 and its count to what is left
  above it, a first bit that is not there is all ones (-1), an `Int`'s leading
  bit is the highest one unlike its sign, and the packs round with
  `floor(0.5 + x)` on every backend rather than with the dialect's own pack.
  HLSL has no inverse hyperbolics, so there they are the logarithm forms WGSL
  defines their accuracy by; Metal's `asinh` is taken of `|x|` and given the
  sign back, since under fast math it cancels for a negative argument.
  `degrees` and `radians` are a multiply, not a call, and `fma` is `mad` on
  HLSL
- Statements: `var`, `select`, `ifThen`, `loop`, `breakLoop`, `continueLoop`,
  and WGSL's remaining control flow - `switchOn` with `caseOf`/`defaultCase`,
  `loop(condition, body, continuing)` with `breakLoopIf`, `forLoop`,
  `returnEarly` and the fragment's `discard` (see "Control flow" below).
  A `var` takes any handle and any matrix. `select` runs across every family —
  a float, an index, an integer vector, a mask — and takes a literal on either
  side of a scalar one; the condition is a scalar `Bool` in all of them, which
  is the conditional operator both languages already print. Statements go to
  the fragment function (or the kernel), and to the vertex function inside
  `vertexStage(body)` (see "Statements in the vertex stage" below)
- Compute-only: the atomics (`atomicAdd`, `atomicSub`, `atomicMax`,
  `atomicMin`, `atomicAnd`, `atomicOr`, `atomicXor`, `atomicExchange`,
  `atomicCompareExchangeWeak`, on an `AtomicBuffer`, an `IntAtomicBuffer` or a
  `sharedAtomic<T>(count)`), `shared<T>(count)`, `moduleVar` and
  `moduleArray` (see "Functions"), `barrier`, `storageBarrier`,
  `workgroupUniformLoad`, `localId`, the
  group-wide `groupSum` / `groupMax` / `groupMin` and their SIMD-group-scoped
  siblings `simdSum` / `simdMax` / `simdMin`, and the SIMD-group matrix —
  `simdGroupIndex`, `simdMatrix`, `multiplyAccumulate` and the `write` that
  stores a fragment — see the compute section
- `Array<T, N>` with a subscript, at a literal or a computed index
- Private arrays, WGSL's `var a: array<T, N>`: `privateArray<T, N>()` (every
  element zero) or `privateArray(a, b, c)` (its type and size from the values),
  any scalar, vector or matrix element, read with `a[i]` and written with
  `a.set(i, value)` in the fragment function, the vertex function inside
  `vertexStage` or a kernel - in the stage that declared it, as a `var` is. An
  `int` literal index is checked; an `Int` or `UInt` one is clamped into `[0,
  N)` where it is recorded (`min(max(i, 0), N - 1)`, `min(i, N - 1u)`), so one
  past either end reads and writes the end element on every backend and the
  CPU executor alike. The emitters declare `T vN[N]` and fill it in a `for`
  loop; per invocation, so a large one is the backend's to place (HLSL's FXC
  spills a dynamically indexed one to indexable temps)
- Texture reads: `sample`, `sample` at a chosen level, and `fetch` at texel
  coordinates; `sample(t, uv, layer)` on a `Texture2DArray` or a
  `TextureDepth2DArray`, and `sampleCompare` on a depth texture declared with
  `TextureCompare::LessEqual` (see "Depth"); and WGSL's texture functions -
  `sampleLevel`, `sampleBias`, `sampleGrad`, `sampleCompareLevel`, `gather`,
  `gatherCompare`, `load`, `dimensions`, `levelCount`, `layerCount` - over
  every kind, `Texture3D`, `TextureCubeArray`, `TextureDepthCube` and
  `TextureDepthCubeArray` among them (see "Texture functions" below)
- Storage textures: `StorageTexture2D`, `StorageTexture2DArray` and
  `StorageTexture3D` in a format and a `StorageAccess` (`Write`, `Read`,
  `ReadWrite`), with `load`, `write`, `dimensions` and `layerCount` (see
  "Storage textures" below)
- Samplers as bindings: `SamplerBinding` and `ComparisonSamplerBinding`, handed
  to every sampling function in place of the texture's baked `TextureSampling`
  (see "Samplers as bindings" below)
- Stage built-ins: `fragmentCoordinate()`, `vertexId()`, `instanceId()`,
  `frontFacing()`, `sampleIndex()` and `sampleMask()`; the fragment outputs
  `setFragmentDepth()` and `setSampleMask()` beside `setFragment()`, and
  `setFragment(target, value)` for each colour target of a multi-target pass
  (see "Several targets at once"); and in a
  kernel `localIndex()`, `groupCount()`, `simdLaneIndex()` and
  `simdGroupSize()` (see "Stage built-ins" below)

There is no aggregate type and none is needed: the EDSL is embedded in C++, so a
struct of handles is a C++ struct.

### Texture functions

`Codegen/TextureFunctions.h` is WGSL's texture functions past the plain sample,
and four kinds beside the five the EDSL had: `Texture3D` (`ThreeD`),
`TextureCubeArray` (`CubeArray`, where `Device::supportsCubeArrays`), and
`TextureDepthCube` / `TextureDepthCubeArray`, the whole depth plane of a `Cube`
or `CubeArray` target. Each is a `Uniform<...>` member or a
`ShaderBuilder::texture3D` / `cubeTextureArray` / `depthCubeTexture` /
`depthCubeTextureArray` slot, and binds as its family does: colour with
`setFragmentTexture` / `setInputTexture`, depth with `setFragmentDepthTexture` /
`setInputDepthTexture` (a kernel's depth members, the 2D ones included, now
bind too).

| WGSL | EDSL | kinds | MSL | HLSL | GLSL |
| --- | --- | --- | --- | --- | --- |
| `textureSample` | `sample` | the new four | `sample(s, c[, layer])` | `Sample` | `texture` |
| `textureSampleLevel` | `sampleLevel` | all nine | `level(l)` | `SampleLevel` | `textureLod` |
| `textureSampleBias` | `sampleBias` | colour | `bias(b)` | `SampleBias` | `texture(t, c, b)` |
| `textureSampleGrad` | `sampleGrad` | colour | `gradient2d/3d/cube` | `SampleGrad` | `textureGrad` |
| `textureSampleCompare` | `sampleCompare` | depth | `sample_compare` | `SampleCmpLevelZero` | `texture` on a shadow sampler |
| `textureSampleCompareLevel` | `sampleCompareLevel` | depth | `sample_compare(..., level(0))` | `SampleCmpLevelZero` | `texture` on a shadow sampler |
| `textureGather` | `gather(t, c[, layer], component)` | 2D, array, cube, cube array, depth | `gather(..., component::x)` | `GatherRed`..`GatherAlpha`, `Gather` | `textureGather(t, c, n)` |
| `textureGatherCompare` | `gatherCompare` | depth | `gather_compare` | `GatherCmp` | `textureGather(t, c, ref)` |
| `textureLoad` | `load(t, texel[, layer], level)` | 2D, array, 3D, depth 2D and array | `read(uint2, [layer,] lod)` | `Load(int3/int4)` | `texelFetch` |
| `textureDimensions` | `dimensions(t[, level])` | all nine | `get_width/height/depth` | `eacpTextureInfo*` helper | `textureSize` |
| `textureNumLevels` | `levelCount` | all nine | `get_num_mip_levels` | helper `.w` | `textureQueryLevels` |
| `textureNumLayers` | `layerCount` | arrays | `get_array_size` | helper `.z` | `textureSize(t, 0).z` |

Levels and layers are an `Int`, a `UInt` or an int literal; a colour level, a
bias and a reference a `Float` or a float literal; a depth kind's level is an
integer, as WGSL has it. `sample`, `sampleBias` and `sampleCompare` take their
level from the fragment's derivatives and are fragment-stage only - a kernel
that uses them on the new path asserts (the older `sample` on a `Texture2D`
still emits HLSL's `Sample` in a kernel, which SM5 refuses), and so does a
vertex stage, on either path; the rest run in a kernel and a vertex stage as in
a fragment shader. A gather returns WGSL's order, (umin, vmax),
(umax, vmax), (umax, vmin), (umin, vmin) with v growing down the image, which
is every backend's own; `TextureFunctionDevice/` pins it on the device.
HLSL's `GetDimensions` answers through out-parameters, so each kind a shader
queries gets one helper, `uint4 eacpTextureInfo<Kind>(T t, uint level)`
returning width, height, depth or layers, and levels, and a query is a swizzle
of it. A cube array's layer count is its cubes on all three. Comparisons are
level-zero everywhere: a depth view has one level on D3D12 and Vulkan, and
GLSL's `texture()` reads the base level outside the fragment stage.

Not yet: `texture_1d` (no `TextureType::OneD`), the multisampled kinds (a
multisampled target's sample texture is render-target-only on every backend,
with no shader-read usage, view or bind), offsets on any function, and the CPU
executor, which runs no texture read at all.

### Storage textures

`Codegen/StorageTextures.h` is WGSL's `texture_storage_2d`, `_2d_array` and
`_3d`: `StorageTexture2D<Format, Access>`, `StorageTexture2DArray<...>` and
`StorageTexture3D<...>`, the format a `TextureFormat` and the access a
`StorageAccess` (`Write` when omitted). The format is part of the type, as in
WGSL, because it decides both what the texel is - `StorageTexelOf<Format>`, a
`Float4`, a `UInt4` or an `Int4`, four components whatever the format holds,
a narrower one loading with (0, 0, 1) after its channels - and what GLSL and
HLSL declare. Every format a kernel can be asked to store to is one:
everything uncompressed but `BGRA8Unorm`, the sRGB formats and `RGB9E5Float`,
which is a `static_assert`.

```cpp
struct Relax final : ComputeProgram
{
    Relax() { compile(); }

    void define() override
    {
        auto p = toInt(threadId2());
        write(heights, p, load(heights, p) * 0.5f);
    }

    Uniform<StorageTexture2D<TextureFormat::R32Float, StorageAccess::ReadWrite>>
        heights;
    EACP_SHADER(heights)
};
```

`load(t, texel)`, `load(t, texel, layer)` and `load(t, voxel)` need `Read` or
`ReadWrite`; `write(t, texel[, layer], value)` (a member of `ComputeKernel`
and `ShaderBuilder`) needs `Write` or `ReadWrite`; the other is a compile
error. Texels are an `Int2`/`UInt2` (`Int3`/`UInt3`), layers an `Int`, a
`UInt` or a literal. `dimensions(t)` is a `UInt2` (`UInt3` on a volume) and
`layerCount(t)` an array's layers. A storage slot takes its index from the
counter sampled ones do and declares no sampler.

| access | binds through | MSL | HLSL | GLSL |
| --- | --- | --- | --- | --- |
| `Write` | `setOutputTexture` (computeWrite) | `texture2d<T, access::write>` | `RWTexture2D<T>` at `u` | `writeonly image2D`, no qualifier |
| `ReadWrite` | `setOutputTexture` (computeWrite) | `texture2d<T, access::read_write>` | `RWTexture2D<T>` at `u` | `image2D` with the format's qualifier |
| `Read` | `setInputTexture`, no filtering | `texture2d<T, access::read>` | `Texture2D<T4>` at `t` | `sampler2D`, `texelFetch` level 0 |

(`texture2d_array` / `texture3d`, `RWTexture2DArray` / `RWTexture3D`,
`image2DArray` / `image3D` and so on; `T` is `float`, `uint` or `int`, `u` and
`i` prefixing the GLSL types.) HLSL's typed UAV is declared as wide as the
format - `RWTexture2D<float>` for `R32Float`, `<int2>` for `RG16Sint` - so a
single 32-bit channel loads on hardware with no typed-UAV-load extension; a
store writes that many components of the value and a load is widened back to
four. A store to a `ReadWrite` texture on Metal is followed by `fence()`, so a
later load in the same thread sees it, as WGSL promises; HLSL and GLSL keep
one invocation's image accesses in order already. Queries are
`get_width/height/depth/array_size` on Metal, `imageSize` (a `Read` one
`textureSize`) on GLSL, and on HLSL one `eacpStorageSize<slot>(t)` helper per
queried slot, taking the slot's own type.

**What each access needs.** `Read` is a texel load through the read binding,
which any texture in any format has: no `computeWrite`, no capability, and it
works in a fragment shader too (`setFragmentTexture`), WGSL's read-only
storage texture in a fragment. `Write` needs `Device::supportsComputeWrite`
for the format, as a `WritableTexture2D`'s texture always has. `ReadWrite`
needs `Device::supportsComputeReadWrite`: Metal's read-write tier (tier 1 the
three R32 formats, tier 2 the four-channel 8/16/32-bit ones and the one-channel
8/16-bit ones, never a two-channel or packed format); D3D12's
`D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD`, which the R32 formats always have and
the rest have where the driver reports the typed-UAV-load additional formats;
and on Vulkan the storage-image bit plus, for every format past the ones
SPIR-V's base `Shader` capability declares (`rgba8`, `rgba16f`, `rgba32f`,
`r32f` and the four-channel and `r32` integer ones),
`shaderStorageImageExtendedFormats`, which the device now enables where it has
it. `ComputeProgram::fitsStorageTextures(device)` asks all of them, and
`prepare()` refuses a kernel that does not fit - an invalid pipeline, a
logged slot and query - as it refuses a packed SIMD fragment.

**The texture has to match.** The member binds a texture of exactly its
format and shape - a `TwoD`, a `TwoDArray` (or a `Cube` / `CubeArray`, bound
through `setOutputTextureAsArray` / `setInputTextureAsArray` as the array of
its faces), a `ThreeD` - and binds nothing otherwise, which is what WGSL's
validation asks and what GLSL's format qualifier needs. Level 0 only.

`WritableTexture2D` stays as it was: a write-only 2D float target taking any
float format the device writes, emitted character for character as before.
A fragment shader writing a storage texture is not supported - a render
program declaring `Write` or `ReadWrite` asserts - because D3D12's render root
signature has no UAV ranges, Vulkan would need `fragmentStoresAndAtomics` and
the render passes have no output-texture bind; Metal alone could. The CPU
executor refuses storage textures by name, as it refuses every texture read.
`StorageTextureCodegen/` and `StorageTextureDevice/` are the suites.

### Samplers as bindings

`Codegen/Samplers.h` is WGSL's `sampler` and `sampler_comparison`: a sampler
the shader declares as a binding of its own and hands to the sampling
function, so what it does is whatever `Device::makeSampler` sampler is bound -
filter, mip filter, address mode per axis, border colour, anisotropy, LOD
clamp and, on a comparison sampler, the `CompareFunction`. One compiled
program then samples smoothly or crisply, clamped or tiled, as the draw says,
where a baked `TextureSampling` needs a program per configuration.

```cpp
struct Floor final : ShaderProgram
{
    Floor() { compile(); }

    void define() override
    {
        // ...
        setFragment(sample(albedo, tiled, uv)
                    * sampleCompare(shadowMap, shadow, lightUv, depth));
    }

    Uniform<Texture2D> albedo;
    Uniform<SamplerBinding> tiled;
    Uniform<TextureDepth2D> shadowMap;
    Uniform<ComparisonSamplerBinding> shadow;
    EACP_SHADER(albedo, tiled, shadowMap, shadow, ...)
};

floor.tiled = device.makeSampler(repeatLinear);
floor.shadow = device.makeSampler(lessCompare);
```

Every function takes one after the texture, WGSL's order:
`sample(t, s, coords[, layer])`, `sampleLevel`, `sampleBias`, `sampleGrad`,
`gather(t, s, coords[, layer][, component])` with a `SamplerBinding`, and
`sampleCompare`, `sampleCompareLevel`, `gatherCompare` with a
`ComparisonSamplerBinding` - on each kind its baked form takes (bias and
grad on the colour kinds, comparisons on the depth ones, no volume gather).
The handle's type is what picks, so a comparison through a plain sampler is a
compile error, as in WGSL. A depth kind sampled through a sampler need not be
declared with `TextureCompare`, and one texture may be read through several
samplers and its own baked one in one shader.

A sampler takes its slot from the texture counter - members in declaration
order, or `ShaderBuilder::sampler()` / `comparisonSampler()` - so its index
is one no texture's baked sampler holds:

| | declares | binds through |
| --- | --- | --- |
| Metal | `sampler sampler<n> [[sampler(n)]]` | `setFragmentSamplerState` / compute `setSamplerState` at `n` |
| D3D12 | `SamplerState` / `SamplerComparisonState sampler<n> : register(s<8 + n>)` | the slot's sampler table, render and compute (`RenderPass::samplerRegisterBase`); slots 0 to 7 only, shader model 5.0 ending at `s15` (`Device::maxSamplerSlots()`) |
| Vulkan | `uniform sampler` / `samplerShadow sampler<n>` at the slot's texture binding; a texture read through one also declares `texture2D textureImage<m>` (and so on per kind) at its own binding, and the call is `texture(sampler2D(textureImage<m>, sampler<n>), ...)` | render: the sampler half of the combined image sampler at `8 + n`, its image half lent by a texture bound elsewhere in the pass (never read); compute: a `VK_DESCRIPTOR_TYPE_SAMPLER` descriptor, the layout reflected from the SPIR-V |

The separate image aliases the combined image sampler at the texture's own
binding, which the Vulkan spec allows - a combined descriptor serves a
sampled-image or a sampler variable - so the fixed render layout is
unchanged; a kernel's reflected layout keeps the combined type where both
are declared. The member's bind is `RenderPass::setFragmentSampler`, plus
`setVertexSampler` where the vertex stage reads the slot, or
`ComputePass::setSampler`, and all three are public for a hand-rolled bind. A member binds only a valid `Sampler` of its own kind - one with a
`CompareFunction` on a `ComparisonSamplerBinding`, one without on a
`SamplerBinding` - and binds nothing otherwise, as an unassigned texture
does; the mismatch is logged once. D3D12's static-sampler fallback
(`Device::supportsPerBindSamplers()` false) drops the bind, so there the
register holds the fixed linear/repeat sampler, as for every per-bind
sampler.

The baked forms are untouched and emit what they always did, character for
character (`SamplerBindingCodegen/bakedSamplingEmitsWhatItAlwaysDid` pins the
whole source); a sampler slot only adds its declaration. The CPU executor
refuses a kernel declaring a sampler, naming the slot. `SamplerBindingCodegen/`
and `SamplerBindingDevice/` (Metal: filter, address modes and border, two
samplers in one draw, comparison functions, LOD clamp and mip filter, and a
gather's wrap) are the suites.

### Statements in the vertex stage

A vertex shader is a statement context too. What `vertexStage(body)` records -
`var`, `ifThen`, `loop`, `breakLoop`, `continueLoop`, and the `switchOn`,
`breakLoopIf`, `forLoop` and `returnEarly` of "Control flow" - goes to the vertex
function, run before the position and the varyings are written; everything
recorded outside it goes to the fragment function, as before:

```cpp
void define() override
{
    auto position = vertexInput(&Vertex::position);
    auto shade = Float {};

    auto displace = [&]
    {
        auto uv = position * 0.5f + 0.5f;
        auto height = var(sampleLevel(heights, uv, 0.f).x());
        auto taken = var(0);
        auto ripple = [&]
        {
            height += sin(position.x() * 8.f + toFloat(taken.get())) * amplitude;
            taken += 1;
        };

        loop(taken.get() < octaves, ripple);
        setPosition(float4(position, height.get(), 1.f));
        shade = varying(height.get());
    };

    vertexStage(displace);
    setFragment(float4(shade, shade, shade, 1.f));
}
```

Attribution is by the stage open while a statement is recorded, not by what
reads it: the graph keeps a second root block for the vertex stage
(`ShaderGraph::vertexBlock()`), opened by `beginVertexStage`, and each
variable remembers which one declared it. Expressions belong to no stage -
each function prints whatever its own outputs and statements reach, so a value
built from attributes and uniforms may be shared by both - except a variable
read, which belongs to its variable's stage: a vertex `var` reaches the
fragment through `varying()`, a fragment one never feeds the position or a
varying, and the emitter asserts both (`stagesReadOnlyTheirOwnVariables`).
Assigning a variable outside its own stage asserts at the assignment. Only
variables and control flow may be recorded in the vertex stage, as in WGSL: a
store, an atomic, a barrier, a group operation or a `discard` there asserts. `vertexStage` opens at
the top of `define()`, not nested and not inside an `ifThen` or a `loop`, and
may be opened more than once, appending to the same block.

The vertex stage reads textures and sampler bindings with an explicit level:
`sampleLevel`, `sampleGrad`, `sampleCompareLevel`, `gather`,
`gatherCompare`, `load`, the `dimensions`/`levelCount`/`layerCount` queries,
the older `sample(t, uv, level)` and `fetch`. What takes the fragment's
derivatives - `sample` with no level (a layered one included), `sampleBias`,
`sampleCompare`, `dfdx`, `dfdy`, `fwidth` - asserts there
(`vertexUsesImplicitDerivatives`). The Metal vertex function declares exactly
the slots it reads, each `[[texture(n)]]` with its baked `[[sampler(n)]]`, and a
sampler binding's `[[sampler(n)]]`; HLSL and GLSL declare their textures as
globals both functions already see. `GeneratedShader::vertexTextureSlots` is
that set, one bit per slot, and `ShaderProgram::bindTextures` binds those
members with `setVertexTexture` / `setVertexDepthTexture` / `setVertexSampler`
as well as the fragment form - one bind on D3D12 and Vulkan, whose stages share
a slot, and a second index space on Metal. `vertexReadsUniforms()` and the
Metal vertex buffer parameters follow the statements too, and the elements of
the constant arrays a stage subscripts, so a uniform or a buffer read only
inside a vertex loop or an `array()` element is still declared and bound. A
vertex stage with no statements prints byte for byte what it did before.
`VertexStatementCodegen/` and `VertexStatementDevice/` are the suites.

### Control flow

The rest of WGSL's statements, in every statement context - the fragment
function, the kernel, and the vertex function inside `vertexStage`:

```cpp
Uniform<Int> mode;

void define() override
{
    auto position = vertexInput(&Vertex::position);
    setPosition(float4(position, 0.f, 1.f));
    auto uv = varying(position * 0.5f + 0.5f);

    auto colour = var(float4(constant(0.f), 0.f, 0.f, 1.f));
    auto red = [&] { colour = float4(constant(1.f), 0.f, 0.f, 1.f); };
    auto green = [&] { colour = float4(constant(0.f), 1.f, 0.f, 1.f); };
    auto hole = [&] { discard(); };

    switchOn(mode, caseOf(0, red), caseOf({1, 2}, green), defaultCase(hole));

    auto finished = [&] { returnEarly(); };
    ifThen(uv.x() > 0.9f, finished);

    colour *= 0.5f;
    setFragment(colour.get());
}
```

`switchOn(selector, clauses...)` takes a scalar `Int` or `UInt` (a `Var` of one
too) and clauses made by `caseOf(value, body)`, `caseOf({values...}, body)` and
`defaultCase(body)`, recorded in the order written. Labels are integer literals
that fit the selector's type, none twice, at most one default; each dialect
prints them in that type (`4000000000u`, `(-2147483647 - 1)`), which GLSL
insists on. WGSL's semantics: the matching clause runs, the default when no
label matches - and nothing when there is no default, where WGSL requires one -
and no clause falls through: each is printed braced and ended by `break;`.
`case 1, default:` is just `defaultCase`. HLSL alone gives a switch with no
default an empty `default: { break; }`, because FXC compiles a switch whose
one clause has one label and no default as if that clause always ran.

When the clauses are only known at runtime - a kernel a host assembles from a
list of operations - gather them in a `SwitchCases` (a `Vector` of clauses
holding a `std::function<void()>`) and pass it in place of the clauses:

```cpp
auto cases = SwitchCases {};

for (auto op = 0u; op < opCount; ++op)
    cases.add(caseOf(op, [&, op] { value = apply(op, value.get()); }));

cases.add(caseOf(Vector<std::int64_t> {7, 9}, shared));
cases.add(defaultCase(identity));
switchOn(opcode, cases);
```

`caseOf` and `defaultCase` make the same clauses as before, and one converts
to a `SwitchCase` as it is added; `caseOf` also takes its labels as a
`Vector<std::int64_t>`. The list is recorded in its order, exactly as the same
clauses written out - the code is the same - and under the same rules.

A `breakLoop` or `continueLoop` inside a clause leaves or continues the
enclosing *loop*, as its name says. In WGSL `break` inside a switch ends the
switch, and in C-family dialects so does `break` - while HLSL refuses
`continue` inside a switch outright - so a switch whose clauses jump declares
`int jumpN = 0;` before it, a jump sets it and breaks the clause, and after the
switch `if (jumpN == 1) break;` / `if (jumpN == 2) continue;` takes the jump,
passing it on through an enclosing switch the same way. A switch with no loop
jump in it prints none of this. There is no `breakSwitch`: a clause ends at its
last statement, and an `ifThen` is how one stops early.

`loop(condition, body, continuing)` is WGSL's `loop` with a `continuing`
block: run after the body *and after every* `continueLoop`, before the
condition is tested again. Its last statement may be `breakLoopIf(condition)`,
WGSL's `break if`, and nothing else may follow it; a continuing block may not
`breakLoop`, `continueLoop` or `returnEarly` (asserts, as WGSL refuses them).
`forLoop(condition, update, body)` is the `for` loop - that loop with the update
as its continuing, the counter a `var` declared before it - so a `continueLoop`
in the body still runs the update. Because a C `continue` jumps to the top of a
`while`, the continuing is printed at the top, behind a flag:

```
bool firstPass0 = true;
while (true)
{
    if (!firstPass0)
    {
        v0 = (v0 + 1u);       // the continuing block
        if (v1 > gid)         // breakLoopIf
        {
            break;
        }
    }
    firstPass0 = false;
    if (!(v0 < 10u))
    {
        break;
    }
    ...                       // the body; continue; lands above
}
```

A loop with no continuing block prints the plain `while (condition)` it always
did. Inside a body, `ifThen(c, breakLoop)` is the same thing as a break-if.

`returnEarly()` leaves the function where it stands. In a kernel it is
`return;`, which ends the invocation beside the generated bounds guard - which
is still there, unless the kernel barriers. A thread returning ahead of a
`barrier()`, a group fold, a SIMD-group op or matrix the rest of its group
reaches is the divergence "Threadgroup memory" forbids: undefined on the GPU
(and the folds off Metal are barriers inside), nothing is checked. In a vertex
or fragment function the return carries the function's outputs, evaluated at
the return rather than at the end: the position and the varyings, or the colour
with its `setFragmentDepth`, `setSampleMask` and `discardBelow` test, exactly
the expressions those setters were given. An output that reads a `var` returns
the value the var holds there, which is how a chosen colour is returned:
assign it, then `returnEarly()`. Metal and HLSL build the `VertexOut` /
`FragmentOut` in a braced block of its own; GLSL assigns its outputs and
returns. The outputs may read only variables declared before the return in a
block around it (the emitter asserts). Locals the outputs share are named in
the return's own block.

`discard()` is the fragment stage's statement - `discard_fragment()` on Metal,
`discard` on HLSL and GLSL - as many times and wherever the fragment's
statements go, inside a `switchOn` or a loop included: the fragment writes no
colour and no depth. The vertex stage and a kernel have none (asserts; the CPU
executor refuses one by name). `discardBelow(value, threshold)` stays as it
was, one alpha test evaluated with the outputs, byte for byte the source it
printed before. WGSL's discard demotes the invocation to a helper, and so does
GLSL's on a Vulkan 1.3 device: glslang lowers `discard` to
`OpDemoteToHelperInvocation` when it targets SPIR-V 1.6, and the device enables
`shaderDemoteToHelperInvocation` for it. On the Vulkan 1.1 floor, which targets
SPIR-V 1.3 or 1.4, glslang lowers it to `OpKill` and no demote extension is
asked for, so a derivative taken after a divergent discard may differ there.
Storage writes, the other place demotion shows, do not exist in the fragment
stage here.

On the CPU executor (see "Running a kernel on the CPU") a switch evaluates its
selector once and runs each clause under the lanes whose selector its labels
name, the default under the lanes no label names; a return takes its lanes out
of every enclosing mask and every enclosing loop for good; a continuing block
runs under the lanes still in the loop, the continued ones included, and
`breakLoopIf` takes out those its condition holds for.

Unverified here: FXC on the new HLSL - `switch` with `discard` or `return` in a
clause, and `while (true)` loops with the continuing flag - checked against the
documentation only. FXC's gradient warnings (X3570, X4121) apply to an implicit
`sample` after a divergent `discard` or `return` as they do after any
divergent branch; they are warnings, not errors, unless a loop containing one
must be unrolled. `ControlFlowCodegen/`, `ControlFlow/` (CPU) and
`ControlFlowDevice/` (Metal, kernels cross-checked with the CPU) are the
suites.

### Stage built-ins

`fragmentCoordinate()` is the fragment's window position as a `Float4`, and the
same four numbers on every backend: x and y in pixels from the target's top
left with y down, at pixel centres (.5), z the depth the fragment tests with,
and w one over clip w. It is MSL's `[[position]]` and GLSL's `gl_FragCoord`
as they stand; HLSL's `SV_Position` hands over clip w itself, so the emitter
prints `float4(p.xyz, 1.0 / p.w)` there. The origin needs no correction: Vulkan
has only the top-left one, and eacp's flipped Vulkan viewport moves clip space,
not the framebuffer. Fragment stage only.

`vertexId()` and `instanceId()` are `UInt`s of the vertex stage — `[[vertex_id]]`
and `[[instance_id]]`, `SV_VertexID` and `SV_InstanceID`, `gl_VertexIndex` and
`gl_InstanceIndex` — declared only by a shader that reads them, and carried to
the fragment stage with `varying()`, which crosses a `UInt` flat. What the
draw's offsets add is the backends' own and differs: Metal and Vulkan include
`firstInstance` in the instance id (pinned on Metal: ids `1, 2` for two
instances from 1) and `firstVertex` / `baseVertex` in the vertex id, while
D3D12's system values start at 0 whatever the draw's start locations are, and
shader model 5 has no way to read those. Portable code that reads either id
draws from 0, or adds its own offset from a uniform.

The rest of the fragment stage's inputs are parameters of the entry point,
declared only by a shader that reads them:

| call | type | MSL | HLSL | GLSL |
| --- | --- | --- | --- | --- |
| `frontFacing()` | `Bool` | `[[front_facing]]` | `SV_IsFrontFace` | `gl_FrontFacing` |
| `sampleIndex()` | `UInt` | `[[sample_id]]` | `SV_SampleIndex` | `gl_SampleID` |
| `sampleMask()` | `UInt` | `[[sample_mask]]` | `SV_Coverage` | `gl_SampleMaskIn[0]` |

`frontFacing()` judges by the pipeline's `frontFace`, the winding culling uses,
so counter-clockwise in clip space is front by default on every backend.
Reading `sampleIndex()` runs the fragment stage once per sample rather than
once per pixel; Vulkan needs the device's `sampleRateShading` feature for it,
which eacp enables wherever the device has it and
`Device::supportsSampleRateShading()` reports, and `ShaderProgram::prepare`
refuses such a program where it is absent. `sampleMask()` is the coverage
of *this* primitive: along the edge two triangles share, each is handed only
the samples on its own side.

`setFragmentDepth(Float)` replaces the depth the rasterizer interpolated
(`[[depth(any)]]`, `SV_Depth`, `gl_FragDepth`) and `setSampleMask(UInt)` is
ANDed with the coverage (`[[sample_mask]]`, `SV_Coverage`, `gl_SampleMask[0]`):
a sample whose bit is clear keeps its colour and depth. Either one turns the
fragment's return into a `FragmentOut` struct on Metal and HLSL - `color` at
`[[color(0)]]` / `SV_Target` beside them, and the other colour targets' outputs
too when there are several - and is one more assignment beside `fragColor` on
GLSL. Neither needs anything of the pipeline: a depth output
means something only with a depth attachment (and costs the early depth test),
a mask only on a multisampled target, and without either the value is
ignored rather than refused.

A kernel's four:

| call | type | MSL | HLSL | GLSL |
| --- | --- | --- | --- | --- |
| `localIndex()` | `UInt` | `[[thread_index_in_threadgroup]]` | `SV_GroupIndex` | `gl_LocalInvocationIndex` |
| `groupCount()` | `UInt3` | `[[threadgroups_per_grid]]` | from the grid extent | `gl_NumWorkGroups` |
| `simdLaneIndex()` | `UInt` | `[[thread_index_in_simdgroup]]` | `SV_GroupIndex % 32` | `gl_LocalInvocationIndex % 32` |
| `simdGroupSize()` | `UInt` | `[[threads_per_simdgroup]]` | `32` | `32` |

`localIndex()` is WGSL's `local_invocation_index`, x fastest, at any rank.
`groupCount()` is `num_workgroups`, 1 on the axes the kernel's rank lacks.
Shader model 5 has no system value for it, so on D3D it is the extent the
dispatch supplied over the group, rounded up - exactly what every direct
dispatch encodes, but for `dispatchIndirect(program, ...)` it is the groups
the guard count covers, not the groups the arguments ran. Metal declares it at
gid's width (the kernel's inputs must agree), so a 1D or 2D kernel reports 1
on the axes it does not have even where an indirect dispatch's arguments named
more; Vulkan and the CPU executor report the arguments' three counts whole.
Exact on every backend would take a D3D command signature that feeds the
arguments in as root constants too, which nothing needs yet.

`simdLaneIndex()` and `simdGroupSize()` describe the SIMD group the `simd*`
folds and `simdGroupIndex()` already speak of. Metal reads the hardware's;
D3D (FXC, shader model 5, where `WaveGetLaneIndex` does not exist) and Vulkan
emulate the SIMD group through threadgroup memory as `simdGroupWidth`
consecutive flat indices, so they give the flat index modulo 32 and 32. The
two agree on every Apple GPU; on one whose SIMD groups are narrower, Metal
tells the truth about the hardware where the folds would not - the same caveat
`simdSum` carries. Neither needs the threadgroup to be whole SIMD groups.

Each built-in belongs to one stage, and the emitters assert it: a vertex stage
reading `frontFacing()`, a fragment stage reading `vertexId()` straight rather
than through `varying()`, or a kernel reading either. The CPU executor runs the
kernel four - `localIndex()` and the lane per lane, `groupCount()` from the
dispatch, an indirect one's arguments included - and refuses the render ones.

```cpp
struct Hit
{
    Float distance;
    Float3 albedo;
};
```

### f16

`Half` is WGSL's `f16` — `enable f16;` — with its vectors and every matrix
shape, gated on `Device::supportsShaderFloat16()`: a `ComputeProgram` or
`ShaderProgram` whose graph holds one is refused by `prepare()` on a device that
answers no, as a storage texture the device takes no store of is. The family
never mixes with `Float`: `half + float` is a compile error, as in WGSL, and
`toHalf` / `toFloat` cross (from and to `Int`, `UInt` and `Bool` too, rounding
to the nearest half on the way in, truncating towards zero on the way out to
an integer). A float literal beside a `Half` is an f16 literal, rounded to the
nearest half where it is recorded; `halfConstant(x)` is one on its own. The
built-ins are WGSL's f16 set — every float one but the derivatives,
`quantizeToF16` and the packs, which WGSL keeps f32, and eacp's own `erf`,
`erfc`, `saturatingTanh` and `log10`, which are written in float. `var`,
`privateArray`, constant arrays and `select` take them as they take a `Float`.

```cpp
void define() override
{
    auto i = threadId();
    auto x = weights.read4(i);                       // Half4, one load
    write(output, i, dot(x, x) * 0.5f + bias[i]);    // f16 maths, f16 store
}

Uniform<HalfInputBuffer> weights;
Uniform<HalfInputBuffer> bias;
Uniform<HalfOutputBuffer> output;
```

How each backend holds it:

- **Metal**: `half`, `half3`, `half2x3`; `0.5h`. Native.
- **GLSL**: `float16_t`, `f16vec3`, `f16mat2x3`; `0.5hf`, under
  `GL_EXT_shader_explicit_arithmetic_types_float16`, and an f16 buffer under
  `GL_EXT_shader_16bit_storage` — both named only by a shader that uses them, so
  every other source is byte-identical. Vulkan enables `shaderFloat16` and
  `storageBuffer16BitAccess` where the device has them (the core 1.2/1.1
  features, or `VK_KHR_shader_float16_int8` below the core floor).
- **HLSL**: FXC's SM5 has no 16-bit type — `half` is a synonym for `float` and
  `min16float` a precision hint with no defined rounding — so an f16 is held in
  `float` (`Half2x3` is a `float3x2`, the matrix convention above) and every
  arithmetic result of the family is wrapped in `eacpRoundHalf`, `f16tof32(
  eacpHalfBits(x))`, one overload per type that needs it (a matrix's named for
  its shape, `eacpRoundHalf2x4`, since FXC finds a `float4` argument as good a
  match for a `float2x2` overload as for a `float4` one). `eacpHalfBits` makes
  the f16 bits by integer arithmetic, round to nearest even with an overflow an
  infinity, because D3D's `f32tof16` rounds toward zero and clamps an overflow
  to 65504 (D3D11.3 functional spec 3.2.2); its three choices are bool-to-uint
  masks rather than `?:`, since DXC's HLSL 2021 refuses a ternary on a vector
  condition and FXC has no `select`. The values are WGSL's;
  the cost is a float's plus two conversions, so on D3D f16 saves memory, not
  time. `supportsShaderFloat16()` is always true there.

Every result is rounded to f16 where it is computed. For `+`, `-`, `*`, `/` and
`sqrt` computing in float and rounding is the correctly rounded half (a float
holds the exact result of two halves to more than twice a half's precision);
for the rest, and for a product or a dot product, the GPUs differ from each
other by an ulp or so as they do in f32. The CPU executor computes in float
and rounds at every node, as HLSL does.

`HalfInputBuffer` / `HalfOutputBuffer` are WGSL's `array<f16>`: two-byte
elements read as `Half` (`read2/3/4` in records, as the float buffers do) and
written by `write(output, i, value)` with a `Half` or a `Half2/3/4` record.
Metal and GLSL declare the 16-bit array itself; HLSL declares its words
(`StructuredBuffer<uint>`), reads element `i` as half `i % 2` of word `i / 2`
through `f16tof32`, and writes one as `InterlockedAnd` then `InterlockedOr` on
the word, so the thread writing the other half of the same word loses nothing.
A binding's offset and size are therefore whole words on D3D. Bound on the CPU
from `std::uint16_t` spans of IEEE binary16 bits.

What `Half` does not do: cross the uniform block (`ShaderBuilder::uniform` and
`Uniform<Half>` static_assert — the block packs at four bytes a component and
std140 would need `uniformAndStorageBuffer16BitAccess`), cross a varying or be
a vertex attribute (a 16-bit stage input needs `storageInputOutput16`, which
most Vulkan devices lack), or live in threadgroup memory (`shared<Half>`
static_asserts). Send a `Float` and convert. Group reductions and the SIMD
matrix stay f32.

### Structs

A C++ struct of value handles - scalars, vectors and matrices of every family,
`Bool` included, and other such structs - is a WGSL struct once its members
are listed with `EACP_SHADER_STRUCT` (`Codegen/ShaderStruct.h`). It stays the
aggregate it was, built with braces; what the macro adds is the shader's view
of it, emitted as a named type the first time a shader needs one and declared
once, a nested struct ahead of the one holding it:

```cpp
struct Particle
{
    Float3 position;
    Float mass;
    Float2 velocity;
    UInt flags;

    EACP_SHADER_STRUCT(Particle, position, mass, velocity, flags)
};

void define() override
{
    auto i = threadId();
    auto p = input[i];                               // each field read where used
    write(output, i, Particle {p.position + float3(p.velocity, 0.f),
                              p.mass, p.velocity, p.flags | 1u});
    write(output, i, &Particle::mass, output[i].mass + 1.f);

    auto held = var(p);                              // Particle v0 = ...
    held.set(&Particle::flags, p.flags & 3u);        // v0.flags = ...;
    auto list = privateArray<Particle, 4>();         // zeroed; list[j], set(j, ...)
}

Uniform<StructInputBuffer<Particle>> input;          // readable in every stage
Uniform<StructOutputBuffer<Particle>> output;        // a kernel's
```

A read of an element is a read of each field, so only the fields used are
loaded; a whole write takes every field's value before any lands; a member
write takes a top-level member, a nested struct one whole. A read of an
output is what the thread stored there by the statement that reads it, as
`OutputBuffer`'s is. `structZero<T>()` is WGSL's zero value. Struct varyings
and uniforms are not offered - pass the members.

In a buffer a struct has WGSL's storage layout, spelled out at compile time by
`StructLayout<T>` (`offsetOf<&T::member>()`, `size`, `alignment`, `stride`):
each member at the next offset its alignment allows, a three-vector aligned
to 16 bytes (8 for f16) and 12 (6) long, a matrix its columns at the column
vector's alignment, the struct aligned to its widest member and sized to a
multiple of that - `Particle` is 32 bytes, `mass` at 12, `velocity` at 16.
`StructBufferData<T>` is the host's side: `set<&T::member>(i, value)` and
`get`, a nested member by both pointers. A struct holding a `Bool` has no
layout and is a value only. How each dialect meets the layout:

- **GLSL**: the struct as it is, in an `std430` block, whose rules are WGSL's.
- **MSL**: laid out by hand - a three-vector is its `packed_` type, so a
  scalar after it sits at 12, and a `uchar eacpPadN[k]` fills every gap and
  the tail - so `device const T*` strides at the layout's size. A packed field
  is read back through its vector type; a whole write stores the padding as
  zeroes.
- **HLSL**: the struct is a plain value type and the buffer is a
  `[RW]ByteAddressBuffer` loaded and stored at the computed offsets - `Load3`
  then `asfloat`, a matrix column by column, an f16 out of its word - and
  stored one `Store` per word, an f16 as `InterlockedAnd` then `InterlockedOr`
  on its word, as `HalfOutputBuffer` does. Not `Store2`/`Store3`: FXC drops
  some of the words of a wider store when a later store in the thread lands
  on one of them. D3D's `StructuredBuffer<T>` was the alternative and
  cannot hold the layout: it packs a three-vector to 12 bytes but aligns
  nothing past 4, so a vector after a scalar moves, a matrix's columns pack
  together, and shader model 5 has no 16-bit member at all.

MSL and HLSL build a struct value through `eacpMake<Name>(members)`, one per
struct, neither having a constructor for one; GLSL has its own. The CPU
executor reads and writes the same offsets from the same layout, binding a
struct buffer from its bytes or from host records of the stride's size.

### Interpolation

`varying(value, interpolation)` is WGSL's `@interpolate(type, sampling)`;
`varying(value)` is what WGSL gives a varying unasked, perspective-correct at
the pixel centre, or flat for an `Int` or `UInt`:

```cpp
auto uv = varying(position, Interpolation::linear());
auto normal = varying(n, Interpolation::perspective(InterpolationSampling::Centroid));
auto material = varying(id, Interpolation::flat());
auto tint = varying(colour, Interpolation::flat(InterpolationSampling::Either));
```

| `Interpolation` | MSL | HLSL | GLSL |
| --- | --- | --- | --- |
| `perspective()` | nothing | nothing | nothing |
| `perspective(Centroid)` | `[[centroid_perspective]]` | `centroid` | `centroid` |
| `perspective(Sample)` | `[[sample_perspective]]` | `sample` | `sample` |
| `linear()` | `[[center_no_perspective]]` | `noperspective` | `noperspective` |
| `linear(Centroid)` | `[[centroid_no_perspective]]` | `noperspective centroid` | `noperspective centroid` |
| `linear(Sample)` | `[[sample_no_perspective]]` | `noperspective sample` | `noperspective sample` |
| `flat()`, `flat(Either)` | `[[flat]]` | `nointerpolation` | `flat` |

Asking for `perspective()` prints exactly what leaving it unasked does, since
it is every dialect's default. GLSL puts the qualifier on both sides of the
interface; Metal and HLSL on the one `VertexOut` both stages share. The pairs
WGSL refuses - a flat varying at `Center`, `Centroid` or `Sample`, the other two
at `First` or `Either`, an integer varying that is not flat - are asserted
(`isValidInterpolation`). An attribute the fragment reads directly, which the
emitter carries across as a varying of its own, takes the default for its
type. `Bool` and every f16 type stay refused as varyings (below, and "f16").

A flat varying takes its value from the primitive's first vertex on every
backend - Vulkan's default provoking vertex (eacp never enables
`VK_EXT_provoking_vertex`), D3D's leading vertex, and Metal's: vertex `3i` of
a triangle list's triangle `i`, vertex `i` of a strip's, odd triangles
included though they are wound the other way round. That is WGSL's
`first`, and `Either`, which lets an implementation take either end, is printed
as `First` and so is first as well. `Tests/GPU/InterpolationDeviceTests.cpp`
draws a list and a strip and checks it on Metal and Vulkan; the D3D rule is by
documentation.

`Centroid` moves the point a pixel the primitive only partly covers is
evaluated at to inside the primitive, so a varying never extrapolates past its
vertices' values at an edge under multisampling; on a pixel covered whole it is
the centre. `Sample` evaluates the varying at each covered sample and runs the
fragment stage once per sample, as reading `sampleIndex()` does; Vulkan needs
the device's `sampleRateShading` feature for that, so
`Device::supportsSampleRateShading()` answers (always yes on Metal and D3D12),
and `ShaderProgram::prepare` refuses a program that reads `sampleIndex()` or
has a `Sample` varying where it answers no (`fitsSampleRateShading`), logging
why. Without multisampling, `Centroid` and `Sample` are the centre.

### Overrides

`overrideConstant<T>(name, default)` is WGSL's `override`: a `Bool`, `Int`,
`UInt`, `Float` or `Half` constant the pipeline supplies, so one compiled
library serves every value without the C++ constructor-argument rebuild:

```cpp
void define() override
{
    auto gain = overrideConstant<Float>("gain", 1.f);   // a default
    auto taps = overrideConstant<UInt>("taps");          // none: always given
    ...
}

kernel.prepare(OverrideValues {}.set("taps", 4u));          // gain stays 1
kernel.specialize(OverrideValues {}.set("taps", 8u).set("gain", 0.5f));
shader.prepare(descriptor, OverrideValues {}.set("tint", 0.25f));
```

The handle is read anywhere a value is, in every stage and kernel; a name
declared again is the same constant (and asserts if its type or default
differ), and its id - what each backend keys it by - is the order of
declaration. `OverrideValues` (`Codegen/OverrideValues.h`) is keyed by name and
checked against each declaration by `resolveOverrides`: a `float` sets a
`Float` or a `Half` (rounded to the nearest half; finite, and inside f16's
range), an `int` an `Int`, an `unsigned` a `UInt`, a `bool` a `Bool`, and an
`int` or `unsigned` either integer type where the value is the same in both. An
unknown name, a value of another type and an override with no default given
none are refused, naming it: `prepare`/`specialize` log and leave a pipeline
that is not valid, the CPU plan is invalid with the reason.

| | MSL | GLSL | HLSL |
| --- | --- | --- | --- |
| declared | `constant T eacpOverrideN [[function_constant(N)]]` and `override_name = is_function_constant_defined(...) ? ... : default` | `layout(constant_id = N) const T override_name = default;` | `#ifndef EACP_OVERRIDE_N` / `#define EACP_OVERRIDE_N default` / `static const T override_name = EACP_OVERRIDE_N;` |
| specialised by | `MTLFunctionConstantValues` on `newFunctionWithName:constantValues:` | `VkSpecializationInfo` on every stage's create info | compiling the source again with the macros defined |

A `Half` is `half` on Metal, `float16_t` (with the f16 extension) on Vulkan -
a 2-byte specialization constant - and the rounded value in a `float` on HLSL;
a `Bool` is a `VkBool32`. With no default, GLSL and HLSL still need one in the
text, so they hold the type's zero, which no pipeline reaches.

**Which values a pipeline is given.** Only the ones that differ from their
defaults (`ResolvedOverrides::specialized`, a `PipelineConstants` in id order),
so the empty set is the library as compiled and a default given is the same
set as one left out. That set is the key: `ComputeProgram` and `ShaderProgram`
keep one pipeline per set since their last `prepare()`, `specialize(values)`
makes the one for `values` current - the existing one, or one built now on the
same library - and `prepare()` forgets them all, which is what a restored
device needs, taking the library from the device's cache (compiled again only
after the device was rebuilt; see "Compiling shaders ahead of time on a
worker"). Below the EDSL a hand-written source
marks itself `ShaderSource::withPipelineConstants()` and its pipelines take
`RenderPipelineDescriptor::constants` or the `ComputePipeline` constructor's
`PipelineConstants`, keyed by id.

**D3D12.** FXC has no specialisation, so a set of values is a compile: the
library keeps its source and, on the first pipeline asking for a set, compiles
it once more with that set's `EACP_OVERRIDE_<id>` macros (`D3D_SHADER_MACRO`,
or `-D` under DXC) and keeps the variant for its life
(`ShaderLibrary::nativeLibrary(constants)`). The cost is a full FXC compile of
every stage per distinct set the first time it is asked for, on the thread that
builds the pipeline, and the bytecode of each variant held beside the library;
nothing per draw or dispatch. A hidden constant buffer would have cost nothing
to build, but a root-signature slot, a bind per draw and a value the compiler
cannot fold. A precompiled DXBC or DXIL covers the defaults - the empty set -
and each set a shader set lists with `visitWithOverrides` ("Compiling shaders
at build time"), which the library loads instead of compiling; any other set
compiles at run time. `isPrecompiled(values)` on a `ShaderProgram` or
`ComputeProgram` (`ShaderLibrary::isPrecompiled(constants)` below them) says
which happened for one set.

**Not offered.** WGSL also lets an override size a workgroup or a private
array. Both are C++ constants of the graph here - the `ThreadGroupShape` a
kernel is constructed with and `privateArray<T, N>()`'s `N` - fixed before any
pipeline exists, so a different size is still a different kernel. WGSL's
numeric `@id` is not offered either: the name is the key.

The CPU executor takes the same values as `PlanOptions::overrides` and resolves
them once into constants of the plan, so a dispatch reads one as it reads a
literal and allocates nothing. `OverrideCodegen/` pins the spellings and the
resolution, `Override/` in `CpuComputeTests` the executor, and
`OverrideDevice/` runs a kernel and a render program with two value sets each,
cross-checked against the CPU, the per-set pipelines, the refusals, an f16
override and a precompiled library specialised at load.

### Functions

A C++ helper called from `define()` is inlined: each call records its body
again, so one used N times is emitted N times. `function<Signature>(name, body)`
is WGSL's `fn` (`Codegen/ShaderFunction.h`): the body is recorded once, with a
handle per parameter, and the function is defined once per source and called
by name.

```cpp
auto shade = function<Float(Float, Float2)>(
    "shade",
    [&](Float k, Float2 uv)
    {
        auto total = var(k);
        auto early = [&] { returnEarly(total.get() * 2.f); };
        ifThen(uv.x() > 0.5f, early);
        return total.get() + uv.y();
    });

auto a = shade(x, uv);
auto b = shade(a, uv * 2.f);
```

Parameters and results are scalars, vectors and matrices of every family, f16
included, and shader structs, all by value; `void` returns nothing. A parameter
is read, never assigned. `returnEarly(value)` returns from anywhere in the body
- an `ifThen`, a loop, a switch clause - and `returnEarly()` leaves a void
function. A function calls functions declared before it, so none recurses, and
none is declared inside another's body.

**What a body reaches.** Its parameters, its own `var()`s and private arrays,
and what has module scope: literals, overrides, uniforms, buffers, textures,
samplers, and a kernel's shared arrays and module variables (below). Nothing a
stage is handed - a built-in, a vertex input or varying, a thread index, a
constant array - and no `var()` of the caller: those are arguments, as WGSL
makes them (its built-ins are entry-point parameters too). It may store to
buffers and textures, run buffer atomics and discard; in a kernel it may also
store to shared arrays, run their atomics, `barrier()`, `storageBarrier()` and
`workgroupUniformLoad`, and assign module variables. Group folds and SIMD-group matrices stay in `define()`.
`endFunction` asserts all of it. WGSL checks a function against the stage that
calls it, and so does the emitter, through every function a stage reaches: the
vertex stage calls none that stores, runs an atomic, discards, touches shared
memory or a module variable (`addFunctionCall` asserts) or takes derivatives
(`vertexUsesImplicitDerivatives` now looks inside them), and a kernel none that
discards or takes derivatives. A function that barriers is under `barrier()`'s
rule: every thread of the group calls it, or none does.

**Module variables.** WGSL's `var<private>`: a kernel's state that every
function it calls reads and assigns without passing it along, as an emulator's
registers are to the helpers decoding each instruction. `moduleVar(init)` is a
`var()`, `moduleArray<T, N>()` and `moduleArray(a, b, c)` are private arrays,
and `moduleVar(structValue)` is a struct variable, each made at the top of
`define()` - outside every function, block and loop - and initialised there for
each invocation. A `ShaderProgram` has none.

```cpp
auto steps = moduleVar(0u);
auto registers = moduleArray<UInt, 8>();
auto tile = shared<Float>(64);

auto step = function<void(UInt)>(
    "step",
    [&](UInt lane)
    {
        registers.set(lane % 8u, registers[lane % 8u] + 1u);
        write(tile, lane, toFloat(steps.get()));
        steps += 1u;
    });

step(localId());
barrier();
```

| | MSL | HLSL | GLSL | WGSL |
| --- | --- | --- | --- | --- |
| module variable | `T vN = init;` in the kernel, passed as `thread T& vN` (`thread T* vN` for an array) | `static T vN;` global, set in the kernel | `T vN;` global, set in the kernel | `var<private> vN: T;`, set in the kernel |
| shared array | passed as `threadgroup T* sN` | the `groupshared` global | the `shared` global | the `var<workgroup>` global |

**Expression or statement.** A function returning a scalar, vector or matrix
that neither touches storage a kernel may write nor discards, and touches no
shared memory or module variable, is called as an expression - a
`FunctionCall` node, printed where it is read, named as a local when read
twice, and pure where the function and its arguments are, so it may be called
in the position or a varying of the vertex stage without `vertexStage()`, and
a loop condition calling it calls it every pass. Every other call - void, a
struct result, a store, an atomic, a read of an output buffer, a shared array
or a module variable, a barrier, a discard - is a `Call` statement made where it
is written, its result declared as a variable (`T vN = fn_name(...)`); in a
render program it belongs to the stage open there, so a vertex one is made
inside `vertexStage()`. A local the emitter named before such a call is given
up after it when the call writes what the local read: the module variables it
reaches, or any shared array when it touches shared memory.

| | MSL | HLSL | GLSL |
| --- | --- | --- | --- |
| defined | `fn_<name>(T vN, ...)` before the entry points, then the uniforms, textures, samplers, buffers, shared arrays and module variables its body reaches, its callees' included, as parameters under the entry point's names | `fn_<name>(T vN, ...)` before the entry points; resources are globals | the same, inside each stage's `#ifdef` that calls it |
| where | once per source, both render stages sharing one | once per source | once per stage source calling it |

Callees are defined ahead of their callers, and a source no stage of which calls
a function is the source it was, byte for byte. f16 is `half` / `float16_t` /
`float` with `eacpRoundHalf` on HLSL, as everywhere. None of the HLSL has been
compiled yet; the MSL and GLSL run on Metal and lavapipe.

**The CPU executor** runs no call: `ShaderGraph::withFunctionsInlined()` copies
each called body to where it is called - a `Call` step whose body declares the
parameters from the arguments and assigns the result before each return - and
the step runs that body in a mask frame with no parent, so a return ends its
lanes for the body alone. A call read as a value is inlined in front of each
statement reading it, into a variable of its own (two calls in one expression
keep two values); a loop whose condition calls one tests it at the top of its
body; a call inside a constant array's element is refused by name. Parameters
are variables, so a body's values are re-evaluated per call and a ramp through
one is not detected. All of it happens once, at plan time; a dispatch allocates
nothing. `FunctionCodegen/` pins the spellings, `Function/` in
`CpuComputeTests` the executor, and `FunctionDevice/` cross-checks kernels
against it and draws a render program calling one function from both stages.

### Reflection

`program.reflection()` (a `ShaderProgram` or `ComputeKernel`/`ComputeProgram`),
`GeneratedShader::reflection` or `reflectShader(graph)` is what an EDSL shader
binds and passes, read from the graph its source was emitted from
(`Codegen/ShaderReflection.h`):

```cpp
const auto& reflection = kernel.reflection();

for (const auto& binding: reflection.bindings)
    LOG(bindingKindName(binding.kind), " ", binding.name, " at ", binding.slot);

auto* albedo = reflection.findBinding("albedo");   // by member name
auto* block = reflection.findBinding(BindingKind::UniformBlock, 0);
```

- **Bindings**, the uniform block first, then the storage buffers in slot
  order, then the texture slots: `BindingKind::UniformBlock`, `StorageBuffer`
  (with its `BufferAccess` - Read, Write or Atomic - and element type: Float,
  UInt, Int, Half or Struct, the struct's index in `structs`), `Texture` (its
  `TextureKind` and baked `TextureSampling`), `StorageTexture` (kind, format and
  access; a `WritableTexture2D` is a Write one of RGBA32Float), `Sampler` and
  `ComparisonSampler`. Each has the `slot` a pass binds it at, the name of the
  `EACP_SHADER` member that declared it (empty for a `ShaderBuilder`'s own), and
  `stages`: the render stages whose code reaches it, or the compute stage for
  every binding of a kernel, whose entry point declares them all.
- **The uniform block's members**, at the offsets the upload walk writes and
  the bytes each spans there, and `uniformBlockSize`; a kernel's block ends in
  its grid extent (`count`, or `width`/`height`/`depth`), marked `gridExtent`.
- **Vertex inputs** (location, type, step rate, buffer) and **varyings** in
  location order with their `Interpolation` - a vertex input the fragment stage
  reads directly is carried as one, `attribute` naming it.
- **Overrides** (id, name, type, default as a `PipelineConstant`), **functions**
  (parameters, result, the stages that call them - empty for one no stage calls,
  which is not emitted - and whether a call is a statement, stores or discards),
  **structs** (members at their WGSL storage offsets, size, alignment, whether
  host-shareable), a kernel's **workgroup** (rank, `ThreadGroupShape`,
  threadgroup memory), and whether the device is asked for f16 or sample-rate
  shading.

One source of truth: the emitter answers the same questions from the same
graph, and `GeneratedShader::vertexReadsUniforms()`, `fragmentReadsUniforms()`
and `vertexReadsTexture(slot)` - what a draw binds by - read the reflection.
Names live on the graph (`ShaderGraph::nameUniform`/`nameStorageBuffer`/
`nameTexture`, set by the member walk) and nothing emitted reads them.

A hand-written `ShaderSource` has no reflection. It used to carry a
`bindings` list of `ResourceBinding`s for an EDSL to fill, which nothing filled
and no backend read; it is gone, since the graph says more than that list
could and a list beside the source would be a second account to keep in step.
Reflecting a native source would mean a SPIR-V, DXIL and Metal reflection
library each; the Vulkan backend reads the descriptor types of the SPIR-V it is
handed for its own layouts and keeps that to itself. `Reflection/` in
`GPUCodegenTests` covers every kind across a kernel, a render program,
functions, overrides, structs and f16; `Reflection/aShaderProgramNamesItsMembers`
in `GPUTests` a program's member names.

### What it deliberately refuses

`ShaderBuilder::uniform<T>()` static_asserts rather than leaving this to a
comment, because it is a case where the backends disagree about the packing
*inside* a value and no padding between fields can bridge it:

- `Bool` and the boolean vectors — MSL packs a `bool` into a byte, an HLSL
  cbuffer gives it four

Send a `Float` and compare it. `Int` and the integer vectors *are* uniforms —
every language gives a signed integer four bytes and packs it where it packs a
float. So is every matrix shape: `Uniform<Float2x3>` takes its six floats
column after column (`CpuValueOf` is an `Array<float, 6>`), and the upload walk
lays each column at a 16-byte stride, 16-aligned — what std140 does, what an
HLSL cbuffer does (column-major, a register per column), and what MSL does for
columns of three or four. MSL packs a two-row matrix's columns at 8 bytes, so
there the block declares a `Float2x2`, `Float3x2` or `Float4x2` as `float4`
columns and the read rebuilds it from their `.xy`. HLSL's last register holds
only the matrix's rows, so a scalar after one gets pad floats up to where the
other two put it. The CPU executor reads the members' tight floats directly.

`ShaderBuilder::varying<T>()` refuses one type for a different reason: a `Bool`
varying. GLSL allows no boolean stage input or output, and no `flat` qualifier
changes that, so there is no source the emitter could print that would compile.
Carry an `Int` across and test it, or carry the comparison's operands and
compare in the fragment stage. An `Int` or `UInt` varying, signed or unsigned
vectors included, crosses uninterpolated — the emitter writes `flat`,
`nointerpolation` or `[[flat]]` for it on its own, since every dialect requires
that of an integer, and asking for anything but `Interpolation::flat()` on one
asserts (see "Interpolation").

## Compile messages

`ShaderLibrary::compilationInfo()` is WebGPU's `GPUCompilationInfo`
(`Shader/CompilationInfo.h`): one `CompilationMessage` per diagnostic, with its
type (`Error`, `Warning`, `Info`), its text, the 1-based line and column in the
source the compiler was given (0 where it named none), FXC's marked `length`,
and the `stage` whose compile said it where a backend compiles the stages apart.

```cpp
auto library = device.makeShaderLibrary(source);

if (!library.isValid())
    for (const auto& message: library.compilationInfo().messages)
        LOG(message.describe());   // "error 7:16 (compute): use of undeclared ..."
```

An invalid library always holds an error: the compiler's, or one the library
says of itself - no device, an empty source (a build that declined, which said
why already), a module the driver refused. A valid one may hold warnings; a
library loaded precompiled holds nothing. The compiler's text is still logged
as before. `compilationInfo(constants)` is the compile behind one value set: on
D3D, where a set is a compile of its own (see "Overrides"), that variant's
messages, compiling it if no pipeline has yet; everywhere else the library's.

| backend | compiler output | parsed by | stage |
| --- | --- | --- | --- |
| Metal | the `NSError` of `newLibraryWithSource:`, clang's `program_source:7:16: error: text` | `parseMetalLog` | none: one library for both stages |
| Vulkan | glslang's info log, `ERROR: 0:7:49: 'name' : text` (`eacp-spirv` asks for the column) | `parseGlslangLog` | each stage compiled |
| D3D12, FXC | the error blob, `file(7,21-35): error X3004: text`; the code stays in the text | `parseFxcLog` | each stage compiled |
| D3D12, DXC | `DXC_OUT_ERRORS`, clang's format | `parseDxcLog` | each stage compiled |

The parsers are portable and tested on every lane against captured output
(`CompilationInfo/` in `GPUCodegenTests`); each drops what is printed between
diagnostics - source excerpts, carets, glslang's error count - and a log none
of whose lines parses is one message of the whole text, an error beside a
failure and a warning beside a success. `CompilationInfoDevice/` in `GPUTests`
breaks a kernel and a fragment stage on purpose on the current backend, from
the four twins under `Tests/GPU/Shaders/CompilationInfo/`, the files every
hand-written test shader lives in (`Docs/Build.md`, "The pieces that build everywhere"); the line
numbers checked are those files' own.
**Metal drops the warnings of a library it builds** (checked on macOS 27: a
`#warning` comes back only beside an error), so there a clean-but-warned
source reports nothing; the build-time compiler (below) sees them.

Every library made also reaches one process-wide handler, the place an app
decides what a warning or an error means to it:

```cpp
eacp::GPU::setShaderCompilationHandler([](const eacp::GPU::ShaderCompilation& compiled)
{
    if (compiled.info.hasErrors() || compiled.info.hasWarnings())
        reportShaderProblem(compiled.shaderName, compiled.info);
});
```

`ShaderCompilation` (`Shader/ShaderCompilation.h`) holds the shader's name -
the C++ class of an EDSL shader, `shader <key>` for a hand-written source -
its `CompilationInfo`, the compiler that ran (`Metal`, `FXC`, `DXC`,
`glslang` or, on the web, `Tint`, empty where none did) and whether it was loaded precompiled. The
handler is called for every library, clean ones included, on the thread that
made it: the caller of `prepare()`, or a `ShaderWarmUp`'s worker for the shaders
it warms; the build-time compiler calls it once per blob. The default,
`printShaderCompilationDiagnostics`, writes each warning and error to stderr,
one line per message (`Sky::Shader (FXC): warning 9:16 (fragment): X3206:
...`), and carries on; setting an empty handler puts it back.

**Warnings are logged by default, and thrown where the process asks.**
`setShaderWarningsAsErrors(true)`, or `EACP_SHADER_WARNINGS_AS_ERRORS=1` (or
`true`) in the environment, which gives the first value and is read once,
makes a library that compiled with a warning throw `ShaderCompilationError`
(a `std::runtime_error` whose `what()` names the shader, the compiler and each
message, and whose `compilation()` is what the handler saw) from where it was
made: `Device::makeShaderLibrary`, `ShaderProgram::prepare` or
`ComputeProgram::prepare`, after the handler has run. A `ShaderWarmUp` records
it as a failure on its worker instead. The throw is the last thing the
library's constructor does, once the compiler has returned and with no lock
held, so it never crosses an Objective-C block, a COM callback or a
`ShaderLibraryCache` lock, which abandons the entry and rethrows; a D3D12
pipeline-constant variant, compiled from inside pipeline creation, is handed
to the handler and never throws. A compile that failed does not throw either:
its library is invalid and holds the errors, as ever. eacp's own test binaries
link `eacp_shader_warnings_as_errors` (`GPU/Test`), which turns it on before
`main()`, so a warning fails the case that compiled it under `ctest` and by
hand alike, and a case that warns on purpose holds a
`TestSupport::ExpectedShaderDiagnostics`, which turns it off and records what
the handler is given. CI sets the variable for every step, the shader tool's
included, so eacp's generated text stays at zero warnings on every compiler.

## Compiling shaders at build time

Every shader is recorded and emitted at run time, and by default compiled there
too. The text the emitter produces depends only on the graph, so the compile can
move to the build: `eacp-shader-compiler` (`ShaderCompiler/ShaderCompiler.h`,
device-free and built wherever `eacp-gpu-codegen` is) emits each graph an app
lists, compiles it for every target it will meet, and writes one blob per
target for ResEmbed to embed under the category `EacpShaders`, with one
declaration per shader class, `<keyFor(class name)>.shader` holding the name
(`Precompiled::declarationName`), which says the class was meant to come
precompiled ("Precompiled shaders" below).

An app lists its shaders in its shader translation units with
`EACP_SHADER_SET()` (`Codegen/ShaderSets.h`), as many as it likes, unnamed:

```cpp
EACP_SHADER_SET()
{
    visit<RotatingShader>();
    visit<GainKernel, BlurKernel, SumKernel>();
    visit<SpriteShader>(TextureSampling::nearest); // a variant built with arguments
    visitWithOverrides<LitShader>({OverrideValues {}.set("shadows", true)});
    UI::LayerRenderer::forEachShaderGraph(visitor()); // a module's own shaders
}
```

The braces are the body of `define() const` on a `ShaderSetDefinition` the
macro declares in an anonymous namespace, named from `__COUNTER__`, and one
instance of it registers itself with `ShaderSets::registerSet` before `main()`.
`visit<Shaders...>()` builds each type with no arguments (a `static_assert`
says so when one cannot be, pointing at the next form), `visit<Shader>(args...)`
builds one type in place from its constructor's arguments, so a set never
names `graph()`, and for a module hook `visit(graph)` takes a `ShaderGraph` and
`visitor()` is the `ShaderGraphVisitor` itself for a function that takes one.
`visitWithOverrides<Shader>(sets)` (or `visitWithOverrides(graph, sets)` for a
shader built with arguments) visits a shader at its defaults and again with
each `OverrideValues` in `sets`: the override sets the app draws it with
("Overrides"). Metal and Vulkan ignore the sets, whose one blob specialises at
load; D3D12, which has no specialisation, compiles one set of blobs per set of
values. `run(ShaderGraphVisitor)` shows each shader once, as before, and
`runWithOverrides(ShaderVariantVisitor)` each one with every set it was listed
with, empty values first. The registry lives in
`eacp-gpu-codegen`, so a shader TU compiled into the app by mistake still
links. The build makes a host executable from `CMake/ShaderHostMain.cpp.in`,
whose `main` is `ShaderCompiler::runMain(argc, argv)` over every registered set
— and a run that finds none fails, naming the macro and `SOURCES`. A shader
that does not compile fails the run too and with it the build, naming the
shader, the target and each message. One that compiles with a warning prints
it and is kept, unless `EACP_SHADER_WARNINGS_AS_ERRORS` is set in the build's
environment (or the tool is passed `--warnings-as-errors`), which fails it the
same way.
`eacp_add_precompiled_shaders` (`CMake/PrecompiledShaders.cmake`) generates,
builds and runs it, and embeds what it writes:

```cmake
eacp_add_precompiled_shaders(MyApp
        SOURCES Shaders.cpp            # the shader TUs; no main()
        [LINK <targets>...]            # what they link beyond eacp-gpu
        [BACKENDS <metal|dxbc|dxil|spirv>...] # default: the platform's own
        [METAL_SDKS <sdk>...]          # default macosx
        [METAL_MIN_OS <ver|sdk=ver>...] # default macosx=CMAKE_OSX_DEPLOYMENT_TARGET
        [CPU_KERNELS])                 # also C++ for the CPU backend, see below
```

It builds `MyApp-shaders`, a plain console executable of the generated main and
`SOURCES` linking `eacp-shader-compiler`, `eacp-gpu` and `LINK`, excluded from
`all` and built because a custom command depends on it. That command runs it
into `<binary dir>/MyApp-PrecompiledShaders` with its manifest beside the
blobs, and `res_embed_add(MyApp MANIFEST ... NAMESPACE EacpShaders_MyApp
CATEGORY EacpShaders)` embeds what the manifest lists. The namespace is the
target's name made an identifier (`-` and the like become `_`), and the runtime
reads the category, not the namespace: a static library calling
`eacp_add_precompiled_shaders` on itself and the app linking it calling it
again put two sets in one executable, and both load. Under one shared namespace
they would define one getter and one set of data symbols twice, a duplicate
symbol in a unity build and, without one, the app's set registered in place of
the library's. Two targets whose names make the same identifier are refused at
configure time. The tool's binary depends on the
shader sources, so editing one rebuilds the tool, reruns it — compiling only
the graphs whose text changed, and deleting the blobs of the text that is gone
so the directory always mirrors the manifest — and re-embeds; a build with
nothing changed runs none of it. A shader type is typically moved into a header both the app
and `Shaders.cpp` include, so the set constructs exactly the programs the app
draws with; one whose constructor takes arguments is visited once per variant
the app uses, `visit<Shader>(args...)` for each. `Apps/GPU/RotatingTriangle` and `Apps/GPU/Compute` are the
examples, each logging at startup whether its shaders came precompiled and how
many blobs it embeds; both are in the gallery, which embeds their blobs as one
set, and whose other demos compile their shaders at run time as before.

The backends are decided at configure time, and by default an app gets only
the one its platform reads: `metal` on Apple, `dxbc` and `dxil` on Windows,
`spirv` on Linux and Android. `BACKENDS` names others for one app, and the cache variable
`EACP_PRECOMPILE_SHADER_BACKENDS` (empty by default) overrides every call's
`BACKENDS` at once — `-DEACP_PRECOMPILE_SHADER_BACKENDS=spirv` is how a Mac
built with `EACP_BUILD_SPIRV=ON` exercises the SPIR-V path, the blobs it
embeds then being ones Metal never reads, so every library logs the metallib
it did not find. A requested backend the host cannot compile is dropped with a
`STATUS` line saying why: Metal needs Xcode's Metal Toolchain component
(`xcrun -sdk macosx metal --version` is probed once per build directory into
the cached `EACP_METAL_TOOLCHAIN_FOUND`; install it with `xcodebuild
-downloadComponent MetalToolchain` and reconfigure with
`-UEACP_METAL_TOOLCHAIN_FOUND`), DXBC and DXIL a Windows host and SPIR-V
`eacp-spirv`, so a Mac or Linux build host produces neither D3D12 format.
With nothing left — a Mac without the toolchain, say — no tool is made and the
app compiles at run time, as it does under `-DEACP_PRECOMPILE_SHADERS=OFF`. A
cross-compile (iOS, Android) skips it too for now: the tool would have to be
built for the host, not the target.

D3D12 gets two formats. DXBC, FXC's Shader Model 5.0 bytecode, loads on every
D3D12 device, Shader Model 5.1 ones such as the Parallels ARM VM included;
DXIL, DXC's Shader Model 6.0, loads only on a device that reports 6.0 and is
what such a device would compile at run time under `Dxc::setOptions`. A device
with 6.0 loads DXIL unless the app prefers DXBC ("Precompiled shaders"). Both are
embedded, because `EACP_PRECOMPILE_DXIL` (default `ON`) adds `dxil` wherever
`dxbc` is compiled; `-DEACP_PRECOMPILE_DXIL=OFF` embeds DXBC alone, and
`-DEACP_PRECOMPILE_SHADER_BACKENDS=dxil` DXIL alone. The build loads DXC and
the app does not: an app that ships both formats never needs `dxcompiler.dll`
on the user's machine, nor the download `Dxc::enableFromOnlineResource` makes.
The build's DXC is `EACP_DXC_DIRECTORY` when set, the folder holding
`dxcompiler.dll`, and otherwise the release the runtime locator fetches
(`EACP_DXC_RELEASE_TAG` and `EACP_DXC_RELEASE_URL` in
`CMake/PrecompiledShaders.cmake`, which `eacp-gpu-dxc` compiles in, so the two
stay one release). That is downloaded once at configure time, checked against
`EACP_DXC_RELEASE_SHA256` and unpacked under `CPM_SOURCE_CACHE` when it is set,
else under `<build>/_deps/eacp-dxc`; its `bin/<arch>` folder is the target's
architecture, `arm64` or `x64`. A failed download, a hash that disagrees or an
`EACP_DXC_DIRECTORY` without the DLL stops the configure with a message naming
both ways out: point `EACP_DXC_DIRECTORY` at a DXC release's `bin/x64` or
`bin/arm64`, or opt out with `-DEACP_PRECOMPILE_DXIL=OFF`.

FXC compiles the precompiled DXBC at `EACP_PRECOMPILE_FXC_OPTIMIZATION`
(`default`, `skip`, `0`..`3`; default `default`), a setting of its own: the
run-time level ("FXC's optimization level" below) never reaches the build, so
an app can compile at run time unoptimized and still ship optimized blobs.

A blob is named by its key, `Strings::formatHex(Hashing::fnv1a64(text))`
(`Core/Utils/Hash.h` and `Strings.h`, spelled once as `Precompiled::keyFor` in
`Shader/PrecompiledNames.h`, whose suffixes and `spirvResourceName` the tool
writes by and the runtime looks up by) of exactly the text `ShaderBuilder::build()` hands the
runtime in that dialect — `buildShader(graph, backend)` is `build()` for any
backend, and `build()` is it for the platform's own — so the runtime finds a
blob by hashing the source it was about to compile, and a stale blob can never
be found:

| Backend | Blobs | Compiled by |
| --- | --- | --- |
| Metal | `<key>.metallib` (macosx), `<key>.ios.metallib` (iphoneos), `<key>.iossim.metallib` (iphonesimulator): one library per shader, holding `vertexMain` and `fragmentMain`, or `computeMain` | `xcrun -sdk <sdk> metal -std=<std> -m<platform>-version-min=<os>`, fast math on as at run time |
| D3D12 | `<key>.vs.dxbc` and `<key>.ps.dxbc`, or `<key>.cs.dxbc` | `D3DCompile` in process with the runtime's profiles (`vs_5_0`, `ps_5_0`, `cs_5_0`), `D3DCOMPILE_ENABLE_STRICTNESS` and the `--fxc-optimization` level's flag; Windows hosts only |
| D3D12 | `<key>.vs.dxil` and `<key>.ps.dxil`, or `<key>.cs.dxil` | DXC in process, through the runtime DXC's own compile (`Shader/DxcLibrary-Windows.h`): `-E <entry> -T vs_6_0\|ps_6_0\|cs_6_0 -Ges` and `Dxc::Options`' default arguments (`-O1`), signed; Windows hosts only |
| D3D12 | the same four names under `<variant key>` for each set `visitWithOverrides` lists | the same compiles with the set's `EACP_OVERRIDE_<id>` defines, as the runtime's variant compile passes them |
| Vulkan | `<key>.<target>.vert.spv` and `.frag.spv`, or `.comp.spv`, for each of `vk11spv13`, `vk11spv14` and `vk13spv16` | `Spirv::compileGlsl` in process; wherever `eacp-spirv` is built |

A variant key (`Precompiled::variantKeyFor`) is `keyFor` of the source's key
followed by one `#define <name> <value>` line per define of the set
(`hlslDefinesFor`), the defaults' sets being the source's key itself, so the
runtime finds a variant from the key it already has and the constants the
pipeline asks for. Values a shader refuses (`resolveOverrides`) fail the run,
naming the shader and the values, on every platform; values that are all the
defaults add nothing.

A blob already in the output directory is current — its name is the hash of
the source it came from — so it is never compiled again, and a second build
with no shader changed compiles nothing. The name says nothing of the
compiler, so each run also records the settings that do in
`compiler-settings.txt` beside the blobs, one line per format: `dxbc: fxc
<level>` and `dxil: dxc <version> <arguments>`. A run whose line for a format
differs — another FXC level, another DXC release or other arguments — compiles
that format's blobs again and leaves the other formats' alone.

The Metal language follows the oldest OS a library must load on: macOS 11 and
iOS 15 by default (the floors in `CMake/AppleSetup.cmake`), giving
`macos-metal2.3` and `ios-metal2.4`, and `metal3.0` and above from macOS 13 and
iOS 16 (`metal3.2` at 15 and 18, `metal4.0` at 26, `metal4.1` at 27 — the
availability of `MTLLanguageVersion` in the SDK's `MTLLibrary.h`). The
compiler takes only the platform-prefixed names below 3.0 and only the bare
ones from it, and the language decides the AIR target: a `-std` above the floor
silently raises the OS in the library's triple past the
`-m<platform>-version-min` it was given, which is why the language is pinned to
the floor rather than left at the compiler's newest. The one invocation
compiles and links (`metal -cc1`, then `air-lld`), and the simulator's
`-mios-simulator-version-min` is what selects its `-simulator` triple. A
shader that declares bfloat SIMD-group matrices is compiled at
`metal3.1` for macOS 14 or iOS 17 whatever the floor, since nothing older
compiles it; an older device answers `supportsBFloat16SimdMatrix` false and
never asks for that library, which is one per shader so no other is affected.
`isMetalToolchainAvailable(sdk)` runs `xcrun -sdk <sdk> metal --version`
because an Xcode without its Metal Toolchain component still answers
`xcrun --find metal`; with no compiler the tool fails and says to install it
(`xcodebuild -downloadComponent MetalToolchain`) or to pass `--no-metal`.

The host's command line:

```text
--out <dir>                      the directory the blobs go in (required)
--manifest <file>                every blob produced or found, absolute, one per line
--metal-sdk <sdk>                macosx, iphoneos or iphonesimulator; repeatable
--metal-min-os <ver>|<sdk>=<ver> the oldest OS a metallib loads on; repeatable
--no-metal --no-dxbc --no-spirv  skip a backend
--fxc-optimization <level>       default, skip, 0, 1, 2 or 3; default default
--dxc <dir>                      DXIL too, with the dxcompiler.dll in <dir>
--verbose                        print every blob
```

The tool's own defaults are everything the host can compile — a macOS
metallib on a Mac, DXBC on Windows, SPIR-V wherever `eacp-spirv` was built —
with DXIL only under `--dxc`, and `eacp_add_precompiled_shaders` passes `--no-*`
for each backend it did not choose and `--dxc` with the folder above when it
chose `dxil`. The manifest is rewritten whole on every successful run, for
`res_embed_add(<app> MANIFEST <file> BASE_DIRECTORY <dir>)`, and the run then
deletes every file in `--out` named like a blob (a 16-digit lowercase key, a
`.metallib`, `.dxbc`, `.dxil` or `.spv` ending) that the manifest does not list, so a
shader edited away leaves nothing behind. A failed run removes the manifest,
deletes no blob and exits non-zero with a message naming the shader (its set
and position in it), the target and the compiler's log.
`ShaderCompiler::compile(options)` is the same without a process, over the
registered sets, returning a `Report` of the blobs found, compiled and removed;
`compile`, `run` and `runMain` each also take an explicit `Vector<ShaderSet>`
(`std::function<void(const ShaderGraphVisitor&)>`) in place of the registry,
which is how `Tests/GPU/ShaderCompilerTests.cpp` drives them beside its one
`EACP_SHADER_SET()`.

### Compiling kernels for the CPU at build time

`CPU_KERNELS` generates C++ for every compute kernel in the same shader sets
and compiles it into the app, where each `CpuCompute::Executor` made for one of
them runs it instead of interpreting ("Running a kernel on the CPU"):

```cmake
eacp_add_precompiled_shaders(MyApp SOURCES Shaders.cpp CPU_KERNELS)
```

It needs neither `eacp-gpu` nor a shader backend, and works on an executable, a
shared library or a static one, whose kernels go into whatever links it. The
app's code does not change. A host tool, `MyApp-cpu-kernel-generator`, spreads
the kernels over eight files in `<binary dir>/MyApp-CpuKernels`; editing one
kernel recompiles only its own file and `KernelRegistrations.cpp`, which
registers them all.

An x86-64 build compiles each kernel twice, at the target's own instruction set
and for AVX2, and an executor runs the widest this CPU does, with the same
results from both. Everywhere else, an Apple universal build included, there is
one compile. Each compile only exports its function (ESIMD's `exportKernel`).
`KernelRegistrations.cpp`, compiled once at the target's own instruction set,
asks the CPU before it calls an AVX2 export, so no AVX2 code runs before that.
`findRegisteredNativeKernel(identity).baseline` is the function to hand
`setNativeKernel` to run the narrower one. The exports are named after the
target too (`--set`), so an executable and a library it links can each hold the
same kernel.

A generated kernel computes one register of threads at a time, or blocks of 128
threads when it calls `sin`, `cos`, `tan`, `atan`, `atan2`, `tanh`, `exp`,
`exp2`, `log`, `log2`, `log10` or `pow`: loops over the block's registers with
ESIMD's array functions between them, the values that cross one kept in arrays
of at most 16 KB on the stack. Only straight-line code runs in blocks. A kernel
keeps to registers if it has a branch, a loop or an atomic, if such calls take
only uniforms and constants, if it reads an output after a store to any output,
or if it stores to a buffer it reads, unless each thread reads and stores its
own element alone. Each statement using a buffer's value reads it again unless a
`var` holds it. `runsInBlocks` (`CpuCompute/NativeKernelBlocks.h`) decides, and
the results are the same bits either way, also with one buffer bound to several
outputs. The exception is an input bound to an output's memory, which is
unsupported ("What it will not tell you").

A kernel the generator refuses is interpreted as before and never fails the
build, which prints `CPU kernels: 2 generated, 1 interpreted` and lists each
refused kernel with its reason in `InterpretedKernels.txt` in that directory.
It refuses:

- a dispatch or group of more than one dimension, a barrier, threadgroup
  memory, group reductions, and the group and local ids;
- the math functions `asin`, `acos`, `sinh`, `cosh`, `asinh`, `acosh`, `atanh`,
  `erf`, `erfc` and `quantizeToF16`, and the bit-counting and packing helpers;
- vector uniforms, vectors of `Bool` or `Half`, and reading or storing an
  integer vector with `read2` to `read4` or `write2` to `write4`;
- signed integer division and remainder, and unsigned by anything but a uniform
  or a constant;
- `switch`, functions, private and constant arrays, structs, matrices and
  pipeline overrides;
- buffers of anything but `Float`, `Int` and `UInt`, and atomic minimum, maximum
  and compare-exchange;
- textures and ray queries.

An executor given override values interprets, as does every kernel under
`-DEACP_PRECOMPILE_SHADERS=OFF` or in a cross-compile (iOS, Android, the web),
where the configure says so.

### Precompiled shaders

This is the runtime half; everything above is the build's. Every
`ShaderLibrary` constructor (`Shader/PrecompiledShaders.h`, namespace
`GPU::Precompiled`) hashes the source it was handed with `keyFor` and asks
`find` for the blobs its backend needs under `EacpShaders`: the platform's one
metallib (`.metallib`, `.ios.metallib` or `.iossim.metallib` by
`TARGET_OS_SIMULATOR`/`TARGET_OS_IPHONE`), `.vs.dxbc` with `.ps.dxbc` (both,
unless the source is vertex-only) or `.cs.dxbc`, and on Vulkan the stages for
the one SPIR-V target the device was given (`spirvResourceName`, spelled by
`Spirv::targetName`). A hit is loaded with no compile: Metal through
`newLibraryWithData:` over the embedded bytes uncopied, D3D12 copied into an
`ID3DBlob`, Vulkan copied into words (an embedded array is not 4-byte aligned)
and through the same `vkCreateShaderModule` and texture-binding reflection the
source compile ends in. `isPrecompiled()` says which happened. A blob's name
is its text's hash, so a stale blob and a shader no set lists miss alike; the
build's declarations tell them apart (`Precompiled::isDeclared`, by
`ShaderSource::name`, the class the EDSL built it from). A miss of a shader
whose class is not declared — every shader of an app that embeds nothing, a
hand-written source, a demo beside precompiled ones in the gallery — compiles
from source silently, every time. A miss of a declared class — its source
edited since the blobs were built, or a variant (`visit<Shader>(args...)`) no
set visits — or a blob that will not load — Metal refusing it, no DXBC header
or a size that disagrees with it, no SPIR-V magic — falls back to the source
compile exactly as before, logged once per blob name. `setForTesting` and
`clearForTesting` inject blobs and declarations without touching the build;
`Tests/GPU/PrecompiledShaderTests.cpp` compiles its blobs in process through
`PrecompiledTestBlobs.h`, one file per platform beside it (`xcrun metal`, FXC,
glslang — the Metal cases self-skip on a Mac without the Metal Toolchain) and
covers a hit that draws or dispatches, the fall back from a corrupt blob, a
declared miss compiling from source, and an undeclared shader compiling beside
another's declaration.

On D3D12 the library picks between the two formats by the device
(`Shader/PrecompiledD3D12.h`, `Precompiled::chooseFormat`), asking it for
`D3D12_FEATURE_SHADER_MODEL` and nothing of DXC:

1. A Shader Model 6.0 device loads the preferred format, DXIL by default, when
   every stage of it is embedded, and the other format when only that one is.
2. Any other device loads the DXBC when every stage's `.dxbc` is embedded,
   whatever the preference.
3. Otherwise the source is compiled as before: through DXC when
   `Dxc::setOptions` enabled it and the device has Shader Model 6.0, else
   through FXC at the run-time level.

The preference is the app's, because neither format is faster everywhere: on
an RTX 5070 Ti with locked clocks, DXIL's GPU time against optimized DXBC was
6% faster for a Librarian kernel at L1, 18–27% slower for its larger L2 and L3
variants, and neutral for the other kernels measured. It sits beside the other
compiler options in `Shader/PrecompiledD3D12.h`, portable so it can be set on
every platform, and takes effect for the libraries built after it:

```cpp
Precompiled::setPreferredFormat(Precompiled::D3D12Format::dxbc);
```

`EACP_D3D12_SHADER_FORMAT=dxil` or `dxbc` in the environment overrides it, and
any other value is logged once, naming the two, and ignored. The preference is
part of `ShaderLibraryCache`'s key.

Before a format is taken, `Precompiled::containerFormat` reads each blob's
container: DXIL is a container with a `DXIL` part, DXBC one with `SHEX` or
`SHDR`, and anything else, or a size or part table that disagrees with the
bytes, is neither. A blob of the wrong kind or no kind is rejected with a log
line naming it and why ("it holds DXIL, not DXBC") and the next step is tried,
so a DXIL blob never reaches a device that cannot run it: D3D12 only reads the
bytes in `Create*PipelineState`, too late to fall back. A device without
Shader Model 6.0 that finds only DXIL embedded logs, once per blob, that it is
not using it and compiles the source, and the first library to load each format
logs which one this process loads and why, so a device that takes DXBC over
DXIL says so once rather than once per shader. When a
blob loads, no compile happens at all, so DXC's locator is never called and a
machine without `dxcompiler.dll` — or that has never downloaded it — runs the
precompiled app the same; `ShaderLibraryCache`, which otherwise loads DXC on
the acquiring thread ahead of a worker's compile, skips that for a source
whose blobs are embedded (`Precompiled::hasD3D12Blobs`) unless it has
pipeline constants, whose other sets still compile. A pipeline whose state the driver still refuses is
logged with the HRESULT and is invalid, on both the compute and the render
paths. `Tests/GPU/PrecompiledFormatTests-Windows.cpp` compiles a kernel both
ways with the build's own compiler and checks each outcome on the device in
hand: both formats load and run, DXIL alone loads only on Shader Model 6.0,
DXIL under a DXBC name is rejected for the source, a damaged DXIL falls back
to the DXBC, and a precompiled kernel with DXC enabled never calls the locator.

A shader with overrides ("Overrides") precompiles as any other: the metallib
and the SPIR-V hold the unspecialised functions, and each pipeline specialises
them at load - `OverrideDevice/aPrecompiledKernelSpecialisesAtLoad` loads one
and runs it with two value sets. The DXBC and the DXIL are the source with its
defaults, plus one compile per set a shader set lists with
`visitWithOverrides`. On the first pipeline asking for a set, the library looks
its blobs up under the variant key, by the same format choice as above, and
loads them with no compile (`isPrecompiled(constants)` true); a set no shader
set lists compiles from source as before, and for a declared class logs once
which `EACP_OVERRIDE_<id>` defines no set lists, which is the list to add to.
`OverrideDevice/aListedSetLoadsItsOwnBinaryOnD3D12` checks both on the device
in hand, and `ShaderCompiler/precompilesEachListedOverrideSetForD3D12Only` the
names the build writes.

## Compiling shaders ahead of time on a worker

Where the build cannot compile a shader, or an app would rather not embed it,
the compile can still move off the frame that first draws: a
`GPU::ShaderWarmUp` (`Codegen/ShaderWarmUp.h`) compiles a list of shaders on
one worker thread while the main thread carries on — showing a progress screen,
say — and the `GPUView` made once it finishes prepares its programs with no
compile left to do.

```cpp
auto warmUp = GPU::ShaderWarmUp {};                 // on Device::shared()
warmUp.add<SkyShader>()                             // built on the worker
    .add<SpriteShader>(TextureSampling::nearest)    // one variant per args
    .addRegisteredSets()                            // every EACP_SHADER_SET
    .addGraphs("layers", &UI::LayerRenderer::forEachShaderGraph);
UI::addComponentHostShaders(warmUp);                // the ComponentHost's own

warmUp.start().then([this](const GPU::ShaderWarmUp::Result& result)
                    { content.set(makeOwned<GameView>()); });

// any thread, e.g. from a Threads::Timer driving the progress bar
auto progress = warmUp.progress();   // state, completed, total, fraction, current
```

### The library cache

The handoff is not the warm-up's programs but the device's
`ShaderLibraryCache` (`Shader/ShaderLibraryCache.h`), one per `Device` through
`perDevice` and destroyed with it. `ShaderProgram::prepare` and
`ComputeProgram::prepare` take their library from it with `acquire`, so a
second `prepare`, a second instance and a second window of the same shader
compile nothing — before, every `prepare` compiled its library again — and the
warm-up's worker compiles into it with `warm`. `Device::makeShaderLibrary` and
a `ShaderLibrary` constructed directly are untouched: they always compile.
Programs hold their library as a `shared_ptr<const ShaderLibrary>`; nothing
about `ShaderLibrary` itself changed, D3D12's per-constants variants
(`variantFor`, already locked) included.

An entry's key is a SHA-256 (`Core/Utils/Sha256.h`) over, length-prefixed,
everything that decides what the compile produces: the backend, the vertex,
fragment and compute entry points, the thread group, whether the source
declares pipeline constants, `Precompiled::configurationGeneration()` (bumped
by every `setForTesting` and `clearForTesting`, so a library loaded from an
injected blob is never handed out once the blob is gone), on D3D12 the DXC configuration (enabled, its state, version and
arguments; `acquire` runs `Dxc::load()` first on the owning thread, which is
what its first compile would have done), and the source text. A hash rather
than the text itself so the cache does not keep a second copy of every source;
SHA-256 rather than the FNV-1a the precompiled blob names use because a
collision here would hand a program the wrong shader rather than miss a blob.

A key being compiled is an entry in flight. A second asker — the main thread's
`prepare` of the shader the worker is on, or the worker reaching one the main
thread is compiling — waits on the cache's condition variable for it rather
than compiling it twice (`Stats::waits`). A library that failed is kept, with
its `compilationInfo()`, so a warm-up reports the messages; the next `acquire`
of it compiles it again, as `prepare` always did, so a failure is never served
from the cache to a program and its messages are always fresh. A library
loaded from a precompiled blob is cached like any other. A waiter waits only
for the one key it asked for: the lock is held to claim, find and publish an
entry, never across a compile. `stats()` counts
compiles, hits, waits and entries; `contains` and `isInFlight` answer for one
source — which is what the tests read.

**Who releases a library.** Destroying a Vulkan library defers its modules into
the device's release list, which has no lock and is drained on the owning
thread, so the worker must never be the one to drop the last reference. `warm`
holds no library outside the cache's lock: it hands the one it built to the
entry under the lock and reports a copy of what the library says. Libraries
leave the cache only in `acquire` — a failed one or a stale one, moved out of
its entry under the lock and released after it, on the owning thread — and
with the cache itself, which dies with the `Device`. The worker records nothing
on a command buffer, and builds pipelines (`addWithPipeline`, below) only on
Metal, whose device makes and releases them from any thread, and on D3D12,
where it builds a bare pipeline state into the device's `RenderPipelineCache`
rather than a `RenderPipeline` (below). On Vulkan a pipeline's construction
reaches shared state of the backend's (compatible render passes) and its
destruction the owning thread's release list, so the worker builds none there.
`find(source)` hands out a usable library to share, which the D3D12 worker
builds from; on Vulkan nothing may call it off the owning thread, since the
caller can end up holding the last reference.

**Device restore.** Only D3D12 rebuilds a device after a loss. Its
generation is `Device::backendGeneration()` (always 0 on Metal and Vulkan,
whose loss is terminal), and `acquire` drops every finished library compiled
under an older one before it looks — the D3D12 library keeps a reference to
the device DXC was asked for, taken through `D3D12Shared::deviceReference()`
under the lock recovery replaces the device under, since the worker compiles
too — and compiles again for the programs that
`onDeviceRestored` re-prepares. An entry still in flight across the rebuild is
dropped when it is next asked for. `warm` cannot read the generation itself —
on D3D12 it is the owning thread's to read — so it stamps entries with the one
the cache last followed: `followBackendGeneration(device)` on the owning thread
takes it up, `acquire` does so first, and `ShaderWarmUp::start()` calls it
before the worker starts. A cache that has followed none stamps a generation no
device has, so a `warm` without it is dropped on every backend rather than only
on D3D12, whose generation starts at 1.

The precompiled-blob fallback on Vulkan destroys the modules of a binary it
gave up on with `vkDestroyShaderModule` at once rather than through the
device's deferred-release list, which belongs to the owning thread: no pipeline
has seen them, and a warm-up builds libraries on its worker.

### The pipeline-state cache (D3D12)

Metal's driver serves an identical pipeline request from a cache of its own;
D3D12's does not — every `CreateGraphicsPipelineState` runs the driver's
compile of the bytecode again — so a pipeline state built ahead on a worker
has to be handed over. `RenderPipelineCache` (`Pipeline/RenderPipelineCache.h`;
its D3D12 half is `D3D12PipelineCache`, `Windows/D3D12PipelineCache.h`, one per
`Device` through `perDevice`) holds the states one device built, and every
D3D12 `RenderPipeline` takes its state from it with `acquire`, so a second
pipeline with the same description shares the first one's state wherever it
was built. Elsewhere the namespace's calls do nothing and `isSupported()` is
false.

A state's key is a SHA-256 over the whole `D3D12_GRAPHICS_PIPELINE_STATE_DESC`,
field by field so no padding byte reaches it, with the input layout's
semantics and the bytes of every shader stage rather than their pointers — the
library's variant for the descriptor's constants is part of what it hashes. The
root signature is left out: it is the one the generation followed, and only a
rebuilt device brings a new one. An entry in flight is waited for rather than
built twice, as in the library cache; a state that fails to build is not kept.
`ID3D12PipelineLibrary` was the alternative: it is a serialisable store keyed
by name, made for persisting states across launches, and it would still need a
lock and a naming scheme of its own for in-process reuse, while what is missing
here is only the handover inside one process.

Entries are stamped with the backend generation the cache last followed.
`follow(device)` on the owning thread takes up `Device::backendGeneration()`
with references of its own to the shared device and the render root signature
(`D3D12Shared::deviceReference()` and `renderRootSignatureReference()`, read
under the lock `recreateAfterDeviceLoss` replaces them under), dropping every
finished state from an older generation; every `RenderPipeline` follows before
it asks, and `ShaderWarmUp::start()` follows before the worker starts. `warm`
builds against that snapshot, never reading the generation or the shared
device itself, and refuses once the snapshot is out of date; a state it
finishes after a rebuild keeps the old stamp and is dropped by the next
`acquire` rather than handed out. States leave the cache only on the owning
thread, in `follow` or `acquire`, or with the cache itself, and releasing the
cache's reference is safe at any of those points because every `RenderPipeline`
holds a reference of its own and defers its release through
`D3D12Context::deferRelease`; the worker builds no `RenderPipeline`, so it never
touches that unlocked list. Every state built is kept for the device's
lifetime, as every library is. `stats()` counts builds, hits, waits and
entries, which is what the tests and the example read.

### Pipelines behind a loading screen (the web)

A browser builds a pipeline in the background if it is asked to, and WebGPU
fixes in the pipeline what is only known at a draw: the pass's depth format, a
strip's index width, a texture that cannot be filtered, a storage texture's
format. So the way to have everything built before the first real frame is to
draw the scene once with nobody watching. `AsyncPipelines`
(`Pipeline/AsyncPipelines.h`) is that mode:

```cpp
// Once a turn, while the loading screen is up.
{
    auto scope = AsyncPipelines::Scope {device};
    throwaway.renderOffscreen();
}

const auto stats = AsyncPipelines::stats(device);
progress = (float) (stats.requested - stats.pending())
           / (float) std::max(1, stats.requested);
loaded = stats.pending() == 0 && stats.requested == requestedLastTurn;
requestedLastTurn = stats.requested;
```

- **In a `Scope`** a pipeline the device has not built is requested with
  `createRenderPipelineAsync` or `createComputePipelineAsync`, and each draw or
  dispatch that needs it is skipped until it is ready. It counts as valid
  meanwhile. Open the scope around the rendering alone, not across a wait: what
  the event loop renders in between would skip its draws too.
- **Outside one** nothing is skipped: a missing pipeline is built at once, and
  so is one still pending, whose background answer is then ignored.
- **One pipeline per description.** The `Device` keeps every pipeline it was
  asked for, so the throwaway renderer can go and the real one, or a second
  object with the same description, finds them. The key is the WGSL text, the
  entry points and every field of the descriptor WebGPU is handed, the draw's
  variant included, compared whole. Entries are held until the `Device` is
  destroyed, refused ones too; if the page's GPU device is lost they are dropped
  at the next request or `stats` call, and nothing is kept after that.
- **A refusal in the background gets one more try**, since it may be the
  browser's passing trouble: the first draw, dispatch or new object that needs
  the pipeline outside a scope builds it at once, and objects made earlier use
  the result too. If that is refused as well, or the first build was already
  outside a scope, it is not tried again. In a scope a refused one is never
  requested again, so the loop above ends. `isValid()` stays false until the
  retry succeeds and does not start it, so do not guard a draw with it.
- **`stats`** counts distinct pipelines, those built outside a scope included.
  A refused one is logged and makes `isValid()` false, as any late refusal does
  (see "The web"), and counts as `failed`, so `pending()` still reaches zero; it
  moves to `ready` if its retry succeeds.

Elsewhere `isSupported()` is false, a `Scope` changes nothing and `stats` is all
zeros, so the loop above draws once and is done. Shader libraries are not part of this: `ShaderProgram` and `ComputeProgram` take
theirs from the library cache above.

### The warm-up

`add<T>(args...)` constructs `T` — any `ShaderProgram` or `ComputeProgram` —
**on the worker** from a copy of `args` and takes its `source()`, so recording
and emission move off the main thread too; a shader's constructor may call
`compile()` and must not touch a device (`setVertices` there would assert).
`addNamed<T>(name, args...)` is the same under a name for `progress().current`
and the failures, which otherwise use the type's. `add(name, source)` takes a
source already emitted, `add(set)` and `addRegisteredSets()` run
`EACP_SHADER_SET`s, and `addGraphs(name, hook)` takes a module's
`forEachShaderGraph`; each graph is built for the platform's own backend
(`buildShader(graph, detail::nativeShaderBackend())`), the text a program's
`compile()` produces. A set is run on the worker, so the same set must not be
run anywhere else meanwhile — `ShaderSetDefinition::run` swaps its visitor.
`addRecipe` is the general form: a function handed a sink for named sources.

`addWithPipeline<T>(descriptor, args...)` and `addNamedWithPipeline<T>(name,
descriptor, args...)` take a `ShaderProgram` and the `RenderPipelineDescriptor`
the app will `prepare` it with (its library and vertex layout ignored, as
`prepare` ignores them). Where `buildsPipelines()` — on Metal and D3D12, for a
warm-up on `Device::shared()`, the device `prepare` uses — the worker keeps the
program it recorded and, once the library is in, builds its pipeline there, so
the GPU's own compile is done by the time the main thread prepares the same
program with the same descriptor; a different descriptor compiles again. On
Metal it calls `prepare(descriptor)` on the program, and Metal serves the main
thread's identical request from its own cache. On D3D12 it asks the program for
`pipelineDescriptorFor(descriptor, library)` — what `prepare` would build from,
with the overrides at their defaults — over the library it takes from the cache
with `find`, and builds that state into the `RenderPipelineCache`. Either way
it is the pipeline for the overrides at their defaults, which is what
`prepare(descriptor)` builds and which on D3D12 is the library as compiled; a
`specialize()` to other values compiles its FXC/DXC variant and builds its
pipeline on the main thread later, as before, since `addWithPipeline` has no
way to name them. `Result::pipelines` counts them, a pipeline that did not build is a failure,
and the shader's timing includes it. On Vulkan, and on another device, such a
shader is compiled exactly as `add` compiles it.
`UI::addComponentHostShaders(warmUp)` (`UI/Host/ComponentHostShaders.h`, in
`eacp-ui`, so `eacp-gpu` knows nothing of it) adds the shape, mesh, image,
layer and glyph renderers' hooks; the clip, path and gradient programs have no
hook yet and still compile on first use.

`start()` records every recipe in order, then compiles each source in turn into
the cache of the warm-up's device (`Device::shared()`, or the `Device&` it was
built with, which must outlive it), and resolves its `Async<Result>` on the
main thread: the total, how many it compiled, how many were cached already or
compiled meanwhile by someone else, how many came from a blob, each failure
with its name and `CompilationInfo` — a recording that threw is one too — and
whether it was cancelled, with the elapsed time, the part of it spent recording
(`recording`) and each shader's own compile time in order (`timings`, a cache
hit's included, `simulatedCompileTime` too). One shader failing does not
stop the rest. `progress()` is safe from any thread (atomics, and a mutex for
the name of the shader in flight): `idle`, `recording` (total still 0),
`compiling`, then `done`, `cancelled` or `failed`. `Options::onProgress` is
called on the main thread after each shader and at the end. `cancel()` takes
effect between shaders — the one in flight finishes and is cached. While one
run is going a second `start()` is rejected; after it, `start()` runs again
(and finds everything cached). With DXC enabled, `start()` calls `Dxc::load()`
on the main thread first, since the locator is the app's and may want that
thread. Destroying the warm-up — on the main thread — cancels, joins the
worker (so nothing is left compiling into a dying device) and abandons the
`Async`; no callback runs after it. `Options::simulatedCompileTime` holds each
shader in flight that much longer, its entry claimed, for watching a progress
bar move or catching a shader in flight in a test.

What it does not do:

- **Pipelines are built on the main thread**, in `prepare`, except for shaders
  added with `addWithPipeline` on Metal and D3D12. That is not cheap for a
  large shader on Metal:
  `newLibraryWithSource:` stops at AIR, and the GPU's own compile runs when the
  pipeline state is made. The example's scenes take about 0.35 s each as a
  library and another 0.18 s each as a pipeline on an M4 Max; added with `add`,
  its view blocked the main thread 2.2 s (3.2 s in Debug) preparing twelve of
  them, the window frozen on its last progress frame and deaf to resizing,
  while with `addWithPipeline` it prepares them in about 60 ms. On D3D12 the
  drivers measured defer most of that work past `CreateGraphicsPipelineState`:
  on an RTX 5070 Ti (driver 32.0.16.1088), and on WARP, the example's twelve
  states cost the main thread about 20-30 ms in Debug without the warm-up's,
  FXC or DXC alike, and the same prepares with every state taken from the
  cache still take about 20 ms, over half of it the library cache's SHA-256
  of each 37 KB source. On Vulkan the pipelines
  are still made on the main thread (through the persisted `VkPipelineCache`).
  Compute pipelines are not warmed anywhere.
- **A program constructed on the main thread is recorded and emitted again**
  there, to find its library: a few milliseconds for the example's scenes in
  Release, about 80 ms each unoptimised, which is most of what its view still
  takes in Debug.
- **The progress screen's own shaders compile synchronously**, before it can
  show anything.
- The worker compiles on `Device::shared()` from another thread, which the
  `Device` rules allow for compiling; it makes nothing else there.

`Apps/GPU/ShaderWarmUp` is the example — a ComponentHost progress screen,
then a grid of twelve raymarched scenes, added with their pipeline, whose
`prepare`s log "0 compiled, 12 found in the cache". Each scene's distance function is written out at record
time, one term per shape, and inlined at its eleven uses per pixel, so the
compile is genuinely slow: about 0.35 s a scene on Metal and 0.45 s on glslang
at the default 24 shapes, 4-6 s in all. FXC's time climbs far faster than
linearly with the shape count — about 0.3 s a scene at 4 shapes, 3-4 s at 6,
minutes at 24 — so the default on Windows is 4. `--complexity N`
(`EACP_SHADER_WARMUP_COMPLEXITY`) sets the shapes per scene, and `--dxc`
(`EACP_D3D12_DXC=1`) compiles through DXC, fetched with
`Dxc::enableFromOnlineResource()`, rather than FXC on D3D12. Every source
carries a per-launch salt that changes its text and not its image, so the
system's own compile cache (Metal's, the driver's) misses on every launch;
`--reuse-system-cache` (`EACP_SHADER_WARMUP_REUSE_SYSTEM_CACHE=1`) leaves it
out, and a second launch then compiles in milliseconds on Metal. The log gives
each scene's record, emit and compile times, the totals, the view's prepare
time - split into constructing the programs, finding their libraries and
preparing their pipelines, with the pipeline states built and found on D3D12 -
and, in snapshot mode, the frame cost. `--delay-ms` slows every shader
further, and `ShaderWarmUp out.png` writes the scenes and, beside them, the
progress screen a third of the way through, with no window.
`--measure-responsiveness` resizes the window 20 times a second and logs how
late a 250 Hz timer ran on the main thread, how long each `setSize` and each
progress frame took, while compiling and for 4.5 s after, through the swap to
the scenes, then quits; the swap is where a pipeline left to the main thread
shows, as one stall as long as the view's prepare. On an M4 Max in Release the
worst lateness is about 20 ms while compiling, and after it about 60-80 ms at
the swap with every pipeline warmed, where it was 2.5 s with none (3.4 s and,
warmed, 1.1 s in Debug). A live resize, which AppKit tracks in a loop of its
own, delays timers by up to about 150 ms whatever the worker is doing.
`Tests/GPU/ShaderWarmUpTests.cpp` covers progress, the timings, cache hits
after a warm-up and between two programs, a `prepare` waiting on the worker's
entry, cancelling, destroying mid-run, a failure among good shaders, sets,
rendering on the main thread while the worker compiles, and pipelines built on
the worker (on Metal and D3D12, and not for a device of its own), with, on
D3D12, the main thread's `prepare` taking the state the worker built, for the
default override values too. `Tests/GPU/RenderPipelineCacheTests-Windows.cpp`
covers identical pipelines sharing a state, and a new generation dropping every
state and never handing out one built under another.

## FXC's optimization level

A D3D12 source compiled at run time through FXC is optimized by default, at
FXC's own level 1. `Shader/Fxc.h` (namespace `GPU::Fxc`, in every build so an
app sets it unconditionally) changes that for the libraries built after it:

```cpp
Fxc::setOptimization(Fxc::Optimization::skip); // standard, skip, level0..level3
```

`EACP_FXC_OPTIMIZATION` in the environment, set to `default`, `skip`, `0`, `1`,
`2` or `3`, overrides the app's choice; any other value is logged once with
those names and ignored. Each level maps to `D3DCOMPILE_ENABLE_STRICTNESS` plus
its `D3DCOMPILE_SKIP_OPTIMIZATION` or `D3DCOMPILE_OPTIMIZATION_LEVEL<n>` flag,
and the level is part of `ShaderLibraryCache`'s key. Only run-time FXC reads
it: DXC keeps `Dxc::Options::arguments`, and the build's DXBC has
`EACP_PRECOMPILE_FXC_OPTIMIZATION`. Skipping is for devices that compile
through FXC, those without Shader Model 6.0 or an app that has not opted into
DXC, and for large kernels: there a Librarian-sized kernel took 6.2–7.9 s to
compile optimized against 0.47–0.66 s skipped, with no measurable GPU-time
cost, while eacp's demo shaders all compile optimized in 23 ms or less.
Precompiling both formats takes the compile off those devices altogether.

## Compiling with DXC at run time

On D3D12 a source is compiled at run time by FXC (`D3DCompile`, Shader Model
5.0 DXBC) unless an app opts into the DirectX Shader Compiler, which compiles
the same HLSL to Shader Model 6.0 DXIL. Nothing else changes: the bytes land in
the same `ID3DBlob`s, eacp builds its own root signatures so no reflection is
read, and a precompiled blob still loads as before, without DXC being located.
The backend's two internal shaders (the depth resolve and mip generation) stay
on FXC. The device is asked for Shader Model 6.0 before the
locator runs, so a device without it never triggers the download.

The switch and the hook are in `eacp-gpu` (`Shader/Dxc.h`, namespace
`GPU::Dxc`):

```cpp
Dxc::setOptions({.enabled = true,
                 .locateLibrary = [] { return FilePath {"C:/Tools/dxc/bin/x64"}; }});
```

`locateLibrary` answers the directory holding `dxcompiler.dll` (and the
`dxil.dll` an older release needs beside it, which is mapped first by its full
path, since the compiler finds it by name). It is called once, lazily, on the
thread that compiles the first shader after the options were set — or at once
by `Dxc::load()` — and may block; other threads compiling meanwhile wait for it,
and a compile reached from inside it (the locator pumping the event loop into a
view that builds a pipeline) goes to FXC rather than deadlock. The DLL is opened
through `Plugins::DynamicLibrary` and reached only through `DxcCreateInstance`,
so nothing links `dxcompiler.lib` and a machine without the compiler runs the
same binary. Each stage is compiled with `-E <entry> -T vs_6_0|ps_6_0|cs_6_0
-Ges` followed by `Options::arguments`, `{"-O1"}` by default. That is FXC's own
default level, and the one the suite runs clean at under WARP: the x64 WARP,
run under emulation on an ARM64 machine, access-violates executing DXC's
default `-O3` output for the blocked SIMD-matrix kernels
(`SimdMatrix/blockedProduct*`), while `-O1`, `-O2` and `-O3 -Gfp` all run them.
Output is checked to be signed, since D3D12 refuses DXIL a validator has not
signed. Setting options again drops the loaded compiler, so the next compile
locates it anew.

`Dxc::status()` reports the `State` (`disabled`, `notLoaded`, `loading`,
`loaded`, `failed`, or `unsupported` off Windows, where the options are kept and
change nothing), the compiler's `IDxcVersionInfo` version, the directory, the
error, and how many stages DXC has compiled in this process. What happens when
something goes wrong depends on where:

- The compiler cannot be had — the locator answers an empty path or throws, the
  DLL will not load — or the device reports no Shader Model 6.0
  (`D3D12_FEATURE_SHADER_MODEL`, asked of the device of every library DXC
  would compile, so one device without it is never handed DXIL; the Parallels
  vGPU has none, WARP does): one log line says why, the state is `failed` with
  that reason, and every shader goes on compiling through FXC.
- DXC rejects a shader: the library is invalid and the diagnostics are logged,
  exactly as an FXC error is. There is no FXC retry, because surfacing what the
  emitter writes that DXC will not take is the point of opting in.

The default locator lives in its own target, `eacp-gpu-dxc`
(`Dxc/DxcResource.h`, linking `eacp-gpu` and `eacp-network`), so `eacp-gpu`
never links the network — the same split as `eacp-ui-network`. It fetches the
official release zip (`releaseInfo()`: `v1.9.2609`, about 32 MB) through
`OnlineResource::fetch` with `Freshness::trust`, so a copy on disk is used
without asking the server, and answers `binaryDirectory()`, its
`bin/<architectureFolder()>`. The copy lives in `defaultDirectory()`,
`<per-user cache root>/eacp/DXC`, rather than in an app's own resource
directory: it is a cache of a public download, safe for the OS to clear, and one
copy serves every eacp app — and test binary — of the user. An app opts in with
one line before its first pipeline:

```cpp
Dxc::enableFromOnlineResource();
```

`OnlineResource::fetch` pumps the event loop and is main-thread only, so the
first compile has to happen on the main thread (or `Dxc::load()` be called
there first); from another thread the locator throws, and the status says so.
With this call the first launch on a machine blocks its first compile until the
download is done. Off Windows the locator answers nothing and the call compiles
everywhere. `Apps/GPU/Teapot` opts in this way and logs which compiler built its
shaders.

An app that should not wait downloads in the background instead:

```cpp
Dxc::enableFromOnlineResourceAsync(
    [](const OnlineResource::Progress& progress) { showProgress(progress); },
    [](const Dxc::Status& status) { LOG("DXC: ", Dxc::stateName(status.state)); });
```

When the release is already on disk the options switch to it before the call
returns, so every launch after the first compiles all its shaders through DXC.
Otherwise the options are left as they were while `OnlineResource::fetchAsync`
downloads it, and shaders compile through FXC; when it lands the options switch
to its `bin/<architectureFolder()>`. Both callbacks run on the main thread, and
the second exactly once, with what `Dxc::load()` reported after the switch. A
failed or cancelled download switches to a locator that throws why, so the
status is `failed` with that reason and FXC stays in use. Switching is
`setOptions`: libraries and pipelines already built keep their FXC blobs and
go on working, a compile in flight on another thread finishes with the compiler
it started with, and the libraries built afterwards compile through DXC (the
library cache keys on the compiler, so nothing FXC built is handed back). The
switch replaces any options set while the download ran. Unlike the blocking
call it downloads without first asking whether the device has Shader Model 6.0.
Off Windows nothing is fetched and the status is `unsupported`.

`Tests/GPU/DxcTests-Windows.cpp` covers the fallbacks with no network and no
DLL, the background download against a loopback server (a failed one, and a
release without the compiler, downloaded and then found on disk), and — under `EACP_TEST_DXC=1`, which also makes a compiler that will not
load a failure rather than a skip — the real release compiling a kernel whose
numbers are checked and a pipeline whose pixels are, a shader DXC rejects,
`Options::arguments` reaching the compile, and a kernel FXC built before the
background switch still dispatching after it. `EACP_D3D12_DXC=1` makes
`GPUTests`' `main` enable the release before any case runs, so the whole suite
compiles through DXC, and fails the run if DXC is not loaded at the end; that is
how the emitter is checked against DXC:

```powershell
$env:EACP_D3D12_WARP='1'; $env:EACP_D3D12_DXC='1'; $env:EACP_TEST_DXC='1'
build\Tests\GPU\GPUTests.exe
```

Under WARP every case passes but three: `Intrinsics/computesTheHyperbolics`,
`Intrinsics/saturatingTanhAnswersTheTails` and
`Intrinsics/appliesComponentwiseToAVector`. The emitter writes the native
`tanh`, `sinh` and `cosh`, which DXC lowers to DXIL's `Htan`, `Hsin` and
`Hcos` operations, and WARP's are wrong well past any tolerance — `tanh(6)`
comes back 1.0157, `cosh(6)` 5.6 short. FXC has no such instructions and expands
them through `exp`, which is why the FXC suite passes.

On an ARM64 machine WARP itself is the limit, not DXC: the suite's three
largest kernels - `TypesDevice/matricesWithFourColumnsAgreeWithTheReference`'s
4x4 kernel, `Float16Device/everyBuiltinAgreesToAFewUlps` and the 4x4 half
kernel of `Float16Device/halfMatricesWithFourColumnsAgreeExactly` -
access-violate (0xc0000005, a write near address zero from a PC in no loaded
module, WARP's JIT-compiled shader code) from FXC's DXBC and DXC's DXIL alike,
while every smaller kernel runs there, the same DXBC runs on x64 WARP, and a
hardware adapter runs the 4x4 kernel. Those three keep their CPU halves on
ARM64 WARP and skip the GPU one (`isWarpOnArm64()` in `Tests/GPU/Common.h`,
`CrossCheck::cpuOnlyWhen`); `EACP_TEST_WARP_ARM64=1` runs them anyway, which is
how to see whether a newer WARP still crashes.

## Pipeline state

`prepare(sampleCount)` covers the common settings positionally. Everything else
a pipeline can be told goes through the descriptor form, which is the same
`RenderPipelineDescriptor` a hand-written shader fills in:

```cpp
shader.prepare({.sampleCount = sampleCount(),
                .depth = true,
                .cullMode = CullMode::Back});
```

**Depth is three fields, not one.** `depth` says the pipeline has a depth
attachment — the view has to have one too (`setDepth(true)`), and both backends
reject a draw whose pipeline disagrees with the pass about that. `depthCompare`
and `depthWrite` are what to do with it, and they come apart where it matters:
translucent geometry tests against the opaque depth already written and must not
write its own, or the nearer of two translucent surfaces hides the further one
instead of blending over it.

```cpp
opaque.prepare({.sampleCount = 1, .depth = true});                    // the default: LessEqual, writing
glass.prepare({.sampleCount = 1, .depth = true, .depthWrite = false}); // tests, does not write
```

**`depthBias` is the polygon offset**, the fix for a shadow map shadowing the
surface it was rendered from: every fragment's depth moves by
`constant * r + slopeScale * maxSlope`, capped at `clamp` when that is non-zero,
before the test and the write. `r` is the depth plane's precision at the
primitive's depth — the plane is 32-bit float everywhere, so 2^(e − 23) for a
primitive whose largest z has exponent `e`, 2^-24 anywhere in [0.5, 1) — and
the slope is depth per pixel, so a surface seen edge-on gets more than one facing
the camera. It is ignored unless `depth` is set.

```cpp
caster.prepare({.depth = true,
                .depthBias = {.constant = 64.f, .slopeScale = 1.5f}});
```

**A positive bias makes depth larger**: further away in a LessEqual buffer
cleared to 1, nearer in a reversed-Z one (below), where a caster pushed away
from the light takes a negative bias instead. The three numbers are the same
three on every API; D3D12 takes the constant as an integer, so it is rounded
there and a whole number of units is the portable choice. Vulkan clamps only
where the device has `depthBiasClamp`, and applies the bias unclamped where it
has not. Bias is pipeline state on D3D12 and Vulkan and encoder state on Metal,
which `setPipeline` sets on every bind, a pipeline with none setting it back to
zero. `DepthBiasTests` pins the direction, the unit, the slope, the clamp and
the reset.

**Culling is off by default, and the front face is counter-clockwise in clip
space** — glTF's convention, spelled out under "Face culling, and which way round
front is" above. `frontFace` is there for the geometry that does not arrive in
it: a mesh wound the other way, an instance mirrored by a negative scale, or an
inside-out shape like a skybox, none of which should need its indices rewritten.

```cpp
skybox.prepare({.sampleCount = 1, .cullMode = CullMode::Back,
                .frontFace = Winding::Clockwise});
```

**Stencil is `stencil` plus a face each way.** `stencil` says the attachment
carries a stencil plane (`setStencil(true)` on the view, or
`TextureDescriptor::stencil`), and like `depth` it must match the pass: every
pipeline drawing into a stencilled attachment sets it, even one that only tests
depth. It does not turn the depth test on. `stencilFront` and `stencilBack` are
separate so a two-sided depth-fail shadow volume increments on one and
decrements on the other in a single pass; `IncrementWrap`/`DecrementWrap` keep
that count modular past 255. A face left at its defaults always passes and
writes nothing, which is what the shading pass after the volumes wants. The
comparison is against `RenderPass::setStencilReference`, and
`stencilReadMask`/`stencilWriteMask` are one pair for both faces.

Culling is pipeline state on D3D12 and encoder state on Metal. eacp hides that:
`RenderPass::setPipeline` applies both the mode and the winding on every bind, so
a pass that draws a culled mesh and then a full-screen quad gets the same picture
either way — `PipelineStateTests` covers that, and `CullModeTests` covers the
convention itself.

## Viewport, and how it differs from a scissor

`setScissorRect` clips: geometry outside the rect is thrown away, and what
survives is where it always was. `setViewport` **remaps**: clip space lands on
the rect instead of on the whole target, so the same vertices are drawn
somewhere else, at some other size.

```cpp
pass.setViewport({0.f, 0.f, width / 2.f, height});   // left pane
scene.drawFrom(leftCamera, pass);
pass.setViewport({width / 2.f, 0.f, width / 2.f, height});  // right pane
scene.drawFrom(rightCamera, pass);
pass.clearViewport();
```

That is split screen, a shadow map into one tile of an atlas, or a thumbnail —
none of which a scissor can do, because a scissor at the right-hand rect would
delete the geometry rather than move it. Both take pixels with the origin at the
top-left, like `Graphics::Rect`.

The optional `near`/`far` remap the depth a fragment writes. A viewport of
`[0.5, 1]` puts everything drawn through it behind everything drawn at the
default `[0, 1]`, whatever the geometry's own z says — which is how a layer gets
forced behind or in front of something it does not otherwise sort against.

**A rect that is empty or not wholly inside the render target is ignored**, not
clamped — the same rule `Texture::update` applies to regions, for the same
reason. A clamped scissor still shows the caller what they asked for; a clamped
viewport keeps drawing and silently squashes the picture into a rectangle nobody
chose, which looks like a bug in the caller's own maths. Neither backend forces
this: Metal accepts an out-of-target viewport happily. It is eacp's choice, and
`ViewportTests` is what holds every backend to it.

## A texture over a pixel buffer

`Device::wrapPixelBuffer` turns a camera or video frame's `CVPixelBuffer` into
a sampleable `Texture` without copying it, on macOS and iOS; every other
backend returns an invalid texture, and `Texture::update` uploads the pixels
instead. The texture takes its own reference to the buffer's surface, so the
caller may release the buffer as soon as the wrap returns. The texture itself
must outlive the work that samples it: keep it until the passes drawing it have
been flushed or submitted, as `CameraView` and `VideoView` do by flushing their
renderer before the wrapped texture goes out of scope.

## A texture shared with another process

`SharedTexture` is a BGRA8 render target whose pixels a second process maps
without a copy (`Sharing/`). The process that renders allocates it and sends it;
the process that shows it receives a `SharedTexture` over the same memory. macOS
only: elsewhere `isSupported()` is false and every object is invalid.

The showing process opens a receiver, hands its address to the child, and names
the child it accepts from:

```cpp
auto receiver = GPU::SharedTextureReceiver {
    GPU::Device::shared(),
    [&](GPU::SharedTexture texture, const GPU::SharedTextureTag& tag)
    { show(tag, std::move(texture)); }};

auto child = Processes::Process {childPath, {receiver.address()}};
receiver.acceptFrom(child.id());
```

The child connects with that address and sends each texture once:

```cpp
auto sender = GPU::SharedTextureSender {address};
auto texture = GPU::SharedTexture {GPU::Device::shared(), width, height};
sender.send(texture, {.generation = 1, .index = 0});
```

- The receiver delivers only what the accepted process id sent, checked against
  the kernel's record of the sender, and only an image of the size announced.
- `texture()` is an ordinary render target: draw into it with `beginPass`,
  `Frame::Redirect` or as an `OffscreenTarget`, and sample it anywhere.
- Nothing orders the two processes' GPU work. The child announces a frame, over
  a channel of its own, once the GPU has finished it — an `OffscreenTarget` with
  `waitsForCompletion = false` calls `onCompleted` then — and leaves that texture
  alone until the parent is done with it. Two or more textures and a swap keep
  both busy.
- A received texture stays valid after the child exits or is killed.
- An app in the macOS App Sandbox may not open a receiver: `isValid()` is then
  false.

## Rendering into a texture

A texture created with `TextureDescriptor::renderTarget` can be drawn into and
then sampled. It is a **pass on the frame you were already given**, not a frame
of its own:

```cpp
void render(Frame& frame) override
{
    {
        auto into = frame.beginPass(target, {{0.f, 0.f, 0.f, 1.f}});
        into.draw(writer);
    }

    auto pass = frame.beginPass();
    pass.draw(reader);          // reader.image = target
}
```

Passes on one command buffer are ordered by the queue, so a texture written by
an earlier one is legal to sample in a later one and neither backend needs a
fence to say so. That is the whole reason this is a pass rather than a frame:
`OffscreenTarget` — the snapshot path `View::renderToImage` rides on — blocks
until the GPU has finished, and a multi-pass effect would stall once per pass.
On Metal `waitsForCompletion = false` makes it commit and return, with
`onCompleted` called when the GPU is done. A frame begun while such frames are in
flight waits for the one `StreamingBuffers::framesInFlight` before it, whose
arenas it reuses; `View::renderNativeContentToTargetAsync` returns `Busy` instead.

A texture cannot be sampled by the same pass rendering into it. Two of them and
a swap is the answer to that, which is what a feedback buffer is made of.

The pipeline has to agree with what it draws into: `prepare(...)` takes a
`PixelFormat`, and a program targeting a texture passes
`pixelFormatFor(itsFormat)`. Neither backend takes a draw whose pipeline
disagrees with its attachment.

A pass clears to whatever colour it names, but D3D12 also wants to be told at
creation what a render target will be cleared to (its optimised clear value),
and reports every clear to anything else through the debug layer
(`CLEARRENDERTARGETVIEW_MISMATCHINGCLEARVALUE`). That is
`TextureDescriptor::clearColor`, opaque black by default like the pass's own
`clearColor`, so a target cleared to black needs nothing; one always cleared
to something else names it:

```cpp
auto texture = TextureDescriptor {};
texture.renderTarget = true;
texture.clearColor = sky;               // what its passes clear to
```

A clear to another colour still clears to it, off D3D12's fast path and with
the warning. `clearDepth` and `clearStencil` say the same for the depth buffer.
Metal, Vulkan and WebGPU have no such value and ignore all three.
`ClearValueTests` checks it against the debug layer.

### Depth

A target drawing a 3D scene needs a depth buffer, and asks for one on the same
descriptor:

```cpp
auto texture = TextureDescriptor {};
texture.renderTarget = true;
texture.depth = true;                                 // the pass gets one

auto pipeline = RenderPipelineDescriptor {};
pipeline.sampleCount = texture.sampleCount;           // 1 unless it multisamples
pipeline.depth = true;                                // the pipeline tests it
pipeline.colorFormat = pixelFormatFor(texture.format);

program.prepare(pipeline);
```

The buffer belongs to the target, is created with it and dies with it, so there
is no second lifetime to keep in step. Every pass into the texture clears it to
`RenderPassDescriptor::clearDepth` — 1, the far plane, unless it says otherwise
— and stores nothing, unless its `depthAction` keeps or resumes it.

**Reversed Z** is a clear to 0, a `GreaterEqual` test and a projection that
puts the near plane on 1 and the far one on 0, `Maths::Mat4::perspectiveReversedZ`
(whose far plane may be infinite). A float depth plane is densest near 0, and a
perspective divide crowds the distance into the last sliver of the range, so
reversing the range puts the precision where the projection took it away:

```cpp
auto projection = Maths::Mat4::perspectiveReversedZ(aspect, fovY, 0.1f);
scene.prepare({.depth = true, .depthCompare = DepthCompare::GreaterEqual});

auto descriptor = RenderPassDescriptor {};
descriptor.clearDepth = 0.f;
auto pass = frame.beginPass(target, descriptor);
```

`clearDepth` is read wherever a pass clears — `DepthAction::Clear` and `Keep`,
the drawable, a texture target and a `depthTarget` alike — and ignored by
`Resume`, as `clearStencil` is; it is a value in [0, 1]. D3D12 creates a
texture target's depth buffer with `TextureDescriptor::clearDepth` (1 unless
it says otherwise) as its optimised clear, so a reversed-Z target sets it to 0
too; a clear to another value is correct but off the fast-clear path, and the
debug layer says so. The drawable's depth buffer is always created with 1.
`DepthClearTests` covers each kind of pass and the projection end to end.

One thing a reversed or infinite projection is not for is plane extraction:
Gribb/Hartmann on it hands back a degenerate far plane, so a frustum cull keeps
a conventional, finite `perspective` of the same lens for its planes and gives
only the pipeline the reversed one.

The two flags have to agree. A pipeline that declares depth drawing into a
target that has none is a validation error on Metal and an untested draw on
D3D12 — and on Apple silicon it *appears* to work, because the tile memory is
there whether or not anything attached it. Do not read that as permission;
`Texture::hasDepth()` is what a pipeline should be built from.

With `sampleableDepth` too, a later pass reads the plane with
`setFragmentDepthTexture` and a kernel with `ComputePass::setInputDepthTexture`,
once the pass that drew it has ended with `DepthAction::Keep`. The plane has
the target's shape, so an array, cube or cube-array target's reads as one —
`depth2d_array`, `depthcube`, `depthcube_array` in MSL, `Texture2DArray<float>`,
`TextureCube<float>`, `TextureCubeArray<float>` on D3D12 (whose cube planes
were 2D-array views until the EDSL's `TextureDepthCube` needed them to be
cubes), `sampler2DArray`, `samplerCube`, `samplerCubeArray` on Vulkan — level
0 of every slice, the same on all three.

**One slice of it as a 2D depth texture** is the `...Slice` bind:

```cpp
pass.setFragmentDepthTextureSlice(shadowArray, 3, 0);        // layer 3, slot 0
pass.setVertexDepthTextureSlice(cubeTarget, 4, 1, sampler);  // +Z face
compute.setInputDepthTextureSlice(shadowArray, 1, 0);
```

The shader declares a plain `depth2d` (`Texture2D<float>`, `sampler2D`), which
is what a shader written for one shadow map at a time wants when the maps live
in one array. Slice 0 of a 2D target is the ordinary bind; a slice the plane
lacks binds nothing. Metal hands a 2D view of the slice and Vulkan a 2D image
view of the layer, each made on first use and kept; D3D12 has no `TEXTURE2D`
view past slice 0, so it binds a one-slice `TEXTURE2DARRAY` view made with the
target, which a strict driver wants declared `Texture2DArray<float>` and read
at layer 0.

A codegen shader that wants every layer in one bind declares
`Uniform<TextureDepth2DArray>` (`ShaderBuilder::depthTextureArray`), is assigned
the array target, and samples `sample(t, uv, layer)` — `depth2d_array<float>`,
`Texture2DArray<float>`, `sampler2DArray`, through the plain
`setFragmentDepthTexture` bind. A `Float` layer is rounded to the nearest even
layer everywhere (MSL `uint(rint(layer))`; D3D and Vulkan round the coordinate's
third component that way themselves), and a layer outside the array is the
caller's bug: D3D and Vulkan clamp it, Metal does not.

**Comparison sampling.** A depth texture declared with a sampling whose
`compare` is `TextureCompare::LessEqual` is a shadow map, read with
`sampleCompare(t, uv, reference)` or `sampleCompare(t, uv, layer, reference)`:
one `Float`, 1 where `reference <= stored depth` and 0 where not — so with the
receiver's own depth as the reference, lit is 1. With `TextureFilter::Linear`
the hardware filters the comparison over the 2x2 footprint, which is one PCF
tap for the price of one sample.

```cpp
struct Lit final : ShaderProgram
{
    Lit()
    {
        cascades.sampling = {TextureFilter::Linear, TextureAddressMode::Clamp,
                             TextureCompare::LessEqual};
        compile();
    }

    void define() override
    {
        // ... cascade (an Int), shadowUv and receiverDepth from the light's view
        auto lit = sampleCompare(cascades, shadowUv, cascade, receiverDepth);
        // ...
    }

    Uniform<TextureDepth2DArray> cascades;   // = the TwoDArray shadow target

    EACP_SHADER(cascades)
};
```

MSL spells it `t.sample_compare(s, uv[, uint(layer)], reference)`, HLSL
`t.SampleCmpLevelZero(samplerConfigN, uv | float3(uv, layer), reference)`
through a `SamplerComparisonState` — the level-zero form because the plane has
one level and because a PCF loop has no derivatives for `SampleCmp` — and GLSL
`texture(t, vec3(uv, reference))` or `texture(t, vec4(uv, layer, reference))`
on a `sampler2DShadow` or `sampler2DArrayShadow`. A texture declared to compare
has no plain `sample`, since GLSL's shadow types have none; the builder asserts.
The comparison is a sampling configuration like the filter and the wrap, so it
binds the way every declared sampling does; see `SAMPLERS.md`.

**A depth plane from another target.** A depth plane belongs to the first
colour target and follows its level and slice, which is no help to a pass into
one layer of an array that tests against a plain 2D depth buffer, or into a
volume, which has no depth plane at all. `RenderPassDescriptor::depthTarget`
names the render target whose plane to attach instead, and which image of it:

```cpp
auto shadow = RenderPassDescriptor {};
shadow.depthAction = DepthAction::Keep;
shadow.depthTarget = {&depthOnly, 0, 0};      // texture, level, slice

auto face = ColorTarget {&layers};
face.slice = 2;                                // colour into layer 2

auto pass = frame.beginMultiTargetPass(std::span {&face, 1}, shadow);
```

The depth target is a render target with depth, single-sampled (and so then is
the pass), with that level the pass's size; a layered pass covers its
`layerCount` slices of it from `slice`. Anything else is refused like a
mismatched colour target. It is also how a pass takes an array target's own
plane at another slice than its colour's. A later pass samples the plane
through the depth target, whole or a slice at a time.

### Depth without a fragment stage

A depth prepass, a shadow map or an occluder pass runs no fragment shader at
all. A source whose fragment entry is empty builds a vertex-only library, and a
pipeline over it has a vertex stage alone:

```cpp
auto library = device.makeShaderLibrary(
    ShaderSource::msl(source).withVertex("vertexMain").withFragment({}));

auto pipeline = RenderPipelineDescriptor {};
pipeline.library = &library;
pipeline.depth = true;
pipeline.colorFormat = pixelFormatFor(texture.format);
```

It writes depth and stencil and nothing else: Metal's `fragmentFunction` is
nil, D3D12's `PS` is empty and Vulkan's pipeline has one stage, and on all
three every colour attachment's write mask is forced to none. Depth is a plane
of a colour target, so the pass still has that target and the pipeline still
names its format; it is left as the pass's load found it. A named fragment
entry the source does not have is still an invalid library or pipeline, as
before.

### Multisampling a target

`TextureDescriptor::sampleCount` above 1 grows a multisampled colour texture
beside the target: the pass renders into that one and resolves into the target
at the end of *every* pass, so what a shader samples, what `read()` reads and
what a blit copies is always the resolved picture.

```cpp
auto texture = TextureDescriptor {};
texture.renderTarget = true;
texture.stencil = true;                  // the depth buffer comes at the same count
texture.sampleCount = 4;

auto target = Device::shared().makeTexture(texture);   // invalid if 4 is refused
```

Three things follow from it and are worth knowing before reaching for it.

The count has to reach every pipeline that draws there —
`RenderPipelineDescriptor::sampleCount = target.sampleCount()` — and both
backends reject a draw where the two disagree.

A count the device cannot render at makes the texture **invalid** rather than
quietly dropping to 1, since a silent drop would leave every pipeline compiled
against a number the pass does not have. `Device::supportsSampleCount()` is how
to pick one before building anything.

The samples are *kept* as well as resolved, so a pass that does not clear loads
the multisampled attachment back rather than the flattened picture — which is
what makes a suspended pass (`DepthAction::Resume`) and a mid-frame copy of the
target work at 4 samples the same way they do at 1. `sampleableDepth` costs a
second depth buffer here: the shaders eacp generates declare a `depth2d`, so the
depth plane is resolved into a single-sampled twin and that is what
`setFragmentDepthTexture` binds. The twin holds each pixel's first sample on
every backend, which with the standard 4-sample pattern lies at (0.375, 0.125)
in the pixel, not at its centre.

### Several targets at once

`Frame::beginMultiTargetPass` renders into up to `maxColorAttachments` (8)
textures in one pass — a G-buffer, an OIT accumulation pair — each target its
own attachment, with its own clear:

```cpp
const ColorTarget targets[] = {
    {&albedo, {0.f, 0.f, 0.f, 1.f}},
    {&normals, {0.5f, 0.5f, 1.f, 0.f}},
    {&history, {}, false},                 // loads what was there
};

auto pass = frame.beginMultiTargetPass(targets, {.label = "gbuffer"});
```

The overload over `std::span<const Texture* const>` clears every target as the
descriptor says, one colour for all. Every target must be a render target, and
all must share a size and a sample count; anything else, one image of a texture
named twice, or more than eight is refused with a trace and the pass records
nothing. Depth, stencil and multisampling are the first target's, as for one
target, unless `RenderPassDescriptor::depthTarget` names another (see "Depth");
every multisampled target resolves into itself as the pass ends. A Vulkan
device offering fewer attachments than asked for refuses the pass too.

One texture may be two targets of a pass when they name different images of it
(see the next section): two layers of an array — a deferred renderer's
G-buffer kept in one — two faces of a cube, two images of a volume, or runs of
slices that do not meet. The same image twice, or two runs sharing a slice, is
refused, and so is a multisampled texture twice, having one image. Metal
attaches each image of the one texture, D3D12 binds an RTV per image, and
Vulkan puts two views of the one image in the rendering info or framebuffer,
the layout tracker moving the image once.

The pipeline describes attachment 0 with the fields it always had
(`colorFormat`, `blendMode`/`blend`, `colorWriteMask`) and attachments 1 and up
in `extraColorTargets`, a `ColorTargetState` each — format, blend and write mask
per attachment, so one attachment can accumulate while the next replaces
(independent blend; on Vulkan a device without `independentBlend` refuses a
pipeline whose attachments differ). The fragment shader writes one output per
attachment: `[[color(n)]]` members of a returned struct in MSL, `SV_Target<n>`
in HLSL, `layout(location = n) out` in GLSL, `@location(n)` in WGSL.

The shader EDSL writes them with `setFragment(target, value)` (on a
`ShaderBuilder`, `fragment(target, value)`); `setFragment(color)` is target 0,
as it always was:

```cpp
struct GBuffer final : GPU::ShaderProgram
{
    Uniform<UInt> objectId;
    EACP_SHADER(objectId)

    GBuffer() { compile(); }

    void define() override
    {
        auto position = vertexInput(&Vertex::position);
        auto normal = varying(vertexInput(&Vertex::normal));

        setPosition(float4(position, 1.f));
        setFragment(float4(0.8f, 0.6f, 0.4f, 1.f));          // albedo, RGBA8Unorm
        setFragment(1, float4(normalize(normal), 0.f));      // normal, RGBA16Float
        setFragment(2, objectId);                            // id, R32Uint
    }
};

auto descriptor = RenderPipelineDescriptor {.colorFormat = PixelFormat::RGBA8Unorm};
descriptor.extraColorTargets.add({.format = PixelFormat::RGBA16Float});
descriptor.extraColorTargets.add({.format = PixelFormat::R32Uint});
gbuffer.prepare(descriptor);
```

A target is 0 to `maxColorAttachments - 1`, and its value one to four
components of float, int or uint - a `Float` to `Float4` into a float or
normalized attachment, a `UInt` or `Int` vector into an integer one of that
signedness; a `Bool`, a `Half` or a matrix is refused at compile time. Each is
declared in its own type, so the id above is a `uint` at `[[color(2)]]`, a
`uint` at `SV_Target2`, a `layout(location = 2) out uint` and a `u32` at
`@location(2)`. A target the fragment leaves unwritten keeps what the pass
loaded or cleared, and an early `returnEarly()` writes every target as it
stands there. A single `Float4` at target 0 is still returned bare; anything
more makes the return a `FragmentOut` struct, the depth and the sample mask
joining it when set.

### A level, a slice, or several layers at once

A `ColorTarget` also names which image of its texture the pass draws into:
`level` is the mip, `slice` the layer, the cube face (`layer * 6 + face` on a
cube array) or, on a volume, the z of that level. The pass is that level's size
— `targetWidth()` says so — and the target's depth buffer is attached at the
same level and slice, so a cube's caller-sized chain, a shadow map array or a
volume is rendered one image at a time:

```cpp
auto face = ColorTarget {&environment};    // a Cube with mipLevels and depth
face.level = 2;
face.slice = 4;                            // +Z

auto pass = frame.beginMultiTargetPass(std::span {&face, 1});
```

`layerCount` above 1 is layered rendering: one pass covers that many slices
from `slice`, and the vertex shader picks the layer of each primitive —
`[[render_target_array_index]]` in MSL, `SV_RenderTargetArrayIndex` in HLSL,
`gl_Layer` in GLSL (`GL_ARB_shader_viewport_layer_array`) — counting from
`slice`, so the same shader fills any run. A primitive that writes none lands in
the first. `Device::supportsLayeredRendering()` says whether a vertex shader
may write the index: every Mac and Apple5 on Metal, D3D12's
`VPAndRTArrayIndexFromAnyShaderFeedingRasterizerSupportedWithoutGSEmulation`,
Vulkan's `shaderOutputLayer` on the core floor and
`VK_EXT_shader_viewport_index_layer` below it, each enabled where offered.

Every target of one pass takes the same `layerCount`, and the sizes compared
across targets are their levels' sizes. A level, a slice or a run the texture
lacks is refused like a mismatched size, and so is a run on a volume that does
not start at z 0. A volume may now be a render target, without depth: no API
has a 3D depth buffer. A multisampled target has the one level and slice.

Metal attaches the level, slice or depth plane directly and a run through a 2D
array view of it; D3D12 makes an RTV and a DSV per image or run the first time a
pass names it, a `TEXTURE3D` RTV on a volume; Vulkan a 2D or 2D array view of
the image and of its depth companion (a volume is created
`2D_ARRAY_COMPATIBLE`), with `layerCount` on the rendering info and the
framebuffer. A pass rendering into one level while sampling another of the
same texture is not supported: D3D12 and Vulkan track a texture's state and
layout whole rather than per level, so a downscale chain built from passes goes
through a second texture, or runs as kernels (below); a plain filtered chain is
`Frame::generateMipmaps` (see "Mipmaps").

### Redirecting a frame

A renderer written for a `GPUView` finds its target through the frame —
`beginPass()` with no texture, `pixelSize()`, `logicalSize()` — and so draws
only into a drawable. `Frame::Redirect` points the frame's own target at a
texture for as long as it lives, and that same code then renders into the
texture, on the frame's command buffer and in order with everything else the
frame records:

```cpp
void render(Frame& frame) override
{
    {
        auto redirect = Frame::Redirect {frame, panelTexture, backingScale, "panel"};
        drawPanel(frame);      // written against a drawable, unchanged
    }

    auto pass = frame.beginPass();
    pass.draw(compositor);     // samples panelTexture
}
```

While it is in force:

| Call | Answers |
| --- | --- |
| `beginPass(descriptor)` | `beginPass(target, descriptor)` |
| `pixelSize()` | the target's size |
| `backingScale()` | the scale the redirect was given |
| `logicalSize()` | the two above divided |
| `drawableFormat()` | the target's format |
| `copyDrawable(texture)` | a texture-to-texture copy of the target, with no `setReadableDrawable` needed |
| `isValid()` | the recording is open and the target is a valid render target |
| `isRedirected()` | true |

Nothing else changes. `beginPass` on a named texture or on several targets,
`beginCompute`, the copies, `generateMipmaps`, `flush()`, the frame's timings
and `Device::frameIndex` are the frame's as they always are, so a compute pass
the redirected code dispatches feeds its redirected pass exactly as it would
have fed the drawable, and the passes after the scope see what it drew. The
drawable is untouched while a redirect is in force, and nothing presents the
target: it is a texture like any other once the scope ends.

The target is a single-level 2D render target. Its depth, stencil and sample
count are the pass's, exactly as for `beginPass(texture)`, so a pipeline drawing
there is built against the texture's — and above one sample the pass resolves
into it as it ends, so what is sampled afterwards is the resolved picture
("Multisampling a target"). A texture that is not a render target leaves the
frame `isValid()` false.

**A redirect begins and ends with no pass open**, the rule `beginCompute` and
`flush` already state: a pass is bound to the target it began on, and one
spanning the scope would draw into the wrong one on either side. Redirects
nest, each restoring the target and scale before it, and a `flush()` inside one
flushes the whole frame, not the redirected part.

A fourth argument, a timing label, times every pass begun under the redirect —
compute and texture passes included, labelled or not — in
`Device::lastFrameTimings()`: an unlabelled pass as the label itself, a
labelled one as `label/its own`, so one redirected renderer's share of a frame
is the passes whose label starts with its own. Empty, the default, leaves
passes as they are, which is also what an inner redirect with no label does to
the passes under it. The label is a `string_view` and has to outlive the
redirect, and the passes count against the frame's
`GpuTimestamps::maxTimedPasses` like any others ("Timing a pass").

It is a scope rather than a second frame on purpose. A nested `Frame` would
take a command buffer of its own, flush the outer one to begin and present or
wait to end ("Several views in one render"); a redirect is a target, a scale
and a timing scope swapped on the frame that was already open. It is what
`UI::GPUComponent` renders through — the host's one frame, pointed at each
component's texture in turn
(`Lib/eacp/UI/README.md`). The logic is all in `Frame.cpp`; each backend only
implements the native halves (`nativePixelSize`, `beginNativePass`,
`nativeDrawableFormat`, `copyNativeDrawable`, `isNativeValid`).
`Tests/GPU/FrameRedirectTests.cpp` (`FrameRedirect/`) runs it on every backend.

## Compute

A kernel is a `ComputeProgram`: storage buffers and uniforms as members, the
body in `define()`, dispatched over one index per element. Two places take one.

The grid comes from what the body asks for. `threadId()` gives a single index
and is dispatched with `dispatch(count)`, in groups of 64; `threadPosition()`
gives an `x` and a `y` and is dispatched with `dispatch(width, height)`, in 8×8
groups; `threadPosition3()` adds a `z` and is dispatched with
`dispatch(width, height, depth)`, in 4×4×4 groups — what anything natively
indexed by three numbers wants, an attention score by (key, query, head) among
them, rather than a third axis folded into a row on the host. A kernel takes one
of the three — the generated entry point has one shape — and every extent is
bounds-checked for you, so a grid that is not a multiple of the group is safe to
dispatch.

`threadId2()` and `threadId3()` are those same two positions as one value — a
`UInt2` and a `UInt3` that swizzle, compare and compute like any other vector
handle — with `localId2()`/`localId3()` and `groupId2()`/`groupId3()` beside
`localId()` and `groupId()` on the same terms. Either spelling of a rank fixes
it, so `threadId2()` and `threadPosition()` sit in one kernel and a 2D index
next to a 3D one still does not.

```cpp
void define() override
{
    auto p = threadPosition();
    write(output, p.y * stride + p.x, toFloat(p.x));
}

pass.dispatch(kernel, width, height);
```

### The group a kernel is dispatched in

Those three shapes are the defaults, not the only ones. A kernel that wants a
different group says so before `compile()`, by handing a `ThreadGroupShape` to
the base constructor, and everything downstream follows it: the emitted
`[numthreads(...)]` and `layout(local_size_...)`, and the threadgroup the pass
dispatches in.

```cpp
struct RowSum final : ComputeProgram
{
    RowSum() : ComputeProgram({256}) { compile(); }

    void define() override
    {
        auto lane = localId();                     // now runs to 256
        auto scratch = shared<Float>(groupShape().x);
        ...
    }
};
```

`{256}` is a 1D group of 256; `{16, 16}` is the 2D group a tiled product wants;
a third number is the depth. `ComputeProgram()` — the constructor everything
here used until now — keeps the stock shape, so a kernel that says nothing is
dispatched exactly as before, and `ComputePass::threadGroupWidth`,
`threadGroupSize2D` and `threadGroupSize3D` still spell what "nothing" means.

`groupShape()` is the shape this kernel really has, and is what a shared tile
and a lane's stride are sized against. Read it inside `define()` **after** the
body has asked for its thread index: a kernel that named no shape resolves one
from its rank, and the rank is what `threadId()` or `threadPosition()` fixes.

Wider is not automatically faster. A group-per-row sum over 1500 floats runs
1.7× *slower* at 256 lanes than at 64 when there are 1500 rows to sum, because
64 lanes already saturate memory bandwidth and the extra lanes only add barriers
— and 1.4× faster at 32 rows, where there is not enough work to fill the machine
and a wider group is what hides the latency. It is a knob to measure, not one to
turn up.

The group is also a device limit: Metal reports `maxTotalThreadsPerThreadgroup`
per pipeline, and a kernel asking for more than that is reported at `prepare()`
rather than dispatching nothing.

`Device::makeCommandBuffer()` is the off-screen path — compute with no frame
around it. `commit()` submits and waits; `commitAsync()` submits and returns a
`Threads::Async<void>` that resolves once the GPU is done:

```cpp
auto commands = device.makeCommandBuffer();

{
    auto pass = commands.beginCompute();
    pass.dispatch(kernel, count);
}

commands.commitAsync().then([&] { /* output is ready */ });
// ...the CPU carries on here, while the kernel runs
```

Nothing about correctness changes between the two. `Buffer::read()` orders
behind the submission itself, so a read before the `Async` resolves is still
right — it just waits by hand for what the overlap was there to avoid.

### Waiting for one command buffer

What `Buffer::read()` waits for is the *newest* submission, and so for every
earlier one too. That is the right default — the buffer has no way to know
which submission wrote the bytes being asked for — and it is exactly wrong for
a loop that keeps more than one command buffer in flight: step k's result
cannot be read while step k+1 is running, because the read waits for both.

`wait()` is the scoped version. It blocks until *this* command buffer's work
has finished and for nothing submitted after it, returns at once when the work
has already landed, and does nothing at all on a buffer that was never
committed. `isComplete()` asks the same question without blocking.
`CommandBuffer::read()` is `Buffer::read()` scoped the same way: that wait, and
then the copy.

```cpp
commands.submit();                        // no wait, nothing to resolve
commands.wait();                          // this buffer only
commands.read(output, values.data(), bytes);
```

`submit()` is the third way to hand work over, beside `commit()` and
`commitAsync()`. The `Async` the latter returns settles on the message thread,
so a loop that blocks in `wait()` and never gives that thread a turn would
never see it resolve; `submit()` is that submission with the completion half
left to `wait()`. All three are the same submission, and a second one on the
same command buffer does nothing whichever was used.

Which is what a pipelined loop of small steps is built out of — record and
submit step k+1 while step k is still running on the GPU, then wait for step k
and read it:

```cpp
// Two in the air at a time: one running, one being recorded. A CommandBuffer
// is neither copyable nor movable, so the ring holds them in place.
std::optional<CommandBuffer> inFlight[2];

for (auto step = 0; step < stepCount; ++step)
{
    auto& commands = inFlight[step % 2].emplace(device);

    {
        kernel.step = (unsigned) step;
        auto pass = commands.beginCompute();
        pass.dispatch(kernel, count);
    }

    commands.submit();

    // One behind: the CPU has recorded and submitted step k+1 before it asks
    // the GPU for step k, so the two overlap instead of taking turns.
    if (step > 0)
        inFlight[(step - 1) % 2]->read(state, &results[step - 1], sizeof(float));
}
```

Command buffers on one queue run in the order they were submitted, so step k+1
reads what step k wrote without anything being said about it — the dependency
is the queue's, not the caller's. A command buffer whose work is still running
may be destroyed; what may not happen is reading its output without a `wait()`
or a `read()` of its own first.

The scoped read is a memcpy after the wait on Metal, where a storage buffer is
CPU-visible. On D3D12 and Vulkan the copy out of a device-heap buffer is itself
a submission, which the in-order queue puts behind whatever was submitted in
between, so the wait is scoped there and the copy is not. It is still the right
call — it is the only shape a readback has on those backends — but a loop that
reads every step will overlap less there than it does here.

`Frame::beginCompute()` is the other one: a compute pass on the frame's own
command buffer, ordered with its render passes the way two render passes are.
That is what lets a kernel's output feed the draw that consumes it, with the
data never reaching the CPU:

```cpp
void render(Frame& frame) override
{
    {
        auto compute = frame.beginCompute();
        compute.dispatch(integrate, particleCount);   // writes `state`
    }

    auto pass = frame.beginPass();
    draw.setInstanceBuffer(1, state, particleCount);  // reads the same buffer
    pass.drawInstanced(draw, particleCount);
}
```

`setInstanceBuffer` is `setInstances`' counterpart for data the program does not
own: the bytes a kernel wrote as a flat float array are read by the vertex stage
at the per-instance stride `instanceInput()` declared. One buffer, two views of
it, no copy.

**Within one pass, the dispatches are ordered.** Every dispatch sees the writes
of every dispatch recorded before it in the same pass, on all three backends, so
a chain of stages is a chain of `dispatch` calls and does not need a pass each.
Between passes the ordering is the queue's, which is the same promise a second
time.

### Dispatches that overlap

That ordering is not free: a dispatch waits for the one before it to drain even
when the two share nothing, and for a stage whose grid is a few hundred threads
the wait is most of what the stage costs. A chain of sixty small kernels pays it
sixty times.

`DispatchOrder::Concurrent` lifts it, and `ComputePass::barrier()` puts it back
exactly where one stage does read what another wrote:

```cpp
auto pass = commands.beginCompute("attention", DispatchOrder::Concurrent);

for (auto head = 0; head < heads; ++head)
{
    scores.output = BufferRange {&allScores, head * stride, stride};
    pass.dispatch(scores, keys);       // the heads share nothing
}

pass.barrier();                        // every score is written before...
pass.dispatch(combine, width);         // ...anything reads one
```

Everything recorded before a `barrier()` completes — its buffer and texture
writes visible — before anything recorded after it begins. A `barrier()` after
every dispatch is the serial pass again and measurably slower than one, so this
is worth reaching for where there is real independence and not otherwise.

The end of the pass is a barrier of its own: what the next pass, a `fill` or a
`Buffer::read` sees from a serial pass, it sees from a concurrent one.
`barrier()` in a serial pass is a no-op, so a chain can be written once and
switched between the two by its argument alone. `Frame::beginCompute` takes the
same second argument and means the same thing by it, and an unlabelled pass
spells the label it is not giving: `beginCompute({}, DispatchOrder::Concurrent)`.

This is not the `barrier()` a kernel body calls. That one is inside a single
dispatch, across the threads of one group — see **Threadgroup memory** below.

### One dispatch, submitted again and again

A block-based process runs the same kernel over the same buffers at the same
size, thousands of times, with only the bytes and a few uniforms changing. A
`CommandBuffer` and a `ComputePass` per block set all of that up again each
time. `PreparedCompute` sets it up once, and each `submit()` after that is one
dispatch in which eacp allocates nothing:

```cpp
kernel.input = source;
kernel.output = destination;
kernel.prepare(device);

auto prepared = PreparedCompute {device, kernel, frames};
auto input = prepared.inputBytes(kernel.input);
auto output = prepared.outputBytes(kernel.output);

while (auto* block = nextBlock())
{
    std::memcpy(input.data(), block->samples, input.getSize());
    kernel.gain = block->gain;

    if (!prepared.submit())
        break;

    while (!prepared.isComplete())
        std::this_thread::yield();

    if (!prepared.failed())
        std::memcpy(block->samples, output.data(), output.getSize());
}
```

The constructor captures the pipeline, the buffer bindings and the size, given
as one, two or three extents to match the kernel's thread index. Assigning
another buffer to a member afterwards changes nothing here. The captured
buffers are kept alive, so the `Buffer`s may go first; the device and the
kernel must outlive the object. The uniforms are the part that is read again,
at every `submit()`.

`inputBytes()` and `outputBytes()` are the GPU's own bytes behind a member, as
much of the buffer as its `BufferRange` covers, with no copy in between. They
stay valid as long as the `PreparedCompute` does, and may be touched only while
`isComplete()` is true. Each is empty for a member of the other kind, so a
buffer a kernel rewrites in place has an `outputBytes()`, which is read-only,
and no `inputBytes()`.

One submission is in flight at a time. `submit()` returns false, having done
nothing, while the previous one is still running; overlapping blocks take a
`PreparedCompute` and a set of buffers each. `isComplete()` never blocks,
`failed()` says whether the last submission ended in a GPU error, and `wait()`
blocks, as the destructor does when something is still in flight.

Only Metal has it so far: `PreparedCompute::isSupported(device)` is false on
every other backend. A kernel that binds a texture, or anything else that is
not a buffer or a uniform, is refused, as is one that is not prepared or has a
buffer member with nothing assigned. A refusal logs its reason and leaves
`isValid()` and every `submit()` false; the ordinary pass is the fallback.

It belongs to the `Device`'s thread like everything else made from one, so a
worker makes a `Device` of its own and builds the kernel, the buffers and the
`PreparedCompute` from that. `submit()` drains its own autorelease pool, so the
worker's loop needs none for it.

**What is realtime about it is eacp's half.** Construction allocates. After it,
`submit()` allocates nothing of eacp's own, takes no eacp lock and logs
nothing; `Realtime/preparedSubmissionAllocatesNothingOfItsOwn` and its worker
thread sibling check the allocations. Metal still allocates on every
submission. On a Mac Studio M4 Max under macOS 27, a block costs the submitting
thread 8 heap operations, allocations and frees together, all of them Metal's:
the command buffer, its encoder and two driver structures. The ordinary path
costs 13 in the same test, 4 of them eacp's, and 4 more once the Metal objects
it leaves to the autorelease pool are freed.

So a `PreparedCompute` is **not** something to call from an audio callback. It
is for a dedicated thread that owns its `Device` and exchanges blocks with the
audio thread through memory both can see. `RealtimeCompute`, in the next
section, is that thread and that exchange. To run the kernel itself inside the
callback, use the CPU executor: **Running a kernel on the CPU** below, and
**The realtime contract** in it.

Nor is it measurably faster than the ordinary path; the allocations it leaves
out are what it is for. On that same machine, busy with other builds
throughout, a trivial kernel took a realtime-priority thread about 80 to 95 µs
at the median to write, submit, wait for and read, back to back. Paced at the
block period of 48 kHz audio it took about 105 to 150 µs for 64 and 128
frames, and about 0.1 to 0.6 ms, varying from run to run, for 256 and 512,
which would fit a GPU powering down between bursts but was not traced to it.
The 99.9th percentile was typically 0.2 to 0.8 ms. The worst round trip was
about 1.3 ms at 64 frames, barely inside that block's 1.33 ms, and 3.4 ms at
512; none of about 250,000 outlasted its block period.
`GPUComputeLatencyBench` (`Tests/GPU`) measures both paths on the machine at
hand.

### A kernel behind an audio callback

`RealtimeCompute<Kernel, Parameters>` runs a kernel on the GPU for a caller that
may not allocate, lock or wait. A worker thread owns a `Device` of its own, the
kernel and its buffers; the audio thread calls `process()`, which copies the
block to the worker and copies out a result:

```cpp
struct GainParameters
{
    float gain = 1.f;
};

using GainCompute = RealtimeCompute<GainKernel, GainParameters>;

auto bytes = frames * (int) sizeof(float);

auto options = RealtimeComputeOptions {.count = frames};
options.handOff.inputBytes = bytes;
options.handOff.outputBytes = bytes;
options.handOff.thread.realtime =
    Threads::RealtimeOptions::forAudio(frames, sampleRate);
options.cpuOnMiss = true;

auto setup = GainCompute::Setup {
    .makeBuffers =
        [bytes](RealtimeComputeBuffers& buffers, GainKernel& kernel)
    {
        kernel.input = buffers.make(bytes);
        kernel.output = buffers.make(bytes);
    },
    .setParameters = [](GainKernel& kernel, const GainParameters& parameters)
    { kernel.gain = parameters.gain; },
    .input = &GainKernel::input,
    .output = &GainKernel::output};

auto compute = GainCompute {options, setup};

// In the audio callback, with the block as Span<std::uint8_t>
compute.process(block, GainParameters {gain}, block);
```

The worker uses a `PreparedCompute` where there is one, which is Metal, and an
ordinary compute pass elsewhere or when the kernel is refused one;
`isPrepared()` says which. `Parameters` is any trivially copyable,
default-constructible struct, and travels with its block. The block size is
fixed: `inputBytes` and `outputBytes` must each be exactly what the kernel's
member covers.

**Latency.** With `handOff.latencyBlocks` at 1, the default, the result due in
each call is the previous block's, and with `handOff.deadline` at zero, also the
default, the call never waits for it. With `latencyBlocks` at 0 it is that same
call's block, and `process()` spins for it up to `deadline`, which has to be set
for the GPU to have any time to answer. The first `latencyBlocks` calls have no
block due and give zeros.

**Misses.** When the due block has no result, `process()` returns
`HandOffResult::Missed` and `handOff.onMiss` fills the output: `RepeatLast` (the
default) with the last fresh output, `Silence` with zeros, `Fallback` with what
`handOff.fallback` writes for the due block, inside `process()`. `cpuOnMiss`
replaces that policy with the same kernel run on the due block by a
`CpuCompute::Executor`, also inside `process()`, so the callback has to have
time for it. It answers while the GPU starts, too, and when the setup is
refused. A kernel that binds buffers besides the input and the output needs host
memory for them from `Setup::bindHostBuffers`. If the CPU cannot run the kernel,
the reason is logged, `isCpuFallbackActive()` is false and `onMiss` stays in
force.

**Threads.** Construct and destroy it off the audio thread: both allocate or
free, and the destructor waits for the block the worker is on. `process()` is
for one realtime thread at a time. The queries are for any thread:

- `isReady()`: the worker is taking blocks. Until then the policy answers
- `isRefused()`: the setup was rejected, with the reason logged, and it will
  never be ready
- `missedBlocks()`: due blocks whose result was late, failed or dropped. Blocks
  passed in before the worker was ready are not counted, though `process()`
  returns `Missed` for them
- `droppedBlocks()`: blocks that never reached the worker because
  `handOff.capacity` were already queued
- `isWorkerRealtime()`: whether the system granted `handOff.thread.realtime`. A
  worker refused it still runs

`makeBuffers` runs once, on the worker. `setParameters` runs on the worker
before each dispatch and, with `cpuOnMiss`, on the caller's thread as well,
possibly at the same time and on a separate kernel object, so it must not
throw, allocate or lock.

**What was checked.** `RealtimeTests` runs `process()` under an allocation
checker, on macOS and Linux, the platforms that have one. The calling thread
makes no heap operation at all, not only none of eacp's: with fresh blocks from
a real GPU worker, on Metal (prepared) and on Vulkan (ordinary), and with
blocks the CPU answers. The hand-off's own cases cover each miss policy. That
the caller takes no lock comes from reading the code, not from a tool.

**Measured.** `GPUComputeLatencyBench` on a Mac Studio M4 Max (Metal, prepared
path, both threads at realtime priority, 2,000 blocks a row at 48 kHz, one run
on a machine busy with other work and one with 16 spinning threads added):

- `process()` at one block of latency costs the caller a median of 0.5 to
  0.9 µs, a 99th percentile of 0.9 to 3 µs and at worst 5.6 µs, at 64 to 512
  frames, waking the worker included; no block missed
- in same-block mode the caller waits out the round trip, a median of 0.1 to
  0.7 ms; with a deadline of half the period, 2 blocks in 2,000 missed at 64
  and at 128 frames under the added load, and none otherwise
- a worker left spinning for whole periods (`workerSpin` of two periods)
  missed anywhere from none to all of its blocks, erratically by block size,
  so the worker sleeps by default (`workerSpin` zero)

On Linux the test machine grants no realtime priority, so its figures say
nothing about a machine set up for audio: idle, 0.3 to 4.3% of blocks missed
at one block of latency, and under load most did below 512 frames.

**Limits.**

- One input buffer at most, one output buffer, and one-dimensional kernels
- With `cpuOnMiss`, the CPU and the GPU keep separate copies of any state
  buffer, so a kernel that carries state from block to block diverges after a
  block the CPU answered
- On the ordinary path a GPU error after submission is not detected: the block
  counts as fresh
- On the prepared path the worker spins until the GPU is done, with no time
  limit
- Without threads, as in the web's one-thread builds, the worker never starts
  and the miss policy, or `cpuOnMiss`, answers every block

The hand-off underneath, `Threads::RealtimeHandOff`, has no GPU in it and takes
any worker function: `Docs/Architecture.md`, "Threads/".

### What a pass recorded

`ComputePass::recorded()` is the pass's own tally: a `Recorded` of
`pipelineSets`, `dispatches` (1D, 2D and 3D alike, the program forms included),
`indirectDispatches` and `barriers`. It counts what was asked for, not what the
backend emitted — a `barrier()` in a serial pass, which records nothing, still
counts, and so does a dispatch the pass dropped for want of a pipeline — so a
chain written once and switched between the two orders counts the same either
way:

```cpp
auto pass = commands.beginCompute({}, DispatchOrder::Concurrent);
chain.recordInto(pass);

check(pass.recorded() == ComputePass::Recorded {.pipelineSets = 3,
                                                .dispatches = 3,
                                                .barriers = 2});
```

The counting is in `ComputePass.cpp`, built on every platform: each public
call bumps an integer and hands over to the backend's `encode*` half, so it is
the same number on Metal, D3D12 and Vulkan and costs a dispatch nothing worth
measuring. It is what a
test pins a net's structure with, where the alternative was faking an encoder.
`CommandBuffer` keeps no total across its passes; a test sums the passes it
began. `Tests/GPU/RecordedCountsTests.cpp` is the suite.

### In place

An elementwise stage rewrites the buffer it was handed rather than filling a
second one. The buffer is bound once, to an output slot, and the kernel reads
the element it is about to store to:

```cpp
void define() override
{
    auto i = threadId();
    auto x = output[i];

    write(output, i, 0.5f * x * (1.0f + erf(x * 0.70710678f)));
}
```

Within one thread, statements run in the order they were written, so the read
observes what the element held. Another thread's store is visible only once the
dispatch has ended, so this is for a 1:1 stage and not for one that reads its
neighbours.

Binding one `GPU::Buffer` to an input slot **and** an output slot of the same
kernel is the form that does not port: D3D12 needs the resource in a different
state for each of those two bindings, and the second bind transitions it out
from under the first. It would not read as an in-place kernel anyway — a value
read through one slot keeps its name across a store to another, so the second
use of it is the value from before the store.

### Timing a pass

A pass given a label is timed by the hardware, on a command buffer exactly as on
a frame. The numbers come off the buffer itself once the GPU has finished it —
after `commit()` or `wait()`, or after the `Async` from `commitAsync()` has
resolved:

```cpp
{
    auto pass = commands.beginCompute("attention");
    pass.dispatch(attention, count);
}

commands.commit();

for (const auto& pass: commands.timings().passes)
    log(pass.label, pass.milliseconds);
```

`timings().milliseconds` is the buffer end to end. An unlabelled pass is not
timed and does not appear, and a command buffer with no labelled pass at all
builds no timestamp resources; `supportsPassTimings()` says whether this device
can break a buffer down by pass, as `Device::supportsPassTimings()` does for a
frame.

Each pass carries two numbers, and only one of them adds up:

| Field | What it is | Sums to the frame |
| --- | --- | --- |
| `milliseconds` | the pass's share: the time it had work in flight, with any stretch shared with other timed passes split evenly between them | yes |
| `spanMilliseconds` | the start of its first stage to the end of its last, waiting included | on D3D12 and Vulkan only |

The shares of a frame's passes add up to the time at least one of them was
running on the GPU: never more than `FrameTimings::milliseconds`, and nearly all
of it when every pass is labelled, the rest being whatever the command buffer
does around them (a copy, a resolve, the gaps at either end). That makes them
the figure for a per-pass breakdown, and for a sum over some of the passes —
`UI::GPUComponent`'s own time is one.

The two differ only on Metal, and for a reason in the hardware. A tile-based GPU
starts a render pass's vertex stage as soon as it is encoded and holds its
fragment stage until the passes it depends on have finished shading, so a pass
sampled from the start of its vertex stage to the end of its fragment stage
spans everything that ran in between. Measured on an M4 Max, a frame of three
shadow passes, a 4.6 ms scene pass, nine light bloom passes each reading the one
before and a composite gives every bloom pass a span of about 4.6 ms — a column
adding up to ten frames — while their shares are about 7 µs each and the shares
sum to the frame within a microsecond. So Metal samples a render pass at all four
of its stage boundaries and counts its vertex and fragment stages as two
intervals, with the wait between them in neither; a compute pass is sampled at
its encoder's start and end, the only boundaries an encoder has. WebGPU samples
every pass at its start and end alone, so in a browser on Metal the waits stay
in the spans, and overlapping spans split them. D3D12 and
Vulkan take each pass's timestamps at two points on the command list, between
which consecutive passes do not overlap, so a share there is the pass's span.

What the share cannot do is see inside work that genuinely runs at once. Two
passes with no dependency between them — writing different targets, neither
reading the other — may be shaded side by side, and Apple's GPUs do this: a
trivial pass next to a heavy independent one stays in flight until the heavy
one is nearly done. The overlap is split evenly, which keeps the sum right and
the split a guess, so a breakdown is only as sharp as the passes are ordered.

A frame or a command buffer times its first `GpuTimestamps::maxTimedPasses`
labelled passes, which is 128 — enough to give every kernel of a net a label of
its own. Past that a pass runs exactly as it would have and is simply not
timed, so the tail is missing from the breakdown rather than the buffer being
wrong. The ceiling is a fixed pool of four samples per pass on Metal and two
timestamps per pass on D3D12, Vulkan and WebGPU, so it costs a slot 4 KB of
samples on Metal, a 258-entry query heap with its readback buffer on D3D12 and
Vulkan, and a 256-entry query set with two 2 KB buffers on WebGPU. A command
buffer pays that only once a labelled pass has asked for it.

### Zeroing a buffer

`fill` writes a byte over a whole buffer or over a range of one, on the GPU:

```cpp
commands.fill(cache);                                        // zeroed
commands.fill(BufferRange {&cache, rowBytes * step, rowBytes}, 0xff);
```

It is recorded on the command buffer like a pass, and ordered like one: a kernel
dispatched after the fill reads what the fill wrote, and a fill after a kernel
overwrites what the kernel wrote. The offset and the length must be multiples of
4, and no pass may be open. Nothing reaches the host, which is the point — a
cache re-zeroed between passes used to be an upload of zeros per pass.

### Part of a buffer

A storage-buffer member takes a `BufferRange` as readily as a whole `Buffer`,
and so do `ComputePass::setInputBuffer` and `setOutputBuffer`. The kernel's
element zero is the element at the offset, so one allocation can be written a
row at a time:

```cpp
kernel.keys = BufferRange {&cache, rowBytes * step, rowBytes};
pass.dispatch(kernel, rowElements);     // writes cache[step], leaves the rest
```

The offset must be a multiple of `Device::storageBufferOffsetAlignment()` — four
on Metal and D3D12, which take any word-aligned offset, and the device's own
limit on Vulkan, where the offset goes into a descriptor (16 on Mesa's lavapipe,
up to 256 by the spec). So a row a kernel is bound over is rounded to that
rather than to the element size:

```cpp
const auto stride = Device::shared().storageBufferOffsetAlignment();
kernel.keys = BufferRange {&cache, row * stride, stride};
```

`range.bytes` is not enforced: what stops a kernel short is the count passed to
`dispatch`. A range that names no buffer, starts off that grid, or starts at or
past its buffer's end, binds nothing.

The render side takes a range wherever the compute side does:
`RenderPass::setVertexBuffer` and `drawIndexed` over the geometry, which want
only a word-aligned offset, and `setVertexStorageBuffer` and
`setFragmentStorageBuffer` over the buffer a stage subscripts, which want the
device's alignment like a kernel's slot — the latter being what a
`Uniform<InputBuffer>` on a `ShaderProgram` binds through. A draw handed an
unbindable index range draws nothing.

### Byte counts are 64-bit

Every byte count and offset on the buffer API is a `std::int64_t` —
`Buffer::size()`, the constructor's count, `read` and `update`, `BufferRange`'s
`offset` and `bytes`, `Device::makeBuffer`, `CommandBuffer::read`,
`ComputePass::setBytes` and the indirect-dispatch offset. A single buffer is
routinely past what an `int` holds: a language model's weight shard is
gigabytes, and a batch of logits reaches two of them at a few thousand rows, at
which point an `int` count wrapped silently and allocated something small and
negative instead of failing.

Signed rather than `std::size_t`, so a negative offset arriving from a caller's
own arithmetic stays negative and the guards that reject it keep working, and so
that mixing a count with the `int` element counts the rest of the API uses needs
no cast in either direction. Shader-side indexing is untouched and stays 32-bit:
what is wide is the host's description of the allocation, not the index a thread
computes.

Most call sites need no change — a `sizeof` or an `int` widens on its own. What
does need one is a count read back *out*: `int bytes = buffer.size();` narrows
where `auto` does not.

### A buffer over memory you already have

`Device::makeBufferOverMemory` takes an `ExternalMemory` — a pointer, a length
and a callback — and makes a buffer over those bytes rather than a copy of them:

```cpp
auto mapped = std::make_shared<MemoryMappedFile>(FilePath {weightsFile});

auto weights = device.makeBufferOverMemory(
    {const_cast<std::uint8_t*>(mapped->bytes().data()),
     (std::int64_t) mapped->size(),
     [mapped] {}},                       // holds the mapping open
    BufferUsage::Storage);

kernel.layer = BufferRange {&weights, tensor.offset, tensor.bytes};
```

That is what it is for: one mapping of a large file becomes one buffer, every
tensor in it a `BufferRange`, and the pages arrive from the page cache as the
GPU first touches them. The address must sit on `Buffer::memoryPageSize()`,
which a mapping of a whole file already does; the length may be anything, and
`size()` reports the count given rather than the page it is rounded up to
underneath. `Buffer::isPageAligned` answers the contract before the call, and a
descriptor that fails it makes an invalid `Buffer` rather than a quietly copied
one on every backend — so a call site written on one is one the others take.

`Buffer::canAdoptMemory(device)` says which of the two actually happened. True
on Metal, where a shared-storage `MTLBuffer` is built straight over the host
pages, so the caller and the GPU look at the same bytes in both directions and
nothing is copied; the callback then runs when the buffer is destroyed. False on
D3D12 and Vulkan, whose device heaps are not host memory: the same call copies,
and the callback runs as soon as the copy has been taken. Worth asking before
mapping a file the size of a model, since where it is false the bytes are paid
for twice.

### Writing a buffer the GPU may be reading

`Buffer::update` is ordered after everything submitted to the device before the
call, the same way `read` is: a kernel still writing those bytes has finished
before the host's arrive, and the host's are the ones that stay. The wait is
paid only where the write is a bare memcpy into memory the GPU can see — on
Metal, whose buffers are all shared storage, and on a host-mapped
`BufferStorage::Streaming` buffer anywhere. A device-storage write on D3D12 and
Vulkan is a copy recorded into the command stream, which the stream itself
orders, and waits for nothing.

**That wait is new**, and it is a cost every existing caller now pays: an update
that used to be a bare memcpy on Metal is a memcpy behind a wait for the newest
submission. Code that was already right by construction gets its old cost back
by asking for the unordered call by name — which is what `StreamingBuffers`,
`GPUWidgets`' coverage batch and the `Apps/GPU` samples in this tree were
changed to do.

`Buffer::updateUnordered` is that write with the wait given up, the caller
saying instead that no work the GPU still has in hand touches those bytes. There
are two ways to be able to say it. One is the frame loop: a renderer rewriting
its geometry every tick cannot stop in the middle of a frame to wait for the
newest submission — that is the CPU and the GPU taking turns rather than
overlapping — so it buys the ordering another way. `StreamingBuffers` is that
other way, and never hands out bytes from an arena a frame still in flight was
drawn from, which is why its own writes go through the unordered call. The other
is a caller that has ordered by hand and knows more than a `Buffer` can: it
waited on the command buffer that wrote those bytes, or read them back, or is a
step-by-step loop where the writer finished long ago and only a later, unrelated
submission is still running.

`CommandBuffer::update` is that second case with the wait built in and scoped to
one command buffer — `Buffer::update`'s sibling exactly as `CommandBuffer::read`
is `Buffer::read`'s. It waits for *this* command buffer and then writes, so a
loop keeping two in flight can overwrite step k's buffer without draining step
k+1:

```cpp
commands.submit();                             // step k
trailing.submit();                             // step k+1, still running

commands.update(state, patch.data(), bytes);   // waits for step k alone
```

Where the writer is known, that is the better call than either of the two on
`Buffer`.

### Data rewritten every frame

`StreamingBuffers` keeps one arena per frame that may be in flight
(`framesInFlight`, three) and hands out slices of the current frame's arena:

```cpp
StreamingBuffers vertices {BufferUsage::Vertex};

auto range = vertices.write(points.data(), bytes);   // valid for 3 frames
pass.setVertexBuffer(range);
```

Several writes in one frame get several slices, each starting on a
256-byte `alignment` boundary, so a batching renderer flushing many times a
frame never writes over geometry an earlier draw has not consumed. An arena is
reused only once the frame that filled it can no longer be on the GPU, which
`Frame` decides through the device's frame counter: there is no `advance()` to
call. Arenas grow on demand and never shrink; once every pool is warm,
`bufferCount()` is `framesInFlight` and steady state allocates nothing (a
change of load settles two periods later). Work submitted outside a `Frame` —
a lone `CommandBuffer` — stays on one pool, so it wants a plain `Buffer`.

The arenas are `BufferStorage::Streaming`: a write is a memcpy into memory the
GPU reads in place, with nothing recorded. That storage is only safe for a
writer that, like `StreamingBuffers`, never rewrites bytes a frame in flight
still reads. A `Storage` buffer gets device storage whatever is asked.

`RetainedBuffers` (typed: `RetainedInstances<T>`) is the other side: elements
kept on the GPU across frames in runs that stay put. `write` marks dirty only
the elements whose bytes changed and returns how many did; `sync()` brings this
frame's buffer up to date by uploading only the runs written since it was last
synced, a run bridging up to `bridgedGap` unchanged elements. There is one
buffer per frame in flight, so one change costs an upload on each of the next
`framesInFlight` frames and then nothing. A released run is reused by the next
`add` of exactly its length; `setBlankOnRelease` overwrites released elements
for an owner that draws the whole buffer. Releasing a run a frame in flight
still draws from is the owner's to avoid.

### Buffers of integers

`Uniform<UIntInputBuffer>` and `Uniform<UIntOutputBuffer>` are the pair above
with `uint` elements: the subscript yields a `UInt` and `write` takes one.
Everything else is the same — the same slot counter, the same
`setInputBuffer`/`setOutputBuffer`, whole buffers or ranges alike — and both
backends declare them beside the float pair, `device const uint*` /
`device uint*` on Metal and `StructuredBuffer<uint>` /
`RWStructuredBuffer<uint>` on HLSL.

What they are for is data that is not a number to compute with: the token ids a
gather looks rows up by, the index an argmax arrived at, a count. A float
buffer carries those only as bits to cast, and only while they stay under 2^24.

They read and write records the way the float pair does: `read2`/`read3`/`read4`
yield a `UInt2`/`UInt3`/`UInt4`, `write` takes one, and the index counts records
on both sides.

```cpp
struct Gather final : ComputeProgram
{
    void define() override
    {
        auto i = threadId();
        write(rows, i, table[ids[i / width] * width + i % width]);
    }

    Uniform<UIntInputBuffer> ids;
    Uniform<InputBuffer> table;
    Uniform<OutputBuffer> rows;
    Uniform<UInt> width;
    EACP_SHADER(ids, table, rows, width)
};
```

One kernel's `UIntOutputBuffer` is the next one's `UIntInputBuffer` on the same
`GPU::Buffer`, so a decoder's ids go from the step that picked them to the step
that looks them up without reaching the CPU. A render stage reads one too, on
the terms below.

`Uniform<IntInputBuffer>` and `Uniform<IntOutputBuffer>` are the signed pair,
WGSL's `array<i32>`: `Int` elements, `Int2`/`Int3`/`Int4` records through the
same `read2`/`read3`/`read4` and `write`/`write2`/`write3`/`write4`, bound from
int32s (`int` / `StructuredBuffer<int>` / `int[]`; `packed_int4` for Metal's
one-load record read). An offset that may be negative, a signed sample, a
delta. The atomic one is `IntAtomicBuffer`, below.

### Atomics

`Uniform<AtomicBuffer>` is a storage buffer of **unsigned integers** every
thread may read-modify-write at once. `atomicAdd` adds to one element and gives
back what it held *before*, so threads that never meet come away with distinct
numbers — which is how a kernel hands out slots of a shared array:

```cpp
struct Bin final : ComputeProgram
{
    void define() override
    {
        auto id = threadId();
        auto slot = atomicAdd(counts, tileFor(id), 1u);

        ifThen(slot < capacity, [&] { write(items, slot, toFloat(id)); });
    }

    Uniform<AtomicBuffer> counts;   // uint elements
    Uniform<OutputBuffer> items;
    Uniform<UInt> capacity;
    EACP_SHADER(counts, items, capacity)
};
```

It is spelled as a statement, not an expression, and that is the two languages
rather than a choice: MSL's `atomic_fetch_add_explicit` returns the old value,
but HLSL's `InterlockedAdd` writes it through an out parameter and cannot appear
inside a larger expression. Naming the result is the only shape both can print.

The ordering is relaxed — the read-modify-write cannot be interleaved, and
nothing is said about how other memory either side of it is ordered. That is all
a counter needs; a kernel needing the second thing needs a barrier.

**The elements are integers.** The same `GPU::Buffer` bound to an `InputBuffer`
in a later kernel reads those bits as floats and yields nonsense. Bind it to a
`UIntInputBuffer` instead — which is how a later kernel reads what the counting
one left — or read it back with `counts.load(index)`. It binds like an output
otherwise, and takes a slot from the same counter.

The rest of WGSL's atomics take the same arguments and give back the old value
the same way: `atomicSub`, `atomicMax`, `atomicMin`, `atomicAnd`, `atomicOr`,
`atomicXor` and `atomicExchange`. The index and the operand are handles or
literals (`unsigned` for an index or a `UInt` element, `int` for an `Int` one),
and `write(target, index, value)` sets an element outright.

| Operation | Metal | HLSL | GLSL |
| --- | --- | --- | --- |
| `atomicAdd` | `atomic_fetch_add_explicit` | `InterlockedAdd` | `atomicAdd` |
| `atomicSub` | `atomic_fetch_sub_explicit` | `InterlockedAdd` of `0u - v` / `-v` | `atomicAdd` of `0u - v` / `-v` |
| `atomicMax`, `atomicMin` | `atomic_fetch_max/min_explicit` | `InterlockedMax/Min` | `atomicMax/Min` |
| `atomicAnd`, `Or`, `Xor` | `atomic_fetch_and/or/xor_explicit` | `InterlockedAnd/Or/Xor` | `atomicAnd/Or/Xor` |
| `atomicExchange` | `atomic_exchange_explicit` | `InterlockedExchange` | `atomicExchange` |
| `atomicCompareExchangeWeak` | `atomic_compare_exchange_weak_explicit` | `InterlockedCompareExchange` | `atomicCompSwap` |

Every Metal call is `memory_order_relaxed`. Max and min compare as the element
type does, and the element type is the declaration's: `uint` in an
`AtomicBuffer`, `int` in an `IntAtomicBuffer` (WGSL's `atomic<i32>`), which is
what makes HLSL's and GLSL's overloads signed — so -1 is below 0 there and the
largest value there is in an `AtomicBuffer`. An `IntAtomicBuffer` binds like
its unsigned sibling, from `int32` bytes, and `load()` reads an `Int`.

`atomicCompareExchangeWeak(target, index, compare, value)` stores `value` where
the element equals `compare` and hands back a `CompareExchangeResult<T>` —
`oldValue` and `exchanged` — a struct of handles the way `ThreadPosition` and
`Float4Pair` are, WGSL's `__atomic_compare_exchange_result`. It is weak, as
WGSL's is: `exchanged` may be false although `oldValue` equals the comparand,
so a loop retries on `exchanged`. Metal's is the weak one, the call itself
saying whether it stored; HLSL and GLSL are strong and say nothing, so the
comparand is named before the call and compared with the old value after:

```cpp
auto done = var(false);
auto attempt = [&]
{
    auto seen = counter.load(0u);
    auto outcome = atomicCompareExchangeWeak(counter, 0u, seen, seen + 1u);
    auto take = [&] { ticket = outcome.oldValue; done = true; };
    ifThen(outcome.exchanged, take);
};
loop(!done.get(), attempt);
```

`sharedAtomic<UInt>(count)` and `sharedAtomic<Int>(count)` are the threadgroup
form, WGSL's `var<workgroup>` of atomics: the same operations, `load()` and
`write()`, declared `threadgroup atomic_uint` / `atomic_int` on Metal (whose
loads and stores of one are `atomic_load_explicit` / `atomic_store_explicit`),
`groupshared` and `shared` plain integers on HLSL and GLSL. **It starts
uninitialised**, as `shared<T>` does — WGSL zeroes workgroup memory, Metal,
D3D and Vulkan do not — so a kernel writes the counters it will use and
barriers before the first atomic. An atomic on shared memory moves it the way a
store does: a `load()` taken before it is read again after.

### A dispatch the GPU sized

`dispatchIndirect` takes its threadgroup counts out of a buffer an earlier
kernel wrote, so a stage whose size depends on what the stage before it found
costs no readback — the number never reaches the CPU:

```cpp
{
    auto pass = commands.beginCompute();
    pass.dispatch(count, capacity);        // counts into `arguments`
}
{
    auto pass = commands.beginCompute();
    pass.dispatch(prepare, 1);             // count -> DispatchArguments
}
{
    auto pass = commands.beginCompute();
    pass.dispatchIndirect(consume, arguments, capacity);
}
```

`DispatchArguments` is the three **threadgroup** counts both backends read, at
the same size and in the same order. A kernel that counted 1000 items divides by
the group width the *consuming* kernel was compiled for — its
`groupShape().x`, 64 unless it asked for another — and writes
`(1000 + width - 1) / width`, not 1000. Writing them means writing integers, so
the buffer is a `Uniform<AtomicBuffer>` and `write(arguments, 0u, groups)` is
the store.

The last argument is what the generated bounds guard compares against, and it
cannot be the real count — nothing on the CPU knows it. Pass the **capacity**.
The guard then stops nothing short, and a kernel that must not run past the real
count reads it from a buffer and returns itself. Both guards matter: this one
keeps threads inside the allocation, the kernel's own keeps them inside the
data. The grid is rounded up to whole groups either way, so the tail of the last
group runs and has to be harmless.

The offset the arguments are read at — the last parameter, for a buffer holding
several grids — must be a multiple of four and leave a whole `DispatchArguments`
behind it. One that does not dispatches nothing.

Threads of one dispatch are ordered against each other by nothing but the end of
that dispatch, so a kernel reading what the previous one counted has to be a
later dispatch — a later pass, as above, or a later dispatch in the same one.

1D only. A 2D or 3D indirect dispatch would take its extents beside an offset
and could not be told apart from this one; nothing has needed it.

### Indirect draws

A draw can take its counts from a buffer the GPU wrote, the render-side twin of
`dispatchIndirect`: a kernel fills `DrawArguments` (or `DrawIndexedArguments`)
records, and the next pass draws from them without the CPU learning a number.

```cpp
{
    auto compute = frame.beginCompute();
    compute.dispatch(cull, objectCount);     // writes DrawArguments records
}

auto pass = frame.beginPass();
pass.setPipeline(pipeline);
pass.setVertexBuffer(vertices);
pass.drawIndirect(arguments);                       // one record at offset 0
pass.drawIndirect(arguments, 0, objectCount, 32);   // a run, 32 bytes apart
pass.drawIndexedIndirect(indices, IndexFormat::UInt16, arguments, offset);
```

The records are Metal's `MTLDraw(Indexed)PrimitivesIndirectArguments`, Vulkan's
`VkDraw(Indexed)IndirectCommand` and D3D12's `D3D12_DRAW(_INDEXED)_ARGUMENTS`:
four 32-bit integers (vertex count, instance count, first vertex, first
instance), or five for the indexed form (index count, instance count, first
index, a signed base vertex, first instance) — 16 and 20 bytes, the same on all
three. Any buffer holds them; a `Storage` buffer is what a kernel writes. The
transition from a kernel's write to an argument read is made for you: D3D12
moves the buffer to `INDIRECT_ARGUMENT`, Vulkan's barrier before rendering
already covers the draw-indirect stage, Metal tracks it itself.

A run of `drawCount` records `stride` bytes apart (zero meaning packed) is one
`vkCmdDrawIndirect` where the device has `multiDrawIndirect`, one
`ExecuteIndirect` on D3D12 (a command signature per argument type and stride,
made once and kept), and a loop of single draws on Metal. A record with zero
instances or vertices draws nothing. Offsets and strides are multiples of four,
the stride is at least one record, and every record lies inside the buffer;
anything else is refused with a trace and draws nothing.

`drawIndirectCount` and `drawIndexedIndirectCount` also read the number of
draws from a buffer (a `uint32`, clamped to `maxDrawCount`):
`vkCmdDrawIndirectCount` on Vulkan where the device has it, `ExecuteIndirect`
with a count buffer on D3D12. Metal has no such draw, so
`Device::supportsIndirectCount()` is false there and the calls are refused with
a trace.

### Occlusion queries

A query counts how many samples the draws inside it got past the depth and
stencil tests, which is what a renderer asks of an object's bounding box before
deciding whether to draw the object itself. The counts land in an
`OcclusionQueries` set — N 64-bit results — that the pass's descriptor names,
because Metal binds them to the pass as it begins:

```cpp
auto queries = OcclusionQueries {device, 64};   // all zero to start

auto pass = frame.beginPass({.occlusionQueries = &queries});
pass.draw(scene);

pass.beginOcclusionQuery(7);                     // OcclusionMode::SampleCount
pass.draw(boundingBox);
pass.endOcclusionQuery();

pass.beginOcclusionQuery(8, OcclusionMode::AnySamples);
pass.draw(otherBox);
pass.endOcclusionQuery();
```

**The results are written as the pass ends and are readable once the GPU has
finished that frame**, which in a frame loop is a frame or more later.
`isComplete()` asks without blocking; `read(span, first)` and `result(index)`
wait for the frame that last wrote the set, where it has been submitted — a
frame still being recorded is not waited for, and a read inside it sees the
previous results. A query no pass began keeps what it held, so one set can be
filled a few indices at a time across passes and frames; bgfx's
`setCondition`, which decides on the CPU from last frame's answer, needs nothing
more. The set is one buffer, not a ring: a renderer reading frame N while frame
N+1 writes the same indices keeps a set per frame in flight, as the frame timer
keeps a slot per frame, or `isComplete()` is asking about the frame still
running.

`SampleCount` is the number of samples — pixels times the target's sample
count — and exact where `Device::supportsOcclusionSampleCounts()` says so: Metal,
D3D12, and Vulkan with `occlusionQueryPrecise`, which eacp enables wherever it
is offered. `AnySamples` is zero or not zero, and the not-zero is not a count.
`Device::supportsOcclusionQueries()` is true on every device of all three.

One query is open at a time, and an index is begun at most once per pass; a
second `begin` while one is open, an index already counted in the pass, one
outside the set, and any query on a pass whose descriptor named no valid set are
refused with a trace and count nothing. A query still open at the end of the
pass is closed there. Metal sets `setVisibilityResultMode` Counting or Boolean
at the query's offset of the pass's `visibilityResultBuffer` and Disabled at the
same offset — Metal writes every offset a mode was set at, so closing at zero
would zero query 0 in every pass. D3D12 begins `OCCLUSION` or
`BINARY_OCCLUSION` queries out of one occlusion heap and resolves the ones the
pass used into a mapped readback buffer as it ends. Vulkan begins queries of an
occlusion pool, with `VK_QUERY_CONTROL_PRECISE_BIT` for a count, copies the ones
the pass used into a host buffer once rendering has ended, and resets them
there for the next use; the first pass naming a set resets the whole pool
before it begins rendering.

### How many buffers a kernel binds

A kernel the codegen layer writes binds at most
`ComputePass::portableBufferSlots` (eight) storage buffers, which every backend
has. A hand-written kernel may bind up to `Device::maxComputeBufferSlots()`:
sixteen (`ComputePass::maxBufferSlots`) on Metal, where storage buffers are
`buffer(0)` … `buffer(15)` under the uniform block at `buffer(16)`; sixteen on
Vulkan unless the device's per-stage storage-buffer limit is lower, with slots
8 … 15 at bindings 17 … 24, above the uniform block, so no binding the first
eight use moved (`vulkanComputeBufferBinding`); and eight on D3D12, whose
compute root signature spends 60 of its 64 DWORDs on two root CBVs, a root SRV
and a root UAV per slot and the texture and sampler tables. A bind at a slot
the device does not have is dropped.

### Threadgroup memory

`shared<T>(count)` is memory one dispatch group has in common: every thread in
the group reads and writes it, no thread outside sees it, and it is gone when
the group is. `localId()` is what indexes it, and `barrier()` is what makes one
thread's writes visible to the rest:

```cpp
void define() override
{
    auto lane = localId();
    auto scratch = shared<Float>(groupShape().x);

    write(scratch, lane, input[threadId()]);
    barrier();

    // every thread now holds what the whole group fetched
    write(output, threadId(), scratch[lane ^ 1u]);
}
```

`groupShape()` is what to size the tile against rather than a literal, since it
follows the shape the kernel asked for — 64 for one that asked for nothing.

**How much there is to spend is a device question, and one the EDSL answers.**
`Device::maxThreadgroupMemory()` is the budget in bytes — Metal's
`maxThreadgroupMemoryLength`, a flat 32 KB at D3D's `cs_5_0`, Vulkan's
`maxComputeSharedMemorySize`, whose spec floor of 16 KB is therefore what a
kernel may assume anywhere. `ComputeProgram::threadgroupMemoryBytes()` is the
other half: what this kernel takes, its `shared<>` arrays plus the scratch the
emitter adds behind them for a reduction and for a SIMD-group matrix, counted as
the worst of the three backends since a kernel is written once.
`fitsThreadgroupMemory(device)` is the two compared, and `prepare()` names an
overspend in the log — both numbers — before the backend reports it as a
pipeline that would not build, which on Metal happens after the library compiled
clean and points at the wrong thing.

Nothing initialises it — what it holds before the group writes it is undefined,
which is why every use starts by filling it and waiting. Reading is a subscript;
writing goes through the same `write()` the buffers and textures use, because a
write is a statement and has to land where it was written.

**A barrier must be reached by every thread in the group or by none.** One
inside an `ifThen` that some threads take and others do not is undefined in both
languages, and undefined here means a hang rather than a wrong answer. Diverging
*after* a barrier is ordinary control flow; diverging *around* one is not.

That rule reaches the dispatch too: a kernel that barriers gets **no** early
bounds guard, since a barrier below a return some threads took is exactly the
divergence the rule forbids. Every thread of every group therefore runs the
whole body, and the dispatch rounds the grid up to whole groups — so the tail of
the last group runs on indices past the data, and the kernel has to hold its own
stores, typically with `ifThen(id < gridCount(), ...)`. Size the grid in
multiples of `groupShape()` where the tail would otherwise compute nonsense, and
guard the writes either way.

`barrier()` orders the group's shared arrays. Two relatives follow the same
every-thread-or-none rule:

- **`storageBarrier()`** orders the storage buffers instead, so what one thread
  of the group stored to an output is visible to the rest of the group after it
  — `barrier(BarrierMemory::WorkgroupAndStorage)` orders both. It reaches the
  group only: another group's stores are visible once the dispatch has ended,
  as before.
- **`workgroupUniformLoad(tile, index)`** reads one shared element that every
  thread of the group gets alike. The index has to be the same in every thread.
  What it returns is uniform, which is what lets a kernel loop or branch on it
  around a barrier — a count the group staged, say. WGSL validates that and
  accepts only this spelling.

| | `barrier()` | `storageBarrier()` | `WorkgroupAndStorage` | `workgroupUniformLoad` |
|---|---|---|---|---|
| WGSL | `workgroupBarrier()` | `storageBarrier()` | both | `workgroupUniformLoad(&s[i])` |
| MSL | `mem_threadgroup` | `mem_device` | both flags | barrier, read, barrier |
| HLSL | `GroupMemoryBarrierWithGroupSync` | `DeviceMemoryBarrierWithGroupSync` | `AllMemoryBarrierWithGroupSync` | barrier, read, barrier |
| GLSL | `memoryBarrierShared(); barrier()` | `memoryBarrierBuffer(); barrier()` | both fences, `barrier()` | barrier, read, barrier |

The declaration is the one place the backends are not the same shape twice:
MSL's `threadgroup` is a local of the kernel function, HLSL's `groupshared` and
GLSL's `shared` are globals, so the same array lands on opposite sides of the
entry point.

A buffer whose elements are records rather than single floats is read and
written a record at a time. `read2`/`read3`/`read4` take N consecutive floats
starting at `index * N`, and `write` has the matching `Float2`/`Float3`/`Float4`
overloads — the index is in records on both sides, so a kernel over a struct of
four floats never spells the stride:

```cpp
auto particle = state.read4(index);           // position.xy, velocity.xy
write(next, index, float4(newPosition, newVelocity));
```

Underneath, the `write` overloads are N scalar accesses over a buffer that is
still a run of floats. `write2`/`write3`/`write4` lay the same bytes down as
**one** store, at the same record index:

```cpp
write4(next, index, float4(newPosition, newVelocity));   // one store on Metal
```

The two coexist because the wide store is not the trade it was once taken for.
It does not retype the binding — it reinterprets the *address being written*,
which is the same pointer cast `read4` makes at the address being read — so an
output written wide is still a run of floats, still bindable as a per-instance
vertex stream with no CPU-side element size to agree on. The alignment contract
is `read4`'s too: the pointer is a `packed_float4`, wanting four-byte alignment
and not sixteen, so any offset `Device::storageBufferOffsetAlignment()` lets a
`BufferRange` start at is one a wide store can write to. On HLSL and GLSL, which
have nothing to reinterpret, `write4` prints the four subscripts `write` already
prints — over a value named once first, so the whole record is evaluated before
any part of it reaches memory and `write4(out, i, f(out.read4(i)))` means what it
says.

The *read* of a read-only buffer is one load where the dialect has a spelling
for one. On Metal `input.read4(i)` is the sixteen bytes fetched through a
`packed_float4` pointer — packed and not `float4`, because a ranged bind's
offset only has to sit on `Device::storageBufferOffsetAlignment()`, which is
four bytes there, and a `float4` load wants sixteen. HLSL and GLSL have nothing
to reinterpret — a `StructuredBuffer<float>` and an std430 block of floats are
runs of scalars — so they emit exactly the componentwise construct, with the
base index named once. Giving them a real vector load would mean changing the
binding itself: a raw `ByteAddressBuffer` SRV on D3D12, with every scalar read
respelled as `asfloat(buffer0.Load(i * 4))`, or a second block aliasing the same
binding in GLSL. Neither is worth what it would cost the scalar path, which is
what almost every kernel reads through.

`OutputBuffer`'s vector reads stay scalar on every backend, and that is not an
oversight: an output may hold what this very thread stored into it a statement
ago, and the subscript through the pointer that was written is what orders the
two. A load through a second pointer of another type has nothing saying it may
not be hoisted above the store.

A record read is one write above its stores all the same — every component is
stored the value the record held before the first of them ran — so a record read
out of an output and rearranged back into it swaps its components rather than
broadcasting one:

```cpp
auto pair = output.read2(i);
write(output, i, float2(pair.y(), pair.x()));
```

Every read takes an unsigned literal as well as a computed index — `input[0]`,
`input.read4(0u)` — so the one element a whole dispatch broadcasts from needs no
`var()` to carry its index, the same courtesy `AtomicBuffer::load` extends to a
shared counter.

**An output is readable too.** `output[i]` and its `read2`/`read3`/`read4` are
the subscript the store already is: both backends declare an output writable
(`device float*` on Metal, `RWStructuredBuffer<float>` on HLSL), so nothing new
is bound and nothing new is declared. A softmax is the case that asks for it —
normalising wants the exponentials the kernel just wrote, not `exp()` evaluated a
second time:

```cpp
write(output, i, exp(input[i] - peak));
write(output, i, output[i] / total);
```

What that promises is read-after-write **within one thread**, in the order the
statements were written. Another thread's store is visible only once the dispatch
has ended, exactly as it is for the count `AtomicBuffer::load` hands back.

A resource member holds a pointer, so it takes a named buffer or texture and
refuses a temporary outright: `kernel.input = device.makeBuffer(...)` would point
into something destroyed at the semicolon, and it is a compile error rather than
a wrong picture.

A command buffer has one open encoder at a time, so let a pass end before
beginning the next one — which is a rule about encoders and not about
visibility, since a dispatch already sees what an earlier dispatch in the same
pass wrote. `Apps/GPU/ComputeParticles` is the worked example, and
`Apps/GPU/AsyncCompute` times the two commits against each other.

A `write()` happens **where it is written**: one inside an `ifThen` runs only
when the condition holds, and one inside a `loop` runs every iteration. That is
worth stating because it was not always true — stores used to be collected and
emitted after the body, so a guarded write ran unconditionally and a looped one
ran once afterwards on the counter's final value. Both compiled and neither
complained; `Tests/GPU/StorePlacementTests.cpp` is what now says otherwise.

### What the graph shares, and what it will not move

Two calls that build the same value get the same node, so the emitter prints it
once and names it. Three kinds take that: **constants**, **pure binaries** — the
write's `gid * 4u` and the read's are one node — and **reads of read-only
buffers**. That last one is what makes two `readHalf(scale, i)` calls at one
index a single load rather than two, however far apart in a kernel they were
written, and it is what a hand-unrolled inner loop that fetches the same scale
per lane depends on.

An **output's** reads are never shared, and that is not an omission. An output
may hold what this very thread stored a statement ago — the whole point of
`output[i]` — so two reads of one element with a store between them are two
different values and stay two loads. The slot's declared access is what decides:
an `InputBuffer` cannot be stored to by anything the EDSL can express, so what
its elements hold is fixed for the dispatch.

Which is why **one `GPU::Buffer` must not be bound to an input slot and an
output slot of the same kernel** — a rule `InputBuffer` already states, and one
this sharing now has teeth behind: the emitter orders a read against the stores
to *its slot*, so two reads of an input either side of a store through an output
slot that happens to name the same buffer are merged into one load above that
store. A kernel that computes in place declares one `OutputBuffer` and reads it.

Sharing a node is **not** licence to move it. A node's name is handed out where
the statement being emitted evaluates it anyway, so a read used only inside a
`loop` body or an `ifThen` is named inside that body and issued there — a
loop-invariant read written inside a loop stays inside it, and a read written
under a guard stays under the guard. And a read subscripted by a mutable local
is not shared at all: the index is a `var()` read, which makes the read impure,
which is what keeps a row walk from collapsing into one load of the counter's
first value. `Tests/GPU/HoistingTests.cpp` pins all four of these.

### Reducing over the group

`groupSum`, `groupMax` and `groupMin` are the fold a shared tile was being
hand-written for. Every thread of the group contributes a value, and every
thread gets the reduction over the whole group back — not a partial, and not
only the leader:

```cpp
void define() override
{
    auto i = threadId();
    auto x = input[i];

    auto mean = groupSum(x) / width;
    auto centred = x - mean;
    auto variance = groupSum(centred * centred) / width;

    write(output, i, centred * rsqrt(variance + 1.0e-5f));
}
```

They take a `Float` or a `UInt`, they may be called as many times as a kernel
needs, and the result is an ordinary value: divide it, feed it to the next one,
carry it into a loop or a store.

**Like a barrier, a reduction must be reached by every thread in the group or
by none** — it *is* a barrier, several of them on some backends, so one inside
an `ifThen` that only some threads take hangs rather than answering wrongly.
And for the same reason a kernel that reduces loses its early-return bounds
guard, exactly as one that barriers does: dispatch it over a whole number of
groups and guard the stores against `gridCount()` yourself.

A 1D, a 2D and a 3D kernel all reduce over the *whole* group — 64 threads, an
8×8 tile and a 4×4×4 block are one group each and fold to one number — rather
than over a row or a plane of it.

What each backend emits is the fastest form it has. Metal reduces within each
SIMD group with `simd_sum`/`simd_max`/`simd_min` and combines those few
partials through a scratch array; HLSL under FXC has no wave intrinsic at
`cs_5_0` and GLSL is held to what a driver compiles with no subgroup extension,
so both walk a `groupshared` tree with a barrier per halving step. The scratch
is the emitter's own, declared once per kernel and only where a reduction asked
for it — and on Metal only where a *whole-group* fold asked, since a SIMD-scoped
one needs none.

A group of `simdWidth` threads is not a special case of that: whether it is one
SIMD group is a property of the compiled pipeline
(`ComputePipeline::threadExecutionWidth`) and not of the EDSL, and an Intel Mac
runs a kernel at eight or sixteen lanes. The wide fold therefore keeps its
combine at every group size — `simdCount` is whatever the hardware gave — which
is what it was always for.

**`simdSum`, `simdMax` and `simdMin` are the same three narrowed to one SIMD
group.** Every thread is handed the fold of the `simdWidth` threads it shares a
SIMD group with, so a group of several comes out holding one answer per SIMD
group rather than one for the group. That is what a fold inside a per-tile loop
wants — attention walking its keys a SIMD group at a time has nothing to say to
the rest of the threadgroup yet — and on Metal it is a single instruction with
no threadgroup memory and no barrier, against the two barriers the wide fold
costs.

They are still collective, and the rule is the wide fold's: every thread of the
*threadgroup* reaches one or none does, and a kernel holding one loses its
bounds guard. That is because the other two backends still reach it through the
scratch, narrowed to the folding thread's own block of lanes — HLSL has no wave
intrinsic at `cs_5_0`, and GLSL's `subgroupAdd` is both an extension no lane
here is held to and the wrong fold: a subgroup is whatever width the device says
it is (eight on Mesa's lavapipe), where `simdWidth` is thirty-two everywhere by
construction, exactly as the SIMD-group matrix fixes it. An intrinsic that folded
a different number of threads under the same name would be worse than no
intrinsic. The group has to be a whole number of SIMD groups, or narrower than
one — the same rule a fragment is under, with the one allowance that a group
smaller than a SIMD group *is* its own SIMD group.

**How many threads one folds is the one promise these three cannot keep on
their own.** The emulated backends fold exactly `simdWidth` lanes, because that
is what the emitted tree walks. Metal folds the *hardware* SIMD group, which is
what `simd_sum` is collective over — thirty-two on every Apple GPU, eight or
sixteen on an Intel one, where the same call folds a quarter of what the
arithmetic around it assumes. eacp needs the two to agree and cannot know until
there is a pipeline, so `ComputeProgram::prepare` compares the compiled kernel's
`threadExecutionWidth` against `simdWidth` and says so in the log when they
differ — for a kernel using `simdSum`/`simdMax`/`simdMin` or a `SimdMatrix`.
A kernel that has to be right at any width wants `groupSum`/`groupMax`/
`groupMin` instead.

**Uniform control flow, not merely a uniform arrival.** Every thread must reach
a fold with the same branches taken. `loop(condition, body)` takes an ordinary
per-thread `Bool`, so a fold inside a loop some lanes leave earlier than others
is divergent: the emulated backends hang at the barrier inside the fold, and
Metal's intrinsic tolerates it silently and folds only the lanes still running —
which is the worse of the two, being right on the machine it was written on and
a hang on the next. Bound the loop by something uniform across the group and
guard the body's stores instead.

### The SIMD-group matrix

`SimdMatrix` is an 8×8 patch of a float matrix held between the registers of a
whole SIMD group rather than by any one thread, and `multiplyAccumulate` is the
product of two of them added into a third. It is the primitive a blocked matrix
product is written out of, and on Metal it is one instruction:

```cpp
struct Product final : ComputeProgram
{
    // 256 threads, so eight SIMD groups; each owns a 32 x 16 block of a
    // 64 x 64 tile of C as eight accumulator fragments.
    Product() : ComputeProgram({256, 1, 1}) { compile(); }

    void define() override
    {
        auto tile = shared<Float>(64 * 32 + 32 * 64);
        auto simd = simdGroupIndex();

        auto rowOffset = (simd % 2u) * 32u;
        auto columnOffset = (simd / 2u) * 16u;

        SimdMatrix accumulators[8];

        for (auto& accumulator: accumulators)
            accumulator = simdMatrix();          // a fragment of zeroes

        // ... stage a 64 x 32 slab of A and a 32 x 64 slab of B into `tile`,
        // then barrier() ...

        auto left = simdMatrix(tile, rowOffset * 32u, unsignedInteger(32u));
        auto right = simdMatrix(tile, 2048u + columnOffset, unsignedInteger(64u));

        multiplyAccumulate(accumulators[0], left, right);

        // ... and back out through the same tile, or straight to the buffer
        write(output, at, cRowStride, accumulators[0]);
    }
};
```

Eight calls, and they are the whole vocabulary:

| call | what it is |
| --- | --- |
| `simdGroupIndex()` | which SIMD group of the threadgroup this thread is in, numbered from the flat local index. What places the block of the output a SIMD group owns |
| `simdMatrix(fill)` | a fragment every element of which is that value — the zero an accumulator starts from. `fill` is a literal, not an expression |
| `simdMatrix(tile, offset, rowStride)` | a fragment read from an 8×8 patch of a threadgroup array: element (r, c) at `offset + r * rowStride + c` |
| `simdMatrix(buffer, offset, rowStride)` | the same out of a storage buffer, input or output |
| `simdMatrixHalf(buffer, offset, rowStride)` | a fragment read straight out of a buffer of packed fp16, the offset and the stride counting in halves. An operand only |
| `simdMatrixBFloat16(buffer, offset, rowStride)` | the same for packed bf16 |
| `multiplyAccumulate(acc, left, right)` | `acc += left * right`, over the three fragments |
| `write(buffer, offset, rowStride, fragment)` | the patch written back, addressed the way the load addresses one. `write(tile, ...)` is its threadgroup sibling |

`ComputeProgram::simdWidth` is how many threads a SIMD group holds and
`simdMatrixWidth` the side of a fragment — 32 and 8. Both are constants of the
EDSL rather than of the device: Metal's own are the same numbers, and the
backends that emit the fallback below define theirs to match, so a kernel's
tiling arithmetic is one arithmetic everywhere.

What that costs is four rules, all of them the shape a SIMD-group intrinsic
already has:

- **A fragment is loaded and stored whole.** There is no element of one to
  subscript and no per-element guard to put on one, so the 8×8 patch has to be
  inside the array. A tile hanging off the edge of a ragged shape goes back
  through threadgroup memory and is copied out element by element — which costs
  nothing measurable, since the copy is once per tile against a slab loop.
- **The offset and the stride are the same on every lane.** They address one
  patch for the group, not one per lane. A value derived from `localId()` is
  not one of those; `simdGroupIndex()` and `groupPosition()` are.
- **Every thread of the group reaches every operation on one**, the way it
  reaches a barrier. A kernel holding a fragment therefore loses its
  early-return bounds guard exactly as one that barriers does, and bounds its
  own stores.
- **The threadgroup has to be a whole number of SIMD groups** — a multiple of
  `simdWidth` threads. The stock 64 and 8×8 are; a shape named by
  `ComputeProgram({...})` is asserted on.

**Metal is the fast path and the other two are correctness.** MSL has
`simdgroup_float8x8` and the three intrinsics, so each call above is one line of
emitted source. HLSL at `cs_5_0` under FXC has no wave matrix operation and
neither does GLSL without an extension no lane here is held to, so both spread
a fragment over the 32 lanes of what would have been the SIMD group the way
Metal does: lane *l* holds the pair of elements at row *l* / 4, columns
(*l* % 4) × 2 and the next, as two floats of its own. The fill, the load and the
store are that pair moved, every lane its own, so no store needs a lane picked
to make it. The product is the one operation that needs what other lanes hold:
it stages both operands whole in a `groupshared` scratch of the emitter's own,
one slice per SIMD group, and between two barriers each lane takes its row of
the left against its two columns of the right — the exchange a wave intrinsic
makes in registers, made through threadgroup memory instead. That is why the
third rule above is a barrier's rule: on these two backends every product
holds one. The price is those barriers and the staging, and it is a price
worth naming: a kernel whose throughput matters on Windows or Linux wants the
register-tiled form beside this one, not this one.

The fallback was first written the other way round, the whole 64 floats in
every thread and the product computed 32 times over, and it fell to a limit
FXC keeps that no other compiler here does: every per-thread array counts
against one budget of 4096 registers for the kernel, and the blocked product
below, holding a few dozen fragments at once, went past it — `error X4505`
after seconds of compiling, on every Windows lane. Two floats a fragment is
what keeps a kernel of any reasonable width under that budget.

`Tests/GPU/SimdMatrixTests.cpp` holds the worked blocked product — a 64×64 tile,
a 32-deep slab, clamped loads and a guarded copy-out — checked against a scalar
reference on whole tiles, on a ragged shape and at a transformer's own
[1500, 384] × [384, 1536].

#### A weight read where it lies

A checkpoint ships its weights in sixteen bits, and the product above wants
floats, so a tiled kernel widens a tile of them into threadgroup memory before
it can load a fragment: twice the memory the weights occupy, and two barriers
around the staging. `simdMatrixHalf` and `simdMatrixBFloat16` remove all three.
They read the 8×8 patch out of the packed buffer directly, and the offset and
the row stride count in those sixteen-bit elements — a bf16 weight matrix's row
stride is the number of columns it has, not half of it, which is the convention
`readHalf` and `readBFloat16` already set. The buffer is an ordinary
`InputBuffer`; what is packed is its contents, not its declared type.

On Metal the patch becomes a `simdgroup_half8x8` or a `simdgroup_bfloat8x8`,
loaded through the buffer's pointer reinterpreted, and it stays that type
through the product: MSL's `simdgroup_multiply_accumulate` takes mixed operands
into a float accumulator, so there is no widening step between the load and the
multiply. That is what makes it free — a staged activation against a packed
weight is one instruction.

```cpp
auto accumulator = simdMatrix();
auto activations = simdMatrix(tile, tileOffset, slabStride);
auto weights = simdMatrixBFloat16(weightBuffer, row * columns, columns);

multiplyAccumulate(accumulator, activations, weights);
```

A packed fragment is an **operand and nothing else**. It cannot be an
accumulator — sixteen bits would lose what the sum is being accumulated in —
and it cannot be written back, there being no instruction that stores one.
Both are asserts, not compile errors the shader compiler reports.

**The native path is Metal's alone.** `simdgroup_half8x8` is Metal 2.3 and lands
on the macOS 11 floor eacp builds against; `simdgroup_bfloat8x8` is Metal 3.1
and needs macOS 14 or iOS 17. So there are two queries and not one:

```cpp
if (Device::shared().supportsBFloat16SimdMatrix())
    // build the kernel that loads the weight packed
else
    // build the kernel that stages it into a shared<Float> tile
```

Both are false on D3D12 and Vulkan, which have no wave matrix operation to
lower to. **Both calls still build there and still compute the right thing**:
a packed load becomes each lane widening the two elements it holds, through the
same helper a scalar `readBFloat16` goes through, and the fragment is the float
pair the fallback always was. What the query answers is whether the load is
*native* — one instruction, nothing widened — and so whether it is worth
shaping a kernel around. It is not the question of whether the kernel compiles.

Those are two questions and eacp keeps them apart.
`ComputeProgram::fitsPackedSimdMatrix` is the second one, and it is false only
where the shader would genuinely not compile: on Metal, when the device says
no. On the other two backends it is true regardless.

The choice belongs **outside** the kernel, at the point where it is built, and
never inside one as a branch. The staging path carries barriers that the packed
path does not, and a barrier some threads in a group reach and others do not is
undefined — the two cannot be the arms of one `if`. A Metal kernel built
against the wrong answer is refused by `ComputeProgram::prepare()`, which names
the query and leaves an invalid pipeline, rather than handed to a shader
compiler that would complain about a type instead. A refused program reports
`ComputeProgram::isValid() == false`, and dispatching one is a no-op rather than
a crash — `ComputePass` drops a dispatch whose pipeline never bound.

`EACP_NO_PACKED_SIMD_MATRIX=1` makes both queries answer no on a device that
would have said yes. It is how the staged path stays exercised on hardware that
never takes it, and how a kernel's two shapes can be run against each other on
one machine.

**The float operand is not narrowed** — measured, not promised. A mixed
`simdgroup_multiply_accumulate` could in principle bring both operands to the
packed one's format before multiplying, which would quietly cost the
*activation* eight significand bits and give back more than the staging ever
saved. On an M5 Max under macOS 26 it does not: a left operand of 1 + 2⁻¹²
against eight packed ones accumulates to 8.001953125, where narrowing would
have given a flat 8. `Tests/GPU/SimdMatrixTests.cpp` asserts this for both
formats, so a device or a driver that behaves otherwise fails the suite rather
than silently losing precision. It is a measurement on the hardware to hand and
nothing in the Metal specification requires it, so treat a new part as unmeasured
until the suite has run on it.

### Textures a kernel writes

The other thing a kernel produces is an image, and it reaches the fragment stage
with no new machinery at all: once a `Texture` is written by a kernel, the
`setFragmentTexture` that was always there samples it in a later pass on the
same frame.

A texture opts in the way a render target does, and only in a format the
device can store to. `Device::supportsComputeWrite(format)` is the answer:
every uncompressed format but the sRGB ones and `RGB9E5Float` on Metal, the driver's
typed-UAV-store bit on D3D12, `VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT` on Vulkan —
so `R8Unorm`, `RG8Unorm`, `R16Float`, `RG16Float`, `R32Float`, `RG32Float`,
the 16-bit unorms, `RGB10A2Unorm`, `RG11B10Float` and the `Uint` and `Sint`
formats on most hardware, beside the three every device takes
(`RGBA8Unorm`, `RGBA16Float`, `RGBA32Float`, which the free
`supportsComputeWrite(format)` names for code that cannot ask). Notably
**never** `BGRA8Unorm`, the drawable's own format and the first one most
people reach for, nor an sRGB or a block format, nor `RGB9E5Float`; asking for one the device
refuses yields an invalid texture rather than a kernel whose writes go nowhere.

Past that set the device decides, and `Device::supportsComputeWrite(format)`
says what it decided: `R8Unorm` is writable on Metal, on a Vulkan device
reporting storage-image support for it, and on a D3D12 device whose driver
reports a typed UAV store to it (which feature level 11.0 requires). A kernel
writes a `float4` either way and a one-channel texture keeps the first
component, which is how the UI's coverage atlas holds one byte per texel where
it can and four where it cannot.

```cpp
auto descriptor = TextureDescriptor {};
descriptor.width = 512;
descriptor.height = 512;
descriptor.format = TextureFormat::RGBA8Unorm;
descriptor.computeWrite = true;

struct PaintPlasma final : ComputeProgram
{
    void define() override
    {
        auto p = threadPosition();
        write(target, p.x, p.y, float4(colourAt(p), 1.f));
    }

    Uniform<WritableTexture2D> target;      // bound as the kernel's output
    Uniform<Texture2D> source;              // sampled or fetched, if it needs one
    EACP_SHADER(target, source)
};
```

Read and written textures take slots from one counter — Metal binds both to one
texture index space — so a kernel reading one and writing another gives them
distinct indices.

Reading goes through `setInputTexture` in any format. Reading the texel a
kernel is about to write *through the bind it writes with* — `access::read_write`
in MSL, a load from an `RWTexture2D` in HLSL, `imageLoad` from an `image2D`
declared with the format's qualifier in GLSL — is a second question, and
`Device::supportsComputeReadWrite(format)` answers it: Metal's read-write tier
decides there (tier 1 is `R32Float`, `R32Uint` and `R32Sint`; tier 2, every
Apple-silicon Mac, adds `RGBA8Unorm`, `RGBA16Float`, `RGBA32Float`, `R16Float`
and `R8Unorm` and the `Uint` and `Sint` formats of those shapes; no tier takes a
two-channel or a packed format), D3D12's
`D3D12_FORMAT_SUPPORT2_UAV_TYPED_LOAD`, and on Vulkan the storage-image bit
again (with `shaderStorageImageExtendedFormats` for a qualifier past SPIR-V's
base set). That is the per-format `IMAGE_READ`/`IMAGE_WRITE` pair bgfx's caps
want. An integer image is declared `texture2d<uint, ...>`,
`RWTexture2D<uint>` or `uimage2D` with `r32ui`, and never filtered. In the
EDSL these are the storage textures of "Storage textures" above, in any
format, as an array or a volume, read-only, write-only or read-write.

A kernel reads a render target's **depth** with
`setInputDepthTexture(renderTarget, slot)` — the compute twin of
`setFragmentDepthTexture`, on the input slots: the target was created with
`sampleableDepth`, the pass that drew it ended with `DepthAction::Keep`, and the
kernel declares the target's kind as a depth texture (`depth2d`,
`depth2d_array`, `depthcube`; `Texture2D<float>`, `Texture2DArray<float>`,
`TextureCube<float>`; `sampler2D`, `sampler2DArray`, `samplerCube`) and gets one
float per read. That
is how a hi-Z pyramid's first level is copied out of the scene and how an
ambient-occlusion pass starts. `setInputDepthTextureSlice(renderTarget, slice,
slot)` hands it one slice of an array or cube target's plane as a `depth2d`
instead, as the fragment stage's slice binds do (see "Depth").

**A cube is written as a 2D array.** No shading language has a writable cube
type, so a kernel declares `texture2d_array<float, access::write>`
(`RWTexture2DArray`, `image2DArray`) and the pass binds the cube through
`setOutputTextureAsArray(cube, slot, level)` — its six faces, or a cube
array's `layer * 6 + face`, as array slices at one level. A plain
`setOutputTexture` binds the cube *as a cube*, which a 2D-array declaration does
not match (a Metal validation error). `setInputTextureAsArray` is the read
twin, and the draw that samples the result binds it as the cube it is:

```cpp
auto pass = frame.beginCompute();
pass.setPipeline(paintFaces);
pass.setOutputTextureAsArray(sky, 0);
pass.dispatch(sky.width(), sky.height(), 6);   // gid.z is the face
```

A `TwoDArray` binds through these as through the level binds; a `TwoD` or
`ThreeD` texture binds nothing.

A kernel can read and write single mip levels too, which is what a hi-Z or bloom
downscale is made of: `setInputTextureLevel(texture, slot, level)` and
`setOutputTextureLevel(texture, slot, level)` bind one level and every slice, as
the kind's own type, so level 0 of what the shader sees is `level` of the
texture. One dispatch per level, reading N - 1 and writing N:

```cpp
for (auto level = 1; level < hiZ.mipLevels(); ++level)
{
    auto pass = frame.beginCompute();
    pass.setPipeline(downscale);
    pass.setInputTextureLevel(hiZ, 0, level - 1);
    pass.setOutputTextureLevel(hiZ, 1, level);
    pass.dispatch(mipExtent(hiZ.width(), level), mipExtent(hiZ.height(), level));
}
```

Metal binds a texture view of the level, Vulkan a sampled or storage view of it,
D3D12 an SRV and a UAV of each level made with the texture (a render target or a
`computeWrite` one; anything else binds level 0 only). On D3D12 a read and a
write of one texture in a dispatch put one resource in two states, which its
whole-resource tracking cannot express: there the lower level is read
through a second `setOutputTextureLevel` and an `RWTexture2D` load, which
Metal and Vulkan take as well. `Apps/GPU/ComputeImage` is the worked example: a kernel paints
a 512×512 texture every frame and the next pass samples it full-screen.

### Buffers a shader stage reads

The third way a kernel's output reaches a draw. `setInstanceBuffer` hands the
vertex stage one record per instance and a written texture hands the fragment
stage an image; a `Uniform<InputBuffer>` on a `ShaderProgram` hands either stage
the buffer *itself*, to subscript at an index it worked out:

```cpp
struct DrawFromPalette final : ShaderProgram
{
    void define() override
    {
        auto position = vertexInput(&Vertex::position);

        setPosition(float4(position, 0.f, 1.f));
        setFragment(float4(palette.read3(record), 1.f));
    }

    Uniform<InputBuffer> palette;   // bound whole, read by index
    Uniform<UInt> record;
    EACP_SHADER(palette, record)
};

draw.palette = computed;            // the buffer a kernel filled
draw.record = 3;
pass.draw(draw);                    // binds it to both stages
```

The same `InputBuffer` a kernel declares, and the same `read2`/`read3`/`read4`
record reads — what differs is only that no store makes the graph a kernel, so
it emits a vertex/fragment pair. A `Uniform<UIntInputBuffer>` or a
`Uniform<IntInputBuffer>` reads here on the same terms. Read-only either way: writing stays the compute path's job. Each
stage declares only the buffers its own expressions read, and the program binds
to both, so a buffer works wherever `define()` reaches for it.

A `BufferRange` binds here as it does on a kernel: `draw.palette = BufferRange
{&computed, rowBytes * row, rowBytes}` makes the shader's element zero the
element at the offset, under the rules in *Part of a buffer*.

Reach for this when the thing being read is not an image and does not line up one
record per instance — a lookup table, a record picked by an id the shader
computed. When it *is* one record per instance, `instanceInput` is still the
idiomatic path.

### fp16 weights, kept packed

`Half` and `HalfInputBuffer` (see "f16" above) compute in f16; on D3D that
arithmetic is a float's plus a rounding per result, since FXC at `cs_5_0` has
no 16-bit type. What a model's weights usually want instead is fp16
**storage** with fp32 arithmetic — half the buffer, half the bandwidth, and
every value widened before it is used — which is what these reads, on a float
buffer, give on every backend at no extra cost:

```cpp
void define() override
{
    auto i = threadId();
    write(output, i, weights.readHalf(i) * input[i]);   // fp16 in, fp32 maths
}
```

A float storage buffer is a run of floats on both backends, so a packed word
arrives as a float whose value is meaningless and whose bits are the payload.
These are the way in and out of that:

| call | what it gives |
| --- | --- |
| `input.readHalf(i)` | element `i` of a buffer of halves, widened to a `Float`. `i` counts halves, so an N-weight buffer is walked `0..N-1` |
| `input.readHalf2(i)` | both halves of word `i` as a `Float2`, `.x` the low bits |
| `input.readHalf4(i)` | four halves as a `Float4` — the two words starting at word `2 * i`, so `i` counts records of four and element `k` is `readHalf4(k / 4)` component `k % 4` |
| `unpackHalf2(bits)` | the same, from a `UInt` already in hand |
| `packHalf2(pair)` | two floats narrowed and packed into a `UInt` |
| `writeHalf2(out, i, pair)` | that word stored at `i` — `readHalf2` reads it back |
| `writeHalf4(out, i, quad)` | four halves narrowed into two words and laid down in one store at the index `readHalf4` counts in |
| `asUInt(f)` / `asFloat(u)` | a value's bits rather than its value, both ways — componentwise over a `Float2/3/4` and a `UInt2/3/4` as well as over the scalars |

Size the buffer in whole words: `readHalf` fetches the word at `i / 2`, so an
odd count of halves reads past its last byte on the final element. `readHalf4`
and `readBFloat16x4` want a whole number of *pairs* of words for the same
reason.

The four-wide pair is the width a weight walk wants, and it is not four
subscripts: both take their two words through `read2`, so on Metal the eight
bytes arrive in one `packed_float2` load and the unpacking is register
arithmetic over what came back. HLSL and GLSL fetch the two words as two
scalars, which is what their float buffers give — see the vector reads above
for why neither can reinterpret one.

`readHalf` emits a two-argument helper — the word and which half of it — rather
than unpacking both and selecting: MSL and HLSL each reach the wanted half with
a single shift. `unpackHalf2` and `packHalf2` are helpers for the reason
`callName` cannot serve them, MSL bitcasting a `half2` where HLSL calls
`f16tof32`/`f32tof16` against a shift. Only the helpers a graph calls are
emitted into it.

Widening is exact on both backends, subnormals and infinities included, and so
is a round trip through `packHalf2` of anything fp16 can hold. **Narrowing a
value it cannot hold is the one place they differ**, alongside `round()`: Metal
converts per IEEE — nearest-even, and a finite magnitude past 65504 becomes an
infinity — while D3D specifies round-to-zero and saturates that magnitude to the
largest finite half instead. Round before narrowing if the answer has to be the
same on both.

### bf16 weights, kept packed

The same storage trick for the other 16-bit float, which is what a modern
checkpoint actually ships — Gemma, Llama and Mistral are all bf16 on disk.
bfloat16 is fp32 with the low sixteen mantissa bits dropped: eight exponent
bits against fp16's five, and seven mantissa bits against ten. The family
mirrors the fp16 one call for call:

```cpp
void define() override
{
    auto i = threadId();
    write(output, i, weights.readBFloat16(i) * input[i]);  // bf16 in, fp32 out
}
```

| call | what it gives |
| --- | --- |
| `input.readBFloat16(i)` | element `i` of a buffer of bfloat16s, widened to a `Float`. `i` counts bfloat16s |
| `input.readBFloat16x2(i)` | both bfloat16s of word `i` as a `Float2`, `.x` the low bits |
| `input.readBFloat16x4(i)` | four bfloat16s as a `Float4` — the two words starting at word `2 * i`, on the terms `readHalf4` sets |
| `unpackBFloat16x2(bits)` | the same, from a `UInt` already in hand |
| `packBFloat16x2(pair)` | two floats narrowed and packed into a `UInt` |
| `writeBFloat16x2(out, i, pair)` | that word stored at `i` — `readBFloat16x2` reads it back |
| `writeBFloat16x4(out, i, quad)` | four bfloat16s narrowed into two words and laid down in one store at the index `readBFloat16x4` counts in |

**Do not reach a bf16 weight through the fp16 path.** The two are not
interchangeable storage: with five exponent bits, fp16 flushes 1e-6 to a
subnormal and takes 1e30 to infinity, both of which are ordinary bf16 values.
A checkpoint routed through `readHalf` is not less precise, it is wrong.

Widening is a shift and a bitcast — the sixteen bits back at the top of a word,
nothing to rebias and no subnormal case — so it is exact and **bit-identical on
every backend**, which the fp16 widening is too. Unlike `packHalf2`, the
narrowing is bit-identical as well: no dialect has a bf16 instruction to hand
the rounding to, so `packBFloat16x2` does round-to-nearest-even in integer
arithmetic itself, and every backend emits the same arithmetic. A NaN is
quieted rather than rounded, so it cannot carry into the exponent and come back
as an infinity. `bfloat16FromFloat` / `bfloat16ToFloat` in `PackedScalars.h` are
the host side of the same encoding, for filling a buffer or checking one.

### int8 and int4 weights, kept packed

The same storage trick again, for weights that are not floats at all. A
block-quantized checkpoint stores a run of small integers and one scale per
block, so what a read owes is the **integer, exactly** — the scale is a multiply
the kernel does, since which scale belongs to which run is the format's business
and not a buffer read's:

```cpp
void define() override
{
    auto i = threadId();
    auto block = i / 32u;

    write(output, i, weights.readInt8(i) * scales[block]);  // int8 in, fp32 out
}
```

| call | what it gives |
| --- | --- |
| `input.readInt8(i)` / `readUInt8(i)` | element `i` of a buffer of bytes, widened to a `Float`. `i` counts bytes, so an N-weight buffer is walked `0..N-1` |
| `input.readInt8x4(i)` / `readUInt8x4(i)` | all four bytes of word `i` as a `Float4`, `.x` the low eight bits. `i` counts words, and element `k` is `readInt8x4(k / 4)` component `k % 4` |
| `input.readInt8x8(i)` / `readUInt8x8(i)` | eight bytes as a `Float4Pair`, one eight-byte load. `i` counts records of eight |
| `input.readInt8x16(i)` / `readUInt8x16(i)` | sixteen bytes as a `Float4Quad` — `.a .b .c .d` in address order, one sixteen-byte load. `i` counts records of sixteen |
| `input.readInt4x8(i)` / `readUInt4x8(i)` | the eight nibbles of word `i` as a `Float4Pair` — `.low` is nibbles 0..3 and `.high` nibbles 4..7. `i` counts words |
| `input.readInt4x16(i)` / `readUInt4x16(i)` | sixteen nibbles — the same eight bytes, one load — as a `Float4Quad`. `i` counts records of sixteen |
| `unpackInt8x4(bits)` / `unpackUInt8x4(bits)` | the same, from a `UInt` already in hand |
| `unpackInt4x8(bits)` / `unpackUInt4x8(bits)` | likewise for the eight nibbles |
| `packInt8x4(values)` | four `Int4` components packed into a `UInt`, `.x` in the low eight bits |
| `packUInt8x4(values)` | the same from a `UInt4` |
| `writeInt8x4(out, i, values)` / `writeUInt8x4(out, i, values)` | that word stored at `i` — `readInt8x4` reads it back |
| `writeInt8x8(out, i, low, high)` / `writeUInt8x8(out, i, low, high)` | eight bytes packed into two words and laid down in one store at the index `readInt8x8` counts in |
| `writeInt8x16(out, i, a, b, c, d)` / `writeUInt8x16(out, i, a, b, c, d)` | sixteen bytes packed into four words and laid down in one store at the index `readInt8x16` counts in |

The wide byte stores take integer vectors rather than the `Float4Pair` and
`Float4Quad` their reads hand back, and they carry the read's own component
names — `low`/`high`, `a`/`b`/`c`/`d`. It is the same reason `writeInt8x4` takes
an `Int4`: rounding a float back down to a byte is the caller's decision, and a
store that took floats would make it silently.

Signed values are two's complement: a byte over `[-128, 127]`, a nibble over
`[-8, 7]`. Size the buffer in whole words — `readInt8` fetches the word at
`i / 4`, so a count of bytes that is not a multiple of four reads past the last
one on the final element.

Every read in the family is on one index convention: `i` counts records of
whatever the name's last number says, and every record is the elements
`width * i` through `width * i + width - 1` of the buffer. So element `k` is
`readInt8(k)`, and component `k % 16` of `readInt8x16(k / 16)`, and the tests
assert exactly that.

### Pick the widest read, not the widest type

`readInt8x4` is correct and slow, and the reason is worth stating because it is
not obvious from the call: **four bytes is a four-byte load**. `readBFloat16x4`
fetches eight bytes in one load for its four weights, so an int8 kernel written
with `readInt8x4` issues the same number of loads as the bf16 kernel it replaced
for half the data — and stops being bound by bandwidth and starts being bound by
how fast it can issue loads. Halving the bytes then buys a fraction of what it
should. Measured downstream on gemma-2b: bf16 at 427–478 GB/s, int8 through
`readInt8x4` at 298–335 GB/s, a 1.32x decode speedup where halving the bytes
predicts 1.88x.

`readInt8x8` and `readInt8x16` are the fix. They take their words through one
record read — `read2` and `read4` — so the eight or sixteen bytes arrive in a
single vector load wherever the backend has one (a `packed_float2` or
`packed_float4` pointer on Metal, the componentwise construct on HLSL and GLSL),
and the widening is register arithmetic over the value it brought back.
`readInt8x16` is the sixteen-byte load `read4` already lowers to, holding
sixteen weights instead of four.

This is not something to leave to the shader compiler. The graph does share
reads of read-only buffers (see below), so four subscripts of *one* address are
one load — but four subscripts of four consecutive addresses are four different
values and stay four loads, which is exactly what walking a row byte by byte
does. One record read is one node instead, and the emitter names any node it
evaluates more than once, which is what puts the whole record in a local with
the four words as swizzles of it. `GPU/codegenWideInt8Reads` asserts the emitted
MSL has exactly one buffer subscript for a `readInt8x16`, and
`PackedQuantized/aWideReadCostsOneRecordRead` asserts on the real
`ComputeProgram` path that sixteen bytes cost what a `read4` of plain floats
costs.

`Float4Pair` is what an eight-wide read hands back, and `Float4Quad` a
sixteen-wide one, because no dialect has a float8 and inventing one in the EDSL
would leave nothing to emit it into. They are single structs rather than a
`readInt4x8Low` beside a `readInt4x8High` because one fetch should read as one
call — the sharing below would now collapse the two loads either way, but a call
site that fetches once should say so. One read, unpacked in registers:

```cpp
auto w = quantized.readInt4x8(block);
auto sum = dot(w.low, activations.read4(block * 2u))
         + dot(w.high, activations.read4(block * 2u + 1u));
```

`Float4Pair` names its halves `.low` and `.high`; `Float4Quad` letters its four
`.a .b .c .d` rather than inventing a `.lowMid`, which would read as an ordering
of magnitudes where this is an ordering of addresses. Inside a `Float4` the
components already run `x, y, z, w` in the order the bytes sit, so across the
quad `q.a.x` is the record's first element and `q.d.w` its sixteenth:

```cpp
auto w = quantized.readInt8x16(block);
auto sum = dot(w.a, activations.read4(block * 4u))
         + dot(w.b, activations.read4(block * 4u + 1u))
         + dot(w.c, activations.read4(block * 4u + 2u))
         + dot(w.d, activations.read4(block * 4u + 3u));
```

The widening is **bit-identical on every backend**, and that is why the sign
extension is written the way it is. A byte read as unsigned stands for
`(b ^ 0x80) - 128` and a nibble for `(n ^ 0x8) - 8` — arithmetic on values no
wider than the word, moving no bit into or out of a sign position, which MSL,
HLSL and GLSL all define identically. `as_type<char4>` would be Metal's answer
and nothing else's, and shifting a byte up into the sign bit and arithmetically
back asks each language what its own sign bit does under a shift. The same
arithmetic serves Metal and DirectX from one helper string, as `eacpErf` does.

There are four widening helpers for the whole family and no more:
`eacpUnpackInt8x4` and `eacpUnpackInt4x4` and their unsigned twins. The wide
reads are those helpers applied once per word of the record, so a
`readInt8x16` emits one load and four calls, and a `readInt4x16` one load and
four calls of the nibble helper — the high nibbles of a word being the same
helper over the word shifted down sixteen, which is a shift node in the graph
rather than a fifth helper.

`packInt8x4` takes an `Int4` rather than a `Float4` on purpose: narrowing a
float to an integer is a rounding decision and the three dialects each make
their own, so a kernel that has floats rounds them itself — with `round()` or
`floor()` — where the choice is visible. Only the low eight bits of each
component are stored, so a value outside the range wraps rather than saturating;
quantization clamps before this point and nothing is spent re-clamping in the
shader.

`int8x4FromBytes` / `uint8x4FromBytes` / `int4x8FromNibbles` /
`uint4x8FromNibbles` in `PackedScalars.h`, with `int8x4ToByte` and
`int4x8ToNibble` going the other way, are the host side of the same layout —
what a loader turning a quantized checkpoint into a storage buffer writes. They
are per word, and that is all the wide reads need: a record is a run of
consecutive words, so a buffer packed one word at a time reads back through
`readInt8x16` in the order it was written.

## Ray queries

A shader can trace a ray against triangle geometry and read back what it hit,
in a kernel, a fragment stage, or a vertex stage, on every device: hardware
ray tracing through inline ray queries (MSL's `intersection_query`, HLSL's
`RayQuery`, GLSL's `rayQueryEXT`) where the device has it, and eacp's compute
fallback everywhere else ("The compute fallback" below), WebGPU included.
There are no ray-generation or hit shaders: the query is a statement like any
other, and its result is a value.

The geometry lives in two acceleration structures
(`RayTracing/AccelerationStructure.h`). A
`BottomLevelAccelerationStructure` is a mesh in its own object space, made of
one or more runs of `RayTracingTriangles` read from buffers the app already
has: a position is three floats at the start of each vertex, so a vertex buffer
whose position comes first is used as it is (`vertexStride` says how far apart
vertices are), with 16- or 32-bit indices or none. A
`TopLevelAccelerationStructure` is the scene: up to `capacity` placed
instances of bottom levels, each an `AccelerationStructureInstance` with an
object-to-world `transform`, an `id` (24 bits) and a `mask` (8 bits). Both are
built on the GPU, recorded on a `Frame` or a `CommandBuffer` with no pass open,
as a copy is:

```cpp
auto mesh = BottomLevelAccelerationStructure {
    device, {{.vertices = BufferRange::of(vertices), .vertexCount = n,
              .vertexStride = sizeof(Vertex)}}};
auto scene = TopLevelAccelerationStructure {
    device, 16, AccelerationStructureUsage::Refittable};

frame.build(mesh);
frame.build(scene, {{.transform = placement, .geometry = &mesh, .id = 7}});
// later frames, the same instances moved:
frame.refit(scene, instances);
```

The shader declares the scene as a member and traces it:

```cpp
struct Shadows final : ComputeProgram
{
    Shadows() { compile(); }

    void define() override
    {
        auto i = threadId();
        auto ray = RayDescription {points.read3(i), constant(0.001f),
                                   toLight.read3(i), constant(1.f)};
        write(lit, i, select(traceAnyHit(scene, ray, 0xffu), 0.f, 1.f));
    }

    Uniform<InputBuffer> points;
    Uniform<InputBuffer> toLight;
    Uniform<AccelerationStructure> scene;
    Uniform<OutputBuffer> lit;

    EACP_SHADER(points, toLight, scene, lit)
};

shadows.scene = scene;
pass.dispatch(shadows, count);
```

`Uniform<AccelerationStructure>` takes a storage-buffer slot, from the counter
buffers take theirs from, and the program's bind walk binds it with
`ComputePass::setAccelerationStructure` or
`RenderPass::setVertexAccelerationStructure` /
`setFragmentAccelerationStructure` at that slot; a hand-written shader calls
those itself. `ShaderBuilder::accelerationStructure()` declares one in a graph
built by hand. An invalid or unbuilt structure handed to the pass binds
nothing. A member left unassigned, or holding a structure that is invalid, not
yet built or made on the other path (`Device::setRayQueryFallback` changed
since the program was prepared), binds instead an empty scene that every ray
misses, built once per device and path; a hand-written shader binds its own.

`traceRay(scene, ray, mask, options)` answers a `RayQueryHit`: `hit`,
`distance`, `barycentrics`, `primitiveIndex`, `geometryIndex`, `instanceId` and
`frontFace`. `traceAnyHit(scene, ray, mask)` answers only whether anything lies
along the ray, which is all a shadow ray asks, and ends the search at the first
hit. `RayQueryOptions` has `acceptFirstHit` (the same, keeping the hit's
fields) and `cullBackFaces`. The mask is a `UInt` or a literal.

What every backend and both paths agree on, and `RayQueryDevice` in
`GPUTests` checks on each path the device has (`RayQueryPath` compares them
ray for ray, and both against a reference walked on the CPU):

- **Winding.** A triangle whose vertices run counter-clockwise seen from the
  ray's origin, in object space, is front-facing: eacp's and glTF's
  convention, the rasterizer's own. Each API's default gives it (MSL names the
  same winding `clockwise`, since it looks down the ray).
- **Distance** is the ray parameter t, in units of the direction's length,
  which need not be one: a direction that is the whole way to a light, with
  `tMax` one, is a ray that ends at the light.
- **Barycentrics** `(u, v)` weight the triangle's second and third vertices;
  the first gets `1 - u - v`.
- **Ids.** `instanceId` is the instance's `id`, `primitiveIndex` the triangle's
  index within its run, `geometryIndex` the run's index in its bottom level.
- **A miss** reads `hit` false, `distance` the ray's `tMax`, and every other
  field zero.
- **Masks.** An instance is seen only by a ray whose mask shares a bit with its
  own.

**Opacity and the candidate loop.** A run is opaque by default
(`RayTracingTriangles::opaque`). Without a candidate test every triangle is
traced as opaque, whatever its run says, which is the fast path. With one -
the last argument of `traceRay` or `traceAnyHit`, a
`std::function<Bool(const RayQueryCandidate&)>` called once while the shader
is recorded - opaque runs are still committed as the search meets them, and
every triangle of a non-opaque run is handed to the test, whose answer commits
it or passes it by. That is the alpha test: the test may read buffers, sample
textures and assign variables. It sees the candidate's distance, barycentrics
and ids, as a hit reports them.

**Refit.** A structure made `AccelerationStructureUsage::Refittable` can be
refitted - the same triangles or the same number of instances, moved - which is
far cheaper than a build and traces somewhat slower after large movement. A
bottom level's vertices are read when it is built or refitted, not kept, so
they can be rewritten between refits. A top level built over a refitted bottom
level is rebuilt or refitted after it.

**What eacp does for you.** Scratch memory, sized from the API's prebuild
sizes; the instance descriptors, written as the build is recorded into memory
a frame still in flight never sees change; and the barriers - a build sees
what earlier work wrote into its inputs, a top level sees the bottom levels
built before it in the same recording, and every later pass traces the
result. Each bottom level a top level references must outlive every pass that
traces it.

**Where it runs.**

- **Metal**: devices that support ray tracing from compute and from render
  (`supportsRaytracing` and `supportsRaytracingFromRender`, every Apple-silicon
  Mac), macOS 12 and iOS 15 on. A pass that binds a top level marks every
  bottom level it references resident (`useResource`), on every bind.
- **D3D12**: ray-tracing tier 1.1 and Shader Model 6.5. A shader that traces
  in hardware compiles through DXC alone, at `cs_6_5` / `vs_6_5` / `ps_6_5`,
  or loads the DXIL `eacp_add_precompiled_shaders` built for it. Where DXC is
  not loaded and the app embeds no DXIL, the device takes the compute
  fallback (`usesRayQueryFallback()` is true), whose shaders FXC compiles,
  so it still traces; enable DXC ("Compiling with DXC at run time" above,
  `Dxc::enableFromOnlineResource()`) for the hardware path, before making a
  structure or preparing a program that traces. Asking `usesRayQueryFallback()`
  loads DXC when it is enabled. A hand-written source that traces is invalid
  under FXC, and its log says so. Each build is
  followed by a one-thread dispatch of an empty kernel: NVIDIA's driver
  otherwise let a draw later in the same command list trace a structure the
  UAV barrier had not finished. Not on WARP, which reports tier 1.1 but now
  and then commits a triangle nearer than the ray's `TMin`
  (`DriverQuirks::rayQueriesIgnoreTMin`): there `supportsRayQueries()` is
  false and tracing takes the compute fallback. `EACP_D3D12_WARP_RAY_QUERIES=1`
  trusts WARP's ray queries anyway, to see whether a newer WARP still gets
  them wrong.
- **Vulkan**: devices with `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`
  and `VK_KHR_deferred_host_operations` (and below Vulkan 1.2
  `VK_KHR_buffer_device_address` and `VK_EXT_descriptor_indexing`), which are
  then enabled with buffer device addresses. The GLSL is compiled to SPIR-V
  1.4, so below Vulkan 1.2 the device also needs `VK_KHR_spirv_1_4`. An
  acceleration-structure slot a draw leaves unbound reads a placeholder
  structure that every ray misses. Not on lavapipe with subgroups narrower
  than 8, as on aarch64, whose acceleration-structure build crashes in its
  radix sort (`DriverQuirks::accelerationBuildsAssumeWideSubgroups`): there
  `supportsRayQueries()` is false and tracing takes the compute fallback.
  Lavapipe on x86 with AVX2, or run with `LP_NATIVE_VECTOR_WIDTH=256`, has
  8-wide subgroups and keeps its ray queries. `EACP_VK_LAVAPIPE_RAY_QUERIES=1`
  trusts lavapipe's ray queries anyway, to see whether a newer Mesa still
  crashes.
- **WebGPU** has no ray tracing (`supportsRayQueries()` is false), and
  always takes the compute fallback: a program that traces is emitted as WGSL
  only in its lowered form.
- **Everywhere else** without the hardware - a Mac or a GPU without ray
  tracing, a D3D12 device below tier 1.1, a Vulkan driver without
  `VK_KHR_ray_query` (Honeykrisp among them) - the compute fallback too.
- The CPU executor (`CpuCompute/`) runs a kernel that traces as the fallback's
  walk, over the fallback's records bound at the scene's slot
  (`Bindings::set(scene, records)`).

### The compute fallback

`Device::usesRayQueryFallback()` says which path a device takes: true where
`supportsRayQueries()` is false, on D3D12 where neither DXC nor precompiled
DXIL can give a hardware ray-query shader (above), and where the fallback is
forced - `Device::setRayQueryFallback(true)`, or the environment variable
`EACP_RAY_QUERY_FALLBACK=1` read when the device is made
(`Device::isRayQueryFallbackForced()` says which was last asked for). A
structure picks its path when it is made and a program when it is prepared,
so force the fallback, or enable DXC, before making either; a program and a
structure made on different paths bind
nothing, with a log line. `ComputeProgram::usesRayQueryFallback()` and
`ShaderProgram::usesRayQueryFallback()` say which one a prepared program took,
and `BottomLevelAccelerationStructure::computeFallback()` /
`TopLevelAccelerationStructure::computeFallback()` are non-null on it. Nothing
else in the API changes: the same structures, the same builds and refits on a
`Frame` or a `CommandBuffer`, the same shader, the same hits.

- **The shader.** `ShaderGraph::withRayQueriesLowered()` rewrites every query
  into a stackless walk (two nested loops, no private arrays) of the records
  below, read from a `UInt` storage
  buffer at the scene's slot: the top level's tree to an instance whose mask
  shares a bit with the ray's, the ray into its object space, its bottom
  level's tree to the triangles, each tested watertight enough for shared
  edges (Möller-Trumbore, edges inclusive, counter-clockwise from the origin
  front-facing). A candidate test is spliced in where a non-opaque triangle is
  met; `acceptFirstHit` and `cullBackFaces` are honoured as in hardware. A
  program that traces carries both forms (`GeneratedShader::rayQueryFallback`)
  and compiles the one its device takes.
- **The structures.** A bottom level is one storage buffer: a linear BVH
  over its triangles (Karras 2012: Morton codes over the triangles' centres, a
  bitonic sort, the hierarchy from the sorted codes, boxes climbed up with
  atomics) followed by the triangles, all built by compute kernels on the GPU
  (`RayTracing/ComputeBvhKernels.h`), recorded where a hardware build would be.
  A top level is one storage buffer too: a header, a linear BVH over the
  instances' world boxes, built the same way, the instances (world-to-object
  rows, computed on the CPU), and a copy of every bottom level it references.
  A refit keeps the order and the hierarchy and climbs the boxes again, at
  both levels; it allocates nothing.
- **The records** (`Codegen/RayQueryFallbackLayout.h`). Every record is four
  32-bit words, read as a `UInt4`; a float is stored as its bits. A top
  level's buffer holds, in order:
  - the header, one record: (instance count, first top-level node record,
    first instance record, last record).
  - nodes, two records each: (minimum, link) then (maximum, escape). A link
    with `leafFlag` set is a leaf, holding the triangle or instance below it;
    any other link is the node's first child, taken when the ray meets the
    box. `escape` is the next node to visit when the ray misses the box or the
    node is done: its next sibling, or an ancestor's, `endLink` past the last.
    A tree's root is its node 0, and a tree over n leaves has `2n - 1` nodes
    (`nodeCountFor`), inner nodes first.
  - instances, four records each: the three rows of the world-to-object
    matrix, then (first node record of its bottom level, first triangle record
    of it, id, mask).
  - each referenced bottom level, copied whole: its nodes, then its triangles,
    three records each: (v0, primitive index), (v1, geometry index),
    (v2, flags), with `opaqueFlag` set in flags for an opaque run.
- **Binding cost.** The scene takes one storage-buffer slot on either path:
  the `Uniform<AccelerationStructure>` slot binds the top level's buffer as a
  read-only storage buffer. A shader that traces needs no more bindings than
  its others, well within WebGPU's default limits.
- **Limits.** A bottom level of the fallback holds at most 65535 x 32
  triangles (`ComputeBottomLevel::maxTriangles`; split a larger mesh) and a
  top level at most as many instances (`ComputeTopLevel::maxInstances`): the
  kernels that build a level dispatch up to two threads per leaf, in groups of
  64, and D3D12 and Vulkan take a 1D dispatch as one row of at most 65535
  groups. A bottom level's vertex offset and stride must be multiples of four
  bytes and its index offset a multiple of the index size. Those that do not
  fit make an invalid structure, with a log line. Traversal is unmeasured at scale: the suite's 6,000 rays over 160
  instances take under a millisecond either way on an M4 Max and an RTX 5070 Ti,
  too little to rank them; expect hardware to pull ahead on large scenes.
- **Reads stay in bounds.** FXC flattens a branch and loads both of its sides,
  and D3D12 binds a storage buffer as a root descriptor, which checks no
  bounds, so a load an untaken branch would make still has to land inside its
  buffer. The build kernels clamp their indices, and the walk clamps every
  record it reads to the last one, which the header carries.

`Apps/GPU/RayTracedShadows` traces on every device, the web included, and
logs which path it took.

**Precompiled shaders.** `eacp_add_precompiled_shaders` handles a program that
traces like any other, at the versions a ray query needs: MSL raised to 2.4
(macOS 12, iOS 15), SPIR-V 1.4 under every target's name, and D3D12 as Shader
Model 6.5 DXIL alone, with no DXBC beside it, which the runtime loads only on a
device with ray queries. It compiles the fallback's form too, for every
backend (DXBC and DXIL on D3D12, under every override set a shader set lists),
so a device without ray queries also loads its blob. WebGPU takes no
precompiled shaders; its WGSL, the fallback's form, is compiled at run time.

## Running a kernel on the CPU

`eacp-cpu-compute` (`CpuCompute/`, namespace `eacp::GPU::CpuCompute`) runs a
compute kernel on the calling thread, over plain arrays, with no device at all.
It is an interpreter over the graph the kernel already recorded — the one the
emitters print — so the kernel the GPU runs and the kernel the CPU runs are one
source and cannot drift. Two things want it. An audio plugin or a DSP process
whose filter bank is a `ComputeProgram` wants that same kernel inside its audio
callback, synchronously and without allocating, and on a machine where no
device came up — a Linux box with no Vulkan driver, where `ComputePass` drops
the work. And every numeric check of the emitters used to need a device; the
interpreter is a second oracle that runs on every CI lane and, where a device
exists, is cross-checked against the GPU's readback of the very same kernel. It
is not a replacement for the GPU on throughput.

The target links `eacp-gpu-codegen` and nothing device-related, so it builds
everywhere, a driverless Linux box and `-DEACP_BUILD_GRAPHICS=OFF` included. It
is optimised in every configuration, Debug too — `eacp_force_optimization`'s
`-O3 -ffp-contract=off` plus `-fno-math-errno` — since an interpreter at `-O0`
is of no use to an audio thread.

### The kernel, without the device

`ComputeProgram` is two classes. `ComputeKernel` (`Codegen/ComputeKernel.h`) is
everything that is not a device: the members, `define()` and its whole
vocabulary, `compile()`, `graph()`, `source()`, `groupShape()` — and it links
against `eacp-gpu-codegen` alone. `ComputeProgram` derives from it and adds
`prepare()`, the pipeline and the bind. So every existing kernel already *is* a
`ComputeKernel`, the executor takes it as it stands, and nothing about writing
or dispatching one on the GPU changed. A product that never touches a GPU
derives from `ComputeKernel` instead, writes the struct identically, and links
no `eacp-gpu`.

```cpp
struct GainKernel final : ComputeKernel     // or ComputeProgram: the same
{
    GainKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * gain);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<Float> gain;
    EACP_SHADER(input, output, gain)
};

// Once, off the audio thread: the plan and every word of its scratch.
auto kernel = GainKernel {};
auto executor = CpuCompute::Executor {kernel};
auto bindings = CpuCompute::Bindings {};

// Every block, on the audio thread: nothing here allocates.
bindings.set(kernel.input, std::span {in, frames});
bindings.set(kernel.output, std::span {out, frames});
kernel.gain = level;
executor.dispatch(bindings, static_cast<int>(frames));
```

### Binding and dispatching

`Bindings` is a fixed table of `ComputePass::portableBufferSlots` slots — eight,
the limit every GPU backend shares, kept so a kernel that runs here also runs
there — filled by typed
`set` overloads that take the kernel's own member, so the slot comes from its
handle: a `std::span<const float>` for an `InputBuffer`, `std::span<float>` for
an `OutputBuffer`, `std::uint32_t` spans for `UIntInputBuffer`,
`UIntOutputBuffer` and `AtomicBuffer`, a `std::span<const std::int32_t>` for an
`IntInputBuffer`, a `std::span<std::int32_t>` for an `IntOutputBuffer` or an
`IntAtomicBuffer`, `std::uint16_t` spans of binary16 bits for a
`HalfInputBuffer` or `HalfOutputBuffer`, and for a `StructInputBuffer<T>` or
`StructOutputBuffer<T>` a `std::byte` span laid out as `StructLayout<T>` says
(`StructBufferData<T>::bytes()`) or a span of host records whose size is the
stride. A `set` stores a pointer and a count and
nothing else, so a callback rebinds every block for free; the memory stays the
caller's and must outlive the dispatch. The handles `ShaderBuilder` hands back
take the same overloads, so a bare graph binds the same way. The check is at
dispatch, not at `set`: a slot the kernel reads or writes that is unbound, or
bound with the wrong element type or access, refuses the dispatch. A slot bound
to an empty span runs, reading 0 and dropping stores.

`Executor {kernel}` is the plan plus one workspace. The constructor decodes the
graph once, refuses what it cannot run, and allocates every word a dispatch
touches. A refusal is `isValid()` false with a `reason()` naming the construct,
logged once, there — and every dispatch then returns false. It refuses
textures (`Sample`, `Fetch`, a `WritableTexture2D` store), a render graph, more
than eight storage buffers, uniforms over 4 KB (`Plan::maxUniformWords`,
Metal's `setBytes` limit), a group over 2^20 threads, a SIMD-group matrix in a
group that is not a whole number of 32-lane SIMD groups, and a store into a
read-only slot. `Executor {graph}` takes a bare `ShaderGraph` instead, with its
uniforms set by slot through `setUniform`. The kernel must outlive the
executor, which is neither copyable nor movable.

A kernel can run as compiled C++ instead.
`emitExportedNativeKernel(graph, setName)` (`NativeKernelEmitter.h`) returns a
source file and its identity, or a `reason` for the first construct it has no
C++ for, and `emitNativeKernelRegistrations(identities, setName)` the one file
that registers their functions (`NativeKernelRegistry.h`). The target links
ESIMD, takes the kernels' files through `esimd_target_kernel_sources` and the
registration file as an ordinary source. `setName` is an identifier of that
target's own. In the executable or plugin they are linked into, every `Executor`
constructed for a kernel generating the same code then runs it:
`usesNativeKernel()` says whether one was found, and `setNativeKernel(nullptr)`
interprets anyway. The code is matched by a hash of its text, so a changed body,
constant, group width, slot or uniform order, or name interprets; so does an
executor given `PlanOptions::overrides`. With nothing registered a constructor
does no more than check that; otherwise it generates the text to hash it. A file
linked through a static library needs its object kept, since nothing refers to
it. Unload a plugin's kernels only after the executors that run them are gone.
`eacp_add_precompiled_shaders(... CPU_KERNELS)` does all of this in the build
("Compiling kernels for the CPU at build time").

The dispatch forms are `ComputePass`'s: `dispatch(bindings, count)`, `(bindings,
width, height)` and `(bindings, width, height, depth)` in threads, rounded up to
whole groups of `groupShape()` behind the same bounds guard, and
`dispatchIndirect(bindings, arguments, guardCount, offsetInElements)` for a 1D
kernel, reading `DispatchArguments` group counts from a `std::span<const
std::uint32_t>` another CPU dispatch may have written. Each returns whether it
ran: false only for an invalid plan, a kernel of another rank or a bad slot. An
extent of zero, or arguments holding no whole `DispatchArguments` at the
offset, run nothing and return true. Uniforms are read at dispatch: the executor
walks the kernel's members every time, so `kernel.gain = …` a moment before is
what it sees.

A dispatch can be split over threads of the caller's. `prepareDispatch` (and
`prepareDispatchIndirect`) takes the same arguments, resolves the bindings,
sizes the grid and copies the uniforms into a `PreparedDispatch` — a plain
value whose `groupCount()` groups are numbered x fastest — and `dispatchGroups
(prepared, first, count, workspace)`, which is `const`, runs any range of them.
The range is clamped to `[0, groupCount())`, so equal shares with a short last
one need no arithmetic at the edge. Each thread brings a `Workspace` of its own,
made from `executor.plan()` ahead of time. A workspace made from another plan
or a dispatch prepared by another executor is refused — false, nothing run —
since each plan carries a serial both record. There is no pool: the threads are
the host's workers or a render thread. `dispatch` itself is one prepare plus
`dispatchGroups` over the whole range in the executor's own workspace.

### What each construct becomes

A thread group runs in lockstep: every value is an array over the group's
lanes, each statement runs for all of them before the next, and `if` and
`loop` narrow an execution mask. Arithmetic runs on every lane, masked or not —
which is why every operation below is total — and only stores, atomics and
assignments are masked.

| Construct | On the CPU |
| --- | --- |
| `threadId`, `localId`, `groupId` | lane `l` is the flat local index, x fastest, as the emitter's `lane` is |
| the bounds guard | lanes past the extent start inactive; a kernel with a barrier has no guard and every lane of a partial group runs, as on the GPU |
| `switchOn` | the selector once, then each clause in order under the lanes its labels name; the default under the lanes no label names |
| `returnEarly()` | the lanes leave every enclosing mask and every enclosing loop for the rest of the dispatch |
| a continuing block, `breakLoopIf`, `forLoop` | the continuing runs after the body under the lanes still in the loop, continued ones included; break-if takes out the lanes it holds for |
| `shared<T>` | one array per group, zero-filled at group start |
| `privateArray<T, N>()` | N elements per lane in the workspace, sized at construction; the declaration fills the active lanes' elements, each lane reads and writes the element its own clamped index names |
| a matrix | its columns one after another, components per lane; every product sums in ascending order, unfused |
| `barrier()` | nothing: statement order already is the barrier |
| `groupSum`, `simdSum`, `simdMax`, … | a fold over the group or each 32-lane block in the fallback's halving order, so a float sum rounds as it does on D3D12 and Vulkan |
| buffer atomics, their loads and stores | `std::atomic_ref`, relaxed, lanes in ascending order, each lane getting the old value: `fetch_add`/`sub`/`and`/`or`/`xor` and `exchange`, a `compare_exchange_weak` loop for max and min (signed on an `Int` element), `compare_exchange_strong` for the compare-exchange — real atomics, since groups split over threads by `dispatchGroups` reach the same words at once |
| `sharedAtomic<T>` | a plain read-modify-write per lane in ascending order: a group's threadgroup memory is its own workspace's |
| `simdGroupIndex()` | `lane / 32` |
| `localIndex()`, `simdLaneIndex()`, `simdGroupSize()` | `lane`, `lane % 32` and 32, filled once with the workspace |
| `groupCount()` | the dispatch's groups per axis, an indirect dispatch's arguments included |
| the SIMD-group matrix | a dense 8×8 per SIMD group; the product is the accumulator plus the terms in ascending `k`, unfused; packed half and bf16 loads widen as they load |
| `eacpErf`, the packed reads, … | the public C++ twins in `CpuCompute/Helpers.h` (`errorFunction`, `readHalf`, `packHalf2`, …), which the tests' references use too |
| `sin`, `cos`, `tan`, `atan`, `atan2`, `tanh`, `saturatingTanh`, `exp`, `exp2`, `log`, `log2`, `log10`, `pow` | [ESIMD](https://github.com/eyalamirmusic/ESIMD)'s vector kernels, accurate to the bounds below, the same bits on every CPU and in every lane |
| half buffers, `Half` arithmetic's rounding, `readHalf`, `unpackHalf2`, `packHalf2`, `quantizeToF16` | ESIMD's half-float conversions over the whole row, the bits the `CpuCompute/Helpers.h` twins give |
| arithmetic, comparisons, `select`, conversions, rounding, `min`, `max`, `clamp`, `mix`, `sqrt` and the vector and matrix products | a vector kernel over the whole row (`CpuCompute/LaneKernels.h`), compiled at the target's own instruction set and, in an x86-64 build, for AVX2 too, the widest this CPU runs chosen at run time; the bits the `std::` function or the operator gives per lane, never contracted, with zeros and NaNs in `min`, `max` and `clamp` as in the table of differences below |
| the rest of the math set, `erf` and `erfc` | the `std::` function per lane, IEEE single precision, never contracted |

The vectorised functions differ from the correctly rounded result by at most:

| Function | Error | Edges |
| --- | --- | --- |
| `sin` | 3.7 ULP for \|x\| ≤ 65536, or 1e-9 absolute beside a multiple of π | beyond, 2.2e-6 absolute up to 205000, then about \|x\| · 2^-24; past 2^22, 0; an infinity gives NaN |
| `cos` | 2.3e-7 absolute for \|x\| ≤ 65536; 2.9 ULP while \|cos x\| > 0.5 | near its zeros the relative error is unbounded and the sign can be wrong; beyond, as `sin`; past 2^22, 1; an infinity gives NaN |
| `tan` | 2 ULP for \|x\| ≤ 65536 | beyond, the angle is off by about \|x\| · 2^-24, so a result beside a pole can be far off, its sign included; past 2^22, 0; an infinity gives NaN |
| `atan` | 1.5 ULP | ±π/2 at ±infinity |
| `atan2` | 1.8 ULP | the C function's value for every zero and infinity, signs included |
| `tanh`, `saturatingTanh` | 1.35 ULP | exactly ±1 from \|x\| ≈ 9.01 |
| `exp` | 1 ULP | infinity above about 88.72; a result that would be subnormal is 0 |
| `exp2` | 1.25 ULP | exact at whole numbers; infinity from 128; 0 below -126 |
| `log` | 1 ULP | -infinity at ±0, NaN below |
| `log2` | 1.5 ULP | exact at powers of two; -infinity at ±0, NaN below |
| `log10` | 0.52 ULP | exact at powers of ten; -infinity at ±0, NaN below |
| `pow` | 0.55 ULP | the C function's special values, so a negative base gives NaN unless the exponent is whole; a result that would be subnormal is 0 with its sign |

A NaN stays a NaN in all of them, except that `pow(x, 0)` and `pow(1, y)` are 1
for any `x` and `y`. `sinh`, `cosh` and the `exp` inside `erf` and `erfc` are
`std::`'s, so `sinh(x)` and `(exp(x) - exp(-x)) / 2`, say, may round differently.

What the GPU leaves undefined, the CPU defines:

| Case | GPU | CPU |
| --- | --- | --- |
| buffer read out of bounds, or from an empty span | Metal undefined; D3D12/Vulkan read 0 | 0 |
| buffer store or atomic out of bounds | Metal undefined; D3D12/Vulkan drop it | dropped; the atomic yields 0, a compare-exchange `exchanged` false |
| shared or constant array out of bounds | undefined | reads 0, store dropped; an atomic yields 0 |
| private array or matrix column out of bounds | defined: the index is clamped into range, as graph nodes, on every backend | the same clamp |
| `atomicCompareExchangeWeak` failing spuriously | Metal may; D3D12/Vulkan never do | never: it is strong |
| integer `/` or `%` by zero | undefined, or all-ones on D3D | 0 |
| `INT_MIN / -1`, `INT_MIN % -1` | undefined | `INT_MIN`, 0 |
| shift by 32 or more | masked by the hardware | amount `& 31` |
| float to int out of range, NaN | saturates | saturates; NaN is 0 |
| float `min`, `max`, `clamp` and the min/max reductions, of zeros of opposite sign or a NaN | either zero; Metal's fast math and Vulkan may return the NaN | -0 is below +0; the number, or the first operand if both are NaN; on ARM a signalling NaN may give a quiet NaN instead |
| `round` at an exact half | Metal away from zero; D3D12/Vulkan to even | away from zero |
| `fma` | Metal fused; D3D's `mad` and Vulkan may round the product first | fused, `std::fma` |
| `quantizeToF16` between two halves | Metal and Vulkan to nearest even (GLSL's helper rounds in integer bits rather than trusting `packHalf2x16`, which Mesa leaves unrounded); D3D towards zero | to nearest even |
| `packHalf2` between two halves | Metal to nearest even; D3D towards zero; Vulkan the driver's `packHalf2x16` | to nearest even |
| a barrier under divergent control flow | undefined | nothing |
| a `returnEarly()` some threads of a group take ahead of a barrier, fold or SIMD-group op | undefined | the returned lanes take no part |
| a reduction under divergence | undefined | inactive lanes give the fold's identity; only active ones receive it |
| a SIMD-matrix op under divergence | undefined | the whole fragment, with the first active lane's operands, if any lane is active |
| threadgroup memory, shared atomics included, and fragments at group start | uninitialised | zero |

### The realtime contract

Constructing an `Executor`, a `Plan` or a `Workspace` allocates, and so does
the kernel's own constructor, which records the graph; all of it belongs off
the audio thread. `Bindings::set`, `setUniform`, every `dispatch` form,
`prepareDispatch` and `dispatchGroups` allocate nothing, take no lock, log
nothing and make no system call —
`Executor/aDispatchAfterTheFirstAllocatesNothing` and its siblings replace the
global `operator new` to prove it. What breaks the contract is making a
workspace per call rather than per thread, sharing one executor's `dispatch`
between threads (only `dispatchGroups` is `const`), and a denormal-heavy signal
on x86: the executor leaves the thread's flush-to-zero state as the host set
it. `RealtimeCompute`'s `cpuOnMiss` runs an executor under this contract for the
blocks the GPU does not answer: **A kernel behind an audio callback** above.

`plan().footprintBytes()` is exactly what one workspace costs. Scratch is
shared between nodes whose lifetimes do not overlap, and a kernel with no
group-scope feature — no barrier, shared array, reduction, SIMD group or
atomic — runs several consecutive groups as one batch of about
`PlanOptions::targetBatchLanes` lanes, 1024 by default, which is most of the
interpreter's speed on a stream and multiplies its footprint by up to sixteen:
the benchmark's tone generator is 68 KB at the default and 3.9 KB at one group
per batch. `PlanOptions::maxBatchBytes` (192 KB) halves the batch until it
fits. A dispatch, or the end of a row of groups, with fewer groups than a batch
holds computes only those groups' lanes. A plugin holding many kernels should pass
`CpuCompute::Executor {kernel, CpuCompute::PlanOptions {1}}`, one group per
batch. Measured on Apple silicon, Release, over a million elements, the
interpreter takes 0.4–0.5× the time of a hand-written C++ loop for a tone or
a mix, 0.4–1.0× for a lone `tanh`, `exp` or logarithm and 3.7–5.1× for a crossfade or a smoothing filter, and 8–12× for path
binning over a large scene, whose lanes diverge.

### What it will not tell you

It is not bit-exact with the GPU and does not try to be: Metal compiles with
fast math, which may assume no NaN and flushes denormals, while the CPU is IEEE
with no contraction, so cross-checks compare within each suite's tolerance.
Binding the same memory to an input slot and an output slot is unsupported on
both — the GPU keeps a read hoisted across another slot's store
(`InPlace/aReadIsNotRefreshedByAnotherSlotsStore`), the CPU re-reads it per
statement, except in a generated kernel that runs in blocks, which reads a
block's inputs ahead of its stores. The CPU is not a race detector either:
lockstep with every statement evaluated before it commits turns a race inside a
group into a defined answer, the last lane winning. Across groups, serial groups
look sequential, a wide batch interleaves its groups by statement — so a different
`targetBatchLanes` can change a racy kernel's answer — and `dispatchGroups` on
several threads makes the order as real and as nondeterministic as a GPU's. A
race-free kernel gives the same bits every way. A barrier under divergent
control flow does nothing here; a kernel that relies on it doing more is
already broken on the GPU. And the uniforms are read on whichever thread
dispatches, unsynchronised, like any plain member: set them on one thread and
dispatch on another, and the synchronisation is yours.

`CpuComputeTests` (`Tests/CpuCompute/`) checks the executor's semantics, every
row above and the no-allocation cases; `CpuComputeBench` beside it times the
interpreter against hand-written loops. `GPUCodegenTests`' `…/runs` cases run
the graphs its string tests record, on every lane, and `GPUTests` carries a
CPU half in its compute suites through `Tests/GPU/CpuCrossCheck.h`, which runs
one kernel over plain arrays and, where a device exists, over buffers holding
the same data — the CPU half never self-skips, so the Linux lanes without a
driver check every kernel's numbers. `Apps/GPU/CpuCompute` dispatches one
kernel on both, compares and times them, and runs the CPU path alone where no
device came up.

## Mipmaps

```cpp
auto descriptor = TextureDescriptor {};
descriptor.width = 1024;
descriptor.height = 1024;
descriptor.mipmapped = true;

auto albedo = Device::shared().makeTexture(descriptor, pixels);
```

What this buys is the picture, not speed. A texture minified without mips samples
a scattering of individual texels, and *which* texels changes as the camera
moves — so a tiled floor or a detailed model shimmers and crawls at distance, and
no filtering at level 0 fixes it, because the information being aliased was
thrown away before the filter saw it. Off by default: a UI atlas or a video frame
is never drawn smaller than it is and would pay a third more memory for levels
nothing reads.

**The chain `mipmapped` builds is built on the CPU, by eacp, for every
backend.** Metal has `generateMipmapsForTexture` and D3D12 has no equivalent at
all — a chain there means a compute shader, a UAV per level and a root signature
to bind them. So for pixels the CPU already holds the choice was a GPU chain on
one backend against a hand-written one on the other, which is two filters
producing two pictures for the same texture, or one filter producing the same
bytes for both. Only the second can be checked by a test, and this library has
been wrong about a cross-backend detail often enough to prefer the version that
can be.

`mipmapped` on a texture created with no pixels — a render target, a kernel
output — builds nothing, since there is nothing to build from. `update()`
rebuilds the CPU chain; `update(region, ...)` and `updateSubresource` do not,
because a partial upload cannot know what the rest of the texture holds. Ask a
texture what it got with `mipLevels()`.

At an odd extent that filter drops the last row or column, so each level of a
1095-pixel picture sits a little off the one above. `buildPictureMipLevels`
(`Texture/MipChain.h`) resamples an odd extent bilinearly instead, which is what
Metal's `generateMipmapsForTexture`, and so `mipmapsOnDevice`, does: the two
agree to within 3 of 255 at any size. It takes RGBA8 and returns the levels
below level 0, for `makeTextureFromSubresources` with `mipLevels`, and is what
`UI::ImageCache` uploads. Like `buildMipChain` it is a pure function for any
thread. `mipmapsOnDevice` costs Metal about 180 MB of driver memory for about a
second, however small the texture.

### On the GPU

When level 0 is the GPU's — what a pass drew into a render target, what a
kernel wrote — or has just been replaced, `Frame::generateMipmaps` fills every
level below it from it, in order with the frame's passes:

```cpp
auto descriptor = TextureDescriptor {};
descriptor.width = 512;
descriptor.height = 512;
descriptor.renderTarget = true;
descriptor.mipLevels = mipLevelCount(512, 512);   // levels, no pixels

auto scene = Device::shared().makeTexture(descriptor);

{
    auto into = frame.beginPass(scene);
    into.draw(writer);                            // level 0
}

frame.generateMipmaps(scene);                     // levels 1 to 9 from it

auto pass = frame.beginPass();
pass.draw(reader);                                // samples the chain
```

Every slice gets its own chain — each face of a cube, each layer of an array or
a cube array — and a volume is filtered in z as well. `CommandBuffer` has the
same call off-screen, and either follows an `update()` or `updateSubresource()`
of level 0 to rebuild a stale chain where the CPU's would cost the upload of
every level: a streamed texture, a `.ktx` whose chain was not shipped
(`makeTextureFromSubresources` with level 0 alone and `mipLevels`).

No pass may be open, as for a copy. A texture of one level is nothing to do.
`Device::supportsMipGeneration(format)` says which formats a device filters
into a chain: never a block-compressed or an integer one, nor `RGB9E5Float`
(its chain is `mipmapped`'s, on the CPU), and a format it
refuses is refused with a trace, nothing recorded. Metal records
`generateMipmapsForTexture` on a blit encoder and takes every other format, the
32-bit floats where the device filters them. D3D12 dispatches eacp's own
kernel, a 2×2 (2×2×2 on a volume) box filter level by level through the
texture's per-level UAVs, which any texture of more than one level in a format
with typed UAV loads and stores is created with — it costs the resource
`ALLOW_UNORDERED_ACCESS` and a descriptor per level. Vulkan blits level to
level with `vkCmdBlitImage` and a linear filter, where the format has the blit
and linear-filter features. The weights are each API's own, so the three agree
to within a filter's rounding rather than to the byte; the CPU chain above is
the one that does.

**Or hand over a chain of your own**, which is `TextureDescriptor::mipLevels`:

```cpp
descriptor.mipLevels = mipLevelCount(1024, 1024);   // 11 levels in `pixels`

auto albedo = Device::shared().makeTexture(descriptor, pixels);
```

`pixels` is then those levels tightly packed, level 0 first, each one
`levelBytes(format, mipExtent(width, i), mipExtent(height, i))` — the layout
`buildMipChain` already produces, and `mipChainBytes` sizes the block. eacp
uploads them as they arrive and runs no filter of its own.

Two callers want this, and for different reasons. A block-compressed texture has
no other way to have a chain at all — 4x4 blocks cannot be averaged — and every
`.dds` file carries the one its compressor built. And a caller whose own filter
differs on purpose: Doom 3's mip builder preserves a zero border, so a projected
light's low levels stay dark at the edge where an unweighted average spills light
past it.

It is a descriptor field rather than an `update()` overload because both APIs fix
a texture's level count when the resource is created. `mipmapped` beside it is
refused rather than resolved — the two say opposite things about who builds the
chain — as are a count above `mipLevelCount` and null pixels on a texture only
the CPU fills. A render target or a kernel output may ask for levels with no
pixels at all, since the GPU fills them (a pass at `ColorTarget::level`, a
kernel at `setOutputTextureLevel(texture, slot, level)`), and a cube takes a chain
per face, slice-major: face 0's levels, then face 1's.

No new `TextureSampling` configuration is involved: mip filtering on a
single-level texture is what both APIs do anyway, so the filter and wrap
configurations still cover everything. That is also where a long-standing divergence was found —
D3D12's static samplers had always declared `MIN_MAG_MIP_LINEAR`, while Metal
left `mipFilter` at its default of `NotMipmapped`. Nothing could see it while no
texture had a second level — and neither could `sample(t, uv, level)`, which
names a level instead of letting the hardware pick one from the derivatives, and
read level 0 whatever it asked for because level 0 was all there was.

## Arrays, cube arrays and volumes

```cpp
auto descriptor = TextureDescriptor {};
descriptor.width = 256;
descriptor.height = 256;
descriptor.kind = TextureType::TwoDArray;   // or CubeArray, ThreeD
descriptor.arrayLength = 8;                 // layers; cubes of a CubeArray
descriptor.mipLevels = mipLevelCount(256, 256);

auto layers = Device::shared().makeTextureFromSubresources(descriptor, subresources);
```

`TextureType` is the shape: `TwoD`, `Cube` (the same as `cube = true`),
`TwoDArray`, `CubeArray` and `ThreeD`, with `arrayLength` layers (cubes, for a
cube array) and `volumeDepth` images. The shader declares the matching type —
`texture2d_array`, `texturecube_array`, `texture3d` in MSL, `Texture2DArray`,
`TextureCubeArray`, `Texture3D` in HLSL, `sampler2DArray`, `samplerCubeArray`,
`sampler3D` in GLSL — and binds through the same `setFragmentTexture`,
`setVertexTexture` and `setInputTexture` as a 2D one. The shader graph has the
2D array, `Uniform<Texture2DArray>` (`ShaderBuilder::textureArray`) sampled as
`sample(t, uv, layer)` for a `Float4`, and the depth array beside it (see
"Depth"); no cube array or volume type yet, which hand-written shaders have.

A **slice** is one 2D image of one level: a layer, a face (`layer * 6 + face`
on a cube array) — the index `TextureRegion`, `TextureCopyRegion`,
`ColorTarget` and `Texture::slices()` speak. A volume has one slice and
addresses its images by z, which is what `ColorTarget::slice` names on one.
A pass renders into any level and slice of a target, or a run of slices at once
(see "A level, a slice, or several layers at once"), and a kernel reads and
writes any level.

Three ways in:

- `makeTexture(descriptor, pixels)` with every slice tightly packed one after
  another, each slice's levels together when `mipLevels` says there are any
  (a volume is level after level instead, each level its depth's worth of
  images). `mipmapped` builds every slice's chain from its level 0.
- `makeTextureFromSubresources(descriptor, subresources)`, a
  `TextureSubresource {level, slice, pixels, bytesPerRow, bytesPerImage}` per
  level of each slice — what a `.dds` or `.ktx` container hands over. With
  `mipmapped` and level 0 alone, eacp builds the rest. Subresources not named
  are left unwritten, so `mipLevels` with an empty list is allowed here.
- `updateSubresource(region, pixels)` afterwards, a `TextureRegion {level,
  slice, origin, size, bytesPerRow, bytesPerImage}` naming any box of any level
  of any slice (z and depth on a volume); `readSubresource(region, dst)` is its
  mirror. A compressed region is block-aligned or runs to the level's edge.
  Neither rebuilds a chain eacp built; `Frame::generateMipmaps` after an update
  of level 0 does, on the GPU (see "Mipmaps").

Refused at creation: `arrayLength` on a kind without layers, `volumeDepth` on
anything but a volume, `cube` beside a kind other than `TwoD` or `Cube`, a
multisampled kind other than `TwoD`, a volume that is compressed or a render
target with depth, stencil or `sampleableDepth`, and a cube array where
`Device::supportsCubeArrays()` says no. A kernel writes a cube or a cube array
as the 2D array of its slices, through `ComputePass::setOutputTextureAsArray`.
`Device::maxTextureLayers()` and `maxTextureSize3D()` are the limits (2048 on
Metal and D3D12, the device's own on Vulkan).

On Metal a render target's pixels are in private storage, so an upload to one
goes through a staging buffer and a blit on the queue rather than
`replaceRegion`. D3D12 creates the resource with the kind's array size (a
`TEXTURE3D` for a volume) and the matching SRV and UAV dimension; Vulkan an
image of `slices` layers (`CUBE_COMPATIBLE` for the cube kinds, `imageCubeArray`
enabled where offered) with a view of the kind's type.

## Texture formats

| Format | Notes |
| --- | --- |
| `RGBA8Unorm`, `BGRA8Unorm` | The ordinary ones |
| `R8Unorm` | One byte per pixel, sampled as `(r, 0, 0, 1)` — masks, palette indices |
| `RG8Unorm` | Two, sampled as `(r, g, 0, 1)` — an NV12 frame's chroma plane |
| `RGBA16Float` | The float format to reach for |
| `RGBA32Float` | When the mantissa really is the point |
| `R32Float` | One full-precision channel — a depth copy, a distance field |
| `R16Float`, `RG16Float` | One or two half channels — an occlusion term, a motion vector |
| `RG32Float` | Two full floats |
| `R16Unorm` | One 16-bit normalised channel — a height map, a 16-bit depth copy |
| `R32Uint` | One 32-bit unsigned integer — an id, a count; read, never filtered |
| `RGBA8UnormSrgb`, `BGRA8UnormSrgb` | The ordinary ones holding colour: decoded to light when sampled, encoded when rendered into |
| `RG16Unorm`, `RGBA16Unorm` | Sixteen normalised bits a channel — a normal map, a 16-bit PNG |
| `RGB10A2Unorm` | 10:10:10:2 in one word, red lowest |
| `RG11B10Float` | Three unsigned small floats in one word — an HDR colour at half `RGBA16Float`'s cost |
| `RGB9E5Float` | Three nine-bit mantissas sharing a five-bit exponent — HDR colour, sampled only |
| `R8Uint` … `RGBA32Uint`, `R8Sint` … `RGBA32Sint` | Every 8-, 16- and 32-bit integer shape in one, two and four channels; read, never filtered |
| `BC1RGBA`, `BC2RGBA`, `BC3RGBA`, `BC7RGBA` | Block-compressed — DXT1/3/5 and BC7 |
| `BC1RGBASrgb` … `BC7RGBASrgb` | The same four, decoded from sRGB |
| `BC4RUnorm`, `BC4RSnorm`, `BC5RGUnorm`, `BC5RGSnorm` | One and two block-compressed channels — a mask, a normal map |
| `BC6HRGBUfloat` | Block-compressed unsigned half-float RGB — an environment map |

The float formats are not an optimisation. Eight bits per channel cannot hold a
value above 1 and quantise everything below it, so a pass that feeds back into
itself — a trail, a fluid, a running average — loses a little of its state every
frame and settles into a flat colour it can no longer leave.

Prefer `RGBA16Float`. Neither backend guarantees a device can *filter* a full
float texture, so a shader sampling one anywhere but at a texel centre would
come back nearest-neighbour on some machines and bilinear on others; half
filters everywhere eacp runs and holds far more range than a colour needs.

The block-compressed formats are for content that **arrived** compressed — a
`.dds` file, an atlas some tool produced. eacp neither compresses nor
decompresses: the blocks go to the device as they came off disk, which is what
saves the decode at load and the four- or eightfold texture memory afterwards. A
4x4 block is one 8-byte record (BC1, so an eighth of RGBA8) or one 16-byte record
(BC2, BC3, BC7, so a quarter), and every size is therefore counted in whole
blocks — `levelBytesPerRow`, `levelRows` and `levelBytes` are what to measure an
upload with, and `bytesPerPixel` answers 0 for them because there is no such
number.

```cpp
descriptor.format = TextureFormat::BC1RGBA;   // 8 bytes per 4x4 block
descriptor.mipLevels = levelsInTheFile;       // the compressor's chain

if (Device::shared().supportsBlockCompression())
    texture = Device::shared().makeTexture(descriptor, fileBytes);
```

Ask the device first: a texture in a format it refuses is invalid rather than
quietly something else, exactly as a refused `sampleCount` is. Every Mac and
every Direct3D device answers yes; an Apple-family iOS GPU mostly does not.

Every uncompressed format but `RGB9E5Float` is a render target, its
`PixelFormat` the one `pixelFormatFor` hands back (and `textureFormatFor` the
way back); `isRenderableFormat` answers which. The `Uint`
and `Sint` formats are integer attachments, written as a `uint` or an `int` by
the fragment function and never blended — a blend preset left on a pipeline
writing one is dropped rather than failing it — and read by a shader that
declares `texture2d<uint>` or `<int>`, `Texture2D<uint4>` or `<int4>`,
`usampler2D` or `isampler2D`, through `read`, `Load` or `texelFetch`. None of
them gets a mip chain from `mipmapped`, there being nothing to average in an id.
Which formats a kernel can write is the device's answer (see "Textures a kernel
writes"); no sRGB format is one of them anywhere. `textureFormatTraits` is the
whole of what eacp knows about a format in one table — bytes per texel or per
block, channels, `TextureFormatKind` (`Unorm`, `Snorm`, `Float`, `Uint`,
`Sint`) and whether it is sRGB — and `isIntegerFormat`, `isSrgbFormat`,
`formatChannels` and the rest answer from it.

**sRGB is how a format says its bytes are colour rather than numbers.** A shader
sampling `RGBA8UnormSrgb` gets linear light, decoded per texel *before* the
filter, so the texel between a black one and a white one is half the light (0.5)
rather than the decode of half the code value (0.21). A pass rendering into one
writes linear light and the hardware encodes it, blending in light first: two
additive draws of 0.25 store 188, the encoding of 0.5, not 137 + 137. That is
the gamma a lit scene needs, and the only way an 8-bit target holds one without
banding the darks. `read()` and `update()` move the encoded bytes untouched;
`srgbFormatFor` and `linearFormatFor` swap a format for its twin, the same
bytes decoded the other way. A chain eacp builds for one on the CPU averages in
light — decoded, averaged, encoded — as `generateMipmaps` does on Metal and
Vulkan; D3D12's chain kernel needs a typed UAV no sRGB format has, so there
`supportsMipGeneration` answers no and `mipmapped` is the way.

**`RGB9E5Float` is sampled, never rendered into.** Three nine-bit mantissas,
red lowest, scaled by one five-bit exponent at the top of the word
(`mantissa × 2^(exponent − 24)`, no implied leading one): HDR colour in four
bytes with more precision than `RG11B10Float`, for a light probe or an
irradiance map baked offline. All three APIs sample and filter it; none
promises to render into it (Metal does on Apple GPUs only) or to store to it
from a kernel, so a `renderTarget` or `computeWrite` texture in it is invalid,
like a block format's, and it has no `PixelFormat`. It uploads, updates, reads
back and copies as any 32-bit format does, and `mipmapped` builds its chain on
the CPU, decoding to float, averaging and encoding again.

A compressed texture cannot be a render target or a kernel output, `read()` and
`update(region, ...)` are no-ops on one, `update(pixels)` takes the same packed
block the constructor took with `bytesPerRow` at 0, and `mipmapped` gives it
exactly one level — the CPU filter averages texels and a block is not four
numbers to average. `mipLevels` is how it gets a chain. BC4 is 8 bytes a
block and one channel, BC5 16 bytes and two (each unsigned or signed), BC6H 16
bytes of unsigned half-float RGB; the BC sRGB twins decode like
`RGBA8UnormSrgb`.

Depth as a texture format the caller chooses — `D16`, `D24S8`, `D32FS8` beside
the `D32F` eacp always makes — is not here yet. Depth is a plane of a render
target (`TextureDescriptor::depth`, `stencil`), its format fixed at `D32F` or
`D32F` with stencil, and the pipeline's attachment format is derived from the
same two flags, so a chosen format is a field on the descriptor, on the
pipeline and on `GPUView` together, and a D24S8 refusal on every Apple-silicon
Mac.

## Sampling

How a texture is sampled belongs to the *shader*, not to the `Texture`, which is
a deliberate break from the obvious design and has a Windows driver bug behind
it. See [`SAMPLERS.md`](SAMPLERS.md).

A shader written by hand, or imported from another engine, can instead take its
sampler per draw. `Device::makeSampler(SamplerDescriptor)` describes one — wrap
per axis (clamp, repeat, mirror, border), min/mag/mip filter, anisotropy, a
comparison function for shadow lookups, border colour, LOD clamp — and returns a
`Sampler` the device keeps: an equal descriptor gives back the same native
object, so asking per draw costs a hash lookup. The overloads taking one bind it
beside the texture:

```cpp
auto tiled = device.makeSampler({.addressU = SamplerAddressMode::Repeat,
                                 .addressV = SamplerAddressMode::Repeat,
                                 .minFilter = SamplerFilter::Linear,
                                 .magFilter = SamplerFilter::Linear,
                                 .mipFilter = SamplerMipFilter::Linear});

pass.setFragmentTexture(floor, 0, tiled);
pass.setFragmentDepthTexture(shadowMap, 1, shadowCompare);
```

The shader declares the sampler where the slot puts it: an MSL
`sampler s [[sampler(slot)]]` argument, an HLSL
`SamplerState s : register(s<8 + slot>)` (`RenderPass::samplerRegisterBase`; a
`SamplerComparisonState` for a comparison sampler), or on Vulkan the combined
`sampler2D` / `sampler2DShadow` at the texture's own binding. Shaders built with
the codegen layer keep sampling the way they declared, unless they declare a
sampler binding of their own (see "Samplers as bindings"), and the `TextureSampling`
overloads are the same cache under eight fixed descriptors
(`SamplerDescriptor::from`). `Device::supportsPerBindSamplers()` is false on the
one D3D12 driver whose sampler tables cannot be trusted, where the per-bind
registers hold a fixed linear/repeat sampler instead; `SAMPLERS.md` says which
and how to override it.

### Textures in the vertex stage, and how many slots

A vertex shader samples too - a height map raising a terrain grid, a shadow map
read per vertex. `setVertexTexture` and `setVertexDepthTexture` are the
fragment binds' siblings, with the same `TextureSampling` and `Sampler`
overloads:

```cpp
pass.setVertexTexture(heightMap, 0, nearest);
pass.setVertexDepthTexture(shadowMap, 1, shadowCompare);
```

The vertex function samples with an explicit level - `sample(s, uv, level(0))`
in MSL, `SampleLevel` or `SampleCmpLevelZero` in HLSL, `textureLod` in GLSL.
The codegen layer reaches it through `vertexStage` (see "Statements in the
vertex stage"), and `ShaderProgram::bindTextures` makes these binds for every
slot the vertex function reads.

| | texture slot `n` | its per-bind sampler | slots per stage | stages share a slot |
| --- | --- | --- | --- | --- |
| Metal | `texture(n)` in each stage | `sampler(n)` in each stage | 16 (16 sampler indices; 31 texture ones) | no |
| D3D12 | `t<n>` | `s<8 + n>`, slots 0 to 7 | 16 (buffers start at `t16`) | yes |
| Vulkan | binding `8 + n`, a combined image sampler | the same binding | 16 (bindings 8 to 23) | yes |
| WebGPU | binding `17 + n` | binding `33 + n` | 16 (the default per-stage limits) | yes |

`Device::maxTextureSlots()` is the device's own count and a bind past it is
dropped; `RenderPass::maxStageTextureSlots` (16) is what every backend has, the
codegen layer's `maxTextureSlots` included, and compute keeps to
`maxComputeTextureSlots` (8) everywhere. D3D12 gives only slots 0 to 7 a
per-bind sampler (`Device::maxSamplerSlots()`): shader model 5.0 has sixteen
sampler registers and the eight static ones hold `s0..s7`, so a sampler bound
past them is dropped and the texture samples through its declared
`TextureSampling`. On D3D12 and Vulkan a
slot is one binding both stages see: the D3D12 texture and sampler tables are
visible to every stage, which costs no root-signature space where a table per
stage would need sixteen DWORDs it does not have, and Vulkan declares each
combined image sampler for both stages. A vertex bind and a fragment bind at
one slot are then the same bind, the last winning, and
`Device::stagesShareTextureSlots()` says so; Metal keeps an index space per
stage. Portable code binds one texture per slot across the two stages, which is
bgfx's model too.

## Driver quirks

One more D3D12 operation is known to be refused by a shipping driver — the
Parallels virtual GPU removes the device outright on a region read-back — and
the backend routes around it when it finds it is on such a driver. It finds out
by trying: before the real device is created, a throwaway device records the
operation and is asked to close the list, and a refusal sets the matching flag
in `DriverQuirks`. Nothing is identified by name, so a fixed driver drops the
workaround by itself and an unknown driver with the same gap picks it up.
`EACP_D3D12_QUIRKS=1` sets every flag without asking, which is how the
fallback paths are run against WARP.

Two flags are set by adapter instead, for bugs a recording cannot reveal
because the operation runs and answers wrong: per-bind sampler tables on
Qualcomm adapters, and ray queries on WARP, which now and then commits a
triangle nearer than the ray's `TMin` at that triangle's exact distance, so
`Device::supportsRayQueries()` is false there and tracing takes the compute
fallback ("Ray queries" above).

One needs no flag: the Parallels driver silently drops a copy between a texture
and a buffer that ends before the last row's padding, which is where the total
from `GetCopyableFootprints` ends, so staging and read-back buffers are sized by
`paddedCopyBytes` on every adapter. `RowPadding/` in `GPUTests` is the test.

Vulkan has a `DriverQuirks` of its own, set by driver when the device is
picked. Its one flag is for lavapipe, Mesa's CPU driver, with subgroups
narrower than 8 (llvmpipe's are 4 wide with aarch64's 128-bit NEON): its
radix sort assumes 8-wide subgroups and crashes building any acceleration
structure, so `Device::supportsRayQueries()` is false there and tracing takes
the compute fallback. It is told by `VkPhysicalDeviceDriverProperties::driverID`
(`VK_DRIVER_ID_MESA_LLVMPIPE`) and the subgroup size, not by Mesa version, as
no release fixes it yet. `EACP_VK_LAVAPIPE_RAY_QUERIES=1` keeps lavapipe's ray
queries, and `EACP_VK_QUIRKS=1` sets every flag without asking.

## Rendering fewer pixels than the view covers

`GPUView::setRenderScale(0.5f)` renders a quarter of the pixels and lets the
compositor stretch them over the view. It is for content whose cost is fragment
shading on a dense panel — a 3D scene on a phone — where resolution is the
thing to give up. The scale is clamped to `[0.25, 1]` and defaults to 1.

Bounds, layout, touch and mouse stay in points and do not move. What shrinks is
the drawable, and with it everything that describes the drawable:
`Frame::pixelSize()` is the smaller size, and `Frame::backingScale()` and
`GPUView::backingScale()` are the display's scale times the render scale, so
`logicalSize()` is still the view's size in points. A projection read off the
frame, a scissor rect built from `backingScale()`, a glyph atlas or a
`ComponentHost` all keep working unchanged, and `onBackingScaleChanged` fires
when the scale moves, as it does when the view changes display. A change is a
resize as far as the drawable is concerned — the next frame renders at the new
size — and off-screen snapshots ignore it: `renderToImage(scale)` renders at the
scale it was asked for.

Where it is honoured:

| Backend | How |
| --- | --- |
| Metal | `CAMetalLayer.drawableSize` is the bounds times the scale; the layer stretches it over its bounds. |
| D3D12 | The composition swapchain is that size and its visual's transform stretches it back. |
| Vulkan on Android | The swapchain is built at the scaled extent; Android's WSI sets the window's buffer size to it with scale-to-window, and SurfaceFlinger stretches it to the display. |
| Vulkan on Wayland | The same, where the compositor has `wp_viewporter`: the subsurface's viewport destination is in points, so any buffer is stretched over it. |
| WebGPU | The canvas context is configured at the scaled size, which is the canvas's backing store, and the browser stretches it over the canvas's CSS size in points. The window backend writes the backing size only when the size it asks for changes, so a move leaves the smaller one alone. |
| Vulkan on X11, Wayland without a viewporter | Not honoured. A child window takes its own size and nothing else, and a buffer scale is a whole number. The drawable stays full size and `backingScale()` says so; `renderScale()` still reports what was asked for. |

On Android this is the mechanism `ANativeWindow_setBuffersGeometry` drives, not
a call to it: the WSI sets the buffers' size from the swapchain's extent
whatever the window's user size says, and setting that size would make
`ANativeWindow_getWidth` report the smaller figure to the window, which lays the
content out in points from it. A surface whose `min`/`maxImageExtent` will not
take the smaller extent — Android before 10 pins both to the window — keeps the
full one. Measured on a Galaxy A40 (Mali-G71, Android 11): HelloGPU's swapchain
is 1080x2254 at 1, 810x1691 at 0.75 and 540x1127 at 0.5, and SurfaceFlinger
reports that crop stretched to the full 1080x2254 frame.

## Temporal upscaling

A render scale stretches fewer pixels; a `TemporalUpscaler`
(`Upscaling/TemporalUpscaler.h`) rebuilds the missing ones. The scene is drawn
small with a projection jittered by a sub-pixel amount that changes every
frame, and the upscaler gathers those samples over time, reprojected along
motion vectors, into an output-sized image: antialiasing and upscaling in one
step, as TAAU, FSR 2 and DLSS do. It runs MetalFX's temporal scaler where the
device has one, and eacp's compute kernels everywhere else, the web included.

A `TemporalUpscalerDescriptor` fixes the sizes and formats for the upscaler's
lifetime (`colour` `RGBA16Float`, `motion` `RG16Float` and `output`
`RGBA16Float` by default, and `reversedDepth` where near depth is 1). Each
frame hands `encode` a `TemporalUpscaleInputs`, recorded on the `Frame` with
no pass open, as a copy is:

```cpp
auto upscaler = TemporalUpscaler {
    device, {.inputWidth = 960, .inputHeight = 540,
             .outputWidth = 1920, .outputHeight = 1080}};
auto phases = temporalJitterPhaseCount(960, 1920);

// each frame:
auto jitter = temporalJitter(frameIndex++, phases);
auto offset = temporalJitterInClipSpace(jitter, 960, 540);
// add offset to the projection's x and y translation, draw colour, depth and
// motion at 960x540, close the passes, then:
upscaler.encode(frame, {.colour = colour, .depth = scene, .motion = motion,
                        .output = upscaled, .jitter = jitter});

// motion drawn as now minus last frame instead:
upscaler.encode(frame, {.colour = colour, .depth = scene, .motion = motion,
                        .output = upscaled, .jitter = jitter,
                        .motionScale = {-1.f, -1.f}});
```

The conventions:

- **Jitter** is in input pixels, x right and y down, each in (-0.5, 0.5).
  `temporalJitter(frameIndex, phaseCount)` walks Halton (2, 3) and repeats
  every `temporalJitterPhaseCount(inputWidth, outputWidth)` frames: 8 times the
  square of the upscale ratio, at least 8. `temporalJitterInClipSpace` turns it
  into the clip-space offset (y up) for an input-sized target. Pass the same
  jitter to `encode` that moved the projection.
- **Motion** is in input UV units, from where a pixel's surface is now to
  where it was last frame, y down, with the jitter left out, once multiplied
  by `motionScale` (default `{1, 1}`). A renderer whose motion points the
  other way, from last frame to now, passes `.motionScale = {-1.f, -1.f}`
  rather than drawing a negated copy.
- **Colour** is linear, HDR allowed, and already multiplied by `preExposure`;
  the history is kept divided by it, so a change of exposure does not ghost.
- **History.** `resetHistory()`, or `resetHistory = true` in the inputs,
  starts the next frame from itself alone: on a camera cut, or a resize, which
  needs a new upscaler anyway.

The textures:

| Input | Size | Made with |
| --- | --- | --- |
| `colour` | input | sampled; any float-sampled format |
| `depth` | input | a render target with `sampleableDepth`, its pass ending in `DepthAction::Keep`; the upscaler reads its depth buffer |
| `motion` | input | sampled; a two-channel float, `RG16Float` (see "Texture formats") |
| `output` | output | `computeWrite`; `RGBA16Float` on the fallback |

Textures of the wrong size, or an output that is not `computeWrite`, are
logged and the frame is skipped. MetalFX writes only a private render-target
texture, so on Apple the upscaler writes one of its own and blits it into
`output`, unless `output` is already a private texture MetalFX can write.

**Native or fallback.** `Device::supportsNativeUpscaling()` is true where
MetalFX's temporal scaler supports the device (macOS 13, iOS 16), false
elsewhere for now, the iOS simulator included, whose SDK has no MetalFX. `Device::usesUpscalerFallback()` says which path upscalers
made from now on take: the fallback where there is no native one, or where it
is forced, by `Device::setUpscalerFallback(true)` or `EACP_UPSCALER_FALLBACK=1`
read when the device is made (`isUpscalerFallbackForced()` says which was last
asked for). `TemporalUpscaler::isNative()` says which one an upscaler took; one
MetalFX refuses (a format it does not take) falls back, with a log line, and
`isValid()` is false only where neither could be made. `eacp-gpu` does not
link MetalFX: it loads it at run time, so an app still launches on an older
system and takes the fallback.

The fallback is one compute dispatch per output pixel: it rebuilds the pixel
from the jittered input samples around it, weighted by how near each landed,
reprojects the history along the nearest surface's motion, clips it to the
samples' colour range and blends the two. It is a plain TAAU, not a match for
MetalFX's quality, and keeps two output-sized `RGBA16Float` histories.

**Limits.** The fallback writes `RGBA16Float` only. Neither path sharpens,
takes a reactive or transparency mask, or runs auto-exposure (MetalFX's is
off). `TemporalUpscalerTests` in `GPUTests` checks both paths where the device
has both.

## Reading pixels back

`View::renderToImage` renders off-screen and hands back a `Graphics::Image`. It
is what the GPU tests check their output with, and it is worth knowing that what
comes back is what Core Animation composites — which is **premultiplied**. A
fragment left at alpha 0.25 comes back with its colour divided by four, and two
values that differed before that division can arrive equal after it. Write an
opaque alpha, or compare two renders rather than either against a number.

`Texture::read` is the other half, and the one an app that composes its frame
into a render target wants: the texture's own pixels, in its own format, with no
compositor in between and no second render. It is `update()` backwards — rows
tightly packed at the format's `bytesPerPixel` unless a stride says otherwise,
row 0 at the top, a region overload beside the whole-texture one.

**It reads what has been committed, not what has been recorded**, which is the
rule `Buffer::read` already carries and the one that catches people. A frame's
passes reach the GPU when the frame ends, so this:

```cpp
void render(Frame& frame) override
{
    { auto pass = frame.beginPass(target); pass.draw(scene); }

    frame.flush();           // <- without this, the read is a frame behind
    target.read(pixels.data());
}
```

`Frame::flush()` sends everything recorded so far and carries on recording, so
the read that follows it sees the passes above it. No pass may be open when it
is called — a command buffer takes one encoder at a time — and it costs Metal's
*frame* timing, which is read off a command buffer and after a flush there are
two of those. Nothing else needs it: two passes on one frame already see each
other's results without it.

Both calls block until the GPU has finished. That is what a read-back is; it is
not something to put in a frame loop.

### The drawable itself

A window's screenshot is the third case, and neither of the two above reaches
it: `renderToImage` renders the frame again into a target of its own, and the
drawable is not a `Texture`. `Frame::copyDrawable` copies what the frame's
passes have drawn into its own target so far — the drawable on screen, the
snapshot's texture off it — into a texture of `Frame::drawableFormat()`
(`BGRA8Unorm` on every view eacp makes) and `pixelSize()`, in order with the
passes, and that texture is then read like any other once the frame has gone:

```cpp
view.setReadableDrawable(true);   // once, before the frames that copy

void render(Frame& frame) override
{
    { auto pass = frame.beginPass(); pass.draw(scene); }

    const auto size = frame.pixelSize();

    if (!screenshot.isValid())
        screenshot = Device::shared().makeTexture({.width = (int) size.x,
                                                   .height = (int) size.y,
                                                   .format = frame.drawableFormat()});

    frame.copyDrawable(screenshot);   // after the last pass, none open
}
// ... after the frame: screenshot.read(pixels.data());
```

A multisampled view copies the resolved picture. A texture of another format,
size, kind or sample count is refused with a trace, as is a drawable the view
was not made readable for: on Metal `setReadableDrawable` is the layer's
`framebufferOnly` turned off, and on Vulkan the swapchain rebuilt with
`TRANSFER_SRC` where the surface offers it (where it does not, the copy is
refused); a D3D12 back buffer copies either way. An off-screen frame's target
always copies. Metal records a blit on the frame's command buffer; D3D12 a
`CopyTextureRegion` out of the back buffer, or a `ResolveSubresource` from the
multisample target, whose picture only reaches the back buffer as the frame
ends; Vulkan a `vkCmdCopyImage` out of the swapchain image, which a multisampled
pass has already resolved into.

## Several views in one render

One renderer drawing into several windows in one go — bgfx's frame into each of
its swapchains, an editor's viewports — calls `GPUView::renderFrame` on each
other view from inside the render that is running. It takes that view's next
drawable, opens a `Frame` on it, calls the function in place of `render()`, and
presents when the function returns:

```cpp
void render(Frame& frame) override        // the main window's view
{
    { auto pass = frame.beginPass(target); pass.draw(shadows); }

    for (auto* other: otherWindows)
        other->renderFrame([&](Frame& theirs)
        {
            auto pass = theirs.beginPass();
            pass.draw(sceneFrom(other->camera));   // may sample `target`
        });

    auto pass = frame.beginPass();
    pass.draw(sceneFrom(camera));
}
```

**The frames on a device are a stack.** A frame opened while another is open is
nested in it: the open one is flushed first (`Frame::flush`, so **no pass may be
open** on it), the nested frame records, submits and presents, and the outer one
carries on recording behind it. So the order of the work is the order of the
code — the nested frame sees everything the outer one drew before the call, and
the outer one's later passes see everything the nested one drew — and each
window is presented by its own frame, the nested ones first. A nested frame is
not timed (`Device::lastFrameTimings` is the outer frame's) and does not advance
`Device::frameIndex`, so what it streams goes into the outer frame's pools,
which are not recycled until that frame is off the GPU. `Device::isFrameOpen()`
says whether a frame is open.

`renderFrame` returns whether there was a drawable: false for a view with no
size yet, a view with no swapchain — on Linux and Windows a view in no window
has none — and a view whose own frame is already open, which cannot nest in
itself. On Metal a `CAMetalLayer` hands out drawables whether or not it is on
screen, which is what the `MultiView/` tests ride. A view presenting this way is
driven by its caller: leave it out of continuous mode, or its display link
renders it a second time. Each present waits on its own swapchain, so on D3D12,
where a present at sync interval 1 can wait for a vertical blank, `n` windows
can cost up to `n` refreshes a frame.

## Copies

`Frame::copy` records a copy onto the frame's command buffer, in order with its
passes, and `CommandBuffer::copy` does the same off-screen. What an earlier pass
wrote is what gets copied, and a later pass sees the copy:

```cpp
frame.beginPass(scene, {{1.f, 0.f, 0.f, 1.f}});
frame.copy(scene, history);                                // whole texture
frame.copy(mips, other, TextureCopyRegion::wholeLevel(1)); // one level

auto region = TextureCopyRegion {};
region.sourceSlice = 3;                                    // a cube face
region.sourceOrigin = {8, 8};
region.size = {16, 16};                                    // 0 runs to the edge
frame.copy(cube, faces, region);

auto box = TextureCopyRegion {};
box.sourceOrigin = {0, 0, 4};                              // z on a volume
box.size = {0, 0, 8};                                      // eight images
frame.copy(volume, otherVolume, box);

auto layers = TextureCopyRegion::wholeLevel(0, 2);
layers.sliceCount = 3;                                     // slices 2, 3, 4
frame.copy(array, otherArray, layers);

frame.copy(vertices, scratch, 0, 256, 1024);               // buffer to buffer
frame.copy(staging, texture, {.bytesPerRow = 64});         // buffer to texture
frame.copy(texture, readback, {.origin = {2, 2}, .size = {4, 4}});
```

The rules, each refused with a trace and nothing recorded when broken: no pass
may be open (a command buffer has one encoder at a time, as `flush()` and
`beginCompute` already say); texture to texture is between two textures of one
format, two resources rather than one, with a level and a slice on each side and
the region inside both levels; a compressed texture copies whole levels only; a
multisampled target copies its resolved picture and the depth plane is never
copied; buffer offsets and lengths are multiples of four; a buffer layout's
offset is on the texel grid and its rows at least a row of texels long, and the
rows it describes fit the buffer. Between two volumes the origins' `z` and the
size's `depth` pick a box of images (`wholeLevel` and the two-argument copy take
every image); a volume copies only to and from another volume; `sliceCount`
copies that many consecutive slices from each side's slice, the same box of
each. A buffer-texture copy is still one image: `z` and `depth` are refused
there.

Metal records a blit encoder per copy, one blit per slice of a run. D3D12
records `CopyTextureRegion` (one per slice, the box's `front` and `back` a
volume's images) and `CopyBufferRegion` through the resource state tracking, handing a plain texture
back to `PIXEL_SHADER_RESOURCE` after; a buffer layout off D3D12's 256-byte row
and 512-byte offset grid goes through a scratch buffer row by row, and a driver
with `noBoxedTextureCopy` takes whole subresources only. Vulkan records
`vkCmdCopyImage` (a run as one region's `layerCount`, a box's depth as its
extent), `vkCmdCopyBuffer` and the buffer-image pair through the layout
tracker, each image returned to its resting layout after.

D3D12's tracking combines read states rather than swapping one for another, so
a copy's source is in `COPY_SOURCE | PIXEL_SHADER_RESOURCE` until the next pass
draws into it. The swap (`COPY_SOURCE` to `PIXEL_SHADER_RESOURCE` to
`RENDER_TARGET`) is valid D3D12 and WARP orders it, but an NVIDIA driver (RTX
5070 Ti, 32.0.16.1088) let that pass's clear reach the copy. The combined state
is the workaround, and the recommended form anyway; it is not a Vulkan concern,
where each of those steps is a layout transition whose stage masks chain.
`Copy/copiesBetweenPassesAreInOrderAtEverySize` is the test.

## Continuous rendering on Apple

A continuous `GPUView` on macOS stops its display link while its window, having
been on screen, is minimised, ordered out, fully covered or on a sleeping
display, and starts it again on the `NSWindowDidChangeOcclusionStateNotification`
that ends it: the compositor schedules no work for such a window, so a frame
drawn for it only waits in the queue. "Having been on screen" is the whole
rule. A window that has never reported `NSWindowOcclusionStateVisible` — every
window under `EACP_HEADLESS=1`, which is never ordered in, a window an app has
not shown yet, and windows in a session with no window server — renders exactly
as a visible one, update, render and present, because that is how frames are
rendered and read back there, and no occlusion change will ever come to resume
it. The display link itself needs a display to follow, and a `CVDisplayLink`
over none never fires, so a `DisplayLink` made under `EACP_HEADLESS` or while
no display is active ticks from a 60 Hz timer instead. A view in no window
renders as well (a `CAMetalLayer` hands out drawables
off screen), and a hidden view, in a window or not, keeps its link and skips
each tick. `decideViewVisibility` (`View/ContinuousRenderSwitch.h`) is the
rule, and on iOS only the hidden-view half of it applies. The other half of
keeping a hidden window off the main thread is in the present itself: a
display-link frame presents asynchronously through its command buffer, a frame
that presents inside the `CATransaction` waits at most 100 ms for its buffer to
be scheduled, and `nextDrawable` gives up after one second. The
`HiddenWindow/` cases in `GPUTests` cover both sides, and the never-shown ones
run headless.

## Frames in flight

`GPUView::setFramesInFlight` means different things per backend. On DXGI it is
the depth of the present queue, and each queued frame is a frame of latency;
the default is two. On Metal it is the layer's `maximumDrawableCount`, the pool
of buffers to draw into, clamped to two or three; the default is three. A
smaller pool makes `nextDrawable` wait for the display to hand a buffer back,
which raises latency rather than lowering it.

## Transparent views

`GPUView::setTransparent(true)` lets a pass cleared to alpha 0 show what is
behind the view; the colour a pass leaves is premultiplied. Opaque, the
default, ignores the clear colour's alpha. A view in a
`WindowOptions::transparentBackground` window is transparent either way. On
Windows a transparent view is also how a view drawn over a `NativeChildSurface`
in a top-level window still shows it.

## Windows

The D3D12 backend is less exercised than the Metal one. Notes worth having:

- Samplers are static samplers in the root signature, not descriptor tables —
  again, see `SAMPLERS.md`
- Resource Binding Tier 1 hardware requires *every* descriptor table the root
  signature declares to be populated before a draw, even ones the shader never
  reads, so unused texture slots are seeded with a null descriptor
- Buffers decay to `COMMON` after every `ExecuteCommandLists` and are implicitly
  promoted on first use; textures do not, so a texture's state is tracked for
  its whole lifetime rather than per recording
- A buffer's storage says which of two very different writes it gets.
  `BufferStorage::Device` — the default, and every buffer an app makes — is a
  default-heap resource filled by a staged copy: a memcpy into the recording's
  upload arena, a barrier to `COPY_DEST`, a `CopyBufferRegion` and a barrier
  back before the draw. `BufferStorage::Streaming`, which is what
  `StreamingBuffers` asks for its arenas, is an `UPLOAD`-heap resource mapped
  once and kept mapped, bound as vertex, index or constant data straight out of
  that mapping: the write is the memcpy and nothing is recorded at all. Upload
  heaps are permanently in `GENERIC_READ`, so none of those barriers exists to
  be recorded either — which is why a renderer streaming hundreds of ranges a
  frame pays for hundreds of copy commands on one and none on the other. What
  buys it is the rule `StreamingBuffers` already keeps: no arena is written
  while a frame that drew from it can still be on the GPU

Environment switches, for debugging:

| Variable | Effect |
| --- | --- |
| `EACP_D3D12_WARP=1` | Skips the hardware adapter and takes WARP, the software reference implementation: what misbehaves on a GPU and behaves on WARP is a driver bug. Slow. |
| `EACP_D3D12_QUIRKS=1` | Sets every `DriverQuirks` flag without probing the driver, so the routes around them run on a driver that does not need them. |
| `EACP_D3D12_SAMPLER_TABLES` | Unset, the adapter decides; `1` forces per-bind sampler tables, `0` the static-sampler fallback. |
| `EACP_D3D12_WARP_RAY_QUERIES=1` | Trusts WARP's ray queries, which are otherwise turned off for committing hits nearer than the ray's TMin. |

## Linux

The Vulkan backend draws, on screen and off. `Device`, `Buffer`,
`ShaderLibrary`, `ComputePipeline`, `ComputePass`, `CommandBuffer`,
`GpuTimestamps`, `Texture`, `RenderPipeline`, `RenderPass` and both `Frame`
constructors are real. `GPUView::renderNativeContent` renders into an off-screen
target and reads it back — the path every pixel-comparison test rides — so all
of `Tests/GPU` (bar the Metal-only `TextureInteropTests.mm`) and
`Tests/GPUWidgets` run on lavapipe with no display at all; and a `GPUView` in a
`Graphics::Window` presents through a `VK_KHR_swapchain` over whichever window
system that window came up on, Wayland or X11 — as does one in an
`EmbeddedView`, whose surface is an X11 child of a window a host owns, and which
is the same code path from `createSurface()` down. The backend is built on every
Linux build, exactly as the Metal and D3D12 backends are on theirs;
`-DEACP_BUILD_GRAPHICS=OFF` is the only thing that leaves it out.

Notes worth having:

- **Nothing links the loader.** `volkInitialize()` opens `libvulkan.so.1` by
  name at runtime, so the build needs no Vulkan package and the same binary runs
  on a machine with no driver — `Device::isValid()` is false there, which is
  what every GPU test already self-skips on. The headers, `volk` and
  VulkanMemoryAllocator are CPM-fetched (`CMake/FindVulkanBackend.cmake`) and
  fetched on no other platform.
- **The floor is Vulkan 1.1 with three things beside it**: timeline
  semaphores, dynamic rendering or `VK_KHR_create_renderpass2` with
  `VK_KHR_depth_stencil_resolve`, and `shaderStorageImageWriteWithoutFormat`
  (the emitter declares a written texture as a `writeonly image2D` with no
  format qualifier). A device missing one is not used, rather than used until it
  fails, and the log names exactly what it lacks.
- **A 1.1 or 1.2 device reaches it through extensions.** Phone drivers lag the
  hardware: a Galaxy S22's Adreno 730 reports 1.1 under a 1.4 loader. Each
  extension is probed on its own — `VK_KHR_timeline_semaphore`,
  `VK_KHR_create_renderpass2`, `VK_KHR_depth_stencil_resolve` and the optional
  `VK_KHR_synchronization2` — and `createDevice` enables what it found and will
  use, chains those feature structs in place of
  `VkPhysicalDeviceVulkan12/13Features`, and points volk's core entry points
  (`vkWaitSemaphores`, `vkGetSemaphoreCounterValue`, `vkCreateRenderPass2`, and
  with synchronization2 `vkCmdPipelineBarrier2`, `vkQueueSubmit2` and
  `vkCmdWriteTimestamp2`) at the `KHR` ones, so no call site branches: the
  structures and `_2_` flags are the same values. The instance asks for the
  loader's version capped at 1.3, VMA for 1.1, and glslang writes SPIR-V 1.3 for
  Vulkan 1.1 — 1.4 where `VK_KHR_spirv_1_4` is offered and enabled.
  The log line at device creation says which path was taken.
- **synchronization2 is used where a device has it.** Where it has not, the
  three entry points above are eacp's own (`Vulkan/VulkanLegacySync-Linux.cpp`):
  a dependency becomes one `vkCmdPipelineBarrier` whose two scopes are the
  unions of its barriers', a timestamp `vkCmdWriteTimestamp`, and a submit
  `vkQueueSubmit` with a `VkTimelineSemaphoreSubmitInfo` (a binary semaphore's
  value is zero, and a signal's stage is dropped because a legacy signal waits
  for the whole batch). The flags go through a table, never a cast: the bits
  only synchronization2 has, at and above bit 32, go to the legacy stage or
  access that contains them — `COPY` to `TRANSFER`, `SHADER_SAMPLED_READ` and
  `SHADER_STORAGE_READ` to `SHADER_READ` — the lower 32 are shared, and `NONE`
  is `TOP_OF_PIPE` as a source and `BOTTOM_OF_PIPE` as a destination.
  `EACP_VK_LEGACY_SYNC=1` takes this path on a device that has the extension,
  and leaves the feature disabled so the validation layer reports anything that
  slips past it; `LegacySyncTests` pins the table with no device.
- **Every slot a pipeline uses holds a descriptor.** A slot the shader declares
  and nothing was bound to — or whose bind was refused, a misaligned storage
  offset or a compute texture bound as the other type — takes a placeholder
  (`Vulkan/VulkanPlaceholders-Linux.cpp`): a 1x1 sampled 2D image and a 1x1 cube
  in `SHADER_READ_ONLY_OPTIMAL`, a 1x1 storage image in `GENERAL`, a storage
  buffer and a uniform buffer, all zero, made by one submission at device
  creation. Both bind paths write every buffer slot, every texture slot the
  module declares (`spirvTextureBindings` records each one's dimension, so a
  `samplerCube` gets the cube) and the uniform binding on every bind, on every
  device: one path, no measurable cost, and the validation layer checks it on
  every lavapipe run. So `VK_EXT_descriptor_indexing`'s partially bound slots
  are not used, and a read of an unbound slot is zero or transparent black
  rather than undefined (`PlaceholderTests`).
- **A device's limits are checked where a driver might not.** A compute
  pipeline whose group exceeds `maxComputeWorkGroupInvocations` or a
  per-dimension `maxComputeWorkGroupSize` is refused with the numbers in the
  log, and a render pipeline that blends into a format without
  `COLOR_ATTACHMENT_BLEND` (`R32Float` and `RGBA32Float` on Mali) is refused
  rather than built with blending off.
- **Verified on a Galaxy A40** (Mali-G71, Vulkan 1.1.131, Mali r26p0, Android
  11): no synchronization2, no descriptor indexing, 384 threads per group.
  HelloGPU runs and presents there on render passes and the legacy barrier
  path, with SPIR-V 1.4 accepted as it is.
- **eacp ships its own shader compiler here**, which it does on neither other
  backend: GLSL 450 through glslang into SPIR-V, at a fixed ~2 MB per binary and
  a one-time ~90 ms symbol-table build that `VulkanShared` pays at device
  creation so it never lands in a frame.
- **Memory is sub-allocated by VMA**, not one allocation per buffer:
  `maxMemoryAllocationCount` is commonly 4096, so the committed-resource model
  D3D12 uses would run a scene out of allocations long before it ran out of
  memory.
- **A second `Device` shares the queue.** A D3D12 command queue is created on
  demand; a `VkQueue` comes out of a family with a driver-decided count, and
  lavapipe offers one. So the queue lives in `VulkanShared` behind a mutex, and
  what keeps two Devices independent is everything else — their own command
  pools, timeline semaphores, upload arenas, constant rings and descriptor
  pools. `nativeQueue()` is therefore the same handle for every Device here.
- **Every recording ends with a global memory barrier.** Consecutive submissions
  on a queue execute in order but are not automatically visible to one another,
  and one barrier per submit is a rounding error against the dozens a frame
  would otherwise need. It is what makes the per-recording use tracking in
  `transitionForUse` correct, and it is the analogue of D3D12 buffers decaying
  to `COMMON` after every `ExecuteCommandLists`.
- **A storage buffer's offset is the device's**, which is why the rule is
  `Device::storageBufferOffsetAlignment()` rather than a constant four. Vulkan
  writes the offset into a descriptor, and a descriptor may name no offset off
  `minStorageBufferOffsetAlignment` — 16 on lavapipe, and up to 256 by the spec,
  against the four Metal and D3D12 each take. A range off the device's grid
  binds nothing here, exactly as one past the buffer's end does, on a kernel's
  slots and on `setVertexStorageBuffer`/`setFragmentStorageBuffer` alike, so a
  caller that sub-allocates by row asks the device for the step — which is what
  the ranged cases in `Tests/GPU/UIntBufferTests.cpp` and
  `ComputeBufferRangeTests.cpp` do.
- **`CommandBuffer::fill` is `vkCmdFillBuffer`**, whose word is the byte
  repeated four times, so the offset and the length are on the same four-byte
  grid the API documents and the length is clamped to the buffer's end. Nothing
  orders it by hand: the fill is a transfer write like any other, so the same
  `transitionForUse` tracking that orders a dispatch against an upload orders it
  against the passes either side.
- **An off-screen command buffer is timed by the query pool a frame is.**
  `CommandTimer` drives the same `GpuTimestamps` — one slot rather than four,
  the pass's pair written at `TOP_OF_PIPE` and `BOTTOM_OF_PIPE` around the
  encoder as `Frame::timePass` writes them, and the pool reset and the buffer's
  own two queries recorded by the first labelled pass. A command buffer that
  labelled nothing creates no pool.
- **A pass is one `vkCmdBeginRendering` on a 1.3 device.** Below 1.3 (or with
  `EACP_VK_RENDER_PASSES=1`, which is how a 1.3 device tests it) the same
  `VkRenderingInfo` is turned into a `VkRenderPass` of one subpass with the same
  attachments, ops and resolves — depth through
  `VkSubpassDescriptionDepthStencilResolve` — and a framebuffer, both cached in
  `VulkanRenderPassCache` (`Vulkan/VulkanRenderPass-Linux.cpp`): render passes by
  formats, samples, ops and resolves, framebuffers by render pass, views and
  extent, dropped when a view they name is destroyed. Every attachment's initial,
  subpass and final layout is the one the barriers around the pass already put
  it in, so the render pass moves nothing and the barriers stay the only
  transitions on both paths. A pipeline names a render pass with its formats and
  sample count, load/store ops and resolves not deciding compatibility for one
  subpass.
  `DepthAction` is the attachment's load and store ops — `Clear` is
  `CLEAR`/`DONT_CARE`, `Keep` is `CLEAR`/`STORE`, `Resume` is `LOAD`/`STORE`,
  never Vulkan's own suspend/resume. A multisampled target draws into its
  companion image and resolves through the attachment's resolve fields at the
  end of every pass, so the texture always holds the resolved picture; a
  sampleable depth on such a target resolves with `SAMPLE_ZERO`, which is what
  Metal does. D3D12 has no such resolve mode, so it does the same in a shader.
- **Barriers are hoisted to pass boundaries**, because Vulkan forbids one inside
  a rendering instance. Between passes every colour image rests in a layout a
  pass can sample (`SHADER_READ_ONLY_OPTIMAL`; `GENERAL` for a `computeWrite`
  texture, since a sampler reads that too; the multisample companion stays
  `COLOR_ATTACHMENT_OPTIMAL`), an upload leaves the image there the moment the
  copy is recorded, and a pass moves its attachments in at begin and back out at
  end. One global barrier before `vkCmdBeginRendering` orders every earlier copy
  and dispatch on the recording against the draws, and after that no bind
  records anything. An upload made while a pass is open takes a recording of
  its own, submitted ahead of the frame — the thing `Texture-Windows.cpp` does
  for textures and Metal forbids outright.
- **One descriptor set per draw, elided when nothing changed.** The render set
  is shared by every pipeline (`descriptorBindingPartiallyBound`, so only the
  slots actually bound are written); the uniform block is one
  `UNIFORM_BUFFER_DYNAMIC` at binding 0 with the block's offset in the constant
  ring as the dynamic offset. The emitter writes exactly one block for both
  stages, so `setVertexBytes` and `setFragmentBytes` write the same descriptor
  and the last one wins — safe because `RenderPass::setUniforms` hands both the
  same bytes, and documented at that call site. Samplers travel with the image
  in the descriptor write (`VulkanShared::getSampler`) rather than being
  immutable in the layout, which would have needed a layout per shader.
- **A texture slot has one binding number and two possible descriptor types.**
  The binding map (`Codegen/ShaderBindings.h`) gives a slot one binding whether
  a kernel samples it or writes it, matching the Metal indices; Vulkan gives a
  binding one type. So a compute pipeline reflects its SPIR-V
  (`spirvTextureBindings`) and builds a descriptor-set layout of its own naming
  each declared slot as the `COMBINED_IMAGE_SAMPLER` or `STORAGE_IMAGE` the
  module declared; a kernel that binds no texture shares the one layout in
  `VulkanShared`. A render shader only ever samples, so its set needs no such
  split.
- **Pipelines are built through one `VkPipelineCache`** held by `VulkanShared`
  and persisted to `$XDG_CACHE_HOME/eacp/pipelines-<pipelineCacheUUID>.bin`
  (`$HOME/.cache/eacp/` when unset): loaded at device creation when its header
  names this device, written back through a temp file and rename at teardown,
  and silently skipped on any failure. There is no hash cache above it, because
  a `RenderPipeline` or `ComputePipeline` is one object and one create call
  and nothing in the backend makes an equal one twice. Mesa's lavapipe stores
  nothing in its cache, so on the software lane the file is a 32-byte header.
- **A texture created without pixels is transitioned at creation** into the
  resting layout its use tracking claims, through the same recording an upload
  takes, so a bind before the first write never names a layout the image is
  not in. And a multisampled, sampleable-depth target is refused at creation
  on a device whose depth-resolve modes lack `SAMPLE_ZERO`
  (`VulkanShared::resolvesDepthBySampleZero`) rather than built with an
  undefined read; no such device has been seen.
- **NDC y is the one axis Vulkan differs on**, and the fix is a negative
  viewport height — applied at pass begin, in `setViewport` and in
  `clearViewport`, and nowhere else — so `Winding::CounterClockwise` maps
  straight to `VK_FRONT_FACE_COUNTER_CLOCKWISE`, cull mode and front face are
  baked into the pipeline, and `CullModeTests`, `ViewportTests` and
  `CoordinateSpaceTests` pass unchanged. The two other fixes are wrong:
  negating `gl_Position.y` reverses the winding, so `CullModeTests` fail
  unless the front face is inverted with it, and negating y in the
  projection breaks the CPU/shader equivalence of `Mat4`, which `CubeMap`
  and `StencilShadows` build on the CPU while `Teapot` and `Maze` build
  in-shader.

### The swapchain

`GPUView` asks `Graphics::requestViewSurface` for a `ViewSurface`
(`Graphics/View/View-Linux.h`) and creates a `VkSurfaceKHR` over the
`NativeSurfaceHandle` the window backend reports on it — a kind tag, a
connection, a `wl_surface*` or an X11 window id. That record — the handle, a
pixel size, a scale and five hooks — is the whole of what `eacp-gpu` knows
about the window system: `createSurface()` switches on the kind between
`vkCreateWaylandSurfaceKHR` and `vkCreateXcbSurfaceKHR`, and everything below
it is shared. It neither links nor includes libwayland or xcb beyond what
`vulkan_wayland.h` and `vulkan_xcb.h` pull in, and `VK_USE_PLATFORM_WAYLAND_KHR`
with `VK_USE_PLATFORM_XCB_KHR` (`CMake/FindVulkanBackend.cmake`, `PUBLIC` so
`volk.c` sees them too) is what makes the two creators reachable.
`VK_KHR_surface` with `VK_KHR_wayland_surface` and `VK_KHR_xcb_surface` on the
instance and `VK_KHR_swapchain` on the device are enabled only where they are
offered — the two window systems independently, since a driver may carry either,
which is why each creator is null-checked before it is called: volk leaves the
pointer null for an extension that was not enabled.
`VulkanShared::supportsPresentation()` says whether any of it was — a headless
ICD, or a loader with no WSI, leaves a `GPUView` rendering off-screen exactly as
it did before there was a swapchain. lavapipe presents to an Xvfb over
`VK_KHR_xcb_surface` with no help, which is how the `Present` cases run on the
CI lane's second test step.

- **A swapchain image is a `VulkanTextureData` with one flag set.**
  `presentable` makes `restingUse()` answer `PRESENT_SRC_KHR`, so the image
  leaves every pass ready for `vkQueuePresentKHR` and `RenderPass::end` needs no
  swapchain case at all. The acquired image's tracked layout is reset to
  `UNDEFINED` each frame — its contents are undefined anyway — at
  `COLOR_ATTACHMENT_OUTPUT` rather than at no stage, so the first pass's
  transition is ordered behind the acquire semaphore, which is waited on there.
- **The multisample and depth buffers are one pair for the whole swapchain**,
  not one per image: both are scratch space within a frame, and the layout each
  is in is lent to whichever image the frame renders into and taken back
  afterwards. They are built by the same
  `createVulkanMultisampleCompanion`/`createVulkanDepthCompanion` a render-target
  `Texture` uses, so a multisampled window and a multisampled texture cannot
  drift apart. `setSampleCount`/`setDepth`/`setStencil` rebuild them at the next
  frame.
- **One acquire semaphore per frame in flight, one render-finished semaphore per
  swapchain image.** The second half is the one that is easy to get wrong: the
  present waits on the image's semaphore, so a second frame reaching the same
  image while the first present was outstanding would reuse a semaphore that is
  still in play. `framesInFlight()` is clamped to `[1, imageCount - 1]`, and the
  CPU throttle is the context timeline — a slot's acquire semaphore is not
  handed out again until the value its last frame submitted has passed. Nothing
  waits per frame beyond that, and `vkDeviceWaitIdle` happens only on a
  swapchain rebuild and on teardown.
- **Frames are paced by the window system, not by a clock.** There is no
  `DisplayLink` here. Continuous mode renders, asks for a frame callback
  (before the present, which is the commit that carries the request on
  Wayland), and renders again when `ViewSurface::onFrameDone` says the last
  frame was taken — so a hidden or occluded window, which gets no callbacks,
  renders nothing, and the main thread never blocks inside
  `vkAcquireNextImageKHR`. On Wayland that callback is `wl_surface.frame`; X11
  has no equivalent, so the backend answers from a timer at the RandR mode's
  rate — rebuilt at the new rate when a RandR change moves it — and this loop
  does not know the difference. The
  acquire is given a 100 ms timeout rather than `UINT64_MAX` for the same
  reason. `setMaxFps` uses the divider `DisplayLink::setMaxFps` documents: a
  tick that arrives too early presents nothing and asks for the next callback
  again, and `ViewSurface::requestFrameCallback` commits the subsurface on its
  own when no present will, so the loop carries across the skip with no timer
  beside it. Weston 15 can leave such a commit unanswered when it lands just
  after a repaint, which would end the loop, so a skipped tick also arms a
  one-shot `callAfter` one interval (plus 50 ms) later that runs the tick if
  the callback has still not come. It fires once until a callback arrives, so a
  hidden or occluded surface still goes idle.
- **Present modes**: `MAILBOX` where the surface offers it, so a renderer faster
  than the display drops frames instead of blocking; `FIFO` otherwise, which the
  spec guarantees. Format `B8G8R8A8_UNORM` + `SRGB_NONLINEAR` where offered
  (matching what the off-screen snapshot renders into and what the other two
  backends give their swapchains), else the first offered; composite alpha
  `OPAQUE` else the first offered; `minImageCount + 1` images clamped to
  `maxImageCount`; `preTransform` identity wherever the surface supports it,
  else the surface's own. Wayland reports
  `currentExtent` as `0xFFFFFFFF` — there is no server-side surface size — so the
  extent comes from the record's `pixelWidth`/`pixelHeight`; X11 reports the
  child window's real size and that is taken as it stands.
- **The render scale** shrinks the extent after all of the above when the
  record's `stretchesBuffer` says the window system will stretch a smaller
  buffer over the surface (a Wayland subsurface with a viewport, every Android
  surface), and only when the clamp to `min`/`maxImageExtent` leaves the
  scaled extent alone; otherwise the full extent is built and the scale the
  view reports stays 1. Changing it marks the swapchain stale, like a resize.
  See "Rendering fewer pixels than the view covers".
- **Rotation on Android** is the compositor's. The swapchain is built
  identity, the window's own size, and the frame is drawn upright in the
  window's coordinates; the compositor turns it. Pre-rotating instead would
  save that pass but would mean rotating every projection, clip space
  position, viewport and scissor an app or the UI tier writes, and there is no
  one place eacp applies them. The extent of a surface that offers quarter
  turns in `supportedTransforms` — Android's — is the record's
  `pixelWidth`/`pixelHeight` (the `ANativeWindow`'s size), sides swapped only
  in the fallback where identity is unsupported and the surface's quarter-turn
  `currentTransform` is taken, then clamped to `min`/`maxImageExtent`:
  `currentExtent` is not used there because it describes the orientation the
  surface last presented in, and at the resize that announces a turn it still
  holds the old one (measured on the emulator: a 2400x1080 window reporting
  1080x2400 and the old transform). Wayland and X11 offer identity alone and
  are unchanged. On a rotated display Android reports every acquire and present
  `SUBOPTIMAL` because an identity transform is not the display's, and that is
  all it means there — a size change is `OUT_OF_DATE` or a resize — so a
  swapchain built identity on such a surface ignores `SUBOPTIMAL` outright:
  no rebuild and no surface query in a steady landscape frame. Turning between
  portrait and landscape resizes the `ANativeWindow`, which the window reports
  as a resize, so the content is laid out again at the new size in points and
  the swapchain rebuilt once; a half turn (90 to 270) keeps the size and
  rebuilds nothing.
- **Rebuilds** are marked and done at the next frame, so a live resize that
  reports twenty sizes builds one swapchain: `onResized`, `OUT_OF_DATE` from
  either the acquire or the present, and `SUBOPTIMAL` from either except where
  the rotation rule above expects it. A `SUBOPTIMAL` acquire is
  drawn and presented first — it handed over an image and signalled the
  semaphore, and dropping it would leave that semaphore signalled. `onLost`
  destroys the swapchain, the semaphores, the companions and the `VkSurfaceKHR`
  synchronously, before the `wl_surface` or the child window goes: a swapchain
  outliving its surface is a use-after-free inside the driver, not an error
  code.
- **`VK_ERROR_DEVICE_LOST` stops the view and does not restart it.** It is
  logged once, the swapchain and surface are torn down, and `onDeviceRestored`
  never fires — rebuilding the `VkDevice` would mean rebuilding every `Buffer`,
  `Texture` and pipeline made on the old one, and the machinery D3D12 has for
  that (a live-view registry, a device replacement inside `Device::Native`) does
  not exist here. That is the one place this backend is behind the Windows one.
- **`renderNativeContent` is independent of all of it**: it renders into a
  `Texture` of its own through the waiting off-screen `Frame`, works whether or
  not a swapchain is up, and is what the whole headless GPU suite rides on.

### Running it

```bash
cmake -G Ninja -B build
EACP_REQUIRE_GPU=1 EACP_VK_SOFTWARE=1 ctest --test-dir build
```

| Variable | What it does |
| --- | --- |
| `EACP_VK_SOFTWARE=1` | Prefers a `PHYSICAL_DEVICE_TYPE_CPU` device — Mesa's lavapipe. The mirror of `EACP_D3D12_WARP`, and for the same reason: a conformant reference implementation is how you tell your bug from the driver's. It inverts the preference order rather than filtering, so a machine whose only device is a real GPU still gets one. |
| `EACP_GPU_POWER=default\|low\|high` | Overrides `GPU::setPowerPreference` ("Choosing a GPU" above): `default` takes the first usable device in the loader's order, `low` an integrated GPU first, `high` a discrete one first. `EACP_VK_SOFTWARE` wins over it. |
| `EACP_REQUIRE_GPU=1` | Makes `GPUTests` fail when no device came up. Every other GPU test self-skips without one and ctest scores that as a pass, so a lane whose driver was never installed reports a full green suite that ran nothing; `DevicePresenceTests` is the one case that does not skip, and it prints the device's name either way. |
| `EACP_VK_VALIDATION=1` | Enables `VK_LAYER_KHRONOS_validation` with a debug-utils messenger that logs warnings and errors through `LOG`. Off by default — the layer costs several times the driver's own time per call. |
| `EACP_REQUIRE_DISPLAY=1` | The swapchain's sibling of `EACP_REQUIRE_GPU`. `Tests/GPU/PresentTests-Linux.cpp` needs a display server — a compositor, or an X server where `EACP_WINDOW_SYSTEM=x11` — and every case in it self-skips without one, which ctest scores as a pass. This makes those cases fail instead, so a lane whose Weston or Xvfb session did not come up says so. Set it wherever the suite is run under a display server; leave it unset everywhere else. |
| `EACP_HEADLESS=1` | Not Vulkan's, but it belongs here: it is what tells the window backend to build no surface, and therefore what the present tests read to decide there is nothing to present to. |

CI runs the suite on lavapipe with `EACP_VK_SOFTWARE`, `EACP_REQUIRE_GPU` and
`EACP_VK_VALIDATION` set and no display server. The lavapipe ICD manifest is
named per architecture (`lvp_icd.x86_64.json` on an x86-64 runner,
`lvp_icd.json` in an arm64 container), so nothing sets `VK_DRIVER_FILES` — the
loader finds it from the ICD directory.

The present tests need a display server, and they run against both: Weston's
headless backend for Wayland and an Xvfb for X11 — `with-weston <command>` and
`with-xvfb <command>` in the `Dockerfile` run a command inside one each, the
second exporting `EACP_WINDOW_SYSTEM=x11` so the same cases come up on the
other backend:

```bash
docker run --rm -e EACP_VK_SOFTWARE=1 -e EACP_REQUIRE_GPU=1 \
    -e EACP_REQUIRE_DISPLAY=1 -v "$PWD":/workspace eacp-ci-linux \
    with-weston ctest --test-dir build-ci-linux --output-on-failure \
    -E '^(X11|EmbeddedView)(/|$)'

docker run --rm -e EACP_VK_SOFTWARE=1 -e EACP_REQUIRE_GPU=1 \
    -e EACP_REQUIRE_DISPLAY=1 -v "$PWD":/workspace eacp-ci-linux \
    with-xvfb ctest --test-dir build-ci-linux --output-on-failure \
    -R '^(X11|EmbeddedView|Present)(/|$)'
```

## The web

The web target (`Docs/Web.md`) draws through WebGPU: `GPU/WebGPU/` and the
`-Web.cpp` files beside every backend's, over Emscripten's `emdawnwebgpu`
port (`--use-port=emdawnwebgpu`, compiled into `eacp-gpu` and put on every
link that takes it). Shaders are WGSL, which `eacp-gpu-codegen` emits itself:
`ShaderBackend::WebGPU`, `emitWgsl` beside `emitMetal`/`emitHlsl`/`emitGlsl`,
and `ShaderBuilder::build()` picks it on Emscripten. A hand-written source is
`ShaderSource::wgsl`; the backend refuses every other dialect, since nothing in
a page compiles MSL, HLSL or GLSL.

Why a WGSL emitter rather than GLSL through glslang and Tint: the browser takes
WGSL only, Tint is a large part of Dawn to build for a host or into the wasm,
and its SPIR-V reader refuses what the GLSL emitter leans on (combined image
samplers, format-less storage images). The EDSL was modelled on WGSL's
built-ins from the start, so the dialect is closest to MSL's meaning and GLSL's
structure; it is device-free like the others, so `GPUCodegenTests` checks its
text on every platform (`WgslCodegenTests.cpp`).

- **The device comes before `main()`.** `CMake/Web/WebGPU.js`, a `--pre-js` on
  every executable linking `eacp-gpu`, holds the program back with a run
  dependency while it asks for the adapter (high performance) and a device
  with every feature the adapter offers (Chrome's experimental ones aside) and
  its highest limits, and leaves it as `Module.preinitializedWebGPUDevice`.
  Every `Device` takes that one (`emscripten_webgpu_get_device`), so two
  `Device`s share a queue here. A page or a node with no `navigator.gpu` has
  none, and every `Device` is invalid, which is what every GPU test and example
  already stands down on. Validation errors nothing caught and a lost device
  are printed as `WebGPU: ...` on the program's stderr.
- **Waiting suspends, where it can.** `Buffer::read`, `Texture::read`,
  `CommandBuffer::wait`, a shader's compilation messages and a pipeline's
  validation (an error scope) are asynchronous in WebGPU. In an executable
  linked with `eacp-core-nested-pump` each waits through JSPI, suspending until
  the callback wakes it, on `main()`'s stack and outside a canvas frame
  (`Docs/Web.md`, "The nested pump" and "A `GPUView` is a canvas"); in an
  animation frame, a DOM handler, a `GPUView`'s render and in an executable
  without the pump, `Device::supportsReadback()` is false, the reads leave their
  destination as it was (with a message saying so once),
  `GPUView::renderNativeContent` returns an empty image, and `wait` returns at
  once. A texture or pipeline is created inside an error scope either way;
  where it cannot wait it counts as valid until the scope answers on a later turn,
  and an error then makes its `isValid()` false and is logged as a `WebGPU: `
  line (a library's compile errors are not seen there at all, so the pipeline
  built from it is the check). That scope is popped through the page's
  `GPUDevice` rather than `wgpu::Device::PopErrorScope`, whose runtime
  keepalive would abort an app that quits before the answer comes. A texture
  format WebGPU only creates with a feature - the 16-bit unorm ones need
  `texture-formats-tier1`, an RG11B10 render target
  `rg11b10ufloat-renderable` - is refused up front on a device without it,
  as is a render pipeline with such a colour target, since WebGPU would throw
  rather than hand back an invalid object. `Device::supportsTextureFormat` and
  `supportsRenderTarget` say so beforehand. Ordering needs no wait: the queue runs submissions in order and
  `queue.writeBuffer`/`writeTexture` (what `update` is) land ahead of
  everything submitted after them. `writeBuffer` takes whole words, so a
  `Buffer::update` off that grid writes the words it covers whole and edits
  the one or two it covers in part with a one-invocation kernel
  (`WebGPUContext::writeWordBytes`), which keeps the bytes beside the range
  without reading them back.
- **Pipelines are cached per `Device`**, and can be built in the background
  while a loading screen is up: "Pipelines behind a loading screen". A draw or
  dispatch whose pipeline was refused is skipped.
- **Bindings are one group.** `@group(0)`: the uniform block at 0, storage
  slot `n` at `1 + n`, texture slot `n` at `17 + n`, its sampler at `33 + n`
  (`Codegen/ShaderBindings.h`). The backend builds each pipeline's layout by
  reading the WGSL's `@group(0) @binding(n) var` declarations, so a hand-written
  source declares each on one line in that form; a declared binding nothing was
  bound to takes an empty resource of its kind. A sampler a depth or integer
  texture is sampled through is made non-filtering, and one a comparison samples
  through a comparison sampler.
- **Unfilterable float textures.** A `texture_2d<f32>` is laid out as a
  filterable float binding, but WebGPU only binds the 16-bit unorm formats
  (`texture-formats-tier1`, which makes them filterable nowhere) and, without
  `float32-filterable`, the 32-bit float ones as unfilterable-float. A draw or
  dispatch that binds one switches to a variant of the pipeline whose layout
  declares that binding unfilterable-float and its sampler non-filtering, made
  once per set of such bindings; a filtering sampler bound there gives way to a
  nearest one, as beside a depth or integer texture.
- **Storage texture formats.** WGSL fixes a storage texture's format in its
  declaration, so a kernel bound to a texture of another format is rebuilt
  with that format substituted, once per set of formats.
- **Render pipelines per depth format.** WebGPU fixes a pass's depth format in
  the pipeline, so a `RenderPipeline` builds one variant per depth format a
  pass attaches. A vertex-only library gets an empty fragment stage that writes
  nothing, so the pipeline still names the pass's colour formats.
- **1D dispatches fold into rows** past 65535 groups (WebGPU's per-dimension
  cap); the emitted kernel reads its index linearly across them.
- **Indirect arguments a dispatch also writes.** A dispatch's indirect buffer
  is in its usage scope beside its bindings, and WebGPU refuses a buffer that
  is both indirect and read-write storage there. When `dispatchIndirect` reads
  from a buffer the kernel binds read-write (an `AtomicBuffer` holding the
  count it guards against), the compute pass ends, the arguments are copied to
  a scratch buffer, and a new pass dispatches from that; the queue's order
  makes the copy see every earlier dispatch's writes.
- **No precompiled shaders.** WebGPU takes no binary, so every library is a
  miss, compiled from its WGSL. A web build embeds no declarations either, so
  no miss is logged.
- **A `GPUView` is a canvas.** `GPUView-Web.cpp` configures a WebGPU canvas
  context on the selector of the view's own canvas, placed over the window's
  at the view's bounds (`Docs/Web.md`, "The surface a
  presenter gets") in `bgra8unorm`, renders each frame into its current
  texture, and lets the page show it when the turn returns; frames are paced by
  the window's `requestAnimationFrame`. Multisampling and depth are companions
  kept at the canvas's size.

- **Pass timings need `timestamp-query`.** Where the device has the feature,
  labelled passes are timed as on the other backends ("Timing a pass"), and
  where it does not, `supportsPassTimings()` is false and nothing is recorded.
  Nothing waits for the numbers: each timed frame maps one of
  `GpuTimestamps::slotCount` readback buffers after its submit, a later frame
  collects it, and a frame that finds its buffer still in flight goes untimed.
  A command buffer has its timings once it has completed, so an app without the
  nested pump reads them when `commitAsync()` resolves. WebGPU timestamps passes
  alone, so `FrameTimings::milliseconds` runs from the first labelled pass's
  start to the last one's end, zero with none labelled, and leaves out unlabelled
  work outside that. A browser may round timestamps (Chrome does, unless it is
  started with `--enable-unsafe-webgpu`, as the test launcher does), so a short
  pass can read zero; a pass whose timestamps are missing, run backwards or date from an
  earlier frame, as an empty compute pass's do in Chrome on Metal, reads zero
  too.

What it does not do yet: occlusion queries
(`supportsOcclusionQueries` false), mip generation on
the GPU (`supportsMipGeneration` false; a `mipmapped` texture's chain is the
CPU's), layered rendering, indirect draws with a count, multisampled
sampleable depth (WebGPU resolves no depth; `supportsMultisampledSampleableDepth`
false), border colours (WebGPU has no clamp-to-border address mode, so such a
sampler clamps to the edge; `supportsClampToBorder` false), storage binds off
the 256-byte offset grid (`storageBufferOffsetAlignment`), and worker-thread
`Device`s (only a `THREADS` web app has threads, and its device is the
page's one). Occlusion queries are WebGPU's own and
only not wired up yet; the rest are WebGPU's limits. `GPUTests` runs in headless Chrome (`Docs/Web.md`,
"Testing"), and so do `TextTests` and `SVGImageTests`, whose glyph atlas,
text renderers and SVG images draw on this backend.
