#import <IOSurface/IOSurface.h>

#include "SharedTextureLink.h"

#include "MachPorts-macOS.h"

#include <eacp/Core/ObjC/CFRef.h>
#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/Core/Threads/Thread.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Logging.h>

#include <bsm/libbsm.h>
#include <servers/bootstrap.h>

#include <algorithm>
#include <cstdlib>
#include <limits>
#include <memory>
#include <optional>

namespace eacp::GPU
{
namespace
{
constexpr mach_msg_id_t sharedTextureMessageId = 0x65535458;

struct SharedTexturePayload
{
    std::uint64_t generation = 0;
    std::int32_t index = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
    std::int32_t reserved = 0;
};

struct SharedTextureMessage
{
    mach_msg_header_t header;
    mach_msg_body_t body;
    mach_msg_port_descriptor_t memory;
    SharedTexturePayload payload;
};

struct IncomingMessage
{
    SharedTextureMessage message;
    mach_msg_max_trailer_t trailer;
};

using SharedSurface = CFRef<IOSurfaceRef>;

std::string makeUnguessableAddress()
{
    std::uint64_t secret[2];
    arc4random_buf(secret, sizeof(secret));

    return Strings::format(
        "eacp.shared-texture.{:016x}{:016x}", secret[0], secret[1]);
}

MachReceiveRight checkInAddress(const std::string& address)
{
    auto name = mach_port_t {MACH_PORT_NULL};

    if (bootstrap_check_in(bootstrap_port, address.c_str(), &name) != KERN_SUCCESS)
        return {};

    return MachReceiveRight {name};
}

bool joinPortSet(const MachReceiveRight& port, const MachPortSet& set)
{
    return port.isValid() && set.isValid()
           && mach_port_insert_member(mach_task_self(), port.get(), set.get())
                  == KERN_SUCCESS;
}

bool hasMessageShape(const SharedTextureMessage& message)
{
    const auto& header = message.header;

    return header.msgh_id == sharedTextureMessageId
           && header.msgh_size == sizeof(SharedTextureMessage)
           && MACH_MSGH_BITS_IS_COMPLEX(header.msgh_bits)
           && message.body.msgh_descriptor_count == 1
           && message.memory.type == MACH_MSG_PORT_DESCRIPTOR
           && message.memory.disposition == MACH_MSG_TYPE_MOVE_SEND
           && message.payload.index >= 0;
}

// Reads the trailer where it sits after a message of the full size.
std::optional<pid_t> senderOf(const IncomingMessage& incoming)
{
    const auto& trailer = incoming.trailer;

    if (trailer.msgh_trailer_type != MACH_MSG_TRAILER_FORMAT_0
        || trailer.msgh_trailer_size < sizeof(mach_msg_audit_trailer_t))
        return std::nullopt;

    return audit_token_to_pid(trailer.msgh_audit);
}

SharedSurface openSurface(const SharedTextureMessage& message)
{
    auto surface =
        SharedSurface {IOSurfaceLookupFromMachPort(message.memory.name)};

    if (!surface || message.payload.width < 1 || message.payload.height < 1)
        return {};

    const auto matches =
        IOSurfaceGetWidth(surface) == (std::size_t) message.payload.width
        && IOSurfaceGetHeight(surface) == (std::size_t) message.payload.height;

    return matches ? std::move(surface) : SharedSurface {};
}

mach_msg_timeout_t toMachTimeout(Time::MS timeout)
{
    constexpr auto longest =
        (std::int64_t) std::numeric_limits<mach_msg_timeout_t>::max();

    return (mach_msg_timeout_t) std::clamp<std::int64_t>(timeout.count, 0, longest);
}

bool returnsRightsToSender(mach_msg_return_t result)
{
    return result == MACH_SEND_TIMED_OUT || result == MACH_SEND_INTERRUPTED;
}

bool sendMessage(mach_msg_header_t& header, Time::MS timeout)
{
    const auto result = mach_msg(&header,
                                 MACH_SEND_MSG | MACH_SEND_TIMEOUT,
                                 header.msgh_size,
                                 0,
                                 MACH_PORT_NULL,
                                 toMachTimeout(timeout),
                                 MACH_PORT_NULL);

    if (returnsRightsToSender(result))
        mach_msg_destroy(&header);

    return result == MACH_MSG_SUCCESS;
}

mach_msg_return_t receiveMessage(IncomingMessage& incoming, const MachPortSet& ports)
{
    constexpr auto auditTrailer = MACH_RCV_TRAILER_TYPE(MACH_MSG_TRAILER_FORMAT_0)
                                  | MACH_RCV_TRAILER_ELEMENTS(MACH_RCV_TRAILER_AUDIT);

    return mach_msg(&incoming.message.header,
                    MACH_RCV_MSG | auditTrailer,
                    0,
                    sizeof(incoming),
                    ports.get(),
                    MACH_MSG_TIMEOUT_NONE,
                    MACH_PORT_NULL);
}

// The kernel discarded one message; the ports still work.
bool lostOneMessage(mach_msg_return_t result)
{
    return result == MACH_RCV_TOO_LARGE || result == MACH_RCV_HEADER_ERROR
           || result == MACH_RCV_BODY_ERROR || result == MACH_RCV_INTERRUPTED;
}
} // namespace

struct SharedTextureReceiver::Native
{
    Native(Device& deviceToUse, OnReceived onReceivedToUse)
        : device(deviceToUse)
        , onReceived(std::move(onReceivedToUse))
        , requestedAddress(makeUnguessableAddress())
        , textures(checkInAddress(requestedAddress))
        , wake(allocateMachPort(MACH_PORT_RIGHT_RECEIVE))
        , ports(allocateMachPort(MACH_PORT_RIGHT_PORT_SET))
    {
        if (joinPortSet(textures, ports) && joinPortSet(wake, ports))
            address = requestedAddress;
        else
            LOG("GPU: could not open a shared texture receiver");
    }

    ~Native()
    {
        if (!worker.isJoinable())
            return;

        wakeWorker();
        worker.join();
    }

    void acceptFrom(long processId)
    {
        if (address.empty() || worker.isJoinable())
            return;

        worker.start([this, sender = (pid_t) processId] { receiveFrom(sender); });
    }

    void wakeWorker() const
    {
        auto header = mach_msg_header_t {};
        header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_MAKE_SEND_ONCE, 0);
        header.msgh_size = sizeof(header);
        header.msgh_remote_port = wake.get();

        sendMessage(header, Time::MS {0});
    }

    void receiveFrom(pid_t sender)
    {
        for (;;)
        {
            auto incoming = IncomingMessage {};
            const auto result = receiveMessage(incoming, ports);

            if (lostOneMessage(result))
                continue;

            if (result != MACH_MSG_SUCCESS)
            {
                LOG("GPU: shared texture receiver stopped: ",
                    mach_error_string(result));
                return;
            }

            const auto stopping =
                incoming.message.header.msgh_local_port == wake.get();

            if (!stopping)
                handle(incoming, sender);

            mach_msg_destroy(&incoming.message.header);

            if (stopping)
                return;
        }
    }

    void handle(const IncomingMessage& incoming, pid_t sender)
    {
        const auto& message = incoming.message;

        if (!hasMessageShape(message) || senderOf(incoming) != sender)
            return;

        auto surface = openSurface(message);

        if (!surface)
            return;

        const auto tag = SharedTextureTag {message.payload.generation,
                                           (int) message.payload.index};

        scope.call([this, tag, held = std::make_shared<SharedSurface>(
                                   std::move(surface))] { deliver(*held, tag); });
    }

    void deliver(const SharedSurface& surface, const SharedTextureTag& tag)
    {
        auto texture = SharedTexture {device, (void*) surface.get()};

        if (!texture.isValid())
            return;

        const auto callback = onReceived;
        callback(std::move(texture), tag);
    }

    Device& device;
    OnReceived onReceived;
    std::string requestedAddress;
    std::string address;

    MachReceiveRight textures;
    MachReceiveRight wake;
    MachPortSet ports;

    Threads::AsyncScope scope;
    Threads::Thread worker {
        Threads::ThreadOptions {.name = "EACP Shared Textures"}};
};

SharedTextureReceiver::SharedTextureReceiver(Device& device, OnReceived onReceived)
    : impl(device, std::move(onReceived))
{
}

SharedTextureReceiver::~SharedTextureReceiver() = default;

bool SharedTextureReceiver::isSupported()
{
    return true;
}

bool SharedTextureReceiver::isValid() const
{
    return !impl->address.empty();
}

const std::string& SharedTextureReceiver::address() const
{
    return impl->address;
}

void SharedTextureReceiver::acceptFrom(long processId)
{
    impl->acceptFrom(processId);
}

struct SharedTextureSender::Native
{
    explicit Native(const std::string& address)
    {
        auto name = mach_port_t {MACH_PORT_NULL};

        if (bootstrap_look_up(bootstrap_port, address.c_str(), &name)
            == KERN_SUCCESS)
            receiver.reset(name);
    }

    MachSendRight receiver;
};

SharedTextureSender::SharedTextureSender(const std::string& address)
    : impl(address)
{
}

bool SharedTextureSender::isConnected() const
{
    return impl->receiver.isValid();
}

bool SharedTextureSender::send(const SharedTexture& texture,
                               const SharedTextureTag& tag,
                               Time::MS timeout)
{
    if (!isConnected() || !texture.isValid())
        return false;

    const auto memory = MachSendRight {
        IOSurfaceCreateMachPort((IOSurfaceRef) texture.nativeMemory())};

    if (!memory.isValid())
        return false;

    auto message = SharedTextureMessage {};
    message.header.msgh_bits =
        MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0) | MACH_MSGH_BITS_COMPLEX;
    message.header.msgh_size = sizeof(message);
    message.header.msgh_remote_port = impl->receiver.get();
    message.header.msgh_id = sharedTextureMessageId;
    message.body.msgh_descriptor_count = 1;
    message.memory.name = memory.get();
    message.memory.disposition = MACH_MSG_TYPE_COPY_SEND;
    message.memory.type = MACH_MSG_PORT_DESCRIPTOR;
    message.payload = {.generation = tag.generation,
                       .index = tag.index,
                       .width = texture.width(),
                       .height = texture.height()};

    return sendMessage(message.header, timeout);
}
} // namespace eacp::GPU
