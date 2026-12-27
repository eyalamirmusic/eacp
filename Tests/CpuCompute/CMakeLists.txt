add_subdirectory(Native)
add_subdirectory(Precompiled)

# The CPU executor's own suite: device-free, so it runs on every lane, a Linux
# box with no driver included.
nano_add_executable(CpuComputeTests
        SOURCES AtomicOpsTests.cpp BatchTests.cpp ControlFlowTests.cpp
                CountingHeap.cpp DispatchGroupsTests.cpp
                ExecutorTests.cpp Float16Tests.cpp FunctionTests.cpp GroupTests.cpp
                HelperTests.cpp
                KernelBuiltInTests.cpp KernelTests.cpp LaneKernelTests.cpp
                NativeKernelEmitterTests.cpp NativeKernelRegistryTests.cpp
                NativeKernelShardsTests.cpp NativeKernelTests.cpp OverrideTests.cpp
                SimdMathTests.cpp SimdMatrixTests.cpp StructTests.cpp TypesTests.cpp
                WgslBuiltinTests.cpp
        TARGETS eacp-cpu-compute CpuComputeNativeKernels ESIMD)

if (TARGET CpuComputeGenerateKernels)
    target_sources(CpuComputeTests PRIVATE GeneratedKernelTests.cpp)
endif ()

# The replaced operator new stays out of every unity batch, where GCC would inline
# it into the other cases' allocations and warn about the malloc it sees.
set_source_files_properties(CountingHeap.cpp PROPERTIES
        SKIP_UNITY_BUILD_INCLUSION ON)

# The executor never contracts a multiply-add, so the inline C++ references the
# cases compare against must not either, or an exact comparison fails on a
# fused rounding. Clang contracts by default even at -O0; cl never does
# (/fp:precise), and clang-cl only hears the flag through /clang:.
if (MSVC)
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(CpuComputeTests PRIVATE /clang:-ffp-contract=off)
    endif ()
else ()
    target_compile_options(CpuComputeTests PRIVATE -ffp-contract=off)
endif ()

# The interpreter against hand-written loops. The stream kernels need nothing
# but the executor; BinKernel is eacp-gpuwidgets', so that half is built only
# where the widgets are.
add_executable(CpuComputeBench CpuComputeBench.cpp)
target_link_libraries(CpuComputeBench PRIVATE
        eacp-cpu-compute CpuComputeNativeKernels)

if (TARGET eacp-gpuwidgets)
    target_link_libraries(CpuComputeBench PRIVATE eacp-gpuwidgets)
    target_compile_definitions(CpuComputeBench PRIVATE EACP_BENCH_PATHS=1)
endif ()

# Optimised as SimdBench is, and only outside Debug for the same reason: the
# directory-scoped /RTC1 strip would otherwise reach CpuComputeTests. The loops
# it times the executor against take the executor's own flags - no contraction
# (which eacp_force_optimization adds outside Debug, and which is repeated here
# so a Debug build still compares exactly) and no errno.
if (NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    eacp_force_optimization(CpuComputeBench)
endif ()

if (MSVC)
    if (CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(CpuComputeBench PRIVATE
                /clang:-ffp-contract=off /clang:-fno-math-errno)
    endif ()
else ()
    target_compile_options(CpuComputeBench PRIVATE
            -ffp-contract=off -fno-math-errno)
endif ()

eacp_skip_pch(CpuComputeBench)

# Without CpuComputeNativeKernels' objects, whose registrations it measures the
# absence of.
add_executable(ExecutorConstructionBench ExecutorConstructionBench.cpp)
target_include_directories(ExecutorConstructionBench PRIVATE Native)
target_link_libraries(ExecutorConstructionBench PRIVATE eacp-cpu-compute)
set_default_target_setting(ExecutorConstructionBench)

if (TARGET eacp-gpuwidgets)
    target_link_libraries(ExecutorConstructionBench PRIVATE eacp-gpuwidgets)
    target_compile_definitions(ExecutorConstructionBench PRIVATE EACP_BENCH_PATHS=1)
endif ()
