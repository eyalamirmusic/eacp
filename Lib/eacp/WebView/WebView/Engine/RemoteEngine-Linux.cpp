#include "RemoteEngine-Linux.h"

#include <eacp/Core/Threads/EventLoop-Linux.h>

#include <cerrno>
#include <fcntl.h>
#include <optional>
#include <poll.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>

namespace eacp::Graphics::WebEngine
{
namespace
{
constexpr auto readChunkSize = 64 * 1024;

void makeNonBlocking(int fd)
{
    auto flags = ::fcntl(fd, F_GETFL, 0);

    if (flags >= 0)
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

bool wouldBlock(int error)
{
    return error == EAGAIN || error == EWOULDBLOCK;
}
} // namespace

struct RemoteEngine::Impl
{
    Impl(RemoteEngine& ownerToUse, int socketToUse)
        : owner(ownerToUse)
        , socket(socketToUse)
    {
        readBuffer.resize(readChunkSize);

        if (socket < 0)
        {
            connected = false;
            return;
        }

        makeNonBlocking(socket);
        watcher.emplace(socket, [this] { readAvailable(); });
    }

    ~Impl()
    {
        stopWatchingWritable();
        watcher.reset();

        if (socket >= 0)
            ::close(socket);
    }

    void send(const Command& command)
    {
        if (!connected)
            return;

        outgoing += encodeFrame(command);
        flush();
    }

    void flush()
    {
        while (connected && writeOffset < outgoing.size())
        {
            auto written = ::send(socket,
                                  outgoing.data() + writeOffset,
                                  outgoing.size() - writeOffset,
                                  MSG_NOSIGNAL);

            if (written > 0)
            {
                writeOffset += (std::size_t) written;
                continue;
            }

            if (written < 0 && errno == EINTR)
                continue;

            if (written < 0 && wouldBlock(errno))
            {
                watchWritable();
                return;
            }

            disconnect();
            return;
        }

        outgoing.clear();
        writeOffset = 0;
        stopWatchingWritable();
    }

    void readAvailable()
    {
        auto peerGone = false;

        while (connected)
        {
            auto got = ::recv(socket, readBuffer.data(), readBuffer.size(), 0);

            if (got > 0)
            {
                reader.append({readBuffer.data(), (std::size_t) got});
                continue;
            }

            if (got < 0 && errno == EINTR)
                continue;

            if (got < 0 && wouldBlock(errno))
                break;

            peerGone = true;
            break;
        }

        if (!deliverFrames())
            return;

        if (peerGone || reader.hasFailed())
            disconnect();
    }

    // False when the owner was destroyed from inside onEvent.
    bool deliverFrames()
    {
        auto token = std::weak_ptr<bool> {alive};

        while (auto frame = reader.next())
        {
            auto event = decodeEvent(std::move(*frame));

            if (!event)
                continue;

            owner.onEvent(std::move(*event));

            if (token.expired())
                return false;
        }

        return true;
    }

    void disconnect()
    {
        if (!connected)
            return;

        connected = false;
        stopWatchingWritable();
        watcher.reset();

        Threads::callAsync(
            [token = std::weak_ptr<bool> {alive}, this]
            {
                if (!token.expired())
                    owner.onDisconnected();
            });
    }

    void watchWritable()
    {
        if (watchingWritable)
            return;

        watchingWritable = true;
        Threads::addLoopSource(socket, POLLOUT, [this] { flush(); });
    }

    void stopWatchingWritable()
    {
        if (!watchingWritable)
            return;

        watchingWritable = false;
        Threads::removeLoopSource(socket);
    }

    RemoteEngine& owner;
    int socket = -1;
    bool connected = true;
    bool watchingWritable = false;
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    std::optional<Threads::FdWatcher> watcher;
    std::string outgoing;
    std::size_t writeOffset = 0;
    std::string readBuffer;
    FrameReader reader;
};

RemoteEngine::RemoteEngine(int socket)
    : impl(std::make_unique<Impl>(*this, socket))
{
}

RemoteEngine::~RemoteEngine() = default;

void RemoteEngine::send(Command command)
{
    impl->send(command);
}

bool RemoteEngine::isConnected() const
{
    return impl->connected;
}
} // namespace eacp::Graphics::WebEngine
