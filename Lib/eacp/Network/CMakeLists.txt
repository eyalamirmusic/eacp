add_library(eacp-network STATIC)

target_sources(eacp-network PRIVATE
        HTTP/Http.cpp
        HTTP/HttpProtocol.cpp
        HTTP/HttpStream.cpp
        OnlineResource/OnlineResource.cpp
        OnlineResource/OnlineResources.cpp
        WebSocket/Protocol.cpp
        WebSocket/WebSocket.cpp)

if (EACP_HAS_THREADS)
    target_sources(eacp-network PRIVATE
            HTTP/HttpAsync.cpp
            HTTP/HttpParallel.cpp
            OnlineResource/OnlineResource-Threaded.cpp)
endif ()

if (EACP_HAS_SOCKETS)
    target_sources(eacp-network PRIVATE
            HTTPServer/HttpServer.cpp
            HTTPServer/HttpServerDispatcher.cpp
            HTTPServer/ResponseBuilders.cpp
            HTTPServer/StreamingBody.cpp
            Interfaces/NetworkInterfaces.cpp
            IPC/Channel.cpp
            IPC/Lock.cpp
            IPC/Messenger.cpp
            IPC/Names.cpp
            TCP/Connection.cpp
            TCP/Listener.cpp
            UDP/AsyncSocket.cpp
            UDP/Socket.cpp
            WebSocket/Server.cpp)
endif ()

target_link_libraries(eacp-network PUBLIC eacp-core PRIVATE ESIMD)

target_compile_definitions(eacp-network PRIVATE
        EACP_VERSION_STRING="${eacp_VERSION}")

if (EACP_HAS_SOCKETS)
    target_compile_definitions(eacp-network PUBLIC EACP_HAS_SOCKETS=1)
else ()
    target_compile_definitions(eacp-network PUBLIC EACP_HAS_SOCKETS=0)
endif ()

if (APPLE)
    target_sources(eacp-network PRIVATE
            HTTP/Http.mm
            HTTPServer/HttpServer.mm
            Interfaces/NetworkInterfaces-Posix.cpp
            IPC/Channel-Apple.cpp
            IPC/Channel-Posix.cpp
            IPC/Lock-Posix.cpp
            TCP/Connection-Posix.cpp
            UDP/Socket-Posix.cpp
            WebSocket/WebSocket.mm)
    target_link_libraries(eacp-network PRIVATE
            "-framework Foundation"
            "-framework CoreFoundation"
            "-framework Network")
elseif (WIN32)
    target_sources(eacp-network PRIVATE
            HTTP/Http-Windows.cpp
            HTTPServer/HttpServer-Threaded.cpp
            Interfaces/NetworkInterfaces-Windows.cpp
            IPC/Channel-Windows.cpp
            IPC/Lock-Windows.cpp
            TCP/Connection-Windows.cpp
            UDP/Socket-Windows.cpp
            WebSocket/WebSocket-Windows.cpp)
    target_link_libraries(eacp-network PRIVATE
            winhttp ws2_32 iphlpapi advapi32)
elseif (ANDROID)
    target_sources(eacp-network PRIVATE
            HTTP/Http-Android.cpp
            HTTP/HttpStreamWhole.cpp
            HTTPServer/HttpServer-Threaded.cpp
            Interfaces/NetworkInterfaces-Posix.cpp
            IPC/Channel-Linux.cpp
            IPC/Channel-Posix.cpp
            IPC/Lock-Posix.cpp
            TCP/Connection-Posix.cpp
            UDP/Socket-Posix.cpp
            WebSocket/WebSocket-Android.cpp)
elseif (EMSCRIPTEN)
    target_sources(eacp-network PRIVATE
            HTTP/Http-Web.cpp
            HTTP/HttpAsync-Web.cpp
            OnlineResource/OnlineResource-Web.cpp
            WebSocket/WebSocket-Web.cpp)

    foreach (library HTTP/Http-Web.js WebSocket/WebSocket-Web.js)
        set(web_library "${CMAKE_CURRENT_SOURCE_DIR}/${library}")
        target_link_options(eacp-network INTERFACE
                "SHELL:--js-library \"${web_library}\"")
        set_property(TARGET eacp-network APPEND PROPERTY
                INTERFACE_LINK_DEPENDS "${web_library}")
    endforeach ()
elseif (UNIX AND NOT APPLE)
    target_sources(eacp-network PRIVATE
            HTTP/Http-Linux.cpp
            HTTPServer/HttpServer-Threaded.cpp
            Interfaces/NetworkInterfaces-Posix.cpp
            IPC/Channel-Linux.cpp
            IPC/Channel-Posix.cpp
            IPC/Lock-Posix.cpp
            TCP/Connection-Posix.cpp
            UDP/Socket-Posix.cpp
            WebSocket/WebSocket-Linux.cpp)
    find_package(CURL ${EACP_FIND_QUIET} REQUIRED)
    target_link_libraries(eacp-network PRIVATE CURL::libcurl)
endif ()

set_default_target_setting(eacp-network)
eacp_enable_unity_build(eacp-network)
add_ide_sources(eacp-network)

if (EACP_HAS_SOCKETS)
    add_library(eacp-network-json STATIC)

    target_sources(eacp-network-json PRIVATE
            HTTPServer/Json.cpp)

    target_link_libraries(eacp-network-json PUBLIC eacp-network Miro)

    set_default_target_setting(eacp-network-json)
    eacp_enable_unity_build(eacp-network-json)
    add_ide_sources(eacp-network-json)
endif ()

add_library(eacp-network-rpc STATIC)

target_sources(eacp-network-rpc PRIVATE
        Rpc/AsyncCommand.cpp)

if (EACP_HAS_SOCKETS)
    target_sources(eacp-network-rpc PRIVATE
            HTTPRpc/RpcServer.cpp
            HTTPRpc/RpcClient.cpp
            IPCRpc/RpcServer.cpp
            IPCRpc/RpcClient.cpp)
endif ()

target_link_libraries(eacp-network-rpc PUBLIC eacp-network Miro)

set_default_target_setting(eacp-network-rpc)
eacp_enable_unity_build(eacp-network-rpc)
add_ide_sources(eacp-network-rpc)
