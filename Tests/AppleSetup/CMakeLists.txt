# Configure-time checks of CMake/AppleSetup.cmake: the generated Xcode
# project signs with the development team the project names, and with eacp's
# only when it names none; and the Info.plist entries of CMake/TargetSetup.cmake
# have the types they ask for. Each scenario configures a small fixture, the
# ones that read the generated project with the Xcode generator, so this runs
# only where Xcode is installed. The fixtures enable no language, so no
# compiler is probed and a scenario takes a fraction of a second; each is a
# ctest entry of its own.
find_program(EACP_XCODEBUILD xcodebuild)

if (NOT EACP_XCODEBUILD)
    return()
endif ()

foreach (scenario
        Default DefaultSetupInSubdir EacpVariable CommandLine CommandLineEmpty
        NormalBefore NormalAfter CacheAfter CacheAfterSetupInSubdir)
    add_test(NAME AppleSetup/DevelopmentTeam/${scenario}
            COMMAND "${CMAKE_COMMAND}"
            "-DEACP_CMAKE_DIR=${PROJECT_SOURCE_DIR}/CMake"
            "-DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/Fixture"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/DevelopmentTeam"
            "-DSCENARIO=${scenario}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckDevelopmentTeam.cmake")
endforeach ()

# The Info.plist entries of eacp_add_plist_entries and eacp_add_app, read back
# from the template written for a fixture app on macOS and on iOS, and each
# malformed call's configure error.
foreach (scenario
        macOS iOS NotAnInteger NoValue BadOrientation BadDeviceFamily)
    add_test(NAME AppleSetup/PlistEntries/${scenario}
            COMMAND "${CMAKE_COMMAND}"
            "-DEACP_CMAKE_DIR=${PROJECT_SOURCE_DIR}/CMake"
            "-DFIXTURE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/PlistFixture"
            "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/PlistEntries"
            "-DSCENARIO=${scenario}"
            "-DHOST_GENERATOR=${CMAKE_GENERATOR}"
            "-DHOST_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/CheckPlistEntries.cmake")
endforeach ()
