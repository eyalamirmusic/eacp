# Share's argument checks, photo kinds and async contract, headless: nothing is
# shown and the photo library is never asked (ShareTests.cpp).
nano_add_executable(ShareTests
        NO_MAIN
        SOURCES
            ShareTests.cpp
            TestMain.cpp
        TARGETS eacp-share)
