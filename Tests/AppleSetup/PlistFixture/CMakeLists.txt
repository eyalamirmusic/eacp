# An app that adds Info.plist entries the way a consumer would, configured by
# CheckPlistEntries.cmake for macOS and for iOS. FIXTURE_CASE picks one of the
# malformed calls, each of which must stop the configure. Everything under test
# happens at configure time, so no compiler is probed: the app only names C as
# its link language for the generator.
cmake_minimum_required(VERSION 3.31)

project(EacpPlistFixture LANGUAGES NONE)

list(APPEND CMAKE_MODULE_PATH "${EACP_CMAKE_DIR}")
include(TargetSetup)

eacp_add_app(PlistApp Main.c
        ORIENTATION portrait landscape
        IPAD_ORIENTATION all
        DEVICE_FAMILY ipad iphone)
set_target_properties(PlistApp PROPERTIES MACOSX_BUNDLE TRUE LINKER_LANGUAGE C)

eacp_add_plist_entries(PlistApp
        FixtureString "Plain & simple"
        FixtureTrue TRUE
        FixtureFalse FALSE
        FixtureStrings "a;b"
        UIBackgroundModes ARRAY audio
        FixtureEmptyArray ARRAY ""
        FixtureInteger INTEGER 7
        FixtureIntegers INTEGER "3;-4"
        FixtureIntegerArray INTEGER ARRAY 5)

if (FIXTURE_CASE STREQUAL "NotAnInteger")
    eacp_add_plist_entries(PlistApp FixtureBad INTEGER "1;two")
elseif (FIXTURE_CASE STREQUAL "NoValue")
    eacp_add_plist_entries(PlistApp FixtureString "x" FixtureBad ARRAY)
elseif (FIXTURE_CASE STREQUAL "BadOrientation")
    eacp_add_app(BadApp Main.c ORIENTATION portrait sideways)
elseif (FIXTURE_CASE STREQUAL "BadDeviceFamily")
    eacp_add_app(BadApp Main.c DEVICE_FAMILY iphone watch)
endif ()
