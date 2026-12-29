#include "ComputeCommon.h"

#include <eacp/TestSupport/GPUValidation.h>
#include <NanoTest/NanoTest.h>

#include <cstdio>
#include <set>
#include <string_view>

namespace
{
// NanoTest ignores what it does not know and keeps the last --test, so a
// misspelt flag or a second --test would run the whole suite or one case.
bool computeTestsArgumentsAreKnown(int argc, char* argv[])
{
    const auto switches = std::set<std::string_view> {"--list-tests", "--with-tags"};
    const auto withValue = std::set<std::string_view> {
        "--test", "--test-group", "--tag", "--exclude-tag"};
    auto seen = std::set<std::string_view> {};

    for (auto i = 1; i < argc; ++i)
    {
        auto arg = std::string_view {argv[i]};

        if (!switches.contains(arg) && !withValue.contains(arg))
        {
            std::fprintf(stderr, "unknown argument %s\n", argv[i]);
            return false;
        }

        if (!seen.insert(arg).second)
        {
            std::fprintf(stderr, "%s given more than once\n", argv[i]);
            return false;
        }

        if (withValue.contains(arg) && ++i >= argc)
        {
            std::fprintf(stderr, "%s needs a value\n", argv[i - 1]);
            return false;
        }
    }

    return true;
}

bool runsOneInFrameCase(int argc, char* argv[])
{
    return argc == 3 && std::string_view {argv[1]} == "--test"
           && std::string_view {argv[2]}.ends_with("InFrame");
}
} // namespace

int main(int argc, char* argv[])
{
    if (!computeTestsArgumentsAreKnown(argc, argv))
        return 2;

    CanvasComputeCommon::requireWarpForBasicRenderDriver();

    if (runsOneInFrameCase(argc, argv))
        eacp::Testing::validateShaderReads();

    return nano::run(argc, argv);
}
