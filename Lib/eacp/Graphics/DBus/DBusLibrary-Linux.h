#pragma once

#include <cstdint>

// The part of libdbus-1 eacp calls, declared here and opened by name at run
// time, so neither building nor starting an app needs the library.

namespace eacp::Graphics::DBus
{
struct Connection;
struct Message;
struct Watch;

using Bool = std::uint32_t;

// Room for libdbus's own, which is no larger on any target.
struct MessageIterator
{
    void* storage[16] = {};
};

enum class BusType : int
{
    Session = 0
};

enum class MessageType : int
{
    MethodCall = 1,
    Signal = 4
};

enum class HandlerResult : int
{
    Handled = 0,
    NotYetHandled = 1
};

enum class DispatchStatus : int
{
    DataRemains = 0
};

namespace WatchFlags
{
constexpr auto readable = 1u;
constexpr auto writable = 2u;
constexpr auto error = 4u;
constexpr auto hangup = 8u;
} // namespace WatchFlags

using WatchAdded = Bool (*)(Watch*, void*);
using WatchChanged = void (*)(Watch*, void*);
using FreeData = void (*)(void*);
using MessageFilter = HandlerResult (*)(Connection*, Message*, void*);

struct Library
{
    // Null when the library, or one of the functions, is missing. Opened on
    // the first call and kept for the life of the process.
    static const Library* get();

    Connection* (*busGetPrivate)(BusType, void* error) = nullptr;
    void (*busAddMatch)(Connection*, const char* rule, void* error) = nullptr;
    const char* (*busGetUniqueName)(Connection*) = nullptr;

    void (*connectionSetChangeSigpipe)(Bool) = nullptr;
    void (*connectionSetExitOnDisconnect)(Connection*, Bool) = nullptr;
    Bool (*connectionSetWatchFunctions)(Connection*,
                                        WatchAdded added,
                                        WatchChanged removed,
                                        WatchChanged toggled,
                                        void* data,
                                        FreeData) = nullptr;
    Bool (*connectionAddFilter)(Connection*,
                                MessageFilter,
                                void* data,
                                FreeData) = nullptr;
    void (*connectionRemoveFilter)(Connection*, MessageFilter, void* data) = nullptr;
    Bool (*connectionSend)(Connection*, Message*, std::uint32_t* serial) = nullptr;
    DispatchStatus (*connectionDispatch)(Connection*) = nullptr;
    void (*connectionClose)(Connection*) = nullptr;
    void (*connectionUnref)(Connection*) = nullptr;

    int (*watchGetUnixFd)(Watch*) = nullptr;
    unsigned (*watchGetFlags)(Watch*) = nullptr;
    Bool (*watchGetEnabled)(Watch*) = nullptr;
    Bool (*watchHandle)(Watch*, unsigned flags) = nullptr;

    Message* (*messageNewMethodCall)(const char* destination,
                                     const char* path,
                                     const char* interface,
                                     const char* method) = nullptr;
    Message* (*messageNewMethodReturn)(Message* call) = nullptr;
    Message* (*messageNewError)(Message* call,
                                const char* name,
                                const char* text) = nullptr;
    Message* (*messageNewSignal)(const char* path,
                                 const char* interface,
                                 const char* name) = nullptr;
    void (*messageUnref)(Message*) = nullptr;
    int (*messageGetType)(Message*) = nullptr;
    const char* (*messageGetPath)(Message*) = nullptr;
    const char* (*messageGetInterface)(Message*) = nullptr;
    const char* (*messageGetMember)(Message*) = nullptr;
    const char* (*messageGetSender)(Message*) = nullptr;
    const char* (*messageGetErrorName)(Message*) = nullptr;
    const char* (*messageGetSignature)(Message*) = nullptr;
    Bool (*messageGetNoReply)(Message*) = nullptr;
    void (*messageSetNoReply)(Message*, Bool) = nullptr;
    void (*messageSetAutoStart)(Message*, Bool) = nullptr;
    void (*messageSetSerial)(Message*, std::uint32_t) = nullptr;

    Bool (*iterInit)(Message*, MessageIterator*) = nullptr;
    int (*iterGetArgType)(MessageIterator*) = nullptr;
    void (*iterGetBasic)(MessageIterator*, void* value) = nullptr;
    Bool (*iterNext)(MessageIterator*) = nullptr;
    void (*iterRecurse)(MessageIterator*, MessageIterator* sub) = nullptr;
    void (*iterInitAppend)(Message*, MessageIterator*) = nullptr;
    Bool (*iterAppendBasic)(MessageIterator*, int type, const void* value) = nullptr;
    Bool (*iterAppendFixedArray)(MessageIterator*,
                                 int elementType,
                                 const void* arrayPointer,
                                 int count) = nullptr;
    Bool (*iterOpenContainer)(MessageIterator*,
                              int type,
                              const char* contents,
                              MessageIterator* sub) = nullptr;
    Bool (*iterCloseContainer)(MessageIterator*, MessageIterator* sub) = nullptr;
};
} // namespace eacp::Graphics::DBus
