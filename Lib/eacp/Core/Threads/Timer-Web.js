addToLibrary({
  $EacpWebTimers: {
    intervals: new Map(),
    nextId: 0,
  },

  eacp_web_start_interval__deps: ['$EacpWebTimers', '$callUserCallback',
                                  'eacp_web_timer_tick'],
  eacp_web_start_interval: (state, intervalMs) => {
    const id = ++EacpWebTimers.nextId;
    const tick = () => callUserCallback(() => _eacp_web_timer_tick(state));
    EacpWebTimers.intervals.set(id, setInterval(tick, intervalMs));
    return id;
  },

  eacp_web_stop_interval__deps: ['$EacpWebTimers'],
  eacp_web_stop_interval: (id) => {
    clearInterval(EacpWebTimers.intervals.get(id));
    EacpWebTimers.intervals.delete(id);
  },
});
