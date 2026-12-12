#pragma once

#include <functional>

// Without the nested pump a case cannot wait for the GPU: a readback, a
// pipeline's validation and an error scope all answer on a later turn of the
// page's loop. A prelude is the half of a case that starts such work. Every
// prelude runs before the suite does, each calling its `done` once what it
// started has answered, and the cases run on the turn after the last of them,
// reading what the preludes left behind.
namespace NoPump
{
using Done = std::function<void()>;
using Prelude = std::function<void(Done)>;

// For a namespace-scope registration: `auto pMine = NoPump::prelude(...);`.
int prelude(Prelude body);

// Runs every prelude, then `then` on a later turn. A prelude that never calls
// its `done` holds the suite for at most a few seconds.
void runPreludes(std::function<void()> then);
} // namespace NoPump
