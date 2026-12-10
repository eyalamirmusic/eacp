# The example gallery (Gallery.cmake): eacp-gallery, the code behind its main()
# and the helpers more than one demo used to carry a copy of, linked by the
# gallery and every demo built as an app of its own (Android, iOS), never by
# Lib or Tests; and the Gallery
# executable itself, with its launcher window, which every module's demos are
# linked into.
add_library(eacp-gallery STATIC)

target_sources(eacp-gallery PRIVATE
        Demo.cpp
        Demo.h
        FpsMeter.h
        HeadlessCheck.cpp
        HeadlessCheck.h
        ParentConsole.h
        WindowSystem.h)

if (WIN32)
    target_sources(eacp-gallery PRIVATE ParentConsole-Windows.cpp)
else ()
    target_sources(eacp-gallery PRIVATE ParentConsole-Default.cpp)
endif ()

if (LINUX AND TARGET eacp-graphics)
    target_sources(eacp-gallery PRIVATE WindowSystem-Linux.cpp)
    target_link_libraries(eacp-gallery PRIVATE eacp-graphics)
else ()
    target_sources(eacp-gallery PRIVATE WindowSystem-Default.cpp)
endif ()

target_include_directories(eacp-gallery PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_link_libraries(eacp-gallery PUBLIC eacp-core)

if (EACP_HAS_CONTEXT)
    target_sources(eacp-gallery PRIVATE PanelLabels.cpp PanelLabels.h)
    target_link_libraries(eacp-gallery PUBLIC eacp-graphics)
endif ()

# The video demos' helpers, where Lib builds the video modules (EACP_HAS_CAPTURE
# but not iOS or Android).
if (TARGET eacp-video-view)
    target_sources(eacp-gallery PRIVATE ScrubBar.cpp ScrubBar.h)
    target_link_libraries(eacp-gallery PUBLIC eacp-video-view)
endif ()

if (TARGET eacp-video AND TARGET eacp-ui)
    target_sources(eacp-gallery PRIVATE
            Recording.cpp
            Recording.h
            SlidingBox.cpp
            SlidingBox.h)
    target_link_libraries(eacp-gallery PUBLIC eacp-video eacp-ui)
endif ()

set_default_target_setting(eacp-gallery)
eacp_enable_unity_build(eacp-gallery)

eacp_add_gallery_executables(
        Launcher/ConsoleView.cpp
        Launcher/ConsoleView.h
        Launcher/DemoProcess.cpp
        Launcher/DemoProcess.h
        Launcher/Launcher.cpp
        Launcher/Launcher.h
        Launcher/LauncherModel.cpp
        Launcher/LauncherModel.h
        Launcher/LauncherView.cpp
        Launcher/LauncherView.h
        Launcher/LauncherWindows.cpp
        Launcher/LauncherWindows.h
        Launcher/SelfTest.cpp
        Launcher/SelfTest.h)
