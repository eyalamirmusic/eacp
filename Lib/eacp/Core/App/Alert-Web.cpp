#include "Alert.h"
#include "Shutdown.h"

#include <emscripten/emscripten.h>

#include <map>

extern "C"
{
    // 0 when there is no page to show it in, and nothing will answer.
    int eacp_web_show_alert(int id,
                            const char* title,
                            const char* message,
                            int icon,
                            const char** labels,
                            int count,
                            int defaultButton,
                            int cancelButton);
    void eacp_web_remove_alerts();
    EMSCRIPTEN_KEEPALIVE void eacp_web_alert_answered(int id, int button);
}

namespace eacp::Apps
{
namespace
{
struct WebAlert
{
    AlertOptions options;
    AlertCallback onDismissed;
};

// Main thread only.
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

    return eacp_web_show_alert(id,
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
            eacp_web_remove_alerts();
            webAlerts().shown.clear();
        });
}
} // namespace eacp::Apps

void eacp_web_alert_answered(int id, int button)
{
    auto& shown = eacp::Apps::webAlerts().shown;
    auto found = shown.find(id);

    if (found == shown.end())
        return;

    auto alert = std::move(found->second);
    shown.erase(found);

    alert.onDismissed(eacp::Apps::Detail::answerForButton(alert.options, button));
}
