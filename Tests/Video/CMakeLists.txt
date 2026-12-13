nano_add_executable(VideoTests
        NO_MAIN
        SOURCES
            AudioTests.cpp
            FrameStreamTests.cpp
            Mp4DemuxerTests.cpp
            PlacementTests.cpp
            PlayerTests.cpp
            RecorderTests.cpp
            RoundTripTests.cpp
            TestMain.cpp
        TARGETS eacp-video-view eacp-ui)
