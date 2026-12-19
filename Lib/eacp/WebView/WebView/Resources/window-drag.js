// A left mousedown on `--eacp-app-region: drag` drags the window; a child
// opts out with `no-drag`.
(function () {
  if (window.__eacpResolveAppRegion) return;

  function resolveAppRegion(node) {
    for (var n = node; n && n.nodeType === 1; n = n.parentElement) {
      var style = window.getComputedStyle(n);
      var value = style.getPropertyValue('--eacp-app-region').trim();
      if (!value) value = style.getPropertyValue('-webkit-app-region').trim();
      if (value === 'drag' || value === 'no-drag') return value;
    }
    return '';
  }

  window.__eacpResolveAppRegion = resolveAppRegion;

  function armWindowDrag() {
    if (
      window.webkit &&
      window.webkit.messageHandlers &&
      window.webkit.messageHandlers.__eacpWindowDrag
    ) {
      window.webkit.messageHandlers.__eacpWindowDrag.postMessage('drag');
    }
  }

  document.addEventListener(
    'mousedown',
    function (event) {
      if (event.button !== 0) return;
      if (resolveAppRegion(event.target) === 'drag') armWindowDrag();
    },
    true,
  );
})();
