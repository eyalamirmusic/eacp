# An executable and a static library it links, each with a set of its own built
# with CPU_KERNELS. Neither links eacp-gpu.
add_library(precompiled-kernels-test-library STATIC LibraryKernel.cpp)
target_link_libraries(precompiled-kernels-test-library PUBLIC eacp-cpu-compute)
set_default_target_setting(precompiled-kernels-test-library)
eacp_add_precompiled_shaders(precompiled-kernels-test-library
        SOURCES LibraryKernelSet.cpp CPU_KERNELS)

# Only where the build generates kernels at all; the call made the library's
# objects if so.
if (TARGET precompiled-kernels-test-library-cpu-kernels)
    nano_add_executable(PrecompiledKernelTests
            SOURCES PrecompiledKernelTests.cpp
            TARGETS eacp-cpu-compute precompiled-kernels-test-library)
    eacp_add_precompiled_shaders(PrecompiledKernelTests
            SOURCES ExecutableKernelSet.cpp CPU_KERNELS)
endif ()
