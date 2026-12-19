window.webkit.messageHandlers.probe.postMessage(window.top === window ? 'main' : 'frame');
window.__posted = true;
