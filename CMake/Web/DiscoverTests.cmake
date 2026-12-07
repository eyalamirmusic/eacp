# Registers one ctest entry per case group of a web suite, each running
# `<node> <suite>.js --test-group <group>`, or `<run_prefix> --test-group
# <group>` where the suite runs in a page (run_prefix is then its headless
# launch command). A group named in case_groups is registered one entry per
# case instead, `<group>/<case>` running `--test <group>/<case>`, so a CI lane
# can leave out one case rather than the group. Included by the script
# eacp_web_discover_tests generates, which sets target, node, executable,
# fixture, fixture_groups, case_groups, run_prefix, cmake_command and
# discover_script.
#
# A suite whose cases cannot be listed - not built, a crash, nothing listed -
# is one failing entry, <target>.discovery, rather than a quiet zero: that
# entry runs this file with -P and EACP_WEB_DISCOVERY_FAILURE, which fails
# with the reason.

if (DEFINED EACP_WEB_DISCOVERY_FAILURE)
    message(FATAL_ERROR "${EACP_WEB_DISCOVERY_FAILURE}")
endif ()

unset(failure)

if (NOT EXISTS "${executable}")
    set(failure "${target} is not built: ${executable}")
else ()
    execute_process(
            COMMAND ${node} "${executable}" --list-tests
            OUTPUT_VARIABLE listed
            ERROR_VARIABLE errors
            RESULT_VARIABLE result
            OUTPUT_STRIP_TRAILING_WHITESPACE)

    if (NOT result EQUAL 0)
        string(SUBSTRING "${errors}" 0 2000 errors)
        set(failure "${target} --list-tests failed (${result}): ${errors}")
    elseif (listed STREQUAL "")
        set(failure "${target} --list-tests listed no cases")
    endif ()
endif ()

if (DEFINED failure)
    string(REPLACE ";" "," failure "${failure}")
    add_test("${target}.discovery" "${cmake_command}"
            "-DEACP_WEB_DISCOVERY_FAILURE=${failure}" -P "${discover_script}")
    return()
endif ()

string(REPLACE "\n" ";" names "${listed}")
set(entries "")

foreach (name IN LISTS names)
    string(REGEX REPLACE "/.*" "" group "${name}")

    if (group IN_LIST case_groups)
        list(APPEND entries "${name}")
    else ()
        list(APPEND entries "${group}")
    endif ()
endforeach ()

list(REMOVE_DUPLICATES entries)

foreach (entry IN LISTS entries)
    string(REGEX REPLACE "/.*" "" group "${entry}")
    set(filter --test-group "${entry}")

    if (NOT entry STREQUAL group)
        set(filter --test "${entry}")
    endif ()

    if (run_prefix STREQUAL "")
        add_test("${entry}" ${node} "${executable}" ${filter})
    else ()
        add_test("${entry}" ${run_prefix} ${filter})
    endif ()

    if (NOT fixture STREQUAL "" AND group MATCHES "${fixture_groups}")
        set_tests_properties("${entry}" PROPERTIES FIXTURES_REQUIRED "${fixture}")
    endif ()
endforeach ()
