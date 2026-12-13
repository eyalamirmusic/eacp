#include "Alert.h"
#include "Shutdown.h"

#include <emscripten/em_js.h>
#include <emscripten/emscripten.h>

#include <map>

// A modal <dialog> in the page rather than window.alert or window.confirm:
// those block the browser's one main thread, which is the loop, and offer one
// or two fixed buttons. showModal() makes the rest of the page inert and takes
// the keys from the canvas; the default button has the focus, so Return
// presses it, and Escape is the cancel button, or nothing without one. A
// dialog closed some other way (a browser that will not let Escape be refused
// twice) is unanswered. Under node there is no document: nothing is shown.

extern "C"
{
    EMSCRIPTEN_KEEPALIVE void eacpWebAlertAnswered(int id, int button);
}

// clang-format off
EM_JS_DEPS(eacpWebAlert, "$UTF8ToString,$callUserCallback,$getValue");

EM_JS(int, eacpWebShowAlert, (int id, const char* title, const char* message,
                              int icon, const char** labels, int count,
                              int defaultButton, int cancelButton), {
    if (typeof document === 'undefined' || !document.body)
        return 0;

    if (!document.getElementById('eacp-alert-style'))
    {
        var style = document.createElement('style');
        style.id = 'eacp-alert-style';
        style.textContent =
            '.eacp-alert{color-scheme:light dark;background:Canvas;color:CanvasText;' +
            'border:none;border-radius:12px;padding:20px 22px 16px;' +
            'width:min(26rem,calc(100vw - 2rem));box-sizing:border-box;' +
            'font:14px/1.45 system-ui,-apple-system,"Segoe UI",sans-serif;' +
            'box-shadow:0 12px 40px rgba(0,0,0,.35)}' +
            '.eacp-alert::backdrop{background:rgba(0,0,0,.35)}' +
            '.eacp-alert-head{display:flex;gap:12px;align-items:flex-start}' +
            '.eacp-alert-icon{flex:none;width:28px;height:28px;border-radius:50%;' +
            'color:#fff;font:bold 17px/28px system-ui,sans-serif;text-align:center}' +
            '.eacp-alert-title{font-weight:600;font-size:15px;margin:3px 0 6px}' +
            '.eacp-alert-message{white-space:pre-wrap;overflow-wrap:anywhere;opacity:.85}' +
            '.eacp-alert-buttons{display:flex;flex-direction:row-reverse;' +
            'flex-wrap:wrap;gap:8px;margin-top:18px}' +
            '.eacp-alert-buttons button{font:inherit;padding:6px 16px;border-radius:7px;' +
            'border:1px solid rgba(128,128,128,.45);background:transparent;color:inherit;' +
            'cursor:pointer}' +
            '.eacp-alert-buttons button.eacp-alert-default{background:#0a64d6;' +
            'border-color:#0a64d6;color:#fff}' +
            '.eacp-alert-buttons button:focus-visible{outline:2px solid #4c9bff;' +
            'outline-offset:2px}';
        document.head.appendChild(style);
    }

    var icons = [['i', '#2f7de1'], ['!', '#d99a00'], ['!', '#d93025']];
    var dialog = document.createElement('dialog');
    dialog.className = 'eacp-alert';
    dialog.setAttribute('role', 'alertdialog');

    var head = document.createElement('div');
    head.className = 'eacp-alert-head';
    var badge = document.createElement('div');
    badge.className = 'eacp-alert-icon';
    badge.textContent = icons[icon][0];
    badge.style.background = icons[icon][1];
    badge.setAttribute('aria-hidden', 'true');
    var text = document.createElement('div');
    var heading = document.createElement('div');
    heading.className = 'eacp-alert-title';
    heading.textContent = UTF8ToString(title);
    var body = document.createElement('div');
    body.className = 'eacp-alert-message';
    body.textContent = UTF8ToString(message);
    text.appendChild(heading);
    text.appendChild(body);
    head.appendChild(badge);
    head.appendChild(text);
    dialog.appendChild(head);

    var open = Module['eacpAlerts'] || (Module['eacpAlerts'] = new Map());
    var answered = false;

    function answer(button)
    {
        if (answered)
            return;

        answered = true;
        open.delete(id);

        if (dialog.open)
            dialog.close();

        dialog.remove();
        callUserCallback(function() { _eacpWebAlertAnswered(id, button); });
    }

    var row = document.createElement('div');
    row.className = 'eacp-alert-buttons';
    var focused = null;

    for (var index = 0; index < count; ++index)
    {
        var button = document.createElement('button');
        button.type = 'button';
        button.textContent = UTF8ToString(getValue(labels + index * 4, '*'));
        button.onclick = (function(pressed) {
            return function() { answer(pressed); };
        })(index);

        if (index === defaultButton)
        {
            button.className = 'eacp-alert-default';
            focused = button;
        }

        row.appendChild(button);
    }

    dialog.appendChild(row);

    dialog.addEventListener('cancel', function(event) {
        event.preventDefault();

        if (cancelButton >= 0)
            answer(cancelButton);
    });

    dialog.addEventListener('close', function() { answer(-1); });

    open.set(id, function() {
        answered = true;
        dialog.remove();
    });

    document.body.appendChild(dialog);
    dialog.showModal();

    if (focused)
        focused.focus();

    return 1;
});

EM_JS(void, eacpWebRemoveAlerts, (), {
    var open = Module['eacpAlerts'];

    if (!open)
        return;

    open.forEach(function(remove) { remove(); });
    open.clear();
});
// clang-format on

namespace eacp::Apps
{
namespace
{
struct WebAlert
{
    AlertOptions options;
    AlertCallback onDismissed;
};

// Main thread only, which is where the page calls back too.
struct WebAlerts
{
    std::map<int, WebAlert> shown;
    int nextId = 0;
};

WebAlerts& webAlerts()
{
    static auto alerts = WebAlerts {};
    return alerts;
}

int iconIndex(AlertIcon icon)
{
    switch (icon)
    {
        case AlertIcon::warning:
            return 1;
        case AlertIcon::error:
            return 2;
        case AlertIcon::info:
            break;
    }

    return 0;
}

bool showInPage(int id, const AlertOptions& options)
{
    auto labels = Vector<const char*> {};

    for (auto& label: options.buttons)
        labels.add(label.c_str());

    return eacpWebShowAlert(id,
                            options.title.c_str(),
                            options.message.c_str(),
                            iconIndex(options.icon),
                            labels.getVector().data(),
                            labels.size(),
                            options.defaultButton,
                            options.cancelButton.value_or(-1))
           != 0;
}
} // namespace

// A quit leaves the page up, so the dialogs go with the app that raised them.
void Detail::showNativeAlert(const AlertOptions& options, AlertCallback onDismissed)
{
    auto& alerts = webAlerts();
    auto id = ++alerts.nextId;

    alerts.shown.emplace(id, WebAlert {options, onDismissed});

    if (!showInPage(id, options))
    {
        alerts.shown.erase(id);
        answerUnshownAlert(options, onDismissed);
        return;
    }

    addShutdownCallback(
        []
        {
            eacpWebRemoveAlerts();
            webAlerts().shown.clear();
        });
}
} // namespace eacp::Apps

void eacpWebAlertAnswered(int id, int button)
{
    auto& shown = eacp::Apps::webAlerts().shown;
    auto found = shown.find(id);

    if (found == shown.end())
        return;

    auto alert = std::move(found->second);
    shown.erase(found);

    alert.onDismissed(eacp::Apps::Detail::answerForButton(alert.options, button));
}
