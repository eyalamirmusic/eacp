#include "DBusLibrary-Linux.h"

#include <eacp/Core/Plugins/DynamicLibrary.h>
#include <eacp/Core/Utils/Singleton.h>

namespace eacp::Graphics::DBus
{
namespace
{
struct LoadedDBusLibrary
{
    LoadedDBusLibrary()
    {
        if (!module.open("libdbus-1.so.3"))
            return;

        complete = true;

        find(library.busGetPrivate, "dbus_bus_get_private");
        find(library.busAddMatch, "dbus_bus_add_match");
        find(library.busGetUniqueName, "dbus_bus_get_unique_name");

        find(library.connectionSetChangeSigpipe,
             "dbus_connection_set_change_sigpipe");
        find(library.connectionSetExitOnDisconnect,
             "dbus_connection_set_exit_on_disconnect");
        find(library.connectionSetWatchFunctions,
             "dbus_connection_set_watch_functions");
        find(library.connectionAddFilter, "dbus_connection_add_filter");
        find(library.connectionRemoveFilter, "dbus_connection_remove_filter");
        find(library.connectionSend, "dbus_connection_send");
        find(library.connectionDispatch, "dbus_connection_dispatch");
        find(library.connectionClose, "dbus_connection_close");
        find(library.connectionUnref, "dbus_connection_unref");

        find(library.watchGetUnixFd, "dbus_watch_get_unix_fd");
        find(library.watchGetFlags, "dbus_watch_get_flags");
        find(library.watchGetEnabled, "dbus_watch_get_enabled");
        find(library.watchHandle, "dbus_watch_handle");

        find(library.messageNewMethodCall, "dbus_message_new_method_call");
        find(library.messageNewMethodReturn, "dbus_message_new_method_return");
        find(library.messageNewError, "dbus_message_new_error");
        find(library.messageNewSignal, "dbus_message_new_signal");
        find(library.messageUnref, "dbus_message_unref");
        find(library.messageGetType, "dbus_message_get_type");
        find(library.messageGetPath, "dbus_message_get_path");
        find(library.messageGetInterface, "dbus_message_get_interface");
        find(library.messageGetMember, "dbus_message_get_member");
        find(library.messageGetSender, "dbus_message_get_sender");
        find(library.messageGetErrorName, "dbus_message_get_error_name");
        find(library.messageGetSignature, "dbus_message_get_signature");
        find(library.messageGetNoReply, "dbus_message_get_no_reply");
        find(library.messageSetNoReply, "dbus_message_set_no_reply");
        find(library.messageSetAutoStart, "dbus_message_set_auto_start");
        find(library.messageSetSerial, "dbus_message_set_serial");

        find(library.iterInit, "dbus_message_iter_init");
        find(library.iterGetArgType, "dbus_message_iter_get_arg_type");
        find(library.iterGetBasic, "dbus_message_iter_get_basic");
        find(library.iterNext, "dbus_message_iter_next");
        find(library.iterRecurse, "dbus_message_iter_recurse");
        find(library.iterInitAppend, "dbus_message_iter_init_append");
        find(library.iterAppendBasic, "dbus_message_iter_append_basic");
        find(library.iterAppendFixedArray, "dbus_message_iter_append_fixed_array");
        find(library.iterOpenContainer, "dbus_message_iter_open_container");
        find(library.iterCloseContainer, "dbus_message_iter_close_container");
    }

    template <typename Function>
    void find(Function& function, const char* name)
    {
        function = module.findFunction<Function>(name);
        complete = complete && function != nullptr;
    }

    Plugins::DynamicLibrary module;
    Library library;
    bool complete = false;
};
} // namespace

const Library* Library::get()
{
    auto& loaded = Singleton::getImmortal<LoadedDBusLibrary>();
    return loaded.complete ? &loaded.library : nullptr;
}
} // namespace eacp::Graphics::DBus
