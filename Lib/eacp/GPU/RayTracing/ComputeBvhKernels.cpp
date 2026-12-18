#include "ComputeBvhKernels.h"

#include "../Codegen/RayQueryFallbackLayout.h"
#include "../Device/Device.h"

namespace eacp::GPU::ComputeBvh
{
namespace
{
using RayQueryFallback::endLink;
using RayQueryFallback::leafFlag;

constexpr auto signBit = 0x80000000u;
constexpr auto emptyLow = 0xffffffffu;
constexpr auto emptyHigh = 0u;
constexpr auto boundsWords = 6u;
constexpr auto mortonCells = 1024.f;

// A float's bits, reordered so unsigned comparison orders them as the floats:
// what lets atomic min and max on UInts take a box's corners.
UInt orderedBits(const Float& value)
{
    auto bits = asUInt(value);
    return select((bits & signBit) != 0u, ~bits, bits | signBit);
}

Float fromOrderedBits(const UInt& bits)
{
    return asFloat(select((bits & signBit) != 0u, bits & ~signBit, ~bits));
}

UInt spreadBits(const UInt& value)
{
    auto x = (value * 0x00010001u) & 0xff0000ffu;
    x = (x * 0x00000101u) & 0x0f00f00fu;
    x = (x * 0x00000011u) & 0xc30c30c3u;
    return (x * 0x00000005u) & 0x49249249u;
}

UInt cellOf(const Float& unit)
{
    return toUInt(clamp(unit * mortonCells, 0.f, mortonCells - 1.f));
}
} // namespace

void GatherTriangles::define()
{
    auto k = threadId();
    auto first = var(k * 3u);

    auto indexAt = [&](const UInt& corner) -> UInt
    {
        // One read, of the word that holds the index, so none falls past the
        // end of a 16-bit buffer: a root descriptor checks no bounds.
        auto at = var(firstIndex + first.get() + corner);
        auto narrow = indexMode == 1u;
        auto word = var(indices[select(narrow, at.get() / 2u, at.get())]);
        auto half =
            select((at.get() & 1u) != 0u, word.get() >> 16u, word.get() & 0xffffu);
        auto listed = select(narrow, half, word.get());
        return select(indexMode == 0u, first.get() + corner, listed);
    };

    auto vertexAt = [&](const UInt& index) -> Float3
    {
        auto word = vertexWord + index * strideWords;
        return asFloat(
            uint3(vertices[word], vertices[word + 1u], vertices[word + 2u]));
    };

    auto v0 = var(vertexAt(indexAt(unsignedInteger(0u))));
    auto v1 = var(vertexAt(indexAt(unsignedInteger(1u))));
    auto v2 = var(vertexAt(indexAt(unsignedInteger(2u))));
    auto triangle = firstTriangle + k;
    auto record = triangleRecord + triangle * 3u;

    write(records, record, uint4(asUInt(v0.get()), k));
    write(records, record + 1u, uint4(asUInt(v1.get()), geometry));
    write(records, record + 2u, uint4(asUInt(v2.get()), flags));

    auto low = min(min(v0.get(), v1.get()), v2.get());
    auto high = max(max(v0.get(), v1.get()), v2.get());
    write(boxes, triangle * 2u, float4(low, 0.f));
    write(boxes, triangle * 2u + 1u, float4(high, 0.f));
}

void PlaceInstances::define()
{
    auto i = threadId();

    ifThen(i == 0u,
           [&]
           {
               write(scene,
                     unsignedInteger(0u),
                     uint4(count, nodeRecord, instanceRecord, lastRecord));
           });

    auto place = [&]
    {
        auto input = i * 8u;
        auto meta = var(inputs.read4(input + 6u));

        for (auto row = 0u; row < 3u; ++row)
            write(scene, instanceRecord + i * 4u + row, inputs.read4(input + row));

        write(scene, instanceRecord + i * 4u + 3u, meta.get());

        auto low = asFloat(scene.read4(meta.get().x()).xyz());
        auto high = asFloat(scene.read4(meta.get().x() + 1u).xyz());
        auto centre = var((low + high) * 0.5f);
        auto extent = var((high - low) * 0.5f);

        auto row0 = asFloat(inputs.read4(input + 3u));
        auto row1 = asFloat(inputs.read4(input + 4u));
        auto row2 = asFloat(inputs.read4(input + 5u));

        auto placedCentre = float3(dot(row0.xyz(), centre.get()) + row0.w(),
                                   dot(row1.xyz(), centre.get()) + row1.w(),
                                   dot(row2.xyz(), centre.get()) + row2.w());
        auto placedExtent = float3(dot(abs(row0.xyz()), extent.get()),
                                   dot(abs(row1.xyz()), extent.get()),
                                   dot(abs(row2.xyz()), extent.get()));

        auto worldCentre = var(placedCentre);
        auto worldExtent = var(placedExtent);
        write(boxes, i * 2u, float4(worldCentre.get() - worldExtent.get(), 0.f));
        write(
            boxes, i * 2u + 1u, float4(worldCentre.get() + worldExtent.get(), 0.f));
    };

    ifThen(i < count, place);
}

void ResetBounds::define()
{
    auto entry = threadId();

    for (auto axis = 0u; axis < 3u; ++axis)
    {
        atomicExchange(bounds, entry * boundsWords + axis, bounds.literal(emptyLow));
        atomicExchange(
            bounds, entry * boundsWords + 3u + axis, bounds.literal(emptyHigh));
    }
}

void CentreBounds::define()
{
    auto leaf = threadId();
    auto centre = var(
        (boxes.read4(leaf * 2u).xyz() + boxes.read4(leaf * 2u + 1u).xyz()) * 0.5f);
    auto entry = sceneEntry * boundsWords;

    atomicMin(bounds, entry, orderedBits(centre.get().x()));
    atomicMin(bounds, entry + 1u, orderedBits(centre.get().y()));
    atomicMin(bounds, entry + 2u, orderedBits(centre.get().z()));
    atomicMax(bounds, entry + 3u, orderedBits(centre.get().x()));
    atomicMax(bounds, entry + 4u, orderedBits(centre.get().y()));
    atomicMax(bounds, entry + 5u, orderedBits(centre.get().z()));
}

void MortonCodes::define()
{
    auto slot = threadId();

    auto code = [&]
    {
        auto entry = sceneEntry * boundsWords;
        auto low = float3(fromOrderedBits(bounds.load(entry)),
                          fromOrderedBits(bounds.load(entry + 1u)),
                          fromOrderedBits(bounds.load(entry + 2u)));
        auto high = float3(fromOrderedBits(bounds.load(entry + 3u)),
                           fromOrderedBits(bounds.load(entry + 4u)),
                           fromOrderedBits(bounds.load(entry + 5u)));
        auto sceneLow = var(low);
        auto size = var(max(high - low, 1.0e-30f));

        // The padding slots past the leaves take this branch's reads too where
        // FXC flattens it, so they read the last leaf's box.
        auto box = min(slot, leafCount - 1u) * 2u;
        auto centre = (boxes.read4(box).xyz() + boxes.read4(box + 1u).xyz()) * 0.5f;
        auto unit = var((centre - sceneLow.get()) / size.get());

        auto morton = spreadBits(cellOf(unit.get().x())) * 4u
                      + spreadBits(cellOf(unit.get().y())) * 2u
                      + spreadBits(cellOf(unit.get().z()));

        write(keys, slot, morton);
        write(leaves, slot, slot);
    };

    auto pad = [&]
    {
        write(keys, slot, endLink);
        write(leaves, slot, endLink);
    };

    ifThen(slot < leafCount, code, pad);
}

void BitonicStep::define()
{
    auto t = threadId();
    auto a = var((t / distance) * (distance * 2u) + t % distance);
    auto b = var(a.get() + distance);

    auto keyA = var(keys[a.get()]);
    auto keyB = var(keys[b.get()]);
    auto leafA = var(leaves[a.get()]);
    auto leafB = var(leaves[b.get()]);

    auto ascending = (a.get() & span) == 0u;
    auto aAfterB = keyA.get() > keyB.get()
                   || (keyA.get() == keyB.get() && leafA.get() > leafB.get());

    auto swap = [&]
    {
        write(keys, a.get(), keyB.get());
        write(keys, b.get(), keyA.get());
        write(leaves, a.get(), leafB.get());
        write(leaves, b.get(), leafA.get());
    };

    ifThen(aAfterB == ascending, swap);
}

void Hierarchy::define()
{
    auto node = threadId();
    auto count = toInt(leafCount);

    ifThen(node == 0u, [&] { write(parents, 0u, endLink); });

    // The length of the prefix keys i and j share, leaf indices breaking a tie,
    // and -1 for a j outside the leaves.
    auto prefix = [&](const Int& i, const Int& j) -> Int
    {
        auto inside = j >= 0 && j < count;
        auto clamped = toUInt(max(min(j, count - 1), 0));
        auto keyI = keys[toUInt(i)];
        auto keyJ = keys[clamped];
        auto shared = select(keyI == keyJ,
                             countLeadingZeros(toUInt(i) ^ clamped) + 32u,
                             countLeadingZeros(keyI ^ keyJ));
        return select(inside, toInt(shared), -1);
    };

    auto split = [&]
    {
        auto i = var(toInt(node));
        auto direction = var(select(
            prefix(i.get(), i.get() + 1) >= prefix(i.get(), i.get() - 1), 1, -1));
        auto least = var(prefix(i.get(), i.get() - direction.get()));

        auto reach = var(2);
        loop(prefix(i.get(), i.get() + reach.get() * direction.get()) > least.get(),
             [&] { reach = reach.get() * 2; });

        auto length = var(0);
        // Halved by a shift: every count here is non-negative, and FXC warns
        // of a signed division.
        auto step = var(reach.get() >> 1);

        loop(step.get() >= 1,
             [&]
             {
                 auto further =
                     i.get() + (length.get() + step.get()) * direction.get();
                 ifThen(prefix(i.get(), further) > least.get(),
                        [&] { length = length.get() + step.get(); });
                 step = step.get() >> 1;
             });

        auto other = var(i.get() + length.get() * direction.get());
        auto nodePrefix = var(prefix(i.get(), other.get()));

        auto offset = var(0);
        auto stride = var(length.get());
        auto halving = var(true);

        loop(halving.get(),
             [&]
             {
                 stride = (stride.get() + 1) >> 1;
                 auto further =
                     i.get() + (offset.get() + stride.get()) * direction.get();
                 ifThen(prefix(i.get(), further) > nodePrefix.get(),
                        [&] { offset = offset.get() + stride.get(); });
                 halving = stride.get() > 1;
             });

        auto gamma =
            var(i.get() + offset.get() * direction.get() + min(direction.get(), 0));
        auto firstLeaf = toUInt(count) - 1u;
        auto low = min(i.get(), other.get());
        auto high = max(i.get(), other.get());

        auto left = var(select(low == gamma.get(),
                               firstLeaf + toUInt(gamma.get()),
                               toUInt(gamma.get())));
        auto right = var(select(high == gamma.get() + 1,
                                firstLeaf + toUInt(gamma.get()) + 1u,
                                toUInt(gamma.get()) + 1u));

        write(children, node * 2u, left.get());
        write(children, node * 2u + 1u, right.get());
        write(parents, left.get(), node);
        write(parents, right.get(), node);
    };

    ifThen(leafCount > 1u, split);
}

void Climb::define()
{
    auto j = threadId();
    auto leaf = leafCount - 1u + j;
    auto source = var(leaves[j]);

    auto low = var(boxes.read4(source.get() * 2u).xyz());
    auto high = var(boxes.read4(source.get() * 2u + 1u).xyz());

    auto encoded = privateArray<UInt, 6>();
    encoded.set(0, orderedBits(low.get().x()));
    encoded.set(1, orderedBits(low.get().y()));
    encoded.set(2, orderedBits(low.get().z()));
    encoded.set(3, orderedBits(high.get().x()));
    encoded.set(4, orderedBits(high.get().y()));
    encoded.set(5, orderedBits(high.get().z()));

    for (auto word = 0u; word < boundsWords; ++word)
        atomicExchange(bounds, leaf * boundsWords + word, encoded[word]);

    auto node = var(parents[leaf]);

    auto climb = [&]
    {
        auto changed = var(false);
        auto base = node.get() * boundsWords;

        for (auto axis = 0u; axis < 3u; ++axis)
        {
            auto lowWord = encoded[axis];
            auto oldLow = var(atomicMin(bounds, base + axis, lowWord));
            changed = changed.get() || oldLow.get() > lowWord;

            auto highWord = encoded[axis + 3u];
            auto oldHigh = var(atomicMax(bounds, base + 3u + axis, highWord));
            changed = changed.get() || oldHigh.get() < highWord;
        }

        node = select(changed.get(), parents[node.get()], unsignedInteger(endLink));
    };

    loop(node.get() != endLink, climb);
}

void WriteNodes::define()
{
    auto k = threadId();
    auto base = k * boundsWords;
    auto firstLeaf = leafCount - 1u;

    auto low = float3(fromOrderedBits(bounds.load(base)),
                      fromOrderedBits(bounds.load(base + 1u)),
                      fromOrderedBits(bounds.load(base + 2u)));
    auto high = float3(fromOrderedBits(bounds.load(base + 3u)),
                       fromOrderedBits(bounds.load(base + 4u)),
                       fromOrderedBits(bounds.load(base + 5u)));

    // Both reads in range whichever the node is: FXC flattens a branch and
    // loads both sides, and a root descriptor checks no bounds.
    auto internal = k < firstLeaf;
    auto child = children[min(k, max(firstLeaf, 1u) - 1u) * 2u];
    auto leaf = leaves[select(internal, unsignedInteger(0u), k - firstLeaf)];
    auto link = var(select(internal, child, leaf | leafFlag));

    auto escape = var(endLink);
    auto at = var(k);
    auto climbing = var(k != 0u);

    auto climb = [&]
    {
        auto parent = var(parents[at.get()]);

        ifThen(
            children[parent.get() * 2u] == at.get(),
            [&]
            {
                escape = children[parent.get() * 2u + 1u];
                climbing = false;
            },
            [&]
            {
                at = parent.get();
                climbing = parent.get() != 0u;
            });
    };

    loop(climbing.get(), climb);

    write(records, firstRecord + k * 2u, uint4(asUInt(low), link.get()));
    write(records, firstRecord + k * 2u + 1u, uint4(asUInt(high), escape.get()));
}

void Kernels::prepareOnce(Device& device)
{
    if (prepared)
        return;

    prepared = true;
    gatherTriangles.prepare(device);
    placeInstances.prepare(device);
    resetBounds.prepare(device);
    centreBounds.prepare(device);
    mortonCodes.prepare(device);
    bitonicStep.prepare(device);
    hierarchy.prepare(device);
    climb.prepare(device);
    writeNodes.prepare(device);
}

bool Kernels::isValid() const
{
    return gatherTriangles.isValid() && placeInstances.isValid()
           && resetBounds.isValid() && centreBounds.isValid()
           && mortonCodes.isValid() && bitonicStep.isValid() && hierarchy.isValid()
           && climb.isValid() && writeNodes.isValid();
}
} // namespace eacp::GPU::ComputeBvh
