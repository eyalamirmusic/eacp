add_library(eacp-core STATIC)
target_include_directories(eacp-core PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../../)

target_link_libraries(eacp-core PUBLIC ea_data_structures)

target_link_libraries(eacp-core PUBLIC ResEmbed Miro)

target_link_libraries(eacp-core PRIVATE miniz)
target_link_libraries(eacp-core PRIVATE fmt)
target_link_libraries(eacp-core PRIVATE ESIMD)

if (MSVC)
    set_source_files_properties(Utils/Format.cpp PROPERTIES
            COMPILE_OPTIONS /utf-8
            SKIP_PRECOMPILE_HEADERS ON)
endif ()

target_sources(eacp-core PRIVATE
        App/Alert.cpp
        App/App.cpp
        App/AppEvents.cpp
        App/Args.cpp
        App/FilePicker.cpp
        App/Haptics.cpp
        App/ScreenAwake.cpp
        App/Shutdown.cpp
        Geometry/Geometry.cpp
        Maths/Mat4.cpp
        Maths/Quat.cpp
        Maths/Vec.cpp
        Platform/AppInfo.cpp
        Platform/MachineUsage.cpp
        Platform/Platform.cpp
        Plugins/DynamicLibrary.cpp
        Plugins/HotReloadLoop.cpp
        Plugins/ModuleInfo.cpp
        Plugins/Reloadable.cpp
        Plugins/ReloadableLibrary.cpp
        Process/BuildRunner.cpp
        Process/Process.cpp
        Sensors/Motion.cpp
        Threads/Async.cpp
        Threads/BlockRing.cpp
        Threads/EventLoop.cpp
        Threads/Mutex.cpp
        Threads/RealtimeHandOff.cpp
        Threads/TaskSemaphore.cpp
        Threads/Thread.cpp
        Threads/ThreadId.cpp
        Threads/ThreadPool.cpp
        Utils/Base64.cpp
        Utils/Console.cpp
        Utils/Environment.cpp
        Utils/File.cpp
        Utils/FilePath.cpp
        Utils/FileWatcher.cpp
        Utils/FileWriter.cpp
        Utils/Files.cpp
        Utils/Format.cpp
        Utils/Hash.cpp
        Utils/Logging.cpp
        Utils/MemoryMappedFile.cpp
        Utils/Random.cpp
        Utils/SourceWatcher.cpp
        Utils/Sha256.cpp
        Utils/Strings.cpp
        Utils/TemporaryFile.cpp
        Utils/Time.cpp
        Utils/Zip.cpp)

if (NOT EMSCRIPTEN)
    target_sources(eacp-core PRIVATE
            Process/WasmJob-Default.cpp
            Threads/CallAfter.cpp)
endif ()

if (APPLE)
    target_sources(eacp-core PRIVATE
            App/CommandLine-Default.cpp
            App/FilePicker-Apple.mm
            Apple/CFStrings.cpp
            ObjC/AutoReleasePool.mm
            ObjC/Strings.mm
            Platform/MachineUsage-Apple.cpp
            Platform/MachineUsage-Posix.cpp
            Platform/ScopedAutoReleasePool-Apple.mm
            Plugins/DynamicLibrary-Apple.cpp
            Plugins/DynamicLibrary-Posix.cpp
            Plugins/ModuleInfo-Apple.cpp
            Plugins/ModuleInfo-Posix.cpp
            Threads/EventLoop.mm
            Threads/EventLoop-Default.cpp
            Threads/Timer.mm
            Threads/ThreadUtils.mm
            Utils/Environment-Posix.cpp
            Utils/FilePath-Apple.mm
            Utils/Files.mm
            Utils/Logging-Posix.cpp
            Utils/MemoryMappedFile-Posix.cpp)
    target_link_libraries(eacp-core PRIVATE
            "-framework Foundation")
    target_link_libraries(eacp-core PUBLIC
            "-framework CoreFoundation")
    if (IOS)
        target_sources(eacp-core PRIVATE
                App/Alert-iOS.mm
                App/AppEvents-Default.cpp
                App/AppShell-iOS.mm
                App/Clipboard-iOS.mm
                App/FilePicker-iOS.mm
                App/Haptics-iOS.mm
                App/LoginItem-iOS.cpp
                App/MediaPicker-iOS.mm
                App/Presenting-iOS.mm
                App/ScreenAwake-iOS.mm
                Process/Process-Default.cpp
                Sensors/Motion-iOS.mm
                Threads/EventLoop-iOS.mm
                Utils/FilesOpen-iOS.mm)
        target_link_libraries(eacp-core PRIVATE
                "-framework CoreHaptics"
                "-framework CoreMotion"
                "-framework PhotosUI"
                "-framework UIKit"
                "-framework UniformTypeIdentifiers")
    else ()
        target_sources(eacp-core PRIVATE
                App/Alert-macOS.mm
                App/AppEvents-macOS.mm
                App/AppShell-macOS.mm
                App/Clipboard-macOS.mm
                App/FilePicker-macOS.mm
                App/Haptics-macOS.mm
                App/LoginItem-macOS.mm
                App/MediaPicker-Default.cpp
                App/ScreenAwake-macOS.cpp
                Process/Process-Posix.cpp
                Process/SpawnDirectory-macOS.cpp
                Sensors/Motion-Default.cpp
                Threads/EventLoop-macOS.mm
                Utils/FilesOpen-macOS.mm)
        target_link_libraries(eacp-core PRIVATE
                "-framework Cocoa"
                "-framework IOKit"
                "-framework Security"
                "-framework ServiceManagement"
                "-framework UniformTypeIdentifiers")
    endif ()
elseif (WIN32)
    target_sources(eacp-core PRIVATE
            App/Alert-Windows.cpp
            App/AppEvents-Default.cpp
            App/AppShell-Windows.cpp
            App/Clipboard-Windows.cpp
            App/CommandLine-Windows.cpp
            App/FilePicker-Windows.cpp
            App/FilePickerAsync-Default.cpp
            App/Haptics-Default.cpp
            App/LoginItem-Windows.cpp
            App/MediaPicker-Default.cpp
            App/ScreenAwake-Windows.cpp
            Platform/MachineUsage-Windows.cpp
            Platform/ScopedAutoReleasePool-Default.cpp
            Plugins/DynamicLibrary-Windows.cpp
            Plugins/ModuleInfo-Windows.cpp
            Process/Process-Windows.cpp
            Sensors/Motion-Default.cpp
            Threads/EventLoop-Windows.cpp
            Threads/ThreadUtils-Windows.cpp
            Threads/Timer-Windows.cpp
            Utils/Environment-Windows.cpp
            Utils/FilePath-Windows.cpp
            Utils/Files-Windows.cpp
            Utils/FilesOpen-Windows.cpp
            Utils/Logging-Windows.cpp
            Utils/MemoryMappedFile-Windows.cpp)
    target_link_libraries(eacp-core PRIVATE
            windowsapp crypt32 user32 advapi32 shell32 ole32 uuid)
elseif (EMSCRIPTEN)
    target_sources(eacp-core PRIVATE
            App/Alert-Web.cpp
            App/AppEvents-Default.cpp
            App/AppShell-Web.cpp
            App/Clipboard-Web.cpp
            App/CommandLine-Default.cpp
            App/FilePicker-Web.cpp
            App/Haptics-Default.cpp
            App/LoginItem-Linux.cpp
            App/MediaPicker-Default.cpp
            App/ScreenAwake-Web.cpp
            Platform/MachineUsage-Default.cpp
            Platform/ScopedAutoReleasePool-Default.cpp
            Plugins/DynamicLibrary-Web.cpp
            Plugins/ModuleInfo-Web.cpp
            Process/Process-Default.cpp
            Process/WasmJob-Web.cpp
            Sensors/Motion-Default.cpp
            Threads/EventLoop-Web.cpp
            Threads/ThreadUtils-Web.cpp
            Threads/Timer-Web.cpp
            Threads/WebThreadMode-NoThreads-Web.cpp
            Utils/Environment-Posix.cpp
            Utils/FilePath-Linux.cpp
            Utils/Files-Web.cpp
            Utils/FilesOpen-Default.cpp
            Utils/Logging-Posix.cpp
            Utils/MemoryMappedFile-Posix.cpp)

    foreach (eacp_core_web_library IN ITEMS
            "${CMAKE_CURRENT_SOURCE_DIR}/App/Alert-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/App/AppShell-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/App/Clipboard-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/App/FilePicker-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/App/ScreenAwake-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/Process/WasmJob-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/Process/WasmJobWorker-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/Threads/EventLoop-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/Threads/Timer-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/Utils/Files-Web.js")
        target_link_options(eacp-core INTERFACE
                "SHELL:--js-library \"${eacp_core_web_library}\"")
        set_property(TARGET eacp-core APPEND PROPERTY
                INTERFACE_LINK_DEPENDS "${eacp_core_web_library}")
    endforeach ()

    set(eacp_nested_pump_library
            "${CMAKE_CURRENT_SOURCE_DIR}/Threads/NestedPump-Web.js")
    add_library(eacp-core-nested-pump OBJECT Threads/NestedPump-Web.cpp)
    target_link_libraries(eacp-core-nested-pump PUBLIC eacp-core)
    target_link_options(eacp-core-nested-pump INTERFACE -sJSPI
            "SHELL:--js-library \"${eacp_nested_pump_library}\"")
    set_property(TARGET eacp-core-nested-pump APPEND PROPERTY
            INTERFACE_LINK_DEPENDS "${eacp_nested_pump_library}")
    set_default_target_setting(eacp-core-nested-pump)

    set(eacp_web_threads_library
            "${CMAKE_CURRENT_SOURCE_DIR}/Threads/WebThreadMode-Threads-Web.js")
    add_library(eacp-web-threads OBJECT Threads/WebThreadMode-Threads-Web.cpp)
    target_link_libraries(eacp-web-threads PUBLIC eacp-core)
    target_link_options(eacp-web-threads INTERFACE -pthread
            -sPTHREAD_POOL_SIZE=${EACP_WEB_PTHREAD_POOL_SIZE}
            "SHELL:--js-library \"${eacp_web_threads_library}\"")
    set_property(TARGET eacp-web-threads APPEND PROPERTY
            INTERFACE_LINK_DEPENDS "${eacp_web_threads_library}")

    target_compile_definitions(eacp-web-threads INTERFACE
            EACP_WEB_PTHREAD_POOL_SIZE=${EACP_WEB_PTHREAD_POOL_SIZE})
    set_default_target_setting(eacp-web-threads)

    target_compile_options(eacp-core INTERFACE -fwasm-exceptions)
    target_link_options(eacp-core INTERFACE -fwasm-exceptions)

    if (EACP_WEB_ATOMICS)
        target_compile_options(eacp-core INTERFACE -matomics -mbulk-memory)
    endif ()
elseif (UNIX AND NOT APPLE)
    target_sources(eacp-core PRIVATE
            App/AppEvents-Default.cpp
            App/CommandLine-Default.cpp
            App/Haptics-Default.cpp
            App/LoginItem-Linux.cpp
            App/MediaPicker-Default.cpp
            Platform/MachineUsage-Linux.cpp
            Platform/MachineUsage-Posix.cpp
            Platform/ScopedAutoReleasePool-Default.cpp
            Plugins/DynamicLibrary-Linux.cpp
            Plugins/DynamicLibrary-Posix.cpp
            Plugins/ModuleInfo-Linux.cpp
            Plugins/ModuleInfo-Posix.cpp
            Process/Process-Posix.cpp
            Process/SpawnDirectory-Linux.cpp
            Sensors/Motion-Default.cpp
            Threads/EventLoop-Linux.cpp
            Threads/ThreadUtils-Linux.cpp
            Threads/Timer-Linux.cpp
            Utils/Environment-Posix.cpp
            Utils/MemoryMappedFile-Posix.cpp)
    find_package(Threads ${EACP_FIND_QUIET} REQUIRED)
    target_link_libraries(eacp-core PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

    if (ANDROID)
        target_sources(eacp-core PRIVATE
                Android/Jni-Android.cpp
                Android/Permissions-Android.cpp
                App/Alert-Android.cpp
                App/AppShell-Android.cpp
                App/Clipboard-Android.cpp
                App/FilePicker-Android.cpp
                App/FilePickerAsync-Default.cpp
                App/ScreenAwake-Android.cpp
                Threads/EventLoop-Android.cpp
                Utils/FilePath-Android.cpp
                Utils/Files-Android.cpp
                Utils/FilesOpen-Default.cpp
                Utils/Logging-Android.cpp)
        target_link_libraries(eacp-core PUBLIC android log)
    else ()
        target_sources(eacp-core PRIVATE
                App/Alert-Linux.cpp
                App/AppShell-Linux.cpp
                App/Clipboard-Linux.cpp
                App/FilePicker-Linux.cpp
                App/ScreenAwake-Default.cpp
                Threads/EventLoopWait-Linux.cpp
                Utils/FilePath-Linux.cpp
                Utils/Files-Linux.cpp
                Utils/FilesOpen-Linux.cpp
                Utils/Logging-Posix.cpp)
    endif ()
endif ()

set_default_target_setting(eacp-core)
eacp_enable_unity_build(eacp-core)
add_ide_sources(eacp-core)

add_subdirectory(Testing)
