#pragma once

// Device-free: GPUCodegenTests links eacp-gpu-codegen, and eacp-cpu-compute to
// run the graphs it emits.
#include <eacp/Core/Platform/Platform.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>
#include <eacp/GPU/Codegen/ShaderBindings.h>
#include <eacp/GPU/Codegen/ShaderBuilder.h>
#include <eacp/GPU/Codegen/ShaderEmitter.h>
#include <eacp/GPU/Codegen/UniformLayout.h>
#include <eacp/GPU/CpuCompute/CpuCompute.h>
#include <eacp/GPU/Frame/ComputePass.h>
#include <eacp/GPU/Frame/RenderPass.h>

#include <NanoTest/NanoTest.h>

#ifdef EACP_HAS_SPIRV
#include <eacp/GPU/Spirv/SpirvCompiler.h>
#endif

#include <initializer_list>
#include <source_location>
#include <string>
#include <string_view>

using eacp::Strings::contains;

inline bool has(std::string_view source, std::string_view text)
{
    return contains(source, text);
}

inline int occurrences(std::string_view haystack, std::string_view needle)
{
    auto found = 0;

    for (auto at = haystack.find(needle); at != std::string_view::npos;
         at = haystack.find(needle, at + needle.size()))
        ++found;

    return found;
}

// Every fragment in the source; each one missing fails with the source.
inline void checkAll(const std::string& source,
                     std::initializer_list<std::string_view> fragments,
                     std::source_location where = std::source_location::current())
{
    for (auto fragment: fragments)
        nano::check(has(source, fragment),
                    std::string(fragment) + "\n---\n" + source,
                    where);
}

// No fragment in the source; each one present fails with the source.
inline void checkNone(const std::string& source,
                      std::initializer_list<std::string_view> fragments,
                      std::source_location where = std::source_location::current())
{
    for (auto fragment: fragments)
        nano::check(!has(source, fragment),
                    std::string(fragment) + "\n---\n" + source,
                    where);
}

// Where eacp-spirv is built (Linux by default) the emitted GLSL is compiled.

#ifdef EACP_HAS_SPIRV
inline void expectStageCompiles(eacp::GPU::Spirv::Stage stage,
                                const std::string& glsl,
                                const std::source_location& location)
{
    using eacp::GPU::Spirv::Target;

    for (auto target: {Target::vulkan13Spirv16, Target::vulkan11Spirv13})
    {
        const auto result = eacp::GPU::Spirv::compileGlsl(stage, glsl, target);
        nano::check(result.succeeded(), result.log, location);
    }
}
#endif

inline void expectGlslCompiles(
    const std::string& glsl,
    bool isCompute = false,
    const std::source_location& location = std::source_location::current())
{
#ifdef EACP_HAS_SPIRV
    using eacp::GPU::Spirv::Stage;

    if (isCompute)
    {
        expectStageCompiles(Stage::Compute, glsl, location);
        return;
    }

    expectStageCompiles(Stage::Vertex, glsl, location);
    expectStageCompiles(Stage::Fragment, glsl, location);
#else
    (void) glsl;
    (void) isCompute;
    (void) location;
#endif
}

inline void expectGlslCompiles(
    const eacp::GPU::ShaderGraph& graph,
    const std::source_location& location = std::source_location::current())
{
    expectGlslCompiles(eacp::GPU::emitGlsl(graph), graph.isCompute(), location);
}

// The `.../runs` cases dispatch the same graph on the CPU executor.

template <typename T>
eacp::Vector<T> filled(int count, T value)
{
    auto values = eacp::Vector<T> {};
    values.resize(count, value);
    return values;
}

// first, first + step, first + 2 * step, ...: distinct in every element, so a
// value read from the wrong offset fails rather than matching anyway.
template <typename T = float>
eacp::Vector<T> ramp(int count, T first = T {0}, T step = T {1})
{
    auto values = eacp::Vector<T> {};

    for (auto i = 0; i < count; ++i)
        values.add(first + step * (T) i);

    return values;
}

inline void expectPlans(
    const eacp::GPU::CpuCompute::Executor& executor,
    const std::source_location& location = std::source_location::current())
{
    nano::check(executor.isValid(), executor.reason(), location);
}
