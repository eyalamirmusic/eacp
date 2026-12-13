// The page half of Clipboard-Web.cpp. A browser hands its clipboard over only
// asynchronously or inside a user's own copy and paste, so the program reads
// a mirror (_eacp_web_clipboard_received sets it) that this keeps up to date:
// every paste on the page, every copy or cut made in it, and, where the page
// has already been granted clipboard-read, a read when the page comes back
// into focus. A write goes out through a copy event of our own while a user
// gesture allows one, and through navigator.clipboard otherwise. Under node,
// and on a worker, there is no document and the mirror is all there is.

addToLibrary({
  $EacpWebClipboard__deps: ['$addOnInit', '$addOnExit', '$UTF8ToString',
                            '$lengthBytesUTF8', '$stringToUTF8', 'malloc', 'free',
                            'eacp_web_clipboard_received'],
  $EacpWebClipboard__postset: 'addOnInit(EacpWebClipboard.install);' +
                              'addOnExit(EacpWebClipboard.releaseAll);',
  $EacpWebClipboard: {
    live: false,

    // Bumped by every write, so a read started before it cannot land after.
    generation: 0,

    // Set while our own copy event is in flight.
    writing: false,

    release: [],

    hasDom() {
      return typeof document !== 'undefined' && typeof window !== 'undefined';
    },

    received(text) {
      if (!EacpWebClipboard.live || typeof text !== 'string') return;
      const size = lengthBytesUTF8(text);
      const pointer = _malloc(size + 1);
      stringToUTF8(text, pointer, size + 1);
      _eacp_web_clipboard_received(pointer, size);
      _free(pointer);
    },

    // What a paste event carries: its plain text, empty when it holds none.
    pasted(event) {
      const data = event.clipboardData;
      EacpWebClipboard.received(data ? data.getData('text/plain') : '');
    },

    selectedText() {
      const active = document.activeElement;
      if (active && typeof active.selectionStart === 'number' &&
          typeof active.value === 'string')
        return active.value.substring(active.selectionStart, active.selectionEnd);
      const selection = window.getSelection ? window.getSelection() : null;
      return selection ? selection.toString() : '';
    },

    // A copy or cut somewhere else on the page: what a handler put there, or
    // else the selection the browser copies. Copying nothing leaves the
    // clipboard as it was.
    copied(event) {
      if (EacpWebClipboard.writing) return;
      const text = event.defaultPrevented && event.clipboardData
                       ? event.clipboardData.getData('text/plain')
                       : EacpWebClipboard.selectedText();
      if (text) EacpWebClipboard.received(text);
    },

    // Only where the read is already granted: asking would prompt, and in
    // Firefox and Safari pop up a paste button, on every focus.
    refresh() {
      const clipboard = navigator.clipboard;
      if (!clipboard || typeof clipboard.readText !== 'function' ||
          !navigator.permissions || typeof navigator.permissions.query !== 'function')
        return;
      const generation = EacpWebClipboard.generation;
      navigator.permissions.query({name: 'clipboard-read'})
          .then(status => status.state === 'granted' ? clipboard.readText() : null)
          .then(text => {
            if (text !== null && generation === EacpWebClipboard.generation)
              EacpWebClipboard.received(text);
          })
          .catch(() => {});
    },

    install() {
      EacpWebClipboard.live = true;
      if (!EacpWebClipboard.hasDom()) return;
      const on = (target, type, handler, options) => {
        target.addEventListener(type, handler, options);
        EacpWebClipboard.release.push(
            () => target.removeEventListener(type, handler, options));
      };
      on(document, 'paste', event => EacpWebClipboard.pasted(event), true);
      on(document, 'copy', event => EacpWebClipboard.copied(event));
      on(document, 'cut', event => EacpWebClipboard.copied(event));
      on(window, 'focus', () => EacpWebClipboard.refresh());
      on(document, 'visibilitychange', () => {
        if (document.visibilityState === 'visible') EacpWebClipboard.refresh();
      });
    },

    releaseAll() {
      EacpWebClipboard.live = false;
      for (const release of EacpWebClipboard.release) release();
      EacpWebClipboard.release = [];
    },

    // A copy event of our own fills the clipboard synchronously, which a
    // browser allows inside a user gesture, on any origin.
    copyThroughEvent(text) {
      let done = false;
      const fill = event => {
        if (!event.clipboardData) return;
        event.clipboardData.setData('text/plain', text);
        event.preventDefault();
        done = true;
      };
      EacpWebClipboard.writing = true;
      document.addEventListener('copy', fill, true);
      try {
        document.execCommand('copy');
      } catch {
      } finally {
        document.removeEventListener('copy', fill, true);
        EacpWebClipboard.writing = false;
      }
      return done;
    },

    write(text) {
      ++EacpWebClipboard.generation;
      if (!EacpWebClipboard.hasDom()) return;
      if (EacpWebClipboard.copyThroughEvent(text)) return;
      const clipboard = navigator.clipboard;
      if (clipboard && typeof clipboard.writeText === 'function')
        clipboard.writeText(text).catch(() => {});
    },
  },

  eacp_web_clipboard_write__deps: ['$EacpWebClipboard', '$UTF8ToString'],
  eacp_web_clipboard_write: (text, length) =>
      EacpWebClipboard.write(UTF8ToString(text, length)),
});
