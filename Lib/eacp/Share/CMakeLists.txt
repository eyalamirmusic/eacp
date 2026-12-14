# The share sheet and saving to the photo library (Share.h). Its own library so
# only an app that shares links the Photos framework, and so only that app's
# Info.plist needs NSPhotoLibraryAddUsageDescription.
add_library(eacp-share STATIC)

target_link_libraries(eacp-share PUBLIC eacp-core eacp-graphics)

target_sources(eacp-share PRIVATE
        Share.cpp)

if (APPLE)
    target_sources(eacp-share PRIVATE
            SaveToPhotos-Apple.mm
            Share-Apple.mm)

    if (IOS)
        target_sources(eacp-share PRIVATE Share-iOS.mm)
        target_link_libraries(eacp-share PRIVATE "-framework UIKit")
    else ()
        target_sources(eacp-share PRIVATE Share-macOS.mm)
        target_link_libraries(eacp-share PRIVATE "-framework AppKit")
    endif ()

    target_link_libraries(eacp-share PRIVATE
            "-framework Foundation"
            "-framework Photos")
else ()
    target_sources(eacp-share PRIVATE
            Share-Default.cpp)
endif ()

set_default_target_setting(eacp-share)
eacp_enable_unity_build(eacp-share)
add_ide_sources(eacp-share)
