#include "RemoteView.h"

#include "../Host/ComponentHost.h"
#include "RemoteInputQueue.h"
#include "RemoteMessageWriter.h"
#include "RemoteViewMessages.h"

#include <eacp/Core/Threads/AsyncScope.h>
#include <eacp/Core/Threads/Timer.h>
#include <eacp/GPU/Codegen/ShaderProgram.h>
#include <eacp/GPU/Device/Device.h>
#include <eacp/GPU/Sharing/SharedTextureLink.h>
#include <eacp/Network/IPC/Messenger.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <random>
#include <utility>

namespace eacp::UI
{
namespace
{
namespace Protocol = RemoteViewProtocol;
using GPU::SharedTextureTag;

constexpr auto exitPoll = Time::MS {100};

constexpr auto mostUnansweredResizes = 16;

std::string unguessableChannelName()
{
    auto device = std::random_device {};
    auto name = std::string {"rv-"};

    for (auto word = 0; word < 3; ++word)
        name += Strings::format("{:08x}", (std::uint32_t) device());

    return name;
}

struct RemoteFrameVertex
{
    float corner[2];
};

constexpr RemoteFrameVertex remoteFrameQuad[] = {
    {{0.f, 0.f}},
    {{1.f, 0.f}},
    {{1.f, 1.f}},
    {{0.f, 0.f}},
    {{1.f, 1.f}},
    {{0.f, 1.f}},
};
} // namespace
} // namespace eacp::UI

EACP_SHADER_VALUE(eacp::UI::RemoteFrameVertex, Float2)

namespace eacp::UI
{
namespace
{
// The source's top-left corner at the target's, `extent` target sizes large.
struct RemoteFrameProgram final : GPU::ShaderProgram
{
    RemoteFrameProgram()
    {
        source.sampling = {GPU::TextureFilter::Linear,
                           GPU::TextureAddressMode::Clamp};
        compile();
    }

    void define() override
    {
        auto corner = vertexInput(&RemoteFrameVertex::corner);
        auto placed = corner * extent;

        setPosition(
            float4(placed.x() * 2.f - 1.f, 1.f - placed.y() * 2.f, 0.f, 1.f));
        setFragment(sample(source, varying(corner)));
    }

    GPU::Uniform<GPU::Texture2D> source;
    GPU::Uniform<GPU::Float2> extent;

    EACP_SHADER(source, extent)
};

struct ReceivedBuffer
{
    SharedTextureTag tag;
    GPU::SharedTexture texture;
};
} // namespace

struct RemoteView::Link
{
    Link(RemoteView& viewToUse, Processes::ProcessOptions options)
        : view(viewToUse)
    {
        if (!isSupported() || !start(std::move(options)))
            changeState(State::Ended);
    }

    ~Link()
    {
        // First, so that neither the channels nor the writer wait for it.
        process.reset();
        writer.reset();
    }

    bool start(Processes::ProcessOptions options)
    {
        receiver.emplace(
            GPU::Device::shared(),
            [this](GPU::SharedTexture texture, const SharedTextureTag& tag)
            { textureReceived(std::move(texture), tag); });

        if (!receiver->isValid())
            return false;

        const auto channelName = unguessableChannelName();

        try
        {
            server.emplace(channelName);
        }
        catch (const IPC::Error& error)
        {
            LOG("RemoteView: ", error.what());
            return false;
        }

        server->onClient = [this](IPC::Messenger& client) { connected(client); };

        options.environment.add(
            {std::string {Protocol::channelVariable}, channelName});
        options.environment.add(
            {std::string {Protocol::texturesVariable}, receiver->address()});

        process.emplace(std::move(options));

        if (!process->isRunning())
            return false;

        receiver->acceptFrom(process->id());
        exitWatch =
            makeOwned<Threads::Timer>([this] { checkStillRunning(); }, exitPoll);
        return true;
    }

    void checkStillRunning()
    {
        if (state == State::Starting && !process->isRunning())
            changeState(State::Ended);
    }

    void connected(IPC::Messenger& client)
    {
        if (session != nullptr || state != State::Starting)
            return;

        session = &client;
        writer.emplace(client);
        client.onMessage = [this](const std::string& text) { received(text); };
        client.onDisconnected = [this] { ended(); };
    }

    void received(const std::string& text)
    {
        const auto envelope = Protocol::open(text);

        if (state == State::Starting)
            Protocol::handleIf<Protocol::Hello>(
                envelope, [this](const auto& hello) { greeted(hello); });
        else if (isConnected())
            receivedWhileConnected(envelope);
    }

    void receivedWhileConnected(const Protocol::Envelope& envelope)
    {
        Protocol::handleIf<Protocol::FrameReady>(
            envelope,
            [this](const auto& ready)
            { frameReady({ready.generation, ready.index}); });
        Protocol::handleIf<Protocol::InputDone>(
            envelope, [this](const auto& done) { inputDone(done); });
        Protocol::handleIf<Protocol::Cursor>(
            envelope, [this](const auto& cursor) { cursorChanged(cursor); });
        Protocol::handleIf<Protocol::WantsFocus>(envelope,
                                                 [this](const auto& request)
                                                 {
                                                     if (request.wanted)
                                                         view.grabKeyboardFocus();
                                                 });
    }

    void greeted(const Protocol::Hello& hello)
    {
        if (hello.version != Protocol::version)
        {
            LOG("RemoteView: the process speaks protocol version ", hello.version);
            ended();
            return;
        }

        changeState(State::Running);
        sendWantedSize();
        syncFocus();
    }

    void ended()
    {
        session = nullptr;
        writer.reset();
        view.setMouseCursor(eacp::Graphics::MouseCursor::Default);
        changeState(State::Ended);
    }

    void changeState(State newState)
    {
        if (state == newState)
            return;

        state = newState;

        async.call(
            [this, newState]
            {
                exitWatch.reset();

                const auto notify = view.onStateChanged;
                notify(newState);
            });
    }

    bool isConnected() const
    {
        return state == State::Running || state == State::Unresponsive;
    }

    template <typename Message>
    void send(const Message& message)
    {
        write(Protocol::encode(message));
    }

    void write(std::string text)
    {
        if (writer.has_value())
            writer->write(std::move(text));
    }

    void wantSize(const Rect& area, float scale)
    {
        wanted.width = area.w;
        wanted.height = area.h;
        wanted.scale = scale;

        sendWantedSize();
    }

    void sendWantedSize()
    {
        const auto isAskedFor = !requests.empty()
                                && requests.back().width == wanted.width
                                && requests.back().height == wanted.height
                                && requests.back().scale == wanted.scale;

        if (!isConnected() || isAskedFor || requests.size() > mostUnansweredResizes)
            return;

        auto next = wanted;
        next.generation = ++lastGeneration;

        if (!Protocol::isDrawable(next))
            return;

        requests.add(next);
        send(next);
    }

    const Protocol::Resize* requestFor(std::uint64_t generation) const
    {
        const auto found =
            std::ranges::find(requests, generation, &Protocol::Resize::generation);

        return found != requests.end() ? &*found : nullptr;
    }

    bool isPlausible(const SharedTextureTag& tag) const
    {
        return tag.index >= 0 && tag.index < Protocol::buffersPerGeneration
               && requestFor(tag.generation) != nullptr;
    }

    const GPU::SharedTexture* textureFor(const SharedTextureTag& tag) const
    {
        const auto found = std::ranges::find(textures, tag, &ReceivedBuffer::tag);

        return found != textures.end() ? &found->texture : nullptr;
    }

    void textureReceived(GPU::SharedTexture texture, const SharedTextureTag& tag)
    {
        if (!isPlausible(tag) || textureFor(tag) != nullptr || !texture.isValid())
            return;

        const auto size = Protocol::PixelSize {texture.width(), texture.height()};

        if (size != Protocol::pixelSizeOf(*requestFor(tag.generation)))
            return;

        textures.add(ReceivedBuffer {tag, std::move(texture)});

        if (std::ranges::find(finished, tag) != finished.end())
            view.repaint();
    }

    void frameReady(const SharedTextureTag& tag)
    {
        const auto isHeldAlready =
            tag == shown || std::ranges::find(finished, tag) != finished.end();

        if (!isPlausible(tag) || isHeldAlready)
            return;

        finished.add(tag);
        view.repaint();

        if (!view.isOnScreen())
            tellVisible(false);
    }

    void tellVisible(bool isVisibleNow)
    {
        if (toldVisible == isVisibleNow || !isConnected())
            return;

        toldVisible = isVisibleNow;
        send(Protocol::Visibility {isVisibleNow});
    }

    void visibilityChanged()
    {
        tellVisible(view.isOnScreen());

        if (!view.wasHiddenLastFrame())
            return;

        if (toldHovered || toldPressed)
            cancelPointer();

        syncFocus();
    }

    bool addInput(RemoteInput input)
    {
        if (state != State::Running)
            return false;

        if (inputs.add(std::move(input)))
            return true;

        changeState(State::Unresponsive);
        return false;
    }

    bool addPointer(Protocol::PointerKind kind, const MouseEvent& event)
    {
        using Kind = Protocol::PointerKind;

        const auto pointer = Protocol::toPointer(kind, event);

        if (!Protocol::isPlausible(pointer) || !addInput(pointer))
            return false;

        if (kind == Kind::Down)
            toldPressed = true;
        else if (kind == Kind::Up || kind == Kind::Cancelled)
            toldPressed = false;

        if (kind == Kind::Exited || kind == Kind::Cancelled)
            toldHovered = false;
        else if (kind != Kind::Dragged)
            toldHovered = true;

        return true;
    }

    void cancelPointer() { addPointer(Protocol::PointerKind::Cancelled, {}); }

    bool addKey(const KeyEvent& event, bool isDown)
    {
        const auto key = Protocol::toKey(event, isDown);

        return Protocol::isPlausible(key) && addInput(key);
    }

    void syncFocus()
    {
        const auto isFocused = view.hasKeyboardFocus();

        if (isFocused != toldFocused
            && addInput(Protocol::Focus {.focused = isFocused}))
            toldFocused = isFocused;
    }

    void inputDone(const Protocol::InputDone& done)
    {
        const auto input = inputs.answered(done.sequence);

        if (!input.has_value())
            return;

        if (const auto* key = std::get_if<Protocol::Key>(&*input);
            key != nullptr && !done.kept)
            passKeyOn(Protocol::toKeyEvent(*key));

        if (state == State::Unresponsive && inputs.isSettled())
            caughtUp();
    }

    // The input turned away meanwhile may have held a release or a focus change.
    void caughtUp()
    {
        changeState(State::Running);
        cancelPointer();
        syncFocus();
    }

    void passKeyOn(const KeyEvent& event)
    {
        async.call(
            [this, event]
            {
                if (auto* host = view.getHost())
                    host->passKeyOnFrom(view, event);
            });
    }

    void cursorChanged(const Protocol::Cursor& newCursor)
    {
        if (Protocol::isPlausible(newCursor))
            view.setMouseCursor(newCursor.shape);
    }

    void release(const SharedTextureTag& tag)
    {
        send(Protocol::Release {tag.generation, tag.index});
    }

    // Every frame that sampled it was submitted before the one being drawn.
    void releaseOnceSampled(const SharedTextureTag& tag)
    {
        async.call(
            [this, tag]
            {
                auto fence =
                    std::make_shared<GPU::CommandBuffer>(GPU::Device::shared());

                fence->commitAsync().then(
                    async.wrap([this, tag, fence] { release(tag); }));
            });
    }

    void adoptNewestFrame()
    {
        auto newest = -1;

        for (auto index = 0; index < finished.size(); ++index)
            if (textureFor(finished[index]) != nullptr)
                newest = index;

        if (newest < 0)
            return;

        if (shown.has_value())
            releaseOnceSampled(*shown);

        for (auto index = 0; index < newest; ++index)
            release(finished[index]);

        shown = finished[newest];

        auto unread = Vector<SharedTextureTag> {};

        for (auto index = newest + 1; index < finished.size(); ++index)
            unread.add(finished[index]);

        finished = std::move(unread);
        forgetOlderGenerations(shown->generation);
    }

    void forgetOlderGenerations(std::uint64_t oldest)
    {
        requests.eraseIf([oldest](const Protocol::Resize& request)
                         { return request.generation < oldest; });
        textures.eraseIf([oldest](const ReceivedBuffer& buffer)
                         { return buffer.tag.generation < oldest; });
        finished.eraseIf([oldest](const SharedTextureTag& tag)
                         { return tag.generation < oldest; });
    }

    void draw(GPU::Frame& frame)
    {
        tellVisible(true);
        adoptNewestFrame();
        wantSize(view.getLocalBounds(), frame.backingScale());

        auto pass = frame.beginPass({Color::transparent()});

        if (!shown.has_value())
            return;

        const auto& texture = *textureFor(*shown);
        const auto rescale =
            frame.backingScale() / requestFor(shown->generation)->scale;
        const auto target = frame.pixelSize();

        program->source = texture.texture();
        program->extent = Array {(float) texture.width() * rescale / target.x,
                                 (float) texture.height() * rescale / target.y};
        pass.draw(*program);
    }

    RemoteView& view;
    State state = State::Starting;

    std::optional<GPU::SharedTextureReceiver> receiver;
    std::optional<IPC::MessageServer> server;
    IPC::Messenger* session = nullptr;
    std::optional<RemoteMessageWriter> writer;
    std::optional<Processes::Process> process;
    OwningPointer<Threads::Timer> exitWatch;

    Protocol::Resize wanted;
    std::uint64_t lastGeneration = 0;

    // The shown generation's and every later one's, oldest first.
    Vector<Protocol::Resize> requests;
    Vector<ReceivedBuffer> textures;

    // Announced and not drawn yet, oldest first.
    Vector<SharedTextureTag> finished;
    std::optional<SharedTextureTag> shown;
    bool toldVisible = true;

    RemoteInputQueue inputs {[this](std::string text) { write(std::move(text)); }};
    bool toldFocused = false;
    bool toldHovered = false;
    bool toldPressed = false;

    std::optional<RemoteFrameProgram> program;

    Threads::AsyncScope async;
};

RemoteView::RemoteView(Processes::ProcessOptions options)
    : link(*this, std::move(options))
{
    setTransparent(true);
    setInterceptsMouseClicks(true);
    setWantsKeyboardFocus(true);
}

RemoteView::~RemoteView() = default;

bool RemoteView::isSupported()
{
    return GPU::SharedTextureReceiver::isSupported()
           && GPU::Device::shared().isValid();
}

RemoteView::State RemoteView::getState() const
{
    return link->state;
}

long RemoteView::getProcessId() const
{
    return link->process.has_value() ? link->process->id() : 0;
}

void RemoteView::killProcess()
{
    if (link->process.has_value())
        link->process->kill();
}

bool RemoteView::hasFrame() const
{
    return link->shown.has_value();
}

void RemoteView::mouseEnter(const MouseEvent& event)
{
    link->addPointer(Protocol::PointerKind::Moved, event);
}

void RemoteView::mouseExit(const MouseEvent& event)
{
    link->addPointer(Protocol::PointerKind::Exited, event);
}

void RemoteView::mouseDown(const MouseEvent& event)
{
    link->addPointer(Protocol::PointerKind::Down, event);
}

void RemoteView::mouseDrag(const MouseEvent& event)
{
    link->addPointer(Protocol::PointerKind::Dragged, event);
}

void RemoteView::mouseUp(const MouseEvent& event)
{
    link->addPointer(Protocol::PointerKind::Up, event);
}

void RemoteView::mouseMove(const MouseEvent& event)
{
    link->addPointer(Protocol::PointerKind::Moved, event);
}

void RemoteView::mouseCancel(const MouseEvent& event)
{
    link->addPointer(Protocol::PointerKind::Cancelled, event);
}

bool RemoteView::mouseWheelMove(const MouseEvent& event)
{
    return link->addPointer(Protocol::PointerKind::Wheel, event);
}

bool RemoteView::mouseMagnify(const MouseEvent& event)
{
    return link->addPointer(Protocol::PointerKind::Magnify, event);
}

bool RemoteView::keyDown(const KeyEvent& event)
{
    return link->addKey(event, true);
}

bool RemoteView::keyUp(const KeyEvent& event)
{
    return link->addKey(event, false);
}

void RemoteView::focusGained()
{
    link->syncFocus();
}

void RemoteView::focusLost()
{
    link->syncFocus();
}

void RemoteView::focusEnteredByTab(bool forwards)
{
    link->addInput(Protocol::TabInto {.forwards = forwards});
}

void RemoteView::visibilityChanged()
{
    link->visibilityChanged();
}

void RemoteView::targetChanged(GPU::Frame&)
{
    link->program.emplace();
    link->program->setVertices(remoteFrameQuad, std::size(remoteFrameQuad));
    link->program->prepare(sampleCount());
}

void RemoteView::render(GPU::Frame& frame)
{
    link->draw(frame);
}
} // namespace eacp::UI
