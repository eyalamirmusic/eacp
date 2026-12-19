# Lists the ctest entries over SLOW_SECONDS and over LIMIT_SECONDS in the JUnit
# files `ctest --output-junit ctest-<run>.xml` wrote to DIR, as a Markdown table on stdout and
# appended to $GITHUB_STEP_SUMMARY when it is set. Fails when FAIL_OVER_LIMIT
# is true and an entry took longer than LIMIT_SECONDS.
#
#   cmake -DDIR=build [-DSLOW_SECONDS=2] [-DLIMIT_SECONDS=5]
#         [-DFAIL_OVER_LIMIT=ON] -P Scripts/SlowTests.cmake

cmake_minimum_required(VERSION 3.21)

if (NOT DEFINED DIR)
    message(FATAL_ERROR "SlowTests.cmake: pass -DDIR=<directory of JUnit files>")
endif ()

if (NOT DEFINED SLOW_SECONDS)
    set(SLOW_SECONDS 2)
endif ()

if (NOT DEFINED LIMIT_SECONDS)
    set(LIMIT_SECONDS 5)
endif ()

function(sortable_microseconds out seconds)
    string(REGEX MATCH "^([0-9]+)(\\.([0-9]*))?" _ "${seconds}")
    set(whole "${CMAKE_MATCH_1}")
    string(SUBSTRING "${CMAKE_MATCH_3}000000" 0 6 fraction)
    math(EXPR microseconds "${whole} * 1000000 + 1${fraction} - 1000000")
    string(LENGTH "${microseconds}" length)
    math(EXPR padding "16 - ${length}")
    string(REPEAT "0" ${padding} zeros)
    set(${out} "${zeros}${microseconds}" PARENT_SCOPE)
endfunction()

file(GLOB junit_files "${DIR}/ctest-*.xml")
set(rows "")
set(slow_count 0)
set(over_limit_count 0)

foreach (junit_file IN LISTS junit_files)
    get_filename_component(run_name "${junit_file}" NAME_WE)
    string(REGEX REPLACE "^ctest-" "" run_name "${run_name}")
    file(READ "${junit_file}" junit)
    string(REGEX MATCHALL "<testcase [^>]*>" cases "${junit}")

    foreach (case IN LISTS cases)
        if (NOT case MATCHES "name=\"([^\"]*)\"")
            continue()
        endif ()

        set(name "${CMAKE_MATCH_1}")

        if (NOT case MATCHES "time=\"([0-9.]+)\"")
            continue()
        endif ()

        set(seconds "${CMAKE_MATCH_1}")

        if (NOT seconds GREATER SLOW_SECONDS)
            continue()
        endif ()

        math(EXPR slow_count "${slow_count} + 1")
        set(marker "")

        if (seconds GREATER LIMIT_SECONDS)
            math(EXPR over_limit_count "${over_limit_count} + 1")
            set(marker " **over ${LIMIT_SECONDS} s**")
        endif ()

        sortable_microseconds(sort_key "${seconds}")
        list(APPEND rows "${sort_key}| `${name}` | ${seconds}${marker} | ${run_name} |")
    endforeach ()
endforeach ()

list(SORT rows ORDER DESCENDING)
list(LENGTH junit_files file_count)

set(summary "### Tests over ${SLOW_SECONDS} s\n\n")

if (file_count EQUAL 0)
    string(APPEND summary "No ctest JUnit files in `${DIR}`.\n")
elseif (slow_count EQUAL 0)
    string(APPEND summary "None.\n")
else ()
    string(APPEND summary
            "${slow_count} over ${SLOW_SECONDS} s, "
            "${over_limit_count} over ${LIMIT_SECONDS} s.\n\n"
            "| Test | Seconds | Run |\n|---|---|---|\n")

    foreach (row IN LISTS rows)
        string(REGEX REPLACE "^[0-9]+\\|" "|" row "${row}")
        string(APPEND summary "${row}\n")
    endforeach ()
endif ()

message("${summary}")

if (DEFINED ENV{GITHUB_STEP_SUMMARY} AND NOT "$ENV{GITHUB_STEP_SUMMARY}" STREQUAL "")
    file(APPEND "$ENV{GITHUB_STEP_SUMMARY}" "${summary}\n")
endif ()

if (FAIL_OVER_LIMIT AND over_limit_count GREATER 0)
    message(FATAL_ERROR
            "${over_limit_count} test(s) took longer than ${LIMIT_SECONDS} s")
endif ()
