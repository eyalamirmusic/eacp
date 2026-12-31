#include "Common.h"

#include <eacp/Core/Threads/EventLoop.h>

#include <mach/mach.h>
#include <servers/bootstrap.h>
#include <unistd.h>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace SharedTextureMessageTests
{
namespace
{
template <std::size_t payloadBytes>
bool sendStrayMessage(mach_port_t port)
{
    struct
    {
        mach_msg_header_t header;
        unsigned char payload[payloadBytes];
    } message = {};

    message.header.msgh_bits = MACH_MSGH_BITS(MACH_MSG_TYPE_COPY_SEND, 0);
    message.header.msgh_size = sizeof(message);
    message.header.msgh_remote_port = port;

    return mach_msg(&message.header,
                    MACH_SEND_MSG | MACH_SEND_TIMEOUT,
                    sizeof(message),
                    0,
                    MACH_PORT_NULL,
                    1000,
                    MACH_PORT_NULL)
           == MACH_MSG_SUCCESS;
}
} // namespace

auto tSurvivesStrayMessages =
    test("SharedTexture/dropsMalformedMessagesAndGoesOn") = []
{
    if (!hasDevice())
        return;

    auto tags = Vector<SharedTextureTag> {};
    auto receiver = SharedTextureReceiver {
        Device::shared(),
        [&](SharedTexture, const SharedTextureTag& tag) { tags.add(tag); }};
    receiver.acceptFrom((long) getpid());

    auto port = mach_port_t {MACH_PORT_NULL};
    check(bootstrap_look_up(bootstrap_port, receiver.address().c_str(), &port)
          == KERN_SUCCESS);

    check(sendStrayMessage<4>(port));
    check(sendStrayMessage<40>(port));
    check(sendStrayMessage<8192>(port));
    mach_port_deallocate(mach_task_self(), port);

    const auto texture = SharedTexture {Device::shared(), 4, 4};
    auto sender = SharedTextureSender {receiver.address()};
    check(sender.send(texture, {.generation = 7, .index = -1}));
    check(sender.send(texture, {.generation = 7, .index = 3}));

    check(
        Threads::runEventLoopUntil([&] { return !tags.empty(); }, Time::MS {5000}));
    check(tags.size() == 1 && tags[0] == SharedTextureTag {7, 3});
};
} // namespace SharedTextureMessageTests
