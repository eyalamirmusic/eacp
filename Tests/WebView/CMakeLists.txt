nano_add_executable(ScriptHostTests
        SOURCES ScriptHostTests.cpp
        TARGETS eacp-webview-bridge)

if (TARGET eacp-webkit-protocol)
    nano_add_executable(WebEngineProtocolTests
            SOURCES WebEngineProtocolTests-Linux.cpp
            TARGETS eacp-webkit-protocol)
endif ()

if (NOT EACP_HAS_WEBVIEW)
    return ()
endif ()

# No live WebView here, so none of eacp-webview-test-main's one-process-at-a-time
# lock: under ctest -j these groups would otherwise queue behind every live one.
set(webview_unit_test_sources
        AsyncBridgeTests.cpp
        FileProviderTests.cpp
        MessageOriginPolicyTests.cpp
        SnapshotDeadlineTests.cpp
        StreamingRangeTests.cpp)

if (WIN32)
    list(APPEND webview_unit_test_sources FileDragTests-Windows.cpp)
endif ()

nano_add_executable(WebViewUnitTests
        SOURCES ${webview_unit_test_sources}
        TARGETS eacp-webview)

if (TARGET eacp-webview-test-main)
    set(webview_test_sources
            CommandDispatchTests.cpp
            OffscreenAnimationTests.cpp
            RenderToImageAsyncTests.cpp
            StreamingPumpTests.cpp
            UserAgentTests.cpp
            WebViewAffordanceTests.cpp
            WebViewCallTests.cpp
            WindowControlTests.cpp
            WindowDragTests.cpp)

    list(APPEND webview_test_sources MessageOriginTests.cpp)

    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "wpe")
        list(APPEND webview_test_sources WpeFrameTests-Linux.cpp)

        set_source_files_properties(WpeFrameTests-Linux.cpp
                PROPERTIES SKIP_UNITY_BUILD_INCLUSION ON)
    endif ()

    if (APPLE)
        list(APPEND webview_test_sources
                ContentProcessTerminationTests.cpp
                KeyForwardingTests.mm
                KillContentProcess-Apple.mm)
    endif ()

    if (WIN32)
        list(APPEND webview_test_sources
                ContentProcessTerminationTests.cpp
                KeyForwardingTests-Windows.cpp
                KillContentProcess-Windows.cpp)
    endif ()

    set(webview_test_scripts
            Scripts/animated-background.js
            Scripts/animation-page.js
            Scripts/call-page.js
            Scripts/command-dispatch.js
            Scripts/frame-loaded.js
            Scripts/key-forwarding.js
            Scripts/number-probe.js
            Scripts/origin-probe.js
            Scripts/page-probes.js
            Scripts/ready.js
            Scripts/ready-after-timeout.js
            Scripts/ready-after-two-frames.js
            Scripts/streaming-page.js
            Scripts/user-agent-page.js
            Scripts/window-control-probe.js)

    add_executable(WebViewTests ${webview_test_sources})
    target_link_libraries(WebViewTests PRIVATE
            eacp-webview
            eacp-webview-test-main)

    res_embed_add(WebViewTests
            FILES     ${webview_test_scripts}
            NAMESPACE WebViewTestScripts
            CATEGORY  WebViewTests)

    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "wpe")
        target_link_libraries(WebViewTests PRIVATE eacp-wpe)
    endif ()

    if (WIN32)
        find_package(WebView2 REQUIRED)
        target_link_libraries(WebViewTests PRIVATE WebView2::WebView2)
    endif ()

    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "gtk")
        eacp_discover_webview_tests(WebViewTests LOCKS eacp-linux-display)

        set(webview_tests_display_file
                "${CMAKE_CURRENT_BINARY_DIR}/WebViewTestsDisplay.cmake")

        file(WRITE "${webview_tests_display_file}"
                "set_tests_properties(\${WebViewTests_TESTS} PROPERTIES\n"
                "        LABELS webview-x11)\n")

        set_property(DIRECTORY APPEND PROPERTY
                TEST_INCLUDE_FILES "${webview_tests_display_file}")
    else ()
        eacp_discover_webview_tests(WebViewTests)
    endif ()

    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "gtk" AND NOT CMAKE_CROSSCOMPILING)
        nano_add_executable(WebViewGtkTests
                NO_MAIN
                SOURCES WebViewGtkTests-Linux.cpp
                TARGETS eacp-webview eacp-x11)

        res_embed_add(WebViewGtkTests
                FILES     ${webview_test_scripts}
                NAMESPACE WebViewTestScripts
                CATEGORY  WebViewTests)

        include(FindPkgConfig)
        pkg_check_modules(EACP_WEBVIEW_XTEST IMPORTED_TARGET xcb-xtest)

        if (EACP_WEBVIEW_XTEST_FOUND)
            target_link_libraries(WebViewGtkTests PRIVATE PkgConfig::EACP_WEBVIEW_XTEST)
            target_compile_definitions(WebViewGtkTests PRIVATE EACP_HAS_XTEST=1)
        endif ()

        set(webview_gtk_lock_file
                "${CMAKE_CURRENT_BINARY_DIR}/WebViewGtkSerialisation.cmake")

        file(WRITE "${webview_gtk_lock_file}"
                "set_tests_properties(WebViewGtk PROPERTIES\n"
                "        LABELS webview-x11\n"
                "        RESOURCE_LOCK eacp-linux-display)\n")

        set_property(DIRECTORY APPEND PROPERTY
                TEST_INCLUDE_FILES "${webview_gtk_lock_file}")
    endif ()

    if (LINUX AND EACP_LINUX_WEBVIEW STREQUAL "wpe" AND NOT CMAKE_CROSSCOMPILING)
        nano_add_executable(WebViewPresentTests
                NO_MAIN
                SOURCES WebViewPresentTests-Linux.cpp
                TARGETS eacp-webview eacp-gpu)

        res_embed_add(WebViewPresentTests
                FILES     ${webview_test_scripts}
                NAMESPACE WebViewTestScripts
                CATEGORY  WebViewTests)

        set(webview_present_lock_file
                "${CMAKE_CURRENT_BINARY_DIR}/WebViewPresentSerialisation.cmake")

        file(WRITE "${webview_present_lock_file}"
                "set_tests_properties(WebViewPresent PROPERTIES\n"
                "        RESOURCE_LOCK eacp-linux-display)\n")

        set_property(DIRECTORY APPEND PROPERTY
                TEST_INCLUDE_FILES "${webview_present_lock_file}")
    endif ()
endif ()
