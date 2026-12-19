#pragma once

#include "EventLoop.h"

namespace eacp::Threads
{
// A descriptor the message loop polls alongside its own waker. The fd is not
// owned: remove it before closing it. Registering one twice replaces its entry.
void addLoopSource(int fd, short events, Callback callback);

// The same, with `prepare` run immediately before every poll(2).
void addLoopSource(int fd, short events, Callback callback, Callback prepare);

void removeLoopSource(int fd);

// Calls `onReadable` on the loop thread, level-triggered, while `fd` is
// readable or hung up. Construct and destroy on the loop thread, before closing
// the fd, which is not owned; destroying one inside a callback is safe.
class FdWatcher
{
public:
    FdWatcher(int fdToWatch, Callback onReadable);
    ~FdWatcher();

    FdWatcher(const FdWatcher&) = delete;
    FdWatcher& operator=(const FdWatcher&) = delete;

    int getFd() const { return fd; }

private:
    int fd = -1;
    uint64_t id = 0;
};

// For a foreign host loop: readable whenever pumpEventLoop() has something to
// do. Stable for the copy's life.
int getEventLoopFd();

// Never blocks; safe to call when nothing is ready. A no-op when re-entered.
void pumpEventLoop();
} // namespace eacp::Threads
