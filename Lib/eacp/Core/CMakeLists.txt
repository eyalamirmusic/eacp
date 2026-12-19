add_library(eacp-core STATIC)
target_include_directories(eacp-core PUBLIC ${CMAKE_CURRENT_LIST_DIR}/../../)

target_link_libraries(eacp-core PUBLIC ea_data_structures)

target_link_libraries(eacp-core PUBLIC ResEmbed Miro)

# PRIVATE: Zip.cpp is the only thing that includes miniz.h.
target_link_libraries(eacp-core PRIVATE miniz)

# PRIVATE: no public eacp header may include fmt; Utils/Format.cpp is the only
# thing that includes it.
target_link_libraries(eacp-core PRIVATE fmt)

# fmt's base.h static_asserts that cl compiles string literals as UTF-8. The
# shared PCH image is not built under /utf-8, so this one file goes without it.
if (MSVC)
    set_source_files_properties(Utils/Format.cpp PROPERTIES
            COMPILE_OPTIONS /utf-8
            SKIP_PRECOMPILE_HEADERS ON)
endif ()

target_sources(eacp-core PRIVATE
        App/Alert.cpp
        App/App.cpp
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
        Threads/EventLoop.cpp
        Threads/LaunchAsync.cpp
        Threads/Mutex.cpp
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

# One scheduler thread for every delay. The web has its main thread's own
# timers instead (EventLoop-Web.cpp).
if (NOT EMSCRIPTEN)
    target_sources(eacp-core PRIVATE Threads/CallAfter.cpp)
endif ()

if (APPLE)
    target_sources(eacp-core PRIVATE
            App/CommandLine-Default.cpp
            App/FilePicker-Apple.mm
            Apple/CFStrings.cpp
            ObjC/AutoReleasePool.mm
            ObjC/Strings.mm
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
    # PUBLIC: Apple/CFRef.h and Apple/CFStrings.h hand out CoreFoundation types.
    target_link_libraries(eacp-core PUBLIC
            "-framework CoreFoundation")
    if (IOS)
        target_sources(eacp-core PRIVATE
                App/Alert-iOS.mm
                App/App-iOS.mm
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
                App/App-macOS.mm
                App/Clipboard-macOS.mm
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
            App/App-Windows.cpp
            App/Clipboard-Windows.cpp
            App/CommandLine-Windows.cpp
            App/FilePickerAsync-Default.cpp
            App/Haptics-Default.cpp
            App/LoginItem-Windows.cpp
            App/MediaPicker-Default.cpp
            App/ScreenAwake-Windows.cpp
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
    # Ahead of UNIX, which Emscripten also sets.
    target_sources(eacp-core PRIVATE
            App/Alert-Web.cpp
            App/App-Web.cpp
            App/Clipboard-Web.cpp
            App/CommandLine-Default.cpp
            App/FilePicker-Web.cpp
            App/Haptics-Default.cpp
            App/LoginItem-Linux.cpp
            App/MediaPicker-Default.cpp
            App/ScreenAwake-Web.cpp
            Platform/ScopedAutoReleasePool-Default.cpp
            Plugins/DynamicLibrary-Web.cpp
            Plugins/ModuleInfo-Web.cpp
            Process/Process-Default.cpp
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
            "${CMAKE_CURRENT_SOURCE_DIR}/App/Clipboard-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/App/FilePicker-Web.js"
            "${CMAKE_CURRENT_SOURCE_DIR}/App/ScreenAwake-Web.js")
        target_link_options(eacp-core INTERFACE
                "SHELL:--js-library \"${eacp_core_web_library}\"")
        set_property(TARGET eacp-core APPEND PROPERTY
                INTERFACE_LINK_DEPENDS "${eacp_core_web_library}")
    endforeach ()

    # Nested pumps (runEventLoopFor and what waits on it) for the executables
    # that need them, the test suites: linking this links them with JSPI and
    # replaces eacp-core's weak "cannot suspend" (EventLoop-Web.h). An app
    # never needs one, and links without JSPI.
    add_library(eacp-core-nested-pump OBJECT Threads/NestedPump-Web.cpp)
    target_link_libraries(eacp-core-nested-pump PUBLIC eacp-core)
    target_link_options(eacp-core-nested-pump INTERFACE -sJSPI)
    set_default_target_setting(eacp-core-nested-pump)

    # The thread mode, picked the same way: eacp-core's weak one-thread
    # answers (WebThreadMode-Web.h) unless the executable links this, which
    # replaces them and links it with -pthread. eacp-core, compiled with
    # atomics (EACP_WEB_ATOMICS), is the same library in both.
    add_library(eacp-web-threads OBJECT Threads/WebThreadMode-Threads-Web.cpp)
    target_link_libraries(eacp-web-threads PUBLIC eacp-core)
    target_link_options(eacp-web-threads INTERFACE -pthread
            -sPTHREAD_POOL_SIZE=${EACP_WEB_PTHREAD_POOL_SIZE})

    # The workers started with the page, for an app sizing a pool to what can
    # start without the main thread yielding to the browser first.
    target_compile_definitions(eacp-web-threads INTERFACE
            EACP_WEB_PTHREAD_POOL_SIZE=${EACP_WEB_PTHREAD_POOL_SIZE})
    set_default_target_setting(eacp-web-threads)

    # What a consumer's own objects need to link with these: wasm's exceptions
    # in every object, and atomics for a -pthread link.
    target_compile_options(eacp-core INTERFACE -fwasm-exceptions)
    target_link_options(eacp-core INTERFACE -fwasm-exceptions)

    if (EACP_WEB_ATOMICS)
        target_compile_options(eacp-core INTERFACE -matomics -mbulk-memory)
    endif ()
elseif (UNIX AND NOT APPLE)
    target_sources(eacp-core PRIVATE
            App/CommandLine-Default.cpp
            App/Haptics-Default.cpp
            App/LoginItem-Linux.cpp
            App/MediaPicker-Default.cpp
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
    # dlsym and dladdr live in libdl before glibc 2.34.
    target_link_libraries(eacp-core PRIVATE Threads::Threads ${CMAKE_DL_LIBS})

    if (ANDROID)
        target_sources(eacp-core PRIVATE
                Android/Jni-Android.cpp
                Android/Permissions-Android.cpp
                App/Alert-Android.cpp
                App/App-Android.cpp
                App/Clipboard-Android.cpp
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
                App/App-Linux.cpp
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
