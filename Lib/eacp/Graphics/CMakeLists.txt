add_library(eacp-graphics STATIC)

target_sources(eacp-graphics PRIVATE
        Graphics/Keyboard.cpp
        Helpers/DisplayLink.cpp
        Helpers/FramePacer.cpp
        Image/AreaDownscaler.cpp
        Image/Image.cpp
        Image/ImageOps.cpp
        Image/ImageOrientation.cpp
        Input/GameInput.cpp
        Input/GameInputQueue.cpp
        Input/HidKeyCodes.cpp
        Layers/Layer.cpp
        Menu/Menu.cpp
        Menu/MenuCommands.cpp
        View/FileDropNames.cpp
        View/Magnify.cpp
        View/MouseCursor.cpp
        Primitives/FontOptions.cpp
        Primitives/Primitives.cpp
        View/View.cpp
        Window/SizeConstraint.cpp
        Window/SystemChrome.cpp
        Window/Window.cpp)

if (EACP_HAS_CONTEXT)
    target_sources(eacp-graphics PRIVATE
            Layers/LayerViews.cpp
            Layers/ShapeLayer.cpp
            Layers/TextLayer.cpp
            Widgets/TextInput.cpp)
endif ()

target_link_libraries(eacp-graphics PUBLIC eacp-core ESIMD)

include(FindStb)
target_sources(eacp-graphics PRIVATE Image/ImageStb.cpp)
target_link_libraries(eacp-graphics PRIVATE eacp-stb)
set_source_files_properties(Image/ImageStb.cpp
        PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)

if (NOT WIN32)
    target_sources(eacp-graphics PRIVATE Graphics/SharedDevices-Default.cpp)
endif ()

if (NOT IOS)
    target_sources(eacp-graphics PRIVATE
            Helpers/SystemTextSize-Default.cpp
            View/EditMenu-Default.cpp
            Window/SystemChrome-Default.cpp)
endif ()

if (NOT APPLE AND NOT WIN32)
    target_sources(eacp-graphics PRIVATE
            Helpers/SystemAppearanceObserver-Default.cpp)
endif ()

target_compile_definitions(eacp-graphics PUBLIC
        EACP_HAS_CONTEXT=$<BOOL:${EACP_HAS_CONTEXT}>)

if (APPLE)
    target_sources(eacp-graphics PRIVATE
            Graphics/GraphicsContextImpl.mm
            Helpers/SystemAppearance-Apple.mm
            Image/Image-Apple.mm
            Input/GameInput-Apple.mm
            Layers/Layer.mm
            Layers/ShapeLayer.mm
            Layers/TextLayer.mm
            Primitives/Font.mm
            Primitives/GraphicUtils.mm
            Primitives/Path.mm
            Primitives/TextMetrics.mm)
    target_link_libraries(eacp-graphics PRIVATE
            "-framework Accelerate"
            "-framework Foundation"
            "-framework QuartzCore"
            "-framework CoreGraphics"
            "-framework CoreText"
            "-framework CoreVideo"
            "-framework GameController"
            "-framework ImageIO")

    if (IOS)
        target_sources(eacp-graphics PRIVATE
                Graphics/Keyboard-iOS.mm
                Helpers/DisplayLink-iOS.mm
                Helpers/SystemTextSize-iOS.mm
                HotKey/GlobalHotKey-iOS.mm
                Image/ClipboardImage-iOS.mm
                Menu/Menu-iOS.mm
                Tray/TrayIcon-iOS.mm
                View/EditMenu-iOS.mm
                View/FileDrop-iOS.mm
                View/View-iOS.mm
                Window/Display-iOS.mm
                Window/EmbeddedView-iOS.mm
                Window/Window-iOS.mm)
        target_link_libraries(eacp-graphics PRIVATE
                "-framework UIKit"
                "-framework UniformTypeIdentifiers"
                )
    else ()
        target_sources(eacp-graphics PRIVATE
                Graphics/Keyboard-macOS.mm
                Helpers/DisplayLink-macOS.mm
                Helpers/ImageConversion-macOS.mm
                HotKey/GlobalHotKey-macOS.mm
                Image/ClipboardImage-macOS.mm
                Menu/AppKitMenu.mm
                Menu/Menu-macOS.mm
                Tray/TrayIcon-macOS.mm
                View/FileDragOut-macOS.mm
                View/View-macOS.mm
                Window/Display-macOS.mm
                Window/EmbeddedView-macOS.mm
                Window/KeyForwarding.cpp
                Window/KeyForwarding-macOS.mm
                Window/KeyGrab-macOS.mm
                Window/NativeChildSurface.cpp
                Window/NativeChildSurface-macOS.mm
                Window/Window-macOS.mm)
        target_link_libraries(eacp-graphics PRIVATE
                "-framework Cocoa"
                "-framework Carbon")
    endif ()
elseif (WIN32)
    target_sources(eacp-graphics PRIVATE
            Graphics/D2DFactory-Windows.cpp
            Graphics/Keyboard-Windows.cpp
            Helpers/DarkMode-Windows.cpp
            Helpers/DisplayLink-Windows.cpp
            Helpers/ImageConversion-Windows.cpp
            HotKey/GlobalHotKey-Windows.cpp
            Image/ClipboardImage-Windows.cpp
            Image/Image-Windows.cpp
            Input/GameInput-Windows.cpp
            Layers/Layer-Windows.cpp
            Layers/NativeLayer-Windows.cpp
            Layers/ShapeLayer-Windows.cpp
            Layers/TextLayer-Windows.cpp
            Menu/Menu-Windows.cpp
            Primitives/Font-Windows.cpp
            Primitives/FontRegistry-Windows.cpp
            Primitives/Path-Windows.cpp
            Primitives/TextMetrics-Windows.cpp
            Tray/TrayIcon-Windows.cpp
            View/FileDragOut-Windows.cpp
            View/View-Windows.cpp
            Window/CompositionHostWindow-Windows.cpp
            Window/Display-Windows.cpp
            Window/EmbeddedView-Windows.cpp
            Window/KeyForwarding.cpp
            Window/KeyForwarding-Windows.cpp
            Window/KeyGrab-Windows.cpp
            Window/NativeChildSurface.cpp
            Window/NativeChildSurface-Windows.cpp
            Window/Window-Windows.cpp
            Window/WindowGeometry-Windows.cpp)

    target_link_libraries(eacp-graphics PUBLIC eacp-core PRIVATE
            d2d1
            dwrite
            d3d11
            dxgi
            dcomp
            user32
            gdi32
            ole32
            shell32
            windowscodecs)
elseif (EMSCRIPTEN)
    target_sources(eacp-graphics PRIVATE
            Graphics/Keyboard-Web.cpp
            Helpers/AnimationFrame-Web.cpp
            Helpers/DisplayLink-Web.cpp
            Helpers/SystemAppearance-Web.cpp
            HotKey/GlobalHotKey-Linux.cpp
            Image/ClipboardImage-Default.cpp
            Image/Image-Linux.cpp
            Input/GameInput-Web.cpp
            Input/WebGamepad-Web.cpp
            Layers/Layer-Linux.cpp
            Menu/Menu-Linux.cpp
            Primitives/Path-Linux.cpp
            Tray/TrayIcon-Default.cpp
            View/View-Linux.cpp
            View/WebViewSurface-Web.cpp
            Window/Display-Web.cpp
            Window/HeadlessWindow-Linux.cpp
            Window/LinuxWindowNative-Linux.cpp
            Window/LinuxWindowSurface-Linux.cpp
            Window/PointerTrackers.cpp
            Window/Window-Web.cpp)

    set(eacp_graphics_web_library "${CMAKE_CURRENT_SOURCE_DIR}/Window/Window-Web.js")
    target_link_options(eacp-graphics INTERFACE
            "SHELL:--js-library \"${eacp_graphics_web_library}\"")
    set_property(TARGET eacp-graphics APPEND PROPERTY
            INTERFACE_LINK_DEPENDS "${eacp_graphics_web_library}")
elseif (ANDROID)
    target_sources(eacp-graphics PRIVATE
            Graphics/Keyboard-Android.cpp
            Helpers/DisplayLink-Android.cpp
            Helpers/SystemAppearance-Android.cpp
            HotKey/GlobalHotKey-Linux.cpp
            Image/ClipboardImage-Default.cpp
            Image/Image-Android.cpp
            Input/GameInput-Default.cpp
            Layers/Layer-Linux.cpp
            Menu/Menu-Android.cpp
            Primitives/Path-Linux.cpp
            Tray/TrayIcon-Default.cpp
            View/AndroidViewSurface-Android.cpp
            View/View-Linux.cpp
            Window/AndroidEnvironment-Android.cpp
            Window/AndroidMain-Android.c
            Window/Display-Android.cpp
            Window/LinuxWindowSurface-Linux.cpp
            Window/PointerTrackers.cpp
            Window/Window-Android.cpp)

    set(eacp_android_glue_dir
            "${ANDROID_NDK}/sources/android/native_app_glue")
    target_sources(eacp-graphics PRIVATE
            "${eacp_android_glue_dir}/android_native_app_glue.c")
    set_source_files_properties(
            "${eacp_android_glue_dir}/android_native_app_glue.c"
            PROPERTIES COMPILE_OPTIONS "-w")
    target_include_directories(eacp-graphics SYSTEM PUBLIC "${eacp_android_glue_dir}")

    target_link_libraries(eacp-graphics PUBLIC android log PRIVATE jnigraphics)
    target_link_options(eacp-graphics INTERFACE "-u" "ANativeActivity_onCreate")
elseif (UNIX)
    target_sources(eacp-graphics PRIVATE
            DBus/DBusLibrary-Linux.cpp
            DBus/DBusMessage-Linux.cpp
            DBus/DBusObject-Linux.cpp
            DBus/SessionBus-Linux.cpp
            Graphics/Keyboard-Linux.cpp
            Helpers/DisplayLink-Linux.cpp
            Helpers/SystemAppearance-Linux.cpp
            HotKey/GlobalHotKey-Linux.cpp
            Image/ClipboardImage-Default.cpp
            Image/Image-Linux.cpp
            Input/EvdevGamepad-Linux.cpp
            Input/GameInput-Linux.cpp
            Layers/Layer-Linux.cpp
            Menu/Menu-Linux.cpp
            Primitives/Path-Linux.cpp
            Tray/StatusNotifierItem-Linux.cpp
            Tray/TrayIcon-Linux.cpp
            Tray/TrayMenu-Linux.cpp
            View/View-Linux.cpp
            View/WaylandViewSurface-Linux.cpp
            View/X11ViewSurface-Linux.cpp
            Window/Display-Linux.cpp
            Window/EmbeddedView-Linux.cpp
            Window/HeadlessWindow-Linux.cpp
            Window/LinuxInput-Linux.cpp
            Window/LinuxWindowNative-Linux.cpp
            Window/LinuxWindowSurface-Linux.cpp
            Window/LinuxWindowSystem-Linux.cpp
            Window/NativeChildSurface.cpp
            Window/NativeChildSurface-Linux.cpp
            Window/PointerTrackers.cpp
            Window/WaylandClipboard-Linux.cpp
            Window/WaylandDisplay-Linux.cpp
            Window/WaylandInput-Linux.cpp
            Window/WaylandWindow-Linux.cpp
            Window/Window-Linux.cpp
            Window/X11Clipboard-Linux.cpp
            Window/X11Connection-Linux.cpp
            Window/X11Input-Linux.cpp
            Window/X11Window-Linux.cpp)

    include(FindWayland)
    include(FindX11Backend)
    target_link_libraries(eacp-graphics PRIVATE eacp-wayland eacp-x11)
endif ()

set_default_target_setting(eacp-graphics)
eacp_enable_unity_build(eacp-graphics)
add_ide_sources(eacp-graphics)

if (EACP_HAS_CONTEXT)
    add_subdirectory(IconTool)
endif ()
