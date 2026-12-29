#include "NativeKernelBlocks.h"

#include "Plan.h"

#include <eacp/Core/Utils/Format.h>
#include <eacp/Core/Utils/Strings.h>

#include <algorithm>
#include <array>

namespace eacp::GPU::CpuCompute
{
namespace
{
constexpr auto maxArrayBytes = 16 * 1024;
constexpr auto maxArrays =
    maxArrayBytes / (nativeBlockLength * static_cast<int>(sizeof(float)));

constexpr MathFunction arrayMathFunctions[] = {MathFunction::Sin,
                                               MathFunction::Cos,
                                               MathFunction::Tan,
                                               MathFunction::Atan,
                                               MathFunction::Tanh,
                                               MathFunction::Exp,
                                               MathFunction::Exp2,
                                               MathFunction::Log,
                                               MathFunction::Log2,
                                               MathFunction::Log10};

bool hasArrayFunction(const Plan::Node& node)
{
    if (node.op == Op::UnaryMath)
        return std::ranges::find(arrayMathFunctions,
                                 static_cast<MathFunction>(node.sub))
               != std::ranges::end(arrayMathFunctions);

    if (node.op == Op::Helper)
        return static_cast<HelperFunction>(node.sub)
               == HelperFunction::SaturatingTanh;

    return node.op == Op::Pow || node.op == Op::Atan2;
}

template <typename Visit>
void forEachRootStep(const Plan& plan, const Visit& visit)
{
    const auto& range = plan.block(plan.rootBlock());

    for (auto at = range.begin; at < range.end; ++at)
        visit(plan.step(plan.blockStep(at)));
}

template <typename Visit>
void forEachScheduledNode(const Plan& plan,
                          const Plan::Step& step,
                          const Visit& visit)
{
    for (auto at = step.scheduleBegin; at < step.scheduleEnd; ++at)
        visit(plan.node(plan.schedule()[at]));
}

bool isStore(const Plan::Step& step)
{
    return step.kind == StatementKind::Store
           || step.kind == StatementKind::VectorStore;
}

template <typename Matches>
bool hasRootNode(const Plan& plan, const Matches& matches)
{
    auto isFound = false;
    auto check = [&](const Plan::Node& node) { isFound |= matches(node); };

    forEachRootStep(plan,
                    [&](const Plan::Step& step)
                    { forEachScheduledNode(plan, step, check); });

    return isFound;
}

bool isStraightLine(const Plan& plan)
{
    auto isStraight = true;

    forEachRootStep(plan,
                    [&](const Plan::Step& step)
                    {
                        auto isPlainStore =
                            isStore(step)
                            && plan.access(step.slot) != BufferAccess::Atomic;

                        isStraight &= isPlainStore
                                      || step.kind == StatementKind::Declare
                                      || step.kind == StatementKind::Assign;
                    });

    return isStraight
           && !hasRootNode(plan,
                           [](const Plan::Node& node)
                           { return node.op == Op::AtomicLoad; });
}

struct SlotUse
{
    bool allowsReadsAheadOfStores() const
    {
        return !isReadAfterStore && (!isRead || !isStored || isOwnElementOnly);
    }

    bool isRead = false;
    bool isStored = false;

    // To any slot, since two outputs can be bound to the same memory.
    bool isReadAfterStore = false;
    bool isOwnElementOnly = true;
};

bool readsCanPrecedeStores(const ShaderGraph& graph, const Plan& plan)
{
    auto uses = std::array<SlotUse, Plan::maxSlots> {};
    auto hasStored = false;
    auto isThreadId = [&](int id)
    { return graph.expr(id).kind == ExprKind::ThreadId; };

    auto addRead = [&](const Plan::Node& node)
    {
        if (node.op != Op::BufferRead && node.op != Op::BufferVectorRead)
            return;

        auto isWritable = plan.access(node.immediate) != BufferAccess::Read;
        auto& use = uses[static_cast<std::size_t>(node.immediate)];
        use.isRead = true;
        use.isReadAfterStore |= isWritable && hasStored;
        use.isOwnElementOnly &=
            node.op == Op::BufferRead && isThreadId(plan.argument(node, 0));
    };

    forEachRootStep(plan,
                    [&](const Plan::Step& step)
                    {
                        forEachScheduledNode(plan, step, addRead);

                        if (!isStore(step))
                            return;

                        auto& use = uses[static_cast<std::size_t>(step.slot)];
                        hasStored = true;
                        use.isStored = true;
                        use.isOwnElementOnly &= step.kind == StatementKind::Store
                                                && isThreadId(step.index);
                    });

    return std::ranges::all_of(uses, &SlotUse::allowsReadsAheadOfStores);
}

std::string_view getElementName(std::string_view component)
{
    if (component == "F32")
        return "float";

    return component == "I32" ? "std::int32_t" : "Word";
}

// A constant, a conversion, a negation, or a vector of values that have names.
bool isAsCheapAsALoad(const NativeExpression& expression)
{
    if (!expression.isType)
        return expression.callee.empty() && expression.parts.size() == 1;

    return std::ranges::none_of(
        expression.parts,
        [](const std::string& part)
        { return part.find_first_of(" (") != std::string::npos; });
}

// A stage is the statements between two groups of array calls: what a loop can
// compute once every call of a lower stage has returned.
class BlockScheduler
{
public:
    BlockScheduler(const Vector<NativeStatement>& statementsToRead,
                   const NativeBlockNames& blockNamesToUse,
                   NativeNames& namesToClaimFrom)
        : blockNames(blockNamesToUse)
        , names(namesToClaimFrom)
    {
        for (const auto& statement: statementsToRead)
            add(statement);
    }

    std::optional<NativeSourceBlock> describe(int indentation);

private:
    static constexpr auto none = -1;

    struct Value
    {
        bool isStore() const { return statement.name.empty(); }
        bool isNeededIn(int which) const { return loops.contains(which); }
        void needIn(int which) { loops.addIfNotThere(which); }

        NativeStatement statement;
        Vector<int> dependencies;
        int stage = 0;
        bool isCall = false;

        // Computed again in each loop that names it: a mask, which no array has, or
        // what is as cheap as a load.
        bool isRepeated = false;

        // Read in a loop after the one that computes it, or by a call from there.
        bool isKept = false;
        int loop = none;

        // Those that name it.
        Vector<int> loops;

        // One for each component, or for a call's result.
        Vector<std::string> arrays;

        // Of a call, for each argument.
        Vector<std::string> inputs;
    };

    struct Array
    {
        std::string_view element;
        std::string name;
    };

    void add(const NativeStatement& statement);
    Vector<int> findNamed(const NativeExpression& value) const;

    // The statement whose array can be the argument, or none.
    int findWholeArgument(const std::string& argument) const;
    bool isKeptBefore(int which, int loop) const;

    void scheduleLoop(int loop);
    void markCallArguments(int loop);
    void nameArrays();
    std::string addArray(std::string_view component, const std::string& wanted);

    void describeLoop(NativeSourceBlock& text, int loop) const;
    void describeCalls(NativeSourceBlock& text, int loop) const;
    void addStores(NativeSourceBlock& text, int loop) const;
    NativeExpression makeLoad(const Value& value) const;
    std::string atLane(const std::string& array) const;

    const NativeBlockNames& blockNames;
    NativeNames& names;
    Vector<Value> values;
    Vector<Array> arrays;
    int lastLoop = 0;
};

void BlockScheduler::add(const NativeStatement& statement)
{
    const auto& expression = statement.value;
    auto value = Value {};

    value.statement = statement;
    value.dependencies = findNamed(expression);
    value.isCall = isArrayFunction(expression.callee);
    value.isRepeated =
        statement.type.component == "Mask" || isAsCheapAsALoad(expression);

    for (auto dependency: value.dependencies)
        value.stage = std::max(value.stage, values[dependency].stage);

    value.stage += value.isCall ? 1 : 0;
    lastLoop = std::max(lastLoop, value.stage);
    values.add(value);
}

Vector<int> BlockScheduler::findNamed(const NativeExpression& value) const
{
    auto found = Vector<int> {};

    for (auto which = 0; which < values.size(); ++which)
        if (!values[which].isStore() && value.names(values[which].statement.name))
            found.add(which);

    return found;
}

int BlockScheduler::findWholeArgument(const std::string& argument) const
{
    for (auto which = 0; which < values.size(); ++which)
        if (!values[which].isRepeated && values[which].statement.name == argument)
            return which;

    return none;
}

bool BlockScheduler::isKeptBefore(int which, int loop) const
{
    const auto& value = values[which];
    auto isEarlier = value.loop != none && value.loop < loop;
    return value.isCall || (!value.isRepeated && isEarlier);
}

void BlockScheduler::markCallArguments(int loop)
{
    for (const auto& call: values)
    {
        if (!call.isCall || call.stage != loop + 1)
            continue;

        const auto& arguments = call.statement.value.parts;

        for (auto at = 0; at < arguments.size(); ++at)
        {
            auto whole = findWholeArgument(arguments[at]);
            auto isInArray = whole != none && isKeptBefore(whole, loop);
            auto hasNoArrayOfTheCall = at > 0;

            if (isInArray || (whole != none && hasNoArrayOfTheCall))
                values[whole].isKept = true;

            if (!isInArray)
                for (auto which: findNamed({{}, {arguments[at]}}))
                    values[which].needIn(loop);
        }
    }
}

void BlockScheduler::scheduleLoop(int loop)
{
    markCallArguments(loop);

    for (auto which = values.size() - 1; which >= 0; --which)
    {
        auto& value = values[which];

        if (value.isStore() && loop == lastLoop)
            value.needIn(loop);

        if (!value.isNeededIn(loop))
            continue;

        if (isKeptBefore(which, loop))
        {
            value.isKept = true;
            continue;
        }

        value.loop = loop;

        for (auto dependency: value.dependencies)
            values[dependency].needIn(loop);
    }
}

std::string BlockScheduler::addArray(std::string_view component,
                                     const std::string& wanted)
{
    auto name = names.claim(wanted);
    arrays.add({getElementName(component), name});
    return name;
}

void BlockScheduler::nameArrays()
{
    constexpr auto componentSuffixes = std::string_view {"XYZW"};

    for (auto& value: values)
    {
        const auto& type = value.statement.type;
        const auto& name = value.statement.name;

        if (!value.isKept && !value.isCall)
            continue;

        for (auto component = 0; component < type.components; ++component)
        {
            auto suffix =
                type.components == 1
                    ? std::string {}
                    : std::string(
                          1, componentSuffixes[static_cast<std::size_t>(component)]);
            value.arrays.add(
                addArray(type.component, Strings::concat(name, suffix, "Block")));
        }
    }

    for (auto& call: values)
    {
        if (!call.isCall)
            continue;

        for (const auto& argument: call.statement.value.parts)
        {
            auto whole = findWholeArgument(argument);

            if (whole != none && !values[whole].arrays.empty())
                call.inputs.add(values[whole].arrays[0]);
            else if (!call.inputs.contains(call.arrays[0]))
                call.inputs.add(call.arrays[0]);
            else
                call.inputs.add(
                    addArray("F32", call.statement.name + "ArgumentBlock"));
        }
    }
}

std::string BlockScheduler::atLane(const std::string& array) const
{
    return Strings::format("{} + {}", array, blockNames.lane);
}

NativeExpression BlockScheduler::makeLoad(const Value& value) const
{
    const auto& type = value.statement.type;
    auto load = type.component + "::load";

    if (type.components == 1)
        return {load, {atLane(value.arrays[0])}};

    auto vector = NativeExpression {type.name, {}, true};

    for (const auto& array: value.arrays)
        vector.parts.add(Strings::format("{}({})", load, atLane(array)));

    return vector;
}

void BlockScheduler::addStores(NativeSourceBlock& text, int loop) const
{
    constexpr auto componentNames = std::string_view {"xyzw"};

    auto store = [&](const std::string& component,
                     const std::string& array,
                     const std::string& value)
    { text.addStatement({component + "::store", {atLane(array), value}}); };

    for (const auto& value: values)
    {
        const auto& [name, type, expression] = value.statement;

        if (value.isCall || !value.isKept || value.loop != loop)
            continue;

        for (auto which = 0; which < type.components; ++which)
            store(type.component,
                  value.arrays[which],
                  type.components == 1
                      ? name
                      : Strings::format(
                            "{}.{}",
                            name,
                            componentNames[static_cast<std::size_t>(which)]));
    }

    for (const auto& call: values)
    {
        if (!call.isCall || call.stage != loop + 1)
            continue;

        const auto& arguments = call.statement.value.parts;

        for (auto which = 0; which < arguments.size(); ++which)
        {
            auto whole = findWholeArgument(arguments[which]);

            if (whole == none || values[whole].arrays.empty())
                store("F32", call.inputs[which], arguments[which]);
        }
    }
}

void BlockScheduler::describeLoop(NativeSourceBlock& text, int loop) const
{
    auto body = NativeSourceBlock {text.innerIndentation()};

    for (auto which = 0; which < values.size(); ++which)
    {
        const auto& value = values[which];

        if (!value.isNeededIn(loop) || value.isStore())
            continue;

        body.declare(value.statement.name,
                     isKeptBefore(which, loop) ? makeLoad(value)
                                               : value.statement.value);
    }

    body.separate();
    addStores(body, loop);

    if (loop == lastLoop)
        for (const auto& value: values)
            if (value.isStore())
                body.addStatement(value.statement.value);

    if (body.isEmpty())
        return;

    text.separate();
    text.add(Strings::format("forEachCoveringRegister({}, [&](Word {})",
                             blockNames.activeThreads,
                             blockNames.lane));
    text.openBrace();
    text.append(body);
    text.closeBrace(");");
}

void BlockScheduler::describeCalls(NativeSourceBlock& text, int loop) const
{
    for (const auto& call: values)
    {
        if (!call.isCall || call.stage != loop + 1)
            continue;

        auto arguments = call.inputs;
        arguments.add(call.arrays[0]);
        arguments.add(blockNames.count);
        text.addStatement({call.statement.value.callee, arguments});
    }
}

std::optional<NativeSourceBlock> BlockScheduler::describe(int indentation)
{
    for (auto loop = 0; loop <= lastLoop; ++loop)
        scheduleLoop(loop);

    nameArrays();

    if (arrays.size() > maxArrays)
        return {};

    auto text = NativeSourceBlock {indentation};
    text.add(Strings::format(
        "constexpr auto {} = {};", blockNames.length, nativeBlockLength));

    for (const auto& array: arrays)
        text.add(Strings::format(
            "alignas(64) {} {}[{}];", array.element, array.name, blockNames.length));

    text.add(Strings::format("auto {} = static_cast<int>(roundUpToRegisters({}));",
                             blockNames.count,
                             blockNames.activeThreads));

    for (auto loop = 0; loop <= lastLoop; ++loop)
    {
        describeLoop(text, loop);
        text.separate();
        describeCalls(text, loop);
    }

    return text;
}
} // namespace

bool runsInBlocks(const ShaderGraph& graph, const Plan& plan)
{
    return plan.isValid() && isStraightLine(plan)
           && hasRootNode(plan, hasArrayFunction)
           && readsCanPrecedeStores(graph, plan);
}

bool isArrayFunction(std::string_view callee)
{
    return callee.starts_with("esimd::");
}

std::optional<NativeSourceBlock>
    describeBlocks(const Vector<NativeStatement>& statements,
                   const NativeBlockNames& blockNames,
                   NativeNames& names,
                   int indentation)
{
    return BlockScheduler {statements, blockNames, names}.describe(indentation);
}
} // namespace eacp::GPU::CpuCompute
