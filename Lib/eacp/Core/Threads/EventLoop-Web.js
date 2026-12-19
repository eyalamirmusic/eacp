addToLibrary({
  $EacpWebCallAfter: {
    timeout: undefined,
  },

  eacp_web_arm_call_after_timeout__deps: ['$EacpWebCallAfter', '$callUserCallback',
                                          'eacp_web_fire_call_after'],
  eacp_web_arm_call_after_timeout: (delayMs) => {
    clearTimeout(EacpWebCallAfter.timeout);
    EacpWebCallAfter.timeout = setTimeout(() => {
      EacpWebCallAfter.timeout = undefined;
      callUserCallback(_eacp_web_fire_call_after);
    }, delayMs);
  },

  eacp_web_disarm_call_after_timeout__deps: ['$EacpWebCallAfter'],
  eacp_web_disarm_call_after_timeout: () => {
    clearTimeout(EacpWebCallAfter.timeout);
    EacpWebCallAfter.timeout = undefined;
  },
});
