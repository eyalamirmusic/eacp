#pragma once

#include "Plan.h"

namespace eacp::GPU::CpuCompute
{
// Every word a run writes, allocated once by the constructor; one per thread
// that runs Executor::dispatchGroups.
class Workspace
{
public:
    explicit Workspace(const Plan& plan);

    Workspace(const Workspace&) = delete;
    Workspace& operator=(const Workspace&) = delete;
    // A moved-from workspace matches no plan.
    Workspace(Workspace&& other) noexcept;
    Workspace& operator=(Workspace&& other) noexcept;

    constexpr std::uint64_t planSerial() const { return serial; }

    constexpr Word* words() { return base; }
    constexpr const Word* words() const { return base; }

    constexpr Word* at(std::uint32_t offset) { return base + offset; }
    constexpr const Word* at(std::uint32_t offset) const { return base + offset; }

    std::size_t sizeInBytes() const;

private:
    Vector<Word> storage;
    Word* base = nullptr;
    std::uint64_t serial = 0;
};
} // namespace eacp::GPU::CpuCompute
