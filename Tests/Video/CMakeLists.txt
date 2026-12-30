set(video_apple_test_sources)

if (APPLE)
    list(APPEND video_apple_test_sources
            AlphaMovieTests-Apple.mm
            AsyncCaptureTests-Apple.mm)
endif ()

nano_add_executable(VideoTests
        NO_MAIN
        SOURCES
            ${video_apple_test_sources}
            AudioTests.cpp
            EncoderPixelTests.cpp
            FrameImageTests.cpp
            FrameStreamTests.cpp
            Mp4DemuxerTests.cpp
            PlacementTests.cpp
            PlayerTests.cpp
            RecorderTests.cpp
            RoundTripTests.cpp
            TestMain.cpp
        TARGETS eacp-video-view eacp-ui)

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
