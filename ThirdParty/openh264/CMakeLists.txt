# OpenH264's public headers alone. Nothing builds or links the library:
# Lib/eacp/Video/Encode/OpenH264-Linux.cpp opens it by name at run time and
# checks its version against these.
add_library(eacp-openh264 INTERFACE)
target_include_directories(eacp-openh264 SYSTEM INTERFACE
        ${CMAKE_CURRENT_LIST_DIR}/include)
