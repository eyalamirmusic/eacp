#include <eacp/Core/Utils/Hash.h>

#include <NanoTest/NanoTest.h>

#include <string>

using namespace nano;
using eacp::Hashing::fnv1a64;
using eacp::Hashing::xxh64;

namespace
{
std::uint64_t xxh64Of(std::string_view text)
{
    return xxh64({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
}
} // namespace

// The published FNV-1a 64 vectors: a build tool and a runtime on another
// machine have to agree on every one of them.
auto tFnv1a64Vectors = test("Hash/fnv1a64/publishedVectors") = []
{
    check(fnv1a64("") == 0xcbf29ce484222325ull);
    check(fnv1a64("a") == 0xaf63dc4c8601ec8cull);
    check(fnv1a64("foobar") == 0x85944171f73967e8ull);
};

auto tXxh64MatchesXxhsum = test("Hash/xxh64/matchesXxhsum") = []
{
    check(xxh64Of("") == 0xef46db3751d8e999ull);
    check(xxh64Of("a") == 0xd24ec4f1a98c6e5bull);
    check(xxh64Of("abc") == 0x44bc2cf5ad770999ull);
    check(xxh64Of("Nobody inspects the spammish repetition")
          == 0xfbcea83c8a378bf1ull);

    auto severalStripes = std::string {};

    for (auto i = 0; i < 50; ++i)
        severalStripes += "foobar";

    check(xxh64Of(severalStripes) == 0x0607fee97ef0cca6ull);
};
