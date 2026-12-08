set(CMAKE_FOLDER Examples/GPU)

# The windowed GPU demos, one executable (Apps/Gallery/Gallery.cmake):
# `GPUGallery --demo Teapot`, `GPUGallery --list`.
eacp_add_gallery(GPUGallery
        DESCRIPTION "The GPU examples, one window each: run one with --demo <name>."
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/Teapot/Icon.png")

# The ones that compute, print and exit, blocking in their body through the
# nested pump: a console gallery of their own, so the windowed ones stay a
# Windows GUI-subsystem app and, on the web, need no JSPI.
eacp_add_gallery(GPUConsoleGallery CONSOLE NESTED_PUMP
        DESCRIPTION "The GPU examples that compute and print: run one with --demo <name>.")

eacp_add_demo(GPUGallery Triangle
        SOURCES Triangle/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "The hello-world triangle, from a hand-written WGSL shader.")

eacp_demo_target(triangle_target Triangle)
res_embed_add(${triangle_target}
        FILES Triangle/Triangle.metal Triangle/Triangle.hlsl Triangle/Triangle.glsl
              Triangle/Triangle.wgsl
        NAMESPACE TriangleShaders
        CATEGORY TriangleShaders)

eacp_add_demo(GPUGallery TriangleGen
        SOURCES TriangleGen/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "The triangle again, its shader and vertex layout generated from C++.")

# This and Compute embed precompiled shaders (SHADERS), which keeps each an
# executable of its own rather than a demo in its gallery.
eacp_add_demo(GPUGallery RotatingTriangle
        SOURCES RotatingTriangle/Main.cpp RotatingTriangle/RotatingShader.h
        SHADERS RotatingTriangle/Shaders.cpp
        LINKS eacp-gpu
        DESCRIPTION "A triangle spun by a uniform, its shader written in the C++ EDSL.")

eacp_add_demo(GPUGallery Teapot
        SOURCES Teapot/Main.cpp Teapot/TeapotData.h
        LINKS eacp-gpu eacp-gpu-dxc
        ICON "${CMAKE_CURRENT_SOURCE_DIR}/Teapot/Icon.png"
        DESCRIPTION "The Utah teapot, tessellated from its Bezier patches and lit.")

eacp_add_demo(GPUConsoleGallery Compute
        SOURCES Compute/Main.cpp Compute/Kernels.h
        SHADERS Compute/Shaders.cpp
        LINKS eacp-gpu
        DESCRIPTION "Compute kernels dispatched and their results read back and checked.")

# Compute feeding a draw on one frame: Frame::beginCompute, and a state buffer
# the CPU never reads back.
eacp_add_demo(GPUGallery ComputeParticles
        SOURCES ComputeParticles/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "40,000 particles integrated by a kernel and drawn in the same frame.")

# A kernel painting a texture the next pass samples full-screen: 2D dispatch
# via threadPosition() and TextureDescriptor::computeWrite.
eacp_add_demo(GPUGallery ComputeImage
        SOURCES ComputeImage/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "A compute kernel paints a texture that the next render pass samples.")

# Non-blocking submission: CommandBuffer::commitAsync overlapping GPU work with
# the CPU, measured against the blocking commit.
eacp_add_demo(GPUConsoleGallery AsyncCompute
        SOURCES AsyncCompute/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "One kernel committed blocking and asynchronously, timed and compared.")

# One kernel on both backends: ComputePass on the GPU and CpuCompute::Executor
# on the CPU, compared and timed, and the CPU path alone where no device is.
eacp_add_demo(GPUConsoleGallery CpuCompute
        SOURCES CpuCompute/Main.cpp
        LINKS eacp-gpu eacp-cpu-compute
        DESCRIPTION "One kernel on the GPU and on the CPU interpreter, compared and timed.")

eacp_add_demo(GPUGallery Paths
        SOURCES Paths/Main.cpp
        LINKS eacp-gpuwidgets
        DESCRIPTION "Vector paths tessellated and filled on the GPU.")

# Analytic antialiasing in a kernel: coverage computed per pixel from a path's
# segments, with no multisampling anywhere.
eacp_add_demo(GPUGallery PathCoverage
        SOURCES PathCoverage/Main.cpp
        LINKS eacp-gpuwidgets
        DESCRIPTION "Analytic path coverage computed in a kernel, under both fill rules.")

# Headless: what a rasterization costs on the CPU against what it costs on the
# GPU, which is the split that decides what is worth moving between them.
eacp_add_demo(GPUConsoleGallery PathBench
        SOURCES PathBench/Main.cpp
        LINKS eacp-gpuwidgets
        DESCRIPTION "What path rasterization costs on the CPU and on the GPU.")

eacp_add_demo(GPUGallery Texture
        SOURCES Texture/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "A textured quad sampled in a fragment shader.")

eacp_add_demo(GPUGallery Maze
        SOURCES Maze/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "A first-person maze walk. W/A/S/D and the arrows, click for mouse look.")

eacp_add_demo(GPUGallery Sprites
        SOURCES Sprites/Main.cpp
        LINKS eacp-sprites
        DESCRIPTION "Batched sprites from a procedural image, through SpriteRenderer.")

# Scissor-clipped scrolling panes: setScissorRect + wheel events + backingScale.
eacp_add_demo(GPUGallery Clipping
        SOURCES Clipping/Main.cpp
        LINKS eacp-sprites
        DESCRIPTION "Two scrolling panes clipped by scissor rects. Scroll over either.")

# Two thousand meshes a frame, each written as its own slice: StreamingBuffers
# under a game renderer's load - the draw order shuffled every frame and the
# byte total doubled every three seconds, with the allocation count that says
# the arenas are recycling rather than churning.
eacp_add_demo(GPUGallery StreamingStress
        SOURCES StreamingStress/Main.cpp
        LINKS eacp-gpu
        DESCRIPTION "Two thousand small meshes streamed to the GPU, each its own draw, every frame.")

# Incremental sub-region texture uploads, the glyph-atlas pattern.
eacp_add_demo(GPUGallery TextureAtlas
        SOURCES TextureAtlas/Main.cpp
        LINKS eacp-sprites
        DISPLAY_NAME "Texture Atlas"
        DESCRIPTION "An atlas filled one tile at a time through region updates.")

# A GPUView made by a hot-reloaded factory: the host owns the view, and every
# save destroys it and asks the fresh module image for a new one. An executable
# of its own, since its views are a module the host reloads.
add_subdirectory(HotReload)

# These paint an overlay with the 2D Graphics::Context, so each needs the
# native 2D tier rather than only a window and a glyph rasterizer.
if (EACP_HAS_CONTEXT)
    eacp_add_demo(GPUGallery Blending
            SOURCES Blending/Main.cpp
            LINKS eacp-gpu
            DESCRIPTION "The three blend modes side by side over the same circles.")

    eacp_add_demo(GPUGallery Instancing
            SOURCES Instancing/Main.cpp
            LINKS eacp-gpu
            DESCRIPTION "Instanced draws against a non-instanced baseline, in three panels.")

    # Stencil shadow volumes: per-face stencil ops counting depth failures, and
    # the lighting pass masked on the count. The algorithm the stencil buffer is
    # for.
    eacp_add_demo(GPUGallery StencilShadows
            SOURCES StencilShadows/Main.cpp
            LINKS eacp-gpu
            DESCRIPTION "Stencil shadow volumes, with the volumes and the count shown.")

    # Cube textures: a sky sampled by view direction and a sphere reflecting it.
    # Where the six faces go, and what a direction lookup is.
    eacp_add_demo(GPUGallery CubeMap
            SOURCES CubeMap/Main.cpp
            LINKS eacp-gpu
            DESCRIPTION "A cube-textured sky and a mirror ball reflecting it.")

    # One pass reading the depth another wrote: sampleableDepth +
    # DepthAction::Keep + depthTexture(), and the soft particles that is all
    # for. R32Float beside it.
    eacp_add_demo(GPUGallery DepthSampling
            SOURCES DepthSampling/Main.cpp
            LINKS eacp-gpu
            DESCRIPTION "Soft particles fading into the depth a previous pass wrote.")

    # The same shapes filled three ways side by side - that kernel, ear
    # clipping under 4x MSAA, and the platform's own rasterizer.
    eacp_add_demo(GPUGallery PathQuality
            SOURCES PathQuality/Main.cpp
            LINKS eacp-gpuwidgets
            DESCRIPTION "The same shapes filled by the coverage kernel, MSAA and the platform.")

    # Strokes as fills: overlapping quads, joins and caps unioned by the
    # non-zero rule, next to the platform's own stroker.
    eacp_add_demo(GPUGallery PathStroke
            SOURCES PathStroke/Main.cpp
            LINKS eacp-gpuwidgets
            DESCRIPTION "Strokes through the coverage kernel next to the platform's stroker.")
endif ()

if (EACP_HAS_TEXT)
    # Text drawn from eacp-text's glyph atlas, placed by per-glyph bearings.
    eacp_add_demo(GPUGallery GlyphAtlas
            SOURCES GlyphAtlas/Main.cpp
            LINKS eacp-sprites eacp-text
            BUNDLE_ID com.eacp.glyphatlas
            DISPLAY_NAME "Glyph Atlas"
            DESCRIPTION "Text drawn from a glyph atlas, placed by per-glyph bearings.")

    # One embedded variable face drawn at nine weights beside a family cut into
    # faces: registerMemoryFont, and a weight asked of an axis rather than
    # matched.
    eacp_add_demo(GPUGallery VariableFont
            SOURCES VariableFont/Main.cpp
            LINKS eacp-sprites eacp-text
            DISPLAY_NAME "Variable Font"
            DESCRIPTION "One variable face at nine weights beside a family cut into faces.")

    # The face is data, not code: embedded so the app carries it with nothing to
    # install and no file to find at runtime. The ResEmbed runtime key is the
    # file's basename, so InterVariable-Subset.ttf must keep that name.
    eacp_demo_target(variable_font_target VariableFont)
    res_embed_add(${variable_font_target}
            FILES     "${CMAKE_CURRENT_SOURCE_DIR}/VariableFont/InterVariable-Subset.ttf"
            NAMESPACE VariableFontAssets
            CATEGORY  VariableFontAssets)

    # Shaders compiled on a worker thread behind a progress screen, then found
    # in the device's library cache by the view that draws with them.
    eacp_add_demo(GPUGallery ShaderWarmUp
            SOURCES ShaderWarmUp/Main.cpp
            LINKS eacp-ui eacp-gpu-dxc
            DESCRIPTION "Shaders compiled on a worker behind a progress screen, then drawn.")
endif ()

if (APPLE AND NOT IOS)
    eacp_add_demo(GPUGallery VideoRecorderGpu
            SOURCES VideoRecorderGpu/Main.cpp
            LINKS eacp-gpu eacp-video
            DESCRIPTION "A GPU view recorded to an MP4 in the Downloads folder.")
endif ()
