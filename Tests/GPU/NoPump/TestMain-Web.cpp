#include "Prelude-Web.h"

#include <eacp/Core/Core.h>

#include <NanoTest/NanoTest.h>

#include <memory>
#include <vector>

namespace
{
int argCount = 0;
char** argValues = nullptr;

constexpr auto preludeDeadline = eacp::Time::MS {5000};

std::vector<NoPump::Prelude>& preludes()
{
    static auto list = std::vector<NoPump::Prelude> {};
    return list;
}

// What the preludes report into: how many are still out, and whether the
// suite has been started, so a late `done` or the deadline starts it once.
struct Progress
{
    int outstanding = 0;
    bool started = false;
    std::function<void()> then = [] {};
};

void startOnce(const std::shared_ptr<Progress>& progress)
{
    if (progress->started)
        return;

    progress->started = true;
    eacp::Threads::callAsync([progress] { progress->then(); });
}

struct Suite
{
    Suite()
    {
        NoPump::runPreludes([]
                            { eacp::Apps::quit(nano::run(argCount, argValues)); });
    }
};
} // namespace

namespace NoPump
{
int prelude(Prelude body)
{
    preludes().push_back(std::move(body));
    return static_cast<int>(preludes().size());
}

void runPreludes(std::function<void()> then)
{
    auto progress = std::make_shared<Progress>();
    progress->then = std::move(then);
    progress->outstanding = static_cast<int>(preludes().size());

    if (progress->outstanding == 0)
    {
        startOnce(progress);
        return;
    }

    eacp::Threads::callAfter(preludeDeadline, [progress] { startOnce(progress); });

    for (auto& body: preludes())
    {
        auto called = std::make_shared<bool>(false);

        body(
            [progress, called]
            {
                if (*called)
                    return;

                *called = true;

                if (--progress->outstanding == 0)
                    startOnce(progress);
            });
    }
}
} // namespace NoPump

// Not GPUTests' main: that one hands nano the whole run in one callback,
// which is all a pumped suite needs, while this one lets the page's loop turn
// until the preludes have their answers.
int main(int argc, char* argv[])
{
    argCount = argc;
    argValues = argv;
    return eacp::Apps::run<Suite>();
}
