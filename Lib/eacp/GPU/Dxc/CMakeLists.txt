add_library(eacp-gpu-dxc STATIC)

target_sources(eacp-gpu-dxc PRIVATE DxcResource.cpp)
target_link_libraries(eacp-gpu-dxc PUBLIC eacp-gpu eacp-network)

# The release CMake/PrecompiledShaders.cmake precompiles DXIL with.
target_compile_definitions(eacp-gpu-dxc PRIVATE
        EACP_DXC_RELEASE_TAG="${EACP_DXC_RELEASE_TAG}"
        EACP_DXC_RELEASE_URL="${EACP_DXC_RELEASE_URL}")

set_default_target_setting(eacp-gpu-dxc)
eacp_enable_unity_build(eacp-gpu-dxc)
add_ide_sources(eacp-gpu-dxc)
