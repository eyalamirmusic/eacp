nano_add_executable(CameraTests
        NO_MAIN
        SOURCES
            ComputeImageAreaTests.cpp
            FrameToImageTests.cpp
            TestMain.cpp
        TARGETS eacp-camera-view)

# The V4L2 backend against a fake driver and synthetic frames: no camera is
# opened but by the one test that EACP_TEST_CAMERA=1 turns on.
if (LINUX AND NOT ANDROID)
    target_sources(CameraTests PRIVATE
            CaptureTests-Linux.cpp
            MotionJpegTests-Linux.cpp
            V4l2DeviceTests-Linux.cpp
            V4l2FramesTests-Linux.cpp)
endif ()
