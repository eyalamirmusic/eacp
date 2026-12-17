#include "ShaderSets.h"

#include <utility>

namespace eacp::GPU
{
namespace
{
// Puts the previous visitor back however define() leaves, a throw included.
template <typename Visitor>
struct ShaderSetVisitorScope
{
    ShaderSetVisitorScope(const Visitor*& slotToUse, const Visitor* visitor)
        : slot(slotToUse)
        , previous(std::exchange(slotToUse, visitor))
    {
    }

    ~ShaderSetVisitorScope() { slot = previous; }

    ShaderSetVisitorScope(const ShaderSetVisitorScope&) = delete;
    ShaderSetVisitorScope& operator=(const ShaderSetVisitorScope&) = delete;

    const Visitor*& slot;
    const Visitor* previous;
};

const ShaderGraphVisitor& ignoringVisitor()
{
    static const auto ignore = ShaderGraphVisitor {[](const ShaderGraph&) {}};
    return ignore;
}

Vector<const ShaderSetDefinition*>& registeredSets()
{
    static auto sets = Vector<const ShaderSetDefinition*> {};
    return sets;
}
} // namespace

void ShaderSetDefinition::run(const ShaderGraphVisitor& visitorToUse) const
{
    auto graphs = ShaderSetVisitorScope<ShaderGraphVisitor> {current, &visitorToUse};
    auto variants =
        ShaderSetVisitorScope<ShaderVariantVisitor> {currentVariants, nullptr};
    define();
}

void ShaderSetDefinition::runWithOverrides(
    const ShaderVariantVisitor& visitorToUse) const
{
    const auto atDefaults =
        ShaderGraphVisitor {[&visitorToUse](const ShaderGraph& graph)
                            { visitorToUse(graph, OverrideValues {}); }};

    auto graphs = ShaderSetVisitorScope<ShaderGraphVisitor> {current, &atDefaults};
    auto variants =
        ShaderSetVisitorScope<ShaderVariantVisitor> {currentVariants, &visitorToUse};
    define();
}

void ShaderSetDefinition::visit(const ShaderGraph& graph) const
{
    visitor()(graph);
}

void ShaderSetDefinition::visitWithOverrides(
    const ShaderGraph& graph, const Vector<OverrideValues>& overrideSets) const
{
    visit(graph);

    if (currentVariants == nullptr)
        return;

    for (const auto& values: overrideSets)
        (*currentVariants)(graph, values);
}

const ShaderGraphVisitor& ShaderSetDefinition::visitor() const
{
    return current != nullptr ? *current : ignoringVisitor();
}

namespace ShaderSets
{
void registerSet(const ShaderSetDefinition& set)
{
    registeredSets().add(&set);
}

const Vector<const ShaderSetDefinition*>& registered()
{
    return registeredSets();
}
} // namespace ShaderSets
} // namespace eacp::GPU
