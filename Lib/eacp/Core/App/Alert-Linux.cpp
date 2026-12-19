#include "Alert.h"
#include "Shutdown.h"

#include "../Process/Process.h"
#include "../Threads/Thread.h"
#include "../Utils/Logging.h"

#include <memory>

namespace eacp::Apps
{
namespace
{
using DialogProcess = std::shared_ptr<Processes::Process>;

DialogProcess launchDialog(const std::string& executable,
                           Vector<std::string> arguments)
{
    auto options = Processes::ProcessOptions {};
    options.executable = executable;
    options.arguments = std::move(arguments);

    auto dialog = std::make_shared<Processes::Process>(std::move(options));

    if (dialog->id() <= 0)
        return nullptr;

    dialog->closeInput();

    addShutdownCallback(
        [weakDialog = std::weak_ptr<Processes::Process>(dialog)]
        {
            if (auto running = weakDialog.lock())
                running->requestStop();
        });

    return dialog;
}

std::optional<int> runZenity(const AlertOptions& options)
{
    auto dialog = launchDialog("zenity", Detail::zenityAlertArguments(options));

    if (dialog == nullptr)
        return std::nullopt;

    auto exitCode = dialog->wait();
    return Detail::answerForZenity(options, exitCode, dialog->output());
}

std::optional<int> runKdialog(const AlertOptions& options)
{
    auto arguments = Detail::kdialogAlertArguments(options);

    if (!arguments)
    {
        LOG("Alert: kdialog has no more than three buttons");
        return std::nullopt;
    }

    auto dialog = launchDialog("kdialog", std::move(*arguments));

    if (dialog == nullptr)
        return std::nullopt;

    return Detail::answerForKdialog(options, dialog->wait());
}

void runAlertDialog(const AlertOptions& options, const AlertCallback& onDismissed)
{
    if (auto answer = runZenity(options))
        onDismissed(*answer);
    else if (auto kdialogAnswer = runKdialog(options))
        onDismissed(*kdialogAnswer);
    else
    {
        LOG_ONCE("eacp: alerts are not shown, since neither zenity nor kdialog "
                 "is on PATH");
        Detail::answerUnshownAlert(options, onDismissed);
    }
}
} // namespace

void Detail::showNativeAlert(const AlertOptions& options, AlertCallback onDismissed)
{
    Threads::launch([options, onDismissed = std::move(onDismissed)]
                    { runAlertDialog(options, onDismissed); },
                    {.name = "Alert", .joinAtShutdown = false});
}
} // namespace eacp::Apps
