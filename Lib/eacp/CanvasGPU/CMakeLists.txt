# eacp-canvas's coverage and blending as compute kernels, kept out of
# eacp-canvas so that the CPU rasterizer depends on eacp-core alone.
add_library(eacp-canvas-gpu STATIC)

target_sources(eacp-canvas-gpu PRIVATE
        BlendKernels.cpp
        CanvasDisplay.cpp
        ComputeCanvas.cpp
        CoverageKernels.cpp
        GradientKernels.cpp
        ImageKernels.cpp
        ImageReductionKernels.cpp
        LayerKernels.cpp
        MaskKernels.cpp
        ShadowKernels.cpp
        SubmissionQueue.cpp)

target_link_libraries(eacp-canvas-gpu PUBLIC eacp-canvas eacp-gpu eacp-cpu-compute)

set_default_target_setting(eacp-canvas-gpu)
eacp_enable_unity_build(eacp-canvas-gpu)
add_ide_sources(eacp-canvas-gpu)
