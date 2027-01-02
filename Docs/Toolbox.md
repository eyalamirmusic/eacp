# Toolbox

What eacp's Core, Network and bundled dependencies already provide. Before
writing any file-local helper, grep this file for the verb. If it is missing,
add it to Core with a test rather than beside the call site. JSON goes through
Miro reflection (`MIRO_REFLECT`, `toJSON`, `fromJSON`), never hand-walked.

## Strings — `Core/Utils/Strings.h` (`eacp::Strings`)

Everything here is locale-independent: "ASCII" helpers pass bytes above 0x7F
through unchanged, and number parsing never reads `LC_NUMERIC`.

- `trim(s)` — strip leading and trailing ASCII whitespace, as a new string
- `trimmedView(s)` / `trimmedView(s, characters)` — the same as a view, or
  stripping only `characters` (HTTP framing passes `" \t"`)
- `nextLine(rest)` — the next line as a view, `\r\n` or `\n`, advancing `rest`
- `forEachLine(text, visit)` — `nextLine` over the whole text
- `lastNonEmptyLine(text)` — the last line with content
- `lineContaining(text, needle)` — the first line containing a substring
- `toLower(s)` / `toUpper(s)` — ASCII case
- `toLowerAscii(c)` / `toUpperAscii(c)` — one character's ASCII case
- `capitalize(s)` / `uncapitalize(s)` — change the first character's case
- `equalsCaseInsensitive(a, b)` — ASCII case-insensitive compare, allocation-free
- `startsWithCaseInsensitive(text, prefix)` / `endsWithCaseInsensitive(text, suffix)`
- `contains(text, part)` — substring test (`std::string_view::contains` is C++23)
- `countOccurrences(text, part)` — non-overlapping matches, zero for an empty part
- `asBytes(text)` — a string's bytes as `Span<const std::uint8_t>`, viewing it
- `isAsciiDigit(c)` / `isAsciiLetter(c)` / `isAsciiAlphanumeric(c)` /
  `isAsciiSpace(c)` — ASCII character tests (space is ` \t\n\v\f\r`)
- `split(text, delimiter, maximumParts)` / `join(parts, separator)` — empty pieces kept
- `hexCharToInt(c)` — one hex digit to its value
- `parseHex(text)` — hex text, optional `0x`, to `uint64_t`
- `toHex(bytes)` — lowercase hex, two digits a byte
- `formatHex(value)` — an integer's bit pattern, zero padded to its width
- `percentDecode(text)` — `%XX` escapes to bytes, malformed `%` kept, `+` kept
- `toString(value)` — strings, bool, char, enums and numbers to text
- `concat(args...)` — `toString` of each argument, joined
- `tryParse<T>(s)` — whole string to an integer, float or double, or nullopt
- `tryParseBool(s)` — text to bool, or nullopt
- `parseOr<T>(s, fallback)` — `tryParse` with a default
- `tryParseInt` / `tryParseFloat` / `parseIntOr` / `parseFloatOr` — fixed-type
  forms of `tryParse`, as strict: no whitespace, sign `+` or trailing text
- `tryParseWholeNumber(text, base)` — digits only, no sign, to a non-negative `int64_t`
- Not here: `startsWith`/`endsWith` — use `std::string_view`'s `starts_with`/`ends_with`

UTF-8, all strict (overlongs, surrogates, past U+10FFFF and truncated sequences
become U+FFFD, one per maximal subpart) and none failing:

- `decodeUtf8(text, index)` — one codepoint, advancing `index`
- `appendUtf8(out, codepoint)` — encode one codepoint
- `isUtf8Continuation(c)` — a `10xxxxxx` byte
- `isValidUtf8(text)` / `sanitizeUtf8(text)` — check, or replace what is invalid
- `truncateUtf8(text, maxBytes)` — a prefix that splits no sequence
- `toUtf16(utf8)` / `appendUtf16(out, codepoint)` / `decodeUtf16(text, index)` /
  `toUtf8(utf16)` — `std::u16string`, unpaired surrogates replaced
- `widen(utf8)` / `narrow(wide)` — UTF-8 to and from `std::wstring`
- `Text::toUtf16WithByteOffsets(text)` (`Text/Utf8.h`) — UTF-16 plus the byte
  each unit came from, for platform shapers
- Apple, plain C++ (`Core/Apple/CFStrings.h`): `toCFString(s)` — never null,
  NULs kept, invalid UTF-8 replaced; `toStdString(CFStringRef)` — null-safe;
  `CFRef<T>` (`Core/Apple/CFRef.h`) — move-only owner of a +1 reference;
  `Apple::PixelBufferLock` / `Apple::lockForReading(buffer)`
  (`Core/Apple/PixelBufferLock.h`) — a CVPixelBuffer's base address locked for
  a scope
- Apple, Objective-C (`Core/ObjC/Strings.h`, which includes the above):
  `toNSString(s)` — never nil; `toStdString(NSString* | NSError* | NSData*)` —
  nil-safe
- Android (`Core/Android/Jni.h`): `Jni::toString(env, jstring)` / `Jni::toJava`
  — through UTF-16, never modified UTF-8

## Formatting — `Core/Utils/Format.h` (`eacp::Strings`)

- `format(pattern, args...)` — fmt-style `{}` formatting, no fmt header needed;
  the pattern is checked at run time, and a malformed one, or a spec that does
  not fit its argument, comes back as an error string, never a throw
- `vformat(pattern, args)` — the type-erased form under `format`
- `shortestRoundTrip(float)` — the shortest `%g`-style text (`{:.Ng}`, N from 6
  to 9) that parses back exactly; unlike `{}` it keeps the digits from 1e7 up
  (`16777215`, not `1.6777215e+07`)

## Logging and console — `Core/Utils/Logging.h`, `Core/Utils/Console.h`

- `LOG(args...)` — timestamped log line, arguments `concat`ed
- `LOGF(pattern, args...)` — timestamped log line through `Strings::format`
- `LOG_ONCE(args...)` / `LOGF_ONCE(pattern, args...)` — the same, once per
  call site per process, thread-safe
- `Logging::OnceFlag` — the atomic flag under `LOG_ONCE`, for a site that does
  work before its one line
- `Logging::OnceSet` — `claim(key)` true once per distinct key, thread-safe
- `logMessage(text)` — log one already-built line, from any thread; on Windows
  also to `OutputDebugString`
- `setLogFile(path)` — also append the log to a file, its directory created on
  demand and every line flushed; an empty path stops it. For runs whose stdout
  is out of reach (CI, GUI-only sessions)
- `getLogFile()` — the path `setLogFile` stored, empty when none
- `Console::print(line)` / `Console::printError(line)` — plain stdout/stderr line

## Files — `Core/Utils/Files.h` (`eacp::Files`)

- `readFile(path)` — whole file as a string
- `writeFile(path, bytes | text)` — replace a file
- `writeFileAtomically(path, bytes | text)` — write to a sibling, then rename over
- `appendFile(path, bytes | text)` — append to the end
- `writeFileAt(path, offset, bytes)` — positional write, never truncates
- `exists` / `isFile` / `isDirectory` — what is at a path
- `createDirectories(dir)` — make a directory and its parents
- `copyFile(from, to)` / `copyDirectory(from, to)` — copy, overwriting
- `moveFile(from, to)` — rename, copy-and-remove across devices
- `isSameFile(a, b)` — one file under two paths
- `isWithin(path, dir)` — path is dir or below it, both resolved (symlinks,
  `..`, relative), whole names, case and slashes ignored on Windows; the one
  containment check, behind `File::isUnder` too
- `setExecutable(path)` — `chmod +x`; true on Windows
- `readSymlink(path)` — a link's target as written
- `removeFile(path)` — delete one file; `removeAll(path)` — delete a tree
- `legalFileName(name)` — strip characters no filesystem allows
- `nonexistentSibling(path)` / `nonexistentChild(dir, prefix, suffix)` — a free name
- `matchesWildcard(name, pattern)` — `*`/`?` lists separated by `;` or `,`
- `forEachEntry(dir, options, visitor)` — walk a directory, visitor steers
- `listDirectory(dir, options)` — entries (path, kind, depth, hidden)
- `listFiles(dir, options)` — file paths only; `DirectoryOptions` for recursion,
  hidden, symlinks, pattern, errors
- `openWithSystem(path)` — open with the default app (`Detail::openUrlWithSystem`
  in `FilesPlatform.h` is the same launch for a URL, behind `openExternalURL`)
- `revealInFileManager(path)` — show in Finder/Explorer/the parent folder
- `executablePath()` / `applicationPath()` / `enclosingBundle(binary)` — where we run
- `resourcesDirectory()` / `getBundleResourcePath(name)` — bundled resources
- `filenameFromPath(path)` — the last component of a string path

## Paths — `Core/Utils/FilePath.h` (`eacp::FilePath`)

- `operator/`, `parentDirectory`, `fileName`, `stem`, `extension` — path parts
- `hasExtension(ext)` / `withExtension(ext)` / `sibling(name)` — derived paths
- `withSuffix(suffix)` — `a/b.tar` to `a/b.tar.lock`
- `lexicallyNormal()` / `relativeTo(base)` — path algebra on the text
- `isAbsolute`, `str`, `c_str`, `nativeString`, `wide`, `fromWide`, `fromNative`;
  on Windows `nativeString` gives `\` separators (`\\server\share`, a `\\?\`
  long-path prefix intact) and `fromNative` parses that form back
- `read()` — the file's contents
- `homeDirectory`, `documentsDirectory`, `downloadsDirectory`, `desktopDirectory`,
  `musicDirectory`, `moviesDirectory`, `picturesDirectory`, `tempDirectory`, `currentDirectory`
- `appDataDirectory` / `cacheDirectory` — per-user data and cache roots
- `appSupportDirectory()` / `appCacheDirectory()` — `<root>/<Company>/<App>`
- `commonAppDataDirectory` / `applicationsDirectory` — machine-wide roots
- `appGroupContainerDirectory(id)` — Apple app-group container

## File objects — `Core/Utils/`

- `File` (`File.h`) — `exists`, `isRegularFile`, `isUnder(root)` (that is
  `Files::isWithin`), `size`, `modificationTime`, positional `read(offset, out)`;
  check `size` with `modificationTime`, whose stamp can be a whole second coarse
- `FileWriter` (`FileWriter.h`) — open truncate/append, `write`, `seek`,
  `position`, `flush`, `truncate`
- `TemporaryFile` (`TemporaryFile.h`) — reserved temp path removed on destruction
- `MemoryMappedFile` (`MemoryMappedFile.h`) — read-only map, `bytes()`, `text()`,
  no copy of the file; map only files nothing else may shorten (on POSIX a
  truncation under the map raises SIGBUS; Windows refuses the truncation)
- `Files::FileWatcher` (`FileWatcher.h`) — poll paths, report changed files
- `Files::SourceWatcher` (`SourceWatcher.h`) — `FileWatcher` over a source tree
- `Windows::UniqueHandle` (`UniqueHandle-Windows.h`, Windows sources only) —
  move-only owner of a kernel `HANDLE` closed with `CloseHandle`; null and
  `INVALID_HANDLE_VALUE` are both empty; `get`, `release`, `reset`, `put()`
  for out-parameters
- `Posix::UniqueFd` (`UniqueFd.h`, POSIX sources only) — move-only owner of a
  file descriptor closed with `close`; any negative value is empty; `get`,
  `release`, `reset`. Beside it `openCloseOnExecPipe()` (an `FdPipe` of two
  close-on-exec ends, both empty on failure), `retryOnEintr(fn)`,
  `setNonBlocking(fd, enabled = true)` (toggles only `O_NONBLOCK`; false on
  failure), `wouldBlock(errno)` (`EAGAIN` or `EWOULDBLOCK`) and `WakePipe`, a
  self-pipe to poll on: `signal()` from any thread leaves `readFd()` readable
  until `drain()`

## Time — `Core/Utils/Time.h` (`eacp::Time`)

- `MS` — a millisecond count, the unit every eacp API takes; `MS + MS`, `MS * int64`
- `sleep(MS)` / `sleepMS(int)` — block the calling thread
- `Instant` (`Utils/Instant.h`, included by `Time.h`) — a steady-clock point
  in int64 `nanoseconds`, the same clock as `std::chrono::steady_clock`:
  `Instant::now()`, `Instant ± MS` (saturating), `Instant - Instant` →
  `Nanoseconds` (`count`, `milliseconds()`, `seconds()` as double),
  `secondsSinceClockEpoch()`, ordered; `Instant {}` is the clock's epoch
- `Deadline(timeout)` — `expired()`, `remaining()`
- `waitUntil(condition, timeout, poll = 10 ms)` — sleep-poll `condition` off
  the event loop until it holds or `timeout` passes; true if it held. For
  worker threads, child processes and waits on another process (a child's
  output, its exit, a file appearing); on the main thread with a loop to pump,
  use `runEventLoopUntil`
- `Stopwatch` — steady-clock `elapsedMilliseconds()` (fractional) since
  construction or `restart()`, for benchmarks and timing logs
- `ScopedTimer(total)` / `ScopedTimer(callback)` — at scope exit, adds the
  scope's fractional milliseconds to a `double` that outlives it, or passes them
  to `callback(double)`; for per-phase totals over repeated scopes
- `millisecondsPerRun(warmups, runs, fn)` — mean milliseconds per call of `fn`
  after untimed warm-up calls
- `Samples` — repeated timings in milliseconds: `add`, `median`,
  `percentile(fraction)` (interpolated), `minimum`, `maximum`, and `describe()`
  ("40 samples, median 1.2 ms, p95 3.4 ms, max 5.6 ms"); a benchmark's
  hand-rolled sort-and-index belongs here
- `sinceEpoch()` — wall-clock `MS` since the Unix epoch, for timestamps that
  leave the process
- `formatIso8601(MS)` — UTC as ISO 8601 with milliseconds,
  `2026-10-27T18:48:02.569Z`
- `formatLocalTimeOfDay(MS)` — local time of day with milliseconds,
  `18:48:02.569`, as log lines are stamped

## Encoding and archives — `Core/Utils/Base64.h`, `Core/Utils/Hash.h`, `Core/Utils/Zip.h`

- `Base64::encode(bytes)` / `Base64::decode(text)` — RFC 4648
- `Hashing::fnv1a64(text)` — standard 64-bit FNV-1a, stable across builds
- `Strings::formatHex(Hashing::fnv1a64(text))` — that hash as 16 lowercase hex digits
- `Hashing::xxh64(bytes, seed)` — standard XXH64, for hashing large data fast
- `Zip::Reader` — `entries`, `find`, `read`, `readText`, `extract`, `extractAll`
- `Zip::Writer` — `add`, `addFile`, `addDirectory`, `finish`, `writeTo`
- `Zip::compress` / `decompress` / `decompressText` — one zlib blob

## Hashing — `Core/Utils/Sha256.h`

- `Sha256` — `update(bytes | text)`, `finish()` to a `Sha256Digest`
- `computeSha256Hex(text)` / `computeFileSha256(path)` / `computeFileSha256Hex(path)`

## Small utilities — `Core/Utils/`

- `Singleton::get<T>()` / `getImmortal<T>()` — function-static instance;
  `getImmortal` is never destroyed, for a registry whose entries deregister
  from destructors that may run after it would have been
- `ReleasableShared<T>` (`ReleasableShared.h`) — a process-wide object built on
  first use from any thread; only `release()` destroys it and the next use
  builds it again. For what a plug-in module holds on the shared drawing
  devices, given back by `Graphics::releaseSharedDevices` from the module exit
- `Pimpl<T>` — owning pointer-to-implementation
- `CPtr<T, Free>` (`CDeleter.h`) — a `unique_ptr` freeing a C object with a C
  function (`CPtr<FcPattern, FcPatternDestroy>`), never a deleter struct by
  hand; on X11, `X11Reply<T>` / `x11Reply(reply)` own an xcb reply, error or
  polled event and `x11EventAs<T>(event)` casts an event
  (`Graphics/Window/X11Connection-Linux.h`)
- `Random` — `getNext(min, max)`, `get<T>(min, max)` (integral `T`: max
  inclusive), optional seed
- `SeededNormal` (`SeededNormal.h`) — `next()`, standard normal floats from a
  seed, the same sequence on every platform; never `std::normal_distribution`
  where results must match across standard libraries
- `Range<T>` — `start`/`length`, `end`, `contains`, `empty`
- `FixedSizeAny<Size, Alignment>` (`FixedSizeAny.h`) — `std::any` with inline
  storage and no heap: `emplace<T>(args...)`, `get<T>()`, `holds<T>()`,
  `hasValue`, `reset`, in-place construction from `inPlaceType<T>`; a type that
  does not fit fails to compile, the wrong `get<T>` asserts. Neither copyable
  nor movable. For a header member whose type only a `.cpp` names
- `getEnv(name)` / `getEnvValue(name)` / `setEnv` / `unsetEnv` — `Environment.h`
- `getEnvFlag(name)` / `getEnvBool(name)` (`Environment.h`) — an environment
  switch through `Strings::tryParseBool` of the trimmed value; every `EACP_*`
  flag is read this way, never compared with `"1"` by hand
- `ScopedEnv(name, value)` (`Environment.h`) — set a variable, or remove it with
  `std::nullopt`, for a scope; what was there, unset included, comes back after
- `Containers.h` — `Vector`, `OwnedVector`, `Array`, `Span`, `OwningPointer`
- `Broadcaster.h` — `Broadcaster`, `Listener`
- `Maths/` — `Vec`, `Mat4`, `Quat`, `Constants.h`; include `Maths/Maths.h`
  directly, `Core.h` does not
- `Maths::Quat` (`Maths/Quat.h`) — a rotation, `x y z w` in glTF's order:
  `fromAxisAngle`, `fromEuler` (x, then y, then z about the world axes, Blender's
  XYZ), `fromMat4`, `toMat4`, `q * p`, `q * vec3`, `inverse`, `normalize`,
  `slerp`; a `Float4` shader value. `Mat4::fromTRS(t, r, s)` and
  `Mat4::decompose()` (a `TRS`) go between a matrix and glTF's node transform
- `Maths::nearlyEqual(a, b, allowed)` (`Maths/Constants.h`) — float or double
  equality with slack, `|a - b| <= allowed` (default `Maths::tolerance`, 1e-5),
  never true for a NaN; overloads take two `Vec`s, `Mat4`s or `Quat`s. Tests
  compare floats through it, passing their own tolerance, never a local
  `isNear`/`approx` or an inline `std::abs(a - b) < eps`. Both values and the
  tolerance share one type: cast a float to double (or the reverse) when they
  are mixed

## App — `Core/App/`

- `Args::Parser` (`Args.h`) — bind options/flags to variables, `parse()`, help;
  `attached()` on an option takes `-Idir`, `-DX=1`, `-O2` and `-std=c17`
- `Apps::commandLineArgs()` / `setCommandLineArgs` (`AppEnvironment.h`)
- `Apps::getAppEnvironment()` — headless flag and arguments
- `runConsole(argc, argv, body)` (`App.h`) — command-line tool entry point, with
  the event loop running; `runTool(argc, argv, body)` — the same without a loop,
  for a tool that needs no `callAsync` delivery or UI (faster start on macOS)
- `Apps::quit`, `restart` (`App.h`); `openExternalURL`, `setAppBadge`
  (`AppShell.h`); `setQuitHandler`, `setQuitsWithParent`
  (`AppEvents.h`)
- `Apps::addShutdownCallback(cb, ShutdownOrder)` / `createAppScoped<T>(args...)`
  (`Shutdown.h`) — run or destroy at app shutdown (and `restart()`),
  last-registered first; `ShutdownOrder::last` runs after every normal one,
  and is where the shared pool's stop and the launched threads' join live
- `chooseFile` / `chooseFiles` / `chooseSaveFile` / `chooseDirectory` (+
  `Async`) (`FilePicker.h`) — pickers; `chooseMediaAsync` — photos and
  videos (the photo library on iOS, a filtered file chooser elsewhere)
- `Clipboard::copyText`, `copyFiles`, `getText`, `hasText`, `getFiles`,
  `hasFiles` (`Clipboard.h`); `copyImage`, `getImage`, `hasImage` are
  Graphics' (`Graphics/Image/ClipboardImage.h`)
- `Haptics::impact`, `selection`, `notify`, `transient`, `prepare`,
  `isAvailable` (`Haptics.h`) — taps on an iPhone or a Force Touch trackpad,
  a no-op elsewhere
- `LoginItem.h` — launch at login
- `Apps::KeepScreenAwake` (`ScreenAwake.h`) — RAII holder keeping the display
  awake while any lives; `canKeepScreenAwake()`, `isScreenKeptAwake()`

## Platform — `Core/Platform/Platform.h`

- `isMac`, `isIOS`, `isApple`, `isWindows`, `isAndroid`, `isLinux`,
  `isLinuxFamily`, `isWeb`, `isPosix`, `name()` — compile-time OS checks
- `hasThreads()` — whether a `Thread` can run a body, at run time (false on
  the web unless the executable is linked `THREADS`); ask it, not `isWeb()`,
  before starting a thread. A `THREADS` web app caps its pool at the
  `EACP_WEB_PTHREAD_POOL_SIZE` compile definition (the prestarted workers)
  and never blocks the browser's main thread on a worker
- `architectureName()` — `"arm64"`, `"x64"` or `"wasm32"`
- `isStandalone()` / `isDLL()` — app or plugin copy
- `getAppName()`, `getCompanyName()`, `getAppVersion()`, `getAppId()` — from
  AppInfo
- `getMemoryUsage()` (`MachineUsage.h`) — this process's bytes, the machine's
  used and total, each empty where unavailable
- `CpuLoadMeter::measureSinceLastCall()` (`MachineUsage.h`) — cores this
  process kept busy and the machine's busy fraction, each empty where
  unavailable or when no time has passed
- Not here: `isDebuggerAttached`

## Processes — `Core/Process/Process.h` (`eacp::Processes`)

- `run(options)` / `run(executable, args)` — blocking, returns `ProcessResult`
- `runAsync(options)` — `Async<ProcessResult>` resolved on the main thread
- `Process` — `writeToInput`, `closeInput`, `wait`, `timedOut`, `terminate`, `kill`,
  `requestStop`, `sendSignal` (any signal, POSIX only), `output`
- `ProcessOptions` — `executable`, `arguments`, `workingDirectory`, `environment`,
  `commandLine`, `captureOutput`, `mergeErrorOutput`, `onOutput`,
  `newProcessGroup`, `killDescendants` (terminate/kill end the whole tree),
  `timeLimit` (kills a child still running then; `ProcessResult::timedOut`)
- `currentProcessId()` — this process's own id
- `tokeniseCommandLine(line)` — split a command line JUCE's way
- `BuildRunner` (`BuildRunner.h`) — one command rerun on demand
- `WasmJob` / `WasmModule` (`WasmJob.h`) — a WebAssembly program run in a web
  worker with arguments, stdin and files, `terminate`, results on the main
  thread; `canRunWasmJobs()` is true only on the web

## Motion — `Core/Sensors/Motion.h` (`eacp::Motion`)

- `isAvailable()` — device motion here (iOS devices only)
- `Sensor` — `start(Options)`, `stop()`, `latest()`, `onSample` on the main
  thread with attitude, rotation rate, gravity and user acceleration
- `toDeviceOrientation(Quaternion)` / `Sample::deviceOrientation()` — the web
  `DeviceOrientationEvent`'s alpha, beta, gamma in degrees

## Threads — `Core/Threads/`

- `callAsync(func)` — run on the main thread
- `callAfter(MS, func)` — run on the main thread later
- `callOnMessageThread(func)` — run inline on the main thread, else
  `callAsync`; `callOnMessageThread(weak_ptr<T>, func(T&))` does the same only
  while the target lives, instead of a `weak.lock()` check in the lambda
- `AsyncScope` (`AsyncScope.h`) — a member that posts work for its owner:
  `call(func)`, `callAfter(MS, func)`, `callOnMessageThread(func)` (inline on
  the main thread), and `wrap(func)` for a sink on another thread; what has not
  started when the owner is destroyed, on any thread, is skipped, and the
  destructor waits for a callback already running. Use it instead of a
  `weak_ptr` or `shared_ptr<bool>` alive flag in the lambda
- `Timer(cb, MS | Hz)` — periodic callback
- `Thread` — joining thread, `start`, `join`; `ThreadOptions` name
  ("EACP Thread"), priority (`Normal`) and `realtime` (`RealtimeOptions`,
  `forAudio`), a refusal falling back to `High` and reported by `isRealtime()`
- `launch(body, ThreadOptions)` (`Thread.h`) — the fire-and-forget thread,
  joined once finished and at shutdown, `restart()` included, by
  `joinLaunchedThreads()` as a `ShutdownOrder::last` callback;
  `.joinAtShutdown = false` for work that can block indefinitely, which
  shutdown then abandons. `Thread::detach` lets a member thread go
- `setCurrentThreadRealtime(options)` (`ThreadUtils.h`) — realtime for the
  calling thread, true if it took
- `spinPause()` (`ThreadUtils.h`) — the CPU's pause hint for a spin loop's body;
  `yieldCurrentThread()` is the system call
- `BlockRing(recordBytes, capacity)` (`BlockRing.h`) — wait-free one-producer,
  one-consumer ring of byte records filled and read in place: `nextWritable` /
  `commitWrite`, `nextReadable` / `commitRead`; `isEmpty()` from any thread
- `RealtimeHandOff(options, makeProcessor)` (`RealtimeHandOff.h`) — an audio
  callback trades fixed-size blocks with a worker thread: `exchange(input,
  parameters, output)` never allocates, locks or blocks, and answers a late
  result with `HandOffMiss` (`RepeatLast`, `Silence`, `Fallback`, which gets the
  input and parameters of the block that is due);
  `GPU::RealtimeCompute<Kernel, Parameters>` is one whose worker runs a compute
  kernel on the GPU; `cpuOnMiss` answers a miss with the same kernel on the CPU
- `ThreadPool` / `ThreadPool::shared()` (`ThreadPool.h`) — worker threads,
  `submit(work | PoolTask)`, `cancelPending`, `waitUntilIdle`, `stop`;
  `ThreadPoolOptions::thread` is each thread's `ThreadOptions`, realtime included;
  without threads it runs its work on the main thread, one task per loop turn
- `TaskGroup` (`ThreadPool.h`) — a pool's tasks waited on and cancelled together
- `setCurrentThreadName(name)` (`ThreadUtils.h`) — name the calling thread
- `setCurrentThreadPriority(priority)` (`ThreadUtils.h`) — `Low`, `Normal`,
  `High`; on desktop Linux only drops an inherited realtime policy
- `Async<T>` / `AsyncPromise<T>` — `then(onValue, onError)`, `resolve`, `reject`
- `runEventLoopFor(MS)` / `runEventLoopUntil(predicate, ...)` — pump the loop;
  one `runEventLoopFor` always handles what was queued before it, even given 0 ms
- `flushMessageThread(MS = 10 s)` — on the main thread, run every `callAsync`
  posted before the call, in order; false if the limit ran out
- `BinarySemaphore` / `TaskSemaphore` (`TaskSemaphore.h`) — wait with timeout
- `Mutex` / `RecursiveMutex` + `ScopedLock` / `ScopedRecursiveLock`
  (`Mutex.h`) — `lock`, `unlock`, `tryLock`, `ownsLock`, `mutex`. Used instead
  of `<mutex>`, which the header never includes: the standard types are held
  in a `FixedSizeAny` and reached only from `Mutex.cpp`. Not
  constant-initialized, so not for a namespace-scope global; use a
  function-local static
- `ConditionVariable` (`Mutex.h`) — `notifyOne`/`notifyAll`, `wait`,
  `waitFor(lock, MS[, pred])`, `waitUntil(lock, Time::Instant[, pred])`
- `keepWindowsErrorReportingOn()` (`ThreadUtils-Windows.h`) — stop eacp hiding crashes from Windows Error Reporting

## Plugins — `Core/Plugins/`

- `DynamicLibrary` — `open`, `findSymbol`, `findFunction<F>`, `getFunctionNames`
- `Plugins::unload(library, quiesce)` — close safely
- `getCurrentModulePath()` / `getProductModulePath()` (`ModuleInfo.h`) — this
  copy's own image, and the image that is the application
- `EACP_CLAIM_COPY(address)` (`ClaimCopy.h`) + `eacp_claim_copy(target)` — a
  launcher claims the eacp copy in a library it links as the application
- `Reloadable` / `EACP_RELOADABLE` — hot reload (`Docs/HotReload.md`)

## HTTP — `Network/HTTP/`, `Network/HTTPServer/` (`eacp::HTTP`)

- `httpRequest(req)` / `Request::perform()` — blocking request (on the web only
  in an executable linking `eacp-core-nested-pump`; apps use the async calls)
- `downloadFile(req, path)` — stream a response to a file, resumable
- `asyncRequest` / `asyncDownload` (`HttpAsync.h`) — callback on the main thread
- `Request::post`, `addFormField`, `addFileField`, `addFileBytes` — multipart body
- `URL` — `parse`, `addParameter`, `getParameter`, `query`, `toString`
- `urlEncode` / `urlDecode` / `parseQueryString` / `parseQueryParameters`
- `setDefaultUserAgent` / `eacpUserAgent`
- `Server` — `get`, `post`, `put`, `del`, `addRoute`, `listen`, `boundPort`;
  a path ending in `/*` matches every path under it
- `Server::addStreamingRoute` / `RequestBodyReader` — handler pulls the body
  (Content-Length or chunked) and can answer before reading it
- `Request::bodyFilePath` — upload a file without loading it;
  `Response::contentFilePath` — serve a file in slices
- `Json::Server` / `Json::makeHandler` / `Json::setJson` — reflected JSON routes
- `throwError(message, status)` / `makePlainTextResponse` — error responses
- `Rpc::Server` / `Rpc::Client` (`HTTPRpc/`) — RPC over HTTP;
  `Rpc::ClientOptions` carries each call's request timeouts
- Not here: a server-side multipart parser

## Other networking — `Network/`

The servers, `TCP`, `UDP` and `IPC` (here and under HTTP above) need
`EACP_HAS_SOCKETS`, which the web lacks.

- `WebSocket::Connection` — `send`, `sendBinary`, `close`, `Callbacks`
- `WebSocket::Server` — `listen`, `send`, `broadcast`, `close`, `clientCount`
- `TCP::Connection` / `TCP::Listener` — `connect`, `send`, `receiveLine`, `accept`
- `UDP::Socket` — `bind`, `sendTo`, `receive` (bytes and sender), `connect`,
  `interrupt`; `tryReceive` (never blocks), `localAddress`,
  `Options::bindAddress`; `UDP::resolve` → `ResolvedAddress` for `sendTo`;
  `UDP::AsyncSocket` — the same with `onDatagram` on the main thread
- `NetworkInterfaces::list` / `isOnLocalSubnet` — local interfaces, addresses,
  netmasks; is a peer on the LAN
- `IPC::Messenger` / `MessageServer` — named local message channel
- `IPC::Lock` / `ScopedLock` — cross-process lock, exclusive or
  `LockMode::Shared`: named, or on the file at a `FilePath`, which needs only
  read access (`IfMissing::Throw` never creates it: `MissingFileError`)
- `OnlineResource` / `OnlineResources` — fetch-once files, registry
- `UI::RemoteView` / `RemoteViewClient` (`UI/Remote/`, `eacp-ui-network`) — a
  component tree another process draws, shown as a component of this one, with
  its input and focus

## Colour — `Graphics/Primitives/Primitives.h` (`eacp::Graphics::Color`)

- `fromRGBA8`, `fromARGB` / `toARGB`, `fromRGB` — 8-bit and packed hex forms
- `fromHSV(hueDegrees, saturation, value, alpha)` — HSV, any hue angle
- `luminance()` — Rec. 709 relative luminance, constexpr
- `interpolatedWith`, `brighter`, `darker`, `withAlpha`

## Pixels — `Graphics/Image/ImageOps.h` (`eacp::Graphics`)

Built wherever `eacp-graphics` is (Linux and Android included, no
`EACP_HAS_CONTEXT` needed), so `GPU`, `Text`, `UI` and `WebView` reach it too.

- `unitToByte(value)` — a 0..1 float as a byte, rounded to nearest, clamped,
  NaN 0
- `byteToUnit(byte)` — a byte as a 0..1 float, the inverse of `unitToByte`
- `packRgba8(r, g, b, a = 255)` / `packRgba8(Color)` — one `RGBA8Unorm` texel
  as the `uint32` a texture upload takes (red in the low byte), constexpr
- `unpackRgba8(texel)` — the inverse: an `RGBA8Unorm` texel as a `Color`,
  constexpr
- `unpremultiplyChannel(channel, alpha)` — one premultiplied channel to
  straight, rounded to nearest, saturating at 255, 0 for alpha 0
- `unpremultiplyRgba8(rgba, pixelCount)` — premultiplied RGBA8 to straight in
  place
- `imageFromPremultipliedBgra(bgra, width, height, stride)` — a GPU or
  compositor read-back (premultiplied BGRA8, padded rows) as a straight RGBA
  `Image`
- `isValidImageSize(width, height)` — both positive and `w * h * 4` fits an int
- `resizeBilinear`, `warpAffineInverse`, `mirroredCrop` — OpenCV-exact resampling
- `Image::readSize(bytes)` (`Image.h`) — an encoded image's upright size from
  its header, without a decode
- `ImageDecodeOptions::minimumSize` (`Image.h`) — decode straight to a reduced,
  area-averaged size; `coveringImageSize(natural, minimum)` is the size it gives
- `Clipboard::copyImage`, `getImage`, `hasImage`
  (`Graphics/Image/ClipboardImage.h`) — an `Image` on the system clipboard
  (macOS, iOS, Windows; false and empty elsewhere)

And in `Graphics/Image/ImageOrientation.h` (included by `Image.h`), the parts
`Image::decode` uses to turn a photo upright, for pixels that came another way:

- `ImageOrientation` — the EXIF Orientation values 1-8, named for the transform
  that makes the stored pixels upright; `imageOrientationFromExif(value)`
- `readJpegOrientation(data, size)` — a JPEG's EXIF Orientation tag, read in
  portable C++ without decoding (`Image::readOrientation` asks the platform
  codec, which on Apple also sees HEIC)
- `applyOrientation(image, orientation)` — the upright image, an exact pixel
  permutation; `swapsDimensions(orientation)` for the four that swap width and
  height

## Test checks — `TestSupport/` (`eacp::Testing`, target `eacp-test-support`)

For test code only: header-only, linked by the test executable, with no test
framework of its own ([Consuming.md](Consuming.md), "Tests").

- `Gate` (`Gate.h`) — a one-shot latch that opens as it is destroyed;
  `threadTestBound` caps every wait so a bug fails rather than hangs
- `LogCapture` (`LogCapture.h`) — every line logged while it lives, `saw`/`count`
- `isFullStress()` / `stressSize(quick, full)` (`Stress.h`) — a repeated race
  test's size: short on pushes, full under `EACP_TEST_FULL_STRESS=1` (nightly
  CI; [Build.md](Build.md), "nightly")
- `scratchDirectory(name)` (`TestFiles.h`) — a `ScratchDirectory`, the path of a
  new, empty temp directory unique across threads and processes, removed with
  its contents on destruction; `writeTestFile`/`readTestFile` for the files in it
- `Pixels.h` (`EACP_HAS_DRAW`) — `isRed`/`isGreen`/`isBlue`/`isBlack`,
  `isOpaque`/`isClear`, `isNearColor`, `isOpaqueNear`, `isNearRgb8`,
  `texelsNear`, `countPixels`, `largestDifference`, `imagesNear`
- `Nv12.h` (`EACP_HAS_DRAW`) — `knownNv12Colors` (samples and the RGB they
  mean), `solidNv12`, `chromaPair`, `isSolidRgb8`
- `GPUReadback.h` (`EACP_HAS_GPU`) — `runFrame`/`runBareFrame` (one off-screen
  frame of a `GPUView` read back as an `Image`), `FrameRunner`, `readLevel`,
  `textureHolds`, `solidTexture`
- `GPUBuffers.h` (`EACP_HAS_GPU`) — `storageBufferOf`, `outputBuffer`,
  `readBack`, `dispatchAndWait`

And in `Tests/Realtime/Common.h`, for cases in `RealtimeTests` alone, the one
executable whose allocator is replaced ([Build.md](Build.md)):

- `AllocationProbe` — bans allocating and freeing on the current thread while
  it lives, counting each breach into a `Violations`: `count`, `ownCount`

## D-Bus — `Graphics/DBus/` (`eacp::Graphics::DBus`), desktop Linux only

- `SessionBus` (`SessionBus-Linux.h`) — `connect(handler)`, `send`, `addMatch`,
  a session-bus connection on the event loop, libdbus opened at run time
- `Object` (`DBusObject-Linux.h`) — properties, methods and signals as data;
  `respondTo(call)` answers them, introspection and errors included;
  `textProperty(name, value)` makes a string one, and
  `writeProperties(writer, properties)` writes a list of them as an `a{sv}`
- `makeCall` / `makeReply` / `makeError` / `makeSignal`, `Writer`, `Reader`
  (`DBusMessage-Linux.h`) — build and read messages

## ea_data_structures (`EA::`, re-exported into `eacp`)

- `Vector<T>` — `add`, `create`, `insert`, `contains`, `addIfNotThere`,
  `removeAllMatches`, `removeIndexesMatching`, `addFrom`, `size`
- `OwnedVector<T>` — vector of owned pointers, `createNew`, `removeItem`
- `Array<T, N>`, `Span<T>`, `OwningPointer<T>` / `makeOwned`
- `MapUtils::get(map, key)` — pointer or null; `get(map, key, default)` — value
- `MapUtils::contains(map, key)`
- `Vectors::` — `find`, `findIf`, `contains`, `getIndexOf`, `getIndexIf`, `countIf`,
  `eraseIf`, `removeFirstMatch`, `removeAt`, `filter`, `transform`, `fold`,
  `sort`, `stableSort`, `insertSorted`, `lowerBoundIndex`, `reverse`, `fill`
- `Ranges::map` / `linearMap` — rescale a value between ranges
- `Broadcaster` / `Listener` — change notification
- `Structures/`: `Fifo`, `CircularBuffer`, `StaticVector`, `SmallVector`,
  `MapVector`, `CopyOnWrite`

## Miro (`Miro::`)

- `MIRO_REFLECT(fields...)` — make a struct serialisable
- `toJSON(value)` / `fromJSON(value, json)` / `createFromJSON<T>(json)`
- `toJSONString(value, indent)` / `createFromJSONString<T>(text)`
- `Json::parse(text)` / `Json::print(value)` — raw JSON values
- `toXML` / `toXMLString` / `createFromXML` / `createFromXMLString`
- `enumNames<T>()` / `enumToString` / `enumFromString<T>` — enum text
- Not here: a binary serialiser
