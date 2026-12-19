window.runFetch = async function () {
  try {
    const r = await fetch('teststream://host/data', { headers: { Range: 'bytes=2-5' } });
    const body = await r.text();
    window.webkit.messageHandlers.result.postMessage(JSON.stringify({
      status: r.status,
      contentRange: r.headers.get('Content-Range'),
      acceptRanges: r.headers.get('Accept-Ranges'),
      body: body,
    }));
  } catch (e) {
    window.webkit.messageHandlers.result.postMessage(
        JSON.stringify({ error: String(e) }));
  }
};
window.webkit.messageHandlers.ready.postMessage('ready');
