#include "RayQueryFallbackLayout.h"
#include "ShaderValue.h"

// The compute fallback of an inline ray query (RayQuery.h): every RayQuery
// statement becomes a walk, recorded in the graph's own statements, of the
// records RayQueryFallbackLayout.h describes, read from the storage buffer the
// acceleration structure's slot becomes. The walk is two nested loops over one
// node index each - the top level, then the bottom level of an instance whose
// mask the ray shares - following each node's first child when the ray meets
// its box and its escape link otherwise, so it needs no stack and no private
// array, and fits WebGPU's limits as any kernel does.
//
// What the query's committed and candidate fields read become variables the
// walk assigns, so every node that read them reads those instead; the
// candidate block is spliced into the walk where a non-opaque triangle is met,
// and its commit sets a flag the walk acts on. Triangles are tested in their
// instance's object space with Moller-Trumbore, a positive determinant being a
// triangle counter-clockwise from the ray's origin, eacp's front face.

namespace eacp::GPU
{
namespace
{
constexpr auto smallestComponent = 1.0e-20f;

// How far a box's far slab is pushed out, relative to its distance, so
// rounding in the slab test never rejects a box the ray touches at its edge:
// 2 * gamma(3) in Ize's robust traversal, rounded up.
constexpr auto farSlabSlack = 4.0e-7f;

template <typename Handle>
Handle handleOf(ShaderGraph& graph, int node)
{
    auto handle = Handle {};
    handle.graph = &graph;
    handle.node = node;
    return handle;
}

struct BoxRay
{
    Float3 origin;
    Float3 inverse;
};

struct Box
{
    Float3 low;
    Float3 high;
};
} // namespace

class RayQueryLowering
{
public:
    explicit RayQueryLowering(ShaderGraph& graphToEdit)
        : graph(graphToEdit)
    {
    }

    void run()
    {
        lowerBlock(ShaderGraph::rootBlock, false);

        if (graph.vertexRootBlock >= 0)
            lowerBlock(graph.vertexRootBlock, true);

        for (auto& marked: graph.accelerationSlots)
            marked = char {0};

        graph.rayQueryList.clear();
    }

private:
    struct Committed
    {
        int hit = -1;
        int distance = -1;
        int barycentrics = -1;
        int primitive = -1;
        int geometry = -1;
        int instance = -1;
        int frontFace = -1;
    };

    void lowerBlock(int block, bool vertexStage)
    {
        auto original = graph.blocks[block].statements;
        auto rewritten = Vector<int> {};

        for (auto index: original)
        {
            auto statement = graph.statementList[index];

            for (auto body:
                 {statement.body, statement.elseBody, statement.continuing})
                if (body >= 0)
                    lowerBlock(body, vertexStage);

            if (statement.kind != StatementKind::RayQuery)
            {
                rewritten.add(index);
                continue;
            }

            for (auto lowered: lowerQuery(statement, vertexStage))
                rewritten.add(lowered);
        }

        graph.blocks[block].statements = rewritten;
    }

    Vector<int> lowerQuery(const Statement& statement, bool vertexStage)
    {
        const auto wasVertexStage = graph.recordingVertexStage;
        graph.recordingVertexStage = vertexStage;

        auto scratch = graph.pushBlock();
        recordWalk(statement);
        graph.popBlock();

        graph.recordingVertexStage = wasVertexStage;

        auto statements = graph.blocks[scratch].statements;
        graph.blocks[scratch].statements.clear();
        return statements;
    }

    // Control flow on the graph directly, as ShaderBuilder records it.
    template <typename Body>
    void ifThen(const Bool& condition, Body&& body)
    {
        auto block = graph.pushBlock();
        body();
        graph.popBlock();
        graph.addIf(condition.node, block, -1);
    }

    template <typename Then, typename Else>
    void ifThen(const Bool& condition, Then&& whenTrue, Else&& whenFalse)
    {
        auto thenBlock = graph.pushBlock();
        whenTrue();
        graph.popBlock();

        auto elseBlock = graph.pushBlock();
        whenFalse();
        graph.popBlock();

        graph.addIf(condition.node, thenBlock, elseBlock);
    }

    template <typename Body>
    void loop(const Bool& condition, Body&& body)
    {
        auto block = graph.pushBlock(BlockRole::LoopBody);
        body();
        graph.popBlock();
        graph.addLoop(condition.node, block);
    }

    template <typename T>
    Var<T> var(const T& initial)
    {
        return {graph, ValueTypeOf<T>::value, initial.node};
    }

    Var<UInt> var(unsigned initial)
    {
        return {graph, ValueType::UInt, graph.addUIntConstant(initial)};
    }

    Var<Float> var(float initial)
    {
        return {graph, ValueType::Float, graph.addConstant(initial)};
    }

    Var<Bool> var(bool initial)
    {
        return {graph, ValueType::Bool, graph.addBoolConstant(initial)};
    }

    UInt literal(unsigned value)
    {
        return handleOf<UInt>(graph, graph.addUIntConstant(value));
    }

    Float literal(float value)
    {
        return handleOf<Float>(graph, graph.addConstant(value));
    }

    static Float safeComponent(const Float& value)
    {
        auto magnitude = max(abs(value), smallestComponent);
        return select(value < 0.f, -magnitude, magnitude);
    }

    static Float3 inverseOf(const Float3& direction)
    {
        return 1.f
               / float3(safeComponent(direction.x()),
                        safeComponent(direction.y()),
                        safeComponent(direction.z()));
    }

    static Float largestOf(const Float3& value)
    {
        return max(max(value.x(), value.y()), value.z());
    }

    static Float smallestOf(const Float3& value)
    {
        return min(min(value.x(), value.y()), value.z());
    }

    static Bool meetsBox(const Box& box,
                         const BoxRay& ray,
                         const Float& tMin,
                         const Float& tMax)
    {
        auto t0 = (box.low - ray.origin) * ray.inverse;
        auto t1 = (box.high - ray.origin) * ray.inverse;
        auto farSlab = smallestOf(max(t0, t1));
        auto nearT = max(largestOf(min(t0, t1)), tMin);
        auto farT = min(farSlab + abs(farSlab) * farSlabSlack, tMax);
        return nearT <= farT;
    }

    Box boxOf(const UInt4& low, const UInt4& high)
    {
        return {asFloat(low.xyz()), asFloat(high.xyz())};
    }

    static Float3 transformedPoint(const Float4& row0,
                                   const Float4& row1,
                                   const Float4& row2,
                                   const Float3& point)
    {
        return float3(dot(row0.xyz(), point) + row0.w(),
                      dot(row1.xyz(), point) + row1.w(),
                      dot(row2.xyz(), point) + row2.w());
    }

    static Float3 transformedDirection(const Float4& row0,
                                       const Float4& row1,
                                       const Float4& row2,
                                       const Float3& direction)
    {
        return float3(dot(row0.xyz(), direction),
                      dot(row1.xyz(), direction),
                      dot(row2.xyz(), direction));
    }

    void recordWalk(const Statement& statement)
    {
        using namespace RayQueryFallback;

        const auto query = statement.slot;
        const auto declaration = graph.rayQuery(query);
        const auto candidates = statement.body;
        auto scene = UIntInputBuffer {};
        scene.graph = &graph;
        scene.slot = graph.expr(statement.stride).index;

        auto origin = var(handleOf<Float3>(graph, statement.value));
        auto direction = var(handleOf<Float3>(graph, statement.index));
        auto tMin = var(handleOf<Float>(graph, statement.indexY));
        auto tMax = var(handleOf<Float>(graph, statement.layer));
        auto rayMask = var(handleOf<UInt>(graph, statement.compare) & 0xffu);

        auto hit = var(false);
        auto distance = var(tMax.get());
        auto barycentrics = var(float2(literal(0.f), 0.f));
        auto primitive = var(0u);
        auto geometry = var(0u);
        auto instance = var(0u);
        auto frontFace = var(false);

        auto candidateDistance = var(0.f);
        auto candidateBarycentrics = var(float2(literal(0.f), 0.f));
        auto candidatePrimitive = var(0u);
        auto candidateGeometry = var(0u);
        auto candidateInstance = var(0u);
        auto candidateFrontFace = var(false);
        auto commitRequested = var(false);

        auto finished = var(false);

        readFieldsFrom(query,
                       {hit.slot,
                        distance.slot,
                        barycentrics.slot,
                        primitive.slot,
                        geometry.slot,
                        instance.slot,
                        frontFace.slot},
                       {-1,
                        candidateDistance.slot,
                        candidateBarycentrics.slot,
                        candidatePrimitive.slot,
                        candidateGeometry.slot,
                        candidateInstance.slot,
                        candidateFrontFace.slot});

        if (candidates >= 0)
            turnCommitsIntoFlag(candidates, query, commitRequested.slot);

        auto header = var(scene.read4(0u));
        auto lastRecord = var(header.get().w());

        auto readRecord = [&](const UInt& index)
        { return scene.read4(min(index, lastRecord.get())); };

        auto worldRay = BoxRay {origin.get(), inverseOf(direction.get())};
        auto worldInverse = var(worldRay.inverse);
        auto node =
            var(select(header.get().x() > 0u, literal(0u), literal(endLink)));

        auto searching = [&](const Var<UInt>& at)
        { return at.get() != endLink && !finished.get(); };

        auto commit = [&](const Float& t,
                          const Float2& uv,
                          const UInt& triangle,
                          const UInt& run,
                          const UInt& id,
                          const Bool& front)
        {
            hit = true;
            distance = t;
            barycentrics = uv;
            primitive = triangle;
            geometry = run;
            instance = id;
            frontFace = front;

            if (declaration.acceptFirstHit)
                finished = true;
        };

        auto testTriangle = [&](const UInt& first,
                                const Float3& localOrigin,
                                const Float3& localDirection,
                                const UInt& id)
        {
            auto record0 = var(readRecord(first));
            auto record1 = var(readRecord(first + 1u));
            auto record2 = var(readRecord(first + 2u));

            auto v0 = asFloat(record0.get().xyz());
            auto edge1 = asFloat(record1.get().xyz()) - v0;
            auto edge2 = asFloat(record2.get().xyz()) - v0;
            auto p = cross(localDirection, edge2);
            auto determinant = var(dot(edge1, p));
            auto usable = determinant.get() != 0.f;
            auto inverse = 1.f / select(usable, determinant.get(), literal(1.f));
            auto s = localOrigin - v0;
            auto q = cross(s, edge1);
            auto u = var(dot(s, p) * inverse);
            auto v = var(dot(localDirection, q) * inverse);
            auto t = var(dot(edge2, q) * inverse);
            auto front = var(determinant.get() > 0.f);

            auto closer = t.get() < distance.get()
                          || (!hit.get() && t.get() <= distance.get());
            auto inside = usable && u.get() >= 0.f && v.get() >= 0.f
                          && u.get() + v.get() <= 1.f && t.get() >= tMin.get()
                          && closer;

            if (declaration.cullBackFaces)
                inside = inside && front.get();

            auto commitThis = [&]
            {
                commit(t.get(),
                       float2(u.get(), v.get()),
                       record0.get().w(),
                       record1.get().w(),
                       id,
                       front.get());
            };

            auto decide = [&]
            {
                candidateDistance = t.get();
                candidateBarycentrics = float2(u.get(), v.get());
                candidatePrimitive = record0.get().w();
                candidateGeometry = record1.get().w();
                candidateInstance = id;
                candidateFrontFace = front.get();
                commitRequested = false;

                spliceBlock(candidates);

                ifThen(commitRequested.get(),
                       [&]
                       {
                           commit(candidateDistance.get(),
                                  candidateBarycentrics.get(),
                                  candidatePrimitive.get(),
                                  candidateGeometry.get(),
                                  candidateInstance.get(),
                                  candidateFrontFace.get());
                       });
            };

            auto take = [&]
            {
                if (candidates < 0)
                {
                    commitThis();
                    return;
                }

                ifThen((record2.get().w() & opaqueFlag) != 0u, commitThis, decide);
            };

            ifThen(inside, take);
        };

        auto walkBottomLevel = [&](const UInt& instanceRecord)
        {
            auto row0 = var(asFloat(readRecord(instanceRecord)));
            auto row1 = var(asFloat(readRecord(instanceRecord + 1u)));
            auto row2 = var(asFloat(readRecord(instanceRecord + 2u)));
            auto meta = var(readRecord(instanceRecord + 3u));

            auto walk = [&]
            {
                auto localOrigin = var(transformedPoint(
                    row0.get(), row1.get(), row2.get(), origin.get()));
                auto localDirection = var(transformedDirection(
                    row0.get(), row1.get(), row2.get(), direction.get()));
                auto localInverse = var(inverseOf(localDirection.get()));
                auto bottom = var(0u);

                auto step = [&]
                {
                    auto at = var(meta.get().x() + bottom.get() * 2u);
                    auto low = var(readRecord(at.get()));
                    auto high = var(readRecord(at.get() + 1u));
                    auto next = var(high.get().w());

                    auto meets = meetsBox(boxOf(low.get(), high.get()),
                                          {localOrigin.get(), localInverse.get()},
                                          tMin.get(),
                                          distance.get());

                    auto visit = [&]
                    {
                        auto link = low.get().w();

                        auto leaf = [&]
                        {
                            auto triangle = link & ~leafFlag;
                            testTriangle(meta.get().y() + triangle * 3u,
                                         localOrigin.get(),
                                         localDirection.get(),
                                         meta.get().z());
                        };

                        auto descend = [&] { next = link; };

                        ifThen((link & leafFlag) != 0u, leaf, descend);
                    };

                    ifThen(meets, visit);
                    bottom = next.get();
                };

                loop(searching(bottom), step);
            };

            ifThen((meta.get().w() & rayMask.get()) != 0u, walk);
        };

        auto step = [&]
        {
            auto at = var(header.get().y() + node.get() * 2u);
            auto low = var(readRecord(at.get()));
            auto high = var(readRecord(at.get() + 1u));
            auto next = var(high.get().w());

            auto meets = meetsBox(boxOf(low.get(), high.get()),
                                  {origin.get(), worldInverse.get()},
                                  tMin.get(),
                                  distance.get());

            auto visit = [&]
            {
                auto link = low.get().w();

                auto leaf = [&]
                {
                    auto which = link & ~leafFlag;
                    walkBottomLevel(header.get().z() + which * 4u);
                };

                auto descend = [&] { next = link; };

                ifThen((link & leafFlag) != 0u, leaf, descend);
            };

            ifThen(meets, visit);
            node = next.get();
        };

        loop(searching(node), step);
    }

    // The fields a query's nodes read, made reads of the walk's variables.
    void readFieldsFrom(int query,
                        const Committed& committed,
                        const Committed& candidate)
    {
        for (auto& expr: graph.nodes)
        {
            if (expr.kind != ExprKind::RayQueryField || expr.index != query)
                continue;

            const auto field = static_cast<RayQueryField>(expr.member);
            const auto& source = expr.text == "candidate" ? candidate : committed;

            expr.kind = ExprKind::VarRead;
            expr.index = slotOf(source, field);
            expr.member = -1;
            expr.text.clear();
            expr.args.clear();
        }
    }

    static int slotOf(const Committed& slots, RayQueryField field)
    {
        switch (field)
        {
            case RayQueryField::Hit:
                return slots.hit;
            case RayQueryField::Distance:
                return slots.distance;
            case RayQueryField::Barycentrics:
                return slots.barycentrics;
            case RayQueryField::PrimitiveIndex:
                return slots.primitive;
            case RayQueryField::GeometryIndex:
                return slots.geometry;
            case RayQueryField::InstanceId:
                return slots.instance;
            case RayQueryField::FrontFace:
                return slots.frontFace;
        }

        return slots.hit;
    }

    void turnCommitsIntoFlag(int block, int query, int flag)
    {
        graph.blocks[block].role = BlockRole::Plain;
        auto statements = graph.blocks[block].statements;

        for (auto index: statements)
        {
            auto statement = graph.statementList[index];

            for (auto body:
                 {statement.body, statement.elseBody, statement.continuing})
                if (body >= 0)
                    turnCommitsIntoFlag(body, query, flag);

            if (statement.kind != StatementKind::RayQueryCommit
                || statement.slot != query)
                continue;

            auto assign = Statement {StatementKind::Assign};
            assign.slot = flag;
            assign.value = graph.addBoolConstant(true);
            graph.statementList[index] = assign;
        }
    }

    // The candidate block's statements, run where the walk stands.
    void spliceBlock(int block)
    {
        auto statements = graph.blocks[block].statements;
        auto open = graph.openBlocks.back();

        for (auto index: statements)
            graph.blocks[open].statements.add(index);
    }

    ShaderGraph& graph;
};

ShaderGraph ShaderGraph::withRayQueriesLowered() const
{
    auto lowered = *this;

    if (usesRayQueries())
        RayQueryLowering {lowered}.run();

    return lowered;
}
} // namespace eacp::GPU
