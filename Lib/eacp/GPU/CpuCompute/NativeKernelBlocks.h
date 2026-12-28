#pragma once

#include "NativeNames.h"
#include "NativeSourceText.h"

#include <optional>
#include <string>
#include <string_view>

namespace eacp::GPU
{
class ShaderGraph;
}

namespace eacp::GPU::CpuCompute
{
class Plan;

// As forEachBlock takes it: a whole number of registers of every width.
constexpr auto nativeBlockLength = 128;

// Whether a kernel's code calls ESIMD's array functions between loops over a block
// of threads: straight-line code calling at least one of them with values that
// differ between threads, whose reads give the same values ahead of the block's
// stores.
bool runsInBlocks(const ShaderGraph& graph, const Plan& plan);

// Whether a call of generated code has an overload for whole arrays.
bool isArrayFunction(std::string_view callee);

// A type of NativeKernelSupport.h: `component` is F32, I32, U32 or Mask, and `name`
// is the same unless there are several components.
struct NativeLaneType
{
    std::string name;
    std::string component;
    int components = 1;
};

// auto name = value; for one register, or a store when it has no name.
struct NativeStatement
{
    std::string name;
    NativeLaneType type;
    NativeExpression value;
};

struct NativeBlockNames
{
    std::string lane;
    std::string activeThreads;
    std::string count;
    std::string length;
};

// The body of a run() over a block. Every statement names only those before it,
// no name is declared twice, and a call of an array function is a statement of
// its own. None when the arrays would take too much of the stack.
std::optional<NativeSourceBlock>
    describeBlocks(const Vector<NativeStatement>& statements,
                   const NativeBlockNames& blockNames,
                   NativeNames& names,
                   int indentation);
} // namespace eacp::GPU::CpuCompute
