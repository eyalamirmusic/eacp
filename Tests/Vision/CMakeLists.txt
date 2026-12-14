# Hand pose (HandPoseTests): the joint order against MediaPipe's landmark
# indices and names, the bone list, the coordinate conversions, and the
# detector's frame dropping and main-thread delivery. On Apple the detections
# run through Vision on generated images with no hand in them, so no test
# image ships; everywhere else they check the unsupported fallback.
nano_add_executable(VisionTests
        NO_MAIN
        SOURCES
            HandPoseTests.cpp
            TestMain.cpp
        TARGETS eacp-vision)

# A camera frame over a real CVPixelBuffer, the path the camera feeds.
if (APPLE AND TARGET eacp-camera)
    target_sources(VisionTests PRIVATE HandPoseCameraTests-Apple.mm)
    target_link_libraries(VisionTests PRIVATE "-framework CoreVideo")
endif ()
