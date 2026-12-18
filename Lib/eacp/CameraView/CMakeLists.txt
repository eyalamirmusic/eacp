add_library(eacp-camera-view STATIC)

target_link_libraries(eacp-camera-view PUBLIC eacp-camera eacp-sprites)

target_sources(eacp-camera-view PRIVATE
        CameraView.cpp)

set_default_target_setting(eacp-camera-view)
eacp_enable_unity_build(eacp-camera-view)
add_ide_sources(eacp-camera-view)
