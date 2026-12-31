add_subdirectory(Spirv)

add_library(eacp-gpu-codegen STATIC)

target_link_libraries(eacp-gpu-codegen PUBLIC eacp-core)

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

if (WIN32)
    target_sources(eacp-gpu-codegen PRIVATE Codegen/ShaderTypeName-Windows.cpp)
else ()
    target_sources(eacp-gpu-codegen PRIVATE Codegen/ShaderTypeName-Default.cpp)
endif ()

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

add_subdirectory(CpuCompute)

add_subdirectory(ShaderCompiler)

add_subdirectory(Test)

if (NOT EACP_HAS_GPU)
    return ()
endif ()

add_library(eacp-gpu STATIC)

target_link_libraries(eacp-gpu PUBLIC
        eacp-graphics eacp-gpu-codegen eacp-cpu-compute)
target_link_libraries(eacp-gpu PRIVATE ESIMD)

target_sources(eacp-gpu PRIVATE
        Buffer/Buffer.cpp
        Buffer/RetainedBuffers.cpp
        Buffer/StreamingBuffers.cpp
        Codegen/ComputeBufferVisitor.cpp
        Codegen/ComputeProgram.cpp
        Codegen/ShaderProgram.cpp
        Codegen/ShaderWarmUp.cpp
        CommandBuffer/CommandBuffer.cpp
        CommandBuffer/Copy.cpp
        CommandBuffer/CopyPlan.cpp
        Common/FencedPools.h
        Device/Device.cpp
        Device/PowerPreference.cpp
        Frame/ComputePass.cpp
        Frame/DispatchGroups.cpp
        Frame/Frame.cpp
        Frame/IndirectDrawPlan.cpp
        Frame/OcclusionQueries.cpp
        Frame/PassBinding.cpp
        Frame/PreparedCompute.cpp
        Frame/RealtimeCompute.cpp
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
        Timing/TimestampQueries.cpp
        Texture/MipChain.cpp
        Texture/Sampler.cpp
        Texture/TextureCommon.cpp
        Texture/TextureShape.cpp
        Upscaling/ComputeTemporalUpscaler.cpp
        Upscaling/TemporalJitter.cpp
        Upscaling/TemporalUpscaleKernels.cpp
        Upscaling/TemporalUpscaler.cpp
        View/ContinuousRenderSwitch.cpp
        View/GPUView.cpp)

if (APPLE)
    target_sources(eacp-gpu PRIVATE
            Buffer/Buffer-Apple.mm
            CommandBuffer/CommandBuffer-Apple.mm
            CommandBuffer/CopyRecorder-Apple.mm
            Device/Device-Apple.mm
            Device/MetalErrors-Apple.mm
            Frame/ComputePass-Apple.mm
            Frame/Frame-Apple.mm
            Frame/OcclusionQueries-Apple.mm
            Frame/PreparedCompute-Apple.mm
            Frame/RenderPass-Apple.mm
            Pipeline/AsyncPipelines-Default.cpp
            Pipeline/ComputePipeline-Apple.mm
            Pipeline/MetalFunctions-Apple.mm
            Pipeline/RenderPipeline-Apple.mm
            Pipeline/RenderPipelineCache-Default.cpp
            RayTracing/AccelerationStructure-Apple.mm
            Shader/Dxc-Default.cpp
            Shader/ShaderLibrary-Apple.mm
            Texture/Texture-Apple.mm
            Timing/GpuTimestamps-Apple.mm
            Upscaling/TemporalUpscalerNative-Apple.mm
            View/GPUView-Apple.mm)
    target_link_libraries(eacp-gpu PRIVATE
            "-framework CoreVideo"
            "-framework Foundation"
            "-framework IOSurface"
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
            Frame/PreparedCompute-Default.cpp
            Frame/RenderPass-Windows.cpp
            Pipeline/AsyncPipelines-Default.cpp
            Pipeline/ComputePipeline-Windows.cpp
            Pipeline/RenderPipeline-Windows.cpp
            RayTracing/AccelerationStructure-Windows.cpp
            Shader/Dxc-Windows.cpp
            Shader/ShaderLibrary-Windows.cpp
            Texture/Texture-Windows.cpp
            Timing/GpuTimestamps-Windows.cpp
            Upscaling/TemporalUpscalerNative-Default.cpp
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
    target_sources(eacp-gpu PRIVATE
            Buffer/Buffer-Web.cpp
            CommandBuffer/CommandBuffer-Web.cpp
            CommandBuffer/CopyRecorder-Web.cpp
            Device/Device-Web.cpp
            Frame/ComputePass-Web.cpp
            Frame/Frame-Web.cpp
            Frame/OcclusionQueries-Web.cpp
            Frame/PreparedCompute-Default.cpp
            Frame/RenderPass-Web.cpp
            Pipeline/AsyncPipelines-Web.cpp
            Pipeline/ComputePipeline-Web.cpp
            Pipeline/RenderPipeline-Web.cpp
            Pipeline/RenderPipelineCache-Default.cpp
            RayTracing/AccelerationStructure-Web.cpp
            Shader/Dxc-Default.cpp
            Shader/ShaderLibrary-Web.cpp
            Texture/Texture-Web.cpp
            Timing/GpuTimestamps-Web.cpp
            Upscaling/TemporalUpscalerNative-Default.cpp
            View/GPUView-Web.cpp
            WebGPU/WebGPUContext-Web.cpp
            WebGPU/WebGPUPipelineCache-Web.cpp)

    get_filename_component(webgpu_pre_js
            "${CMAKE_CURRENT_LIST_DIR}/../../../CMake/Web/WebGPU.js" ABSOLUTE)
    target_compile_options(eacp-gpu PRIVATE --use-port=emdawnwebgpu)
    set(eacp_gpu_web_library
            "${CMAKE_CURRENT_SOURCE_DIR}/WebGPU/WebGPUContext-Web.js")
    target_link_options(eacp-gpu INTERFACE --use-port=emdawnwebgpu
            "SHELL:--pre-js \"${webgpu_pre_js}\""
            "SHELL:--js-library \"${eacp_gpu_web_library}\"")
    set_property(TARGET eacp-gpu APPEND PROPERTY INTERFACE_LINK_DEPENDS
            "${webgpu_pre_js}" "${eacp_gpu_web_library}")
else ()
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
            Frame/PreparedCompute-Default.cpp
            Frame/RenderPass-Linux.cpp
            Pipeline/AsyncPipelines-Default.cpp
            Pipeline/ComputePipeline-Linux.cpp
            Pipeline/RenderPipeline-Linux.cpp
            Pipeline/RenderPipelineCache-Default.cpp
            RayTracing/AccelerationStructure-Linux.cpp
            Shader/Dxc-Default.cpp
            Shader/ShaderLibrary-Linux.cpp
            Texture/Texture-Linux.cpp
            Timing/GpuTimestamps-Linux.cpp
            Upscaling/TemporalUpscalerNative-Default.cpp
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

    target_link_libraries(eacp-gpu PRIVATE eacp-vulkan eacp-spirv)
endif ()

if (APPLE AND NOT IOS)
    target_sources(eacp-gpu PRIVATE
            Sharing/SharedTexture-macOS.mm
            Sharing/SharedTextureLink-macOS.mm)
    target_link_libraries(eacp-gpu PRIVATE bsm)
else ()
    target_sources(eacp-gpu PRIVATE
            Sharing/SharedTexture-Default.cpp
            Sharing/SharedTextureLink-Default.cpp)
endif ()

set_default_target_setting(eacp-gpu)
eacp_enable_unity_build(eacp-gpu)
add_ide_sources(eacp-gpu)

add_subdirectory(Dxc)
