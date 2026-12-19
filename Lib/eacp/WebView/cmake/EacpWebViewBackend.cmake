# Writes OUTPUT_DIR/<OUTPUT_NAME>.ts (default backend) at configure time,
# binding the <BASENAME> schema (default schema) to window.eacp.
function(eacp_webview_generate_backend)
    cmake_parse_arguments(ARG ""
            "BASENAME;OUTPUT_DIR;OUTPUT_NAME" "" ${ARGN})

    if (NOT ARG_OUTPUT_DIR)
        message(FATAL_ERROR
                "eacp_webview_generate_backend: OUTPUT_DIR is required")
    endif ()
    if (NOT ARG_BASENAME)
        set(ARG_BASENAME "schema")
    endif ()
    if (NOT ARG_OUTPUT_NAME)
        set(ARG_OUTPUT_NAME "backend")
    endif ()

    set(BASENAME "${ARG_BASENAME}")
    set(staged "${CMAKE_CURRENT_BINARY_DIR}/eacp-webview-gen/${ARG_OUTPUT_NAME}.ts")
    configure_file(
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../WebView/Resources/EacpBackend.ts.template"
            "${staged}"
            @ONLY
            NEWLINE_STYLE LF)
    eacp_webview_publish_generated(
            "${staged}" "${ARG_OUTPUT_DIR}/${ARG_OUTPUT_NAME}.ts")
endfunction()

# Like eacp_webview_generate_backend (default OUTPUT_NAME mock): an in-process
# window.eacp for running the generated client without a host.
function(eacp_webview_generate_mock)
    cmake_parse_arguments(ARG ""
            "BASENAME;OUTPUT_DIR;OUTPUT_NAME" "" ${ARGN})

    if (NOT ARG_OUTPUT_DIR)
        message(FATAL_ERROR
                "eacp_webview_generate_mock: OUTPUT_DIR is required")
    endif ()
    if (NOT ARG_BASENAME)
        set(ARG_BASENAME "schema")
    endif ()
    if (NOT ARG_OUTPUT_NAME)
        set(ARG_OUTPUT_NAME "mock")
    endif ()

    set(BASENAME "${ARG_BASENAME}")
    set(staged "${CMAKE_CURRENT_BINARY_DIR}/eacp-webview-gen/${ARG_OUTPUT_NAME}.ts")
    configure_file(
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../WebView/Resources/EacpMock.ts.template"
            "${staged}"
            @ONLY
            NEWLINE_STYLE LF)
    eacp_webview_publish_generated(
            "${staged}" "${ARG_OUTPUT_DIR}/${ARG_OUTPUT_NAME}.ts")
endfunction()
