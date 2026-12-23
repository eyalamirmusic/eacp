# Records what CoreGraphics and CoreText draw, for the canvas tests to match.
if (APPLE AND NOT IOS)
    add_executable(CanvasOracle Oracle/Oracle-macOS.cpp)
    target_link_libraries(CanvasOracle PRIVATE "-framework ApplicationServices")
endif ()
