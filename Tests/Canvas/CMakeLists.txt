# Records what CoreGraphics and CoreText draw, for the canvas tests to match.
if (APPLE AND NOT IOS)
    add_executable(CanvasOracle Oracle/Oracle-macOS.cpp)
    target_link_libraries(CanvasOracle PRIVATE "-framework ApplicationServices")
endif ()

# The recordings live outside the repository. The environment variables of the
# same names override these at run time; a case whose data is absent prints
# [SKIPPED] and CTest reports it skipped.
set(EACP_CANVAS_REFERENCE_DIR "" CACHE PATH
        "Directory holding the oracle's scenes.txt and reference.bin")
set(EACP_CANVAS_HELDOUT_DIR "" CACHE PATH
        "Directory holding held-out recordings, heldout<N>.txt and heldout<N>.bin")

nano_add_executable(CanvasTests
        SOURCES BadInputTests.cpp BlendTests.cpp ColorTests.cpp CoverageTests.cpp
            CubicTests.cpp FittedTests.cpp GlyphTests.cpp GradientTests.cpp
            HairlineTests.cpp HeldOutTests.cpp ImageTests.cpp LayerTests.cpp
            ParallelRasterizerTests.cpp RasterizerTests.cpp ReferenceTests.cpp
            ShadowTests.cpp StrokeTests.cpp TieTests.cpp
        TARGETS eacp-canvas
        GROUP_BY CASE
        PROPERTIES SKIP_REGULAR_EXPRESSION "\\[SKIPPED\\]")

target_compile_definitions(CanvasTests PRIVATE
        EACP_CANVAS_REFERENCE_DIR="${EACP_CANVAS_REFERENCE_DIR}"
        EACP_CANVAS_HELDOUT_DIR="${EACP_CANVAS_HELDOUT_DIR}")

# A hash of every replayed scene's pixels, to compare machines and builds.
add_executable(CanvasReplay Replay.cpp)
target_link_libraries(CanvasReplay PRIVATE eacp-canvas NanoTest)

# The same scenes through the compute kernels of eacp-canvas-gpu.
if (TARGET eacp-canvas-gpu)
    add_executable(CanvasComputeReplay ComputeReplay.cpp)
    target_link_libraries(CanvasComputeReplay PRIVATE eacp-canvas-gpu NanoTest)

    add_executable(CanvasComputeBench ComputeBench.cpp)
    target_link_libraries(CanvasComputeBench PRIVATE
            eacp-canvas-gpu eacp-test-support NanoTest)

    # The compute canvas against eacp-canvas, byte for byte, on the CPU executor
    # and on the GPU; the device cases print [SKIPPED] with no adapter. The
    # full cases are nightly; the quick ones, the two cheap full ones and the
    # gradient timings run on every push.
    nano_add_executable(CanvasComputeTests
            NO_MAIN
            SOURCES ComputeTests.cpp ComputeBadInputTests.cpp ComputeBlendTests.cpp
                ComputeBoundTests.cpp ComputeCrossingTests.cpp
                ComputeGradientTests.cpp ComputeImageTests.cpp
                ComputeLayerTests.cpp ComputeMaskTests.cpp ComputeSampledTests.cpp
                ComputeSampledTransformTests.cpp ComputeShadowTests.cpp ComputeSharedKernelTests.cpp ComputeTexelTests.cpp
                ComputeThinTests.cpp ComputeTieTests.cpp ComputeWaitTests.cpp ComputeTestsMain.cpp
            TARGETS eacp-canvas-gpu eacp-test-support
            GROUP_BY CASE
            NIGHTLY_MATCHING "^Canvas/Compute/(executor|device(HeldOut|GlyphHeldOut|BoundedAdversarial|WideShapes|RandomColors|RandomBlends|BlendArithmetic|ShadingArithmetic|BlendScenes|BlendGradients|LayerArithmetic|LayerScenes|RandomLayers|ShadowScenes|RandomShadows|RandomImagesPart[1-4]|Image(Neighbours|Reductions|Transforms|Clips)|Gradients|GradientScenes|Color(Reference|Fitted|HeldOut)|(Color)?StrokeHeldOut|NestedClips|ThinStrokes|ThinAdversarial|WideThinLines)$)"
            PROPERTIES SKIP_REGULAR_EXPRESSION "\\[SKIPPED\\]")

    target_compile_definitions(CanvasComputeTests PRIVATE
            EACP_CANVAS_REFERENCE_DIR="${EACP_CANVAS_REFERENCE_DIR}"
            EACP_CANVAS_HELDOUT_DIR="${EACP_CANVAS_HELDOUT_DIR}")

    # The quick set in headless Chrome, as GPUTests runs, since node has no
    # WebGPU. A page has no file system, so no recordings.
    if (EMSCRIPTEN)
        eacp_web_link_options(canvas_compute_web_link_options)
        target_link_options(CanvasComputeTests PRIVATE
                ${canvas_compute_web_link_options})
        target_link_libraries(CanvasComputeTests PRIVATE eacp-core-nested-pump)
        set_target_properties(CanvasComputeTests PROPERTIES
                EACP_WEB_NESTED_PUMP TRUE)
        eacp_web_discover_tests(CanvasComputeTests HEADLESS
                CASES_MATCHING "^Canvas/Compute/quick/"
                SKIP_REGULAR_EXPRESSION "\\[SKIPPED\\]")
    endif ()
endif ()
