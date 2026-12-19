# Writes <OUTPUT_NAME>.ts (default react) and hooks.ts into OUTPUT_DIR, for the
# <BASENAME>.bridge module (default schema).
function(eacp_webview_generate_react_hooks)
    cmake_parse_arguments(ARG "" "OUTPUT_DIR;OUTPUT_NAME;BASENAME" "" ${ARGN})

    if (NOT ARG_OUTPUT_DIR)
        message(FATAL_ERROR
                "eacp_webview_generate_react_hooks: OUTPUT_DIR is required")
    endif ()
    if (NOT ARG_OUTPUT_NAME)
        set(ARG_OUTPUT_NAME "react")
    endif ()
    if (NOT ARG_BASENAME)
        set(ARG_BASENAME "schema")
    endif ()

    set(BASENAME "${ARG_BASENAME}")
    set(stagedReact "${CMAKE_CURRENT_BINARY_DIR}/eacp-webview-gen/${ARG_OUTPUT_NAME}.ts")
    configure_file(
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../WebView/Resources/EacpReact.ts.template"
            "${stagedReact}"
            @ONLY
            NEWLINE_STYLE LF)
    eacp_webview_publish_generated(
            "${stagedReact}" "${ARG_OUTPUT_DIR}/${ARG_OUTPUT_NAME}.ts")

    set(stagedHooks "${CMAKE_CURRENT_BINARY_DIR}/eacp-webview-gen/hooks.ts")
    configure_file(
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../WebView/Resources/EacpHooks.ts.template"
            "${stagedHooks}"
            @ONLY
            NEWLINE_STYLE LF)
    eacp_webview_publish_generated("${stagedHooks}" "${ARG_OUTPUT_DIR}/hooks.ts")
endfunction()
