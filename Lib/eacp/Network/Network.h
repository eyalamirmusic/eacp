#pragma once

#include <eacp/Core/Core.h>

#include "HTTP/HttpAsync.h"
#include "HTTP/HttpStream.h"
#include "HTTP/HttpProtocol.h"
#include "OnlineResource/OnlineResource.h"
#include "OnlineResource/OnlineResources.h"
#include "WebSocket/WebSocket.h"

#if EACP_HAS_SOCKETS
#include "HTTPServer/HttpServerDispatcher.h"
#include "HTTPServer/ResponseBuilders.h"
#include "Interfaces/NetworkInterfaces.h"
#include "IPC/Channel.h"
#include "IPC/Lock.h"
#include "IPC/Messenger.h"
#include "TCP/Listener.h"
#include "UDP/AsyncSocket.h"
#include "WebSocket/Server.h"
#endif
