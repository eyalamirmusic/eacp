#pragma once

#include "../Utils/Common.h"

#include <optional>

namespace eacp::Apps
{
enum class AlertIcon
{
    info,
    warning,
    error
};

struct AlertOptions
{
    std::string title;
    std::string message;
    AlertIcon icon = AlertIcon::info;

    // The first is the primary one. Empty is one "OK".
    Vector<std::string> buttons;

    // Return presses it. Out of range is the first.
    int defaultButton = 0;

    // Escape, or closing the dialog, presses it. Unset or out of range: none.
    std::optional<int> cancelButton;
};

// An index into AlertOptions::buttons.
using AlertCallback = std::function<void(int button)>;

// Any thread; returns at once. Alerts show one at a time in call order, and
// `onDismissed` runs on the main thread, exactly once. On macOS and Windows the
// dialog runs a modal loop on the main thread.
void showAlert(const AlertOptions& options, AlertCallback onDismissed = {});

// Called on the main thread at each alert's turn; may answer `onDismissed`
// from any thread, once. Dropping it unanswered answers unanswered.
using AlertPresenter =
    std::function<void(const AlertOptions& options, AlertCallback onDismissed)>;

// Any thread. nullptr restores the platform's dialog. Replacing a presenter
// answers the alert it holds as unanswered.
void setAlertPresenter(AlertPresenter presenter);

namespace Detail
{
AlertOptions resolveAlertOptions(const AlertOptions& options);
int unansweredButton(const AlertOptions& options);
int answerForButton(const AlertOptions& options, long index);
int pendingAlertCount();

// Main thread only.
void showNativeAlert(const AlertOptions& options, AlertCallback onDismissed);
void answerUnshownAlert(const AlertOptions& options,
                        const AlertCallback& onDismissed);

namespace WindowsIds
{
constexpr int ok = 1;
constexpr int cancel = 2;
constexpr int abort = 3;
constexpr int retry = 4;
constexpr int ignore = 5;
constexpr int yes = 6;
constexpr int no = 7;
constexpr int firstTaskDialogButton = 100;
} // namespace WindowsIds

int answerForTaskDialog(const AlertOptions& options, int id);

enum class MessageBoxButtons
{
    ok,
    okCancel,
    yesNo,
    yesNoCancel,
    abortRetryIgnore
};

struct MessageBoxPlan
{
    MessageBoxButtons buttons = MessageBoxButtons::ok;

    // The alert's button behind each box button, in the box's order; empty for
    // more than three buttons.
    Vector<int> answers;

    // An index into `answers`.
    int defaultBoxButton = 0;

    bool labelsInText = false;
};

MessageBoxPlan planMessageBox(const AlertOptions& options);
std::string messageBoxText(const AlertOptions& options, const MessageBoxPlan& plan);
int answerForMessageBox(const AlertOptions& options,
                        const MessageBoxPlan& plan,
                        int id);

Vector<std::string> zenityAlertArguments(const AlertOptions& options);
int answerForZenity(const AlertOptions& options,
                    int exitCode,
                    const std::string& output);

// std::nullopt for more than three buttons.
std::optional<Vector<std::string>>
    kdialogAlertArguments(const AlertOptions& options);
int answerForKdialog(const AlertOptions& options, int exitCode);

// Each slot holds an index into AlertOptions::buttons, or -1 when empty. With
// more than three buttons the dialog is a list and every slot is -1.
struct AndroidDialogPlan
{
    int positive = -1;
    int negative = -1;
    int neutral = -1;
    bool usesList = false;
};

AndroidDialogPlan planAndroidDialog(const AlertOptions& options);
} // namespace Detail
} // namespace eacp::Apps
