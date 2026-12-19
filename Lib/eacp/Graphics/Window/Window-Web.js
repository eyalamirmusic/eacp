addToLibrary({
  $EacpWebWindow__deps: ['$addOnExit', '$callUserCallback', '$withStackSave',
                         '$EacpWebClipboard', '$EacpWebFiles',
                         '$stringToUTF8OnStack', '$UTF8ToString',
                         'eacp_web_window_pointer', 'eacp_web_window_touch',
                         'eacp_web_window_wheel', 'eacp_web_window_file_drag',
                         'eacp_web_window_file_drag_exit',
                         'eacp_web_window_file_dropped', 'eacp_web_window_files_dropped',
                         'eacp_web_window_key', 'eacp_web_window_focus',
                         'eacp_web_window_resized', 'eacp_web_window_full_screen',
                         'eacp_web_window_scale_changed', 'eacp_web_frame'],
  $EacpWebWindow__postset: 'addOnExit(EacpWebWindow.releaseAll);',
  $EacpWebWindow: {
    // id -> the entry eacp_web_window_create builds.
    windows: new Map(),

    // id -> {raf} or {timeout}
    frames: new Map(),

    scaleWatch: null,

    safeAreaProbe: null,

    ENTERED: 0, LEFT: 1, MOVED: 2, PRESSED: 3, RELEASED: 4,

    TOUCH_BEGAN: 0, TOUCH_MOVED: 1, TOUCH_ENDED: 2, TOUCH_CANCELLED: 3,

    buttonBitsByDomButton: [1, 4, 2, 8, 16],

    hasDom() {
      return typeof document !== 'undefined' && typeof HTMLCanvasElement !== 'undefined';
    },

    claimed(canvas) {
      for (const entry of EacpWebWindow.windows.values())
        if (entry.canvas === canvas) return true;
      return false;
    },

    call(body) {
      let result = 0;
      callUserCallback(() => { result = body(); });
      return result;
    },

    modifiers(event) {
      return (event.shiftKey ? 1 : 0) | (event.ctrlKey ? 2 : 0) |
             (event.altKey ? 4 : 0) | (event.metaKey ? 8 : 0);
    },

    position(canvas, event) {
      const rect = canvas.getBoundingClientRect();
      return [event.clientX - rect.left, event.clientY - rect.top];
    },

    pointer(id, entry, event, kind, button) {
      entry.last = {clientX: event.clientX, clientY: event.clientY,
                    shiftKey: event.shiftKey, ctrlKey: event.ctrlKey,
                    altKey: event.altKey, metaKey: event.metaKey,
                    pointerId: event.pointerId};
      const [x, y] = EacpWebWindow.position(entry.canvas, event);
      const locked = document.pointerLockElement === entry.canvas ? 1 : 0;
      EacpWebWindow.call(() => _eacp_web_window_pointer(
          id, kind, x, y, button, EacpWebWindow.modifiers(event), event.timeStamp,
          event.movementX || 0, event.movementY || 0, locked));
    },

    touch(id, entry, event, phase, firstFingerDown) {
      const [x, y] = EacpWebWindow.position(entry.canvas, event);
      const radius = ((event.width || 0) + (event.height || 0)) / 4;
      EacpWebWindow.call(() => _eacp_web_window_touch(
          id, phase, event.pointerId, x, y, event.pressure || 0, radius,
          event.timeStamp, firstFingerDown ? 1 : 0));
    },

    cancelTouches(id, entry) {
      const now = typeof performance !== 'undefined' ? performance.now() : 0;
      for (const [pointerId, last] of [...entry.touches]) {
        entry.touches.delete(pointerId);
        EacpWebWindow.touch(id, entry, {...last, timeStamp: now},
                            EacpWebWindow.TOUCH_CANCELLED, false);
      }
    },

    // Returns [top, left, bottom, right] in CSS pixels.
    viewportSafeArea() {
      let probe = EacpWebWindow.safeAreaProbe;
      if (!probe) {
        probe = document.createElement('div');
        probe.style.cssText =
            'position: fixed; left: 0; top: 0; width: 0; height: 0;' +
            'visibility: hidden; pointer-events: none;' +
            'padding: env(safe-area-inset-top, 0px) env(safe-area-inset-right, 0px)' +
            ' env(safe-area-inset-bottom, 0px) env(safe-area-inset-left, 0px);';
        (document.body || document.documentElement).appendChild(probe);
        EacpWebWindow.safeAreaProbe = probe;
      }
      const style = getComputedStyle(probe);
      return [style.paddingTop, style.paddingLeft, style.paddingBottom,
              style.paddingRight].map(value => parseFloat(value) || 0);
    },

    syncButtons(id, entry, event, held) {
      EacpWebWindow.buttonBitsByDomButton.forEach((bit, button) => {
        const now = (held & bit) !== 0;
        const before = (entry.buttons & bit) !== 0;
        if (now === before) return;
        entry.buttons ^= bit;
        entry.pointer = entry.buttons ? event.pointerId : null;
        EacpWebWindow.pointer(id, entry, event,
                              now ? EacpWebWindow.PRESSED : EacpWebWindow.RELEASED,
                              button);
      });
    },

    releaseHeld(id, entry) {
      if (!entry.buttons) return;
      if (!entry.last) {
        entry.buttons = 0;
        entry.pointer = null;
        return;
      }
      const now = typeof performance !== 'undefined' ? performance.now() : 0;
      EacpWebWindow.syncButtons(id, entry,
          {...entry.last, timeStamp: now, movementX: 0, movementY: 0}, 0);
    },

    drivesSeat(entry, event) {
      return event.pointerType !== 'touch' && event.isPrimary &&
             (entry.pointer === null || entry.pointer === event.pointerId);
    },

    key(id, event, down) {
      const kept = EacpWebWindow.call(() => withStackSave(() => _eacp_web_window_key(
          id, down, stringToUTF8OnStack(event.code || ''),
          stringToUTF8OnStack(event.key || ''), EacpWebWindow.modifiers(event),
          event.repeat ? 1 : 0, event.timeStamp)));
      if (kept) event.preventDefault();
    },

    isPasteShortcut(event) {
      return (event.key || '').toLowerCase() === 'v' && !event.altKey &&
             (event.ctrlKey || event.metaKey);
    },

    keyDown(id, entry, event) {
      if (!EacpWebWindow.isPasteShortcut(event))
        return EacpWebWindow.key(id, event, 1);
      EacpWebWindow.sendPaste(id, entry);
      entry.paste = {event, timer: setTimeout(() => EacpWebWindow.sendPaste(id, entry), 0)};
    },

    sendPaste(id, entry) {
      const pending = EacpWebWindow.dropPaste(entry);
      if (pending) EacpWebWindow.key(id, pending.event, 1);
    },

    dropPaste(entry) {
      const pending = entry.paste;
      entry.paste = null;
      if (pending) clearTimeout(pending.timer);
      return pending;
    },

    pasted(id, entry, event) {
      if (!entry.paste) return;
      event.preventDefault();
      EacpWebClipboard.pasted(event);
      EacpWebWindow.sendPaste(id, entry);
    },

    carriesFiles(event) {
      return [...(event.dataTransfer?.types || [])].includes('Files');
    },

    // Returns whether the drag may drop.
    fileDrag(id, entry, event) {
      entry.drag ??= EacpWebFiles.freshFolder('eacp-file-drops');
      const items = [...(event.dataTransfer.items || [])].filter(item => item.kind === 'file');
      const extensions = items.map(item => EacpWebFiles.extensionFor(item.type));
      if (!extensions.length) extensions.push('');
      const [x, y] = EacpWebWindow.position(entry.canvas, event);
      const answer = EacpWebWindow.call(() => withStackSave(() => _eacp_web_window_file_drag(
          id, x, y, stringToUTF8OnStack(entry.drag), stringToUTF8OnStack(extensions.join('\n')))));
      const hasUntypedItem = extensions.some(extension => !extension);
      const refused = answer === 1, accepted = answer === 2;
      return accepted || (refused && hasUntypedItem);
    },

    fileDragExit(id, entry) {
      if (entry.drag === null) return;
      entry.drag = null;
      EacpWebWindow.call(() => _eacp_web_window_file_drag_exit(id));
    },

    drop(id, entry, event) {
      const folder = entry.drag ?? EacpWebFiles.freshFolder('eacp-file-drops');
      entry.drag = null;
      const files = [...(event.dataTransfer.files || [])];
      const [x, y] = EacpWebWindow.position(entry.canvas, event);
      EacpWebFiles.store(files, folder).then(paths => {
        if (!EacpWebWindow.windows.has(id)) return;
        EacpWebFiles.deliver(paths, path => _eacp_web_window_file_dropped(path),
                             () => _eacp_web_window_files_dropped(id, x, y));
      });
    },

    listen(id, entry) {
      const canvas = entry.canvas;
      const on = (target, type, handler, options) => {
        target.addEventListener(type, handler, options);
        entry.release.push(() => target.removeEventListener(type, handler, options));
      };
      const bit = event => EacpWebWindow.buttonBitsByDomButton[event.button] || 0;
      const onPointer = (type, handler) => on(canvas, type, event => {
        if (EacpWebWindow.drivesSeat(entry, event)) handler(event);
      });

      const releaseIfNoneHeld = event => {
        if (entry.buttons && event.buttons === 0)
          EacpWebWindow.syncButtons(id, entry, event, 0);
      };
      const releaseHeld = () => EacpWebWindow.releaseHeld(id, entry);

      onPointer('pointerenter', event => {
        releaseIfNoneHeld(event);
        EacpWebWindow.pointer(id, entry, event, EacpWebWindow.ENTERED, 0);
      });
      onPointer('pointerleave', event =>
          EacpWebWindow.pointer(id, entry, event, EacpWebWindow.LEFT, 0));
      onPointer('pointermove', event => {
        const chordHeld = entry.buttons ? event.buttons : 0;
        EacpWebWindow.syncButtons(id, entry, event, chordHeld);
        EacpWebWindow.pointer(id, entry, event, EacpWebWindow.MOVED, 0);
      });
      onPointer('pointerdown', event => {
        canvas.focus({preventScroll: true});
        try { canvas.setPointerCapture(event.pointerId); } catch {}
        EacpWebWindow.syncButtons(id, entry, event, event.buttons | bit(event));
      });
      onPointer('pointerup', event =>
          EacpWebWindow.syncButtons(id, entry, event, event.buttons & ~bit(event)));
      onPointer('pointercancel', event =>
          EacpWebWindow.syncButtons(id, entry, event, 0));

      const onTouch = (type, handler) => on(canvas, type, event => {
        if (event.pointerType === 'touch') handler(event);
      });
      const remember = event => entry.touches.set(event.pointerId, {
          clientX: event.clientX, clientY: event.clientY, pointerId: event.pointerId,
          pressure: 0, width: event.width, height: event.height});
      const endTouch = (event, phase) => {
        if (!entry.touches.delete(event.pointerId)) return;
        EacpWebWindow.touch(id, entry, event, phase, false);
      };
      const cancelTouches = () => EacpWebWindow.cancelTouches(id, entry);

      onTouch('pointerdown', event => {
        canvas.focus({preventScroll: true});
        try { canvas.setPointerCapture(event.pointerId); } catch {}
        const firstFingerDown = entry.touches.size === 0;
        remember(event);
        EacpWebWindow.touch(id, entry, event, EacpWebWindow.TOUCH_BEGAN,
                            firstFingerDown);
      });
      onTouch('pointermove', event => {
        if (!entry.touches.has(event.pointerId)) return;
        remember(event);
        EacpWebWindow.touch(id, entry, event, EacpWebWindow.TOUCH_MOVED, false);
      });
      onTouch('pointerup', event => endTouch(event, EacpWebWindow.TOUCH_ENDED));
      onTouch('pointercancel', event =>
          endTouch(event, EacpWebWindow.TOUCH_CANCELLED));
      on(canvas, 'lostpointercapture', event => {
        if (event.pointerId === entry.pointer) releaseHeld();
        const last = entry.touches.get(event.pointerId);
        if (last) endTouch({...last, timeStamp: event.timeStamp},
                           EacpWebWindow.TOUCH_CANCELLED);
      });
      on(canvas, 'contextmenu', event => event.preventDefault());

      const onFileDrag = (type, handler) => on(canvas, type, event => {
        if (EacpWebWindow.carriesFiles(event)) handler(event);
      });
      const fileDragOver = event => {
        event.preventDefault();
        const accepted = EacpWebWindow.fileDrag(id, entry, event);
        event.dataTransfer.dropEffect = accepted ? 'copy' : 'none';
      };
      onFileDrag('dragenter', fileDragOver);
      onFileDrag('dragover', fileDragOver);
      onFileDrag('dragleave', () => EacpWebWindow.fileDragExit(id, entry));
      onFileDrag('drop', event => {
        event.preventDefault();
        EacpWebWindow.drop(id, entry, event);
      });
      on(canvas, 'wheel', event => {
        event.preventDefault();
        const [x, y] = EacpWebWindow.position(canvas, event);
        EacpWebWindow.call(() => _eacp_web_window_wheel(
            id, x, y, event.deltaX, event.deltaY, event.deltaMode,
            EacpWebWindow.modifiers(event), event.timeStamp));
      }, {passive: false});
      on(canvas, 'keydown', event => EacpWebWindow.keyDown(id, entry, event));
      on(canvas, 'keyup', event => EacpWebWindow.key(id, event, 0));
      on(document, 'paste', event => EacpWebWindow.pasted(id, entry, event));
      entry.release.push(() => EacpWebWindow.dropPaste(entry));
      on(canvas, 'focus', () =>
          EacpWebWindow.call(() => _eacp_web_window_focus(id, 1)));
      on(canvas, 'blur', () => {
        releaseHeld();
        EacpWebWindow.call(() => _eacp_web_window_focus(id, 0));
      });
      on(window, 'blur', () => {
        releaseHeld();
        cancelTouches();
      });
      on(document, 'visibilitychange', () => {
        if (document.visibilityState !== 'hidden') return;
        releaseHeld();
        cancelTouches();
      });
      on(document, 'fullscreenchange', () => {
        const fullScreen =
            document.fullscreenElement === EacpWebWindow.fullScreenTarget(entry);
        EacpWebWindow.stretch(entry, fullScreen);
        EacpWebWindow.call(() => _eacp_web_window_full_screen(id, fullScreen ? 1 : 0));
      });
      on(window, 'resize', () => EacpWebWindow.placeViews(entry));
      entry.release.push(() => EacpWebWindow.stopFollowing(entry));

      if (typeof ResizeObserver === 'function') {
        const observer = new ResizeObserver(entries => {
          EacpWebWindow.placeViews(entry);
          const rect = entries[entries.length - 1].contentRect;
          if (rect.width > 0 && rect.height > 0)
            EacpWebWindow.call(() => _eacp_web_window_resized(id, rect.width, rect.height));
        });
        observer.observe(canvas);
        entry.release.push(() => observer.disconnect());
      }
    },

    fullScreenTarget(entry) {
      return entry.wrapper || entry.canvas.parentElement || entry.canvas;
    },

    stretch(entry, fullScreen) {
      const style = entry.canvas.style;
      if (fullScreen && !entry.stretched) {
        entry.stretched = {width: style.width, height: style.height};
        style.width = '100%';
        style.height = '100%';
      } else if (!fullScreen && entry.stretched) {
        style.width = entry.stretched.width;
        style.height = entry.stretched.height;
        entry.stretched = null;
      }
    },

    canvasOrigin(entry) {
      const canvas = entry.canvas;
      return [canvas.offsetLeft + canvas.clientLeft, canvas.offsetTop + canvas.clientTop];
    },

    placeView(view, origin) {
      view.canvas.style.left = (origin[0] + view.x) + 'px';
      view.canvas.style.top = (origin[1] + view.y) + 'px';
    },

    placeViews(entry) {
      if (!entry.views.size) return;
      entry.origin = EacpWebWindow.canvasOrigin(entry);
      for (const view of entry.views.values()) EacpWebWindow.placeView(view, entry.origin);
    },

    follow(entry) {
      if (entry.follow !== null || typeof requestAnimationFrame !== 'function') return;
      const check = () => {
        entry.follow = null;
        if (!entry.views.size) return;
        const [left, top] = EacpWebWindow.canvasOrigin(entry);
        if (!entry.origin || left !== entry.origin[0] || top !== entry.origin[1])
          EacpWebWindow.placeViews(entry);
        entry.follow = requestAnimationFrame(check);
      };
      entry.follow = requestAnimationFrame(check);
    },

    stopFollowing(entry) {
      if (entry.follow !== null) cancelAnimationFrame(entry.follow);
      entry.follow = null;
    },

    viewOf(id, selector) {
      const entry = EacpWebWindow.windows.get(id);
      const view = entry?.views.get(UTF8ToString(selector));
      return view ? [entry, view] : [null, null];
    },

    watchScale() {
      if (EacpWebWindow.scaleWatch || typeof matchMedia !== 'function') return;
      const query = matchMedia(`(resolution: ${devicePixelRatio}dppx)`);
      const changed = () => {
        EacpWebWindow.unwatchScale();
        EacpWebWindow.watchScale();
        callUserCallback(() => _eacp_web_window_scale_changed(devicePixelRatio));
      };
      query.addEventListener('change', changed);
      EacpWebWindow.scaleWatch = () => query.removeEventListener('change', changed);
    },

    unwatchScale() {
      if (EacpWebWindow.scaleWatch) EacpWebWindow.scaleWatch();
      EacpWebWindow.scaleWatch = null;
    },

    release(entry) {
      for (const undo of entry.release.splice(0)) undo();
    },

    releaseAll() {
      for (const entry of EacpWebWindow.windows.values()) EacpWebWindow.release(entry);
      EacpWebWindow.windows.clear();
      for (const id of [...EacpWebWindow.frames.keys()]) EacpWebWindow.cancelFrame(id);
      EacpWebWindow.unwatchScale();
      EacpWebWindow.safeAreaProbe?.remove();
      EacpWebWindow.safeAreaProbe = null;
    },

    cancelFrame(id) {
      const handle = EacpWebWindow.frames.get(id);
      if (!handle) return;
      EacpWebWindow.frames.delete(id);
      if (handle.raf !== undefined) cancelAnimationFrame(handle.raf);
      else clearTimeout(handle.timeout);
    },
  },

  eacp_web_window_has_dom__deps: ['$EacpWebWindow'],
  eacp_web_window_has_dom: () => EacpWebWindow.hasDom() ? 1 : 0,

  // A page canvas with a layout of its own reports its size through
  // eacp_web_window_resized before this returns.
  eacp_web_window_create__deps: ['$EacpWebWindow', '$stringToNewUTF8'],
  eacp_web_window_create: (id, width, height) => {
    if (!EacpWebWindow.hasDom()) return 0;

    let canvas = Module['canvas'];
    let owned = false;
    let wrapper = null;

    if (!(canvas instanceof HTMLCanvasElement) || EacpWebWindow.claimed(canvas)) {
      canvas = document.createElement('canvas');
      owned = true;
      canvas.style.display = 'none';
      canvas.style.outline = 'none';
      canvas.style.width = width + 'px';
      canvas.style.height = height + 'px';
      wrapper = document.createElement('div');
      wrapper.style.position = 'relative';
      wrapper.style.display = 'none';
      wrapper.appendChild(canvas);
      (document.body || document.documentElement).appendChild(wrapper);
    }

    if (!canvas.id) canvas.id = 'eacp-canvas-' + id;
    if (!canvas.hasAttribute('tabindex')) canvas.tabIndex = 0;
    canvas.style.touchAction = 'none';
    canvas.style.userSelect = 'none';
    canvas.style.webkitUserSelect = 'none';
    canvas.style.webkitTouchCallout = 'none';

    const entry = {canvas, owned, wrapper, display: canvas.style.display, buttons: 0,
                   pointer: null, last: null, touches: new Map(), views: new Map(),
                   nextView: 0, paste: null, drag: null,
                   origin: null, follow: null, stretched: null, release: []};
    EacpWebWindow.windows.set(id, entry);
    EacpWebWindow.listen(id, entry);
    EacpWebWindow.watchScale();

    if (!owned && canvas.clientWidth > 0 && canvas.clientHeight > 0)
      _eacp_web_window_resized(id, canvas.clientWidth, canvas.clientHeight);

    return stringToNewUTF8('#' + CSS.escape(canvas.id));
  },

  eacp_web_window_destroy__deps: ['$EacpWebWindow'],
  eacp_web_window_destroy: (id) => {
    const entry = EacpWebWindow.windows.get(id);
    if (!entry) return;
    EacpWebWindow.windows.delete(id);
    EacpWebWindow.release(entry);
    for (const view of entry.views.values()) view.canvas.remove();
    entry.views.clear();
    EacpWebWindow.stretch(entry, false);
    if (entry.owned) entry.wrapper.remove();
    else entry.canvas.style.display = entry.display;
  },

  eacp_web_window_set_css_size__deps: ['$EacpWebWindow'],
  eacp_web_window_set_css_size: (id, width, height) => {
    const canvas = EacpWebWindow.windows.get(id)?.canvas;
    if (!canvas) return;
    canvas.style.width = width + 'px';
    canvas.style.height = height + 'px';
  },

  eacp_web_window_set_backing_size__deps: ['$EacpWebWindow'],
  eacp_web_window_set_backing_size: (id, pixelWidth, pixelHeight) => {
    const canvas = EacpWebWindow.windows.get(id)?.canvas;
    if (!canvas) return;
    if (canvas.width !== pixelWidth) canvas.width = pixelWidth;
    if (canvas.height !== pixelHeight) canvas.height = pixelHeight;
  },

  eacp_web_window_set_visible__deps: ['$EacpWebWindow'],
  eacp_web_window_set_visible: (id, visible) => {
    const entry = EacpWebWindow.windows.get(id);
    if (!entry) return;
    const shown = entry.owned ? 'block' : entry.display;
    entry.canvas.style.display = visible ? shown : 'none';
    if (entry.wrapper) entry.wrapper.style.display = visible ? 'block' : 'none';
  },

  eacp_web_window_set_title__deps: ['$EacpWebWindow', '$UTF8ToString'],
  eacp_web_window_set_title: (id, title) => {
    const entry = EacpWebWindow.windows.get(id);
    if (!entry) return;
    const text = UTF8ToString(title);
    entry.canvas.setAttribute('aria-label', text);
    document.title = text;
  },

  eacp_web_window_set_cursor__deps: ['$EacpWebWindow', '$UTF8ToString'],
  eacp_web_window_set_cursor: (id, cursor) => {
    const canvas = EacpWebWindow.windows.get(id)?.canvas;
    if (canvas) canvas.style.cursor = UTF8ToString(cursor);
  },

  eacp_web_window_set_full_screen__deps: ['$EacpWebWindow'],
  eacp_web_window_set_full_screen: (id, fullScreen) => {
    const entry = EacpWebWindow.windows.get(id);
    if (!entry) return;
    const target = EacpWebWindow.fullScreenTarget(entry);
    if (fullScreen) target.requestFullscreen?.().catch(() => {});
    else if (document.fullscreenElement === target) document.exitFullscreen().catch(() => {});
  },

  eacp_web_view_canvas_create__deps: ['$EacpWebWindow', '$stringToNewUTF8'],
  eacp_web_view_canvas_create: (id) => {
    const entry = EacpWebWindow.windows.get(id);
    if (!entry || !entry.canvas.parentNode) return 0;

    const canvas = document.createElement('canvas');
    canvas.id = `eacp-canvas-${id}-view-${++entry.nextView}`;
    canvas.style.position = 'absolute';
    canvas.style.pointerEvents = 'none';
    canvas.style.left = '0px';
    canvas.style.top = '0px';

    const zIndex = getComputedStyle(entry.canvas).zIndex;
    if (zIndex !== 'auto') canvas.style.zIndex = zIndex;

    let anchor = entry.canvas;
    for (const view of entry.views.values())
      if (anchor.compareDocumentPosition(view.canvas) & Node.DOCUMENT_POSITION_FOLLOWING)
        anchor = view.canvas;
    anchor.after(canvas);

    const selector = '#' + canvas.id;
    entry.views.set(selector, {canvas, x: 0, y: 0});
    EacpWebWindow.follow(entry);
    return stringToNewUTF8(selector);
  },

  eacp_web_view_canvas_destroy__deps: ['$EacpWebWindow'],
  eacp_web_view_canvas_destroy: (id, selector) => {
    const [entry, view] = EacpWebWindow.viewOf(id, selector);
    if (!view) return;
    entry.views.delete('#' + view.canvas.id);
    view.canvas.remove();
    if (!entry.views.size) EacpWebWindow.stopFollowing(entry);
  },

  // x, y, width and height in points from the window canvas's top-left; the
  // pixel size in pixels.
  eacp_web_view_canvas_set_geometry__deps: ['$EacpWebWindow'],
  eacp_web_view_canvas_set_geometry: (id, selector, x, y, width, height,
                                      pixelWidth, pixelHeight) => {
    const [entry, view] = EacpWebWindow.viewOf(id, selector);
    if (!view) return;
    const canvas = view.canvas;
    canvas.style.width = width + 'px';
    canvas.style.height = height + 'px';
    if (view.pixelWidth !== pixelWidth) canvas.width = view.pixelWidth = pixelWidth;
    if (view.pixelHeight !== pixelHeight)
      canvas.height = view.pixelHeight = pixelHeight;

    view.x = x;
    view.y = y;
    const [left, top] = EacpWebWindow.canvasOrigin(entry);
    if (!entry.origin || left !== entry.origin[0] || top !== entry.origin[1])
      EacpWebWindow.placeViews(entry);
    else
      EacpWebWindow.placeView(view, entry.origin);
  },

  eacp_web_view_canvas_place_above__deps: ['$EacpWebWindow'],
  eacp_web_view_canvas_place_above: (id, selector, sibling) => {
    const [, view] = EacpWebWindow.viewOf(id, selector);
    const [, below] = EacpWebWindow.viewOf(id, sibling);
    if (!view || !below || view === below) return;
    if (below.canvas.nextElementSibling !== view.canvas) below.canvas.after(view.canvas);
  },

  eacp_web_window_set_pointer_lock__deps: ['$EacpWebWindow'],
  eacp_web_window_set_pointer_lock: (id, locked) => {
    const canvas = EacpWebWindow.windows.get(id)?.canvas;
    if (!canvas) return;
    if (!locked) {
      if (document.pointerLockElement === canvas) document.exitPointerLock();
      return;
    }
    try {
      canvas.requestPointerLock()?.catch?.(() => {});
    } catch {}
  },

  eacp_web_device_pixel_ratio: () =>
      typeof devicePixelRatio === 'number' && devicePixelRatio > 0 ? devicePixelRatio : 1,

  eacp_web_screen_metrics__deps: ['$EacpWebWindow'],
  eacp_web_screen_metrics: (metrics) => {
    const values = EacpWebWindow.hasDom() && typeof screen !== 'undefined'
        ? [screen.width, screen.height, innerWidth, innerHeight] : [0, 0, 0, 0];
    HEAPF64.set(values, metrics >> 3);
  },

  eacp_web_primary_pointer_is_coarse__deps: ['$EacpWebWindow'],
  eacp_web_primary_pointer_is_coarse: () =>
      EacpWebWindow.hasDom() && typeof matchMedia === 'function' &&
      matchMedia('(pointer: coarse)').matches ? 1 : 0,

  eacp_web_window_safe_area__deps: ['$EacpWebWindow'],
  eacp_web_window_safe_area: (id, insets) => {
    const canvas = EacpWebWindow.windows.get(id)?.canvas;
    let values = [0, 0, 0, 0];
    if (canvas && canvas.isConnected) {
      const [top, left, bottom, right] = EacpWebWindow.viewportSafeArea();
      const rect = canvas.getBoundingClientRect();
      const viewport = document.documentElement;
      values = [top - rect.top, left - rect.left,
                rect.bottom - (viewport.clientHeight - bottom),
                rect.right - (viewport.clientWidth - right)]
          .map(value => Math.max(0, value));
    }
    HEAPF64.set(values, insets >> 3);
  },

  eacp_web_prefers_dark_scheme: () =>
      typeof matchMedia === 'function' && matchMedia('(prefers-color-scheme: dark)').matches
          ? 1 : 0,

  eacp_web_frame_request__deps: ['$EacpWebWindow'],
  eacp_web_frame_request: (id) => {
    if (EacpWebWindow.frames.has(id)) return;
    const fire = () => {
      if (!EacpWebWindow.frames.delete(id)) return;
      callUserCallback(() => _eacp_web_frame(id));
    };
    EacpWebWindow.frames.set(id, typeof requestAnimationFrame === 'function'
        ? {raf: requestAnimationFrame(fire)} : {timeout: setTimeout(fire, 1000 / 60)});
  },

  eacp_web_frame_cancel__deps: ['$EacpWebWindow'],
  eacp_web_frame_cancel: (id) => EacpWebWindow.cancelFrame(id),
});
