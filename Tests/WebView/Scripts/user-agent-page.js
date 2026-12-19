window.marker = 'alive';
window.openPopup = function () { window.open('about:blank', '_blank'); };
window.markerText = function () { return String(window.marker); };
window.webkit.messageHandlers.ua.postMessage(navigator.userAgent);
