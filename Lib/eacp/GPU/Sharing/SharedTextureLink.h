#pragma once

#include "SharedTexture.h"

#include <eacp/Core/Utils/Time.h>

#include <cstdint>
#include <functional>
#include <string>

namespace eacp::GPU
{
// The sender's own numbering, delivered unchanged beside the texture.
struct SharedTextureTag
{
    std::uint64_t generation = 0;
    int index = 0;

    bool operator==(const SharedTextureTag&) const = default;
};

// The process that shows the textures. Main thread only.
class SharedTextureReceiver
{
public:
    // Runs on the main thread, once per texture; may destroy the receiver.
    using OnReceived =
        std::function<void(SharedTexture texture, const SharedTextureTag& tag)>;

    // `device` must outlive the receiver.
    SharedTextureReceiver(Device& device, OnReceived onReceived);

    // Returns promptly whether or not a sender ever connected. Textures already
    // delivered stay readable.
    ~SharedTextureReceiver();

    SharedTextureReceiver(const SharedTextureReceiver&) = delete;
    SharedTextureReceiver& operator=(const SharedTextureReceiver&) = delete;

    static bool isSupported();

    bool isValid() const;

    // Unique and unguessable: hand it to the child process alone, by argument
    // or environment. Empty when invalid.
    const std::string& address() const;

    // Starts delivering what this process id sends, what it sent before the
    // call included, and drops everything else. Only the first call counts.
    void acceptFrom(long processId);

private:
    struct Native;
    Pimpl<Native> impl;
};

// The process that renders the textures.
class SharedTextureSender
{
public:
    // Not connected when no receiver has this address.
    explicit SharedTextureSender(const std::string& address);

    bool isConnected() const;

    // Blocks while the receiver's queue is full, up to `timeout`. True once the
    // texture is queued; false when the receiver is gone. A dropped texture is
    // not reported.
    bool send(const SharedTexture& texture,
              const SharedTextureTag& tag = {},
              Time::MS timeout = Time::MS {5000});

private:
    struct Native;
    Pimpl<Native> impl;
};
} // namespace eacp::GPU
