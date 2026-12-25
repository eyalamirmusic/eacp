#include "ParallelRasterizer.h"

#include <eacp/Core/Threads/ParallelFor.h>

#include <algorithm>
#include <cmath>
#include <numeric>

namespace eacp::Canvas
{
namespace
{
constexpr auto bandsPerParticipant = 4;
constexpr auto partsPerParticipant = 4;

// Nanoseconds on one core of an M4 Max.
constexpr auto costOfPiece = 35.0;
constexpr auto costOfRow = 60.0;
constexpr auto costOfPixel = 0.03;
constexpr auto costOfPathElement = 50.0;
constexpr auto costOfPathPixel = 10.0;
constexpr auto costOfThinPixel = 1.0;
constexpr auto costOfEdge = 40.0;
constexpr auto costOfEdgePixel = 7.5;
constexpr auto costOfPlacingPiece = 3.0;

double pathWork(const Path& path)
{
    auto work = 0.0;
    auto last = Point {};

    for (const auto& element: path.getElements())
    {
        if (element.verb == Verb::close)
            continue;

        const auto& to = element.points[0];

        if (element.verb != Verb::move)
            work += costOfPathPixel
                    * (std::abs(to.x - last.x) + std::abs(to.y - last.y));

        work += costOfPathElement;
        last = to;
    }

    return work;
}

double beginWork(const MaskRequest& request)
{
    auto pixels = (double) request.width * request.height;

    return pathWork(request.shape.outline)
           + pixels * (request.shape.thin ? costOfThinPixel : costOfPixel);
}

double rowsWork(const EdgePieces& pieces, const RowRange& rows)
{
    auto pieceCount = pieces.rowStarts[rows.end] - pieces.rowStarts[rows.first];
    auto rowCount = rows.end - rows.first;

    return pieceCount * costOfPiece
           + rowCount * (costOfRow + pieces.width * costOfPixel);
}

double rowsWork(const EdgePieces& pieces)
{
    return pieces.pieces.empty() ? 0.0 : rowsWork(pieces, {0, pieces.height});
}

double edgeWork(const Point& from, const Point& to, double width, double height)
{
    auto rows =
        std::abs(std::clamp(to.y, 0.0, height) - std::clamp(from.y, 0.0, height));

    if (rows == 0.0)
        return costOfEdge;

    auto columns =
        std::abs(std::clamp(to.x, 0.0, width) - std::clamp(from.x, 0.0, width));

    return costOfEdge + costOfEdgePixel * (rows + columns);
}

double edgesWork(const Vector<Polygon>& polygons, double width, double height)
{
    auto work = 0.0;

    for (const auto& polygon: polygons)
    {
        if (polygon.empty())
            continue;

        auto from = polygon.back();

        for (const auto& to: polygon)
        {
            work += edgeWork(from, to, width, height);
            from = to;
        }
    }

    return work;
}

UnfinishedMask beginMask(const MaskRequest& request)
{
    const auto& [shape, rule, width, height] = request;

    if (rule == FillRule::evenOdd)
        return beginRasterize(shape.outline, rule, width, height);

    return beginStrokeCoverage(shape, width, height);
}
} // namespace

ParallelRasterizer::ParallelRasterizer(const ParallelRasterizerOptions& optionsToUse)
    : options(optionsToUse)
{
}

Vector<Mask> ParallelRasterizer::rasterize(const Vector<MaskRequest>& requests)
{
    if (requests.empty())
        return {};

    beginMasks(requests);
    finishMasks();

    auto finished = Vector<Mask> {};
    finished.reserve(masks.size());

    for (auto& mask: masks)
        finished.add(std::move(mask.unfinished.mask));

    masks.clear();
    return finished;
}

const EdgePieces& ParallelRasterizer::piecesOf(const MaskInProgress& mask) const
{
    return mask.isLarge ? largePieces[mask.largeIndex] : mask.ownPieces;
}

int ParallelRasterizer::participantsFor(double work) const
{
    if (std::isnan(work))
        return 1;

    auto most = std::max(options.maxParticipants, 1);

    if (work >= most * options.nanosecondsPerParticipant)
        return most;

    return std::max((int) (work / options.nanosecondsPerParticipant), 1);
}

bool ParallelRasterizer::isWorthSplitting(double work) const
{
    return Threads::parallelParticipantCount(2, participantsFor(work)) > 1;
}

void ParallelRasterizer::createSteppers(int count)
{
    while (steppers.size() < count)
        steppers.createNew();
}

void ParallelRasterizer::beginMasks(const Vector<MaskRequest>& requests)
{
    masks.clear();
    masks.resize(requests.size());

    auto work = 0.0;

    if (requests.size() > 1)
        for (const auto& request: requests)
            work += beginWork(request);

    auto participants = participantsFor(work);
    createSteppers(Threads::parallelParticipantCount(requests.size(), participants));

    auto begin = [&](int index, int participant)
    {
        const auto& [shape, rule, width, height] = requests[index];
        auto& mask = masks[index];
        mask.unfinished = beginMask(requests[index]);
        const auto& polygons = mask.unfinished.polygons;

        if (polygons.empty())
            return;

        mask.isLarge = isWorthSplitting(edgesWork(polygons, width, height));

        if (!mask.isLarge)
            steppers[participant]->build(polygons, width, height, mask.ownPieces);
    };
    Threads::parallelFor(requests.size(), begin, participants);

    buildLargeEdges();
}

void ParallelRasterizer::buildLargeEdges()
{
    auto largeCount = 0;

    for (auto& mask: masks)
        if (mask.isLarge)
            mask.largeIndex = largeCount++;

    if (largeCount == 0)
        return;

    if (largePieces.size() < largeCount)
        largePieces.resize(largeCount);

    auto requests = Vector<EdgeRequest> {};
    requests.reserve(largeCount);

    for (const auto& mask: masks)
        if (mask.isLarge)
            requests.add({mask.unfinished.polygons,
                          mask.unfinished.mask.width,
                          mask.unfinished.mask.height,
                          largePieces[mask.largeIndex]});

    buildEdges(requests);
}

void ParallelRasterizer::buildEdges(const Vector<EdgeRequest>& requests)
{
    auto isFiniteRequest = [](const EdgeRequest& request)
    { return haveFinitePoints(request.polygons); };

    if (std::all_of(requests.begin(), requests.end(), isFiniteRequest))
    {
        buildFiniteEdges(requests);
        return;
    }

    auto polygons = Vector<Vector<Polygon>> {};
    polygons.reserve(requests.size());
    auto finiteRequests = Vector<EdgeRequest> {};
    finiteRequests.reserve(requests.size());

    for (const auto& request: requests)
    {
        polygons.add(finitePolygons(request.polygons));
        finiteRequests.add(
            {polygons.back(), request.width, request.height, request.result});
    }

    buildFiniteEdges(finiteRequests);
}

void ParallelRasterizer::buildFiniteEdges(const Vector<EdgeRequest>& requests)
{
    auto work = 0.0;

    for (const auto& request: requests)
        work += edgesWork(request.polygons, request.width, request.height);

    auto participants = participantsFor(work);
    splitIntoParts(requests, work, participants);
    createSteppers(Threads::parallelParticipantCount(parts.size(), participants));

    for (auto& stepper: steppers)
        stepper->clear();

    auto step = [&](int index, int participant)
    { stepPart(requests[parts[index].request], parts[index], participant); };
    Threads::parallelFor(parts.size(), step, participants);

    layOutRows(requests);

    auto pieceCount = 0;

    for (const auto& part: parts)
        pieceCount += part.endPiece - part.firstPiece;

    auto place = [&](int index, int)
    { placePart(requests[parts[index].request], parts[index]); };
    Threads::parallelFor(
        parts.size(), place, participantsFor(pieceCount * costOfPlacingPiece));
}

void ParallelRasterizer::splitIntoParts(const Vector<EdgeRequest>& requests,
                                        double work,
                                        int participants)
{
    auto partWork = work / (participants * partsPerParticipant);
    auto slotCount = 0;
    parts.clear();

    for (auto r = 0; r < requests.size(); ++r)
    {
        const auto& [polygons, width, height, result] = requests[r];
        auto part = EdgePart {.request = r, .firstSlot = slotCount};
        auto workSoFar = 0.0;

        auto addPart = [&](const EdgePosition& end)
        {
            part.edges.end = end;
            parts.add(part);
            part.edges.first = end;
            part.firstSlot += height;
            workSoFar = 0.0;
        };

        for (auto p = 0; participants > 1 && p < polygons.size(); ++p)
        {
            const auto& polygon = polygons[p];

            for (auto i = 0; i < polygon.size(); ++i)
            {
                const auto& to = polygon[(i + 1) % polygon.size()];
                workSoFar += edgeWork(polygon[i], to, width, height);

                if (workSoFar >= partWork)
                    addPart({p, i + 1});
            }
        }

        addPart({polygons.size(), 0});
        slotCount = part.firstSlot;
    }

    if (rowSlots.size() < slotCount)
        rowSlots.resize(slotCount);
}

void ParallelRasterizer::stepPart(const EdgeRequest& request,
                                  EdgePart& part,
                                  int participant)
{
    auto& stepper = *steppers[participant];
    const auto& pieces = stepper.getPieces();

    part.stepper = participant;
    part.firstPiece = pieces.size();
    stepper.step(request.polygons, part.edges, request.width, request.height);
    part.endPiece = pieces.size();

    auto* counts = rowSlots.data() + part.firstSlot;
    std::fill_n(counts, request.height, 0);
    part.rows = {request.height, 0};

    for (auto i = part.firstPiece; i < part.endPiece; ++i)
    {
        auto row = pieces[i].row();
        ++counts[row];
        part.rows.first = std::min(part.rows.first, row);
        part.rows.end = std::max(part.rows.end, row + 1);
    }
}

void ParallelRasterizer::layOutRows(const Vector<EdgeRequest>& requests)
{
    auto firstPart = 0;

    for (auto r = 0; r < requests.size(); ++r)
    {
        const auto& request = requests[r];
        auto endPart = firstPart;

        while (endPart < parts.size() && parts[endPart].request == r)
            ++endPart;

        auto& starts = request.result.rowStarts;
        starts.assign(request.height + 1, 0);

        for (auto i = firstPart; i < endPart; ++i)
        {
            const auto& part = parts[i];
            const auto* counts = rowSlots.data() + part.firstSlot;

            for (auto row = part.rows.first; row < part.rows.end; ++row)
                starts[row + 1] += counts[row];
        }

        std::partial_sum(starts.begin(), starts.end(), starts.begin());
        nextInRow = starts;

        for (auto i = firstPart; i < endPart; ++i)
        {
            const auto& part = parts[i];
            auto* slots = rowSlots.data() + part.firstSlot;

            for (auto row = part.rows.first; row < part.rows.end; ++row)
            {
                auto count = slots[row];
                slots[row] = nextInRow[row];
                nextInRow[row] += count;
            }
        }

        request.result.width = request.width;
        request.result.height = request.height;
        request.result.pieces.resize(starts.back());
        firstPart = endPart;
    }
}

void ParallelRasterizer::placePart(const EdgeRequest& request, const EdgePart& part)
{
    const auto& pieces = steppers[part.stepper]->getPieces();
    auto* next = rowSlots.data() + part.firstSlot;

    for (auto i = part.firstPiece; i < part.endPiece; ++i)
    {
        const auto& piece = pieces[i];
        request.result.pieces[next[piece.row()]++] = piece;
    }
}

void ParallelRasterizer::finishMasks()
{
    auto work = 0.0;

    for (const auto& mask: masks)
        work += rowsWork(piecesOf(mask));

    auto participants = participantsFor(work);
    splitIntoBands(work, participants);

    if (bands.empty())
        return;

    while (accumulators.size()
           < Threads::parallelParticipantCount(bands.size(), participants))
        accumulators.createNew();

    auto finishBand = [&](int index, int participant)
    {
        const auto& band = bands[index];
        auto& mask = masks[band.mask];
        auto& unfinished = mask.unfinished;
        accumulators[participant]->accumulate(
            piecesOf(mask), unfinished.rule, band.rows, unfinished.mask);
    };
    Threads::parallelFor(bands.size(), finishBand, participants);
}

void ParallelRasterizer::splitIntoBands(double work, int participants)
{
    auto bandWork =
        participants > 1 ? work / (participants * bandsPerParticipant) : work;
    bands.clear();

    for (auto i = 0; i < masks.size(); ++i)
    {
        const auto& pieces = piecesOf(masks[i]);

        if (pieces.pieces.empty())
            continue;

        auto band = Band {.mask = i};

        if (participants > 1)
        {
            for (auto row = 1; row < pieces.height; ++row)
            {
                if (rowsWork(pieces, {band.rows.first, row}) < bandWork)
                    continue;

                band.rows.end = row;
                bands.add(band);
                band.rows.first = row;
            }
        }

        band.rows.end = pieces.height;
        bands.add(band);
    }
}
} // namespace eacp::Canvas
