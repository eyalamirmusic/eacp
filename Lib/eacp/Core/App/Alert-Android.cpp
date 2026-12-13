#include "Alert.h"
#include "Shutdown.h"

#include "../Android/Jni.h"
#include "../Threads/Thread.h"
#include "../Utils/Logging.h"

#include <atomic>
#include <chrono>
#include <memory>
#include <thread>

// An AlertDialog over the activity, built and shown on a thread of its own that
// runs a Looper, since a NativeActivity has no Java code to run on the UI
// thread and no way to implement a click listener. Each button is handed a
// Message whose callback is a FutureTask, the dismissal another, so a second
// thread can see which one ran: the button's message is handled before the
// dismissal the click goes on to post. That thread then quits the Looper and
// answers. It also dismisses the dialog at shutdown, and gives up on it,
// unanswered, when the activity it was shown over goes.

namespace eacp::Apps
{
namespace
{
constexpr auto buttonPositive = jint {-1};
constexpr auto buttonNegative = jint {-2};
constexpr auto buttonNeutral = jint {-3};
constexpr auto choiceModeSingle = jint {1};
constexpr auto dismissalPollInterval = std::chrono::milliseconds {50};

jint staticInt(Jni::Lookup& java, jclass owner, const char* name)
{
    auto* env = java.env;
    auto field =
        owner != nullptr ? env->GetStaticFieldID(owner, name, "I") : nullptr;

    if (Jni::failed(env) || field == nullptr)
    {
        LOG("Alert: android.R has no ", name);
        java.complete = false;
        return 0;
    }

    return env->GetStaticIntField(owner, field);
}

struct AlertJava
{
    void resolve(Jni::Lookup& java)
    {
        looper = java.findClass("android/os/Looper");
        handler = java.findClass("android/os/Handler");
        message = java.findClass("android/os/Message");
        futureTask = java.findClass("java/util/concurrent/FutureTask");
        thread = java.findClass("java/lang/Thread");
        string = java.findClass("java/lang/String");
        context = java.findClass("android/content/Context");
        builder = java.findClass("android/app/AlertDialog$Builder");
        alertDialog = java.findClass("android/app/AlertDialog");
        dialog = java.findClass("android/app/Dialog");
        view = java.findClass("android/view/View");
        listView = java.findClass("android/widget/ListView");
        arrayAdapter = java.findClass("android/widget/ArrayAdapter");

        prepare = java.staticMethod(looper, "prepare", "()V");
        myLooper = java.staticMethod(looper, "myLooper", "()Landroid/os/Looper;");
        loop = java.staticMethod(looper, "loop", "()V");
        quit = java.method(looper, "quit", "()V");
        newHandler = java.method(handler, "<init>", "(Landroid/os/Looper;)V");
        obtain = java.staticMethod(
            message,
            "obtain",
            "(Landroid/os/Handler;Ljava/lang/Runnable;)Landroid/os/Message;");
        newFutureTask = java.method(
            futureTask, "<init>", "(Ljava/lang/Runnable;Ljava/lang/Object;)V");
        isDone = java.method(futureTask, "isDone", "()Z");
        newThread = java.method(thread, "<init>", "()V");
        getText = java.method(context, "getText", "(I)Ljava/lang/CharSequence;");

        newBuilder = java.method(builder, "<init>", "(Landroid/content/Context;I)V");
        setTitle = java.method(builder,
                               "setTitle",
                               "(Ljava/lang/CharSequence;)Landroid/app/"
                               "AlertDialog$Builder;");
        setMessage = java.method(builder,
                                 "setMessage",
                                 "(Ljava/lang/CharSequence;)Landroid/app/"
                                 "AlertDialog$Builder;");
        setIcon =
            java.method(builder, "setIcon", "(I)Landroid/app/AlertDialog$Builder;");
        setCancelable = java.method(
            builder, "setCancelable", "(Z)Landroid/app/AlertDialog$Builder;");
        setView =
            java.method(builder,
                        "setView",
                        "(Landroid/view/View;)Landroid/app/AlertDialog$Builder;");
        create = java.method(builder, "create", "()Landroid/app/AlertDialog;");
        builderContext =
            java.method(builder, "getContext", "()Landroid/content/Context;");

        setButton = java.method(alertDialog,
                                "setButton",
                                "(ILjava/lang/CharSequence;Landroid/os/Message;)V");
        getButton =
            java.method(alertDialog, "getButton", "(I)Landroid/widget/Button;");
        setCanceledOnTouchOutside =
            java.method(dialog, "setCanceledOnTouchOutside", "(Z)V");
        setDismissMessage =
            java.method(dialog, "setDismissMessage", "(Landroid/os/Message;)V");
        show = java.method(dialog, "show", "()V");
        dismiss = java.method(dialog, "dismiss", "()V");
        requestFocus = java.method(view, "requestFocus", "()Z");

        newListView =
            java.method(listView, "<init>", "(Landroid/content/Context;)V");
        setAdapter =
            java.method(listView, "setAdapter", "(Landroid/widget/ListAdapter;)V");
        setChoiceMode = java.method(listView, "setChoiceMode", "(I)V");
        setItemChecked = java.method(listView, "setItemChecked", "(IZ)V");
        getCheckedItemPosition =
            java.method(listView, "getCheckedItemPosition", "()I");
        newArrayAdapter = java.method(arrayAdapter,
                                      "<init>",
                                      "(Landroid/content/Context;I[Ljava/lang/"
                                      "Object;)V");

        auto* drawables = java.findClass("android/R$drawable");
        infoIcon = staticInt(java, drawables, "ic_dialog_info");
        alertIcon = staticInt(java, drawables, "ic_dialog_alert");
        theme = staticInt(java,
                          java.findClass("android/R$style"),
                          "Theme_DeviceDefault_Dialog_Alert");
        singleChoiceItem = staticInt(java,
                                     java.findClass("android/R$layout"),
                                     "simple_list_item_single_choice");

        auto* strings = java.findClass("android/R$string");
        okText = staticInt(java, strings, "ok");
        cancelText = staticInt(java, strings, "cancel");
    }

    jclass looper = nullptr;
    jclass handler = nullptr;
    jclass message = nullptr;
    jclass futureTask = nullptr;
    jclass thread = nullptr;
    jclass string = nullptr;
    jclass context = nullptr;
    jclass builder = nullptr;
    jclass alertDialog = nullptr;
    jclass dialog = nullptr;
    jclass view = nullptr;
    jclass listView = nullptr;
    jclass arrayAdapter = nullptr;

    jmethodID prepare = nullptr;
    jmethodID myLooper = nullptr;
    jmethodID loop = nullptr;
    jmethodID quit = nullptr;
    jmethodID newHandler = nullptr;
    jmethodID obtain = nullptr;
    jmethodID newFutureTask = nullptr;
    jmethodID isDone = nullptr;
    jmethodID newThread = nullptr;
    jmethodID getText = nullptr;
    jmethodID newBuilder = nullptr;
    jmethodID setTitle = nullptr;
    jmethodID setMessage = nullptr;
    jmethodID setIcon = nullptr;
    jmethodID setCancelable = nullptr;
    jmethodID setView = nullptr;
    jmethodID create = nullptr;
    jmethodID builderContext = nullptr;
    jmethodID setButton = nullptr;
    jmethodID getButton = nullptr;
    jmethodID setCanceledOnTouchOutside = nullptr;
    jmethodID setDismissMessage = nullptr;
    jmethodID show = nullptr;
    jmethodID dismiss = nullptr;
    jmethodID requestFocus = nullptr;
    jmethodID newListView = nullptr;
    jmethodID setAdapter = nullptr;
    jmethodID setChoiceMode = nullptr;
    jmethodID setItemChecked = nullptr;
    jmethodID getCheckedItemPosition = nullptr;
    jmethodID newArrayAdapter = nullptr;

    jint infoIcon = 0;
    jint alertIcon = 0;
    jint theme = 0;
    jint singleChoiceItem = 0;
    jint okText = 0;
    jint cancelText = 0;
};

// What the waiting thread needs of a dialog that is up. The futures run on the
// Looper thread; isDone() may be asked from any.
struct ShownDialog
{
    AlertOptions options;
    Detail::AndroidDialogPlan plan;
    AlertCallback onDismissed;

    Jni::GlobalRef activity;
    Jni::GlobalRef looper;
    Jni::GlobalRef dialog;
    Jni::GlobalRef list;
    Jni::GlobalRef dismissed;
    Jni::GlobalRef positive;
    Jni::GlobalRef negative;
    Jni::GlobalRef neutral;

    std::atomic<bool> shuttingDown {false};
};

using SharedDialog = std::shared_ptr<ShownDialog>;

// Used once, by one button or the dismissal: a FutureTask over a Thread that
// is never started, whose run() does nothing.
jobject newRunOnceTask(JNIEnv* env, const AlertJava& java)
{
    auto* doNothing = env->NewObject(java.thread, java.newThread);

    if (Jni::failed(env) || doNothing == nullptr)
        return nullptr;

    auto* task =
        env->NewObject(java.futureTask, java.newFutureTask, doNothing, nullptr);
    return Jni::failed(env) ? nullptr : task;
}

jobject
    messageRunning(JNIEnv* env, const AlertJava& java, jobject handler, jobject task)
{
    if (task == nullptr)
        return nullptr;

    auto* message =
        env->CallStaticObjectMethod(java.message, java.obtain, handler, task);
    return Jni::failed(env) ? nullptr : message;
}

bool hasRun(JNIEnv* env, const AlertJava& java, const Jni::GlobalRef& task)
{
    if (task.get() == nullptr)
        return false;

    auto done = env->CallBooleanMethod(task.get(), java.isDone);
    return !Jni::failed(env) && done == JNI_TRUE;
}

jint iconFor(const AlertJava& java, AlertIcon icon)
{
    return icon == AlertIcon::info ? java.infoIcon : java.alertIcon;
}

jobject newBuilder(JNIEnv* env,
                   const AlertJava& java,
                   jobject activity,
                   const AlertOptions& options)
{
    auto* builder =
        env->NewObject(java.builder, java.newBuilder, activity, java.theme);

    if (Jni::failed(env) || builder == nullptr)
        return nullptr;

    env->CallObjectMethod(
        builder, java.setTitle, Jni::toJava(env, std::string_view {options.title}));

    if (!options.message.empty())
        env->CallObjectMethod(builder,
                              java.setMessage,
                              Jni::toJava(env, std::string_view {options.message}));

    env->CallObjectMethod(builder, java.setIcon, iconFor(java, options.icon));
    env->CallObjectMethod(
        builder, java.setCancelable, (jboolean) options.cancelButton.has_value());

    return Jni::failed(env) ? nullptr : builder;
}

// The buttons as a single-choice list, the default one checked.
jobject newButtonList(JNIEnv* env,
                      const AlertJava& java,
                      jobject context,
                      const AlertOptions& options)
{
    auto* labels = env->NewObjectArray(options.buttons.size(), java.string, nullptr);

    if (Jni::failed(env) || labels == nullptr)
        return nullptr;

    for (auto index = 0; index < options.buttons.size(); ++index)
        env->SetObjectArrayElement(
            labels,
            index,
            Jni::toJava(env, std::string_view {options.buttons[index]}));

    auto* adapter = env->NewObject(java.arrayAdapter,
                                   java.newArrayAdapter,
                                   context,
                                   java.singleChoiceItem,
                                   labels);
    auto* list = env->NewObject(java.listView, java.newListView, context);

    if (Jni::failed(env) || adapter == nullptr || list == nullptr)
        return nullptr;

    env->CallVoidMethod(list, java.setAdapter, adapter);
    env->CallVoidMethod(list, java.setChoiceMode, choiceModeSingle);
    env->CallVoidMethod(
        list, java.setItemChecked, (jint) options.defaultButton, JNI_TRUE);

    return Jni::failed(env) ? nullptr : list;
}

jint slotOf(const Detail::AndroidDialogPlan& plan, int button)
{
    if (plan.usesList || button == plan.positive)
        return buttonPositive;

    return button == plan.negative ? buttonNegative : buttonNeutral;
}

struct DialogSlot
{
    jint which;
    jobject label;
    Jni::GlobalRef& task;
};

Vector<DialogSlot> slotsFor(JNIEnv* env,
                            const AlertJava& java,
                            jobject activity,
                            ShownDialog& shown)
{
    auto& options = shown.options;
    auto& plan = shown.plan;
    auto slots = Vector<DialogSlot> {};

    auto labelOf = [&](int button)
    { return Jni::toJava(env, std::string_view {options.buttons[button]}); };

    if (plan.usesList)
    {
        auto* ok = env->CallObjectMethod(activity, java.getText, java.okText);
        slots.add({buttonPositive, ok, shown.positive});

        if (options.cancelButton)
        {
            auto* cancel =
                env->CallObjectMethod(activity, java.getText, java.cancelText);
            slots.add({buttonNegative, cancel, shown.negative});
        }

        return slots;
    }

    slots.add({buttonPositive, labelOf(plan.positive), shown.positive});

    if (plan.negative >= 0)
        slots.add({buttonNegative, labelOf(plan.negative), shown.negative});

    if (plan.neutral >= 0)
        slots.add({buttonNeutral, labelOf(plan.neutral), shown.neutral});

    return slots;
}

bool addButtons(JNIEnv* env,
                const AlertJava& java,
                jobject activity,
                jobject handler,
                jobject dialog,
                ShownDialog& shown)
{
    for (auto& slot: slotsFor(env, java, activity, shown))
    {
        auto* task = newRunOnceTask(env, java);
        auto* message = messageRunning(env, java, handler, task);

        if (message == nullptr || slot.label == nullptr)
            return false;

        slot.task.reset(env, task);
        env->CallVoidMethod(dialog, java.setButton, slot.which, slot.label, message);

        if (Jni::failed(env))
            return false;
    }

    return true;
}

bool watchDismissal(JNIEnv* env,
                    const AlertJava& java,
                    jobject handler,
                    jobject dialog,
                    ShownDialog& shown)
{
    auto* task = newRunOnceTask(env, java);
    auto* message = messageRunning(env, java, handler, task);

    if (message == nullptr)
        return false;

    shown.dismissed.reset(env, task);
    env->CallVoidMethod(dialog, java.setDismissMessage, message);
    return !Jni::failed(env);
}

// Return presses the focused button, so the default one is focused for a
// hardware keyboard; in touch mode this does nothing.
void focusDefaultButton(JNIEnv* env,
                        const AlertJava& java,
                        jobject dialog,
                        const ShownDialog& shown)
{
    if (shown.plan.usesList)
        return;

    auto* button = env->CallObjectMethod(
        dialog, java.getButton, slotOf(shown.plan, shown.options.defaultButton));

    if (!Jni::failed(env) && button != nullptr)
        env->CallBooleanMethod(button, java.requestFocus);

    Jni::failed(env);
}

// On the Looper thread: builds and shows the dialog, false on any failure.
bool showDialog(JNIEnv* env,
                const AlertJava& java,
                jobject activity,
                ShownDialog& shown)
{
    env->CallStaticVoidMethod(java.looper, java.prepare);
    auto* looper = env->CallStaticObjectMethod(java.looper, java.myLooper);

    if (Jni::failed(env) || looper == nullptr)
        return false;

    auto* handler = env->NewObject(java.handler, java.newHandler, looper);
    auto* builder = newBuilder(env, java, activity, shown.options);

    if (Jni::failed(env) || handler == nullptr || builder == nullptr)
        return false;

    if (shown.plan.usesList)
    {
        // The dialog's themed context, so the rows look like the dialog's own.
        auto* themed = env->CallObjectMethod(builder, java.builderContext);
        auto* list = !Jni::failed(env) && themed != nullptr
                         ? newButtonList(env, java, themed, shown.options)
                         : nullptr;

        if (list == nullptr)
            return false;

        shown.list.reset(env, list);
        env->CallObjectMethod(builder, java.setView, list);
    }

    auto* dialog = env->CallObjectMethod(builder, java.create);

    if (Jni::failed(env) || dialog == nullptr)
        return false;

    env->CallVoidMethod(dialog, java.setCanceledOnTouchOutside, JNI_FALSE);

    if (!addButtons(env, java, activity, handler, dialog, shown)
        || !watchDismissal(env, java, handler, dialog, shown))
        return false;

    env->CallVoidMethod(dialog, java.show);

    if (Jni::failed(env))
        return false;

    focusDefaultButton(env, java, dialog, shown);

    shown.activity.reset(env, activity);
    shown.looper.reset(env, looper);
    shown.dialog.reset(env, dialog);
    return true;
}

bool activityIsGone(JNIEnv* env, const ShownDialog& shown)
{
    auto frame = Jni::LocalFrame {env, 4};
    auto* current = Jni::activity(env);

    return current == nullptr || !env->IsSameObject(current, shown.activity.get());
}

int answerOf(JNIEnv* env, const AlertJava& java, const ShownDialog& shown)
{
    auto& options = shown.options;
    auto& plan = shown.plan;

    if (hasRun(env, java, shown.positive))
    {
        if (!plan.usesList)
            return plan.positive;

        auto checked =
            env->CallIntMethod(shown.list.get(), java.getCheckedItemPosition);
        return Jni::failed(env) ? Detail::unansweredButton(options)
                                : Detail::answerForButton(options, checked);
    }

    if (!plan.usesList && hasRun(env, java, shown.negative))
        return plan.negative;

    if (!plan.usesList && hasRun(env, java, shown.neutral))
        return plan.neutral;

    return Detail::unansweredButton(options);
}

// On a thread of its own: waits for the dismissal, then quits the Looper.
void awaitAnswer(const SharedDialog& shown)
{
    auto* env = Jni::currentEnv();
    const auto* java = env != nullptr ? Jni::resolveOnce<AlertJava>(env) : nullptr;

    if (java == nullptr)
    {
        Detail::answerUnshownAlert(shown->options, shown->onDismissed);
        return;
    }

    auto dismissRequested = false;

    while (!hasRun(env, *java, shown->dismissed))
    {
        if (activityIsGone(env, *shown))
        {
            LOG("Alert: its activity went while it was up, unanswered");
            break;
        }

        if (shown->shuttingDown && !std::exchange(dismissRequested, true))
        {
            env->CallVoidMethod(shown->dialog.get(), java->dismiss);
            Jni::failed(env);
        }

        std::this_thread::sleep_for(dismissalPollInterval);
    }

    auto answer = answerOf(env, *java, *shown);

    env->CallVoidMethod(shown->looper.get(), java->quit);
    Jni::failed(env);

    shown->onDismissed(answer);
}

void runDialogThread(const SharedDialog& shown)
{
    auto* env = Jni::currentEnv();

    if (env == nullptr)
    {
        Detail::answerUnshownAlert(shown->options, shown->onDismissed);
        return;
    }

    auto frame = Jni::LocalFrame {env, 64};
    const auto* java = Jni::resolveOnce<AlertJava>(env);
    auto* activity = Jni::activity(env);

    if (java == nullptr || activity == nullptr
        || !showDialog(env, *java, activity, *shown))
    {
        Detail::answerUnshownAlert(shown->options, shown->onDismissed);
        return;
    }

    addShutdownCallback(
        [weakShown = std::weak_ptr<ShownDialog>(shown)]
        {
            if (auto stillShown = weakShown.lock())
                stillShown->shuttingDown = true;
        });

    Threads::launch([shown] { awaitAnswer(shown); },
                    {.name = "Alert Answer", .joinAtShutdown = false});

    env->CallStaticVoidMethod(java->looper, java->loop);
    Jni::failed(env);
}
} // namespace

void Detail::showNativeAlert(const AlertOptions& options, AlertCallback onDismissed)
{
    auto shown = std::make_shared<ShownDialog>();
    shown->options = options;
    shown->plan = planAndroidDialog(options);
    shown->onDismissed = std::move(onDismissed);

    Threads::launch([shown] { runDialogThread(shown); },
                    {.name = "Alert", .joinAtShutdown = false});
}
} // namespace eacp::Apps
