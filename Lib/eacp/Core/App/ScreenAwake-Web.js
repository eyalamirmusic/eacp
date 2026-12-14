// The page half of ScreenAwake-Web.cpp: a Screen Wake Lock held while the
// program wants the screen awake. The browser releases the lock whenever the
// page is hidden, so it is asked for again each time the page becomes visible,
// for as long as it is still wanted. A request the browser refuses (no secure
// context, a permissions policy, a hidden page) is dropped quietly. Under node,
// and in a browser without navigator.wakeLock, nothing is held.

addToLibrary({
  $EacpWebScreenAwake__deps: ['$addOnExit'],
  $EacpWebScreenAwake__postset: 'addOnExit(EacpWebScreenAwake.releaseAll);',
  $EacpWebScreenAwake: {
    wanted: false,
    sentinel: null,
    pending: false,
    listening: false,

    supported() {
      return typeof navigator !== 'undefined' && !!navigator.wakeLock &&
             typeof navigator.wakeLock.request === 'function';
    },

    visible() {
      return typeof document === 'undefined' ||
             document.visibilityState === 'visible';
    },

    onVisibilityChange() {
      if (EacpWebScreenAwake.visible()) EacpWebScreenAwake.acquire();
    },

    listen() {
      if (EacpWebScreenAwake.listening || typeof document === 'undefined')
        return;
      EacpWebScreenAwake.listening = true;
      document.addEventListener('visibilitychange',
                                EacpWebScreenAwake.onVisibilityChange);
    },

    acquire() {
      const self = EacpWebScreenAwake;
      if (!self.wanted || self.sentinel || self.pending || !self.supported() ||
          !self.visible())
        return;
      self.pending = true;
      navigator.wakeLock.request('screen')
          .then(sentinel => {
            self.pending = false;
            if (!self.wanted) {
              sentinel.release().catch(() => {});
              return;
            }
            self.sentinel = sentinel;
            sentinel.addEventListener('release', () => {
              if (self.sentinel === sentinel) self.sentinel = null;
            });
          })
          .catch(() => {
            self.pending = false;
          });
    },

    release() {
      const sentinel = EacpWebScreenAwake.sentinel;
      EacpWebScreenAwake.sentinel = null;
      if (sentinel) sentinel.release().catch(() => {});
    },

    set(awake) {
      EacpWebScreenAwake.wanted = awake;
      EacpWebScreenAwake.listen();
      if (awake)
        EacpWebScreenAwake.acquire();
      else
        EacpWebScreenAwake.release();
    },

    releaseAll() {
      EacpWebScreenAwake.wanted = false;
      EacpWebScreenAwake.release();
      if (EacpWebScreenAwake.listening)
        document.removeEventListener('visibilitychange',
                                     EacpWebScreenAwake.onVisibilityChange);
      EacpWebScreenAwake.listening = false;
    },
  },

  eacp_web_screen_awake_supported__deps: ['$EacpWebScreenAwake'],
  eacp_web_screen_awake_supported__proxy: 'sync',
  eacp_web_screen_awake_supported: () =>
      EacpWebScreenAwake.supported() ? 1 : 0,

  eacp_web_screen_awake_set__deps: ['$EacpWebScreenAwake'],
  eacp_web_screen_awake_set__proxy: 'sync',
  eacp_web_screen_awake_set: (awake) => EacpWebScreenAwake.set(awake !== 0),
});
