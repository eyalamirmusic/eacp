add_test(NAME PrecompiledShaders/ConsumerScope
        COMMAND "${CMAKE_COMMAND}" --fresh
        -S "${CMAKE_CURRENT_SOURCE_DIR}/Fixture"
        -B "${CMAKE_CURRENT_BINARY_DIR}/ConsumerScope"
        -G "${CMAKE_GENERATOR}"
        "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "-DEACP_CMAKE_DIR=${PROJECT_SOURCE_DIR}/CMake")
