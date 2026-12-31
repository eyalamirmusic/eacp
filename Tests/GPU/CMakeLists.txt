# The device-free half: the shader EDSL walked into MSL and HLSL text and
# checked as strings, so it runs with no GPU, display or graphics library.
nano_add_executable(GPUCodegenTests
        SOURCES
            AtomicCodegenTests.cpp
            AtomicOpsCodegenTests.cpp
            BarrierCodegenTests.cpp
            CompilationInfoTests.cpp
            ComputeKernelCodegenTests.cpp
            ControlFlowCodegenTests.cpp
            Float16CodegenTests.cpp
            FragmentOutputCodegenTests.cpp
            FunctionCodegenTests.cpp
            FxcOptionTests.cpp
            GroupReductionCodegenTests.cpp
            IntegerVertexInputCodegenTests.cpp
            InterpolationCodegenTests.cpp
            OverrideCodegenTests.cpp
            PrecompiledD3D12Tests.cpp
            RayQueryCodegenTests.cpp
            ReflectionCodegenTests.cpp
            SamplerBindingCodegenTests.cpp
            ShaderCodegenTests.cpp
            ShaderCompilerTests.cpp
            ShaderEmissionTests.cpp
            SimdMatrixCodegenTests.cpp
            StageBuiltInCodegenTests.cpp
            StorageTextureCodegenTests.cpp
            StructCodegenTests.cpp
            TextureFunctionCodegenTests.cpp
            TextureSlotCodegenTests.cpp
            TypesCodegenTests.cpp
            VertexStatementCodegenTests.cpp
            WgslBuiltinCodegenTests.cpp
            WgslCodegenTests.cpp
        TARGETS eacp-gpu-codegen eacp-cpu-compute eacp-shader-compiler)

# With eacp-spirv around, every emitted GLSL source is compiled by glslang too;
# without it the checks compile to nothing and the string assertions stand alone.
function(eacp_enable_glsl_compile_checks target)
    if (TARGET eacp-spirv)
        target_link_libraries(${target} PRIVATE eacp-spirv)
        target_compile_definitions(${target} PRIVATE EACP_HAS_SPIRV=1)
    endif ()
endfunction()

eacp_enable_glsl_compile_checks(GPUCodegenTests)

# glslang's own diagnostics, parsed from the GLSL twins the device suite's
# CompilationInfoDevice cases compile.
eacp_embed_test_shaders(GPUCodegenTests
        FILES
            CompilationInfo/brokenKernel.glsl
            CompilationInfo/warnedKernel.glsl)

# The DXC the build precompiles DXIL with, for the cases that compile DXIL
# themselves; without it they self-skip.
function(eacp_enable_test_dxil target)
    if (WIN32 AND EACP_PRECOMPILE_DXIL AND NOT CMAKE_CROSSCOMPILING)
        eacp_locate_precompile_dxc(${target} dxc_directory)
        target_compile_definitions(${target} PRIVATE
                EACP_TEST_DXC_DIRECTORY="${dxc_directory}")
    endif ()
endfunction()

if (WIN32)
    target_sources(GPUCodegenTests PRIVATE FxcFlagsTests-Windows.cpp)
    eacp_enable_test_dxil(GPUCodegenTests)
endif ()

if (MSVC)
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(GPUCodegenTests PRIVATE /clang:-ffp-contract=off)
    endif ()
else ()
    target_compile_options(GPUCodegenTests PRIVATE -ffp-contract=off)
endif ()

if (NOT EACP_HAS_GPU)
    return ()
endif ()

# Everything here runs on every backend, drawing included: a scissor or a blend
# mode has no CPU-side observable. Every case self-skips without a device,
# except for the CPU half of a compute cross-check (CpuCrossCheck.h).
set(gpu_test_sources
        AdoptedMemoryTests.cpp
        AsyncPipelineTests.cpp
        AtomicOpsDeviceTests.cpp
        AtomicTests.cpp
        BackingScaleTests.cpp
        BaseVertexTests.cpp
        BlendStateTests.cpp
        BufferAccessTests.cpp
        BufferFillTests.cpp
        BufferRangeTests.cpp
        CommandBufferTimingTests.cpp
        CommandBufferWaitTests.cpp
        CompilationInfoDeviceTests.cpp
        CompressedTextureTests.cpp
        CopyTests.cpp
        ComputeBufferRangeTests.cpp
        ComputeBufferSlotTests.cpp
        ConcurrentPassTests.cpp
        ContinuousRenderSwitchTests.cpp
        ControlFlowDeviceTests.cpp
        CoordinateSpaceTests.cpp
        CubeTextureTests.cpp
        CullModeTests.cpp
        DepthActionTests.cpp
        DepthBiasTests.cpp
        DepthClearTests.cpp
        DepthTextureTests.cpp
        DevicePresenceTests.cpp
        Dispatch3DTests.cpp
        PowerPreferenceTests.cpp
        ExternalGeometryTests.cpp
        Float16DeviceTests.cpp
        FormatTargetTests.cpp
        TextureFormatTests.cpp
        DrawableCopyTests.cpp
        MultiViewFrameTests.cpp
        FrameComputeTests.cpp
        FrameRedirectTests.cpp
        FrameTimingTests.cpp
        FragmentBuiltInTests.cpp
        FunctionDeviceTests.cpp
        GPUSmokeTests.cpp
        GPUSnapshotTests.cpp
        GroupReductionTests.cpp
        HoistingTests.cpp
        IndirectDispatchTests.cpp
        IndirectDrawTests.cpp
        InPlaceComputeTests.cpp
        InPlaceRecordTests.cpp
        InterpolationDeviceTests.cpp
        IntrinsicTests.cpp
        KernelBuiltInDeviceTests.cpp
        KernelImageTests.cpp
        LargeBufferTests.cpp
        MipmapTests.cpp
        MultiDeviceTests.cpp
        MultisampledTargetTests.cpp
        MipGenerationTests.cpp
        MultiTargetTests.cpp
        OcclusionQueryTests.cpp
        OverrideDeviceTests.cpp
        PackedBFloat16Tests.cpp
        PackedHalfTests.cpp
        PackedQuantizedTests.cpp
        PerDeviceTests.cpp
        PipelineStateTests.cpp
        PrecompiledShaderTests.cpp
        PreparedComputeTests.cpp
        ProgramGraphTests.cpp
        RayQueryDeviceTests.cpp
        RayQueryPathTests.cpp
        RecordedCountsTests.cpp
        RenderBufferRangeTests.cpp
        RenderTargetDepthTests.cpp
        RetainedInstancesTests.cpp
        RenderTargetTests.cpp
        RenderScaleTests.cpp
        RowPaddingTests.cpp
        SamplerBindingDeviceTests.cpp
        SamplerTests.cpp
        ScissorTests.cpp
        SelectTests.cpp
        ShaderBlendTests.cpp
        ShaderCompileTests.cpp
        ShaderWarmUpTests.cpp
        ShadowSamplingTests.cpp
        SharedMemoryTests.cpp
        SimdMatrixTests.cpp
        SpriteBatchTests.cpp
        StageBuiltInTests.cpp
        StencilTests.cpp
        StorageTextureDeviceTests.cpp
        StorePlacementTests.cpp
        StreamedRangeDrawTests.cpp
        StreamingBufferTests.cpp
        StripIndexTests.cpp
        StructDeviceTests.cpp
        SubresourceTargetTests.cpp
        SuppliedMipChainTests.cpp
        TextureCreationTests.cpp
        TextureFunctionDeviceTests.cpp
        TextureLifetimeTests.cpp
        TextureReadTests.cpp
        TextureRegionTests.cpp
        TextureArrayTests.cpp
        TextureSamplingTests.cpp
        TemporalUpscalerTests.cpp
        TextureSlotTests.cpp
        TextureUpdateTests.cpp
        ThreadGroupSizeTests.cpp
        ThreadIndexVectorTests.cpp
        TypesDeviceTests.cpp
        UIntBufferTests.cpp
        UIntBufferVectorTests.cpp
        UIntScalarTests.cpp
        UIntVectorTests.cpp
        UnboundBufferSlotTests.cpp
        VertexFormatTests.cpp
        VertexOnlyPipelineTests.cpp
        VertexStatementDeviceTests.cpp
        VertexTextureTests.cpp
        ViewportTests.cpp
        WgslIntrinsicTests.cpp
        TestMain.cpp)

if (EACP_HAS_THREADS)
    list(APPEND gpu_test_sources RealtimeComputeTests.cpp)
endif ()

# The zero-copy CVPixelBuffer wrap test and the Metal build-failure policy are
# Metal-only Objective-C++; the ray queries' MSL is compiled by Metal beside
# them.
if (APPLE)
    list(APPEND gpu_test_sources TextureInteropTests.mm MetalErrorsTests.mm
                                 RayQueryLibraryTests-Apple.cpp)

    # Hand-written MSL ray queries against the Metal acceleration structures.
    list(APPEND gpu_test_sources RayQueryMetalTests-Apple.cpp)

    if (NOT IOS)
        list(APPEND gpu_test_sources HiddenWindowTests-macOS.mm
                                     SharedTextureMessageTests-macOS.cpp)
    endif ()
endif ()

# Starts SharedTextureHarness below, the process that renders the textures.
if (EACP_HAS_THREADS AND NOT IOS AND NOT ANDROID)
    list(APPEND gpu_test_sources SharedTextureTests.cpp)
endif ()

# PrecompiledShaderTests' build played in-process: each platform compiles a
# source to its own backend's binary (PrecompiledTestBlobs.h).
if (APPLE)
    list(APPEND gpu_test_sources PrecompiledTestBlobs-Apple.cpp)
elseif (WIN32)
    list(APPEND gpu_test_sources PrecompiledTestBlobs-Windows.cpp)
elseif (EMSCRIPTEN)
    # PresentTests-Web: a GPUView on the page's canvas, in headless Chrome.
    list(APPEND gpu_test_sources
         PrecompiledTestBlobs-Web.cpp PresentTests-Web.cpp OpenPassFlushTests-Web.cpp
         AsyncPipelineTests-Web.cpp FrameTimingTests-Web.cpp)

    # It asks WebGPU itself whether the device has timestamp-query.
    set_source_files_properties(FrameTimingTests-Web.cpp PROPERTIES
            COMPILE_OPTIONS --use-port=emdawnwebgpu)
else ()
    list(APPEND gpu_test_sources PrecompiledTestBlobs-Linux.cpp)
endif ()

# The one file that needs a display: a GPUView presenting through a Vulkan
# swapchain onto a Wayland surface. Self-skips without a compositor. Beside it,
# the deferred initial image transition, which is a Vulkan-only shape and is
# pinned by counting the backend's submissions, the synchronization2 flag
# translation the legacy barrier path runs on, which needs no device, the
# placeholders an unbound slot reads and the thread-group limit check.
if (LINUX)
    list(APPEND gpu_test_sources
            LegacySyncTests-Linux.cpp
            PlaceholderTests-Linux.cpp
            PresentTests-Linux.cpp
            RayQueryVulkanTests-Linux.cpp
            TextureSettleTests-Linux.cpp
            WorkGroupLimitTests-Linux.cpp)
endif ()

# GPUView::setTransparent over a child window, read back from the composed
# desktop. Self-skips without a device or a compositor.
if (WIN32)
    list(APPEND gpu_test_sources TransparentViewTests-Windows.cpp)
endif ()

if (WIN32)
    list(APPEND gpu_test_sources GPUSnapshotTests-Windows.cpp)
endif ()

# A window resized from inside its GPUView's open frame, under the debug layer
# in debug builds. Self-skips without a device or a compositor.
if (WIN32)
    list(APPEND gpu_test_sources ResizeInFrameTests-Windows.cpp)
endif ()

# A plug-in module unloaded by its host after bringing up the shared devices,
# with SharedDeviceUnloadFixture and SharedDeviceUnloadHost below.
if (WIN32)
    list(APPEND gpu_test_sources SharedDeviceUnloadTests-Windows.cpp)
endif ()

# The opt-in DXC compile, and EACP_D3D12_DXC=1 in TestMain.cpp, which runs the
# whole suite under it.
if (WIN32)
    list(APPEND gpu_test_sources DxcTests-Windows.cpp)
endif ()

# Hardware ray queries on D3D12, through hand-written HLSL compiled by DXC.
if (WIN32)
    list(APPEND gpu_test_sources RayQueryD3D12Tests-Windows.cpp)
endif ()

# Which of the build's DXBC and DXIL a device loads, built by the shader
# compiler in the case.
if (WIN32)
    list(APPEND gpu_test_sources PrecompiledFormatTests-Windows.cpp)
endif ()

if (WIN32)
    list(APPEND gpu_test_sources RenderPipelineCacheTests-Windows.cpp
                                 IntelDirect3D12AdapterTests-Windows.cpp)
endif ()

# TextureDescriptor's clear values as D3D12's optimised clear value, read off
# the debug layer's info queue where there is one.
if (WIN32)
    list(APPEND gpu_test_sources ClearValueTests-Windows.cpp)
endif ()

# A compute pipeline destroyed while the GPU still owes the work that bound it.
if (WIN32)
    list(APPEND gpu_test_sources ComputePipelineLifetimeTests-Windows.cpp)
endif ()

# eacp-sprites is linked because CoordinateSpaceTests draws real rects through
# SpriteRenderer: the y-axis contract it pins is between Rect and the things
# that draw it, so it cannot be checked without one of them. SpriteBatchTests
# rides the same path to pin what the renderer's batching may not reorder.
# eacp-cpu-compute is the other half of CpuCrossCheck.h: the compute suites
# run each kernel on the CPU too, with or without a device.
#
# The groups labelled `nightly`, which CI runs only on its nightly schedule:
# the full-size twins of groups every push runs small, i.e. thousands of rays
# through a crowded scene, the retries that tell a device which never
# overlaps two submissions from an update that waits for both, the f16
# built-ins and matrix shapes past one of each width, and the blocked product
# at a Whisper encoder's width. NanoTest labels them natively; on the web,
# eacp_web_discover_tests does (EACP_WEB_NIGHTLY_GROUPS below).
set(gpu_nightly_groups RayQueryPathFull CommandBufferWaitOverlap
        Float16DeviceFull SimdMatrixFull)
list(JOIN gpu_nightly_groups "|" gpu_nightly_alternatives)

nano_add_executable(GPUTests
        NO_MAIN
        SOURCES
            ${gpu_test_sources}
        TARGETS eacp-sprites eacp-gpu eacp-cpu-compute
        NIGHTLY_MATCHING "^(${gpu_nightly_alternatives})/")

eacp_enable_glsl_compile_checks(GPUTests)

if (EACP_HAS_THREADS AND NOT IOS AND NOT ANDROID)
    add_executable(SharedTextureHarness SharedTextureHarness.cpp)
    target_link_libraries(SharedTextureHarness PRIVATE eacp-sprites eacp-gpu)
    set_default_target_setting(SharedTextureHarness)

    target_compile_definitions(GPUTests PRIVATE
            EACP_SHARED_TEXTURE_HARNESS="$<TARGET_FILE:SharedTextureHarness>")
    add_dependencies(GPUTests SharedTextureHarness)
endif ()

# The hand-written shaders, one file per dialect under Shaders/<suite>/, read
# through Common.h's shaderTwins.
eacp_embed_test_shaders(GPUTests)

if (WIN32)
    target_link_libraries(GPUTests PRIVATE eacp-gpu-dxc eacp-shader-compiler)
    eacp_enable_test_dxil(GPUTests)
endif ()

# The module has eacp linked in, as a plug-in has; the host links nothing of
# eacp's, as a DAW or a validator does, and runs in a process of its own so a
# deadlocked unload ends in a timeout rather than a hung suite.
if (WIN32)
    eacp_add_plugin(SharedDeviceUnloadFixture SharedDeviceUnloadFixture-Windows.cpp)
    target_link_libraries(SharedDeviceUnloadFixture
            PRIVATE eacp-gpu eacp-gpuwidgets eacp-graphics)

    add_executable(SharedDeviceUnloadHost SharedDeviceUnloadHost-Windows.cpp)
    set_default_target_setting(SharedDeviceUnloadHost)

    target_compile_definitions(GPUTests PRIVATE
            EACP_SHARED_DEVICE_UNLOAD_FIXTURE="$<TARGET_FILE:SharedDeviceUnloadFixture>"
            EACP_SHARED_DEVICE_UNLOAD_HOST="$<TARGET_FILE:SharedDeviceUnloadHost>")
    add_dependencies(GPUTests SharedDeviceUnloadFixture SharedDeviceUnloadHost)
endif ()

# TextureSettleTests reads VulkanContext::submissionCount, so this one test
# target sees the backend eacp-gpu otherwise keeps to itself.
if (LINUX)
    target_link_libraries(GPUTests PRIVATE eacp-vulkan)
endif ()

if (APPLE)
    target_link_libraries(GPUTests PRIVATE "-framework CoreVideo")
endif ()

# On the web the suite needs WebGPU, which node has none of, so it runs in
# headless Chrome with its GPU on: one ctest entry per case group, each a page
# of its own (eacp_web_discover_tests HEADLESS). It links the nested pump, as
# every web suite does, but not node's file system, since a page has none.
if (EMSCRIPTEN)
    eacp_web_link_options(gpu_web_link_options)
    target_link_options(GPUTests PRIVATE ${gpu_web_link_options})
    target_link_libraries(GPUTests PRIVATE eacp-core-nested-pump)
    set_target_properties(GPUTests PROPERTIES
            EACP_WEB_NESTED_PUMP TRUE
            EACP_WEB_NIGHTLY_GROUPS "${gpu_nightly_groups}")
    eacp_web_discover_tests(GPUTests HEADLESS)

    # The same backend without the nested pump, as a windowed app links it:
    # what may not wait for the GPU - unaligned updates, refused objects,
    # readbacks - checked on a later turn of the page's loop (NoPump/). Its
    # device is requested without the features WithheldFeatures-Web.js names.
    nano_add_executable(GPUNoPumpTests
            NO_MAIN
            SOURCES
                NoPump/TestMain-Web.cpp
                NoPump/NoPumpTests-Web.cpp
            TARGETS eacp-gpu)

    # The cases reach WebGPU itself to read back what eacp cannot here, so they
    # compile against the port's headers as eacp-gpu does.
    target_compile_options(GPUNoPumpTests PRIVATE --use-port=emdawnwebgpu)

    get_filename_component(withheld_features_pre_js
            "${CMAKE_CURRENT_SOURCE_DIR}/NoPump/WithheldFeatures-Web.js" ABSOLUTE)
    target_link_options(GPUNoPumpTests PRIVATE ${gpu_web_link_options}
            "SHELL:--pre-js \"${withheld_features_pre_js}\"")
    set_property(TARGET GPUNoPumpTests APPEND PROPERTY
            LINK_DEPENDS "${withheld_features_pre_js}")
    eacp_web_discover_tests(GPUNoPumpTests HEADLESS)

    # Exits with a timed frame's readback in flight, built as an app is
    # (Tests/CMakeLists.txt registers it).
    add_executable(QuitWithTimedFrameHarness QuitWithTimedFrameHarness-Web.cpp)
    target_link_libraries(QuitWithTimedFrameHarness PRIVATE eacp-gpu)
    set_default_target_setting(QuitWithTimedFrameHarness)
    eacp_web_executable(QuitWithTimedFrameHarness NO_GALLERY)
endif ()

if (APPLE AND NOT IOS)
    target_link_libraries(GPUTests PRIVATE "-framework Cocoa")
endif ()

# One small dispatch timed from input to output, ordinary and prepared, on a
# thread of its own.
if (EACP_HAS_THREADS)
    add_executable(GPUComputeLatencyBench GPUComputeLatencyBench.cpp)
    target_link_libraries(GPUComputeLatencyBench PRIVATE eacp-gpu)
endif ()

# The present cases open a window each, and on the X11 lane they share the
# display with X11WindowTests: no window manager there means the windows
# overlap at the same place, and the one underneath is sent an Expose that its
# presenting view answers with a repaint - a frame the case never asked for.
# The Present group takes the same lock the X11 groups do, which serialises
# every window-opening group on the lane against every other.
if (LINUX AND NOT CMAKE_CROSSCOMPILING)
    set(present_lock_file "${CMAKE_CURRENT_BINARY_DIR}/PresentSerialisation.cmake")

    file(WRITE "${present_lock_file}"
            "set_tests_properties(Present PROPERTIES\n"
            "        RESOURCE_LOCK eacp-linux-display)\n")

    set_property(DIRECTORY APPEND PROPERTY
            TEST_INCLUDE_FILES "${present_lock_file}")
endif ()
