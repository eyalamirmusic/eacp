add_library(eacp-vision STATIC)

# Hand pose, on Vision where Apple has it and an always-empty fallback
# elsewhere, so every platform that draws links the same API. A CameraFrame is
# read through its inline accessors only, so eacp-camera is linked where it
# exists, for callers, and not needed where it does not.
target_link_libraries(eacp-vision PUBLIC eacp-core eacp-graphics)

if (TARGET eacp-camera)
    target_link_libraries(eacp-vision PUBLIC eacp-camera)
endif ()

target_sources(eacp-vision PRIVATE
        HandPose.cpp)

if (APPLE)
    target_sources(eacp-vision PRIVATE
            HandPose-Apple.mm)

    target_link_libraries(eacp-vision PRIVATE
            "-framework CoreGraphics"
            "-framework CoreVideo"
            "-framework Foundation"
            "-framework Vision")
else ()
    target_sources(eacp-vision PRIVATE
            HandPose-Default.cpp)
endif ()

set_default_target_setting(eacp-vision)
eacp_enable_unity_build(eacp-vision)
add_ide_sources(eacp-vision)
