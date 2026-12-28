# The CPU executor for compute kernels: an interpreter over the ShaderGraph a
# kernel records, so it links against the codegen layer and ESIMD alone and
# builds on every platform, a tree with no graphics backend included.
add_library(eacp-cpu-compute STATIC)

target_sources(eacp-cpu-compute PRIVATE
        Bindings.cpp
        Builtins.cpp
        CpuUniformVisitor.cpp
        Evaluate.cpp
        Executor.cpp
        Helpers.cpp
        LaneDispatch.cpp
        NativeKernelBlocks.cpp
        NativeKernelEmitter.cpp
        NativeKernelRegistry.cpp
        NativeKernelShards.cpp
        NativeNames.cpp
        NativeSourceText.cpp
        Plan.cpp
        PlanLayout.cpp
        PlanNodes.cpp
        PlanSchedule.cpp
        PlanStatements.cpp
        SimdMath.cpp
        SimdMatrix.cpp
        Statements.cpp
        Workspace.cpp)

target_link_libraries(eacp-cpu-compute PUBLIC eacp-gpu-codegen PRIVATE ESIMD)

# Compiled again for AVX2 in an x86-64 build, and chosen at run time.
esimd_target_kernel_sources(eacp-cpu-compute LaneKernels.cpp)

set_default_target_setting(eacp-cpu-compute)

# An interpreter is pointless at -O0, and an audio thread cannot run one there,
# so it is optimised in every configuration with IEEE semantics intact.
eacp_force_optimization(eacp-cpu-compute)

# errno is never read, and without it sqrt and friends inline. cl has no
# equivalent flag and never sets errno from an inlined intrinsic anyway.
if (MSVC)
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(eacp-cpu-compute PRIVATE /clang:-fno-math-errno)
    endif ()
else ()
    target_compile_options(eacp-cpu-compute PRIVATE -fno-math-errno)
endif ()

eacp_enable_unity_build(eacp-cpu-compute)
add_ide_sources(eacp-cpu-compute)
