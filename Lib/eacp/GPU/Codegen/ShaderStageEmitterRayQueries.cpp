#include "ShaderStageEmitter.h"

#include <eacp/Core/Utils/Format.h>

#include <cassert>

// The inline ray query (RayQuery.h) in the three dialects that have one. A
// query is an object declared where its statement stands, started with the
// ray, and stepped until the traversal ends; the candidate block runs inside
// that loop for every non-opaque triangle, and the committed hit is read from
// the object afterwards. Every backend sees triangles counter-clockwise from
// the ray's origin as front-facing: D3D12 and Vulkan through the instance
// flags their builds write, Metal through the winding set here. Metal names
// the winding as seen down the ray, the other way round, so measured on
// hardware, winding::clockwise is the one that gives that convention.

namespace eacp::GPU::ShaderEmission
{
namespace
{
std::string getRayQueryName(int query)
{
    return Strings::format("rq{}", query);
}

struct RayQueryFieldSpelling
{
    RayQueryField field;
    std::string_view metalCommitted;
    std::string_view metalCandidate;
    std::string_view hlslCommitted;
    std::string_view hlslCandidate;
    std::string_view glsl;
};

// GLSL's index queries answer an int; the graph reads a UInt.
constexpr auto rayQueryFieldSpellings = Array<RayQueryFieldSpelling, 6> {{
    {RayQueryField::Distance,
     "get_committed_distance",
     "get_candidate_triangle_distance",
     "CommittedRayT",
     "CandidateTriangleRayT",
     "rayQueryGetIntersectionTEXT"},
    {RayQueryField::Barycentrics,
     "get_committed_triangle_barycentric_coord",
     "get_candidate_triangle_barycentric_coord",
     "CommittedTriangleBarycentrics",
     "CandidateTriangleBarycentrics",
     "rayQueryGetIntersectionBarycentricsEXT"},
    {RayQueryField::PrimitiveIndex,
     "get_committed_primitive_id",
     "get_candidate_primitive_id",
     "CommittedPrimitiveIndex",
     "CandidatePrimitiveIndex",
     "rayQueryGetIntersectionPrimitiveIndexEXT"},
    {RayQueryField::GeometryIndex,
     "get_committed_geometry_id",
     "get_candidate_geometry_id",
     "CommittedGeometryIndex",
     "CandidateGeometryIndex",
     "rayQueryGetIntersectionGeometryIndexEXT"},
    {RayQueryField::InstanceId,
     "get_committed_user_instance_id",
     "get_candidate_user_instance_id",
     "CommittedInstanceID",
     "CandidateInstanceID",
     "rayQueryGetIntersectionInstanceCustomIndexEXT"},
    {RayQueryField::FrontFace,
     "is_committed_triangle_front_facing",
     "is_candidate_triangle_front_facing",
     "CommittedTriangleFrontFace",
     "CandidateTriangleFrontFace",
     "rayQueryGetIntersectionFrontFaceEXT"},
}};

const RayQueryFieldSpelling& findRayQueryFieldSpelling(RayQueryField field)
{
    for (const auto& spelling: rayQueryFieldSpellings)
        if (spelling.field == field)
            return spelling;

    return rayQueryFieldSpellings[0];
}

bool isGlslIntegerQuery(RayQueryField field)
{
    return field == RayQueryField::PrimitiveIndex
           || field == RayQueryField::GeometryIndex
           || field == RayQueryField::InstanceId;
}

std::string printCommittedHit(Backend backend, const std::string& query)
{
    if (backend == Backend::Metal)
        return Strings::format(
            "({}.get_committed_intersection_type() == intersection_type::triangle)",
            query);

    if (backend == Backend::DirectX)
        return Strings::format("({}.CommittedStatus() == COMMITTED_TRIANGLE_HIT)",
                               query);

    return Strings::format("(rayQueryGetIntersectionTypeEXT({}, true) == "
                           "gl_RayQueryCommittedIntersectionTriangleEXT)",
                           query);
}

std::string printCandidateIsTriangle(Backend backend, const std::string& query)
{
    if (backend == Backend::Metal)
        return Strings::format(
            "{}.get_candidate_intersection_type() == intersection_type::triangle",
            query);

    if (backend == Backend::DirectX)
        return Strings::format("{}.CandidateType() == CANDIDATE_NON_OPAQUE_TRIANGLE",
                               query);

    return Strings::format("rayQueryGetIntersectionTypeEXT({}, false) == "
                           "gl_RayQueryCandidateIntersectionTriangleEXT",
                           query);
}

std::string printTraversalStep(Backend backend, const std::string& query)
{
    if (backend == Backend::Metal)
        return query + ".next()";

    if (backend == Backend::DirectX)
        return query + ".Proceed()";

    return Strings::format("rayQueryProceedEXT({})", query);
}

std::string joinRayFlags(const Vector<std::string_view>& flags,
                         std::string_view none)
{
    auto joined = std::string {};

    for (auto flag: flags)
        joined += (joined.empty() ? "" : " | ") + std::string(flag);

    return joined.empty() ? std::string(none) : joined;
}

// A query with no candidate block forces every triangle opaque; one with a
// block leaves each run's own opacity in place, so only the non-opaque ones
// reach it. Metal's force_opacity says the same below.
std::string printHlslRayFlags(const RayQueryDeclaration& declaration)
{
    auto flags = Vector<std::string_view> {};

    if (!declaration.hasCandidates)
        flags.add("RAY_FLAG_FORCE_OPAQUE");

    if (declaration.acceptFirstHit)
        flags.add("RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH");

    if (declaration.cullBackFaces)
        flags.add("RAY_FLAG_CULL_BACK_FACING_TRIANGLES");

    return joinRayFlags(flags, "RAY_FLAG_NONE");
}

std::string printGlslRayFlags(const RayQueryDeclaration& declaration)
{
    auto flags = Vector<std::string_view> {};

    if (!declaration.hasCandidates)
        flags.add("gl_RayFlagsOpaqueEXT");

    if (declaration.acceptFirstHit)
        flags.add("gl_RayFlagsTerminateOnFirstHitEXT");

    if (declaration.cullBackFaces)
        flags.add("gl_RayFlagsCullBackFacingTrianglesEXT");

    return joinRayFlags(flags, "gl_RayFlagsNoneEXT");
}

struct PrintedRay
{
    std::string structure;
    std::string origin;
    std::string direction;
    std::string tMin;
    std::string tMax;
    std::string mask;
};

std::string printMetalRayQueryStart(const RayQueryDeclaration& declaration,
                                    const std::string& query,
                                    const PrintedRay& ray,
                                    const std::string& indent)
{
    auto parameters = Strings::format("{}Params", query);

    auto source = Strings::format(
        "{0}intersection_query<triangle_data, instancing> {1};\n"
        "{0}intersection_params {2};\n"
        "{0}{2}.set_triangle_front_facing_winding(winding::clockwise);\n",
        indent,
        query,
        parameters);

    if (!declaration.hasCandidates)
        source += Strings::format(
            "{}{}.force_opacity(forced_opacity::opaque);\n", indent, parameters);

    if (declaration.acceptFirstHit)
        source += Strings::format(
            "{}{}.accept_any_intersection(true);\n", indent, parameters);

    if (declaration.cullBackFaces)
        source += Strings::format(
            "{}{}.set_triangle_cull_mode(triangle_cull_mode::back);\n",
            indent,
            parameters);

    return source
           + Strings::format("{}{}.reset(ray({}, {}, {}, {}), {}, {}, {});\n",
                             indent,
                             query,
                             ray.origin,
                             ray.direction,
                             ray.tMin,
                             ray.tMax,
                             ray.structure,
                             ray.mask,
                             parameters);
}

std::string printHlslRayQueryStart(const RayQueryDeclaration& declaration,
                                   const std::string& query,
                                   const PrintedRay& ray,
                                   const std::string& indent)
{
    auto description = Strings::format("{}Ray", query);

    return Strings::format("{0}RayQuery<{1}> {2};\n"
                           "{0}RayDesc {3};\n"
                           "{0}{3}.Origin = {4};\n"
                           "{0}{3}.TMin = {5};\n"
                           "{0}{3}.Direction = {6};\n"
                           "{0}{3}.TMax = {7};\n"
                           "{0}{2}.TraceRayInline({8}, RAY_FLAG_NONE, {9}, {3});\n",
                           indent,
                           printHlslRayFlags(declaration),
                           query,
                           description,
                           ray.origin,
                           ray.tMin,
                           ray.direction,
                           ray.tMax,
                           ray.structure,
                           ray.mask);
}

std::string printGlslRayQueryStart(const RayQueryDeclaration& declaration,
                                   const std::string& query,
                                   const PrintedRay& ray,
                                   const std::string& indent)
{
    return Strings::format(
        "{0}rayQueryEXT {1};\n"
        "{0}rayQueryInitializeEXT({1}, {2}, {3}, {4}, {5}, {6}, {7}, {8});\n",
        indent,
        query,
        ray.structure,
        printGlslRayFlags(declaration),
        ray.mask,
        ray.origin,
        ray.tMin,
        ray.direction,
        ray.tMax);
}
} // namespace

std::string StageEmitter::emitRayQuery(const Statement& statement,
                                       StatementScope& scope)
{
    assert(!isWgsl() && "eacp: WebGPU has no ray queries");

    auto source = defineLocalsInScope({statement.value,
                                       statement.index,
                                       statement.indexY,
                                       statement.layer,
                                       statement.compare},
                                      scope);
    source += printRayQueryStart(statement, scope.indent);

    // Whatever the candidate block assigns, a name bound before it for
    // something reading that is no longer the value inside it.
    dropStaleLocals(statement, scope.open);

    return source + printRayQueryTraversal(statement, scope.indent);
}

std::string StageEmitter::printRayQueryStart(const Statement& statement,
                                             const std::string& indent) const
{
    const auto& declaration = getGraph().rayQuery(statement.slot);
    const auto query = getRayQueryName(statement.slot);

    const auto ray = PrintedRay {printer.printReference(statement.stride),
                                 printer.printReference(statement.value),
                                 printer.printReference(statement.index),
                                 printer.printReference(statement.indexY),
                                 printer.printReference(statement.layer),
                                 printer.printReference(statement.compare)};

    if (isMetal())
        return printMetalRayQueryStart(declaration, query, ray, indent);

    if (printer.backend == Backend::DirectX)
        return printHlslRayQueryStart(declaration, query, ray, indent);

    return printGlslRayQueryStart(declaration, query, ray, indent);
}

// Stepped to its end whether or not it has a candidate block: a traversal
// with only opaque triangles ends on its first step.
std::string StageEmitter::printRayQueryTraversal(const Statement& statement,
                                                 const std::string& indent)
{
    const auto query = getRayQueryName(statement.slot);
    const auto inner = indent + "    ";

    auto source = Strings::format("{}while ({})\n{}{{\n",
                                  indent,
                                  printTraversalStep(printer.backend, query),
                                  indent);

    if (statement.body >= 0)
    {
        source += Strings::format(
            "{}if ({})\n", inner, printCandidateIsTriangle(printer.backend, query));
        source += printBody(statement.body, inner);
    }

    return source + indent + "}\n";
}

std::string StageEmitter::emitRayQueryCommit(const Statement& statement,
                                             StatementScope& scope)
{
    const auto query = getRayQueryName(statement.slot);

    if (isMetal())
        return Strings::format(
            "{}{}.commit_triangle_intersection();\n", scope.indent, query);

    if (printer.backend == Backend::DirectX)
        return Strings::format(
            "{}{}.CommitNonOpaqueTriangleHit();\n", scope.indent, query);

    return Strings::format(
        "{}rayQueryConfirmIntersectionEXT({});\n", scope.indent, query);
}

// Under the name every storage slot is declared with, its type the structure's.
std::string ExprPrinter::printAccelerationStructure(const Expr& expr) const
{
    return Strings::format("buffer{}", expr.index);
}

std::string ExprPrinter::printRayQueryField(const Expr& expr) const
{
    const auto query = getRayQueryName(expr.index);
    const auto field = static_cast<RayQueryField>(expr.member);
    const auto candidate = expr.text == "candidate";

    if (field == RayQueryField::Hit)
        return printCommittedHit(backend, query);

    const auto& spelling = findRayQueryFieldSpelling(field);

    if (backend == Backend::Metal)
        return Strings::format("{}.{}()",
                               query,
                               candidate ? spelling.metalCandidate
                                         : spelling.metalCommitted);

    if (backend == Backend::DirectX)
        return Strings::format("{}.{}()",
                               query,
                               candidate ? spelling.hlslCandidate
                                         : spelling.hlslCommitted);

    auto read = Strings::format(
        "{}({}, {})", spelling.glsl, query, candidate ? "false" : "true");

    return isGlslIntegerQuery(field) ? Strings::format("uint({})", read) : read;
}
} // namespace eacp::GPU::ShaderEmission
