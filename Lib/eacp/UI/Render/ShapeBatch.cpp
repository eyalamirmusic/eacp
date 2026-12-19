#include "ShapeBatch.h"

#include "DrawList.h"
#include "GradientRamps.h"
#include "GradientShader.h"

#include <eacp/GPU/Buffer/RetainedInstances.h>
#include <eacp/GPU/Codegen/ShaderProgram.h>
#include <eacp/GPUWidgets/View/ClipCoverage.h>

#include <algorithm>
#include <cassert>
#include <cmath>
#include <memory>
#include <unordered_map>

namespace eacp::UI
{
namespace
{
struct ShapeVertex
{
    float corner[2];
};

constexpr ShapeVertex shapeUnitQuad[] = {
    {{0.f, 0.f}},
    {{1.f, 0.f}},
    {{1.f, 1.f}},
    {{0.f, 0.f}},
    {{1.f, 1.f}},
    {{0.f, 1.f}},
};

constexpr auto float4sPerShape = (unsigned) (sizeof(ShapeInstance) / 16);

struct TransformRecord
{
    float linear[4];
    float offset[4];
};

TransformRecord recordOf(const GPUWidgets::AffineTransform& transform)
{
    return {{transform.a, transform.b, transform.c, transform.d},
            {transform.tx, transform.ty, 0.f, 0.f}};
}

std::uint64_t mixKey(std::uint64_t hash, std::uint64_t value)
{
    hash ^= value + 0x9e3779b97f4a7c15ull + (hash << 6) + (hash >> 2);
    return hash;
}
} // namespace

struct ShapeBatch::Program final : GPU::ShaderProgram
{
    explicit Program(bool pullsRecordsToUse)
        : pullsRecords(pullsRecordsToUse)
    {
        maskAtlas.sampling = {GPU::TextureFilter::Nearest,
                              GPU::TextureAddressMode::Clamp};

        gradientRamps.sampling = {GPU::TextureFilter::Linear,
                                  GPU::TextureAddressMode::Clamp};
        compile();
    }

    struct Record
    {
        GPU::Float2 origin;
        GPU::Float2 edgeX;
        GPU::Float2 edgeY;
        GPU::Float2 halfSize;
        GPU::Float2 halfExtent;
        GPU::Float slot;
        GPU::Float minimumSize;
        GPU::Float4 color;
        GPU::Float4 radii;
        GPU::Float4 borders;
        GPU::Float4 gradient;
        GPU::Float4 gradientRamp;
        GPU::Float4 mask;
        GPU::Float4 flags;
        GPU::Float4 caster;
    };

    Record instancedRecord()
    {
        auto origin = instanceInput(&ShapeInstance::origin, 1);
        auto edgeX = instanceInput(&ShapeInstance::edgeX, 1);
        auto edgeY = instanceInput(&ShapeInstance::edgeY, 1);
        auto halfSize = instanceInput(&ShapeInstance::halfSize, 1);
        auto halfExtent = instanceInput(&ShapeInstance::halfExtent, 1);
        auto color = instanceInput(&ShapeInstance::color, 1);
        auto radii = instanceInput(&ShapeInstance::radii, 1);
        auto borders = instanceInput(&ShapeInstance::borders, 1);
        auto mask = instanceInput(&ShapeInstance::mask, 1);
        auto gradient = instanceInput(&ShapeInstance::gradient, 1);
        auto gradientRamp = instanceInput(&ShapeInstance::gradientRamp, 1);
        auto flags = instanceInput(&ShapeInstance::flags, 1);
        auto caster = instanceInput(&ShapeInstance::caster, 1);
        auto space = instanceInput(&ShapeInstance::space, 1);

        return {origin,
                edgeX,
                edgeY,
                halfSize,
                halfExtent,
                space.x(),
                space.y(),
                color,
                radii,
                borders,
                gradient,
                gradientRamp,
                mask,
                flags,
                caster};
    }

    Record pulledRecord()
    {
        auto index = order[orderBase + instanceId()];
        auto first = index * float4sPerShape;
        auto at = [&](unsigned field) { return records.read4(first + field); };

        auto boxOrigin = at(0);
        auto boxEdge = at(1);
        auto boxExtent = at(2);

        return {boxOrigin.xy(),
                boxOrigin.zw(),
                boxEdge.xy(),
                boxEdge.zw(),
                boxExtent.xy(),
                boxExtent.z(),
                boxExtent.w(),
                at(3),
                at(4),
                at(5),
                at(6),
                at(7),
                at(8),
                at(9),
                at(10)};
    }

    void define() override
    {
        auto corner = vertexInput(&ShapeVertex::corner);
        auto shape = pullsRecords ? pulledRecord() : instancedRecord();

        auto slot = GPU::toUInt(shape.slot) * 2u;
        auto model = transforms.read4(slot);
        auto modelOffset = transforms.read4(slot + 1u);

        auto viewed = [&](auto inScene)
        {
            return float2(
                viewLinear.x() * inScene.x() + viewLinear.z() * inScene.y(),
                viewLinear.y() * inScene.x() + viewLinear.w() * inScene.y());
        };

        auto towardView = [&](auto direction)
        {
            return viewed(
                float2(model.x() * direction.x() + model.z() * direction.y(),
                       model.y() * direction.x() + model.w() * direction.y()));
        };

        // The smaller singular value of the model and view's linear part.
        auto columnX = viewed(model.xy());
        auto columnY = viewed(model.zw());
        auto even = (columnX.x() + columnY.y()) * 0.5f;
        auto odd = (columnX.x() - columnY.y()) * 0.5f;
        auto shear = (columnX.y() + columnY.x()) * 0.5f;
        auto turn = (columnX.y() - columnY.x()) * 0.5f;
        auto leastScale =
            abs(sqrt(even * even + turn * turn) - sqrt(odd * odd + shear * shear));

        auto deviceScale = pixelScale * max(1.0e-6f, leastScale);

        auto unmasked = shape.mask.z() < 0.f;
        auto mask = select(unmasked, opaqueUV, shape.mask);

        auto axisX = normalize(shape.edgeX);
        auto axisY = normalize(shape.edgeY);

        auto growable = unmasked && shape.flags.y() < 0.5f;
        auto minimum = select(growable, shape.minimumSize, 0.f);
        auto shownX = max(1.0e-6f, length(towardView(axisX)));
        auto shownY = max(1.0e-6f, length(towardView(axisY)));
        auto halfSize =
            max(shape.halfSize,
                float2(minimum * 0.5f / shownX, minimum * 0.5f / shownY));
        auto enlarged = halfSize - shape.halfSize;
        auto ratio = halfSize / max(1.0e-6f, shape.halfSize);
        auto roomiest = min(halfSize.x(), halfSize.y());
        auto grownRadii = min(shape.radii * max(ratio.x(), ratio.y()),
                              float4(roomiest, roomiest, roomiest, roomiest));
        auto radii =
            select(max(enlarged.x(), enlarged.y()) > 0.f, grownRadii, shape.radii);
        auto borders =
            shape.borders * float4(ratio.x(), ratio.y(), ratio.x(), ratio.y());

        auto missingMargin =
            max(0.f, 1.f / deviceScale - ShapeBuilder::antialiasMargin);
        auto grow = select(unmasked, missingMargin, 0.f);
        auto growX = axisX * (enlarged.x() + grow);
        auto growY = axisY * (enlarged.y() + grow);
        auto origin = shape.origin - growX - growY;
        auto edgeX = shape.edgeX + growX * 2.f;
        auto edgeY = shape.edgeY + growY * 2.f;
        auto halfExtent = shape.halfExtent + enlarged + float2(grow, grow);

        auto placed = origin + corner.x() * edgeX + corner.y() * edgeY;
        auto inScene = float2(
            model.x() * placed.x() + model.z() * placed.y() + modelOffset.x(),
            model.y() * placed.x() + model.w() * placed.y() + modelOffset.y());
        auto position = float2(viewLinear.x() * inScene.x()
                                   + viewLinear.z() * inScene.y() + viewOffset.x(),
                               viewLinear.y() * inScene.x()
                                   + viewLinear.w() * inScene.y() + viewOffset.y());

        auto clipX = position.x() / screenSize.x() * 2.f - 1.f;
        auto clipY = 1.f - position.y() / screenSize.y() * 2.f;
        setPosition(float4(clipX, clipY, 0.f, 1.f));

        auto local = varying((corner - 0.5f) * (halfExtent * 2.f));

        auto fragHalfSize = varying(halfSize);
        auto fragColor = varying(shape.color);
        auto fragRadii = varying(radii);
        auto fragBorders = varying(borders);
        auto fragScale = varying(deviceScale, GPU::Interpolation::flat());

        auto fragPosition = varying(position);
        auto fragShapePosition = varying(placed);
        auto fragGradient = varying(shape.gradient);
        auto fragGradientRamp = varying(shape.gradientRamp);
        auto fragFlags = varying(shape.flags);
        auto fragCaster = varying(shape.caster);

        auto maskUV = varying(mask.xy() + corner * mask.zw());

        auto quarterRadius = [](auto point, auto cornerRadii)
        {
            auto right = step(0.f, point.x());
            auto below = step(0.f, point.y());
            auto top = mix(cornerRadii.x(), cornerRadii.y(), right);
            auto bottom = mix(cornerRadii.w(), cornerRadii.z(), right);

            return mix(top, bottom, below);
        };

        // Negative inside.
        auto roundedBox = [](auto point, auto boxHalfSize, auto cornerRadius)
        {
            auto q = abs(point) - (boxHalfSize - float2(cornerRadius, cornerRadius));
            auto outside = length(max(0.f, q));
            auto inside = min(0.f, max(q.x(), q.y()));

            return outside + inside - cornerRadius;
        };

        // Exact only on the curve; finite at a zero radius.
        auto ellipticalBox = [](auto point, auto boxHalfSize, auto ellipse)
        {
            auto q = abs(point) - (boxHalfSize - ellipse);
            auto straight = max(q.x() - ellipse.x(), q.y() - ellipse.y());

            auto safe = max(0.0001f, ellipse);
            auto towardCurve = max(0.000001f, q);
            auto scaled = length(towardCurve / safe);
            auto gradient = length(towardCurve / (safe * safe));
            auto curved = scaled * (scaled - 1.f) / gradient;

            return select(q.x() > 0.f && q.y() > 0.f, curved, straight);
        };

        auto radius = quarterRadius(local, fragRadii);
        auto distance = roundedBox(local, fragHalfSize, radius);

        auto leftWidth = fragBorders.x();
        auto topWidth = fragBorders.y();
        auto rightWidth = fragBorders.z();
        auto bottomWidth = fragBorders.w();

        auto innerCentre =
            float2((leftWidth - rightWidth) * 0.5f, (topWidth - bottomWidth) * 0.5f);
        auto innerHalfSize = fragHalfSize
                             - float2((leftWidth + rightWidth) * 0.5f,
                                      (topWidth + bottomWidth) * 0.5f);

        auto innerRadii = max(0.f,
                              fragRadii
                                  - float4(min(leftWidth, topWidth),
                                           min(topWidth, rightWidth),
                                           min(rightWidth, bottomWidth),
                                           min(bottomWidth, leftWidth)));

        auto innerLocal = local - innerCentre;
        auto innerRadius = min(quarterRadius(innerLocal, innerRadii),
                               max(0.f, min(innerHalfSize.x(), innerHalfSize.y())));
        auto circularInner = roundedBox(innerLocal, innerHalfSize, innerRadius);

        // CSS inner corners where the two meeting sides differ.
        auto innerRight = step(0.f, innerLocal.x());
        auto innerBelow = step(0.f, innerLocal.y());
        auto outerRadius = quarterRadius(innerLocal, fragRadii);
        auto acrossX = mix(leftWidth, rightWidth, innerRight);
        auto acrossY = mix(topWidth, bottomWidth, innerBelow);
        auto ellipse =
            float2(max(0.f, outerRadius - acrossX), max(0.f, outerRadius - acrossY));
        auto safeEllipse = max(0.0001f, ellipse);
        auto fit = min(1.f,
                       min(max(0.f, innerHalfSize.x()) / safeEllipse.x(),
                           max(0.f, innerHalfSize.y()) / safeEllipse.y()));
        auto innerEllipse =
            ellipse * (fit * step(0.0001f, min(ellipse.x(), ellipse.y())));
        auto ellipticalInner =
            ellipticalBox(innerLocal, innerHalfSize, innerEllipse);

        auto inner =
            select(abs(acrossX - acrossY) > 0.0001f, ellipticalInner, circularInner);

        auto ring = max(distance, -inner);

        auto shapeDistance = mix(distance, ring, fragFlags.z());

        auto hardEdge = clamp(0.5f - shapeDistance * fragScale, 0.f, 1.f);

        auto ramp = [&](auto edgeDistance)
        {
            return smoothstep(
                0.f, 1.f, clamp(0.5f - edgeDistance * fragFlags.x(), 0.f, 1.f));
        };

        auto separableAxes = ramp(abs(local.x()) - fragHalfSize.x())
                             * ramp(abs(local.y()) - fragHalfSize.y());

        auto blurred = mix(hardEdge,
                           min(ramp(shapeDistance), separableAxes),
                           step(0.0001f, fragFlags.x()));

        auto casterGrow = fragCaster.z();
        auto casterHalf = fragHalfSize + float2(casterGrow, casterGrow);
        auto casterLocal = local - fragCaster.xy();

        auto shadowRadius = quarterRadius(casterLocal, fragRadii);
        auto casterRadius =
            max(0.f, shadowRadius + casterGrow) * step(0.001f, shadowRadius);
        auto casterDistance = roundedBox(casterLocal, casterHalf, casterRadius);
        auto inCaster = clamp(0.5f - casterDistance * fragScale, 0.f, 1.f);

        auto outerShadow = blurred * (1.f - inCaster);
        auto insetShadow = (1.f - blurred) * inCaster;

        auto shadow = mix(outerShadow, insetShadow, fragCaster.w());
        auto fieldCoverage = mix(hardEdge, shadow, fragFlags.y());

        auto coverage = fieldCoverage * sample(maskAtlas, maskUV).x();
        coverage = coverage * clip.coverage(fragPosition, maskAtlas);

        auto fill = gradientFill(fragColor,
                                 fragShapePosition,
                                 fragGradient,
                                 fragGradientRamp,
                                 fragFlags.w(),
                                 gradientRamps);

        setFragment(float4(fill.x(), fill.y(), fill.z(), fill.w() * coverage));
    }

    void reflectMembers(GPU::ShaderVisitor& visitor) override
    {
        EACP_GPU_FIELDS(
            visitor, screenSize, pixelScale, opaqueUV, viewLinear, viewOffset)
        EACP_GPU_FIELDS(visitor, orderBase)
        clip.reflect(visitor);
        EACP_GPU_FIELDS(
            visitor, maskAtlas, gradientRamps, transforms, records, order)
    }

    void setFrameState(const ShapeBatch& batch, const GPU::Buffer& transformBuffer)
    {
        auto view = batch.viewTransform;
        auto atlasOpaque = batch.atlas.getOpaqueUV();

        screenSize = Array {batch.logicalSize.x, batch.logicalSize.y};
        pixelScale = batch.pixelScale;
        opaqueUV =
            Array {atlasOpaque.x, atlasOpaque.y, atlasOpaque.w, atlasOpaque.h};
        viewLinear = Array {view.a, view.b, view.c, view.d};
        viewOffset = Array {view.tx, view.ty, 0.f, 0.f};

        clip.set(batch.clip, atlasOpaque);
        maskAtlas = batch.atlas.getTexture();
        gradientRamps = batch.ramps.getTexture();
        transforms = transformBuffer;
    }

    void prepareFor(int sampleCount, GPU::PixelFormat colorFormat)
    {
        setVertices(shapeUnitQuad);

        prepare(sampleCount,
                false,
                GPU::PrimitiveTopology::Triangles,
                GPU::BlendMode::AlphaBlendOntoTransparent,
                colorFormat);
    }

    bool pullsRecords = false;

    GPU::Uniform<GPU::Float2> screenSize;
    GPU::Uniform<GPU::Float> pixelScale;
    GPU::Uniform<GPU::Float4> opaqueUV;
    GPU::Uniform<GPU::Float4> viewLinear;
    GPU::Uniform<GPU::Float4> viewOffset;
    GPU::Uniform<GPU::UInt> orderBase;
    GPUWidgets::ClipUniforms clip;
    GPU::Uniform<GPU::Texture2D> maskAtlas;
    GPU::Uniform<GPU::Texture2D> gradientRamps;
    GPU::Uniform<GPU::InputBuffer> transforms;
    GPU::Uniform<GPU::InputBuffer> records;
    GPU::Uniform<GPU::UIntInputBuffer> order;
};

struct ShapeBatch::Retained
{
    struct Entry;

    struct Key
    {
        bool operator==(const Key& other) const = default;

        std::uint64_t parent = 0;
        std::uint64_t id = 0;
        bool automatic = false;
    };

    struct KeyHash
    {
        std::size_t operator()(const Key& key) const
        {
            auto hash = mixKey(key.parent, key.id);
            return (std::size_t) mixKey(hash, key.automatic ? 1u : 0u);
        }
    };

    struct Piece
    {
        int begin = 0;
        int count = 0;
        Entry* child = nullptr;
    };

    struct Entry
    {
        std::uint64_t serial = 0;
        std::optional<std::uint64_t> version;
        GPU::RetainedRun run;
        GPU::RetainedRun transformSlot;
        Vector<Piece> layout;
        AffineTransform local;
        AffineTransform composed;
        std::uint64_t visitedFrame = 0;
        std::uint64_t epoch = 0;
        std::uint32_t atlasGeneration = 0;
        bool usesMask = false;
    };

    struct Recording
    {
        Entry* entry = nullptr;
        Vector<ShapeInstance> captured;
        Vector<Piece> layout;
        int pieceStart = 0;
        int unkeyedCount = 0;
        bool usesMask = false;
    };

    Retained() { transforms.add(recordOf({})); }

    static void closePiece(Recording& recording)
    {
        auto end = recording.captured.size();

        if (end > recording.pieceStart)
            recording.layout.add({recording.pieceStart, end - recording.pieceStart});

        recording.pieceStart = end;
    }

    void setComposed(Entry& entry, const AffineTransform& composed)
    {
        if (entry.composed == composed)
            return;

        entry.composed = composed;

        auto record = recordOf(composed);
        stats.transformsChanged +=
            transforms.write(entry.transformSlot.offset, &record, 1);
    }

    void keepChildren(Entry& entry)
    {
        for (auto& piece: entry.layout)
        {
            if (piece.child == nullptr)
                continue;

            auto& child = *piece.child;
            child.visitedFrame = frame;
            ++stats.visited;
            setComposed(child, child.local.then(entry.composed));
            keepChildren(child);
        }
    }

    void appendPieces(const Entry& entry)
    {
        for (auto& piece: entry.layout)
        {
            if (piece.child != nullptr)
            {
                appendPieces(*piece.child);
                continue;
            }

            auto first = entry.run.offset + piece.begin;

            for (auto index = 0; index < piece.count; ++index)
                pendingOrder.add((std::uint32_t) (first + index));
        }
    }

    void deferRelease(Entry& entry)
    {
        deferredRuns.add(entry.run);
        deferredSlots.add(entry.transformSlot);
    }

    void releaseDeferred()
    {
        for (auto& run: deferredRuns)
            instances.release(run);

        for (auto& slot: deferredSlots)
            transforms.release(slot);

        deferredRuns.clear();
        deferredSlots.clear();
    }

    void freeUnvisited()
    {
        for (auto it = entries.begin(); it != entries.end();)
        {
            if (it->second.visitedFrame == frame)
            {
                ++it;
                continue;
            }

            deferRelease(it->second);
            ++stats.freed;
            it = entries.erase(it);
        }
    }

    std::unique_ptr<Program> program;
    GPU::RetainedInstances<ShapeInstance> instances;
    GPU::RetainedInstances<TransformRecord> transforms;
    GPU::RetainedInstances<std::uint32_t> order;

    std::unordered_map<Key, Entry, KeyHash> entries;
    Vector<Recording> recordings;
    Vector<std::uint32_t> pendingOrder;
    Vector<GPU::RetainedRun> deferredRuns;
    Vector<GPU::RetainedRun> deferredSlots;

    int orderCursor = 0;
    int rootUnkeyedCount = 0;
    std::uint64_t frame = 0;
    std::uint64_t deviceFrame = ~std::uint64_t {0};
    std::uint64_t epoch = 1;
    std::uint64_t nextSerial = 1;
    RetainStats stats;
};

ShapeBatch::RetainScope::RetainScope(ShapeBatch& batchToUse, bool isRecording)
    : batch(batchToUse)
    , recording(isRecording)
{
}

ShapeBatch::RetainScope::~RetainScope()
{
    if (recording)
        batch.closeRecording();
}

ShapeBatch::ShapeBatch(const CoverageAtlas& atlasToUse,
                       GradientRamps& rampsToUse,
                       Point logicalSizeToUse,
                       float pixelScaleToUse,
                       int sampleCountToUse,
                       GPU::PixelFormat colorFormatToUse)
    : atlas(atlasToUse)
    , ramps(rampsToUse)
    , logicalSize(logicalSizeToUse)
    , pixelScale(pixelScaleToUse)
    , sampleCount(sampleCountToUse)
    , colorFormat(colorFormatToUse)
{
    program.create(false);
    program->prepareFor(sampleCount, colorFormat);
    retained.create();
}

ShapeBatch::~ShapeBatch()
{
    detach();
}

void ShapeBatch::begin(GPU::RenderPass& passToUse)
{
    begin(passToUse, {});
}

void ShapeBatch::begin(GPU::RenderPass& passToUse, const AffineTransform& view)
{
    detach();

    instances.clear();
    pass = &passToUse;
    viewTransform = view;

    minimumSize = 0.f;

    auto& state = *retained;
    auto deviceFrame = GPU::Device::shared().frameIndex();

    if (deviceFrame != state.deviceFrame || !GPU::Device::shared().isValid())
    {
        state.deviceFrame = deviceFrame;
        state.orderCursor = 0;
        state.releaseDeferred();
    }

    ++state.frame;
    state.stats = {};
    state.rootUnkeyedCount = 0;
    state.pendingOrder.clear();
    state.recordings.clear();

    passToUse.addParticipant(*this);
}

void ShapeBatch::end()
{
    flush();
    retained->freeUnvisited();
    detach();
}

void ShapeBatch::flushInto(GPU::RenderPass&)
{
    flush();

    pass = nullptr;
}

void ShapeBatch::detach()
{
    if (pass == nullptr)
        return;

    pass->removeParticipant(*this);
    pass = nullptr;
}

void ShapeBatch::setLogicalSize(Point size)
{
    logicalSize = {std::max(1.f, size.x), std::max(1.f, size.y)};
}

void ShapeBatch::setPixelScale(float scale)
{
    pixelScale = scale > 0.f ? scale : 1.f;
}

void ShapeBatch::setViewTransform(const AffineTransform& view)
{
    if (view == viewTransform)
        return;

    flush();
    viewTransform = view;
}

void ShapeBatch::setScissorRect(const Rect& rectInPixels)
{
    flush();

    if (pass != nullptr)
        pass->setScissorRect(rectInPixels);
}

void ShapeBatch::clearScissorRect()
{
    flush();

    if (pass != nullptr)
        pass->clearScissorRect();
}

void ShapeBatch::setClipMask(const ClipMask& mask)
{
    if (sameClipMask(clip, mask))
        return;

    flush();

    clip = mask;
}

void ShapeBatch::flush()
{
    flushImmediate();
    flushRetained();
}

void ShapeBatch::flushImmediate()
{
    if (instances.empty() || pass == nullptr)
        return;

    ramps.commit();

    auto& state = *retained;

    program->setFrameState(*this, *state.transforms.sync());
    program->setInstances(1, instances.data(), instances.size());

    pass->drawInstanced(*program, instances.size());
    ++state.stats.immediateDraws;

    instances.clear();
}

void ShapeBatch::flushRetained()
{
    auto& state = *retained;
    auto count = state.pendingOrder.size();

    if (count == 0)
        return;

    if (pass == nullptr)
    {
        state.pendingOrder.clear();
        return;
    }

    ramps.commit();

    state.order.write(state.orderCursor, state.pendingOrder.data(), count);

    const auto* recordBuffer = state.instances.sync();
    state.stats.instancesUploaded += state.instances.lastUploadCount();

    const auto* orderBuffer = state.order.sync();
    const auto* transformBuffer = state.transforms.sync();

    if (!state.program)
    {
        state.program = std::make_unique<Program>(true);
        state.program->prepareFor(sampleCount, colorFormat);
    }

    auto& retainedProgram = *state.program;

    retainedProgram.setFrameState(*this, *transformBuffer);
    retainedProgram.records = *recordBuffer;
    retainedProgram.order = *orderBuffer;
    retainedProgram.orderBase = (std::uint32_t) state.orderCursor;

    pass->drawInstanced(retainedProgram, count);
    ++state.stats.retainedDraws;

    state.orderCursor += count;
    state.pendingOrder.clear();
}

ShapeBuilder ShapeBatch::builder()
{
    auto& state = *retained;

    if (!state.recordings.empty())
    {
        auto& recording = state.recordings.back();
        return ShapeBuilder {
            recording.captured, recording.entry->transformSlot.offset, minimumSize};
    }

    flushRetained();
    return ShapeBuilder {instances, 0, minimumSize};
}

void ShapeBatch::setMinimumSize(float pointsOnScreen)
{
    minimumSize = pointsOnScreen > 0.f ? pointsOnScreen : 0.f;
}

float ShapeBatch::getMinimumSize() const
{
    return minimumSize;
}

ShapeBatch::RetainScope ShapeBatch::retain(const DrawKey& key,
                                           const AffineTransform& transform)
{
    return open(key, false, transform);
}

ShapeBatch::RetainScope ShapeBatch::retain()
{
    return retainUnkeyed({});
}

ShapeBatch::RetainScope ShapeBatch::retainUnkeyed(const AffineTransform& transform)
{
    auto& state = *retained;
    auto& counter = state.recordings.empty() ? state.rootUnkeyedCount
                                             : state.recordings.back().unkeyedCount;

    return open({(std::uint64_t) counter++, std::nullopt}, true, transform);
}

ShapeBatch::RetainScope ShapeBatch::open(const DrawKey& key,
                                         bool automatic,
                                         const AffineTransform& transform)
{
    auto& state = *retained;
    auto* parentRecording =
        state.recordings.empty() ? nullptr : &state.recordings.back();
    auto* parent = parentRecording != nullptr ? parentRecording->entry : nullptr;

    auto entryKey =
        Retained::Key {parent != nullptr ? parent->serial : 0, key.id, automatic};
    auto [found, isNew] = state.entries.try_emplace(entryKey);
    auto& entry = found->second;

    assert(entry.visitedFrame != state.frame
           && "a retained block's id must be unique within its scope");

    auto composed = parent != nullptr ? transform.then(parent->composed) : transform;

    if (isNew)
    {
        auto record = recordOf(composed);
        entry.serial = state.nextSerial++;
        entry.transformSlot = state.transforms.add(record);
        entry.composed = composed;
        ++state.stats.transformsChanged;
    }
    else
    {
        state.setComposed(entry, composed);
    }

    entry.local = transform;
    entry.visitedFrame = state.frame;
    ++state.stats.visited;

    auto atlasMoved = entry.usesMask && entry.atlasGeneration != atlas.generation();
    auto mustRecord = isNew || !key.version.has_value()
                      || entry.version != key.version || entry.epoch != state.epoch
                      || atlasMoved;

    if (parentRecording != nullptr)
    {
        Retained::closePiece(*parentRecording);
        parentRecording->layout.add({0, 0, &entry});
        parentRecording->usesMask = parentRecording->usesMask || entry.usesMask;
    }

    if (!mustRecord)
    {
        state.keepChildren(entry);

        if (parent == nullptr)
        {
            flushImmediate();
            state.appendPieces(entry);
        }

        return {*this, false};
    }

    entry.version = key.version;
    ++state.stats.recorded;

    auto& recording = state.recordings.create();
    recording.entry = &entry;

    return {*this, true};
}

void ShapeBatch::closeRecording()
{
    auto& state = *retained;
    assert(!state.recordings.empty() && "a retain scope outlived its frame");

    auto recording = std::move(state.recordings.back());
    state.recordings.pop_back();

    Retained::closePiece(recording);

    auto& entry = *recording.entry;
    const auto& captured = recording.captured;

    if (captured.size() == entry.run.count)
    {
        state.stats.instancesChanged += state.instances.write(
            entry.run.offset, captured.data(), captured.size());
    }
    else
    {
        state.deferredRuns.add(entry.run);
        entry.run = state.instances.add(captured.data(), captured.size());
        state.stats.instancesChanged += captured.size();
    }

    entry.layout = std::move(recording.layout);
    entry.epoch = state.epoch;
    entry.atlasGeneration = atlas.generation();
    entry.usesMask = recording.usesMask;

    if (!state.recordings.empty())
    {
        auto& parentRecording = state.recordings.back();
        parentRecording.usesMask = parentRecording.usesMask || entry.usesMask;
        return;
    }

    flushImmediate();
    state.appendPieces(entry);
}

void ShapeBatch::invalidateAll()
{
    ++retained->epoch;
}

const RetainStats& ShapeBatch::getRetainStats() const
{
    return retained->stats;
}

int ShapeBatch::getRetainedCount() const
{
    return (int) retained->entries.size();
}

void ShapeBatch::fillRect(const Rect& rect,
                          const Color& color,
                          float cornerRadius,
                          const GradientFill& gradient)
{
    builder().fillRect(rect, color, cornerRadius, gradient);
}

void ShapeBatch::fillRect(const Rect& rect,
                          const Color& color,
                          const CornerRadii& radii,
                          const GradientFill& gradient)
{
    builder().fillRect(rect, color, radii, gradient);
}

void ShapeBatch::drawRect(const Rect& rect,
                          const Color& color,
                          float thickness,
                          float cornerRadius,
                          const GradientFill& gradient)
{
    builder().drawRect(rect, color, thickness, cornerRadius, gradient);
}

void ShapeBatch::drawRect(const Rect& rect,
                          const Color& color,
                          const BorderWidths& widths,
                          const CornerRadii& radii,
                          const GradientFill& gradient)
{
    builder().drawRect(rect, color, widths, radii, gradient);
}

void ShapeBatch::drawLine(Point a,
                          Point b,
                          const Color& color,
                          float thickness,
                          const GradientFill& gradient)
{
    builder().drawLine(a, b, color, thickness, gradient);
}

void ShapeBatch::fillShadow(const ShadowShape& shadow,
                            const Color& color,
                            const GradientFill& gradient)
{
    builder().fillShadow(shadow, color, gradient);
}

void ShapeBatch::fillMask(const Rect& rect,
                          const Color& color,
                          const Rect& maskUV,
                          const GradientFill& gradient)
{
    auto& state = *retained;

    if (!state.recordings.empty())
        state.recordings.back().usesMask = true;

    builder().fillMask(rect, color, maskUV, gradient);
}

void ShapeBatch::forEachShaderGraph(const GPU::ShaderGraphVisitor& visit)
{
    visit(Program {false}.graph());
    visit(Program {true}.graph());
}

bool ShapeBatch::isEmpty() const
{
    return instances.empty() && retained->pendingOrder.empty();
}

const CoverageAtlas& ShapeBatch::getAtlas() const
{
    return atlas;
}
} // namespace eacp::UI
