#pragma once

#include <functional>
#include <string>

namespace eacp::Gallery
{
// The body of a demo that can also render headlessly: `--check` runs `check`,
// which prints what it measured and returns the exit code, and otherwise `run`
// opens the window. `name` and `description` are the --help text's.
int runOrCheck(int argc,
               char** argv,
               std::string name,
               std::string description,
               const std::function<int()>& check,
               const std::function<int()>& run);
} // namespace eacp::Gallery
