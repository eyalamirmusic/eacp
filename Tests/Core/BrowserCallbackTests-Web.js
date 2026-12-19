addToLibrary({
  eacp_test_enter_from_browser__deps: ['$callUserCallback',
                                       'eacp_test_browser_callback'],
  eacp_test_enter_from_browser: () => {
    setTimeout(() => callUserCallback(_eacp_test_browser_callback), 0);
  },
});
