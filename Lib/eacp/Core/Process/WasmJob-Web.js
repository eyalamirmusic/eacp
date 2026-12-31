// One worker per job id. A job reports exactly one of exited or crashed, never
// inside the call that started it, and nothing once released.

addToLibrary({
  $EacpWasmJobs__deps: ['$addOnExit', '$callUserCallback', '$withStackSave',
                        '$stringToUTF8OnStack', 'malloc', 'free',
                        '$eacpServeWasmJobs', '$eacpServeWasiPrograms',
                        'eacp_web_wasm_job_output', 'eacp_web_wasm_job_output_file',
                        'eacp_web_wasm_job_exited', 'eacp_web_wasm_job_crashed'],
  $EacpWasmJobs__postset: 'addOnExit(EacpWasmJobs.releaseAll);',
  $EacpWasmJobs: {
    modules: new Map(),
    jobs: new Map(),

    startNodeWorker(source, onMessage, onError) {
      const {Worker: NodeWorker} = process.getBuiltinModule('node:worker_threads');
      const worker = new NodeWorker(source, {eval: true});
      worker.on('message', onMessage);
      worker.on('error', onError);
      return {post: worker.postMessage.bind(worker), end: () => worker.terminate()};
    },

    startPageWorker(source, onMessage, onError) {
      const url = URL.createObjectURL(new Blob([source], {type: 'text/javascript'}));
      const worker = new Worker(url);
      worker.onmessage = ({data}) => onMessage(data);
      worker.onmessageerror = () => onError(new Error('The worker sent an unreadable message'));
      worker.onerror = event =>
          onError(new Error(event.message || 'The worker could not start'));
      return {
        post: worker.postMessage.bind(worker),
        end() {
          worker.terminate();
          URL.revokeObjectURL(url);
        },
      };
    },

    startWorker(script, onMessage, onError) {
      const source = `(${eacpServeWasmJobs})(${ENVIRONMENT_IS_NODE});\n`
          + (script || `(${eacpServeWasiPrograms})();`);
      return ENVIRONMENT_IS_NODE
          ? EacpWasmJobs.startNodeWorker(source, onMessage, onError)
          : EacpWasmJobs.startPageWorker(source, onMessage, onError);
    },

    start(id, module, script) {
      const job = EacpWasmJobs.jobs.get(id);
      const crash = error => setTimeout(() => EacpWasmJobs.crashed(id, {
        message: String(error?.message ?? error),
        stackOverflowed: false,
      }), 0);

      const ready = new Promise(resolve => job.markReady = resolve);
      const handlers = {
        ready: () => job.markReady(),
        output: message => EacpWasmJobs.output(id, message),
        exited: message => EacpWasmJobs.exited(id, message),
        crashed: message => EacpWasmJobs.crashed(id, message),
      };

      try {
        job.worker = EacpWasmJobs.startWorker(
            script, message => handlers[message.type](message), crash);
      } catch (error) {
        crash(error);
        return;
      }

      Promise.all([module, ready]).then(([compiled]) => {
        const {args, environment, outputs, files, stdin} = job;
        const contents = [stdin, ...files.values()].map(bytes => bytes.buffer);
        if (EacpWasmJobs.jobs.has(id))
          job.worker.post({module: compiled, args, environment, outputs, files, stdin,
                           baseUrl: globalThis.document?.baseURI ?? ''}, contents);
      }).catch(crash);
    },

    release(id) {
      const job = EacpWasmJobs.jobs.get(id);
      EacpWasmJobs.jobs.delete(id);
      job?.worker?.end();
    },

    releaseAll() {
      for (const id of [...EacpWasmJobs.jobs.keys()]) EacpWasmJobs.release(id);
    },

    withBytes(bytes, body) {
      const ptr = _malloc(Math.max(1, bytes.length));
      HEAPU8.set(bytes, ptr);
      body(ptr, bytes.length);
      _free(ptr);
    },

    reportText(id, stream, text) {
      if (text)
        EacpWasmJobs.withBytes(new TextEncoder().encode(text), (ptr, size) =>
            _eacp_web_wasm_job_output(id, ptr, size, stream === 'stderr' ? 1 : 0));
    },

    output(id, {stream, bytes}) {
      const job = EacpWasmJobs.jobs.get(id);
      if (!job) return;
      const text = job.decoders[stream].decode(bytes, {stream: true});
      callUserCallback(() => EacpWasmJobs.reportText(id, stream, text));
    },

    finish(id, report) {
      const job = EacpWasmJobs.jobs.get(id);
      if (!job) return;
      EacpWasmJobs.release(id);
      callUserCallback(() => {
        for (const stream of ['stdout', 'stderr'])
          EacpWasmJobs.reportText(id, stream, job.decoders[stream].decode());
        withStackSave(report);
      });
    },

    exited(id, {exitCode, files}) {
      EacpWasmJobs.finish(id, () => {
        for (const [path, bytes] of files)
          EacpWasmJobs.withBytes(bytes, (ptr, size) => withStackSave(() =>
              _eacp_web_wasm_job_output_file(id, ptr, size, stringToUTF8OnStack(path))));
        _eacp_web_wasm_job_exited(id, exitCode);
      });
    },

    crashed(id, {message, stackOverflowed}) {
      EacpWasmJobs.finish(id, () => _eacp_web_wasm_job_crashed(
          id, stringToUTF8OnStack(message), stackOverflowed ? 1 : 0));
    },
  },

  eacp_web_wasm_module_compile__deps: ['$EacpWasmJobs'],
  eacp_web_wasm_module_compile: (id, bytes, size) => {
    const module = WebAssembly.compile(HEAPU8.slice(bytes, bytes + size));
    module.catch(() => {});
    EacpWasmJobs.modules.set(id, module);
  },

  eacp_web_wasm_module_release__deps: ['$EacpWasmJobs'],
  eacp_web_wasm_module_release: (id) => {
    EacpWasmJobs.modules.delete(id);
  },

  eacp_web_wasm_job_create__deps: ['$EacpWasmJobs'],
  eacp_web_wasm_job_create: (id) => {
    const makeDecoder = () => new TextDecoder('utf-8', {ignoreBOM: true});
    EacpWasmJobs.jobs.set(id, {
      args: [], environment: [], outputs: [], files: new Map(), stdin: new Uint8Array(),
      decoders: {stdout: makeDecoder(), stderr: makeDecoder()},
      worker: null,
    });
  },

  eacp_web_wasm_job_set_input__deps: ['$EacpWasmJobs'],
  eacp_web_wasm_job_set_input: (id, bytes, size) => {
    EacpWasmJobs.jobs.get(id).stdin = HEAPU8.slice(bytes, bytes + size);
  },

  eacp_web_wasm_job_add_text__deps: ['$EacpWasmJobs', '$UTF8ToString'],
  eacp_web_wasm_job_add_text: (id, list, text) => {
    EacpWasmJobs.jobs.get(id)[UTF8ToString(list)].push(UTF8ToString(text));
  },

  eacp_web_wasm_job_add_file__deps: ['$EacpWasmJobs', '$UTF8ToString'],
  eacp_web_wasm_job_add_file: (id, path, bytes, size) => {
    EacpWasmJobs.jobs.get(id).files.set(UTF8ToString(path),
                                        HEAPU8.slice(bytes, bytes + size));
  },

  eacp_web_wasm_job_start__deps: ['$EacpWasmJobs', '$UTF8ToString'],
  eacp_web_wasm_job_start: (id, moduleId, script) => {
    EacpWasmJobs.start(id, EacpWasmJobs.modules.get(moduleId), UTF8ToString(script));
  },

  eacp_web_wasm_job_release__deps: ['$EacpWasmJobs'],
  eacp_web_wasm_job_release: (id) => {
    EacpWasmJobs.release(id);
  },
});
