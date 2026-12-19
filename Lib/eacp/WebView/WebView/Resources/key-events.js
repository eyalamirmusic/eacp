// Reports to native, per key event, whether the page consumed it.
(function () {
  if (window.__eacpKeyEventsInstalled) return;
  window.__eacpKeyEventsInstalled = true;

  var rangeKeys = {
    ArrowLeft: 1,
    ArrowRight: 1,
    ArrowUp: 1,
    ArrowDown: 1,
    Home: 1,
    End: 1,
    PageUp: 1,
    PageDown: 1,
  };
  var activationKeys = { ' ': 1, Enter: 1 };
  var clickInputTypes = { checkbox: 1, radio: 1, button: 1, submit: 1, reset: 1 };

  function targetConsumes(event) {
    var el = event.target;
    if (!el || el.nodeType !== 1) return false;
    if (el.isContentEditable) return true;
    var tag = el.tagName;
    if (tag === 'TEXTAREA' || tag === 'SELECT') return true;
    if (tag === 'BUTTON') return !!activationKeys[event.key];
    if (tag !== 'INPUT') return false;
    var type = (el.getAttribute('type') || 'text').toLowerCase();
    if (type === 'range') return !!rangeKeys[event.key];
    if (clickInputTypes[type]) return !!activationKeys[event.key];
    return true;
  }

  function report(kind, event) {
    setTimeout(function () {
      var consumed =
        event.defaultPrevented ||
        event.isComposing ||
        event.key === 'Tab' ||
        targetConsumes(event);
      // "<down|up>:<consumed 0|1>:<keyCode>:<mods>:<repeat 0|1>:<key>", with
      // mods shift 1, ctrl 2, alt 4, meta 8; key is last, so it may hold ':'.
      var mods =
        (event.shiftKey ? 1 : 0) |
        (event.ctrlKey ? 2 : 0) |
        (event.altKey ? 4 : 0) |
        (event.metaKey ? 8 : 0);
      try {
        window.webkit.messageHandlers.__eacpKeyEvent.postMessage(
          kind +
            ':' +
            (consumed ? '1' : '0') +
            ':' +
            (event.keyCode || 0) +
            ':' +
            mods +
            ':' +
            (event.repeat ? '1' : '0') +
            ':' +
            (event.key || ''),
        );
      } catch (err) {}
    }, 0);
  }

  window.addEventListener(
    'keydown',
    function (event) {
      if (!event.metaKey) report('down', event);
    },
    true,
  );

  window.addEventListener(
    'keyup',
    function (event) {
      if (!event.metaKey) report('up', event);
    },
    true,
  );
})();
