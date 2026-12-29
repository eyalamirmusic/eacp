set(CMAKE_FOLDER ThirdParty)

add_subdirectory(miniz)
add_subdirectory(fmt)

if (LINUX AND EACP_HAS_VIDEO)
    add_subdirectory(openh264)
endif ()
