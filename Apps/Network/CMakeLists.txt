# The network demos, in the example gallery under Network
# (Apps/Gallery/Gallery.cmake), each printing as it goes.

# These block in their body on requests, each waiting in a nested pump.
eacp_add_demo(Http CONSOLE NESTED_PUMP
        SOURCES HTTP/Main.cpp
        LINKS eacp-network
        BUNDLE_ID com.eacp.httprequest
        DISPLAY_NAME "Http Request App"
        DESCRIPTION "One blocking HTTP call of each kind against httpbingo.org.")

eacp_add_demo(BasicHttp CONSOLE NESTED_PUMP
        SOURCES BasicHTTP/Main.cpp
        LINKS eacp-network Miro
        BUNDLE_ID com.eacp.basichttprequest
        DISPLAY_NAME "Basic Http Request App"
        DESCRIPTION "A reflected struct POSTed as JSON ten times to httpbingo.org, echoed back.")

# Servers, raw TCP and UDP, and the RPC transports over them need sockets of our own.
if (EACP_HAS_SOCKETS)
    eacp_add_demo(HttpServer CONSOLE
            SOURCES HttpServer/Main.cpp
            LINKS eacp-network
            BUNDLE_ID com.eacp.httpserver
            DISPLAY_NAME "Http Server App"
            DESCRIPTION "An HTTP server on port 8080 answering each request with what it got.")

    eacp_add_demo(TcpClient CONSOLE
            SOURCES TcpClient/Main.cpp
            LINKS eacp-network
            BUNDLE_ID com.eacp.tcpclient
            DISPLAY_NAME "TCP Client App"
            DESCRIPTION "Sends a line to a TCP echo server (tcpbin.com by default) and prints the reply.")

    eacp_add_demo(TcpServer CONSOLE
            SOURCES TcpServer/Main.cpp
            LINKS eacp-network
            BUNDLE_ID com.eacp.tcpserver
            DISPLAY_NAME "TCP Server App"
            DESCRIPTION "A TCP echo server on port 5050, running until stopped.")

    eacp_add_demo(WebSocketDemo CONSOLE
            SOURCES WebSocketDemo/Main.cpp
            LINKS eacp-network
            BUNDLE_ID com.eacp.websocketdemo
            DISPLAY_NAME "WebSocket Demo App"
            DESCRIPTION "A WebSocket server and client in one process holding a short conversation.")

    eacp_add_demo(UdpDemo CONSOLE
            SOURCES UdpDemo/Main.cpp
            LINKS eacp-network
            BUNDLE_ID com.eacp.udpdemo
            DISPLAY_NAME "UDP Demo App"
            DESCRIPTION "Two UDP sockets playing ping-pong over loopback, or --listen and --send between two copies.")

    if (NOT IOS)
        miro_export(HttpRpcDemoSchema
                API         Api::PingApi
                API_HEADER  HttpRpcDemo/Schema.h
                OUTPUT_DIR  ${CMAKE_CURRENT_SOURCE_DIR}/HttpRpcDemo/generated
                OUTPUT_NAME schema
                FORMATS     ts backend ts-server bridge)

        miro_export_emit(HttpRpcDemoSchema
                OUTPUT_DIR  ${CMAKE_CURRENT_BINARY_DIR}/HttpRpcDemo/cpp-generated
                OUTPUT_NAME schema
                FORMATS     cpp-miro cpp-client)

        # Schema.h's inline ping() reads the clock through eacp::Time.
        if (TARGET HttpRpcDemoSchema_Codegen)
            target_link_libraries(HttpRpcDemoSchema_Codegen PRIVATE eacp-core)
        endif ()

        # The server pulls in the API class through Schema.h alone: PingApi's
        # methods are inline since the codegen executable also ODR-uses them.
        eacp_add_demo(HttpRpcServer CONSOLE
                SOURCES HttpRpcDemo/Server.cpp HttpRpcDemo/Schema.h
                LINKS eacp-network-rpc
                DESCRIPTION "A Miro RPC server answering ping on http://localhost:8088/rpc.")

        eacp_add_demo(HttpRpcClient CONSOLE
                SOURCES HttpRpcDemo/Client.cpp
                LINKS eacp-network-rpc
                DESCRIPTION "Calls ping on the HttpRpcServer demo through the generated client.")

        # The generated client declares PingResponse again, as Schema.h does,
        # so the client stays out of a unity batch with the server.
        set_source_files_properties(HttpRpcDemo/Client.cpp PROPERTIES
                SKIP_UNITY_BUILD_INCLUSION ON)

        foreach (demo HttpRpcServer HttpRpcClient)
            eacp_demo_target(rpc_target ${demo})
            eacp_target_uses_schema(${rpc_target} HttpRpcDemoSchema)
        endforeach ()
    endif ()
endif ()
