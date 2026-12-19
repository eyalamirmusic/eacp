#pragma once

#include <eacp/Core/Utils/Containers.h>

#include <cstdint>
#include <string>

namespace eacp::GPU
{
enum class PipelineConstantType : std::uint8_t
{
    Bool,
    Int,
    UInt,
    Float,
    Half
};

struct PipelineConstant
{
    static PipelineConstant ofBool(int id, bool value);
    static PipelineConstant ofInt(int id, std::int32_t value);
    static PipelineConstant ofUInt(int id, std::uint32_t value);
    static PipelineConstant ofFloat(int id, float value);

    // Rounded to the nearest half.
    static PipelineConstant ofHalf(int id, float value);

    bool asBool() const;
    std::int32_t asInt() const;
    std::uint32_t asUInt() const;
    float asFloat() const;
    std::uint16_t asHalfBits() const;

    bool operator==(const PipelineConstant& other) const = default;

    int id = 0;
    PipelineConstantType type = PipelineConstantType::Float;

    // A Float or Half's float bits, an Int's two's complement, a Bool's 0 or 1.
    std::uint32_t bits = 0;
};

struct PipelineConstants
{
    bool isEmpty() const;

    // Adds or replaces the constant of that id, keeping the set in id order.
    PipelineConstants& set(const PipelineConstant& constant);

    bool operator==(const PipelineConstants& other) const;

    Vector<PipelineConstant> values;
};

struct ShaderDefine
{
    std::string name;
    std::string value;
};

std::string hlslOverrideMacro(int id);
std::string hlslLiteralOf(const PipelineConstant& constant);
Vector<ShaderDefine> hlslDefinesFor(const PipelineConstants& constants);
} // namespace eacp::GPU
