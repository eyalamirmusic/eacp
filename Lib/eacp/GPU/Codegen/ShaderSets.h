#pragma once

#include "Forward.h"
#include "OverrideValues.h"

#include <eacp/Core/Utils/Containers.h>

#include <concepts>
#include <type_traits>
#include <utility>

namespace eacp::GPU
{
template <typename Shader>
concept HasShaderGraph = requires(const Shader& shader) {
    { shader.graph() } -> std::convertible_to<const ShaderGraph&>;
};

struct ShaderSetDefinition
{
    virtual ~ShaderSetDefinition() = default;

    virtual void define() const = 0;

    // Each shader once, whatever override values it was visited with.
    void run(const ShaderGraphVisitor& visitor) const;

    // Each shader at its defaults, then once per listed set of values.
    void runWithOverrides(const ShaderVariantVisitor& visitor) const;

protected:
    template <typename... Shaders>
    void visit() const
    {
        static_assert((std::is_default_constructible_v<Shaders> && ...),
                      "visit<Shader>() builds each shader with no arguments; a "
                      "shader whose constructor needs some is visited as "
                      "visit<Shader>(args...).");

        if constexpr ((std::is_default_constructible_v<Shaders> && ...))
            (visit(static_cast<const ShaderGraph&>(Shaders().graph())), ...);
    }

    template <HasShaderGraph Shader, typename... Args>
        requires(sizeof...(Args) > 0) && std::constructible_from<Shader, Args...>
    void visit(Args&&... args) const
    {
        visit(static_cast<const ShaderGraph&>(
            Shader(std::forward<Args>(args)...).graph()));
    }

    void visit(const ShaderGraph& graph) const;

    // Only D3D12 needs the list: a set left out compiles at run time there.
    template <HasShaderGraph Shader>
    void visitWithOverrides(const Vector<OverrideValues>& overrideSets) const
    {
        static_assert(std::is_default_constructible_v<Shader>,
                      "visitWithOverrides<Shader>() builds the shader with no "
                      "arguments; build one that needs some and pass its "
                      "graph(): visitWithOverrides(Shader(args...).graph(), "
                      "sets).");

        if constexpr (std::is_default_constructible_v<Shader>)
            visitWithOverrides(static_cast<const ShaderGraph&>(Shader().graph()),
                               overrideSets);
    }

    void visitWithOverrides(const ShaderGraph& graph,
                            const Vector<OverrideValues>& overrideSets) const;

    const ShaderGraphVisitor& visitor() const;

private:
    mutable const ShaderGraphVisitor* current = nullptr;
    mutable const ShaderVariantVisitor* currentVariants = nullptr;
};

namespace ShaderSets
{
void registerSet(const ShaderSetDefinition& set);

const Vector<const ShaderSetDefinition*>& registered();
} // namespace ShaderSets
} // namespace eacp::GPU

#define EACP_CONCAT_INNER(first, second) first##second
#define EACP_CONCAT(first, second) EACP_CONCAT_INNER(first, second)

// Opens the body of a define() that lists shaders to compile at build time.
#define EACP_SHADER_SET()                                                           \
    EACP_SHADER_SET_NAMED(EACP_CONCAT(EacpShaderSet_, __COUNTER__))

#define EACP_SHADER_SET_NAMED(Name) EACP_SHADER_SET_IMPL(Name)

#define EACP_SHADER_SET_IMPL(Name)                                                  \
    namespace                                                                       \
    {                                                                               \
    struct Name final : eacp::GPU::ShaderSetDefinition                              \
    {                                                                               \
        void define() const override;                                               \
    };                                                                              \
                                                                                    \
    const Name Name##Instance {};                                                   \
                                                                                    \
    [[maybe_unused]] const bool Name##Registered =                                  \
        (eacp::GPU::ShaderSets::registerSet(Name##Instance), true);                 \
    }                                                                               \
                                                                                    \
    void Name::define() const
