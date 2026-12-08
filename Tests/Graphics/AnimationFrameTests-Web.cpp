#include "Common.h"

#include <eacp/Graphics/Helpers/AnimationFrame-Web.h>

#include <chrono>

// An animation frame's callback runs inside the browser's frame callback, a
// stack JSPI cannot suspend: a blocking call there is refused and the program
// carries on, rather than trapping with a SuspendError.

using namespace nano;
using namespace eacp;

namespace AnimationFrameTests
{
constexpr auto bound = Time::MS {5000};

auto tBlockingInAFrame = test("AnimationFrame/aBlockingCallInAFrameIsRefused") = []
{
    auto frame = Graphics::AnimationFrame {};
    auto returned = false;
    auto stopped = true;
    auto waited = 0.0;

    frame.request(
        [&]
        {
            auto start = std::chrono::steady_clock::now();
            stopped = Threads::runEventLoopFor(Time::MS {200});
            auto elapsed = std::chrono::steady_clock::now() - start;
            waited = std::chrono::duration<double, std::milli>(elapsed).count();
            returned = true;
        });

    check(Threads::runEventLoopUntil([&] { return returned; }, bound));
    check(!stopped);
    check(waited < 150.0);
};
} // namespace AnimationFrameTests
