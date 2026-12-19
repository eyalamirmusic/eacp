if (NOT ((APPLE AND NOT IOS) OR WIN32 OR LINUX))
    return ()
endif ()

find_package(NanoTest REQUIRED)

add_library(eacp-webview-test STATIC)

target_sources(eacp-webview-test PRIVATE
        AppDriver.cpp
        DomNode.cpp
        TestAgent.cpp
        TestApp.cpp)

target_link_libraries(eacp-webview-test PUBLIC
        eacp-webview eacp-network-rpc NanoTest)

res_embed_add(eacp-webview-test
        FILES     Resources/test-agent.js
        NAMESPACE TestAgent
        CATEGORY  TestAgent)

set_default_target_setting(eacp-webview-test)
eacp_enable_unity_build(eacp-webview-test)
add_ide_sources(eacp-webview-test)

add_library(eacp-webview-test-main STATIC TestMain.cpp)
if (WIN32)
    target_sources(eacp-webview-test-main PRIVATE TestCrashGuard-Windows.cpp)
else ()
    target_sources(eacp-webview-test-main PRIVATE TestCrashGuard-Default.cpp)
endif ()
target_link_libraries(eacp-webview-test-main PUBLIC NanoTest eacp-core)
target_link_libraries(eacp-webview-test-main PRIVATE eacp-network eacp-webview-test)
set_default_target_setting(eacp-webview-test-main)
