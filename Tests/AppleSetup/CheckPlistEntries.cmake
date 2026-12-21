# Configures PlistFixture/ for macOS and for iOS (with the Xcode generator,
# whose project it also reads) and reads the Info.plist template eacp writes for its app back through plutil:
# each eacp_add_plist_entries value has the type it asked for (a one-item
# ARRAY stays an array, INTEGER is an integer), eacp_add_app's ORIENTATION,
# IPAD_ORIENTATION and DEVICE_FAMILY give the iOS keys and nothing on macOS,
# and each malformed call stops the configure with its error. SCENARIO picks
# one check, so each is a ctest entry of its own: macOS, iOS or a malformed
# call (NotAnInteger, NoValue, BadOrientation, BadDeviceFamily).
#
#   cmake -DEACP_CMAKE_DIR=<eacp>/CMake -DFIXTURE_DIR=<this dir>/PlistFixture
#         -DWORK_DIR=<scratch dir> -DSCENARIO=<scenario>
#         [-DHOST_GENERATOR=<generator> [-DHOST_MAKE_PROGRAM=<path>]]
#         -P CheckPlistEntries.cmake

foreach (var EACP_CMAKE_DIR FIXTURE_DIR WORK_DIR SCENARIO)
    if (NOT ${var})
        message(FATAL_ERROR "${var} is required")
    endif ()
endforeach ()

find_program(PLUTIL plutil REQUIRED)
set(failures 0)

function(fail message)
    message(SEND_ERROR "${message}")
    math(EXPR failures "${failures} + 1")
    set(failures ${failures} PARENT_SCOPE)
endfunction()

# configure(<name> XCODE|HOST <rc_var> <output_var> [configure args...]):
# HOST is the generator HOST_GENERATOR names (with HOST_MAKE_PROGRAM), for a
# scenario that reads no Xcode project; under Xcode a macOS configure looks up
# the SDK, which takes most of a second.
function(configure name generator rc_var output_var)
    set(build_dir "${WORK_DIR}/${name}")
    file(REMOVE_RECURSE "${build_dir}")

    set(generator_args -G Xcode)

    if (generator STREQUAL "HOST" AND HOST_GENERATOR)
        set(generator_args -G "${HOST_GENERATOR}")

        if (HOST_MAKE_PROGRAM)
            list(APPEND generator_args "-DCMAKE_MAKE_PROGRAM=${HOST_MAKE_PROGRAM}")
        endif ()
    endif ()

    execute_process(
            COMMAND "${CMAKE_COMMAND}" ${generator_args}
            -S "${FIXTURE_DIR}" -B "${build_dir}"
            "-DEACP_CMAKE_DIR=${EACP_CMAKE_DIR}"
            ${ARGN}
            RESULT_VARIABLE rc
            OUTPUT_VARIABLE out
            ERROR_VARIABLE out)

    set(${rc_var} ${rc} PARENT_SCOPE)
    set(${output_var} "${out}" PARENT_SCOPE)
endfunction()

# plutil(<out_var> <args>...): its output, or ABSENT if it fails.
function(plutil out_var)
    execute_process(
            COMMAND "${PLUTIL}" ${ARGN}
            RESULT_VARIABLE rc
            OUTPUT_VARIABLE out
            ERROR_VARIABLE error
            OUTPUT_STRIP_TRAILING_WHITESPACE)

    if (NOT rc EQUAL 0)
        set(out ABSENT)
    endif ()

    set(${out_var} "${out}" PARENT_SCOPE)
endfunction()

# expect(<name> <plist> <key path> <expected>): the value at the key path is
# "<plutil type> <value>", the value in JSON for an array and as it is for
# anything else ("integer 7", "array [1,2]"); ABSENT means no such key.
function(expect name plist key expected)
    plutil(type -type "${key}" "${plist}")

    if (type STREQUAL "ABSENT")
        set(value ABSENT)
    elseif (type MATCHES "^(array|dictionary)$")
        plutil(json -extract "${key}" json -o - "${plist}")
        set(value "${type} ${json}")
    else ()
        plutil(raw -extract "${key}" raw -o - "${plist}")
        set(value "${type} ${raw}")
    endif ()

    if (NOT value STREQUAL expected)
        fail("${name}: ${key} should be ${expected}, the plist has ${value}")
        set(failures ${failures} PARENT_SCOPE)
    else ()
        message(STATUS "${name}: ${key} = ${value}")
    endif ()
endfunction()

# The entries both platforms have. JSON writes an integer and a real alike, so
# an array's items are asked their type one by one.
function(expect_entries name plist)
    expect(${name} "${plist}" FixtureString "string Plain & simple")
    expect(${name} "${plist}" FixtureTrue "bool true")
    expect(${name} "${plist}" FixtureFalse "bool false")
    expect(${name} "${plist}" FixtureStrings [=[array ["a","b"]]=])
    expect(${name} "${plist}" UIBackgroundModes [=[array ["audio"]]=])
    expect(${name} "${plist}" UIBackgroundModes.0 "string audio")
    expect(${name} "${plist}" FixtureEmptyArray [=[array []]=])
    expect(${name} "${plist}" FixtureInteger "integer 7")
    expect(${name} "${plist}" FixtureIntegers [=[array [3,-4]]=])
    expect(${name} "${plist}" FixtureIntegers.0 "integer 3")
    expect(${name} "${plist}" FixtureIntegers.1 "integer -4")
    expect(${name} "${plist}" FixtureIntegerArray [=[array [5]]=])
    expect(${name} "${plist}" FixtureIntegerArray.0 "integer 5")
    set(failures ${failures} PARENT_SCOPE)
endfunction()

set(malformed_errors
        "NotAnInteger|FixtureBad is INTEGER, and 'two' is not an integer"
        "NoValue|FixtureBad has no value"
        "BadOrientation|ORIENTATION is portrait, portrait-upside-down, landscape or all, not 'sideways'"
        "BadDeviceFamily|DEVICE_FAMILY is iphone or ipad, not 'watch'")
list(FILTER malformed_errors INCLUDE REGEX "^${SCENARIO}\\|")

if (SCENARIO STREQUAL "macOS")
    configure(macOS HOST rc out)

    if (NOT rc EQUAL 0)
        message(FATAL_ERROR "macOS: configure failed (${rc})\n${out}")
    endif ()

    set(plist "${WORK_DIR}/macOS/PlistApp-Info.plist.in")
    expect_entries(macOS "${plist}")
    expect(macOS "${plist}" UISupportedInterfaceOrientations ABSENT)
    expect(macOS "${plist}" UIDeviceFamily ABSENT)
elseif (SCENARIO STREQUAL "iOS")
    configure(iOS XCODE rc out -DCMAKE_SYSTEM_NAME=iOS)

    if (NOT rc EQUAL 0)
        message(FATAL_ERROR "iOS: configure failed (${rc})\n${out}")
    endif ()

    set(plist "${WORK_DIR}/iOS/PlistApp-Info.plist.in")
    expect_entries(iOS "${plist}")
    expect(iOS "${plist}" UISupportedInterfaceOrientations
            [=[array ["UIInterfaceOrientationPortrait","UIInterfaceOrientationLandscapeLeft","UIInterfaceOrientationLandscapeRight"]]=])
    expect(iOS "${plist}" UISupportedInterfaceOrientations~ipad
            [=[array ["UIInterfaceOrientationPortrait","UIInterfaceOrientationPortraitUpsideDown","UIInterfaceOrientationLandscapeLeft","UIInterfaceOrientationLandscapeRight"]]=])
    expect(iOS "${plist}" UIDeviceFamily [=[array [1,2]]=])
    expect(iOS "${plist}" UIDeviceFamily.0 "integer 1")
    expect(iOS "${plist}" UIDeviceFamily.1 "integer 2")

    file(READ "${WORK_DIR}/iOS/EacpPlistFixture.xcodeproj/project.pbxproj"
            pbxproj)

    if (NOT pbxproj MATCHES "TARGETED_DEVICE_FAMILY = \"1,2\"")
        fail("iOS: the Xcode project has no TARGETED_DEVICE_FAMILY \"1,2\"")
    endif ()
elseif (malformed_errors)
    # A malformed call: the configure fails, saying why.
    string(REGEX REPLACE "^[^|]*\\|" "" error "${malformed_errors}")
    configure(${SCENARIO} HOST rc out -DFIXTURE_CASE=${SCENARIO})
    string(REGEX REPLACE "[ \t\r\n]+" " " out "${out}")
    string(FIND "${out}" "${error}" at)

    if (rc EQUAL 0 OR at EQUAL -1)
        fail("${SCENARIO}: expected the configure to fail with '${error}'\n${out}")
    else ()
        message(STATUS "${SCENARIO}: fails as it should")
    endif ()
else ()
    message(FATAL_ERROR "No plist scenario named '${SCENARIO}'")
endif ()

if (failures GREATER 0)
    message(FATAL_ERROR "${failures} plist check(s) failed")
endif ()
