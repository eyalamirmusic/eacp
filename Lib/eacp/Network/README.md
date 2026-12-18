# Network

HTTP, WebSocket, `OnlineResource`, UDP and `NetworkInterfaces` are described
in `Docs/Architecture.md`, "Network/ - HTTP and WebSocket abstraction". This
file covers the sockets and RPC layers.

## TCP

`TCP::Connection::connect(address, timeouts)` opens a stream or throws
`TCP::Error`; a send or receive past `Timeouts::io` throws `TCP::TimeoutError`,
so a quiet peer can be told apart from a broken connection. `receiveUntil`
keeps any bytes read past the delimiter for the next call. `setIoTimeout`
re-arms the timeout on an open stream: a server can read a request under a
short one and let the reply block for as long as the peer takes.

`TCP::Listener::bind(port, timeouts, bindTo)` listens; `accept()` returns a
`Connection` that inherits `timeouts.io`. A server's accept thread is stopped
with `interrupt()`, then joined, then the listener destroyed. Binding
`BindInterface::any` serves other machines, which a host firewall may ask
the user to approve.

## UDP

`UDP::Socket` is the datagram counterpart of `TCP::Connection`: move-only,
`bind(port, options)` or throw. `resolve()` looks a host up once so
`sendTo(ResolvedAddress, …)` skips the resolver per datagram; a
`ResolvedAddress` is plain bytes and can key a peer table. `tryReceive()`
never blocks and suits a loop polling each tick; the `Span<char>` form
allocates nothing.

`UDP::AsyncSocket` owns a reader thread and delivers each datagram to
`onDatagram` on the main thread, as `IPC::Messenger` does for a `Channel`.
Assign the callbacks right after construction: nothing is delivered before
the event loop ticks. Its destructor wakes and joins the reader.

## RPC

A `Miro::Bridge` of typed handlers can be served over three wires with the
same envelope: the WebView bridge, HTTP and IPC. Handlers are synchronous
C++ functions; `Rpc::CommandExecution` picks where they run:
`MainThreadDeferred` (default, a later main-thread tick) or `WorkerThread`
(concurrent with the main thread, so the handler must be thread-safe).
Replies are always delivered on the main thread.

- HTTP: `HTTP::Rpc::Server` mounts the bridge on an `HTTP::Server` as one POST
  endpoint (`/rpc` by default). A request is `{ "command", "payload" }`; a
  success is `{ "result": … }`, an error the handler's status (404 for an
  unknown command) with `{ "error": "…" }`. `HTTP::Rpc::Client` posts the same
  envelope and throws `HTTP::Error`; `asInvoker()` drives a client generated
  by `Miro::Cpp::formatClientHeader`.
- IPC: `IPC::RpcServer` claims a channel name and serves every client that
  dials in; each bridge `emit` reaches all of them as an event.
  `IPC::RpcClient` can call right after construction (calls queue until the
  connection lands); `call<Res>(command, request)` is typed through Miro,
  and `on<T>(event, handler)` subscribes to events. Both are main-thread
  objects.
