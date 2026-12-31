#include "SharedTexture.h"

namespace eacp::GPU
{
struct SharedTexture::Native
{
    explicit Native(Device& device)
        : texture(device, nullptr)
    {
    }

    Texture texture;
};

SharedTexture::SharedTexture(Device& device, int, int)
    : impl(device)
{
}

SharedTexture::SharedTexture(Device& device, void*)
    : impl(device)
{
}

bool SharedTexture::isSupported()
{
    return false;
}

bool SharedTexture::isValid() const
{
    return false;
}

int SharedTexture::width() const
{
    return 0;
}

int SharedTexture::height() const
{
    return 0;
}

const Texture& SharedTexture::texture() const
{
    return impl->texture;
}

void* SharedTexture::nativeMemory() const
{
    return nullptr;
}
} // namespace eacp::GPU
