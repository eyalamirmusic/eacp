# The speech demo, in the example gallery under Speech
# (Apps/Gallery/Gallery.cmake).

# Speech::Recognizer from the microphone into a text field: the first press asks
# for speech recognition and the microphone, with the usage descriptions below.
eacp_add_demo(SpeechDemo
        SOURCES SpeechDemo/Main.cpp
        LINKS eacp-ui eacp-speech
        DISPLAY_NAME "Speech Demo"
        BUNDLE_ID "com.eacp.speechdemo"
        PLIST NSSpeechRecognitionUsageDescription
              "Demos turn what you say into text."
              NSMicrophoneUsageDescription
              "Demos record audio from the microphone."
        DESCRIPTION "Speak into the microphone and watch the transcript fill a text field.")
