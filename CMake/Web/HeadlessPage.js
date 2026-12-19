// The code of the bare page Launch.mjs's headless mode serves at /, served
// beside it as /eacp-headless.js. It runs the app named in the JSON of
// <script id="eacp-config"> (script, arguments, runFor) and relays every line
// and the exit code to POST /events.
(() =>
{
    const config = JSON.parse(document.getElementById('eacp-config').textContent);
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
        line.textContent = text + '\n';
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
