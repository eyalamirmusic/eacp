addToLibrary({
  eacp_web_open_url__deps: ['$UTF8ToString'],
  eacp_web_open_url: (url) => {
    if (typeof window !== 'undefined')
      window.open(UTF8ToString(url), '_blank', 'noopener');
  },
});
