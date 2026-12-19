// The apps web-gallery wrote into the page as the JSON of
// <script id="eacp-manifest"> (apps.json beside it holds the same), each a
// link to its own page with gallery=1, which gives that page its way back
// here. Nothing is fetched, so the list opens from file:// as well.
(() =>
{
    const manifest = JSON.parse(document.getElementById('eacp-manifest').textContent);
    const list = document.getElementById('list');
    const notice = document.getElementById('notice');

    const badgesOf = app =>
    {
        const badges = [];

        if (app.webgpu)
            badges.push(['webgpu', 'WebGPU']);

        if (app.jspi)
            badges.push(['jspi', 'JSPI']);

        if (app.console)
            badges.push(['console', 'console']);

        if (app.companion)
            badges.push(['companion', 'needs ' + app.companion]);

        return badges;
    };

    const element = (tag, className, text) =>
    {
        const node = document.createElement(tag);

        if (className)
            node.className = className;

        if (text)
            node.textContent = text;

        return node;
    };

    const cardFor = app =>
    {
        const card = element('a', 'card');
        card.href = app.page + (app.page.includes('?') ? '&' : '?') + 'gallery=1';
        card.append(element('h2', '', app.name), element('p', '', app.description || ''));

        const badges = element('div', 'badges');

        for (const [kind, label] of badgesOf(app))
            badges.append(element('span', 'badge ' + kind, label));

        card.append(badges);
        return card;
    };

    list.replaceChildren(...manifest.apps.map(cardFor));

    if (location.protocol === 'file:' && manifest.apps.some(app => !app.singleFile))
        notice.textContent = 'These apps keep their .wasm in a file of its own, which a '
                             + 'page opened from file:// cannot fetch: serve this folder '
                             + 'over http, or build with EACP_WEB_SINGLE_FILE on.';
})();
