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

    nano_discover_tests(${TARGET})
endfunction()
