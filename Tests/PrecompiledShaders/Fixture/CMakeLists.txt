# A project that fetches eacp: PrecompiledShaders.cmake is included in eacp's
# directory, and the precompiled-shader functions are called from the
# project's own, where none of that directory's normal variables reach.
cmake_minimum_required(VERSION 3.31)

project(EacpPrecompiledShadersFixture LANGUAGES CXX)

set(CPM_SOURCE_CACHE "${CMAKE_BINARY_DIR}/cpm-cache")

add_subdirectory(Eacp)

eacp_locate_precompile_dxc(Fixture dxc_directory)

if (NOT dxc_directory STREQUAL FIXTURE_EXPECTED_DXC_DIRECTORY)
    message(FATAL_ERROR "eacp_locate_precompile_dxc found '${dxc_directory}', "
            "expected '${FIXTURE_EXPECTED_DXC_DIRECTORY}'")
endif ()
