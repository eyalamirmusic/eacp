#include "RemoteViewClient.h"

#include "RemoteViewMessages.h"

#include <eacp/Core/App/AppShell.h>
#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/Core/Utils/Environment.h>
#include <eacp/GPU/Device/Device.h>
#include <eacp/GPU/Frame/Frame.h>
#include <eacp/GPU/Sharing/SharedTextureLink.h>
#include <eacp/Network/IPC/Messenger.h>

#include <algorithm>
#include <optional>

namespace eacp::UI
{
namespace
{
namespace Protocol = RemoteViewProtocol;

std::string takeEnv(std::string_view name)
{
    auto value = getEnvValue(name);
    unsetEnv(name);
    return value;
}

struct OwnedBuffer
{
    GPU::SharedTexture texture;
    bool free = true;
};
} // namespace

struct RemoteViewClient::Link
{
    Link(RemoteViewClient& clientToUse, Component& root)
        : client(clientToUse)
        , textures(takeEnv(Protocol::texturesVariable))
    {
        host.setFrameDriver([this] { frameNeeded(); });
        host.setTabWraps(false);
        host.onMouseCursorChanged = [this]
        { send(Protocol::Cursor {host.getMouseCursor().getShape()}); };
        host.setBounds({});
        host.setRootComponent(root);

        const auto channelName = takeEnv(Protocol::channelVariable);

        if (channelName.empty() || !textures.isConnected())
        {
            async.call([this] { client.onDisconnected(); });
            return;
        }

        messenger.emplace(channelName);
        messenger->onConnected = [this]
        {
            send(Protocol::Hello {Protocol::version});

            if (wantsFocus)
                send(Protocol::WantsFocus {true});
        };
        messenger->onMessage = [this](const std::string& text) { received(text); };
        messenger->onDisconnected = [this]
        {
            host.cancelMouse();
            setFocused(false);
            client.onDisconnected();
        };
    }

    template <typename Message>
    void send(const Message& message)
    {
        if (messenger.has_value())
            messenger->send(Protocol::encode(message));
    }

    void received(const std::string& text)
    {
        const auto envelope = Protocol::open(text);

        Protocol::handleIf<Protocol::Resize>(
            envelope, [this](const auto& newSize) { resized(newSize); });
        Protocol::handleIf<Protocol::Release>(
            envelope, [this](const auto& released) { bufferReleased(released); });
        Protocol::handleIf<Protocol::Visibility>(
            envelope,
            [this](const auto& visibility) { setVisible(visibility.visible); });

        Protocol::handleIf<Protocol::Pointer>(
            envelope,
            [this](const auto& pointer)
            {
                if (Protocol::isPlausible(pointer))
                    handOver(pointer);

                send(Protocol::InputDone {pointer.sequence});
            });
        Protocol::handleIf<Protocol::Key>(
            envelope,
            [this](const auto& key)
            {
                const auto kept = Protocol::isPlausible(key)
                                  && host.dispatchKeyEvent(toKeyEvent(key));

                send(Protocol::InputDone {key.sequence, kept});
            });
        Protocol::handleIf<Protocol::Focus>(
            envelope,
            [this](const auto& focus)
            {
                setFocused(focus.focused);
                send(Protocol::InputDone {focus.sequence});
            });
        Protocol::handleIf<Protocol::TabInto>(
            envelope,
            [this](const auto& tab)
            {
                if (focused)
                    host.focusByTab(tab.forwards);

                send(Protocol::InputDone {tab.sequence});
            });
    }

    void handOver(const Protocol::Pointer& pointer)
    {
        using Kind = Protocol::PointerKind;

        auto event = Protocol::toMouseEvent(pointer);

        if (pointer.kind == Kind::Down)
            downPosition = event.pos;

        event.downPos = downPosition;

        switch (pointer.kind)
        {
            case Kind::Moved:
                host.mouseMoved(event);
                break;
            case Kind::Exited:
                host.mouseExited(event);
                break;
            case Kind::Down:
                host.mouseDown(event);
                break;
            case Kind::Dragged:
                host.mouseDragged(event);
                break;
            case Kind::Up:
                host.mouseUp(event);
                break;
            case Kind::Wheel:
                host.mouseWheel(event);
                break;
            case Kind::Magnify:
                host.mouseMagnify(event);
                break;
            case Kind::Cancelled:
                host.cancelMouse();
                break;
        }
    }

    void setFocused(bool shouldBeFocused)
    {
        if (focused == shouldBeFocused)
            return;

        focused = shouldBeFocused;

        if (!focused)
        {
            putFocusAside();
            return;
        }

        auto* resumed = focusedBefore.get();

        if (resumed != nullptr && resumed->getHost() == &host)
            host.setFocusedComponent(resumed);
    }

    void putFocusAside()
    {
        focusedBefore = host.getFocusedComponent();
        host.setFocusedComponent(nullptr);
    }

    void askForFocusSoon()
    {
        async.call(
            [this]
            {
                if (focused || host.getFocusedComponent() == nullptr)
                    return;

                putFocusAside();
                wantsFocus = true;
                send(Protocol::WantsFocus {true});
            });
    }

    void resized(const Protocol::Resize& newSize)
    {
        if (!Protocol::isDrawable(newSize) || newSize.generation <= size.generation)
            return;

        size = newSize;
        frameNeeded();
    }

    void bufferReleased(const Protocol::Release& released)
    {
        const auto isOurs = released.generation == buffersGeneration
                            && released.index >= 0
                            && released.index < buffers.size();

        if (!isOurs)
            return;

        buffers[released.index].free = true;
        renderSoon();
    }

    void setVisible(bool shouldBeVisible)
    {
        visible = shouldBeVisible;
        host.setAnimationClockEnabled(visible);
        renderSoon();
    }

    void frameNeeded()
    {
        dirty = true;
        renderSoon();

        if (!focused && host.getFocusedComponent() != nullptr)
            askForFocusSoon();
    }

    void renderSoon()
    {
        if (!dirty || renderScheduled)
            return;

        renderScheduled = true;
        async.call(
            [this]
            {
                renderScheduled = false;
                render();
            });
    }

    void render()
    {
        if (!dirty || !visible || size.generation == 0)
            return;

        if (buffersGeneration != size.generation)
            applySize();

        const auto index = findFreeBuffer();

        if (index < 0)
            return;

        dirty = false;
        buffers[index].free = false;

        const auto tag = GPU::SharedTextureTag {buffersGeneration, index};

        auto target =
            GPU::OffscreenTarget {buffers[index].texture.texture().nativeTexture()};
        target.waitsForCompletion = false;
        target.onCompleted =
            async.wrap([this, tag](bool succeeded) { completed(tag, succeeded); });

        host.renderOffscreen(target, size.scale);
    }

    void applySize()
    {
        buffers.clear();
        buffersGeneration = size.generation;

        host.setBounds({0.f, 0.f, size.width, size.height});
        host.resized();
    }

    int findFreeBuffer()
    {
        for (auto index = 0; index < buffers.size(); ++index)
            if (buffers[index].free)
                return index;

        return buffers.size() < Protocol::buffersPerGeneration ? addBuffer() : -1;
    }

    int addBuffer()
    {
        const auto pixels = Protocol::pixelSizeOf(size);
        const auto index = (int) buffers.size();
        auto texture =
            GPU::SharedTexture {GPU::Device::shared(), pixels.width, pixels.height};

        if (!texture.isValid()
            || !textures.send(texture, {buffersGeneration, index}))
            return -1;

        buffers.add(OwnedBuffer {std::move(texture)});
        return index;
    }

    void completed(const GPU::SharedTextureTag& tag, bool succeeded)
    {
        if (succeeded)
            send(Protocol::FrameReady {tag.generation, tag.index});
        else
            bufferReleased({tag.generation, tag.index});
    }

    RemoteViewClient& client;
    ComponentHost host;

    GPU::SharedTextureSender textures;
    std::optional<IPC::Messenger> messenger;

    // The newest asked for; the buffers may still be of an older generation.
    Protocol::Resize size;
    Vector<OwnedBuffer> buffers;
    std::uint64_t buffersGeneration = 0;

    bool visible = true;
    bool dirty = true;
    bool renderScheduled = false;

    bool focused = false;
    bool wantsFocus = false;
    SafePointer<Component> focusedBefore;
    Point downPosition;

    Threads::AsyncScope async;
};

RemoteViewClient::RemoteViewClient(Component& root)
    : link(*this, root)
{
    Apps::setDockIconVisible(false);
}

RemoteViewClient::~RemoteViewClient() = default;

bool RemoteViewClient::isRequested()
{
    return getEnv(Protocol::channelVariable).has_value();
}

ComponentHost& RemoteViewClient::getHost()
{
    return link->host;
}
} // namespace eacp::UI
