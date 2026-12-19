addToLibrary({
  eacp_test_http_enter_from_browser__deps: ['$callUserCallback',
                                            'eacp_test_http_browser_callback'],
  eacp_test_http_enter_from_browser: () => {
    setTimeout(() => callUserCallback(_eacp_test_http_browser_callback), 0);
  },

  eacp_test_run_exit_callbacks__deps: ['$onExits'],
  eacp_test_run_exit_callbacks: () => {
    for (const callback of onExits) callback();
  },
});
