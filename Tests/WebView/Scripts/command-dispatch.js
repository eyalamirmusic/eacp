function pingMainAndWorker() {
  Promise.all([
    window.eacp.invoke('pingMain', { text: 'm' }),
    window.eacp.invoke('pingWorker', { text: 'w' })
  ]).then(function () {
    window.webkit.messageHandlers.done.postMessage('done');
  });
}

function invokeSlow() {
  window.eacp.invoke('slow', { text: 'go' }).then(function (r) {
    window.webkit.messageHandlers.result.postMessage(r.text);
  });
}

function invokeFailing() {
  window.eacp.invoke('fail', { text: 'x' }).then(
    function () { window.webkit.messageHandlers.error.postMessage('resolved'); },
    function (e) { window.webkit.messageHandlers.error.postMessage(String(e.message)); }
  );
}
