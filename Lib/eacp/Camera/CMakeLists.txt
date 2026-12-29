add_library(eacp-camera STATIC)

target_link_libraries(eacp-camera PUBLIC eacp-core eacp-graphics)
target_link_libraries(eacp-camera PRIVATE ESIMD)

target_sources(eacp-camera PRIVATE
        Camera.cpp)

if (APPLE)
    # Camera-Apple.mm is the shared AVFoundation capture pipeline; the matching
    # platform file supplies only the bits that differ (device discovery).
    target_sources(eacp-camera PRIVATE
            Camera-Apple.mm)

    if (IOS)
        target_sources(eacp-camera PRIVATE Camera-iOS.mm)
    else ()
        target_sources(eacp-camera PRIVATE Camera-macOS.mm)
    endif ()

    target_link_libraries(eacp-camera PRIVATE
            "-framework AVFoundation"
            "-framework CoreMedia"
            "-framework CoreVideo"
            "-framework Foundation")
elseif (WIN32)
    target_sources(eacp-camera PRIVATE
            Camera-Windows.cpp)
    target_link_libraries(eacp-camera PRIVATE windowsapp)
elseif (ANDROID)
    target_sources(eacp-camera PRIVATE
            Camera-Android.cpp)
    target_link_libraries(eacp-camera PRIVATE camera2ndk mediandk android log)
elseif (LINUX)
    # V4L2: the kernel's headers and ioctls alone, and stb for MJPEG.
    target_sources(eacp-camera PRIVATE
            Camera-Linux.cpp
            MotionJpeg-Linux.cpp
            V4l2Device-Linux.cpp
            V4l2Frames-Linux.cpp)
    target_link_libraries(eacp-camera PRIVATE eacp-stb)
    set_source_files_properties(MotionJpeg-Linux.cpp
            PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
endif ()

set_default_target_setting(eacp-camera)
eacp_enable_unity_build(eacp-camera)
add_ide_sources(eacp-camera)
