#include "NativeKernelPasses.h"

#include <algorithm>
#include <limits>
#include <utility>

namespace eacp::GPU::CpuCompute
{
namespace
{
constexpr auto unusedPass = std::numeric_limits<int>::max();

bool hasNestedSteps(const Plan::Step& step)
{
    return step.kind != StatementKind::Declare && step.kind != StatementKind::Assign
           && step.kind != StatementKind::Store
           && step.kind != StatementKind::VectorStore;
}

bool readsWrittenMemory(const Plan& plan, const Plan::Node& node)
{
    switch (node.op)
    {
        case Op::BufferRead:
        case Op::BufferVectorRead:
        case Op::StructRead:
            return plan.access(node.immediate) != BufferAccess::Read;
        case Op::AtomicLoad:
            return true;
        default:
            return false;
    }
}

bool forbidsPasses(const Plan& plan, const Plan::Step& step)
{
    auto isStore =
        step.kind == StatementKind::Store || step.kind == StatementKind::VectorStore;

    return step.kind == StatementKind::Return || step.kind == StatementKind::Atomic
           || (isStore && plan.access(step.slot) == BufferAccess::Atomic);
}

bool readsAnyWrittenMemory(const ShaderGraph& graph, const Plan& plan)
{
    for (auto id = 0; id < graph.nodeCount(); ++id)
        if (plan.node(id).used && readsWrittenMemory(plan, plan.node(id)))
            return true;

    return false;
}

int countReferencedSlots(const Plan& plan)
{
    auto count = 0;

    for (auto slot = 0; slot < plan.storageSlotCount(); ++slot)
        count += plan.referencesSlot(slot) ? 1 : 0;

    return count;
}

// Whether each thread reads and stores only the element its id names. Two slots
// can be bound to overlapping memory, so only a kernel of one slot does.
bool staysOnOwnElements(const ShaderGraph& graph, const Plan& plan)
{
    if (countReferencedSlots(plan) != 1)
        return false;

    auto isThreadId = [&](int id)
    { return graph.expr(id).kind == ExprKind::ThreadId; };

    for (auto id = 0; id < graph.nodeCount(); ++id)
    {
        const auto& node = plan.node(id);

        if (node.used && readsWrittenMemory(plan, node)
            && (node.op != Op::BufferRead || !isThreadId(plan.argument(node, 0))))
            return false;
    }

    for (auto which = 0; which < plan.stepCount(); ++which)
    {
        const auto& step = plan.step(which);

        if (step.kind == StatementKind::VectorStore
            || (step.kind == StatementKind::Store && !isThreadId(step.index)))
            return false;
    }

    return true;
}

bool canRunInPasses(const ShaderGraph& graph, const Plan& plan)
{
    for (auto which = 0; which < plan.stepCount(); ++which)
        if (forbidsPasses(plan, plan.step(which)))
            return false;

    return !readsAnyWrittenMemory(graph, plan) || staysOnOwnElements(graph, plan);
}

bool readsMemory(const Plan::Node& node)
{
    switch (node.op)
    {
        case Op::VariableElementRead:
        case Op::BufferRead:
        case Op::BufferVectorRead:
        case Op::StructRead:
        case Op::ArrayRead:
        case Op::SharedRead:
        case Op::AtomicLoad:
            return true;
        default:
            return false;
    }
}

// The loops that run passes in each iteration, and the values and local variables
// that every lane then has alike wherever a pass can begin.
class SplitLoops
{
public:
    SplitLoops(const ShaderGraph& graphToRead,
               const Plan& planToRead,
               const KernelPassOptions& optionsToUse)
        : graph(graphToRead)
        , plan(planToRead)
        , options(optionsToUse)
    {
        isSplitStep.resize(plan.stepCount(), options.splitsLoops);
        isSharedVariable.resize(graph.variables().size(), options.splitsLoops);
        isSharedNode.resize(graph.nodeCount(), false);
        isDispatchNode.resize(graph.nodeCount(), false);
        const auto& dispatchWide = plan.dispatchSchedule();

        for (auto at = dispatchWide.begin; at < dispatchWide.end; ++at)
            isDispatchNode[plan.schedule()[at]] = true;

        find();
    }

    bool isSplit(int step) const { return isSplitStep[step]; }

    bool isShared(const Plan::Step& step) const
    {
        auto setsVariable = step.kind == StatementKind::Declare
                            || step.kind == StatementKind::Assign;
        return hasSplitLoop && setsVariable && isSharedVariable[step.slot];
    }

    // False for one computed once per dispatch.
    bool isShared(int node) const
    {
        return hasSplitLoop && isSharedNode[node] && !isDispatchNode[node];
    }

private:
    // Assumes every loop splits and every variable is shared, then takes back what
    // that contradicts until nothing does.
    void find()
    {
        while (hasChanged)
        {
            hasChanged = false;
            hasSplitLoop = false;
            findSharedNodes();
            checkBlock(plan.rootBlock(), true);
        }
    }

    bool canShareNode(int id) const
    {
        const auto& node = plan.node(id);
        const auto& expr = graph.expr(id);

        if (!node.used)
            return false;

        if (node.op == Op::Leaf)
            return expr.kind == ExprKind::Constant || expr.kind == ExprKind::Uniform
                   || (expr.kind == ExprKind::VarRead
                       && isSharedVariable[expr.index]);

        if (readsMemory(node) || graph.isPure(id))
            return isDispatchNode[id];

        for (auto which = 0; which < node.argCount; ++which)
            if (auto argument = plan.argument(node, which);
                argument >= id || !isSharedNode[argument])
                return false;

        return node.argCount > 0;
    }

    void findSharedNodes()
    {
        for (auto id = 0; id < graph.nodeCount(); ++id)
            isSharedNode[id] = canShareNode(id);
    }

    void takeBack(char& assumption)
    {
        hasChanged |= assumption != 0;
        assumption = false;
    }

    void checkBlock(int block, bool canSplit)
    {
        if (block < 0)
            return;

        const auto& range = plan.block(block);

        for (auto position = range.begin; position < range.end; ++position)
        {
            auto id = plan.blockStep(position);
            const auto& step = plan.step(id);
            auto canSplitStep = canSplit && canSplitLoop(step);

            if (!canSplitStep)
                takeBack(isSplitStep[id]);

            if ((step.kind == StatementKind::Declare
                 || step.kind == StatementKind::Assign)
                && !(canSplit && isSharedNode[step.value]))
                takeBack(isSharedVariable[step.slot]);

            hasSplitLoop |= canSplitStep;
            checkBlock(step.body, canSplitStep);
            checkBlock(step.elseBody, false);
            checkBlock(step.continuing, canSplitStep);
        }
    }

    bool canSplitLoop(const Plan::Step& step) const
    {
        return step.kind == StatementKind::Loop && isSharedNode[step.value]
               && !leavesLoop(step.body) && !leavesLoop(step.continuing)
               && (hasBlockCall(step.body) || hasBlockCall(step.continuing));
    }

    // Whether lanes can end an iteration of the loop around the block on their own.
    bool leavesLoop(int block) const
    {
        return anyStep(
            block,
            [&](int id)
            {
                const auto& step = plan.step(id);

                if (step.kind == StatementKind::BreakIf)
                    return !isSharedNode[step.value];

                return step.kind == StatementKind::Break
                       || step.kind == StatementKind::Continue
                       || (step.kind != StatementKind::Loop
                           && (leavesLoop(step.body) || leavesLoop(step.elseBody)));
            });
    }

    // Outside every branch, and every loop that does not split.
    bool hasBlockCall(int block) const
    {
        return anyStep(
            block,
            [&](int id)
            {
                const auto& step = plan.step(id);

                for (auto at = step.scheduleBegin; at < step.scheduleEnd; ++at)
                    if (options.isBlockCall(plan.schedule()[at]))
                        return true;

                return isSplitStep[id]
                       && (hasBlockCall(step.body) || hasBlockCall(step.continuing));
            });
    }

    template <typename Predicate>
    bool anyStep(int block, const Predicate& predicate) const
    {
        if (block < 0)
            return false;

        const auto& range = plan.block(block);

        for (auto position = range.begin; position < range.end; ++position)
            if (predicate(plan.blockStep(position)))
                return true;

        return false;
    }

    const ShaderGraph& graph;
    const Plan& plan;
    const KernelPassOptions& options;

    Vector<char> isSplitStep;
    Vector<char> isSharedVariable;
    Vector<char> isSharedNode;
    Vector<char> isDispatchNode;
    bool hasChanged = true;
    bool hasSplitLoop = false;
};

class PassScheduler
{
public:
    PassScheduler(const ShaderGraph& graphToRead,
                  const Plan& planToRead,
                  const KernelPassOptions& optionsToUse)
        : graph(graphToRead)
        , plan(planToRead)
        , options(optionsToUse)
        , splitLoops(graphToRead, planToRead, optionsToUse)
    {
        values.resize(graph.nodeCount());
        variables.resize(graph.variables().size());
    }

    Vector<KernelPassItem> schedule()
    {
        addBlock(plan.rootBlock());

        if (lastPass == 0)
            return {};

        moveNodesToTheirFirstUse();
        std::ranges::stable_sort(items,
                                 {},
                                 [](const KernelPassItem& item)
                                 { return std::pair {item.pass, !item.isShared}; });
        return items;
    }

private:
    // The passes of a loop that splits, end excluded.
    struct LoopPasses
    {
        bool contains(int pass) const { return pass >= begin && pass < end; }

        int begin = 0;
        int end = unusedPass;
    };

    // Of a node's value, or of a local variable. `order` counts the nodes and steps
    // seen when it was last set.
    struct History
    {
        int order = -1;
        int readyPass = 0;
        int lastUsePass = 0;
        int firstUsePass = unusedPass;
    };

    History& historyOf(int id)
    {
        const auto& expr = graph.expr(id);
        return expr.kind == ExprKind::VarRead && plan.node(id).op == Op::Leaf
                   ? variables[expr.index]
                   : values[id];
    }

    template <typename Visit>
    void forEachArgument(int id, const Visit& visit) const
    {
        const auto& node = plan.node(id);

        for (auto which = 0; which < node.argCount; ++which)
            visit(plan.argument(node, which));
    }

    template <typename Visit>
    void forEachOperand(const Plan::Step& step, const Visit& visit) const
    {
        for (auto id: {step.value, step.index, step.compare, step.record})
            if (id >= 0)
                visit(id);
    }

    template <typename Visit>
    void forEachNestedUse(const Plan::Step& step, const Visit& visit) const
    {
        forEachOperand(step, visit);

        for (auto at = step.scheduleBegin; at < step.scheduleEnd; ++at)
            forEachArgument(plan.schedule()[at], visit);

        for (auto block: {step.body, step.elseBody, step.continuing})
        {
            if (block < 0)
                continue;

            const auto& range = plan.block(block);

            for (auto position = range.begin; position < range.end; ++position)
                forEachNestedUse(plan.step(plan.blockStep(position)), visit);
        }
    }

    void waitFor(int& pass, int id)
    {
        pass = std::max(pass, historyOf(id).readyPass);
    }

    // A shared value changes before every thread of its pass, so one a thread reads
    // is in use until the next.
    void use(int id, const KernelPassItem& user)
    {
        auto isReadByThreads = splitLoops.isShared(id) && !user.isShared;
        auto& lastUsePass = historyOf(id).lastUsePass;
        lastUsePass = std::max(lastUsePass, user.pass + (isReadByThreads ? 1 : 0));
    }

    void addBlock(int block)
    {
        if (block < 0)
            return;

        const auto& range = plan.block(block);

        for (auto position = range.begin; position < range.end; ++position)
        {
            const auto& step = plan.step(plan.blockStep(position));

            auto item = KernelPassItem {};
            item.kind = KernelPassItemKind::Step;
            item.position = position;
            item.blockEnd = range.end;

            if (splitLoops.isSplit(plan.blockStep(position)))
            {
                addLoop(step, item);
                continue;
            }

            addNodes(step, [](int) { return true; });

            if (step.kind == StatementKind::BreakIf)
                addLoopEdge(KernelPassItemKind::ExitLoopIf, item);
            else
                addStep(step, item);
        }
    }

    template <typename Predicate>
    void addNodes(const Plan::Step& step, const Predicate& isWanted)
    {
        for (auto at = step.scheduleBegin; at < step.scheduleEnd; ++at)
            if (auto id = plan.schedule()[at]; isWanted(id))
                addNode(id);
    }

    // The condition is tested at the top of each iteration, whose passes are the
    // loop's alone.
    void addLoop(const Plan::Step& step, KernelPassItem edge)
    {
        addNodes(step, [&](int id) { return graph.isPure(id); });

        auto which = loops.size();
        auto orderBefore = order;
        addLoopEdge(KernelPassItemKind::OpenLoop, edge);
        loops.add({firstPassAllowed});
        ageVariables();

        addNodes(step, [&](int id) { return !graph.isPure(id); });
        edge.kind = KernelPassItemKind::ExitLoopUnless;
        edge.pass = firstPassAllowed;
        edge.isShared = true;
        add(edge, edge.pass);

        addBlock(step.body);
        addBlock(step.continuing);

        addLoopEdge(KernelPassItemKind::CloseLoop, edge);
        loops[which].end = firstPassAllowed;
        ageVariables();

        for (auto& value: values)
            if (value.order > orderBefore)
                value.order = -1;
    }

    // Begins a pass.
    void addLoopEdge(KernelPassItemKind kind, KernelPassItem edge)
    {
        firstPassAllowed = lastPass + 1;
        edge.kind = kind;
        edge.pass = firstPassAllowed;
        edge.isShared = true;
        add(edge, edge.pass);
    }

    // Nothing computed from a variable or written memory so far is up to date.
    void ageVariables()
    {
        ++order;
        storeOrder = order;

        for (auto& variable: variables)
            variable.order = order;
    }

    bool isUpToDate(int id)
    {
        auto isLatest = values[id].order >= 0
                        && (!readsWrittenMemory(plan, plan.node(id))
                            || values[id].order > storeOrder);

        forEachArgument(
            id,
            [&](int argument)
            { isLatest &= historyOf(argument).order <= values[id].order; });

        return isLatest;
    }

    void addNode(int id)
    {
        ++order;

        if (isUpToDate(id))
            return;

        auto item = KernelPassItem {};
        item.node = id;
        item.isShared = splitLoops.isShared(id);
        item.pass = std::max(firstPassAllowed, values[id].lastUsePass);
        forEachArgument(id, [&](int argument) { waitFor(item.pass, argument); });

        if (readsWrittenMemory(plan, plan.node(id)))
        {
            item.pass = std::max(item.pass, storePass);
            writtenReadPass = std::max(writtenReadPass, item.pass);
        }

        forEachArgument(id, [&](int argument) { use(argument, item); });

        values[id].order = order;
        values[id].readyPass = runsOverBlock(item) ? item.pass + 1 : item.pass;
        add(item, values[id].readyPass);
    }

    bool runsOverBlock(const KernelPassItem& item) const
    {
        return !item.isShared && options.isBlockCall(item.node);
    }

    void addStep(const Plan::Step& step, KernelPassItem item)
    {
        ++order;
        item.isShared = splitLoops.isShared(step);
        auto& pass = item.pass;
        pass = firstPassAllowed;

        if (hasNestedSteps(step))
        {
            pass = lastPass;
            firstPassAllowed = pass;
            ageVariables();
            forEachNestedUse(step, [&](int id) { use(id, item); });
        }

        forEachOperand(step, [&](int operand) { waitFor(pass, operand); });

        if (step.kind == StatementKind::Declare
            || step.kind == StatementKind::Assign)
        {
            auto& variable = variables[step.slot];
            pass = std::max({pass, variable.readyPass, variable.lastUsePass});
            variable.readyPass = pass;
            variable.order = order;
        }
        else
        {
            pass = std::max({pass, storePass, writtenReadPass});
            storePass = pass;
            storeOrder = order;
        }

        forEachOperand(step, [&](int operand) { use(operand, item); });
        add(item, pass);
    }

    void add(const KernelPassItem& item, int readyPass)
    {
        items.add(item);
        lastPass = std::max(lastPass, readyPass);
    }

    // Leaves fewer values to keep from one pass to the next.
    void moveNodesToTheirFirstUse()
    {
        for (auto at = items.size() - 1; at >= 0; --at)
        {
            auto& item = items[at];

            auto markUse = [&](int id)
            {
                auto& firstUsePass = historyOf(id).firstUsePass;
                firstUsePass = std::min(firstUsePass, item.pass);
            };

            if (item.kind != KernelPassItemKind::Node)
            {
                if (item.kind != KernelPassItemKind::Step)
                    continue;

                const auto& step = plan.step(plan.blockStep(item.position));

                if (hasNestedSteps(step))
                    forEachNestedUse(step, markUse);
                else
                    forEachOperand(step, markUse);

                continue;
            }

            auto firstUsePass =
                std::exchange(values[item.node].firstUsePass, unusedPass);

            if (graph.isPure(item.node) && !runsOverBlock(item)
                && firstUsePass != unusedPass)
                item.pass = findLastPassBeforeLoop(item.pass, firstUsePass);

            forEachArgument(item.node, markUse);
        }
    }

    // `wanted`, or the last pass before the loops it is in and `current` is not.
    int findLastPassBeforeLoop(int current, int wanted) const
    {
        auto entersAt = std::ranges::find_if(
            loops,
            [&](const LoopPasses& loop)
            { return loop.contains(wanted) && !loop.contains(current); });

        return entersAt == loops.end() ? wanted : entersAt->begin - 1;
    }

    const ShaderGraph& graph;
    const Plan& plan;
    const KernelPassOptions& options;
    SplitLoops splitLoops;

    Vector<KernelPassItem> items;

    // Each before those nested in it.
    Vector<LoopPasses> loops;
    Vector<History> values;
    Vector<History> variables;

    int order = 0;
    int lastPass = 0;
    int storePass = 0;
    int storeOrder = 0;

    // The last pass that reads memory the kernel also writes.
    int writtenReadPass = 0;

    // Nothing after an if or a loop runs in a pass before its own.
    int firstPassAllowed = 0;
};
} // namespace

Vector<KernelPassItem> scheduleKernelPasses(const ShaderGraph& graph,
                                            const Plan& plan,
                                            const KernelPassOptions& options)
{
    if (!plan.isValid() || !canRunInPasses(graph, plan))
        return {};

    return PassScheduler {graph, plan, options}.schedule();
}
} // namespace eacp::GPU::CpuCompute
