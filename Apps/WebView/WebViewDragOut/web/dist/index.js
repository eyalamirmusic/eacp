(function ()
{
    const list = document.getElementById('list');
    const status = document.getElementById('status');
    const selected = new Set();
    let files = [];

    if (!window.eacp || typeof window.eacp.invoke !== 'function')
    {
        list.innerHTML = '<div class="empty">Not running in the eacp host.</div>';
        return;
    }

    function isBundled(file)
    {
        return file.path.indexOf('/eacp-dragout/') !== -1;
    }

    function isImage(name)
    {
        return /\.(png|jpe?g|gif|webp|svg)$/i.test(name);
    }

    // Files are served off disk by the built-in `audiofile` scheme. The
    // path is absolute, so `audiofile://` + encoded path -> audiofile:///...
    function fileURL(path)
    {
        return 'audiofile://' + encodeURI(path);
    }

    // The inline player / preview for a row. Interacting with it must not
    // arm a drag or toggle selection, so swallow those gestures here.
    function buildPreview(file)
    {
        const el = isImage(file.name)
            ? document.createElement('img')
            : document.createElement('audio');

        if (isImage(file.name))
        {
            el.alt = file.name;
        }
        else
        {
            el.controls = true;
            // Stream lazily: nothing hits the scheme handler until play,
            // so listing the files doesn't fetch every audio up front.
            el.preload = 'none';
        }

        el.src = fileURL(file.path);
        el.addEventListener('mousedown', (event) => event.stopPropagation());
        el.addEventListener('click', (event) => event.stopPropagation());
        return el;
    }

    // Reflect the current selection without rebuilding the rows -- a full
    // re-render would recreate the <audio> elements and stop playback.
    function paintSelection()
    {
        list.querySelectorAll('.row').forEach((row, i) =>
            row.classList.toggle('selected', selected.has(i)));
    }

    function render()
    {
        list.innerHTML = '';

        files.forEach((file, index) =>
        {
            const row = document.createElement('div');
            row.className = 'row' + (selected.has(index) ? ' selected' : '');

            const head = document.createElement('div');
            head.className = 'row-head';

            const ico = document.createElement('span');
            ico.className = 'ico';
            ico.textContent = isImage(file.name) ? '▦' : '♪';

            const name = document.createElement('span');
            name.className = 'name';
            name.textContent = file.name;

            const tag = document.createElement('span');
            const bundled = isBundled(file);
            tag.className = 'tag' + (bundled ? ' bundled' : '');
            tag.textContent = bundled ? 'bundled' : '~/Downloads';

            head.append(ico, name, tag);
            row.append(head, buildPreview(file));

            // Arm on mousedown. If the pressed row is part of the current
            // selection, drag the whole selection; otherwise drag just it.
            // The native side starts the real drag from mouseDragged:.
            row.addEventListener('mousedown', () =>
            {
                const indices = selected.has(index) && selected.size > 0
                    ? [...selected]
                    : [index];
                const dragFiles = indices.map((i) => files[i]);
                window.eacp.invoke('armFileDrag', { files: dragFiles });
                status.textContent = 'Armed ' + dragFiles.length + ' file(s) — drag out…';
            });

            // Click toggles selection (plain click = single select).
            row.addEventListener('click', (event) =>
            {
                if (event.metaKey || event.shiftKey)
                {
                    selected.has(index)
                        ? selected.delete(index)
                        : selected.add(index);
                }
                else
                {
                    selected.clear();
                    selected.add(index);
                }
                paintSelection();
            });

            list.appendChild(row);
        });
    }

    window.eacp.invoke('listFiles')
        .then((result) =>
        {
            files = (result && result.files) || [];

            if (files.length === 0)
            {
                list.innerHTML =
                    '<div class="empty">No audio files found in ~/Downloads.</div>';
                return;
            }

            render();
            status.textContent = files.length + ' file(s) over the bridge.';
        })
        .catch((err) => { status.textContent = 'listFiles failed: ' + err; });
})();
