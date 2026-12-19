#include "DisplayLink.h"

#include "AnimationFrame-Web.h"

#include <eacp/Core/Threads/EventLoop.h>

#include <memory>
#include <utility>

namespace eacp::Threads
{
namespace
{
struct WebDisplayLinkTick
{
    explicit WebDisplayLinkTick(const Callback& cbToUse)
        : cb(cbToUse)
    {
    }

    Callback cb;
    bool alive = true;
    bool pending = false;
};
} // namespace

struct DisplayLink::Native
{
    explicit Native(const Callback& cb)
        : state(std::make_shared<WebDisplayLinkTick>(cb))
    {
        requestNext();
    }

    ~Native() { state->alive = false; }

    void requestNext()
    {
        frame.request(
            [this]
            {
                postTick();
                requestNext();
            });
    }

    void postTick() const
    {
        if (std::exchange(state->pending, true))
            return;

        callAsync(
            [tick = state]
            {
                tick->pending = false;

                if (tick->alive)
                    tick->cb();
            });
    }

    std::shared_ptr<WebDisplayLinkTick> state;
    Graphics::AnimationFrame frame;
};

DisplayLink::DisplayLink(const FrameCallback& cb)
    : rateLimit(std::make_shared<RateLimit>())
    , callback(rateLimited(rateLimit, timedTick(cb)))
    , impl(callback)
{
}

} // namespace eacp::Threads
