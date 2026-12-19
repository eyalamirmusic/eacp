#pragma once

#include "../Common.h"

#include <eacp/Core/Utils/FilePath.h>

namespace eacp::ML
{
enum class ComputeUnits
{
    all,
    cpuAndNeuralEngine,
    cpuAndGPU,
    cpu
};

constexpr auto defaultCacheBudgetBytes = std::uint64_t {2} << 30;

struct Options
{
    ComputeUnits units = ComputeUnits::all;

    // A name and version pair must always mean the same bytes. Empty hashes
    // the blob.
    std::string weightsName;
    std::string weightsVersion;

    // Empty is defaultCacheDirectory().
    FilePath cacheDirectory;

    // 0 never evicts.
    std::uint64_t cacheBudgetBytes = defaultCacheBudgetBytes;
};

struct Result
{
    constexpr explicit operator bool() const { return ok; }

    static Result success();
    static Result failure(const std::string& message);

    bool ok = false;
    std::string error;
};
} // namespace eacp::ML
