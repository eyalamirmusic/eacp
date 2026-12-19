# With APP_HEADER, also builds a STATIC ${TARGET}_app that eacp_add_webview_test
# links. LINK_LIBRARIES also reach the schema codegen tool.
function(eacp_add_webview_app TARGET)
    set(options REACT PLUGIN LIBRARY_ONLY)
    set(oneValueArgs WEB_DIR BUNDLE_ID BUNDLE_NAME NAMESPACE CATEGORY SCHEMA_NAME
            PACKAGE_MANAGER APP_HEADER)
    set(multiValueArgs SOURCES COMMAND_SOURCES SCHEMA_FORMATS API API_HEADER
            LINK_LIBRARIES)
    cmake_parse_arguments(ARG "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})

    if (ARG_LIBRARY_ONLY)
        if (NOT ARG_APP_HEADER)
            message(FATAL_ERROR "eacp_add_webview_app(${TARGET}): LIBRARY_ONLY "
                    "needs APP_HEADER")
        endif ()
        if (ARG_PLUGIN)
            message(FATAL_ERROR "eacp_add_webview_app(${TARGET}): LIBRARY_ONLY "
                    "and PLUGIN are mutually exclusive")
        endif ()
    elseif (NOT ARG_SOURCES)
        message(FATAL_ERROR "eacp_add_webview_app(${TARGET}): SOURCES is required")
    endif ()
    if (ARG_COMMAND_SOURCES AND ARG_API)
        message(FATAL_ERROR
                "eacp_add_webview_app(${TARGET}): COMMAND_SOURCES and API "
                "are mutually exclusive")
    endif ()
    if (ARG_API AND NOT ARG_API_HEADER)
        message(FATAL_ERROR
                "eacp_add_webview_app(${TARGET}): API_HEADER is required "
                "when API is set")
    endif ()
    if (NOT ARG_WEB_DIR)
        message(FATAL_ERROR "eacp_add_webview_app(${TARGET}): WEB_DIR is required")
    endif ()
    set(MAKES_EXECUTABLE ON)
    if (ARG_PLUGIN OR ARG_LIBRARY_ONLY)
        set(MAKES_EXECUTABLE OFF)
    endif ()
    if (NOT ARG_BUNDLE_ID AND MAKES_EXECUTABLE)
        message(FATAL_ERROR "eacp_add_webview_app(${TARGET}): BUNDLE_ID is required")
    endif ()
    if (NOT ARG_BUNDLE_NAME AND MAKES_EXECUTABLE)
        message(FATAL_ERROR "eacp_add_webview_app(${TARGET}): BUNDLE_NAME is required")
    endif ()
    if (NOT ARG_NAMESPACE)
        set(ARG_NAMESPACE "WebResources")
    endif ()
    if (NOT ARG_CATEGORY)
        set(ARG_CATEGORY "WebApp")
    endif ()
    if (NOT ARG_SCHEMA_NAME)
        set(ARG_SCHEMA_NAME "schema")
    endif ()
    if (NOT ARG_SCHEMA_FORMATS)
        set(ARG_SCHEMA_FORMATS ts backend ts-server bridge events)
        if (ARG_REACT)
            list(APPEND ARG_SCHEMA_FORMATS hooks)
        endif ()
    endif ()

    set(TS_GENERATED_DIR "${ARG_WEB_DIR}/src/generated")
    set(CPP_GENERATED_DIR "${CMAKE_CURRENT_BINARY_DIR}/${TARGET}-cpp-generated")

    if (ARG_APP_HEADER)
        set(APP_LIB_TARGET "${TARGET}_app")
        add_library(${APP_LIB_TARGET} STATIC)
        target_link_libraries(${APP_LIB_TARGET} PUBLIC
                eacp-webview eacp-network-rpc)
        target_include_directories(${APP_LIB_TARGET} PUBLIC
                ${CMAKE_CURRENT_SOURCE_DIR})

        target_sources(${APP_LIB_TARGET} PRIVATE ${ARG_APP_HEADER})
        set_source_files_properties(${ARG_APP_HEADER} PROPERTIES
                HEADER_FILE_ONLY TRUE)

        if (ARG_PLUGIN)
            eacp_add_plugin(${TARGET} ${ARG_SOURCES})
            set_target_properties(${APP_LIB_TARGET} PROPERTIES
                    POSITION_INDEPENDENT_CODE ON)
        elseif (NOT ARG_LIBRARY_ONLY)
            add_executable(${TARGET} ${ARG_SOURCES})
        endif ()
        if (NOT ARG_LIBRARY_ONLY)
            target_link_libraries(${TARGET} PRIVATE ${APP_LIB_TARGET})
        endif ()
    else ()
        set(APP_LIB_TARGET "${TARGET}")
        if (ARG_PLUGIN)
            eacp_add_plugin(${TARGET} ${ARG_SOURCES})
        else ()
            add_executable(${TARGET} ${ARG_SOURCES})
        endif ()
        target_link_libraries(${TARGET} PRIVATE eacp-webview eacp-network-rpc)
    endif ()

    if (ARG_LINK_LIBRARIES)
        if (ARG_APP_HEADER)
            target_link_libraries(${APP_LIB_TARGET} PUBLIC ${ARG_LINK_LIBRARIES})
        else ()
            target_link_libraries(${APP_LIB_TARGET} PRIVATE ${ARG_LINK_LIBRARIES})
        endif ()
    endif ()

    if (ARG_COMMAND_SOURCES OR ARG_API)
        if (ARG_API)
            miro_export(${TARGET}Schema
                    API ${ARG_API}
                    API_HEADER ${ARG_API_HEADER}
                    OUTPUT_DIR ${TS_GENERATED_DIR}
                    OUTPUT_NAME ${ARG_SCHEMA_NAME}
                    FORMATS ${ARG_SCHEMA_FORMATS})
        else ()
            miro_export(${TARGET}Schema
                    SOURCES ${ARG_COMMAND_SOURCES}
                    OUTPUT_DIR ${TS_GENERATED_DIR}
                    OUTPUT_NAME ${ARG_SCHEMA_NAME}
                    FORMATS ${ARG_SCHEMA_FORMATS})
        endif ()

        miro_export_emit(${TARGET}Schema
                OUTPUT_DIR ${CPP_GENERATED_DIR}
                OUTPUT_NAME ${ARG_SCHEMA_NAME}
                FORMATS cpp-miro cpp-client)

        eacp_webview_generate_backend(
                OUTPUT_DIR ${TS_GENERATED_DIR}
                BASENAME ${ARG_SCHEMA_NAME})

        eacp_webview_generate_mock(
                OUTPUT_DIR ${TS_GENERATED_DIR}
                BASENAME ${ARG_SCHEMA_NAME})

        if (ARG_COMMAND_SOURCES)
            eacp_target_uses_schema(${APP_LIB_TARGET} ${TARGET}Schema HANDLERS)
        else ()
            eacp_target_uses_schema(${APP_LIB_TARGET} ${TARGET}Schema)
        endif ()
        if (ARG_APP_HEADER)
            target_link_libraries(${APP_LIB_TARGET} PUBLIC ${TARGET}Schema)
        endif ()

        if (TARGET ${TARGET}Schema_Codegen)
            target_link_libraries(${TARGET}Schema_Codegen PRIVATE eacp-core)
            if (TARGET eacp-webview-codegen)
                target_link_libraries(${TARGET}Schema_Codegen PRIVATE
                        eacp-webview-codegen)
            endif ()
            if (ARG_LINK_LIBRARIES)
                target_link_libraries(${TARGET}Schema_Codegen PRIVATE
                        ${ARG_LINK_LIBRARIES})
            endif ()

            set_target_properties(${TARGET}Schema_Codegen PROPERTIES
                    XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO)
        endif ()
    endif ()

    if (ARG_REACT)
        eacp_webview_generate_react_hooks(
                OUTPUT_DIR ${TS_GENERATED_DIR}
                BASENAME ${ARG_SCHEMA_NAME})
    endif ()

    set(VITE_ARGS
            SOURCE_DIR ${ARG_WEB_DIR}
            NAMESPACE ${ARG_NAMESPACE}
            CATEGORY ${ARG_CATEGORY})
    if (ARG_PACKAGE_MANAGER)
        list(APPEND VITE_ARGS PACKAGE_MANAGER ${ARG_PACKAGE_MANAGER})
    endif ()

    if (TARGET ${TARGET}Schema_Codegen)
        list(APPEND VITE_ARGS DEPENDS ${TARGET}Schema_Codegen)
    endif ()

    eacp_webview_add_vite(${APP_LIB_TARGET} ${VITE_ARGS})

    if (MAKES_EXECUTABLE)
        set_target_properties(${TARGET} PROPERTIES
                MACOSX_BUNDLE TRUE
                MACOSX_BUNDLE_BUNDLE_NAME "${ARG_BUNDLE_NAME}"
                MACOSX_BUNDLE_GUI_IDENTIFIER ${ARG_BUNDLE_ID}
                XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER ${ARG_BUNDLE_ID})

        eacp_set_gui_subsystem(${TARGET})

        set_default_target_setting(${TARGET})
    endif ()
    if (ARG_APP_HEADER)
        set_default_target_setting(${APP_LIB_TARGET})
    endif ()
endfunction()
