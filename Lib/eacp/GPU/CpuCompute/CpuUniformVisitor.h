#pragma once

#include "Plan.h"

#include <eacp/GPU/Codegen/ShaderMembers.h>

namespace eacp::GPU::CpuCompute
{
// Copies each uniform member, tightly packed, into its slot's words; allocates
// nothing.
class CpuUniformVisitor final : public ShaderVisitor
{
public:
    CpuUniformVisitor(const ShaderGraph& graphToRead,
                      const Plan& planToFollow,
                      Word* uniformWordsToFill);

protected:
    void onUniform(const char*,
                   ValueType type,
                   detail::ValueHandle& handle,
                   const void* data) override;

private:
    const ShaderGraph& graph;
    const Plan& plan;
    Word* words;
};
} // namespace eacp::GPU::CpuCompute
