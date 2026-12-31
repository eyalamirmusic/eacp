// What runs inside a job's worker: WasmJob-Web.js sends it there as the
// functions' own source text, so each may use nothing outside itself.

addToLibrary({
  $eacpServeWasmJobs: function(isNode) {
    const port = isNode
        ? process.getBuiltinModule('node:worker_threads').parentPort : globalThis;
    const encoder = new TextEncoder();

    const write = (stream, content) => port.postMessage({
      type: 'output',
      stream,
      bytes: typeof content === 'string' ? encoder.encode(content) : content,
    });

    const isStackOverflow = error =>
        (error instanceof RangeError && /call stack/i.test(error.message))
        || /too much recursion/i.test(error?.message);

    globalThis.serveWasmJob = run => {
      port.onmessage = async ({data}) => {
        try {
          const {exitCode = 0, files = new Map()} = await run({...data, write});
          port.postMessage({type: 'exited', exitCode, files});
        } catch (error) {
          port.postMessage({
            type: 'crashed',
            message: String(error?.message ?? error),
            stackOverflowed: isStackOverflow(error),
          });
        }
      };
      port.postMessage({type: 'ready'});
    };
  },

  $eacpServeWasiPrograms: function() {
    const namespace = 'wasi_snapshot_preview1';

    const Errno = {
      success: 0, badf: 8, exist: 20, inval: 28, isdir: 31, noent: 44, nosys: 52,
      notdir: 54, notempty: 55, spipe: 70, notcapable: 76,
    };
    const FileType = {characterDevice: 2, directory: 3, regularFile: 4};
    const OpenFlag = {create: 1, directory: 2, exclusive: 4, truncate: 8};
    const DescriptorFlag = {append: 1};
    const Whence = {set: 0, current: 1, end: 2};
    const Clock = {realtime: 0, monotonic: 1};
    const Right = {read: 1n << 1n, write: 1n << 6n};
    const allRights = (1n << 30n) - 1n;

    const stdinDescriptor = 0;
    const rootDescriptor = 3;
    const rootName = '/';

    class WasiError {
      constructor(errno) { this.errno = errno; }
    }

    class Exit {
      constructor(code) { this.code = code; }
    }

    const fail = errno => { throw new WasiError(errno); };
    const getNow = () => BigInt(Date.now()) * 1_000_000n;

    let lastInode = 0;

    class Node {
      constructor(type) {
        this.type = type;
        this.inode = ++lastInode;
        this.touch();
      }

      touch() { this.modified = getNow(); }
    }

    class Directory extends Node {
      constructor() {
        super(FileType.directory);
        this.size = 0;
        this.entries = new Map();
      }

      set(name, node) {
        this.entries.set(name, node);
        this.touch();
      }

      remove(name) {
        this.entries.delete(name);
        this.touch();
      }

      contains(node) {
        return node === this || [...this.entries.values()].some(
            entry => entry instanceof Directory && entry.contains(node));
      }
    }

    class File extends Node {
      constructor(bytes = new Uint8Array()) {
        super(FileType.regularFile);
        this.storage = bytes;
        this.size = bytes.length;
      }

      get bytes() { return this.storage.subarray(0, this.size); }

      resize(size) {
        if (size > this.storage.length) {
          const grown = new Uint8Array(Math.max(size, this.storage.length * 2));
          grown.set(this.bytes);
          this.storage = grown;
        }
        this.storage.fill(0, size, this.size);
        this.size = size;
        this.touch();
      }

      read(position, buffer) {
        const bytes = this.bytes.subarray(position, position + buffer.length);
        buffer.set(bytes);
        return bytes.length;
      }

      write(position, bytes) {
        if (position + bytes.length > this.size) this.resize(position + bytes.length);
        this.storage.set(bytes, position);
        this.touch();
      }
    }

    function walk(directory, path) {
      const parents = [];
      let node = directory;

      for (const name of path.split('/')) {
        if (name === '' || name === '.') continue;
        if (!(node instanceof Directory)) fail(Errno.notdir);

        if (name === '..') {
          node = parents.pop() ?? fail(Errno.notcapable);
        } else {
          parents.push(node);
          node = node.entries.get(name) ?? fail(Errno.noent);
        }
      }

      return node;
    }

    function find(directory, path) {
      try {
        return walk(directory, path);
      } catch (error) {
        if (error instanceof WasiError && error.errno === Errno.noent) return null;
        throw error;
      }
    }

    function locateEntry(directory, path) {
      const [, parentPath, name] = /^(.*?)([^/]*)\/*$/s.exec(path);
      if (name === '' || name === '.' || name === '..') fail(Errno.inval);
      const parent = walk(directory, parentPath);
      if (!(parent instanceof Directory)) fail(Errno.notdir);
      return {parent, name};
    }

    function makeTree(files) {
      const root = new Directory();

      for (const [path, bytes] of files) {
        const names = path.split('/').filter(name => name !== '' && name !== '.');
        const fileName = names.pop();
        let directory = root;

        for (const name of names) {
          if (!directory.entries.has(name)) directory.set(name, new Directory());
          directory = directory.entries.get(name);
        }

        directory.set(fileName, new File(bytes));
      }

      return root;
    }

    function collectFiles(root, paths) {
      const files = new Map();

      for (const path of paths) {
        const node = find(root, path);
        if (node instanceof File) files.set(path, node.bytes.slice());
      }

      return files;
    }

    function createFunctions({memory, args, environment, stdin, write, root}) {
      const makeStream = (rights, node, stream) => ({
        node, stream, rights, inheritedRights: 0n, flags: 0, position: 0,
        type: FileType.characterDevice,
      });

      const descriptors = new Map([
        [stdinDescriptor, makeStream(Right.read, new File(stdin), null)],
        [1, makeStream(Right.write, new File(), 'stdout')],
        [2, makeStream(Right.write, new File(), 'stderr')],
        [rootDescriptor, {
          node: root, type: root.type, rights: allRights, inheritedRights: allRights,
          flags: 0, position: 0,
        }],
      ]);

      const view = () => new DataView(memory().buffer);
      const getBytes = (address, size) => new Uint8Array(memory().buffer, address, size);
      const setSize = (address, size) => view().setUint32(address, size, true);
      const setLong = (address, value) => view().setBigUint64(address, value, true);
      const getString = (address, size) => new TextDecoder().decode(getBytes(address, size));

      const encoder = new TextEncoder();
      const encode = strings => strings.map(string => encoder.encode(`${string}\0`));
      const encodedArgs = encode(args);
      const encodedEnvironment = encode(environment);

      function writeSizes(strings, countAddress, sizeAddress) {
        setSize(countAddress, strings.length);
        setSize(sizeAddress, strings.reduce((size, string) => size + string.length, 0));
      }

      function writeStrings(strings, pointersAddress, address) {
        for (const string of strings) {
          setSize(pointersAddress, address);
          getBytes(address, string.length).set(string);
          pointersAddress += 4;
          address += string.length;
        }
      }

      const getBuffers = (address, count) => Array.from({length: count}, (_, index) =>
          getBytes(view().getUint32(address + index * 8, true),
                   view().getUint32(address + index * 8 + 4, true)));

      function getTime(clock) {
        if (clock === Clock.realtime) return getNow();
        if (clock === Clock.monotonic)
          return BigInt(Math.round(performance.now() * 1000)) * 1000n;
        return fail(Errno.inval);
      }

      const getOpen = descriptor => descriptors.get(descriptor) ?? fail(Errno.badf);

      function getContent(descriptor, right) {
        const open = getOpen(descriptor);
        if (open.type === FileType.directory) fail(Errno.isdir);
        if (!(open.rights & right)) fail(Errno.badf);
        return open;
      }

      function getFile(descriptor) {
        const open = getOpen(descriptor);
        if (open.type === FileType.characterDevice) fail(Errno.spipe);
        if (open.type === FileType.directory) fail(Errno.isdir);
        return open;
      }

      function getDirectory(descriptor) {
        const {node} = getOpen(descriptor);
        return node instanceof Directory ? node : fail(Errno.notdir);
      }

      function addDescriptor(open) {
        let descriptor = rootDescriptor + 1;
        while (descriptors.has(descriptor)) ++descriptor;
        descriptors.set(descriptor, open);
        return descriptor;
      }

      function read(descriptor, buffers, count, sizeAddress, position) {
        const {node} = getContent(descriptor, Right.read);
        let size = 0;
        for (const buffer of getBuffers(buffers, count))
          size += node.read(position + size, buffer);
        setSize(sizeAddress, size);
        return size;
      }

      function joinBuffers(address, count) {
        const parts = getBuffers(address, count);
        const bytes = new Uint8Array(parts.reduce((size, part) => size + part.length, 0));
        let offset = 0;

        for (const part of parts) {
          bytes.set(part, offset);
          offset += part.length;
        }

        return bytes;
      }

      function writeStatus(address, {inode, size, modified}, type) {
        getBytes(address, 64).fill(0);
        setLong(address + 8, BigInt(inode));
        view().setUint8(address + 16, type);
        setLong(address + 24, 1n);
        setLong(address + 32, BigInt(size));
        for (const offset of [40, 48, 56]) setLong(address + offset, modified);
      }

      const checkRoot = descriptor => {
        if (descriptor !== rootDescriptor) fail(Errno.badf);
      };

      return {
        args_sizes_get: (count, size) => writeSizes(encodedArgs, count, size),
        args_get: (pointers, address) => writeStrings(encodedArgs, pointers, address),
        environ_sizes_get: (count, size) => writeSizes(encodedEnvironment, count, size),
        environ_get: (pointers, address) =>
            writeStrings(encodedEnvironment, pointers, address),

        clock_res_get(clock, address) {
          getTime(clock);
          setLong(address, 1_000_000n);
        },

        clock_time_get(clock, precision, address) { setLong(address, getTime(clock)); },

        random_get(address, size) {
          const limitPerCall = 65536;
          for (let offset = 0; offset < size; offset += limitPerCall)
            crypto.getRandomValues(
                getBytes(address + offset, Math.min(limitPerCall, size - offset)));
        },

        sched_yield() {},

        proc_exit(code) { throw new Exit(code); },

        fd_prestat_get(descriptor, address) {
          checkRoot(descriptor);
          setSize(address, 0);
          setSize(address + 4, rootName.length);
        },

        fd_prestat_dir_name(descriptor, address, size) {
          checkRoot(descriptor);
          getBytes(address, size).set(encoder.encode(rootName).subarray(0, size));
        },

        fd_read(descriptor, buffers, count, sizeAddress) {
          const open = getOpen(descriptor);
          open.position += read(descriptor, buffers, count, sizeAddress, open.position);
        },

        fd_pread(descriptor, buffers, count, position, sizeAddress) {
          getFile(descriptor);
          read(descriptor, buffers, count, sizeAddress, Number(position));
        },

        fd_write(descriptor, buffers, count, sizeAddress) {
          const open = getContent(descriptor, Right.write);
          const bytes = joinBuffers(buffers, count);

          if (open.stream) {
            if (bytes.length > 0) write(open.stream, bytes);
          } else {
            if (open.flags & DescriptorFlag.append) open.position = open.node.size;
            open.node.write(open.position, bytes);
            open.position += bytes.length;
          }

          setSize(sizeAddress, bytes.length);
        },

        fd_pwrite(descriptor, buffers, count, position, sizeAddress) {
          getFile(descriptor);
          const bytes = joinBuffers(buffers, count);
          getContent(descriptor, Right.write).node.write(Number(position), bytes);
          setSize(sizeAddress, bytes.length);
        },

        fd_seek(descriptor, offset, whence, address) {
          const open = getFile(descriptor);
          const origins = {
            [Whence.set]: 0,
            [Whence.current]: open.position,
            [Whence.end]: open.node.size,
          };
          const position = (origins[whence] ?? fail(Errno.inval)) + Number(offset);
          if (position < 0) fail(Errno.inval);
          open.position = position;
          setLong(address, BigInt(position));
        },

        fd_tell(descriptor, address) {
          setLong(address, BigInt(getFile(descriptor).position));
        },

        fd_close(descriptor) {
          getOpen(descriptor);
          descriptors.delete(descriptor);
        },

        fd_renumber(from, to) {
          const open = getOpen(from);
          descriptors.delete(from);
          descriptors.set(to, open);
        },

        fd_sync(descriptor) { getOpen(descriptor); },
        fd_datasync(descriptor) { getOpen(descriptor); },

        fd_fdstat_get(descriptor, address) {
          const {type, flags, rights, inheritedRights} = getOpen(descriptor);
          getBytes(address, 24).fill(0);
          view().setUint8(address, type);
          view().setUint16(address + 2, flags, true);
          setLong(address + 8, rights);
          setLong(address + 16, inheritedRights);
        },

        fd_fdstat_set_flags(descriptor, flags) { getOpen(descriptor).flags = flags; },

        fd_filestat_get(descriptor, address) {
          const {node, type} = getOpen(descriptor);
          writeStatus(address, node, type);
        },

        fd_filestat_set_size(descriptor, size) {
          getFile(descriptor);
          getContent(descriptor, Right.write).node.resize(Number(size));
        },

        fd_readdir(descriptor, address, capacity, cookie, sizeAddress) {
          const directory = getDirectory(descriptor);
          const open = getOpen(descriptor);
          if (cookie === 0n || !open.listing) open.listing = [...directory.entries];

          let used = 0;
          const append = bytes => {
            const fitting = bytes.subarray(0, capacity - used);
            getBytes(address + used, fitting.length).set(fitting);
            used += fitting.length;
          };

          for (let index = Number(cookie);
               index < open.listing.length && used < capacity; ++index) {
            const [name, node] = open.listing[index];
            const encodedName = encoder.encode(name);
            const header = new DataView(new ArrayBuffer(24));
            header.setBigUint64(0, BigInt(index + 1), true);
            header.setBigUint64(8, BigInt(node.inode), true);
            header.setUint32(16, encodedName.length, true);
            header.setUint8(20, node.type);
            append(new Uint8Array(header.buffer));
            append(encodedName);
          }

          setSize(sizeAddress, used);
        },

        path_open(descriptor, lookupFlags, pathAddress, pathSize, openFlags,
                  rights, inheritedRights, flags, address) {
          const directory = getDirectory(descriptor);
          const path = getString(pathAddress, pathSize);
          const creates = openFlags & OpenFlag.create;
          let node = find(directory, path);

          if (node && creates && openFlags & OpenFlag.exclusive) fail(Errno.exist);

          if (!node) {
            if (!creates) fail(Errno.noent);
            const {parent, name} = locateEntry(directory, path);
            node = new File();
            parent.set(name, node);
          }

          if (node instanceof Directory) {
            if (rights & Right.write) fail(Errno.isdir);
          } else {
            if (openFlags & OpenFlag.directory) fail(Errno.notdir);
            if (openFlags & OpenFlag.truncate) node.resize(0);
          }

          setSize(address, addDescriptor(
              {node, type: node.type, rights, inheritedRights, flags, position: 0}));
        },

        path_filestat_get(descriptor, lookupFlags, pathAddress, pathSize, address) {
          const node = walk(getDirectory(descriptor), getString(pathAddress, pathSize));
          writeStatus(address, node, node.type);
        },

        path_readlink(descriptor, pathAddress, pathSize) {
          walk(getDirectory(descriptor), getString(pathAddress, pathSize));
          fail(Errno.inval);
        },

        path_create_directory(descriptor, pathAddress, pathSize) {
          const directory = getDirectory(descriptor);
          const path = getString(pathAddress, pathSize);
          if (find(directory, path)) fail(Errno.exist);
          const {parent, name} = locateEntry(directory, path);
          parent.set(name, new Directory());
        },

        path_remove_directory(descriptor, pathAddress, pathSize) {
          const {parent, name} =
              locateEntry(getDirectory(descriptor), getString(pathAddress, pathSize));
          const node = parent.entries.get(name) ?? fail(Errno.noent);
          if (!(node instanceof Directory)) fail(Errno.notdir);
          if (node.entries.size > 0) fail(Errno.notempty);
          parent.remove(name);
        },

        path_unlink_file(descriptor, pathAddress, pathSize) {
          const {parent, name} =
              locateEntry(getDirectory(descriptor), getString(pathAddress, pathSize));
          const node = parent.entries.get(name) ?? fail(Errno.noent);
          if (node instanceof Directory) fail(Errno.isdir);
          parent.remove(name);
        },

        path_rename(fromDescriptor, fromAddress, fromSize, toDescriptor, toAddress, toSize) {
          const from = locateEntry(getDirectory(fromDescriptor), getString(fromAddress, fromSize));
          const to = locateEntry(getDirectory(toDescriptor), getString(toAddress, toSize));
          const node = from.parent.entries.get(from.name) ?? fail(Errno.noent);
          const replaced = to.parent.entries.get(to.name);
          if (node === replaced) return;

          if (replaced instanceof Directory) {
            if (!(node instanceof Directory)) fail(Errno.isdir);
            if (replaced.entries.size > 0) fail(Errno.notempty);
          } else if (replaced && node instanceof Directory) {
            fail(Errno.notdir);
          }

          if (node instanceof Directory && node.contains(to.parent)) fail(Errno.inval);
          from.parent.remove(from.name);
          to.parent.set(to.name, node);
        },
      };
    }

    const returnErrno = body => (...parameters) => {
      try {
        body(...parameters);
        return Errno.success;
      } catch (error) {
        if (error instanceof WasiError) return error.errno;
        throw error;
      }
    };

    function makeImports(module, functions) {
      const names = WebAssembly.Module.imports(module)
          .filter(entry => entry.module === namespace && entry.kind === 'function')
          .map(entry => entry.name);
      const unsupported = () => fail(Errno.nosys);

      return {[namespace]: Object.fromEntries(
          names.map(name => [name, returnErrno(functions[name] ?? unsupported)]))};
    }

    function run({_start: start}) {
      if (!start) throw new Error('The module is not a WASI program: it has no _start');

      try {
        start();
        return 0;
      } catch (error) {
        if (error instanceof Exit) return error.code;
        throw error;
      }
    }

    serveWasmJob(async ({module, args, environment, files, outputs, stdin, write}) => {
      const root = makeTree(files);
      let instance = null;
      const functions = createFunctions(
          {memory: () => instance.exports.memory, args, environment, stdin, write, root});
      instance = await WebAssembly.instantiate(module, makeImports(module, functions));

      const exitCode = run(instance.exports);
      return {exitCode, files: collectFiles(root, outputs)};
    });
  },
});
