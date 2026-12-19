addToLibrary({
  eacp_test_page_canvas_make: () => {
    if (typeof document === 'undefined') return 0;
    const holder = document.createElement('div');
    holder.style.position = 'relative';
    const canvas = document.createElement('canvas');
    canvas.id = 'page-canvas';
    canvas.style.display = 'block';
    canvas.style.width = '480px';
    canvas.style.height = '360px';
    holder.appendChild(canvas);
    document.body.appendChild(holder);
    Module['canvas'] = canvas;
    return 1;
  },

  eacp_test_page_canvas_css_size__deps: ['$UTF8ToString'],
  eacp_test_page_canvas_css_size: (selector, height) => {
    const canvas = document.querySelector(UTF8ToString(selector));
    if (!(canvas instanceof HTMLCanvasElement)) return -1;
    return parseInt(height ? canvas.style.height : canvas.style.width);
  },
});
