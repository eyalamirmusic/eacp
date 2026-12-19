addToLibrary({
  $EacpTestStorage: {
    reloadKey: 'eacpPersistentStorageHarness',
    stored: -1,
    writingBack: 0,
    holding: 0,
  },

  eacp_test_storage_is_persistent__deps: ['$UTF8ToString'],
  eacp_test_storage_is_persistent: (path) => {
    if (typeof IDBFS === 'undefined') return 0;
    try {
      return FS.lookupPath(UTF8ToString(path)).node.mount.type === IDBFS ? 1 : 0;
    } catch (e) {
      return 0;
    }
  },

  eacp_test_storage_has_indexed_db: () =>
    typeof indexedDB !== 'undefined' ? 1 : 0,

  eacp_test_storage_reloaded__deps: ['$EacpTestStorage'],
  eacp_test_storage_reloaded: () => {
    if (typeof sessionStorage === 'undefined') return 0;
    const key = EacpTestStorage.reloadKey;
    const reloaded = sessionStorage.getItem(key) === '1';
    sessionStorage.removeItem(key);
    return reloaded ? 1 : 0;
  },

  eacp_test_storage_reload__deps: ['$EacpTestStorage'],
  eacp_test_storage_reload: () => {
    sessionStorage.setItem(EacpTestStorage.reloadKey, '1');
    location.reload();
  },

  eacp_test_storage_check_stored__deps: ['$EacpTestStorage', '$UTF8ToString'],
  eacp_test_storage_check_stored: (database, first, second) => {
    const keys = [UTF8ToString(first), UTF8ToString(second)];
    EacpTestStorage.stored = -1;
    const request = indexedDB.open(UTF8ToString(database));
    request.onerror = () => { EacpTestStorage.stored = 0; };
    request.onsuccess = () => {
      const db = request.result;
      let found = 0;
      try {
        const transaction = db.transaction(['FILE_DATA'], 'readonly');
        const store = transaction.objectStore('FILE_DATA');
        for (const key of keys) {
          const get = store.getKey(key);
          get.onsuccess = () => { if (get.result !== undefined) ++found; };
        }
        transaction.oncomplete = () => {
          db.close();
          EacpTestStorage.stored = found === keys.length ? 1 : 0;
        };
      } catch (e) {
        db.close();
        EacpTestStorage.stored = 0;
      }
    };
  },

  eacp_test_storage_stored__deps: ['$EacpTestStorage'],
  eacp_test_storage_stored: () => EacpTestStorage.stored,

  eacp_test_storage_watch_write_back__deps: ['$EacpTestStorage'],
  eacp_test_storage_watch_write_back: () => {
    EacpTestStorage.writingBack = 0;
    IDBFS.onAutoPersistStateChanged = (active) => {
      if (active) EacpTestStorage.writingBack = 1;
    };
  },

  eacp_test_storage_writing_back__deps: ['$EacpTestStorage'],
  eacp_test_storage_writing_back: () => EacpTestStorage.writingBack,

  eacp_test_storage_hold_database__deps: ['$EacpTestStorage', '$UTF8ToString'],
  eacp_test_storage_hold_database: (database, ms) => {
    EacpTestStorage.holding = 0;
    const request = indexedDB.open(UTF8ToString(database));
    request.onsuccess = () => {
      const db = request.result;
      const store =
          db.transaction(['FILE_DATA'], 'readwrite').objectStore('FILE_DATA');
      const until = performance.now() + ms;
      const spin = () => {
        if (performance.now() < until) store.get('hold').onsuccess = spin;
        else db.close();
      };
      spin();
      EacpTestStorage.holding = 1;
    };
  },

  eacp_test_storage_holding__deps: ['$EacpTestStorage'],
  eacp_test_storage_holding: () => EacpTestStorage.holding,
});
