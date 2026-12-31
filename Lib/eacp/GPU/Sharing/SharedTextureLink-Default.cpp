#include "SharedTextureLink.h"

namespace eacp::GPU
{
struct SharedTextureReceiver::Native
{
    std::string address;
};

SharedTextureReceiver::SharedTextureReceiver(Device&, OnReceived) {}

SharedTextureReceiver::~SharedTextureReceiver() = default;

bool SharedTextureReceiver::isSupported()
{
    return false;
}

bool SharedTextureReceiver::isValid() const
{
    return false;
}

const std::string& SharedTextureReceiver::address() const
{
    return impl->address;
}

void SharedTextureReceiver::acceptFrom(long) {}

struct SharedTextureSender::Native
{
};

SharedTextureSender::SharedTextureSender(const std::string&) {}

bool SharedTextureSender::isConnected() const
{
    return false;
}

bool SharedTextureSender::send(const SharedTexture&,
                               const SharedTextureTag&,
                               Time::MS)
{
    return false;
}
} // namespace eacp::GPU
