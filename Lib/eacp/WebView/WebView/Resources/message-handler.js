// Called with a handler name. Exposes window[name].postMessage and
// window.webkit.messageHandlers[name].postMessage over WebView2's channel.
(function (name) {
  var send = function (msg) {
    window.chrome.webview.postMessage({name: name, body: msg});
  };
  window[name] = {postMessage: send};
  window.webkit = window.webkit || {};
  window.webkit.messageHandlers = window.webkit.messageHandlers || {};
  window.webkit.messageHandlers[name] = {postMessage: send};
})
