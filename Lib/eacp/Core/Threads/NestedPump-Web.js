addToLibrary({
  $EacpWebPump: {
    waiter: null,
    wakePending: false,
  },

  eacp_web_wake_from_script__deps: ['$EacpWebPump'],
  eacp_web_wake_from_script: () => {
    const waiter = EacpWebPump.waiter;
    if (waiter) {
      EacpWebPump.waiter = null;
      waiter();
    } else {
      EacpWebPump.wakePending = true;
    }
  },

  eacp_web_wait_in_script__deps: ['$EacpWebPump'],
  eacp_web_wait_in_script__async: 'auto',
  eacp_web_wait_in_script: async (timeoutMs) => {
    if (EacpWebPump.wakePending) {
      EacpWebPump.wakePending = false;
      return;
    }
    await new Promise(resolve => {
      let timer = null;
      const finish = () => {
        EacpWebPump.waiter = null;
        if (timer !== null) clearTimeout(timer);
        resolve();
      };
      if (timeoutMs >= 0) timer = setTimeout(finish, timeoutMs);
      EacpWebPump.waiter = finish;
    });
  },

  eacp_web_watch_for_main_returning__deps: ['$addOnPostRun'],
  eacp_web_watch_for_main_returning: (running) => {
    addOnPostRun(() => {
      HEAP8[running] = 0;
    });
  },
});
