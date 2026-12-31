set(video_apple_test_sources)
set(posix_sources)
set(linux_sources)

if (APPLE)
    list(APPEND video_apple_test_sources
            AlphaMovieTests-Apple.mm
            AsyncCaptureTests-Apple.mm)
endif ()

if (UNIX)
    set(posix_sources Mp4MuxerTests-Posix.cpp)
endif ()

if (LINUX)
    set(linux_sources
            AacEncoderTests-Linux.cpp
            DecoderTests-Linux.cpp
            EncoderTests-Linux.cpp
            H264EncoderTests-Linux.cpp
            I420FrameTests-Linux.cpp
            OpenH264Problem-Linux.cpp
            UnsupportedVideoTests-Linux.cpp)

    add_library(OpenH264StubFixture MODULE OpenH264Stub-Linux.cpp)
    target_link_libraries(OpenH264StubFixture PRIVATE eacp-openh264)
    set_target_properties(OpenH264StubFixture PROPERTIES
            CXX_VISIBILITY_PRESET default)
endif ()

nano_add_executable(VideoTests
        NO_MAIN
        SOURCES
            ${video_apple_test_sources}
            ${posix_sources}
            ${linux_sources}
            AudioTests.cpp
            AvcStreamTests.cpp
            EncoderPixelTests.cpp
            FrameImageTests.cpp
            FrameStreamTests.cpp
            MovieInterleaverTests.cpp
            Mp4DemuxerTests.cpp
            Mp4MuxerTests.cpp
            PlacementTests.cpp
            PlayerTests.cpp
            PresentationQueueTests.cpp
            RecorderTests.cpp
            RoundTripTests.cpp
            TestMain.cpp
        TARGETS eacp-video-view eacp-ui)

if (LINUX)
    add_dependencies(VideoTests OpenH264StubFixture)
    target_compile_definitions(VideoTests PRIVATE
            EACP_OPENH264_STUB_PATH="$<TARGET_FILE:OpenH264StubFixture>")
endif ()

# An app the simulator installs and launches: xcrun simctl launch
# --console-pty com.eacp.videotests prints the run and ends with its exit code.
if (IOS)
    eacp_bundle_plist_template(plist)
    set_target_properties(VideoTests PROPERTIES
            MACOSX_BUNDLE_INFO_PLIST "${plist}"
            MACOSX_BUNDLE_BUNDLE_NAME VideoTests
            MACOSX_BUNDLE_GUI_IDENTIFIER com.eacp.videotests
            XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER com.eacp.videotests)
endif ()
