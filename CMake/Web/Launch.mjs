// Runs one built web app. Plain node, no packages.
//
//   node Launch.mjs <node|browser|headless> <app.js> [options] [-- <app arguments>...]
//   node Launch.mjs open <file>
//   node Launch.mjs start-chrome <state.json> --chrome <path> [--webgpu]
//   node Launch.mjs stop-chrome <state.json>
//
//   node       runs <app.js> under this node
//   browser    serves its directory as plain static files on a loopback port
//              and opens its own page, <app>.html, in the default browser
//   headless   the same in headless Chrome, for CI and checks, in a bare page
//   open       opens <file> (an app's page, the gallery's index.html) in the
//              default browser as a file:// URL and exits: no server
//   start-chrome   starts one headless Chrome in the background for many
//                  headless runs to share, writing where it listens to
//                  <state>-<ctest pid>.json and its log to <state>-<ctest pid>.log;
//                  stop-chrome stops it and leaves the log as <state>.log (a
//                  ctest fixture's two ends, so each ctest run has its own)
//
// In the browser and headless modes the page relays the app's output and exit
// code back, so this prints the same lines node would and exits with the
// app's code; an app that never exits is served until this is interrupted.
// A headless run that fails also prints the end of Chrome's own log.
//
//   --companion <script.mjs>   start `node <script.mjs> serve` first, wait for
//                              the JSON line with a baseUrl it prints, append
//                              that URL to the app's arguments, stop it after
//   --chrome <path>            Chrome for headless, which fails after 120 s
//   --timeout <seconds>        that limit, for a suite that runs longer
//   --webgpu                   give headless Chrome its GPU, so the page has
//                              WebGPU (it runs with --disable-gpu otherwise)
//   --run-for <seconds>        headless, for a windowed app that never exits:
//                              pass once it has run that long from its wasm
//                              being compiled, if with --webgpu
//                              it presented a frame and a canvas showed more
//                              than one colour (waiting up to 20 s more for
//                              that); its exit, if it exits, decides
//   --isolated                 serve every response cross-origin isolated
//                              (COOP same-origin, COEP require-corp), which a
//                              THREADS app needs for SharedArrayBuffer
//   --shared-chrome <state.json>   headless, open the page in a fresh browser
//                              context of the Chrome start-chrome left there
//                              for the ctest running this one, rather than
//                              start one; a Chrome of its own when there is
//                              none, it cannot be reached, or it goes away
//                              before the app exits (then the app runs again)
//
// EACP_WEB_CHROME_VERBOSE=1 in the environment has headless Chrome log its
// GPU, Dawn and WebGPU code verbosely, for the log a failed run prints.

import {spawn} from 'node:child_process';
import fs from 'node:fs';
import http from 'node:http';
import os from 'node:os';
import path from 'node:path';
import readline from 'node:readline';
import {pathToFileURL} from 'node:url';

const timeoutExitCode = 124;
const headlessTimeoutSeconds = 120;

// A page outlives its program, so whatever calls into the exited runtime soon
// after is still relayed, and an abort then still fails the run.
const afterExitMs = 100;
let appExitCode = null;
let requireFrames = false;
let runForSeconds = 0;
const cleanups = [];
let finishing = false;

// Headless Chrome's own log, printed when a run fails: the last lines naming
// the GPU stack wherever they fell, then the tail.
const chromeLog = {tail: [], matches: [], partial: '', collect: () => {}};
const chromeLogTailLines = 400;
const chromeLogMatchLines = 200;
const chromeLogPattern = /gpu|dawn|vulkan|swiftshader|lost|crash|fatal|error/i;

function keepLast(lines, line, count)
{
    lines.push(line);

    if (lines.length > count)
        lines.shift();
}

function keepChromeLog(chunk)
{
    const lines = (chromeLog.partial + chunk).split('\n');
    chromeLog.partial = lines.pop();

    for (const line of lines)
    {
        keepLast(chromeLog.tail, line, chromeLogTailLines);

        if (chromeLogPattern.test(line))
            keepLast(chromeLog.matches, line, chromeLogMatchLines);
    }
}

function printChromeLog()
{
    chromeLog.collect();
    keepChromeLog('\n');

    if (chromeLog.tail.length === 0)
        return;

    console.error(`launch: Chrome's log, the GPU lines (last ${chromeLogMatchLines}):`);
    chromeLog.matches.forEach(line => console.error(`  ${line}`));
    console.error(`launch: Chrome's log, the tail (last ${chromeLogTailLines} lines):`);
    chromeLog.tail.forEach(line => console.error(`  ${line}`));
}

function fail(message, code = 1)
{
    console.error(`launch: ${message}`);
    return finish(code);
}

async function finish(code)
{
    if (finishing)
        return;

    finishing = true;

    for (const cleanup of cleanups.reverse())
    {
        try { await cleanup(); }
        catch (error) { console.error(`launch: cleanup failed: ${error.message}`); }
    }

    if (code !== 0)
        printChromeLog();

    for (const stream of [process.stdout, process.stderr])
        await new Promise(resolve => stream.write('', resolve));

    process.exit(code);
}

function parseCommandLine(argv)
{
    const separator = argv.indexOf('--');
    const own = separator < 0 ? argv : argv.slice(0, separator);
    const appArguments = separator < 0 ? [] : argv.slice(separator + 1);
    const [mode, app, ...rest] = own;
    const options = {mode, app, appArguments, companion: '', chrome: '',
                     webgpu: false, isolated: false, timeout: headlessTimeoutSeconds,
                     runFor: 0, sharedChrome: ''};

    for (let i = 0; i < rest.length; i += 2)
    {
        if (rest[i] === '--webgpu' || rest[i] === '--isolated')
        {
            options[rest[i].slice(2)] = true;
            --i;
            continue;
        }

        const value = rest[i + 1];

        if (value === undefined)
            throw new Error(`${rest[i]} needs a value`);

        if (rest[i] === '--companion')
            options.companion = path.resolve(value);
        else if (rest[i] === '--chrome')
            options.chrome = value;
        else if (rest[i] === '--timeout')
            options.timeout = Number(value);
        else if (rest[i] === '--run-for')
            options.runFor = Number(value);
        else if (rest[i] === '--shared-chrome')
            options.sharedChrome = path.resolve(value);
        else
            throw new Error(`unknown option ${rest[i]}`);
    }

    if (options.runFor > 0 && mode !== 'headless')
        throw new Error('--run-for is for headless runs');

    const modes = ['node', 'browser', 'headless', 'open', 'start-chrome', 'stop-chrome'];

    if (!modes.includes(mode) || !app)
        throw new Error('usage: Launch.mjs <node|browser|headless> <app.js> '
                        + '[--companion <script>] [--chrome <path>] [--isolated] '
                        + '[-- <app arguments>...], or Launch.mjs open <file>, or '
                        + 'Launch.mjs <start-chrome|stop-chrome> <state.json>');

    options.app = path.resolve(app);

    if (!mode.endsWith('-chrome') && !fs.existsSync(options.app))
        throw new Error(`no app at ${options.app}`);

    return options;
}

function waitForExit(child, ms)
{
    if (child.exitCode !== null || child.signalCode !== null)
        return Promise.resolve(true);

    return new Promise(resolve =>
    {
        const timer = setTimeout(() => resolve(false), ms);
        child.once('exit', () =>
        {
            clearTimeout(timer);
            resolve(true);
        });
    });
}

function nodeArguments(script, args)
{
    return [...process.execArgv, script, ...args];
}

async function startCompanion(script)
{
    const child = spawn(process.execPath, nodeArguments(script, ['serve']),
                        {stdio: ['ignore', 'pipe', 'inherit']});

    cleanups.push(async () =>
    {
        child.kill('SIGTERM');

        if (!await waitForExit(child, 2000))
            child.kill('SIGKILL');
    });

    const lines = readline.createInterface({input: child.stdout});

    const baseUrl = await new Promise((resolve, reject) =>
    {
        const timer = setTimeout(() => reject(new Error('did not come up in 10 s')), 10000);
        child.once('exit', code => reject(new Error(`exited with ${code} before it listened`)));
        lines.on('line', line =>
        {
            try
            {
                const state = JSON.parse(line);

                if (state.baseUrl)
                {
                    clearTimeout(timer);
                    resolve(state.baseUrl);
                }
            }
            catch {}
        });
    });

    lines.removeAllListeners('line');
    lines.on('line', line => console.error(line));
    return baseUrl;
}

async function runUnderNode(options, args)
{
    const child = spawn(process.execPath, nodeArguments(options.app, args),
                        {stdio: 'inherit'});

    cleanups.push(async () =>
    {
        child.kill('SIGTERM');

        if (!await waitForExit(child, 2000))
            child.kill('SIGKILL');
    });

    child.on('error', error => fail(`cannot run node: ${error.message}`));
    child.on('exit', (code, signal) =>
        finish(code ?? 128 + (os.constants.signals[signal] ?? 0)));
}

function pageFor(appFile, args, runFor)
{
    const config = JSON.stringify({script: appFile, arguments: args, runFor})
                       .replaceAll('<', '\\u003c');

    return `<!doctype html>
<html>
<head>
<meta charset="utf-8">
<title>${appFile.replace(/\.js$/, '')}</title>
<style>
  body { margin: 0; font: 13px/1.4 ui-monospace, Menlo, Consolas, monospace;
         background: #fff; color: #111; }
  pre { margin: 0; padding: 16px; white-space: pre-wrap; }
  .err { color: #b00; }
  .status { color: #666; }
  @media (prefers-color-scheme: dark)
  {
    body { background: #111; color: #ddd; }
    .err { color: #f77; }
  }
</style>
</head>
<body>
<pre id="output"></pre>
<script>
(() =>
{
    const config = ${config};
    const output = document.getElementById('output');
    const queue = [];
    let sending = false;

    const pump = () =>
    {
        if (sending || queue.length === 0)
            return;

        sending = true;
        const batch = queue.splice(0);

        fetch('/events', {method: 'POST', body: JSON.stringify(batch)})
            .catch(() => {})
            .finally(() => { sending = false; pump(); });
    };

    const report = event =>
    {
        queue.push(event);
        pump();
    };

    const show = (text, kind) =>
    {
        const line = document.createElement('span');
        line.className = kind;
        line.textContent = text + '\\n';
        output.appendChild(line);
    };

    const print = (stream, text) =>
    {
        show(text, stream === 'err' ? 'err' : '');
        report({kind: stream, text});
    };

    const exited = code =>
    {
        show('exited with code ' + code, 'status');
        report({kind: 'exit', code});
    };

    // A run of a set length (--run-for): the frames each WebGPU canvas
    // presented, and the most colours one of them showed. A canvas's texture
    // can be read only in the task that drew it, so each one is sampled after
    // every submit of a task it drew in, until it shows more than one.
    const watchFrames = seconds =>
    {
        const frames = new Map();
        const colours = new Map();
        const drawnThisTask = new Set();
        const probe = document.createElement('canvas');
        probe.width = probe.height = 32;
        const pixels = probe.getContext('2d', {willReadFrequently: true});

        const countColours = canvas =>
        {
            pixels.clearRect(0, 0, 32, 32);
            pixels.drawImage(canvas, 0, 0, 32, 32);
            const data = pixels.getImageData(0, 0, 32, 32).data;
            const seen = new Set();

            for (let i = 0; i < data.length; i += 4)
                seen.add(data.subarray(i, i + 4).join());

            return seen.size;
        };

        if (globalThis.GPUCanvasContext)
        {
            const getCurrentTexture = GPUCanvasContext.prototype.getCurrentTexture;
            const submit = GPUQueue.prototype.submit;

            GPUCanvasContext.prototype.getCurrentTexture = function()
            {
                frames.set(this.canvas, (frames.get(this.canvas) ?? 0) + 1);

                if (drawnThisTask.size === 0)
                    setTimeout(() => drawnThisTask.clear(), 0);

                drawnThisTask.add(this.canvas);
                return getCurrentTexture.call(this);
            };

            GPUQueue.prototype.submit = function(...buffers)
            {
                const result = submit.apply(this, buffers);

                for (const canvas of drawnThisTask)
                    if ((colours.get(canvas) ?? 0) < 2)
                        colours.set(canvas, countColours(canvas));

                return result;
            };
        }

        return () =>
        {
            const started = performance.now();
            const check = () =>
            {
                const counts = [...frames.values()];
                report({kind: 'ran', seconds: (performance.now() - started) / 1000,
                        canvases: counts.length,
                        frames: counts.reduce((sum, count) => sum + count, 0),
                        colours: Math.max(0, ...colours.values())});
            };

            setTimeout(() =>
            {
                check();
                setInterval(check, 250);
            }, seconds * 1000);
        };
    };

    // The clock starts once the wasm is compiled, not at page load: a large
    // app takes seconds to compile on a slow machine before main runs.
    const startRunClock = config.runFor > 0 ? watchFrames(config.runFor) : () => {};

    window.addEventListener('error', e => print('err', 'page error: ' + e.message));
    window.addEventListener('unhandledrejection',
                            e => print('err', 'unhandled rejection: ' + e.reason));

    globalThis.Module = {
        arguments: config.arguments,
        print: text => print('out', text),
        printErr: text => print('err', text),
        onExit: exited,
        onRuntimeInitialized: startRunClock,
        onAbort: reason =>
        {
            print('err', 'aborted: ' + reason);
            exited(1);
        },
    };

    const script = document.createElement('script');
    script.src = config.script;
    script.onerror = () =>
    {
        print('err', 'could not load ' + config.script);
        exited(1);
    };
    document.body.appendChild(script);
})();
</script>
</body>
</html>
`;
}

// UTF-8 named, since a -sSINGLE_FILE .js carries its wasm as UTF-8 text.
const contentTypes = {'.js': 'text/javascript; charset=utf-8',
                      '.mjs': 'text/javascript; charset=utf-8',
                      '.wasm': 'application/wasm', '.json': 'application/json',
                      '.html': 'text/html; charset=utf-8', '.map': 'application/json',
                      '.css': 'text/css', '.svg': 'image/svg+xml', '.png': 'image/png'};

function appName(appFile)
{
    return path.basename(appFile).replace(/\.js$/, '');
}

// The app's own page, relaying (relay=1), with these arguments in place of
// the ones written into it; force=1 when a companion is running, which the
// page otherwise says a static host lacks.
function appPageUrl(options, args)
{
    const params = new URLSearchParams({relay: '1'});

    if (options.companion)
        params.set('force', '1');

    for (const arg of args)
        params.append('arg', arg);

    return `/${encodeURIComponent(appName(options.app))}.html?${params}`;
}

// What each mode serves from the app's directory: headless the bare page at /,
// which the ctest entries were written against; browser the directory, with /
// sent to the app's page.
function siteFor(options, args)
{
    const root = path.dirname(options.app);

    if (options.mode === 'headless')
        return {root, redirect: '', pages: {'/': ['text/html; charset=utf-8',
                                                  pageFor(path.basename(options.app), args,
                                                          options.runFor)]}};

    return {root, redirect: appPageUrl(options, args), pages: {}};
}

function fileIn(root, pathname)
{
    const file = path.resolve(root, '.' + pathname);

    if (file.startsWith(root + path.sep) && fs.statSync(file, {throwIfNoEntry: false})
                                                ?.isFile())
        return file;

    return '';
}

const noCache = {'Cache-Control': 'no-store'};

async function readBody(req)
{
    const chunks = [];

    for await (const chunk of req)
        chunks.push(chunk);

    return Buffer.concat(chunks).toString('utf8');
}

const crossOriginIsolation = {'Cross-Origin-Opener-Policy': 'same-origin',
                              'Cross-Origin-Embedder-Policy': 'require-corp'};

function serveApp(options, args, onEvent)
{
    const site = siteFor(options, args);
    const headers = options.isolated ? {...noCache, ...crossOriginIsolation} : noCache;

    const server = http.createServer(async (req, res) =>
    {
        const url = new URL(req.url, 'http://127.0.0.1');

        if (req.method === 'POST' && url.pathname === '/events')
        {
            const body = await readBody(req);
            res.writeHead(204, headers);
            res.end();

            try { JSON.parse(body).forEach(onEvent); }
            catch {}

            return;
        }

        const page = site.pages[url.pathname];

        if (page)
        {
            res.writeHead(200, {...headers, 'Content-Type': page[0]});
            return res.end(page[1]);
        }

        if (url.pathname === '/' && site.redirect)
        {
            res.writeHead(302, {...headers, Location: site.redirect});
            return res.end();
        }

        const file = fileIn(site.root, decodeURIComponent(url.pathname));

        if (!file)
        {
            res.writeHead(404, headers);
            return res.end();
        }

        fs.readFile(file, (error, data) =>
        {
            if (error)
            {
                res.writeHead(404, headers);
                return res.end();
            }

            const type = contentTypes[path.extname(file)] ?? 'application/octet-stream';
            res.writeHead(200, {...headers, 'Content-Type': type});
            res.end(data);
        });
    });

    cleanups.push(() =>
    {
        server.closeAllConnections();
        return new Promise(resolve => server.close(() => resolve()));
    });

    return new Promise((resolve, reject) =>
    {
        server.on('error', reject);
        server.listen(0, '127.0.0.1',
                      () => resolve(`http://127.0.0.1:${server.address().port}/`));
    });
}

function relayEvent(event)
{
    if (event.kind === 'out')
        console.log(event.text);
    else if (event.kind === 'err')
        console.error(event.text);
    else if (event.kind === 'exit')
        exitAfterAWhile(Number(event.code) || 0);
    else if (event.kind === 'ran')
        judgeRun(event);
}

// The end of a --run-for run the app did not exit within: with WebGPU it must
// have presented a frame and drawn more than a clear colour, which a slow
// first frame gets up to frameGraceSeconds past the run's length to do.
const frameGraceSeconds = 20;

function judgeRun(event)
{
    if (appExitCode !== null || finishing)
        return;

    const drawn = !requireFrames || (event.frames > 0 && event.colours >= 2);

    if (!drawn && event.seconds < runForSeconds + frameGraceSeconds)
        return;

    console.log(`launch: ran ${event.seconds.toFixed(1)} s, ${event.frames} frames `
                + `presented on ${event.canvases} WebGPU canvases, one read back with `
                + `${event.colours} colours`);

    if (requireFrames && event.frames === 0)
        return fail('no WebGPU canvas presented a frame');

    if (requireFrames && event.colours < 2)
        return fail('every frame sampled was a single colour');

    finish(0);
}

function exitAfterAWhile(code)
{
    if (appExitCode === null)
        setTimeout(() => finish(appExitCode), afterExitMs);

    appExitCode = appExitCode || code;
}

// Resolves to whether the opener started.
function openInDefaultBrowser(url)
{
    const [command, args] = {darwin: ['open', [url]],
                             win32: ['cmd', ['/c', 'start', '""', url]]}[process.platform]
                            ?? ['xdg-open', [url]];

    const child = spawn(command, args, {stdio: 'ignore', detached: true,
                                        windowsVerbatimArguments: true});
    child.unref();

    return new Promise(resolve =>
    {
        child.once('spawn', () => resolve(true));
        child.once('error', error =>
        {
            console.error(`launch: cannot open ${url}: ${error.message}`);
            resolve(false);
        });
    });
}

async function openFile(file)
{
    const url = pathToFileURL(file).href;
    console.error(`launch: opening ${url}`);
    return finish(await openInDefaultBrowser(url) ? 0 : 1);
}

function stopChrome(chrome)
{
    if (process.platform === 'win32')
        return spawn('taskkill', ['/pid', String(chrome.pid), '/T', '/F'], {stdio: 'ignore'});

    try { process.kill(-chrome.pid, 'SIGTERM'); }
    catch {}
}

function killChromeNow(chrome)
{
    if (process.platform === 'win32' || chrome.exitCode !== null)
        return;

    try { process.kill(-chrome.pid, 'SIGKILL'); }
    catch {}
}

// Headless Chrome exposes WebGPU only with its GPU process: with --webgpu the
// GPU stays on, and --enable-unsafe-webgpu lets it through where the platform
// has not shipped it yet (Linux). Linux's Dawn runs on Vulkan, which Chrome
// leaves off there. Linux's headless runs are SwiftShader's throughout: Dawn
// on its adapter, the compositor's GL on ANGLE over it, and Chrome's own
// Vulkan, which backs a WebGPU canvas's texture, on the SwiftShader Chrome
// ships. Its default, the system's Vulkan loader, has no driver on a GPU-less
// machine (a CI runner), so the canvas gets no shared image and the GPU
// process drops the page's instance on its first frame, losing the device.
function headlessGpuFlags(webgpu)
{
    if (!webgpu)
        return ['--disable-gpu'];

    const linux = process.platform === 'linux'
                      ? ['--enable-features=Vulkan', '--use-vulkan=swiftshader',
                         '--use-webgpu-adapter=swiftshader',
                         '--use-angle=swiftshader']
                      : [];
    const verbose = process.env.EACP_WEB_CHROME_VERBOSE
                        ? ['--vmodule=*/gpu/*=1,*/dawn/*=1,*/webgpu/*=1']
                        : [];
    return ['--enable-unsafe-webgpu', ...linux, ...verbose];
}

// A shared Chrome runs many pages at once, each in a window of its own, and
// none of them may be slowed for not being the one in front.
function chromeArguments(webgpu, profile)
{
    return ['--headless=new', '--no-first-run', '--no-default-browser-check',
            '--enable-logging=stderr', '--disable-background-timer-throttling',
            '--disable-renderer-backgrounding', '--disable-backgrounding-occluded-windows',
            ...headlessGpuFlags(webgpu), `--user-data-dir=${profile}`];
}

function newChromeProfile()
{
    return fs.mkdtempSync(path.join(os.tmpdir(), 'eacp-launch-chrome-'));
}

function startHeadlessChrome(executable, url, webgpu)
{
    const profile = newChromeProfile();
    const chrome = spawn(executable, [...chromeArguments(webgpu, profile), url],
                         {stdio: ['ignore', 'pipe', 'pipe'],
                          detached: process.platform !== 'win32'});
    chrome.stdout.setEncoding('utf8');
    chrome.stderr.setEncoding('utf8');
    chrome.stdout.on('data', keepChromeLog);
    chrome.stderr.on('data', keepChromeLog);

    process.on('exit', () => killChromeNow(chrome));
    cleanups.push(async () =>
    {
        stopChrome(chrome);

        if (!await waitForExit(chrome, 3000))
            killChromeNow(chrome);

        await waitForExit(chrome, 2000);
        fs.rmSync(profile, {recursive: true, force: true, maxRetries: 5});
    });

    chrome.on('error', error => fail(`cannot start Chrome: ${error.message}`));
    chrome.on('exit', code =>
    {
        if (!finishing)
            fail(`Chrome exited (${code}) before the app did`);
    });
}

function sleep(ms)
{
    return new Promise(resolve => setTimeout(resolve, ms));
}

function withTimeout(promise, ms)
{
    return Promise.race([promise, sleep(ms).then(() =>
    {
        throw new Error(`no answer within ${ms} ms`);
    })]);
}

// A DevTools protocol connection to a browser endpoint (ws://.../devtools/browser/...).
async function connectToChrome(endpoint)
{
    if (!globalThis.WebSocket)
        throw new Error('this node has no WebSocket');

    const socket = new WebSocket(endpoint);
    const pending = new Map();
    const listeners = new Map();
    let nextId = 0;

    await withTimeout(new Promise((resolve, reject) =>
    {
        socket.addEventListener('open', resolve, {once: true});
        socket.addEventListener('error', () => reject(new Error(`cannot reach ${endpoint}`)),
                                {once: true});
    }), 5000);

    socket.addEventListener('message', message =>
    {
        const data = JSON.parse(message.data);
        const call = pending.get(data.id);

        if (call)
        {
            pending.delete(data.id);

            if (data.error)
                call.reject(new Error(`${call.method}: ${data.error.message}`));
            else
                call.resolve(data.result);
        }
        else if (data.method)
        {
            listeners.get(data.method)?.(data.params);
        }
    });

    socket.addEventListener('close', () =>
    {
        for (const call of pending.values())
            call.reject(new Error(`${call.method}: the connection closed`));

        pending.clear();
        listeners.get('closed')?.();
    });

    return {
        send: (method, params = {}) => new Promise((resolve, reject) =>
        {
            const id = ++nextId;
            pending.set(id, {method, resolve, reject});
            socket.send(JSON.stringify({id, method, params}));
        }),
        on: (method, listener) => listeners.set(method, listener),
        close: () => socket.close(),
    };
}

function readSharedChromeState(statePath)
{
    try { return JSON.parse(fs.readFileSync(statePath, 'utf8')); }
    catch { return null; }
}

// One ctest run's shared Chrome, named after that ctest (the parent of the
// fixture's start and stop entries and of every entry between them), so two
// runs in one build directory never open pages in, or stop, each other's.
function sharedChromeFiles(statePath, ctestPid = process.ppid)
{
    const base = `${statePath.replace(/\.json$/, '')}-${ctestPid}`;
    return {state: `${base}.json`, log: `${base}.log`};
}

// The shared Chromes of ctest runs that are gone without stopping them (a
// killed run), with their state, log and profile.
function stopOrphanedSharedChromes(statePath)
{
    const directory = path.dirname(statePath);
    const prefix = `${path.basename(statePath).replace(/\.json$/, '')}-`;

    for (const name of fs.readdirSync(directory))
    {
        const match = name.startsWith(prefix)
                      && /^(\d+)\.json$/.exec(name.slice(prefix.length));

        if (!match || isRunning(Number(match[1])))
            continue;

        const files = sharedChromeFiles(statePath, match[1]);
        const state = readSharedChromeState(files.state);

        if (state && isRunning(state.pid))
            killProcessTree(state.pid);

        if (state?.profile)
            fs.rmSync(state.profile, {recursive: true, force: true, maxRetries: 5});

        fs.rmSync(files.state, {force: true});
        fs.rmSync(files.log, {force: true});
    }
}

function fileSize(file)
{
    return fs.statSync(file, {throwIfNoEntry: false})?.size ?? 0;
}

// The shared Chrome's log is every page's, so a failed run prints only what
// it gained while this one ran.
function collectSharedChromeLog(log, from)
{
    chromeLog.collect = () =>
    {
        try
        {
            const length = fileSize(log) - from;

            if (length <= 0)
                return;

            const buffer = Buffer.alloc(length);
            const descriptor = fs.openSync(log, 'r');
            fs.readSync(descriptor, buffer, 0, length, from);
            fs.closeSync(descriptor);
            keepChromeLog(buffer.toString('utf8'));
        }
        catch {}
    };
}

// Opens the page in a browser context of its own in the shared Chrome: its
// own storage and cache, gone when this run ends or its connection drops.
// Resolves to false, with nothing opened, when that Chrome cannot be used.
// Should that Chrome go away before the app exits, the run starts over, once,
// in a Chrome of its own (onLost), saying so.
async function openInSharedChrome(statePath, url, webgpu, onLost)
{
    const state = readSharedChromeState(sharedChromeFiles(statePath).state);

    if (!state)
        return false;

    if (state.webgpu !== webgpu)
        throw new Error(`the shared Chrome at ${statePath} is not the one `
                        + `${webgpu ? 'with' : 'without'} --webgpu`);

    let chrome;

    try { chrome = await connectToChrome(state.endpoint); }
    catch (error)
    {
        console.error(`launch: the shared Chrome ${state.pid} cannot be used `
                      + `(${error.message}); this run starts one of its own`);
        return false;
    }

    collectSharedChromeLog(state.log, fileSize(state.log));

    let targetId = '';
    let lost = false;
    const loseChrome = reason =>
    {
        if (lost || finishing || appExitCode !== null)
            return;

        lost = true;
        const alive = isRunning(state.pid) ? 'still running' : 'exited';
        console.error(`launch: lost the shared Chrome ${state.pid} (${reason}; `
                      + `its process ${alive}); the app runs again, once, in a `
                      + 'Chrome of its own');
        printChromeLog();
        chromeLog.collect = () => {};
        chromeLog.tail = [];
        chromeLog.matches = [];
        chrome.close();
        onLost();
    };

    chrome.on('Target.targetCrashed', target =>
    {
        if (target.targetId === targetId)
            fail(`the page crashed (${target.status})`);
    });
    chrome.on('closed', () => loseChrome('its DevTools connection closed'));

    try
    {
        const {browserContextId} = await chrome.send('Target.createBrowserContext',
                                                     {disposeOnDetach: true});
        cleanups.push(async () =>
        {
            if (lost)
                return;

            try
            {
                await withTimeout(chrome.send('Target.disposeBrowserContext',
                                              {browserContextId}), 3000);
            }
            catch {}

            chrome.close();
        });

        await chrome.send('Target.setDiscoverTargets', {discover: true});
        ({targetId} = await chrome.send('Target.createTarget',
                                        {url, browserContextId, newWindow: true}));
    }
    catch (error)
    {
        loseChrome(error.message);
    }

    return true;
}

function killProcessTree(pid)
{
    if (process.platform === 'win32')
        return spawn('taskkill', ['/pid', String(pid), '/T', '/F'], {stdio: 'ignore'});

    try { process.kill(-pid, 'SIGKILL'); }
    catch {}
}

function isRunning(pid)
{
    try
    {
        process.kill(pid, 0);
        return true;
    }
    catch { return false; }
}

// A GPU process the shared Chrome restarts too often takes the whole browser
// down ("GPU process isn't usable. Goodbye."), and on a loaded machine its
// watchdog kills one that is merely slow: either loses every page at once.
const sharedChromeGpuFlags = ['--disable-gpu-watchdog',
                              '--disable-gpu-process-crash-limit'];

async function startSharedChrome(requestedStatePath, executable, webgpu)
{
    stopOrphanedSharedChromes(requestedStatePath);
    const {state: statePath, log} = sharedChromeFiles(requestedStatePath);
    fs.rmSync(statePath, {force: true});

    if (!fs.existsSync(executable))
        return fail('no Chrome; pass --chrome <path>');

    const profile = newChromeProfile();
    const logDescriptor = fs.openSync(log, 'w');
    const chrome = spawn(executable, [...chromeArguments(webgpu, profile),
                                      ...sharedChromeGpuFlags,
                                      '--remote-debugging-port=0', 'about:blank'],
                         {stdio: ['ignore', logDescriptor, logDescriptor],
                          detached: true});
    chrome.unref();
    fs.closeSync(logDescriptor);
    chrome.on('error', error => fail(`cannot start Chrome: ${error.message}`));

    const portFile = path.join(profile, 'DevToolsActivePort');

    for (let waited = 0; waited < 30000 && chrome.exitCode === null; waited += 50)
    {
        const [port, browserPath] = fs.existsSync(portFile)
                                        ? fs.readFileSync(portFile, 'utf8').split('\n')
                                        : [];

        if (browserPath)
        {
            const state = {pid: chrome.pid, webgpu, profile, log,
                           endpoint: `ws://127.0.0.1:${port}${browserPath}`};
            fs.writeFileSync(statePath + '.tmp', JSON.stringify(state));
            fs.renameSync(statePath + '.tmp', statePath);
            console.log(`launch: shared Chrome ${chrome.pid} at ${state.endpoint}`);
            return finish(0);
        }

        await sleep(50);
    }

    killProcessTree(chrome.pid);
    collectSharedChromeLog(log, 0);
    return fail('the shared Chrome did not come up');
}

async function stopSharedChrome(requestedStatePath)
{
    const statePath = sharedChromeFiles(requestedStatePath).state;
    const state = readSharedChromeState(statePath);
    fs.rmSync(statePath, {force: true});

    if (!state)
        return finish(0);

    try
    {
        const chrome = await connectToChrome(state.endpoint);
        await withTimeout(chrome.send('Browser.close'), 3000).catch(() => {});
        chrome.close();
    }
    catch {}

    for (let waited = 0; waited < 3000 && isRunning(state.pid); waited += 50)
        await sleep(50);

    if (isRunning(state.pid))
        await waitForExit(killProcessTree(state.pid) ?? {exitCode: 0}, 2000);

    fs.rmSync(state.profile, {recursive: true, force: true, maxRetries: 5});

    try
    {
        fs.renameSync(state.log, requestedStatePath.replace(/\.json$/, '.log'));
    }
    catch {}

    return finish(0);
}

async function runInBrowser(options, args)
{
    const page = options.app.replace(/\.js$/, '.html');

    if (options.mode === 'browser' && !fs.existsSync(page))
        return fail(`no ${path.basename(page)} beside the app; eacp_web_executable `
                    + 'writes it when CMake configures');

    const url = await serveApp(options, args, relayEvent);

    if (options.mode === 'browser')
    {
        console.error(`launch: serving ${path.basename(options.app)} at ${url}`);
        openInDefaultBrowser(url);
        return;
    }

    if (!fs.existsSync(options.chrome))
        return fail('no Chrome; configure with -DEACP_WEB_CHROME=<path>, or pass '
                    + '--chrome <path>');

    requireFrames = options.runFor > 0 && options.webgpu;
    runForSeconds = options.runFor;
    setTimeout(() => fail(`the app did not exit within ${options.timeout} s`,
                          timeoutExitCode),
               options.timeout * 1000).unref();

    const ownChrome = () => startHeadlessChrome(options.chrome, url, options.webgpu);

    if (!options.sharedChrome
        || !await openInSharedChrome(options.sharedChrome, url, options.webgpu,
                                     ownChrome))
        ownChrome();
}

async function main()
{
    for (const [signal, number] of [['SIGINT', 2], ['SIGTERM', 15]])
        process.on(signal, () => finish(128 + number));

    let options;

    try { options = parseCommandLine(process.argv.slice(2)); }
    catch (error) { return fail(error.message, 2); }

    if (options.mode === 'open')
        return openFile(options.app);

    if (options.mode === 'start-chrome')
        return startSharedChrome(options.app, options.chrome, options.webgpu);

    if (options.mode === 'stop-chrome')
        return stopSharedChrome(options.app);

    const args = [...options.appArguments];

    if (options.companion)
    {
        try { args.push(await startCompanion(options.companion)); }
        catch (error) { return fail(`companion ${options.companion}: ${error.message}`); }
    }

    if (options.mode === 'node')
        return runUnderNode(options, args);

    try { await runInBrowser(options, args); }
    catch (error) { return fail(error.message); }
}

main().catch(error => fail(error.message));
