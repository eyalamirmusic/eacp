add_library(eacp-test-support INTERFACE)
target_link_libraries(eacp-test-support INTERFACE eacp-core)

if (EACP_HAS_DRAW)
    target_link_libraries(eacp-test-support INTERFACE eacp-graphics)
endif ()

if (EACP_HAS_GPU)
    target_link_libraries(eacp-test-support INTERFACE eacp-gpu)
endif ()
