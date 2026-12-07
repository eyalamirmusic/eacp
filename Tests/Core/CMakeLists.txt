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
        AsyncTests.cpp
        Base64Tests.cpp
        # Each build command is ScriptHarness, so these run the same everywhere.
        BuildRunnerTests.cpp
        # Touches the real system clipboard, and restores whatever was there.
        ClipboardTests.cpp
        # Runs ConsoleHarness as a child: runConsole's exit codes and streams.
        ConsoleTests.cpp
        DynamicLibraryTests.cpp
        EnvironmentTests.cpp
        EventLoopTests.cpp
        FileLocationsTests.cpp
        FilePathNamesTests.cpp
        FilePathTests.cpp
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
        HashTests.cpp
        HotReloadLoopTests.cpp
        LaunchAsyncTests.cpp
        LogOnceTests.cpp
        MathsTests.cpp
        MemoryMappedFileTests.cpp
        MutexTests.cpp
        PlatformTests.cpp
        PluginObjectTests.cpp
        ProcessDescendantsTests.cpp
        RangeTests.cpp
        ReloadableLibraryTests.cpp
        ReloadableTests.cpp
        Sha256Tests.cpp
        SourceWatcherTests.cpp
        StringsTests.cpp
        TemporaryFileTests.cpp
        ThreadPoolTests.cpp
        ThreadTests.cpp
        TimerTests.cpp
        TimeTests.cpp
        ZipTests.cpp)

# The file/folder picker seam is Windows-only (App-Windows-FilePicker.h), and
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

# Permission bits, symlinks and FIFOs — the file behaviour Windows has no form
# of. Each portable half covers the rest. Also the descriptor owner
# UniqueFdTests-Posix.cpp checks.
if (NOT WIN32)
    list(APPEND core_test_sources
            FilesTests-Posix.cpp
            MemoryMappedFileTests-Posix.cpp
            ModuleInfoTests-Posix.cpp
            UniqueFdTests-Posix.cpp)
endif ()

if (APPLE AND NOT IOS)
    list(APPEND core_test_sources AppTerminationTests.cpp)
endif ()

# The Foundation string bridges in ObjC/Strings.h, and the plain C++ Core
# Foundation ones and CFRef in Apple/.
if (APPLE)
    list(APPEND core_test_sources
            CFStringsTests-Apple.cpp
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

# xdg-open is replaced by a stub on PATH, which only a POSIX shell runs.
if (LINUX)
    list(APPEND core_test_sources OpenUrlTests-Linux.cpp)
endif ()

if (NOT IOS AND NOT ANDROID)
    list(APPEND core_test_sources ModuleRoleTests.cpp)
endif ()

nano_add_executable(CoreTests
        SOURCES ${core_test_sources}
        TARGETS eacp-core)

if (APPLE AND NOT IOS)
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
add_executable(ConsoleHarness ConsoleHarness.cpp)
target_link_libraries(ConsoleHarness PRIVATE eacp-core)

target_compile_definitions(CoreTests PRIVATE
        EACP_CONSOLE_HARNESS="$<TARGET_FILE:ConsoleHarness>")
add_dependencies(CoreTests ConsoleHarness)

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
# works on every platform (HarnessScript.h).
add_executable(ScriptHarness ScriptHarness.cpp)
target_link_libraries(ScriptHarness PRIVATE eacp-core)

target_compile_definitions(CoreTests PRIVATE
        EACP_SCRIPT_HARNESS="$<TARGET_FILE:ScriptHarness>")
add_dependencies(CoreTests ScriptHarness)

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
if (NOT WIN32)
    add_executable(ModuleInfoHarness ModuleInfoHarness.cpp)
    target_link_libraries(ModuleInfoHarness PRIVATE eacp-core)

    target_compile_definitions(CoreTests PRIVATE
            EACP_MODULE_INFO_HARNESS="$<TARGET_FILE:ModuleInfoHarness>")
    add_dependencies(CoreTests ModuleInfoHarness)
endif ()

# ModuleRoleTests start launchers with no eacp of their own: one claims the
# copy in the ModuleRoleLibraryA it links, one does not, and either can load
# ModuleRoleLibraryB beside it.
if (NOT IOS AND NOT ANDROID)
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

# The fixture plugin's static initializer counts genuine loads in the
# process environment, so the tests can observe real unmaps.
eacp_add_plugin(DynamicLibraryTestPlugin DynamicLibraryTestPlugin.cpp)
target_link_libraries(DynamicLibraryTestPlugin PRIVATE eacp-core)

target_compile_definitions(CoreTests PRIVATE
        EACP_TEST_PLUGIN="$<TARGET_FILE:DynamicLibraryTestPlugin>")
add_dependencies(CoreTests DynamicLibraryTestPlugin)

# Builds of one module for ReloadableLibraryTests, HotReloadLoopTests and
# ReloadableTests, linking no eacp library: a bare module needs only
# PluginExport.h or ReloadableEntry.h, so it takes eacp-core's include directory
# and nothing else. ReloadFixtureC lacks the answer function, and
# ReloadableFixtureMismatch's entry has the wrong signature. Each one's path is
# EACP_<NAME_IN_CAPITALS>, so ReloadFixtureA is EACP_RELOAD_FIXTURE_A.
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

add_subdirectory(Process)
