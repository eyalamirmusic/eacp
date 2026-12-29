# Registers one ctest entry per case group of a web suite, each running
# `<node> <suite>.js --test-group <group>`, or `<run_prefix> --test-group
# <group>` where the suite runs in a page (run_prefix is then its headless
# launch command). A group named in case_groups is registered one entry per
# case instead, `<group>/<case>` running `--test <group>/<case>`, so a CI lane
# can leave out one case rather than the group. An entry of a group in
# nightly_groups (EACP_WEB_NIGHTLY_GROUPS; `*` for every group) is labelled
# `nightly`. Included by the script eacp_web_discover_tests generates, which
# sets target, node, executable, listing, fixture, fixture_groups,
# browser_fixture (the shared Chrome's, which a page entry requires),
# case_groups, nightly_groups, run_prefix, cases_matching (when not empty, only
# the cases matching it are registered, one entry each),
# skip_regular_expression, cmake_command and discover_script.
#
# The cases are read from the listing file, which the build writes once the
# suite is linked by running that script with -P and EACP_WEB_WRITE_TEST_LIST
# (a failed listing writes none), so a ctest run starts no node for them; a
# listing older than the suite, or none, has them listed here as before.
#
# A suite whose cases cannot be listed - not built, a crash, nothing listed -
# is one failing entry, <target>.discovery, rather than a quiet zero: that
# entry runs this file with -P and EACP_WEB_DISCOVERY_FAILURE, which fails
# with the reason.

if (DEFINED EACP_WEB_DISCOVERY_FAILURE)
    message(FATAL_ERROR "${EACP_WEB_DISCOVERY_FAILURE}")
endif ()

if (EACP_WEB_WRITE_TEST_LIST)
    file(REMOVE "${listing}")
    execute_process(
            COMMAND ${node} "${executable}" --list-tests
            OUTPUT_VARIABLE listed
            RESULT_VARIABLE result
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE)

    if (result EQUAL 0 AND NOT listed STREQUAL "")
        file(WRITE "${listing}" "${listed}")
    endif ()

    return()
endif ()

unset(failure)

if (NOT EXISTS "${executable}")
    set(failure "${target} is not built: ${executable}")
elseif (EXISTS "${listing}" AND "${listing}" IS_NEWER_THAN "${executable}")
    file(READ "${listing}" listed)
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

string(REPLACE "\n" ";" names "${listed}")

if (NOT cases_matching STREQUAL "")
    list(FILTER names INCLUDE REGEX "${cases_matching}")

    if (NOT DEFINED failure AND NOT names)
        set(failure "${target} has no case matching ${cases_matching}")
    endif ()
endif ()

if (DEFINED failure)
    string(REPLACE ";" "," failure "${failure}")
    add_test("${target}.discovery" "${cmake_command}"
            "-DEACP_WEB_DISCOVERY_FAILURE=${failure}" -P "${discover_script}")
    return()
endif ()

set(entries "")

foreach (name IN LISTS names)
    string(REGEX REPLACE "/.*" "" group "${name}")

    if (group IN_LIST case_groups OR NOT cases_matching STREQUAL "")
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

    set(required "${browser_fixture}")

    if (NOT fixture STREQUAL "" AND group MATCHES "${fixture_groups}")
        list(APPEND required "${fixture}")
    endif ()

    if (required)
        set_tests_properties("${entry}" PROPERTIES FIXTURES_REQUIRED "${required}")
    endif ()

    if (NOT skip_regular_expression STREQUAL "")
        set_tests_properties("${entry}" PROPERTIES
                SKIP_REGULAR_EXPRESSION "${skip_regular_expression}")
    endif ()

    if (nightly_groups STREQUAL "*" OR group IN_LIST nightly_groups)
        set_tests_properties("${entry}" PROPERTIES LABELS nightly)
    endif ()
endforeach ()
