# Speech's helpers, the Recognizer's callback rules over a scripted session,
# and the platform's answers without usage descriptions, headless: nothing asks
# the user and no microphone opens (SpeechTests.cpp).
nano_add_executable(SpeechTests
        NO_MAIN
        SOURCES
            SpeechTests.cpp
            TestMain.cpp
        TARGETS eacp-speech)
