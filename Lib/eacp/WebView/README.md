# WebView

A `View` that hosts the platform's web engine: WKWebView on macOS and iOS,
WebView2 on Windows, WebKitGTK on Linux. A typed bridge connects the page to
C++ commands, calls and state.

Every member of `WebView` and `WebViewBridge`, and every callback, runs on the
main thread.

## Runtime

`WebView::isRuntimeAvailable()` says whether a WebView can be built. It is
always true on macOS and iOS. On Windows it checks for the Microsoft Edge
WebView2 Runtime, which is not on every machine. On Linux it needs
`eacp-webkit-helper` beside the module, an X server, and a window system other
than Wayland. Call it before constructing a WebView to show your own message
instead of a blank view.

## Content

- `loadURL`, `loadHTML(html, baseURL)`.
- `Options::schemes`: a `ResourceProvider` per custom scheme, answering each
  URL with a whole `ResourceResponse`.
- `Options::streamingSchemes`: a `StreamingProvider` per scheme for large
  files. It reports the MIME type and size, and the view serves HTTP `Range`
  requests (200, 206, 416) by pulling chunks through `ResourceReader`, which
  may run off the main thread. `fileStreamProvider(roots)` serves files from
  disk, refusing paths outside `roots`.
- `Options::embedded` (or `embeddedOptions(category)`): serves a ResEmbed
  category on `app://local/`, or the Vite dev server at `devServerURL` when
  `preferDevServer` is set and the server answers within
  `devServerProbeTimeoutMs`.

`pathFromURL` maps a URL to a resource key (no leading slash, query and
fragment removed, `indexFile` for the root); `fileURLToPath` maps it to an
absolute file path.

## Options

| Option | Effect | Platforms |
|---|---|---|
| `debugConsole` | DevTools and the Inspect menu item | all |
| `transparentBackground` | No page background | all |
| `userAgent` | Replaces the User-Agent; empty keeps the platform's | macOS, iOS, Windows |
| `userDataFolderSuffix` | A separate WebView2 data folder, `%LOCALAPPDATA%\<exe>\WebView2-<suffix>` | Windows |
| `statusBar` | WebView2's hover-link URL overlay; off by default | Windows |
| `defaultContextMenu` | The engine's right-click menu | macOS, Windows |
| `loadDeclinedPopupsInline` | See "Popups" | all |
| `trustedOrigins` | See "Trusted origins" | all |
| `ephemeralSession` | In-memory cookies, storage and caches, and a network process that ends with the view | macOS, iOS |
| `acceptFirstMouse` | A click on an inactive window reaches the page | macOS |
| `forwardUnhandledKeys` | See "Keys" | macOS, Windows |
| `promptForMediaCapture` | Ask before a page gets the camera or microphone | macOS 12+, Windows |
| `driveOffscreenAnimation` | See "Snapshots" | macOS, iOS |

Two WebViews in one Windows executable that declare different `schemes` or
`streamingSchemes` need different `userDataFolderSuffix` values, or the second
never navigates.

With `promptForMediaCapture` off, every `getUserMedia` request is granted once
the app has OS permission. With it on, the engine shows its own per-origin
prompt; on macOS 11 the request is denied.

## Trusted origins

A message from the page reaches a handler, including the bridge and the window
drag and control bridges, only if its sender is trusted. With
`trustedOrigins` empty, that is the view's own content: its `schemes` and
`streamingSchemes`, the Vite dev server picked by `embedded`, and a document
loaded by `loadHTML` without a base URL. A UI served from anywhere else lists
its origin, as `"https://example.com"` or `"http://localhost:8080"`. `"*"`
trusts every origin.

## Popups

`onNewWindowRequested(popup, url)` is called for `target="_blank"` and
`window.open`. Return true to keep `popup` and show it. When it returns
false, `loadDeclinedPopupsInline` loads the URL in this view (true, the
default) or drops it (false).

## Keys

With `forwardUnhandledKeys`, a key the page does not consume (with
`preventDefault()`, or by landing in a control that uses it) is passed to
`onUnhandledKeyEvent`. If that returns false, the key goes on to the host: up
the responder chain on macOS, into the host window on Windows. Forwarding
arrives a few milliseconds after the original event. On Windows, keys WebView2
keeps as browser shortcuts (F5, Ctrl+F) are never forwarded.

## Scripts

- `evaluateJavaScript(script, callback)` calls back with the result or the
  error; `callJS(script)` returns an `Async<std::string>` that rejects if the
  script throws.
- `addUserScript(source, atDocumentStart)` runs in every document the view
  loads.
- `addScriptMessageHandler(name, handler)` receives what the page posts on
  `name`, as a string.

## Snapshots

`takeSnapshot` returns PNG bytes. Its callback always runs, once: after about
five seconds with empty bytes and an error if the engine does not answer, so
anything it captures must stay valid that long. `renderToImageAsync` includes
the page; `renderToImage` leaves it blank.

A hidden WKWebView does not run `requestAnimationFrame`, so animated content
stops updating in snapshots. `driveOffscreenAnimation` runs it from a ~60 Hz
timer instead, for the view's whole life; it is meant for snapshot and test
hosts, not on-screen views. WebView2 keeps running it either way.

## Drags

- `armWindowDrag()` makes the next mouse drag move the window.
- `armFileDrag(paths)`, or the bridge's built-in `armFileDrag` command with a
  `DraggableFileList`, makes the next mouse drag a drag of those files out of
  the app.
- `onFileDragStarted` fires when it starts. On Windows, `onFileDragMoved` and
  `onFileDragEnded` report the cursor in the page's client CSS pixels.

Both are macOS and Windows only, and assert on iOS.

## Downloads

On macOS 11.3+ and iOS 14.5+, a navigation the engine cannot display, or a
link marked `download`, saves to the Downloads folder and reports
`onDownloadFinished(path)` or `onDownloadFailed(error)`. WebView2 shows its
own download UI and these never fire.

## The bridge

`WebViewBridge(view, api)` serves a `Miro::Bridge` to the page. Every command
is a Promise on the page side; `setCommandExecution` picks where synchronous
handlers run (`MainThreadDeferred` by default, or `WorkerThread`), for all
commands or for one by name. The same `Miro::Bridge` can be served over other
transports, such as `HTTP::Rpc::Server`, at the same time.

`bridge.call<Result>("name", request)` calls a function the page registered
with `window.eacp.expose("name", fn)`, sync or async, and settles when it
returns or rejects if it throws or is missing.

A command or reply still in flight when the bridge is destroyed is dropped.

### ScriptHost

`WebViewBridge` talks to a `ScriptHost`, so anything that scripts a document,
not only `WebView`, can serve the bridge. An implementation, called on the
main thread, must:

- `addUserScript`: run `source` in every document it loads, and at document
  start before any of the page's markup.
- `addScriptMessageHandler`: route posts on `name` to the handler as strings
  (an object arrives as its JSON), replacing any earlier handler.
- `removeScriptMessageHandler`: drop later posts on `name`.
- `evaluateJavaScript`: run the script against the current document,
  discarding its value; queue or drop it, without error, if there is none yet.
- `armFileDrag`: optional; the default does nothing.

## State and events

Each macro goes in a source file, not a header, and registers at static
initialization. Every `WebViewBridge` then broadcasts the state, and codegen
emits its TypeScript types and React hooks.

```cpp
ParametersStore& parametersStore();
EACP_STATE(Parameters, parametersStore, parameters)

EACP_KEYED_STATE(TodoState, todoStore, todos, items, id)

EACP_EVENT(tick, Tick)
```

- `EACP_STATE(T, accessor, eventName)`: the store returned by `accessor` is an
  `EA::Broadcaster` (or has `getBroadcaster()`), has `const T& get() const`,
  and calls `trigger()` after each change; every trigger emits `get()` as
  `eventName`.
- `EACP_KEYED_STATE(..., collectionField, keyField)`: the same, for a payload
  whose `collectionField` holds items identified by `keyField`. The hooks
  include per-item `useXxxIds` and `useXxxItem`.
- `EACP_EVENT(name, T)`: a typed event with no store, emitted with
  `bridge.emit`. The type may contain commas.
