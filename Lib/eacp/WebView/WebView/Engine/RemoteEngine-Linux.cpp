#include "RemoteEngine-Linux.h"

#include <eacp/Core/Threads/EventLoop-Linux.h>
#include <eacp/Core/Utils/UniqueFd.h>

#include <cerrno>
#include <optional>
#include <poll.h>
#include <string>
#include <sys/socket.h>

namespace eacp::Graphics::WebEngine
{
namespace
{
constexpr auto readChunkSize = 64 * 1024;
} // namespace

struct RemoteEngine::Impl
{
    Impl(RemoteEngine& ownerToUse, int socketToUse)
        : owner(ownerToUse)
        , socket(socketToUse)
    {
        readBuffer.resize(readChunkSize);

        if (!socket)
        {
            connected = false;
            return;
        }

        Posix::setNonBlocking(socket.get());
        watcher.emplace(socket.get(), [this] { readAvailable(); });
    }

    ~Impl()
    {
        stopWatchingWritable();
        watcher.reset();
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
            auto written = ::send(socket.get(),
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

            if (written < 0 && Posix::wouldBlock(errno))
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
            auto got = ::recv(socket.get(), readBuffer.data(), readBuffer.size(), 0);

            if (got > 0)
            {
                reader.append({readBuffer.data(), (std::size_t) got});
                continue;
            }

            if (got < 0 && errno == EINTR)
                continue;

            if (got < 0 && Posix::wouldBlock(errno))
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
        Threads::addLoopSource(socket.get(), POLLOUT, [this] { flush(); });
    }

    void stopWatchingWritable()
    {
        if (!watchingWritable)
            return;

        watchingWritable = false;
        Threads::removeLoopSource(socket.get());
    }

    RemoteEngine& owner;
    Posix::UniqueFd socket;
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
