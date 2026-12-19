addToLibrary({
  $EacpWebFiles__deps: ['$FS', '$addOnExit', '$callUserCallback', '$withStackSave',
                        '$stringToUTF8OnStack', '$UTF8ToString',
                        'eacp_web_temp_directory'],
  $EacpWebFiles__postset: 'addOnExit(EacpWebFiles.releaseAll);',
  $EacpWebFiles: {
    live: true,

    inputs: new Map(),

    nextFolder: 0,

    extensions: {
      'image/png': 'png', 'image/jpeg': 'jpg', 'image/gif': 'gif',
      'image/webp': 'webp', 'image/bmp': 'bmp', 'image/tiff': 'tiff',
      'image/svg+xml': 'svg', 'image/heic': 'heic', 'image/avif': 'avif',
      'audio/wav': 'wav', 'audio/x-wav': 'wav', 'audio/wave': 'wav',
      'audio/mpeg': 'mp3', 'audio/mp4': 'm4a', 'audio/x-m4a': 'm4a',
      'audio/aiff': 'aiff', 'audio/x-aiff': 'aiff', 'audio/flac': 'flac',
      'audio/ogg': 'ogg', 'video/mp4': 'mp4', 'video/quicktime': 'mov',
      'video/webm': 'webm', 'text/plain': 'txt', 'text/csv': 'csv',
      'text/html': 'html', 'text/markdown': 'md', 'text/xml': 'xml',
      'application/xml': 'xml', 'application/json': 'json',
      'application/pdf': 'pdf', 'application/zip': 'zip',
      'model/gltf+json': 'gltf', 'model/gltf-binary': 'glb',
    },

    extensionFor(type) {
      return EacpWebFiles.extensions[(type || '').toLowerCase()] || '';
    },

    hasDom() {
      return typeof document !== 'undefined' && !!document.body;
    },

    freshFolder(kind) {
      const base = UTF8ToString(_eacp_web_temp_directory()) + '/' + kind;
      let path;
      do path = base + '/' + (++EacpWebFiles.nextFolder);
      while (FS.analyzePath(path).exists);
      return path;
    },

    uniqueName(name, taken) {
      const dot = name.lastIndexOf('.');
      const stem = dot > 0 ? name.slice(0, dot) : name;
      const extension = dot > 0 ? name.slice(dot) : '';
      let candidate = name;
      for (let count = 2; taken.has(candidate.toLowerCase()); ++count)
        candidate = `${stem} ${count}${extension}`;
      taken.add(candidate.toLowerCase());
      return candidate;
    },

    async store(files, folder) {
      const contents = await Promise.all(files.map(file =>
          file.arrayBuffer().then(buffer => new Uint8Array(buffer), () => null)));
      if (!EacpWebFiles.live) return [];

      const taken = new Set();
      const paths = [];
      contents.forEach((data, index) => {
        if (!data) return;
        const name = (files[index].name || '').replace(/[\/\0]/g, '_') || 'File';
        const path = folder + '/' + EacpWebFiles.uniqueName(name, taken);
        try {
          if (!paths.length) FS.mkdirTree(folder);
          FS.writeFile(path, data);
          paths.push(path);
        } catch (error) {
          err(`eacp: could not store ${path}: ${error}`);
        }
      });
      return paths;
    },

    deliver(paths, add, done) {
      if (!EacpWebFiles.live) return;
      callUserCallback(() => {
        for (const path of paths) withStackSave(() => add(stringToUTF8OnStack(path)));
        done();
      });
    },

    // `extensions` are lower case, with the dot.
    accepted(file, extensions) {
      const name = (file.name || '').toLowerCase();
      return !extensions.length || extensions.some(extension => name.endsWith(extension));
    },

    open(input) {
      const activation = navigator.userActivation;
      try {
        if (typeof input.showPicker === 'function') input.showPicker();
        else if (activation && !activation.isActive) return false;
        else input.click();
        return true;
      } catch {
        return false;
      }
    },

    choose(id, accept, multiple) {
      if (!EacpWebFiles.hasDom()) return 0;

      const input = document.createElement('input');
      input.type = 'file';
      input.accept = accept;
      input.multiple = multiple !== 0;
      input.style.display = 'none';

      const extensions = accept ? accept.toLowerCase().split(',') : [];
      const answer = files => {
        if (!EacpWebFiles.close(input)) return;
        const kept = files.filter(file => EacpWebFiles.accepted(file, extensions));
        const picked = kept.length
            ? EacpWebFiles.store(kept, EacpWebFiles.freshFolder('eacp-picked-files'))
            : Promise.resolve([]);
        picked.then(paths => EacpWebFiles.deliver(paths,
            path => _eacp_web_files_chosen_add(id, path),
            () => _eacp_web_files_chosen_done(id)));
      };
      const changed = () => answer([...(input.files || [])]);
      const cancelled = () => answer([]);

      input.addEventListener('change', changed);
      input.addEventListener('cancel', cancelled);
      EacpWebFiles.inputs.set(input, () => {
        input.removeEventListener('change', changed);
        input.removeEventListener('cancel', cancelled);
        input.remove();
      });
      document.body.appendChild(input);

      if (EacpWebFiles.open(input)) return 1;

      EacpWebFiles.close(input);
      console.warn('eacp: a file chooser opens only from a user gesture ' +
                   '(a click or a key), so this one answered nothing');
      return 0;
    },

    close(input) {
      const undo = EacpWebFiles.inputs.get(input);
      if (!undo) return false;
      EacpWebFiles.inputs.delete(input);
      undo();
      return true;
    },

    releaseAll() {
      EacpWebFiles.live = false;
      for (const input of [...EacpWebFiles.inputs.keys()]) EacpWebFiles.close(input);
    },
  },

  eacp_web_choose_files__deps: ['$EacpWebFiles', '$UTF8ToString',
                                'eacp_web_files_chosen_add', 'eacp_web_files_chosen_done'],
  eacp_web_choose_files: (id, accept, multiple) =>
      EacpWebFiles.choose(id, UTF8ToString(accept), multiple),
});
