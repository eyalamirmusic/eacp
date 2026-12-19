window.addEventListener('load', function () {
  window.webkit.messageHandlers.probe.postMessage('sentinel');
  window.__posted = true;
});
