#include "HeadlessCheck.h"

#include <eacp/Core/App/Args.h>

namespace eacp::Gallery
{
int runOrCheck(int argc,
               char** argv,
               std::string name,
               std::string description,
               const std::function<int()>& check,
               const std::function<int()>& run)
{
    auto checkOnly = false;
    auto cli = Args::Parser {std::move(name), std::move(description)};
    cli.flag("--check", checkOnly, "render headlessly and print the checks, no window");

    if (auto code = cli.exitCodeFor(cli.parse(argc, argv)))
        return *code;

    return checkOnly ? check() : run();
}
} // namespace eacp::Gallery
