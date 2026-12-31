#include "SessionBus-Linux.h"

#include <eacp/Core/Threads/EventLoop-Linux.h>
#include <eacp/Core/Utils/Environment.h>

#include <filesystem>
#include <poll.h>

namespace eacp::Graphics::DBus
{
namespace
{
// Keeps a flood of messages from starving the rest of the loop.
constexpr auto maxDispatchesPerRound = 64;

// Without an address libdbus would start a bus of its own through dbus-launch.
bool sessionBusHasAddress()
{
    if (!getEnvValue("DBUS_SESSION_BUS_ADDRESS").empty())
        return true;

    auto runtimeDirectory = getEnvValue("XDG_RUNTIME_DIR");
    auto error = std::error_code {};

    return !runtimeDirectory.empty()
           && std::filesystem::exists(runtimeDirectory + "/bus", error);
}

short pollEventsFromWatch(unsigned flags)
{
    auto events = 0;

    if ((flags & WatchFlags::readable) != 0)
        events |= POLLIN;
    if ((flags & WatchFlags::writable) != 0)
        events |= POLLOUT;

    return (short) events;
}

unsigned watchFlagsFromPoll(short events)
{
    auto flags = 0u;

    if ((events & POLLIN) != 0)
        flags |= WatchFlags::readable;
    if ((events & POLLOUT) != 0)
        flags |= WatchFlags::writable;
    if ((events & POLLERR) != 0)
        flags |= WatchFlags::error;
    if ((events & POLLHUP) != 0)
        flags |= WatchFlags::hangup;

    return flags;
}
} // namespace

struct SessionBus::State : std::enable_shared_from_this<State>
{
    explicit State(Handler handlerToUse)
        : handler(std::move(handlerToUse))
    {
    }

    ~State() { close(); }

    bool open()
    {
        library = Library::get();

        if (library == nullptr || !sessionBusHasAddress())
            return false;

        library->connectionSetChangeSigpipe(0);

        // Blocks for up to 25 seconds on a bus that accepts but never answers.
        connection = library->busGetPrivate(BusType::Session, nullptr);

        if (connection == nullptr)
            return false;

        library->connectionSetExitOnDisconnect(connection, 0);

        auto ready = library->connectionAddFilter(
                         connection, &State::filterMessage, this, nullptr)
                         != 0
                     && library->connectionSetWatchFunctions(connection,
                                                             &State::watchAdded,
                                                             &State::watchRemoved,
                                                             &State::watchToggled,
                                                             this,
                                                             nullptr)
                            != 0;

        if (!ready)
            close();

        return ready;
    }

    void close()
    {
        if (connection == nullptr)
            return;

        auto* closing = std::exchange(connection, nullptr);

        library->connectionRemoveFilter(closing, &State::filterMessage, this);
        library->connectionSetWatchFunctions(
            closing, nullptr, nullptr, nullptr, nullptr, nullptr);

        library->connectionClose(closing);
        library->connectionUnref(closing);
    }

    // libdbus drops its watches when the bus goes, and with them the loop source
    // that would dispatch its Disconnected message.
    bool isConnected() const { return connection != nullptr && !watches.empty(); }

    static HandlerResult
        filterMessage(Connection*, Message* message, void* data) noexcept
    {
        auto& self = *static_cast<State*>(data);

        if (!isMethodCall(*message) && !isSignal(*message))
            return HandlerResult::NotYetHandled;

        return self.handler(*message) ? HandlerResult::Handled
                                      : HandlerResult::NotYetHandled;
    }

    static Bool watchAdded(Watch* watch, void* data) noexcept
    {
        auto& self = *static_cast<State*>(data);
        self.watches.add(watch);
        self.updateLoopSource();
        return 1;
    }

    static void watchRemoved(Watch* watch, void* data) noexcept
    {
        auto& self = *static_cast<State*>(data);
        self.watches.removeAllMatches(watch);
        self.updateLoopSource();
    }

    static void watchToggled(Watch*, void* data) noexcept
    {
        static_cast<State*>(data)->updateLoopSource();
    }

    // libdbus watches one socket through a watch for reading and another for
    // writing, and the loop has one source per descriptor. The source stays
    // while every watch is disabled, for its prepare to go on dispatching.
    void updateLoopSource()
    {
        if (watches.empty())
        {
            if (sourceFd >= 0)
                Threads::removeLoopSource(std::exchange(sourceFd, -1));

            return;
        }

        auto fd = library->watchGetUnixFd(watches.front());
        auto events = short {};

        for (auto* watch: watches)
            if (library->watchGetEnabled(watch) != 0)
                events |= pollEventsFromWatch(library->watchGetFlags(watch));

        if (fd == sourceFd && events == sourceEvents)
            return;

        sourceFd = fd;
        sourceEvents = events;

        auto weak = weak_from_this();

        Threads::addLoopSource(
            fd,
            events,
            [weak]
            {
                if (auto self = weak.lock())
                    self->handleReadySocket();
            },
            [weak]
            {
                if (auto self = weak.lock())
                    self->dispatchQueued();
            });
    }

    void handleReadySocket()
    {
        auto polled = pollfd {sourceFd, sourceEvents, 0};

        if (::poll(&polled, 1, 0) <= 0)
            return;

        auto ready = watchFlagsFromPoll(polled.revents);
        auto pending = watches;

        for (auto* watch: pending)
            if (watches.contains(watch) && library->watchGetEnabled(watch) != 0)
                library->watchHandle(watch, ready);
    }

    // Run before every wait, so whatever put a message in the queue, reading
    // the socket or a blocking call, it is handled before the loop sleeps.
    // libdbus deadlocks when dispatched from inside a handler.
    void dispatchQueued()
    {
        if (dispatching)
            return;

        dispatching = true;
        auto remaining = maxDispatchesPerRound;

        while (remaining > 0 && connection != nullptr
               && library->connectionDispatch(connection)
                      == DispatchStatus::DataRemains)
            --remaining;

        dispatching = false;

        if (remaining == 0)
            wakeLoopForAnotherRound();
    }

    static void wakeLoopForAnotherRound()
    {
        Threads::callAsync([] {});
    }

    Handler handler = [](Message&) { return false; };
    const Library* library = nullptr;
    Connection* connection = nullptr;
    Vector<Watch*> watches;
    int sourceFd = -1;
    short sourceEvents = 0;
    bool dispatching = false;
};

SessionBus::SessionBus() = default;

SessionBus::~SessionBus()
{
    if (state)
        state->close();
}

bool SessionBus::connect(Handler handler)
{
    if (state)
        state->close();

    state = std::make_shared<State>(std::move(handler));
    return state->open();
}

bool SessionBus::isConnected() const
{
    return state && state->isConnected();
}

std::string SessionBus::getUniqueName() const
{
    if (!isConnected())
        return {};

    auto* name = state->library->busGetUniqueName(state->connection);
    return name != nullptr ? std::string {name} : std::string {};
}

void SessionBus::send(Message& message)
{
    if (isConnected())
        state->library->connectionSend(state->connection, &message, nullptr);
}

void SessionBus::addMatch(const std::string& rule)
{
    if (isConnected())
        state->library->busAddMatch(state->connection, rule.c_str(), nullptr);
}
} // namespace eacp::Graphics::DBus
