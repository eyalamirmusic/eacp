addToLibrary({
  $EacpWebHoldOpen: {
    interval: null,
  },

  eacp_web_hold_node_open__deps: ['$EacpWebHoldOpen', '$addOnExit'],
  eacp_web_hold_node_open: () => {
    if (typeof process !== 'object' || EacpWebHoldOpen.interval) return;

    EacpWebHoldOpen.interval = setInterval(() => {}, 1 << 30);
    addOnExit(() => clearInterval(EacpWebHoldOpen.interval));
  },
});
