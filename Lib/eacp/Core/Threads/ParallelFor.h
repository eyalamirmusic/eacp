#pragma once

#include "../Utils/Common.h"

namespace eacp::Threads
{
// No two bodies running at once in one call share a participant; the calling
// thread is 0.
using ParallelBody = std::function<void(int index, int participant)>;

// Every participant parallelFor() passes for the same arguments is below this.
int parallelParticipantCount(int count, int maxParticipants = 0);

// Returns once body ran for every index in [0, count), rethrowing the first
// exception; a throw skips indices not yet started. Never runs the event loop.
// A maxParticipants of 0 is one per logical core.
void parallelFor(int count, const ParallelBody& body, int maxParticipants = 0);
} // namespace eacp::Threads
