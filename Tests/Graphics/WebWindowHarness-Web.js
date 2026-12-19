addToLibrary({
  $EacpTestWindow__deps: ['$UTF8ToString'],
  $EacpTestWindow: {
    find(selector) {
      return document.querySelector(UTF8ToString(selector));
    },

    dispatchKey(selector, options) {
      const event = new KeyboardEvent(options.type,
                                      { bubbles: true, cancelable: true, ...options });
      EacpTestWindow.find(selector).dispatchEvent(event);
      return event.defaultPrevented ? 1 : 0;
    },
  },

  eacp_test_window_has_dom: () => (typeof document !== 'undefined' ? 1 : 0),

  eacp_test_window_device_pixel_ratio: () =>
    (typeof devicePixelRatio === 'number' ? devicePixelRatio : 1),

  eacp_test_window_canvas_attribute__deps: ['$EacpTestWindow'],
  eacp_test_window_canvas_attribute: (selector, which) => {
    const canvas = EacpTestWindow.find(selector);
    if (!(canvas instanceof HTMLCanvasElement)) return -1;
    switch (which) {
      case 0: return canvas.width;
      case 1: return canvas.height;
      case 2: return parseInt(canvas.style.width);
      case 3: return parseInt(canvas.style.height);
      case 4: return canvas.style.display === 'none' ? 0 : 1;
      default: return -1;
    }
  },

  eacp_test_window_canvas_cursor_is__deps: ['$EacpTestWindow', '$UTF8ToString'],
  eacp_test_window_canvas_cursor_is: (selector, cursor) => {
    const canvas = EacpTestWindow.find(selector);
    return canvas && canvas.style.cursor === UTF8ToString(cursor) ? 1 : 0;
  },

  eacp_test_window_canvas_exists__deps: ['$EacpTestWindow'],
  eacp_test_window_canvas_exists: (selector) => (EacpTestWindow.find(selector) ? 1 : 0),

  // CSS pixels from the window canvas's top-left; which 0 is x, 1 is y. NaN when
  // either is missing.
  eacp_test_window_offset_from__deps: ['$EacpTestWindow'],
  eacp_test_window_offset_from: (selector, windowSelector, which) => {
    const view = EacpTestWindow.find(selector);
    const canvas = EacpTestWindow.find(windowSelector);
    if (!view || !canvas) return NaN;
    const a = view.getBoundingClientRect();
    const b = canvas.getBoundingClientRect();
    return which === 0 ? a.left - b.left - canvas.clientLeft
                       : a.top - b.top - canvas.clientTop;
  },

  eacp_test_window_is_above__deps: ['$EacpTestWindow'],
  eacp_test_window_is_above: (upper, lower) => {
    const a = EacpTestWindow.find(upper);
    const b = EacpTestWindow.find(lower);
    return a && b && (b.compareDocumentPosition(a) & Node.DOCUMENT_POSITION_FOLLOWING)
      ? 1
      : 0;
  },

  // Scrolls the window canvas into view first.
  eacp_test_window_pointer_reaches_window__deps: ['$EacpTestWindow'],
  eacp_test_window_pointer_reaches_window: (windowSelector, x, y) => {
    const canvas = EacpTestWindow.find(windowSelector);
    canvas.scrollIntoView({ block: 'start', inline: 'start' });
    const rect = canvas.getBoundingClientRect();
    return document.elementFromPoint(rect.left + x, rect.top + y) === canvas ? 1 : 0;
  },

  eacp_test_window_pointer_from__deps: ['$EacpTestWindow', '$UTF8ToString'],
  eacp_test_window_pointer_from: (selector, type, x, y, button, buttons, pointerId,
                                  touch, primary) => {
    const canvas = EacpTestWindow.find(selector);
    const rect = canvas.getBoundingClientRect();
    canvas.dispatchEvent(new PointerEvent(UTF8ToString(type), {
      bubbles: true,
      cancelable: true,
      pointerId,
      pointerType: touch ? 'touch' : 'mouse',
      isPrimary: primary !== 0,
      clientX: rect.left + x,
      clientY: rect.top + y,
      button,
      buttons,
    }));
  },

  // which: 0 the canvas loses focus, 1 the page's window does, 2 the canvas
  // loses pointer 1's capture.
  eacp_test_window_take_away_press__deps: ['$EacpTestWindow'],
  eacp_test_window_take_away_press: (selector, which) => {
    const canvas = EacpTestWindow.find(selector);
    if (which === 0)
      canvas.dispatchEvent(new FocusEvent('blur'));
    else if (which === 1)
      window.dispatchEvent(new FocusEvent('blur'));
    else
      canvas.dispatchEvent(new PointerEvent('lostpointercapture', {
        pointerId: 1,
        pointerType: 'mouse',
        isPrimary: true,
      }));
  },

  eacp_test_window_wheel__deps: ['$EacpTestWindow'],
  eacp_test_window_wheel: (selector, x, y, deltaY, deltaMode) => {
    const canvas = EacpTestWindow.find(selector);
    const rect = canvas.getBoundingClientRect();
    canvas.dispatchEvent(new WheelEvent('wheel', {
      bubbles: true,
      cancelable: true,
      clientX: rect.left + x,
      clientY: rect.top + y,
      deltaY,
      deltaMode,
    }));
  },

  eacp_test_window_key__deps: ['$EacpTestWindow', '$UTF8ToString'],
  eacp_test_window_key: (selector, type, code, key, shift) =>
    EacpTestWindow.dispatchKey(selector, {
      type: UTF8ToString(type),
      code: UTF8ToString(code),
      key: UTF8ToString(key),
      shiftKey: shift !== 0,
    }),

  eacp_test_window_paste_key__deps: ['$EacpTestWindow', '$UTF8ToString'],
  eacp_test_window_paste_key: (selector, type) =>
    EacpTestWindow.dispatchKey(selector, {
      type: UTF8ToString(type),
      code: 'KeyV',
      key: 'v',
      ctrlKey: true,
    }),

  eacp_test_window_paste__deps: ['$EacpTestWindow', '$UTF8ToString'],
  eacp_test_window_paste: (selector, text) => {
    const canvas = EacpTestWindow.find(selector);
    const data = new DataTransfer();
    data.setData('text/plain', UTF8ToString(text));
    const event = new ClipboardEvent('paste', {
      bubbles: true,
      cancelable: true,
      clipboardData: data,
    });
    canvas.dispatchEvent(event);
    return event.defaultPrevented ? 1 : 0;
  },
});
