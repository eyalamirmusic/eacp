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
