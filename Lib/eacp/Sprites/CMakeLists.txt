add_library(eacp-sprites STATIC)

target_link_libraries(eacp-sprites PUBLIC eacp-gpu)

target_sources(eacp-sprites PRIVATE
        Fit.cpp
        SpriteRenderer.cpp
        SpriteShaders.cpp)

set_default_target_setting(eacp-sprites)
eacp_enable_unity_build(eacp-sprites)
add_ide_sources(eacp-sprites)
