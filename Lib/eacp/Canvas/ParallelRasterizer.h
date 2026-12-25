#pragma once

#include "Rasterizer.h"
#include "Stroke.h"

#include <eacp/Core/Utils/Containers.h>

namespace eacp::Canvas
{
// The even-odd fill of shape.outline, or strokeCoverage of shape.
struct MaskRequest
{
    const DeviceStroke& shape;
    FillRule rule = FillRule::nonZero;
    int width = 0;
    int height = 0;
};

// buildEdgePieces of the polygons, put in result.
struct EdgeRequest
{
    const Vector<Polygon>& polygons;
    int width = 0;
    int height = 0;
    EdgePieces& result;
};

struct ParallelRasterizerOptions
{
    // The calling thread and those that may help it.
    int maxParticipants = 8;

    // Each participant is worth at least this much estimated work; 0 always
    // uses them all.
    double nanosecondsPerParticipant = 20'000.0;
};

// Rasterizes masks on the calling thread and the shared ThreadPool, giving the
// same pixels whatever the options. One call at a time.
class ParallelRasterizer
{
public:
    ParallelRasterizer() = default;
    explicit ParallelRasterizer(const ParallelRasterizerOptions& optionsToUse);

    // The masks in the order of their requests.
    Vector<Mask> rasterize(const Vector<MaskRequest>& requests);

    // Splits a request's edges between threads when that is worth it.
    void buildEdges(const Vector<EdgeRequest>& requests);

private:
    struct MaskInProgress
    {
        UnfinishedMask unfinished {};
        EdgePieces ownPieces {};
        bool isLarge = false;
        int largeIndex = 0;
    };

    // Some consecutive edges of one request, and where their pieces are among
    // those of the stepper that made them.
    struct EdgePart
    {
        int request = 0;
        EdgeRange edges {};
        int stepper = 0;
        int firstPiece = 0;
        int endPiece = 0;
        RowRange rows {};
        int firstSlot = 0;
    };

    struct Band
    {
        int mask = 0;
        RowRange rows {};
    };

    void beginMasks(const Vector<MaskRequest>& requests);
    void buildLargeEdges();
    void buildFiniteEdges(const Vector<EdgeRequest>& requests);
    void finishMasks();

    void splitIntoParts(const Vector<EdgeRequest>& requests,
                        double work,
                        int participants);
    void stepPart(const EdgeRequest& request, EdgePart& part, int participant);
    void layOutRows(const Vector<EdgeRequest>& requests);
    void placePart(const EdgeRequest& request, const EdgePart& part);

    void splitIntoBands(double work, int participants);
    const EdgePieces& piecesOf(const MaskInProgress& mask) const;
    int participantsFor(double work) const;
    bool isWorthSplitting(double work) const;
    void createSteppers(int count);

    ParallelRasterizerOptions options;
    Vector<MaskInProgress> masks;
    Vector<EdgePieces> largePieces;
    OwnedVector<EdgeStepper> steppers;
    Vector<EdgePart> parts;

    // One slot for each row of each part: its piece count there, then where its
    // next piece there goes.
    Vector<int> rowSlots;
    Vector<int> nextInRow;

    Vector<Band> bands;
    OwnedVector<CoverageAccumulator> accumulators;
};
} // namespace eacp::Canvas
