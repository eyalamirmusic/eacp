# Records what CoreGraphics and CoreText draw, for the canvas tests to match.
if (APPLE AND NOT IOS)
    add_executable(CanvasOracle Oracle/Oracle-macOS.cpp)
    target_link_libraries(CanvasOracle PRIVATE "-framework ApplicationServices")
endif ()

# The recordings live outside the repository. The environment variables of the
# same names override these at run time; a case whose data is absent prints
# [SKIPPED] and CTest reports it skipped.
set(EACP_CANVAS_REFERENCE_DIR "" CACHE PATH
        "Directory holding the oracle's scenes.txt and reference.bin")
set(EACP_CANVAS_HELDOUT_DIR "" CACHE PATH
        "Directory holding held-out recordings, heldout<N>.txt and heldout<N>.bin")

nano_add_executable(CanvasTests
        SOURCES FittedTests.cpp GlyphTests.cpp HeldOutTests.cpp RasterizerTests.cpp
            ReferenceTests.cpp
        TARGETS eacp-canvas
        GROUP_BY CASE
        PROPERTIES SKIP_REGULAR_EXPRESSION "\\[SKIPPED\\]")

target_compile_definitions(CanvasTests PRIVATE
        EACP_CANVAS_REFERENCE_DIR="${EACP_CANVAS_REFERENCE_DIR}"
        EACP_CANVAS_HELDOUT_DIR="${EACP_CANVAS_HELDOUT_DIR}")

# A hash of every replayed scene's pixels, to compare machines and builds.
add_executable(CanvasReplay Replay.cpp)
target_link_libraries(CanvasReplay PRIVATE eacp-canvas NanoTest)
