# nano_discover_tests for an executable linking eacp-webview-test-main. Those
# processes take turns through a system-wide lock; the matching ctest
# RESOURCE_LOCK has ctest hold an entry back until its turn, so the wait for
# the others stays out of the entry's measured time and its timeout. LOCKS
# adds further ctest resource locks.
function(eacp_discover_webview_tests TARGET)
    cmake_parse_arguments(ARG "" "" "LOCKS" ${ARGN})
    set(locks eacp-webview-tests ${ARG_LOCKS})

    nano_discover_tests(${TARGET} PROPERTIES RESOURCE_LOCK "${locks}")
endfunction()

# APP is an eacp_add_webview_app target given APP_HEADER. A no-op where
# eacp-webview-test is not built.
function(eacp_add_webview_test TARGET)
    set(oneValueArgs APP)
    set(multiValueArgs SOURCES)
    cmake_parse_arguments(ARG "" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if (NOT ARG_APP)
        message(FATAL_ERROR
                "eacp_add_webview_test(${TARGET}): APP is required")
    endif ()
    if (NOT ARG_SOURCES)
        message(FATAL_ERROR
                "eacp_add_webview_test(${TARGET}): SOURCES is required")
    endif ()

    if (NOT TARGET eacp-webview-test)
        return ()
    endif ()
    if (NOT TARGET ${ARG_APP}_app)
        message(FATAL_ERROR
                "eacp_add_webview_test(${TARGET}): ${ARG_APP}_app target "
                "does not exist. The APP must be built with library mode "
                "(pass APP_HEADER to eacp_add_webview_app).")
    endif ()

    add_executable(${TARGET} ${ARG_SOURCES})

    target_link_libraries(${TARGET} PRIVATE
            ${ARG_APP}_app
            eacp-webview-test
            eacp-webview-test-main)

    eacp_discover_webview_tests(${TARGET})
endfunction()
