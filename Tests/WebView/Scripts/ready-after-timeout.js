setTimeout(function () {
  window.webkit.messageHandlers.ready.postMessage('ready');
}, 50);
