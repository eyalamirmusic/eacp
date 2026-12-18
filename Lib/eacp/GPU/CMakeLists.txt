add_subdirectory(Spirv)

# The shader codegen layer is pure portable C++ (string generation only), so it
# is its own target and builds on every platform. eacp-gpu links it publicly.
add_library(eacp-gpu-codegen STATIC)

target_link_libraries(eacp-gpu-codegen PUBLIC eacp-core)

# The EACP_SHADER reflection macro engine uses __VA_OPT__, which MSVC only
# supports under its conforming preprocessor. The macro lives in a public header,
# so the flag is PUBLIC to reach consumers. Mirrors Miro's MIRO_REFLECT setup.
target_compile_options(eacp-gpu-codegen PUBLIC
        $<$<CXX_COMPILER_ID:MSVC>:/Zc:preprocessor>)

target_sources(eacp-gpu-codegen PRIVATE
        Codegen/ComputeKernel.cpp
        Codegen/OverrideValues.cpp
        Codegen/PackedScalars.cpp
        Codegen/PackedVertex.cpp
        Codegen/RayQuery.cpp
        Codegen/RayQueryFallbackLayout.h
        Codegen/RayQueryLowering.cpp
        Codegen/Samplers.cpp
        Codegen/ShaderAuthoring.cpp
        Codegen/ShaderBindings.cpp
        Codegen/ShaderBuilder.cpp
        Codegen/ShaderComputeEmitter.cpp
        Codegen/ShaderDeclarations.cpp
        Codegen/ShaderDialect.cpp
        Codegen/ShaderEmitter.cpp
        Codegen/ShaderExpressionPrinter.cpp
        Codegen/ShaderFunctionEmission.cpp
        Codegen/ShaderFunctionInlining.cpp
        Codegen/ShaderGraphAnalysis.cpp
        Codegen/ShaderHelpers.cpp
        Codegen/ShaderStageEmitter.cpp
        Codegen/ShaderStageEmitterGroups.cpp
        Codegen/ShaderStageEmitterRayQueries.cpp
        Codegen/ShaderGraph.cpp
        Codegen/ShaderMembers.cpp
        Codegen/ShaderOverrideEmission.cpp
        Codegen/ShaderReflection.cpp
        Codegen/ShaderSets.cpp
        Codegen/ShaderStruct.cpp
        Codegen/ShaderStructEmission.cpp
        Codegen/ShaderTexturePrinter.cpp
        Codegen/ShaderTypes.cpp
        Codegen/ShaderValue.cpp
        Codegen/ShaderWgslHelpers.cpp
        Codegen/TextureFunctions.cpp
        Codegen/UniformLayout.cpp
        Pipeline/VertexLayout.cpp
        Shader/CompilationInfo.cpp
        Shader/Fxc.cpp
        Shader/PipelineConstants.cpp
        Shader/PrecompiledD3D12.cpp
        Shader/PrecompiledNames.cpp
        Shader/ShaderCompilation.cpp
        Shader/ShaderSource.cpp
        Texture/Texture.cpp)

# How a shader class's C++ name is read back: MSVC's type_info names it plainly,
# everyone else's is mangled.
if (WIN32)
    target_sources(eacp-gpu-codegen PRIVATE Codegen/ShaderTypeName-Windows.cpp)
else ()
    target_sources(eacp-gpu-codegen PRIVATE Codegen/ShaderTypeName-Default.cpp)
endif ()

# Which dialect build() calls the native one: selection only, no backend. On
# Windows also the DXC loader, which the build tool's DXIL shares with the
# runtime and which reaches dxcompiler.dll only at run time.
if (APPLE)
    target_sources(eacp-gpu-codegen PRIVATE Codegen/ShaderBuilder-Apple.cpp)
elseif (WIN32)
    target_sources(eacp-gpu-codegen PRIVATE
            Codegen/ShaderBuilder-Windows.cpp
            Shader/DxcLibrary-Windows.cpp)
elseif (EMSCRIPTEN)
    target_sources(eacp-gpu-codegen PRIVATE Codegen/ShaderBuilder-Web.cpp)
else ()
    target_sources(eacp-gpu-codegen PRIVATE Codegen/ShaderBuilder-Linux.cpp)
endif ()

set_default_target_setting(eacp-gpu-codegen)
eacp_enable_unity_build(eacp-gpu-codegen)
add_ide_sources(eacp-gpu-codegen)

# The CPU executor, device-free like the codegen it links, so it builds wherever
# that does.
add_subdirectory(CpuCompute)

# The ahead-of-time shader compiler, device-free for the same reason.
add_subdirectory(ShaderCompiler)

# What eacp's own tests link to treat shader warnings as errors
# (eacp_shader_warnings_as_errors).
add_subdirectory(Test)

if (NOT EACP_HAS_GPU)
    return ()
endif ()

add_library(eacp-gpu STATIC)

target_link_libraries(eacp-gpu PUBLIC eacp-graphics eacp-gpu-codegen)

target_sources(eacp-gpu PRIVATE
        Buffer/Buffer.cpp
        Buffer/RetainedBuffers.cpp
        Buffer/StreamingBuffers.cpp
        Codegen/ComputeProgram.cpp
        Codegen/ShaderProgram.cpp
        Codegen/ShaderWarmUp.cpp
        CommandBuffer/CommandBuffer.cpp
        CommandBuffer/Copy.cpp
        CommandBuffer/CopyPlan.cpp
        Common/FencedPools.h
        Device/Device.cpp
        Frame/ComputePass.cpp
        Frame/Frame.cpp
        Frame/IndirectDrawPlan.cpp
        Frame/OcclusionQueries.cpp
        Frame/RenderPass.cpp
        Pipeline/RenderPipeline.cpp
        RayTracing/AccelerationStructure.cpp
        RayTracing/ComputeAccelerationStructure.cpp
        RayTracing/ComputeBvhKernels.cpp
        Shader/Dxc.cpp
        Shader/PrecompiledShaders.cpp
        Shader/ShaderLibrary.cpp
        Shader/ShaderLibraryCache.cpp
        Timing/CommandTimer.cpp
        Timing/FrameTimer.cpp
        Timing/PassShares.cpp
        Texture/MipChain.cpp
        Texture/Sampler.cpp
        Texture/TextureShape.cpp
        View/ContinuousRenderSwitch.cpp
        View/GPUView.cpp)

if (APPLE)
    # The Metal backend is shared across macOS and iOS (the -Apple files); only
    # GPUView's backing-scale lookup is platform-specific.
    target_sources(eacp-gpu PRIVATE
            Buffer/Buffer-Apple.mm
            CommandBuffer/CommandBuffer-Apple.mm
            CommandBuffer/CopyRecorder-Apple.mm
            Device/Device-Apple.mm
            Device/MetalErrors-Apple.mm
            Frame/ComputePass-Apple.mm
            Frame/Frame-Apple.mm
            Frame/OcclusionQueries-Apple.mm
            Frame/RenderPass-Apple.mm
            Pipeline/ComputePipeline-Apple.mm
            Pipeline/MetalFunctions-Apple.mm
            Pipeline/RenderPipeline-Apple.mm
            Pipeline/RenderPipelineCache-Default.cpp
            RayTracing/AccelerationStructure-Apple.mm
            Shader/Dxc-Default.cpp
            Shader/ShaderLibrary-Apple.mm
            Texture/Texture-Apple.mm
            Timing/GpuTimestamps-Apple.mm
            View/GPUView-Apple.mm)
    target_link_libraries(eacp-gpu PRIVATE
            "-framework CoreVideo"
            "-framework Foundation"
            "-framework Metal"
            "-framework QuartzCore")

    if (IOS)
        target_sources(eacp-gpu PRIVATE View/GPUView-iOS.mm)
        target_link_libraries(eacp-gpu PRIVATE "-framework UIKit")
    else ()
        target_sources(eacp-gpu PRIVATE View/GPUView-macOS.mm)
        target_link_libraries(eacp-gpu PRIVATE "-framework Cocoa")
    endif ()
elseif (WIN32)
    target_sources(eacp-gpu PRIVATE
            Buffer/Buffer-Windows.cpp
            CommandBuffer/CommandBuffer-Windows.cpp
            CommandBuffer/CopyRecorder-Windows.cpp
            Device/Device-Windows.cpp
            Frame/ComputePass-Windows.cpp
            Frame/Frame-Windows.cpp
            Frame/OcclusionQueries-Windows.cpp
            Frame/RenderPass-Windows.cpp
            Pipeline/ComputePipeline-Windows.cpp
            Pipeline/RenderPipeline-Windows.cpp
            RayTracing/AccelerationStructure-Windows.cpp
            Shader/Dxc-Windows.cpp
            Shader/ShaderLibrary-Windows.cpp
            Texture/Texture-Windows.cpp
            Timing/GpuTimestamps-Windows.cpp
            View/GPUView-Windows.cpp
            Windows/D3D12Context-Windows.cpp
            Windows/D3D12PipelineCache-Windows.cpp
            Windows/D3D12Types-Windows.cpp)
    target_link_libraries(eacp-gpu PRIVATE
            d3d12
            dxgi
            d3dcompiler
            windowsapp
            runtimeobject)
elseif (EMSCRIPTEN)
    # The WebGPU backend, over Emscripten's emdawnwebgpu port: webgpu.h and the
    # JS library behind it come with --use-port, and Web/WebGPU.js acquires
    # the device before main(). Shaders are WGSL, emitted by eacp-gpu-codegen.
    target_sources(eacp-gpu PRIVATE
            Buffer/Buffer-Web.cpp
            CommandBuffer/CommandBuffer-Web.cpp
            CommandBuffer/CopyRecorder-Web.cpp
            Device/Device-Web.cpp
            Frame/ComputePass-Web.cpp
            Frame/Frame-Web.cpp
            Frame/OcclusionQueries-Web.cpp
            Frame/RenderPass-Web.cpp
            Pipeline/ComputePipeline-Web.cpp
            Pipeline/RenderPipeline-Web.cpp
            Pipeline/RenderPipelineCache-Default.cpp
            RayTracing/AccelerationStructure-Web.cpp
            Shader/Dxc-Default.cpp
            Shader/ShaderLibrary-Web.cpp
            Texture/Texture-Web.cpp
            Timing/GpuTimestamps-Web.cpp
            View/GPUView-Web.cpp
            WebGPU/WebGPUContext-Web.cpp)

    get_filename_component(webgpu_pre_js
            "${CMAKE_CURRENT_LIST_DIR}/../../../CMake/Web/WebGPU.js" ABSOLUTE)
    target_compile_options(eacp-gpu PRIVATE --use-port=emdawnwebgpu)
    target_link_options(eacp-gpu INTERFACE --use-port=emdawnwebgpu
            "SHELL:--pre-js \"${webgpu_pre_js}\"")
    set_property(TARGET eacp-gpu APPEND PROPERTY INTERFACE_LINK_DEPENDS
            "${webgpu_pre_js}")
else ()
    # The Vulkan backend. Nothing here links a window system: the connection,
    # surface and window it presents to arrive as a NativeSurfaceHandle, and
    # the only headers that come in are the ones vulkan_wayland.h and
    # vulkan_xcb.h declare their create-info structs from.
    if (NOT TARGET eacp-spirv)
        message(FATAL_ERROR
                "A Linux build needs the SPIR-V compiler: the Vulkan "
                "backend has no shader compiler in the OS and builds every "
                "pipeline from GLSL through glslang. Configure with "
                "-DEACP_BUILD_SPIRV=ON.")
    endif ()

    find_package(VulkanBackend REQUIRED)

    target_sources(eacp-gpu PRIVATE
            Buffer/Buffer-Linux.cpp
            CommandBuffer/CommandBuffer-Linux.cpp
            CommandBuffer/CopyRecorder-Linux.cpp
            Device/Device-Linux.cpp
            Frame/ComputePass-Linux.cpp
            Frame/Frame-Linux.cpp
            Frame/OcclusionQueries-Linux.cpp
            Frame/RenderPass-Linux.cpp
            Pipeline/ComputePipeline-Linux.cpp
            Pipeline/RenderPipeline-Linux.cpp
            Pipeline/RenderPipelineCache-Default.cpp
            RayTracing/AccelerationStructure-Linux.cpp
            Shader/Dxc-Default.cpp
            Shader/ShaderLibrary-Linux.cpp
            Texture/Texture-Linux.cpp
            Timing/GpuTimestamps-Linux.cpp
            View/GPUView-Linux.cpp
            Vulkan/VulkanAccelerationStructures-Linux.cpp
            Vulkan/VulkanContext-Linux.cpp
            Vulkan/VulkanLegacySync-Linux.cpp
            Vulkan/VulkanPlaceholders-Linux.cpp
            Vulkan/VulkanRenderPass-Linux.cpp
            Vulkan/VulkanSpirvReflection-Linux.cpp
            Vulkan/VulkanTypes-Linux.cpp)

    if (ANDROID)
        target_sources(eacp-gpu PRIVATE Vulkan/VulkanSurface-Android.cpp)
    else ()
        target_sources(eacp-gpu PRIVATE Vulkan/VulkanSurface-Linux.cpp)
    endif ()

    # Both PRIVATE: neither Vulkan nor glslang reaches past this library.
    target_link_libraries(eacp-gpu PRIVATE eacp-vulkan eacp-spirv)
endif ()

set_default_target_setting(eacp-gpu)
eacp_enable_unity_build(eacp-gpu)
add_ide_sources(eacp-gpu)

# Dxc::Options::locateLibrary's default answer, fetching the official DXC
# release through OnlineResource. Its own target so eacp-gpu stays free of
# eacp-network, and an app that never opts in links nothing for it.
add_subdirectory(Dxc)
