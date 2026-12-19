addToLibrary({
  $EacpTestFiles: {
    pickers: [],

    data(names, types, contents) {
      const data = new DataTransfer();
      const nameList = names.split('\n');
      const typeList = types.split('\n');
      const contentList = contents.split('\n');
      const count = Math.max(nameList.length, typeList.length);
      for (let index = 0; index < count; ++index)
        data.items.add(new File([contentList[index] || ''], nameList[index] || '',
                                { type: typeList[index] || '' }));
      return data;
    },
  },

  eacp_test_files_has_dom: () => (typeof document !== 'undefined' ? 1 : 0),

  eacp_test_files_pin_canvas__deps: ['$UTF8ToString'],
  eacp_test_files_pin_canvas: (selector) => {
    const holder = document.querySelector(UTF8ToString(selector)).parentElement;
    holder.style.position = 'fixed';
    holder.style.left = '0px';
    holder.style.top = '0px';
  },

  // 0: default left alone; 1: prevented, no drop allowed; 2: prevented, a copy.
  eacp_test_files_drag__deps: ['$EacpTestFiles', '$UTF8ToString'],
  eacp_test_files_drag: (selector, type, x, y, names, types, contents) => {
    const canvas = document.querySelector(UTF8ToString(selector));
    const rect = canvas.getBoundingClientRect();
    const data = EacpTestFiles.data(UTF8ToString(names), UTF8ToString(types),
                                    UTF8ToString(contents));
    Object.defineProperty(data, 'dropEffect', { value: 'none', writable: true });
    const event = new DragEvent(UTF8ToString(type), {
      bubbles: true,
      cancelable: true,
      dataTransfer: data,
      clientX: rect.left + x,
      clientY: rect.top + y,
    });
    canvas.dispatchEvent(event);
    if (!event.defaultPrevented) return 0;
    return data.dropEffect === 'copy' ? 2 : 1;
  },

  eacp_test_files_stub_picker__deps: ['$EacpTestFiles'],
  eacp_test_files_stub_picker: (refuse) => {
    HTMLInputElement.prototype.showPicker = function () {
      if (refuse) throw new DOMException('no user gesture', 'NotAllowedError');
      EacpTestFiles.pickers.push(this);
    };
  },

  eacp_test_files_picker_is__deps: ['$EacpTestFiles', '$UTF8ToString'],
  eacp_test_files_picker_is: (accept, multiple) => {
    const pickers = EacpTestFiles.pickers;
    const input = pickers[pickers.length - 1];
    return input && input.type === 'file' && input.isConnected
      && input.accept === UTF8ToString(accept) && input.multiple === (multiple !== 0)
      ? 1
      : 0;
  },

  eacp_test_files_pick__deps: ['$EacpTestFiles', '$UTF8ToString'],
  eacp_test_files_pick: (names, contents) => {
    const input = EacpTestFiles.pickers.shift();
    input.files =
      EacpTestFiles.data(UTF8ToString(names), '', UTF8ToString(contents)).files;
    input.dispatchEvent(new Event('change', { bubbles: true }));
  },

  eacp_test_files_cancel_pick__deps: ['$EacpTestFiles'],
  eacp_test_files_cancel_pick: () => {
    EacpTestFiles.pickers.shift().dispatchEvent(new Event('cancel'));
  },

  eacp_test_files_file_inputs: () => document.querySelectorAll('input[type=file]').length,
});
