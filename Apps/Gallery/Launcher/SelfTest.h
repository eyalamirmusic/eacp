#pragma once

#include "../Demo.h"

namespace eacp::Gallery
{
// `--self-test`'s body, reading its options from the stored command line.
int runSelfTest(Span<const Demo> demos);

// The child it launches: `echo` prints to both streams and exits with 3, `wait`
// prints once and sleeps until it is stopped.
int runSelfTestChild(int argc, char** argv);
} // namespace eacp::Gallery
