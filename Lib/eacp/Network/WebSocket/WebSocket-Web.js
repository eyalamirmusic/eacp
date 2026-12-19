// One browser WebSocket per id. Each reports exactly one of closed or failed,
// never inside the call that opened it, and nothing once released.

addToLibrary({
  $EacpWebSocket__deps: ['$withStackSave', '$stringToUTF8OnStack', '$addOnExit',
                         'malloc', 'free',
                         'eacp_web_socket_opened', 'eacp_web_socket_message',
                         'eacp_web_socket_closed', 'eacp_web_socket_failed'],
  $EacpWebSocket__postset: 'addOnExit(EacpWebSocket.releaseAll);',
  $EacpWebSocket: {
    entries: new Map(),

    stopTimer(entry) {
      if (entry.connectTimer !== null) clearTimeout(entry.connectTimer);
      entry.connectTimer = null;
    },

    end(id, report) {
      const entry = EacpWebSocket.entries.get(id);
      if (!entry) return;
      EacpWebSocket.stopTimer(entry);
      EacpWebSocket.entries.delete(id);
      report();
    },

    failed(id, error) {
      EacpWebSocket.end(id, () => withStackSave(
          () => _eacp_web_socket_failed(id, stringToUTF8OnStack(error))));
    },

    deliver(id, bytes, binary) {
      const ptr = _malloc(Math.max(1, bytes.length));
      HEAPU8.set(bytes, ptr);
      _eacp_web_socket_message(id, ptr, bytes.length, binary);
      _free(ptr);
    },

    attach(id, entry) {
      const socket = entry.socket;
      socket.binaryType = 'arraybuffer';

      socket.onopen = () => {
        EacpWebSocket.stopTimer(entry);
        if (!EacpWebSocket.entries.has(id)) return;
        withStackSave(() => _eacp_web_socket_opened(id, stringToUTF8OnStack(socket.protocol)));
      };

      socket.onmessage = event => {
        if (!EacpWebSocket.entries.has(id)) return;
        if (typeof event.data === 'string')
          EacpWebSocket.deliver(id, new TextEncoder().encode(event.data), 0);
        else
          EacpWebSocket.deliver(id, new Uint8Array(event.data), 1);
      };

      socket.onerror = () => EacpWebSocket.failed(id, 'The WebSocket connection failed');

      socket.onclose = event => EacpWebSocket.end(id, () => withStackSave(
          () => _eacp_web_socket_closed(id, event.code, stringToUTF8OnStack(event.reason))));
    },

    detach(socket) {
      socket.onopen = socket.onmessage = socket.onerror = socket.onclose = null;
      if (socket.readyState === WebSocket.CONNECTING || socket.readyState === WebSocket.OPEN)
        socket.close(1000);
    },

    release(entry) {
      EacpWebSocket.stopTimer(entry);
      if (entry.socket) EacpWebSocket.detach(entry.socket);
    },

    releaseAll() {
      const entries = [...EacpWebSocket.entries.values()];
      EacpWebSocket.entries.clear();
      for (const entry of entries) EacpWebSocket.release(entry);
    },
  },

  eacp_web_socket_open__deps: ['$EacpWebSocket', '$UTF8ToString'],
  eacp_web_socket_open: (id, urlPtr, protocolsPtr, connectTimeoutMs) => {
    const url = UTF8ToString(urlPtr);
    const protocols = UTF8ToString(protocolsPtr).split('\n').filter(Boolean);
    const entry = {socket: null, connectTimer: null};
    EacpWebSocket.entries.set(id, entry);

    try {
      entry.socket = new WebSocket(url, protocols);
    } catch (error) {
      const message = error.message || String(error);
      queueMicrotask(() => EacpWebSocket.failed(id, message));
      return;
    }

    EacpWebSocket.attach(id, entry);

    if (connectTimeoutMs > 0)
      entry.connectTimer = setTimeout(() => {
        entry.connectTimer = null;
        EacpWebSocket.detach(entry.socket);
        EacpWebSocket.failed(id, 'connection timed out');
      }, connectTimeoutMs);
  },

  eacp_web_socket_send__deps: ['$EacpWebSocket'],
  eacp_web_socket_send: (id, data, length, binary) => {
    const socket = EacpWebSocket.entries.get(id)?.socket;
    if (!socket || socket.readyState !== WebSocket.OPEN) return;
    const bytes = HEAPU8.slice(data, data + length);
    socket.send(binary ? bytes : new TextDecoder().decode(bytes));
  },

  eacp_web_socket_close__deps: ['$EacpWebSocket', '$UTF8ToString'],
  eacp_web_socket_close: (id, code, reasonPtr) => {
    const socket = EacpWebSocket.entries.get(id)?.socket;
    if (!socket) return;
    try {
      socket.close(code, UTF8ToString(reasonPtr));
    } catch {
      socket.close(1000);
    }
  },

  eacp_web_socket_release__deps: ['$EacpWebSocket'],
  eacp_web_socket_release: (id) => {
    const entry = EacpWebSocket.entries.get(id);
    if (!entry) return;
    EacpWebSocket.entries.delete(id);
    EacpWebSocket.release(entry);
  },
});
