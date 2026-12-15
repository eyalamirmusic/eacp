# What a test executable checks with, eacp's own and a consumer's: a one-shot
# Gate and a LogCapture everywhere, tolerant pixel predicates and image
# compares where there is drawing (Pixels.h), and off-screen GPU frames, texture
# and buffer read-back where there is a GPU (GPUReadback.h, GPUBuffers.h).
# Header-only, in namespace eacp::Testing, and free of any test framework,
# so linking it brings in no NanoTest. Nothing is built unless a target links it.
add_library(eacp-test-support INTERFACE)
target_link_libraries(eacp-test-support INTERFACE eacp-core)

if (EACP_HAS_DRAW)
    target_link_libraries(eacp-test-support INTERFACE eacp-graphics)
endif ()

if (EACP_HAS_GPU)
    target_link_libraries(eacp-test-support INTERFACE eacp-gpu)
endif ()
