# A static library and the executable linking it, each with a set of its own,
# as a library of shaders and the game using it are: both sets must load.
if (TARGET eacp-gpu)
    set(several_sets "${CMAKE_CURRENT_SOURCE_DIR}/SeveralSets")

    add_library(precompiled-shaders-test-library STATIC
            "${several_sets}/LibraryKernel.cpp")
    target_link_libraries(precompiled-shaders-test-library PUBLIC eacp-gpu)
    set_default_target_setting(precompiled-shaders-test-library)
    eacp_enable_unity_build(precompiled-shaders-test-library)

    eacp_add_precompiled_shaders(precompiled-shaders-test-library
            SOURCES "${several_sets}/LibraryShaderSet.cpp")

    # Only where the build precompiles at all; the call made the library's
    # tool if so.
    if (TARGET precompiled-shaders-test-library-shaders)
        nano_add_executable(PrecompiledShaderSetsTests
                SOURCES "${several_sets}/SeveralShaderSetsTests.cpp"
                TARGETS precompiled-shaders-test-library)

        eacp_add_precompiled_shaders(PrecompiledShaderSetsTests
                SOURCES "${several_sets}/ExecutableShaderSet.cpp")
    endif ()
endif ()

set(consumer_scope_tools "")

foreach (tool CMAKE_MAKE_PROGRAM CMAKE_RC_COMPILER CMAKE_MT)
    if (${tool})
        list(APPEND consumer_scope_tools "-D${tool}=${${tool}}")
    endif ()
endforeach ()

add_test(NAME PrecompiledShaders/ConsumerScope
        COMMAND "${CMAKE_COMMAND}" --fresh
        -S "${CMAKE_CURRENT_SOURCE_DIR}/Fixture"
        -B "${CMAKE_CURRENT_BINARY_DIR}/ConsumerScope"
        -G "${CMAKE_GENERATOR}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        ${consumer_scope_tools}
        "-DEACP_CMAKE_DIR=${PROJECT_SOURCE_DIR}/CMake")

# The nested configure checks the compiler by linking, which with cl needs the
# environment vcvars gave the outer configure (INCLUDE, LIB, the SDK's rc and mt
# on PATH); ctest may be started without it, so the configure's is replayed.
if (WIN32)
    set(consumer_scope_environment "")

    foreach (name INCLUDE LIB LIBPATH EXTERNAL_INCLUDE PATH)
        if (DEFINED ENV{${name}})
            string(REPLACE ";" "\\;" value "$ENV{${name}}")
            list(APPEND consumer_scope_environment "${name}=set:${value}")
        endif ()
    endforeach ()

    set_tests_properties(PrecompiledShaders/ConsumerScope PROPERTIES
            ENVIRONMENT_MODIFICATION "${consumer_scope_environment}")
endif ()
