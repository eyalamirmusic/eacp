// Runs the one app whose settings eacp_web_executable wrote into its page, as
// the JSON of <script id="eacp-config">. Module is set up here before the
// app's script loads, so the program's output goes to the pane and its first
// window takes the canvas. Every arg parameter is one argument, and any replace
// the defaults; gallery=1 shows the way back to the gallery's list; with
// relay=1 (Launch.mjs's browser mode) every line and the exit code also go to
// POST /events, so the terminal sees what the page does. Nothing else is
// fetched, so with the wasm in the .js (singleFile) the page runs from file://
// too.
(() =>
{
    const config = JSON.parse(document.getElementById('eacp-config').textContent);
    const params = new URLSearchParams(location.search);
    const name = config.name;
    const args = params.has('arg') ? params.getAll('arg') : config.arguments;
    const relay = params.get('relay') === '1';
    const status = document.getElementById('status');
    const output = document.getElementById('output');
    const canvas = document.getElementById('canvas');
    const queue = [];
    let sending = false;

    document.getElementById('back').hidden = params.get('gallery') !== '1';

    // A gallery executable's page names the demo its arguments pick.
    const demo = args[args.indexOf('--demo') + 1];

    if (args.includes('--demo') && config.demos && demo in config.demos)
    {
        document.title = `${demo} (${name})`;
        document.querySelector('header h1').textContent = demo;
        document.querySelector('header p').textContent = config.demos[demo];
    }

    const badges = [[config.webgpu, 'webgpu', 'WebGPU'], [config.jspi, 'jspi', 'JSPI'],
                    [config.console, 'console', 'console'],
                    [config.threads, 'threads', 'threads'],
                    [config.companion, 'companion', 'needs ' + config.companion]];

    for (const [shown, kind, label] of badges)
    {
        if (!shown)
            continue;

        const badge = document.createElement('span');
        badge.className = 'badge ' + kind;
        badge.textContent = label;
        document.getElementById('badges').append(badge);
    }

    const pump = () =>
    {
        if (!relay || sending || queue.length === 0)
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

    const setStatus = (text, kind = '') =>
    {
        status.textContent = text;
        status.className = kind;
    };

    const show = (text, kind) =>
    {
        const atBottom = output.scrollTop + output.clientHeight >= output.scrollHeight - 4;
        const line = document.createElement('span');
        line.className = kind;
        line.textContent = text + '\n';
        output.appendChild(line);

        if (atBottom)
            output.scrollTop = output.scrollHeight;
    };

    const print = (stream, text) =>
    {
        show(text, stream === 'err' ? 'err' : '');
        report({kind: stream, text});
    };

    let exitCode = null;

    // WebGPU.js settles both requests before the runtime is initialized.
    const missingDevice = () =>
    {
        if (!config.webgpu || Module.preinitializedWebGPUDevice)
            return '';

        return Module.eacpWebGPUAdapterName
            ? `${name} needs a WebGPU device, which this browser failed to create.`
            : `${name} needs a WebGPU adapter, which this browser does not provide.`;
    };

    let hasFailedToStart = false;

    const initialized = () =>
    {
        const reason = missingDevice();

        if (!reason)
            return setStatus(`${name} running`);

        hasFailedToStart = true;
        setStatus(reason, 'failed');
        show(reason, 'note');
    };

    const exited = code =>
    {
        if (exitCode === null || (exitCode === 0 && code !== 0))
        {
            if (!hasFailedToStart)
                setStatus(`${name} exited with code ${code}`,
                          code === 0 ? 'exited' : 'failed');

            show(`exited with code ${code}`, 'note');
        }

        exitCode = exitCode || code;
        report({kind: 'exit', code});
    };

    const missing = () =>
    {
        const needs = [];

        if (config.webgpu && !('gpu' in navigator))
            needs.push('WebGPU (navigator.gpu)');

        if (config.jspi && typeof WebAssembly.Suspending !== 'function')
            needs.push('JSPI (WebAssembly.Suspending) for its blocking calls');

        return needs;
    };

    // Window-Web.js gives the page canvas a tabindex when a window claims it.
    const watchCanvas = () =>
    {
        const claimed = () => canvas.hasAttribute('tabindex');
        const observer = new MutationObserver(() =>
        {
            if (!claimed())
                return;

            document.body.classList.add('claimed');
            observer.disconnect();
        });
        observer.observe(canvas, {attributes: true});
    };

    const block = (text, offerAnyway) =>
    {
        setStatus(text, 'blocked');
        show(text, 'note');

        if (!offerAnyway)
            return;

        const button = document.createElement('button');
        button.type = 'button';
        button.textContent = 'Run anyway';
        button.addEventListener('click', () =>
        {
            params.set('force', '1');
            location.search = params.toString();
        });
        status.appendChild(button);
    };

    const needs = missing();

    if (needs.length > 0)
        return block(`${name} needs ${needs.join(' and ')}, which this browser does not `
                     + 'provide.', false);

    if (!config.singleFile && location.protocol === 'file:')
        return block(`${name} keeps its .wasm in a file of its own, which a page opened `
                     + 'from file:// cannot fetch: serve this folder over http, run it '
                     + `with ${name}-run, or build with EACP_WEB_SINGLE_FILE on.`, false);

    // Workers share the program's memory as a SharedArrayBuffer, which a
    // browser hands only to a page served with COOP and COEP.
    if (config.threads && !globalThis.crossOriginIsolated)
        return block(`${name} runs on threads, which need a page served cross-origin `
                     + 'isolated (Cross-Origin-Opener-Policy: same-origin and '
                     + 'Cross-Origin-Embedder-Policy: require-corp) for '
                     + `SharedArrayBuffer, and this one is not: run it with ${name}-run, `
                     + 'which serves it so, or from a server sending those headers.',
                     false);

    if (config.companion && params.get('force') !== '1')
        return block(`${name} talks to a server that ${config.companion} starts beside `
                     + `it, which a static host does not have: run it with ${name}-run `
                     + 'instead.', true);

    window.addEventListener('error', e => print('err', 'page error: ' + e.message));
    window.addEventListener('unhandledrejection',
                            e => print('err', 'unhandled rejection: ' + e.reason));

    watchCanvas();

    globalThis.Module = {
        arguments: args,
        canvas,
        print: text => print('out', text),
        printErr: text => print('err', text),
        onRuntimeInitialized: initialized,
        onExit: exited,
        onAbort: reason =>
        {
            print('err', 'aborted: ' + reason);
            exited(1);
        },
    };

    setStatus(`Loading ${name}`);
    const element = document.createElement('script');
    element.src = config.script;
    element.onerror = () =>
    {
        print('err', 'could not load ' + config.script);
        exited(1);
    };
    document.body.appendChild(element);
})();
