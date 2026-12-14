# Speech to text (Speech.h). Its own library so only an app that recognizes
# speech links the Speech framework, and so only that app's Info.plist needs
# NSSpeechRecognitionUsageDescription and NSMicrophoneUsageDescription.
add_library(eacp-speech STATIC)

target_link_libraries(eacp-speech PUBLIC eacp-core)

target_sources(eacp-speech PRIVATE
        Speech.cpp)

if (APPLE)
    target_sources(eacp-speech PRIVATE
            Speech-Apple.mm)

    if (IOS)
        target_sources(eacp-speech PRIVATE Speech-iOS.mm)
    else ()
        target_sources(eacp-speech PRIVATE Speech-macOS.mm)
    endif ()

    target_link_libraries(eacp-speech PRIVATE
            "-framework AVFoundation"
            "-framework Foundation"
            "-framework Speech")
else ()
    target_sources(eacp-speech PRIVATE
            Speech-Default.cpp)
endif ()

set_default_target_setting(eacp-speech)
eacp_enable_unity_build(eacp-speech)
add_ide_sources(eacp-speech)
