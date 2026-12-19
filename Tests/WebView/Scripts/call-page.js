window.eacp.expose('echo', function (p) {
  return { text: p.text + '!' };
});
window.eacp.expose('echoAsync', function (p) {
  return new Promise(function (resolve) {
    setTimeout(function () { resolve({ text: p.text + '-async' }); }, 10);
  });
});
window.eacp.expose('boom', function () {
  throw new Error('kaboom');
});
window.webkit.messageHandlers.ready.postMessage('ready');
