// A click on `--eacp-window-button: minimize | maximize | close` drives the
// window. <html> gets data-eacp-platform="mac" | "windows" | "linux", and
// data-eacp-maximized only when a marked button maximizes. Called with the
// platform name.
(function (platform) {
  if (window.__eacpResolveWindowButton) return;

  function markPlatform() {
    var html = document.documentElement;
    if (!html) return false;
    if (platform) html.setAttribute('data-eacp-platform', platform);
    return true;
  }

  if (!markPlatform())
    document.addEventListener('DOMContentLoaded', markPlatform);

  window.__eacpSetMaximized = function (maximized) {
    var html = document.documentElement;
    if (!html) return;
    if (maximized) html.setAttribute('data-eacp-maximized', '');
    else html.removeAttribute('data-eacp-maximized');
  };

  function resolveWindowButton(node) {
    for (var n = node; n && n.nodeType === 1; n = n.parentElement) {
      var value = window
        .getComputedStyle(n)
        .getPropertyValue('--eacp-window-button')
        .trim();
      if (value === 'minimize' || value === 'maximize' || value === 'close')
        return value;
    }
    return '';
  }

  window.__eacpResolveWindowButton = resolveWindowButton;

  document.addEventListener(
    'click',
    function (event) {
      var action = resolveWindowButton(event.target);
      if (!action) return;
      if (
        window.webkit &&
        window.webkit.messageHandlers &&
        window.webkit.messageHandlers.__eacpWindowControl
      ) {
        window.webkit.messageHandlers.__eacpWindowControl.postMessage(action);
      }
    },
    true,
  );
})
