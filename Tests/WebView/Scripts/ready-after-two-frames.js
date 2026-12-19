requestAnimationFrame(function () {
  requestAnimationFrame(function () {
    window.webkit.messageHandlers.ready.postMessage('ready');
  });
});
