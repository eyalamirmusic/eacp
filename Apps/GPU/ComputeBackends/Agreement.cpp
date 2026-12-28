#include "Agreement.h"

#include <eacp/Core/Maths/Maths.h>
#include <eacp/Core/Utils/Format.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace ComputeBackendsDemo
{
namespace
{
constexpr auto fp32Tolerance = 1e-4;
constexpr auto fp16Tolerance = 2e-3;

std::optional<Vector<float>> runBlock(const BackendChoice& choice,
                                      KernelKind kernel,
                                      const BlockFormat& format,
                                      const KernelParameters& parameters)
{
    auto backend = makeBackend(choice, kernel, format, parameters);

    if (!waitUntilReady(*backend))
        return std::nullopt;

    auto input = makeInputBlock(format.elements);
    auto output = Vector<float>(format.elements);
    auto isAnswered = [&] { return backend->process(input, parameters, output); };

    if (!Time::waitUntil(isAnswered, Time::MS {5'000}, Time::MS {2}))
        return std::nullopt;

    return output;
}

double largestDifference(const Vector<float>& first, const Vector<float>& second)
{
    auto largest = 0.0;

    for (auto i = 0; i < first.size(); ++i)
    {
        auto difference = std::abs((double) first[i] - (double) second[i]);

        if (!std::isfinite(difference))
            return std::numeric_limits<double>::infinity();

        largest = std::max(largest, difference);
    }

    return largest;
}
} // namespace

double agreementTolerance(BackendKind backend)
{
    return backend == BackendKind::CoreML ? fp16Tolerance : fp32Tolerance;
}

bool BackendAgreement::agrees() const
{
    return maxDifference <= agreementTolerance(backend);
}

bool Agreement::allAgree() const
{
    return std::all_of(backends.begin(),
                       backends.end(),
                       [](const BackendAgreement& result)
                       { return !result.isAvailable || result.agrees(); });
}

std::string Agreement::describe() const
{
    auto text = std::string {};

    for (const auto& result: backends)
    {
        if (result.backend == BackendKind::CpuInterpreted)
            continue;

        for (const auto& named: allBackends())
            if (named.kind == result.backend)
                text += named.name + " ";

        text += result.isAvailable
                    ? Strings::format("{:.1e} of {:.0e}   ",
                                      result.maxDifference,
                                      agreementTolerance(result.backend))
                    : std::string {"unavailable   "};
    }

    return text;
}

Vector<float> makeInputBlock(int elements)
{
    auto block = Vector<float>(elements);

    for (auto i = 0; i < elements; ++i)
    {
        auto phase = Maths::twoPi * (float) i / 64.f;
        block[i] = std::sin(phase) + 0.5f * std::sin(phase * 7.3f);
    }

    return block;
}

Agreement checkAgreement(KernelKind kernel,
                         CoreMLUnits units,
                         const BlockFormat& format,
                         const KernelParameters& parameters)
{
    auto agreement = Agreement {};
    auto run = [&](BackendKind kind)
    { return runBlock({kind, units}, kernel, format, parameters); };
    auto reference = run(BackendKind::CpuInterpreted);

    for (const auto& named: allBackends())
    {
        auto output =
            named.kind == BackendKind::CpuInterpreted ? reference : run(named.kind);

        auto isComparable = reference.has_value() && output.has_value();
        agreement.backends.add(
            {.backend = named.kind,
             .isAvailable = output.has_value(),
             .maxDifference =
                 isComparable ? largestDifference(*reference, *output) : 0.0});
    }

    return agreement;
}
} // namespace ComputeBackendsDemo
