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
        HeadlessCheck.cpp
        HeadlessCheck.h
        ParentConsole.h
        Recordings.cpp
        Recordings.h
        WebPage.h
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

set_default_target_setting(eacp-gallery)
eacp_enable_unity_build(eacp-gallery)

# What the component-tier demos share: a stats footer, the page around it, a
# labelled knob or fader, and a headless snapshot of a host.
if (EACP_HAS_TEXT)
    target_sources(eacp-gallery PRIVATE
            DemoPage.h
            HostSnapshot.cpp
            HostSnapshot.h
            HostStatsBar.cpp
            HostStatsBar.h
            LabelledControl.h)
    target_link_libraries(eacp-gallery PUBLIC eacp-ui)
endif ()

set(launcher_sources
        Launcher/Launcher.h
        Launcher/LauncherHost.cpp
        Launcher/LauncherHost.h
        Launcher/LauncherModel.cpp
        Launcher/LauncherModel.h
        Launcher/LauncherView.cpp
        Launcher/LauncherView.h
        Launcher/SiteApps.cpp
        Launcher/SiteApps.h)

if (EMSCRIPTEN)
    list(APPEND launcher_sources Launcher/Launcher-Web.cpp)
else ()
    list(APPEND launcher_sources
            Launcher/ConsoleView.cpp
            Launcher/ConsoleView.h
            Launcher/DemoProcess.cpp
            Launcher/DemoProcess.h
            Launcher/Launcher-Default.cpp
            Launcher/LauncherWindows.cpp
            Launcher/LauncherWindows.h
            Launcher/SelfTest.cpp
            Launcher/SelfTest.h)
endif ()

eacp_add_gallery_executables(${launcher_sources})
