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

  eacp_webgpu_device_is_lost: () => Module['eacpWebGPUDeviceLost'] ? 1 : 0,

  eacp_webgpu_create_pipeline_later__deps: ['$WebGPU', '$callUserCallback',
                                            '$withStackSave',
                                            '$stringToUTF8OnStack',
                                            'emwgpuCreateComputePipeline',
                                            'emwgpuCreateRenderPipeline',
                                            'eacp_webgpu_pipeline_answered'],
  eacp_webgpu_create_pipeline_later: (isCompute, descriptor, state) => {
    const device = Module['preinitializedWebGPUDevice'];
    const made = isCompute
        ? device.createComputePipelineAsync(
              WebGPU.makeComputePipelineDesc(descriptor))
        : device.createRenderPipelineAsync(
              WebGPU.makeRenderPipelineDesc(descriptor));
    const importPipeline = (pipeline) => isCompute
        ? WebGPU.importJsComputePipeline(pipeline)
        : WebGPU.importJsRenderPipeline(pipeline);
    made.then(
        (pipeline) => callUserCallback(() =>
            _eacp_webgpu_pipeline_answered(state, importPipeline(pipeline), 0)),
        (failure) => callUserCallback(() => withStackSave(() =>
            _eacp_webgpu_pipeline_answered(
                state, 0, stringToUTF8OnStack(String(failure.message))))));
  },

  eacp_webgpu_map_ticks_later__deps: ['$WebGPU', '$callUserCallback',
                                      'eacp_webgpu_ticks_answered'],
  eacp_webgpu_map_ticks_later: (bufferPtr, byteCount, ticks, state) => {
    const buffer = WebGPU.getJsObject(bufferPtr);
    const answer = () => {
#if EXIT_RUNTIME
      if (runtimeExited) return;
#endif
      callUserCallback(() => {
        if (buffer.mapState === 'mapped') {
          HEAPU8.set(new Uint8Array(buffer.getMappedRange(0, byteCount)),
                     ticks >>> 0);
          buffer.unmap();
        }
        _eacp_webgpu_ticks_answered(state);
      });
    };
    buffer.mapAsync(GPUMapMode.READ, 0, byteCount).then(answer, answer);
  },
});
