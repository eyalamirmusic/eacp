set(core_test_sources
        # Never shows a dialog: every case installs a presenter or is headless.
        AlertTests.cpp
        AllocationCount.cpp
        AppAffordanceTests.cpp
        # Runs ShutdownHarness as a child for the cases that need Apps::run.
        AppShutdownTests.cpp
        AppTests.cpp
        ArgsTests.cpp
        AsyncCoroutineTests.cpp
        AsyncScopeTests.cpp
        AsyncTests.cpp
        Base64Tests.cpp
        BlockRingTests.cpp
        # Touches the real system clipboard, and restores whatever was there.
        ClipboardTests.cpp
        EnvironmentTests.cpp
        EventLoopTests.cpp
        FileLocationsTests.cpp
        FilePathNamesTests.cpp
        FilePathTests.cpp
        # The options and results the choosers share; never shows a chooser.
        FilePickerTests.cpp
        FileTests.cpp
        FileWatcherTests.cpp
        FileWriterTests.cpp
        FilesAppendTests.cpp
        FilesCopyMoveTests.cpp
        FilesIsWithinTests.cpp
        FilesQueryTests.cpp
        FilesResolveTests.cpp
        # Only the paths refused before anything is launched, and the targets
        # computed for the launch; nothing here starts a file manager.
        FilesOpenTests.cpp
        FilesTests.cpp
        FilesWildcardTests.cpp
        FixedSizeAnyTests.cpp
        FormatTests.cpp
        GeometryTests.cpp
        # A Player stands in for the platform; the last case plays real taps,
        # which only a Force Touch trackpad or an iPhone would feel.
        HapticsTests.cpp
        HashTests.cpp
        LogOnceTests.cpp
        # Burns half a second of CPU time and touches 128 MiB.
        MachineUsageTests.cpp
        MathsTests.cpp
        MemoryMappedFileTests.cpp
        # The tilt maths, and the sensor where there is no device motion: every
        # platform the suite runs on, the iOS simulator included.
        MotionTests.cpp
        PlatformTests.cpp
        PluginObjectTests.cpp
        RandomTests.cpp
        RangeTests.cpp
        # Checks only where Platform::hasThreads() is false.
        RealtimeHandOffWithoutThreadsTests.cpp
        # Keeps the screen awake for the moment each case's holders live.
        ScreenAwakeTests.cpp
        SeededNormalTests.cpp
        Sha256Tests.cpp
        SourceWatcherTests.cpp
        StringsTests.cpp
        TemporaryFileTests.cpp
        TestFilesTests.cpp
        TimerTests.cpp
        TimeTests.cpp
        ZipTests.cpp)

# A child process or a loaded library every case: the web has neither.
# ConsoleTests runs ConsoleHarness as a child for runConsole's exit codes and
# streams, and each build command the reload and build-runner cases run is
# ScriptHarness, so those run the same on every other platform.
if (NOT EMSCRIPTEN)
    list(APPEND core_test_sources
            BuildRunnerTests.cpp
            ConsoleTests.cpp
            DynamicLibraryTests.cpp
            HotReloadLoopTests.cpp
            ProcessDescendantsTests.cpp
            ReloadableLibraryTests.cpp
            ReloadableTests.cpp
            WasmJobTests.cpp)
endif ()

# The file/folder picker seam is Windows-only (FilePicker-Windows.h), and
# so are the wide-path conversions FilePathTests-Windows.cpp covers, and the
# open handles and read-only attribute FilesTests-Windows.cpp replaces through,
# the drive letters, case and UNC shares FilesIsWithinTests-Windows.cpp
# compares, and the HANDLE owner UniqueHandleTests-Windows.cpp checks.
if (WIN32)
    list(APPEND core_test_sources
            FilePathTests-Windows.cpp
            FilePickerWindowsTests.cpp
            FilesIsWithinTests-Windows.cpp
            FilesTests-Windows.cpp
            UniqueHandleTests-Windows.cpp)
endif ()

# A hosted copy under a foreign host's own Win32 pump: attach, detach, attach
# again. The message-only window and its class are Windows' hosted machinery.
# EventLoopTests-Windows.cpp is the other direction: eacp's own pump under
# another copy's message-only window.
if (WIN32)
    list(APPEND core_test_sources
            HostedLoopTests-Windows.cpp
            EventLoopTests-Windows.cpp)
endif ()

# Windows keeps the process's environment block beside the C runtime's copy;
# setEnv and getEnv are checked against both.
if (WIN32)
    list(APPEND core_test_sources EnvironmentTests-Windows.cpp)
endif ()

# Registers this program in the user's Run key, and restores what was there.
if (WIN32)
    list(APPEND core_test_sources LoginItemTests-Windows.cpp)
endif ()

# Permission bits, symlinks and FIFOs — the file behaviour Windows has no form
# of. Each portable half covers the rest.
if (NOT WIN32)
    list(APPEND core_test_sources
            FilesTests-Posix.cpp
            MemoryMappedFileTests-Posix.cpp)
endif ()

# Without threads a Thread refuses to start and a ThreadPool runs its work on
# the main thread, which ThreadlessTests-Web.cpp covers instead; a mutex or a
# condition variable has nothing to exclude or wake.
if (EACP_HAS_THREADS)
    list(APPEND core_test_sources
            MutexTests.cpp
            RealtimeHandOffTests.cpp
            ThreadPoolTests.cpp
            ThreadTests.cpp)
else ()
    list(APPEND core_test_sources ThreadlessTests-Web.cpp)
endif ()

# A blocking call from a handler the browser calls directly, whose stack
# cannot suspend, is refused rather than trapping.
if (EMSCRIPTEN)
    list(APPEND core_test_sources BrowserCallbackTests-Web.cpp)
endif ()

# Launches ModuleInfoHarness three ways; the web launches nothing. The
# descriptor owner UniqueFdTests-Posix.cpp checks is observed through
# close-on-exec pipes, which mean nothing where nothing is exec'd.
if (NOT WIN32 AND NOT EMSCRIPTEN)
    list(APPEND core_test_sources
            ModuleInfoTests-Posix.cpp
            UniqueFdTests-Posix.cpp)
endif ()

if (APPLE AND NOT IOS)
    list(APPEND core_test_sources AppTerminationTests.cpp)
endif ()

# The display-sleep assertion, read back from IOKit's power manager.
if (APPLE AND NOT IOS)
    list(APPEND core_test_sources ScreenAwakeTests-macOS.cpp)
endif ()

# The Foundation string bridges in ObjC/Strings.h, and the plain C++ Core
# Foundation ones and CFRef in Apple/. The content types and paths the macOS
# panels and the iOS document picker share (FilePicker-Apple.h).
if (APPLE)
    list(APPEND core_test_sources
            CFStringsTests-Apple.cpp
            FilePickerTests-Apple.mm
            StringsTests-Apple.mm)
endif ()

# Threads::addLoopSource, FdWatcher and the hosted pump live in
# EventLoop-Linux.h and nowhere else.
if (LINUX)
    list(APPEND core_test_sources
            EventLoopSourceTests-Linux.cpp
            FdWatcherTests-Linux.cpp
            HostedLoopTests-Linux.cpp
            RootLoopTests-Linux.cpp)
endif ()

# $HOME and the XDG user-dirs file are how FilePath-Linux.cpp finds the
# per-user folders.
if (LINUX)
    list(APPEND core_test_sources FileLocationsTests-Linux.cpp)
endif ()

# xdg-open is replaced by a stub on PATH, which only a POSIX shell runs, and so
# are zenity and kdialog behind the file pickers (FilePicker-Linux.h).
if (LINUX)
    list(APPEND core_test_sources
            AlertTests-Linux.cpp
            FilePickerTests-Linux.cpp
            OpenUrlTests-Linux.cpp)
endif ()

if (NOT IOS AND NOT ANDROID AND NOT EMSCRIPTEN)
    list(APPEND core_test_sources ModuleRoleTests.cpp)
endif ()

nano_add_executable(CoreTests
        SOURCES ${core_test_sources}
        TARGETS eacp-core)

if (EMSCRIPTEN)
    set(browser_callback_library
            "${CMAKE_CURRENT_SOURCE_DIR}/BrowserCallbackTests-Web.js")
    target_link_options(CoreTests PRIVATE
            "SHELL:--js-library \"${browser_callback_library}\"")
    set_property(TARGET CoreTests APPEND PROPERTY
            LINK_DEPENDS "${browser_callback_library}")
endif ()

if (APPLE AND NOT IOS)
    target_link_libraries(CoreTests PRIVATE "-framework IOKit")

    add_executable(AppTerminationHarness AppTerminationHarness.mm)
    target_link_libraries(AppTerminationHarness PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_TERMINATION_HARNESS="$<TARGET_FILE:AppTerminationHarness>")
    add_dependencies(CoreTests AppTerminationHarness)
endif ()

# A resource shipped beside the executable, which is what
# Files::resourcesDirectory() has to find on every platform.
set(resource_marker_name ResourceMarker.txt)

add_custom_command(TARGET CoreTests POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_CURRENT_LIST_DIR}/${resource_marker_name}"
        "$<TARGET_FILE_DIR:CoreTests>/${resource_marker_name}")

target_compile_definitions(CoreTests PRIVATE
        EACP_TEST_RESOURCE_MARKER="${resource_marker_name}")

# A command-line tool over Apps::runConsole and Args::Parser, which
# ConsoleTests runs to read the exit code and both streams it leaves.
if (NOT EMSCRIPTEN)
    add_executable(ConsoleHarness ConsoleHarness.cpp)
    target_link_libraries(ConsoleHarness PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_CONSOLE_HARNESS="$<TARGET_FILE:ConsoleHarness>")
    add_dependencies(CoreTests ConsoleHarness)
endif ()

# A program that owns its loop through Apps::run, which AppShutdownTests runs
# to read the order of the shutdown sequence off its stdout.
add_executable(ShutdownHarness ShutdownHarness.cpp)
target_link_libraries(ShutdownHarness PRIVATE eacp-core)

target_compile_definitions(CoreTests PRIVATE
        EACP_SHUTDOWN_HARNESS="$<TARGET_FILE:ShutdownHarness>")
add_dependencies(CoreTests ShutdownHarness)

# The build command BuildRunnerTests, HotReloadLoopTests and ReloadableTests
# run, and the child ProcessDescendantsTests starts: a list of steps (print,
# sleep, copy a file, ...) in place of a shell script, so the same command
# works on every platform (HarnessScript.h). The web launches nothing.
if (NOT EMSCRIPTEN)
    add_executable(ScriptHarness ScriptHarness.cpp)
    target_link_libraries(ScriptHarness PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_SCRIPT_HARNESS="$<TARGET_FILE:ScriptHarness>")
    add_dependencies(CoreTests ScriptHarness)
endif ()

# A short-lived program that runs the loop and prints how many threads it
# left, which EventLoopTests-Windows.cpp reads. It has to be a process of its
# own: only the first pass of the loop in a process starts its watchdog.
if (WIN32)
    add_executable(LoopExitHarness LoopExitHarness-Windows.cpp)
    target_link_libraries(LoopExitHarness PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_LOOP_EXIT_HARNESS="$<TARGET_FILE:LoopExitHarness>")
    add_dependencies(CoreTests LoopExitHarness)
endif ()

# The image a standalone executable reports for itself cannot be checked from
# inside the test binary: it depends on the path the launcher used, so the
# fixture is a second executable the cases start three different ways.
if (NOT WIN32 AND NOT EMSCRIPTEN)
    add_executable(ModuleInfoHarness ModuleInfoHarness.cpp)
    target_link_libraries(ModuleInfoHarness PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_MODULE_INFO_HARNESS="$<TARGET_FILE:ModuleInfoHarness>")
    add_dependencies(CoreTests ModuleInfoHarness)
endif ()

# ModuleRoleTests start launchers with no eacp of their own: one claims the
# copy in the ModuleRoleLibraryA it links, one does not, and either can load
# ModuleRoleLibraryB beside it.
if (NOT IOS AND NOT ANDROID AND NOT EMSCRIPTEN)
    foreach (library ModuleRoleLibraryA ModuleRoleLibraryB)
        add_library(${library} SHARED ModuleRoleLibrary.cpp)
        target_link_libraries(${library} PRIVATE eacp-core)
        set_target_properties(${library} PROPERTIES
                PREFIX ""
                DEFINE_SYMBOL ""
                POSITION_INDEPENDENT_CODE ON)
        set_default_target_setting(${library})

        # A build with a hot-reload app compiles eacp at default visibility,
        # where B's calls into eacp would otherwise bind to A's copy.
        if (LINUX)
            target_link_options(${library} PRIVATE "LINKER:-Bsymbolic")
        endif ()
    endforeach ()

    foreach (launcher ModuleRoleLauncher ModuleRoleLauncherUnclaimed)
        add_executable(${launcher} ModuleRoleLauncher.cpp)
        target_link_libraries(${launcher} PRIVATE
                ModuleRoleLibraryA ${CMAKE_DL_LIBS})
        target_include_directories(${launcher} PRIVATE
                $<TARGET_PROPERTY:eacp-core,INTERFACE_INCLUDE_DIRECTORIES>)
        set_default_target_setting(${launcher})
    endforeach ()

    eacp_claim_copy(ModuleRoleLauncher)
    target_compile_definitions(ModuleRoleLauncherUnclaimed PRIVATE
            EACP_MODULE_ROLE_UNCLAIMED)

    target_compile_definitions(CoreTests PRIVATE
            EACP_MODULE_ROLE_LIBRARY_A="$<TARGET_FILE:ModuleRoleLibraryA>"
            EACP_MODULE_ROLE_LIBRARY_B="$<TARGET_FILE:ModuleRoleLibraryB>"
            EACP_MODULE_ROLE_LAUNCHER="$<TARGET_FILE:ModuleRoleLauncher>"
            EACP_MODULE_ROLE_LAUNCHER_UNCLAIMED="$<TARGET_FILE:ModuleRoleLauncherUnclaimed>")
    add_dependencies(CoreTests
            ModuleRoleLibraryA ModuleRoleLibraryB
            ModuleRoleLauncher ModuleRoleLauncherUnclaimed)
endif ()

# The modules the cases load, which the web cannot: it builds none.
if (NOT EMSCRIPTEN)
    # The fixture plugin's static initializer counts genuine loads in the
    # process environment, so the tests can observe real unmaps.
    eacp_add_plugin(DynamicLibraryTestPlugin DynamicLibraryTestPlugin.cpp)
    target_link_libraries(DynamicLibraryTestPlugin PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_TEST_PLUGIN="$<TARGET_FILE:DynamicLibraryTestPlugin>")
    add_dependencies(CoreTests DynamicLibraryTestPlugin)

    # Builds of one module for ReloadableLibraryTests, HotReloadLoopTests and
    # ReloadableTests, linking no eacp library: a bare module needs only
    # PluginExport.h or ReloadableEntry.h, so it takes eacp-core's include
    # directory and nothing else. ReloadFixtureC lacks the answer function, and
    # ReloadableFixtureMismatch's entry has the wrong signature. Each one's path
    # is EACP_<NAME_IN_CAPITALS>, so ReloadFixtureA is EACP_RELOAD_FIXTURE_A.
    foreach (fixture
            ReloadFixtureA ReloadFixtureB ReloadFixtureC
            ReloadableFixtureA ReloadableFixtureB ReloadableFixtureMismatch
            ReloadableFixtureObjectA ReloadableFixtureObjectB ReloadableFixtureNull
            ReloadableFixtureThrow ReloadableFixturePair)
        eacp_add_plugin(${fixture} ${fixture}.cpp)
        target_include_directories(${fixture} PRIVATE
                $<TARGET_PROPERTY:eacp-core,INTERFACE_INCLUDE_DIRECTORIES>)

        # A module, as eacp_add_hot_reload's is in dev mode, so its
        # EACP_RELOADABLE table is exported on Windows too.
        target_compile_definitions(${fixture} PRIVATE EACP_HOT_RELOAD_MODULE=1)

        string(REGEX REPLACE "([a-z])([A-Z])" "\\1_\\2" define ${fixture})
        string(TOUPPER ${define} define)

        target_compile_definitions(CoreTests PRIVATE
                EACP_${define}="$<TARGET_FILE:${fixture}>")
        add_dependencies(CoreTests ${fixture})
    endforeach ()
endif ()

# The thin-eacp-host bridge: a plugin whose own copy defers work, so the
# tests can watch this binary's root loop pump it (RootLoopTests-Linux.cpp).
if (LINUX)
    eacp_add_plugin(RootLoopTestPlugin RootLoopTestPlugin.cpp)
    target_link_libraries(RootLoopTestPlugin PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_ROOT_LOOP_TEST_PLUGIN="$<TARGET_FILE:RootLoopTestPlugin>")
    add_dependencies(CoreTests RootLoopTestPlugin)
endif ()

# The system clipboard is one object shared with the whole machine, so the
# Clipboard group takes a lock that every other group copying to it takes too.
# The file is appended to TEST_INCLUDE_FILES after the one nano_discover_tests
# registers, so the group's entry exists by the time it runs.
if (NOT CMAKE_CROSSCOMPILING)
    set(clipboard_lock_file
            "${CMAKE_CURRENT_BINARY_DIR}/ClipboardSerialisation.cmake")

    file(WRITE "${clipboard_lock_file}"
            "set_tests_properties(Clipboard PROPERTIES\n"
            "        RESOURCE_LOCK eacp-system-clipboard)\n")

    set_property(DIRECTORY APPEND PROPERTY
            TEST_INCLUDE_FILES "${clipboard_lock_file}")
endif ()

# Every case there launches a child, which the web cannot; what it runs in a
# process's place is a WebAssembly module in a worker.
if (EMSCRIPTEN)
    add_subdirectory(WasmJob)
else ()
    add_subdirectory(Process)
endif ()

# Quits with a static Timer alive, whose teardown must not abort the exit
# (Tests/CMakeLists.txt registers it).
if (EMSCRIPTEN)
    add_executable(QuitWithTimerHarness QuitWithTimerHarness-Web.cpp)
    target_link_libraries(QuitWithTimerHarness PRIVATE eacp-core)
    eacp_web_executable(QuitWithTimerHarness NO_GALLERY)

    # Waits from main(), a callAsync callback and a browser handler without the
    # nested pump, each of which must keep its documented contract.
    add_executable(NoPumpWaitHarness NoPumpWaitHarness-Web.cpp)
    target_link_libraries(NoPumpWaitHarness PRIVATE eacp-core)
    eacp_web_executable(NoPumpWaitHarness NO_GALLERY)

    # Writes into appSupportDirectory(), reloads its page and finds the files
    # again, kept in IndexedDB (CMake/Web/PersistentStorage.js).
    add_executable(PersistentStorageHarness PersistentStorageHarness-Web.cpp)
    target_link_libraries(PersistentStorageHarness PRIVATE eacp-core)
    eacp_web_executable(PersistentStorageHarness NO_GALLERY)

    foreach (web_harness IN ITEMS NoPumpWaitHarness PersistentStorageHarness)
        set(web_harness_library
                "${CMAKE_CURRENT_SOURCE_DIR}/${web_harness}-Web.js")
        target_link_options(${web_harness} PRIVATE
                "SHELL:--js-library \"${web_harness_library}\"")
        set_property(TARGET ${web_harness} APPEND PROPERTY
                LINK_DEPENDS "${web_harness_library}")
    endforeach ()

    # Throws out of a main() suspended in a nested pump, which must end the run
    # at once with the message and a non-zero code (Tests/CMakeLists.txt).
    add_executable(ThrowFromMainHarness ThrowFromMainHarness-Web.cpp)
    target_link_libraries(ThrowFromMainHarness PRIVATE eacp-core)
    eacp_web_executable(ThrowFromMainHarness NESTED_PUMP NO_GALLERY)

    # One source, one eacp-core, both thread modes picked at link time
    # (Tests/CMakeLists.txt registers them).
    add_executable(WebNoThreadsHarness WebThreadModeHarness-Web.cpp)
    target_link_libraries(WebNoThreadsHarness PRIVATE eacp-core)
    eacp_web_executable(WebNoThreadsHarness NO_GALLERY)

    if (EACP_WEB_ATOMICS)
        add_executable(WebThreadsHarness WebThreadModeHarness-Web.cpp)
        target_link_libraries(WebThreadsHarness PRIVATE eacp-core)
        eacp_web_executable(WebThreadsHarness THREADS NO_GALLERY)
    endif ()
endif ()
