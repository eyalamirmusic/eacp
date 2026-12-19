addToLibrary({
  eacp_webgpu_has_device: () => Module['preinitializedWebGPUDevice'] ? 1 : 0,

  eacp_webgpu_adapter_name__deps: ['$stringToNewUTF8'],
  eacp_webgpu_adapter_name: () =>
      stringToNewUTF8(Module['eacpWebGPUAdapterName'] || 'WebGPU'),

  eacp_webgpu_pop_scope_later__deps: ['$callUserCallback', '$withStackSave',
                                      '$stringToUTF8OnStack',
                                      'eacp_webgpu_scope_answered'],
  eacp_webgpu_pop_scope_later: (state) => {
    const answer = (message) => callUserCallback(() => {
      if (message === null) {
        _eacp_webgpu_scope_answered(state, 0);
        return;
      }
      withStackSave(() =>
          _eacp_webgpu_scope_answered(state, stringToUTF8OnStack(message)));
    });
    Module['preinitializedWebGPUDevice'].popErrorScope().then(
        (error) => answer(error ? String(error.message) : null),
        (failure) => answer(String(failure)));
  },
});
