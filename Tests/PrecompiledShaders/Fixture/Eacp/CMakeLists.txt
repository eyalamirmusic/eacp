list(APPEND CMAKE_MODULE_PATH "${EACP_CMAKE_DIR}")
include(PrecompiledShaders)

eacp_dxc_architecture(architecture)
set(release_bin
        "${CPM_SOURCE_CACHE}/eacp-dxc/${EACP_DXC_RELEASE_TAG}/bin/${architecture}")
file(MAKE_DIRECTORY "${release_bin}")
file(TOUCH "${release_bin}/dxcompiler.dll")

set(FIXTURE_EXPECTED_DXC_DIRECTORY "${release_bin}" PARENT_SCOPE)
