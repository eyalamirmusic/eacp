# What the example galleries share (Gallery.cmake): the launcher behind every
# gallery's main(), and the helpers more than one demo used to carry a copy of.
# Linked by gallery and demo targets only, never by Lib or Tests.
add_library(eacp-gallery STATIC)

target_sources(eacp-gallery PRIVATE
        Demo.cpp
        Demo.h
        HeadlessCheck.cpp
        HeadlessCheck.h)

target_include_directories(eacp-gallery PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(eacp-gallery PUBLIC eacp-core)

if (EACP_HAS_CONTEXT)
    target_sources(eacp-gallery PRIVATE PanelLabels.cpp PanelLabels.h)
    target_link_libraries(eacp-gallery PUBLIC eacp-graphics)
endif ()

set_default_target_setting(eacp-gallery)
eacp_enable_unity_build(eacp-gallery)
