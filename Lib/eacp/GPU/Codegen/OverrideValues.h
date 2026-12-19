#pragma once

#include "../Shader/PipelineConstants.h"
#include "ShaderGraph.h"

#include <string>
#include <string_view>

namespace eacp::GPU
{
// Values for a shader's overrides by name, checked against the declared type.
class OverrideValues
{
public:
    struct Entry
    {
        std::string name;
        PipelineConstant value;
    };

    // Setting a name again replaces its value.
    OverrideValues& set(std::string_view name, float value);
    OverrideValues& set(std::string_view name, double value);
    OverrideValues& set(std::string_view name, int value);
    OverrideValues& set(std::string_view name, unsigned value);
    OverrideValues& set(std::string_view name, bool value);
    OverrideValues& set(std::string_view name, const char* value) = delete;

    constexpr const Vector<Entry>& entries() const { return values; }

private:
    OverrideValues& setValue(std::string_view name, const PipelineConstant& value);

    Vector<Entry> values;
};

// values is in id order; specialized holds only the non-default ones.
struct ResolvedOverrides
{
    bool isValid() const { return error.empty(); }

    Vector<PipelineConstant> values;
    PipelineConstants specialized;
    std::string error;
};

ResolvedOverrides resolveOverrides(const ShaderGraph& graph,
                                   const OverrideValues& values);

PipelineConstantType pipelineConstantTypeOf(ValueType type);
} // namespace eacp::GPU
