#include "Common.h"

#include <NanoTest/NanoTest.h>

#include <eacp/GPU/CpuCompute/CpuCompute.h>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <limits>
#include <string>

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;
using namespace eacp::GPU::CpuCompute;

namespace SimdMatrixTests
{

// The SIMD-group matrix: a fragment held whole per SIMD group, filled, loaded,
// stored and multiplied. Every case carries its C++ twin; the product's twin
// sums in the fallback's order - the accumulator, then k = 0 to 7 - so it
// compares exactly.

namespace
{
constexpr auto side = simdMatrixSize;
constexpr auto elements = side * side;
constexpr auto unset = -1.f;

using Fragment = std::array<float, elements>;

Vector<float> filledFloats(int count, float value)
{
    auto values = Vector<float> {};
    values.resize(count, value);
    return values;
}

float inexact(int index, int salt)
{
    return (float) (((index * 37 + salt * 11) % 23) - 11) * 0.1f;
}

Vector<float> inexactValues(int count, int salt)
{
    auto values = Vector<float> {};

    for (auto i = 0; i < count; ++i)
        values.add(inexact(i, salt));

    return values;
}

Fragment patchOf(const Vector<float>& values, int offset, int stride)
{
    auto patch = Fragment {};

    for (auto row = 0; row < side; ++row)
        for (auto column = 0; column < side; ++column)
        {
            auto at = offset + row * stride + column;
            patch[row * side + column] = at < values.size() ? values[at] : 0.f;
        }

    return patch;
}

Fragment multiplyAdd(const Fragment& accumulator,
                     const Fragment& left,
                     const Fragment& right)
{
    auto result = Fragment {};

    for (auto row = 0; row < side; ++row)
        for (auto column = 0; column < side; ++column)
        {
            auto sum = accumulator[row * side + column];

            for (auto k = 0; k < side; ++k)
                sum += left[row * side + k] * right[k * side + column];

            result[row * side + column] = sum;
        }

    return result;
}

bool holdsPatch(const Vector<float>& values,
                int offset,
                int stride,
                const Fragment& expected)
{
    auto matches = true;

    for (auto row = 0; row < side; ++row)
        for (auto column = 0; column < side; ++column)
            matches = matches
                      && values[offset + row * stride + column]
                             == expected[row * side + column];

    return matches;
}

bool isInPatch(int index, int offset, int stride)
{
    if (index < offset)
        return false;

    auto row = (index - offset) / stride;
    auto column = (index - offset) % stride;
    return row < side && column < side;
}

int countOutsidePatchesThatChanged(const Vector<float>& values,
                                   std::initializer_list<int> offsets,
                                   int stride)
{
    auto changed = 0;

    for (auto i = 0; i < values.size(); ++i)
    {
        auto inside = false;

        for (auto offset: offsets)
            inside = inside || isInPatch(i, offset, stride);

        if (!inside && values[i] != unset)
            ++changed;
    }

    return changed;
}

bool runsOver(ComputeKernel& kernel, const Bindings& bindings, int count)
{
    auto executor = Executor {kernel};
    check(executor.isValid(), executor.reason());
    return executor.isValid() && executor.dispatch(bindings, count);
}
} // namespace

// ---------------------------------------------------------------------------
// A fill: every element of each SIMD group's fragment, and nothing else.

namespace
{
constexpr auto fillValue = 2.75f;

struct FillKernel final : ComputeKernel
{
    FillKernel()
        : ComputeKernel({2 * simdGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto filled = simdMatrix(fillValue);
        write(output, simdGroupIndex() * 100u, unsignedInteger(10u), filled);
    }

    Uniform<OutputBuffer> output;

    EACP_SHADER(output)
};
} // namespace

auto tSimdMatrixFill = test("SimdMatrix/aFillSetsEveryElement") = []
{
    auto kernel = FillKernel {};
    auto output = filledFloats(200, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.output, output);
    check(runsOver(kernel, bindings, 2 * simdGroupWidth));

    auto expected = Fragment {};
    expected.fill(fillValue);

    check(holdsPatch(output, 0, 10, expected));
    check(holdsPatch(output, 100, 10, expected));
    check(countOutsidePatchesThatChanged(output, {0, 100}, 10) == 0);
};

// ---------------------------------------------------------------------------
// A load and a store, each at its own offset and row stride.

namespace
{
constexpr auto sourceStride = 16;
constexpr auto sourceOffset = 3 * sourceStride + 5;
constexpr auto targetStride = 11;
constexpr auto targetOffset = 7;

struct TransferKernel final : ComputeKernel
{
    TransferKernel()
        : ComputeKernel({simdGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto patch = simdMatrix(input,
                                unsignedInteger((unsigned) sourceOffset),
                                unsignedInteger((unsigned) sourceStride));

        write(output,
              unsignedInteger((unsigned) targetOffset),
              unsignedInteger((unsigned) targetStride),
              patch);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};
} // namespace

auto tSimdMatrixTransfer =
    test("SimdMatrix/aLoadAndAStoreFollowTheirRowStrides") = []
{
    auto kernel = TransferKernel {};
    auto input = inexactValues(sourceStride * sourceStride, 1);
    auto output = filledFloats(targetOffset + targetStride * side, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.output, output);
    check(runsOver(kernel, bindings, simdGroupWidth));

    check(holdsPatch(output,
                     targetOffset,
                     targetStride,
                     patchOf(input, sourceOffset, sourceStride)));
    check(countOutsidePatchesThatChanged(output, {targetOffset}, targetStride) == 0);
};

// ---------------------------------------------------------------------------
// The product, D = A * B + C, and the accumulator as its own operand.

namespace
{
constexpr auto productFill = 0.25f;

struct ProductKernel final : ComputeKernel
{
    ProductKernel()
        : ComputeKernel({simdGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto start = unsignedInteger(0u);
        auto stride = unsignedInteger((unsigned) side);

        auto accumulator = simdMatrix(productFill);
        auto left = simdMatrix(a, start, stride);
        auto right = simdMatrix(b, start, stride);

        multiplyAccumulate(accumulator, left, right);
        write(product, start, stride, accumulator);

        multiplyAccumulate(accumulator, accumulator, right);
        write(squared, start, stride, accumulator);
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<OutputBuffer> product;
    Uniform<OutputBuffer> squared;

    EACP_SHADER(a, b, product, squared)
};
} // namespace

auto tSimdMatrixProduct = test("SimdMatrix/multiplyAddMatchesThe8x8Reference") = []
{
    auto kernel = ProductKernel {};
    auto a = inexactValues(elements, 2);
    auto b = inexactValues(elements, 3);
    auto product = filledFloats(elements, unset);
    auto squared = filledFloats(elements, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.a, a);
    bindings.set(kernel.b, b);
    bindings.set(kernel.product, product);
    bindings.set(kernel.squared, squared);
    check(runsOver(kernel, bindings, simdGroupWidth));

    auto filled = Fragment {};
    filled.fill(productFill);

    auto once = multiplyAdd(filled, patchOf(a, 0, side), patchOf(b, 0, side));
    auto twice = multiplyAdd(once, once, patchOf(b, 0, side));

    check(holdsPatch(product, 0, side, once));
    check(holdsPatch(squared, 0, side, twice));
};

// ---------------------------------------------------------------------------
// The product bit for bit, signed zeros, infinities and NaNs included, with the
// accumulator apart from the operands, as the right one, and as both.

namespace
{
struct ProductBitsKernel final : ComputeKernel
{
    ProductBitsKernel()
        : ComputeKernel({simdGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto start = unsignedInteger(0u);
        auto stride = unsignedInteger((unsigned) side);

        auto left = simdMatrix(a, start, stride);
        auto right = simdMatrix(b, start, stride);

        auto apart = simdMatrix(c, start, stride);
        multiplyAccumulate(apart, left, right);
        write(product, start, stride, apart);

        auto asRight = simdMatrix(c, start, stride);
        multiplyAccumulate(asRight, left, asRight);
        write(rightProduct, start, stride, asRight);

        auto asBoth = simdMatrix(c, start, stride);
        multiplyAccumulate(asBoth, asBoth, asBoth);
        write(square, start, stride, asBoth);
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<InputBuffer> c;
    Uniform<OutputBuffer> product;
    Uniform<OutputBuffer> rightProduct;
    Uniform<OutputBuffer> square;

    EACP_SHADER(a, b, c, product, rightProduct, square)
};

// IEEE 754 leaves a NaN's sign and payload open, so any NaN matches any other.
bool holdsBits(const Vector<float>& values, const Fragment& expected)
{
    for (auto i = 0; i < elements; ++i)
        if (!CpuComputeTests::sameBits(values[i], expected[i])
            && !(std::isnan(values[i]) && std::isnan(expected[i])))
            return false;

    return true;
}

void checkProductBits(const Vector<float>& a,
                      const Vector<float>& b,
                      const Vector<float>& c,
                      const std::string& name)
{
    auto kernel = ProductBitsKernel {};
    auto product = filledFloats(elements, unset);
    auto rightProduct = filledFloats(elements, unset);
    auto square = filledFloats(elements, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.a, a);
    bindings.set(kernel.b, b);
    bindings.set(kernel.c, c);
    bindings.set(kernel.product, product);
    bindings.set(kernel.rightProduct, rightProduct);
    bindings.set(kernel.square, square);
    check(runsOver(kernel, bindings, simdGroupWidth));

    auto left = patchOf(a, 0, side);
    auto right = patchOf(b, 0, side);
    auto addend = patchOf(c, 0, side);

    check(holdsBits(product, multiplyAdd(addend, left, right)), name + ", apart");
    check(holdsBits(rightProduct, multiplyAdd(addend, left, addend)),
          name + ", as the right operand");
    check(holdsBits(square, multiplyAdd(addend, addend, addend)),
          name + ", as both operands");
}

Vector<float> valuesOfMixedMagnitude(int salt)
{
    constexpr auto scales = std::array {1.f, 1e8f, -1e8f, 1e-6f, 3e3f};
    auto values = inexactValues(elements, salt);

    for (auto i = 0; i < elements; ++i)
        values[i] *= scales[(std::size_t) ((i * 7 + salt) % 5)];

    return values;
}
} // namespace

auto tSimdMatrixProductBits =
    test("SimdMatrix/multiplyAddMatchesTheReferenceBitForBit") = []
{
    constexpr auto infinity = std::numeric_limits<float>::infinity();
    constexpr auto notANumber = std::numeric_limits<float>::quiet_NaN();
    constexpr auto denormal = std::numeric_limits<float>::denorm_min();

    checkProductBits(valuesOfMixedMagnitude(1),
                     valuesOfMixedMagnitude(2),
                     valuesOfMixedMagnitude(3),
                     "mixed magnitudes");

    auto zeros = filledFloats(elements, 0.f);
    auto negativeZeros = filledFloats(elements, -0.f);
    auto negativeOnes = filledFloats(elements, -1.f);

    auto negativeZero = Fragment {};
    negativeZero.fill(-0.f);
    check(holdsBits(negativeZeros,
                    multiplyAdd(negativeZero,
                                patchOf(zeros, 0, side),
                                patchOf(negativeOnes, 0, side))));

    checkProductBits(zeros, negativeOnes, negativeZeros, "negative zeros");
    checkProductBits(zeros, negativeOnes, zeros, "zeros of both signs");

    auto a = inexactValues(elements, 4);
    auto b = inexactValues(elements, 5);
    auto c = inexactValues(elements, 6);

    a[1 * side + 1] = infinity;
    a[2 * side + 6] = -infinity;
    a[3 * side + 0] = notANumber;
    a[4 * side + 4] = -0.f;
    a[5 * side + 7] = denormal;
    b[3 * side + 5] = infinity;
    b[6 * side + 2] = -0.f;
    c[0 * side + 3] = -infinity;
    c[6 * side + 4] = notANumber;
    c[7 * side + 7] = -0.f;

    checkProductBits(a, b, c, "infinities and NaNs");
};

// ---------------------------------------------------------------------------
// Two SIMD groups in one 64-lane group, over two groups: four fragments that
// share nothing.

namespace
{
constexpr auto pairGroupWidth = 2 * simdGroupWidth;
constexpr auto pairGroups = 2;
constexpr auto pairBlocks = pairGroups * 2;

struct SimdGroupPairKernel final : ComputeKernel
{
    SimdGroupPairKernel()
        : ComputeKernel({pairGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto block = (groupId() * 2u + simdGroupIndex()) * (unsigned) elements;
        auto stride = unsignedInteger((unsigned) side);

        auto accumulator = simdMatrix();
        multiplyAccumulate(
            accumulator, simdMatrix(a, block, stride), simdMatrix(b, block, stride));
        write(output, block, stride, accumulator);
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<OutputBuffer> output;

    EACP_SHADER(a, b, output)
};
} // namespace

auto tSimdMatrixPairs = test("SimdMatrix/eachSimdGroupHoldsItsOwnFragments") = []
{
    auto kernel = SimdGroupPairKernel {};
    auto a = inexactValues(pairBlocks * elements, 4);
    auto b = inexactValues(pairBlocks * elements, 5);
    auto output = filledFloats(pairBlocks * elements, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.a, a);
    bindings.set(kernel.b, b);
    bindings.set(kernel.output, output);
    check(runsOver(kernel, bindings, pairGroups * pairGroupWidth));

    for (auto block = 0; block < pairBlocks; ++block)
    {
        auto at = block * elements;
        auto expected =
            multiplyAdd(Fragment {}, patchOf(a, at, side), patchOf(b, at, side));
        check(holdsPatch(output, at, side, expected), Strings::toString(block));
    }
};

// ---------------------------------------------------------------------------
// Divergence, which Metal leaves undefined: a SIMD group with any active lane
// acts whole on its first active lane's offset and stride, and one with none
// does nothing.

namespace
{
constexpr auto divergentWidth = 3 * simdGroupWidth;
constexpr auto firstActiveLane = 37;
constexpr auto divergentSpacing = 300;

struct DivergentKernel final : ComputeKernel
{
    DivergentKernel()
        : ComputeKernel({divergentWidth})
    {
        compile();
    }

    void define() override
    {
        auto lane = localId();
        auto stride = unsignedInteger((unsigned) side);

        ifThen(lane >= (unsigned) firstActiveLane,
               [&]
               {
                   auto patch = simdMatrix(input, lane, stride);
                   auto at = simdGroupIndex() * (unsigned) divergentSpacing
                             + lane % (unsigned) simdGroupWidth;
                   write(output, at, stride, patch);
               });
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};
} // namespace

auto tSimdMatrixDivergence =
    test("SimdMatrix/aDivergentLoadTakesTheFirstActiveLanesOffset") = []
{
    auto kernel = DivergentKernel {};
    auto input = inexactValues(200, 6);
    auto output = filledFloats(3 * divergentSpacing, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.output, output);
    check(runsOver(kernel, bindings, divergentWidth));

    auto secondStore = divergentSpacing + firstActiveLane % simdGroupWidth;
    auto thirdStore = 2 * divergentSpacing;

    check(holdsPatch(
        output, secondStore, side, patchOf(input, firstActiveLane, side)));
    check(holdsPatch(output, thirdStore, side, patchOf(input, 64, side)));
    check(countOutsidePatchesThatChanged(output, {secondStore, thirdStore}, side)
          == 0);
};

// ---------------------------------------------------------------------------
// D7: a patch reaching past its array reads 0 there, and its store is dropped
// there - in a buffer and in shared memory alike.

namespace
{
constexpr auto shortInput = 40;
constexpr auto shortOutput = 50;
constexpr auto shortTile = 30;
constexpr auto tileFill = 3.5f;

struct OutOfRangeKernel final : ComputeKernel
{
    OutOfRangeKernel()
        : ComputeKernel({simdGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto lane = localId();
        auto start = unsignedInteger(0u);
        auto stride = unsignedInteger((unsigned) side);
        auto tile = shared<Float>(shortTile);

        write(output, start, stride, simdMatrix(input, start, stride));

        write(tile, unsignedInteger(20u), stride, simdMatrix(tileFill));
        write(staged, start, stride, simdMatrix(tile, unsignedInteger(16u), stride));
        write(tileBack, lane, tile[lane]);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;
    Uniform<OutputBuffer> staged;
    Uniform<OutputBuffer> tileBack;

    EACP_SHADER(input, output, staged, tileBack)
};
} // namespace

auto tSimdMatrixOutOfRange =
    test("SimdMatrix/anOutOfRangeLoadReadsZeroAndItsStoreIsDropped") = []
{
    auto kernel = OutOfRangeKernel {};
    auto input = inexactValues(shortInput, 7);
    auto output = filledFloats(shortOutput, unset);
    auto staged = filledFloats(elements, unset);
    auto tileBack = filledFloats(simdGroupWidth, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.output, output);
    bindings.set(kernel.staged, staged);
    bindings.set(kernel.tileBack, tileBack);
    check(runsOver(kernel, bindings, simdGroupWidth));

    auto bufferReads = 0;

    for (auto i = 0; i < shortOutput; ++i)
        bufferReads += output[i] == (i < shortInput ? input[i] : 0.f) ? 1 : 0;

    check(bufferReads == shortOutput);

    auto tileValue = [](int element)
    { return element >= 20 && element < shortTile ? tileFill : 0.f; };

    auto tileReads = 0;

    for (auto i = 0; i < elements; ++i)
        tileReads += staged[i] == tileValue(16 + i) ? 1 : 0;

    check(tileReads == elements);

    for (auto lane = 0; lane < simdGroupWidth; ++lane)
        check(tileBack[lane] == tileValue(lane), Strings::toString(lane));
};

// ---------------------------------------------------------------------------
// Loads and stores against a twin that visits one element at a time, each
// wrapping modulo 2^32 and checked alone, in a buffer and in a shared array.

namespace
{
constexpr auto placedTile = 100;
constexpr auto placedTileRows = (placedTile + simdGroupWidth - 1) / simdGroupWidth;

struct PatchPlace
{
    std::uint32_t elementAt(int row, int column) const
    {
        return offset + (std::uint32_t) row * stride + (std::uint32_t) column;
    }

    std::uint32_t offset = 0;
    std::uint32_t stride = 0;
};

constexpr auto patchPlaces = std::array {
    // Whole, the second ending on the last element.
    PatchPlace {0u, 8u},
    PatchPlace {1u, 13u},
    // Partly past the end, by one element, by part of a row, by whole rows.
    PatchPlace {2u, 13u},
    PatchPlace {41u, 8u},
    PatchPlace {60u, 8u},
    // Wholly past the end.
    PatchPlace {200u, 8u},
    // Wrapping inside a row, between rows, and through the stride.
    PatchPlace {0xfffffffcu, 8u},
    PatchPlace {0xfffffff8u, 8u},
    PatchPlace {0xffffffffu, 13u},
    PatchPlace {90u, 0xfffffff4u},
    PatchPlace {20u, 0x80000000u},
    // Overlapping rows, in bounds, across the end and across the wrap.
    PatchPlace {10u, 0u},
    PatchPlace {10u, 3u},
    PatchPlace {96u, 0u},
    PatchPlace {75u, 3u},
    PatchPlace {40u, 0xfffffffbu},
    PatchPlace {0xfffffff0u, 3u}};

struct PlacedPatchKernel final : ComputeKernel
{
    PlacedPatchKernel()
        : ComputeKernel({simdGroupWidth})
    {
        compile();
    }

    void define() override
    {
        auto start = unsignedInteger(0u);
        auto dense = unsignedInteger((unsigned) side);
        auto lane = localId();
        auto tile = shared<Float>(placedTile);

        write(loaded, start, dense, simdMatrix(input, offset, stride));
        write(stored, offset, stride, simdMatrix(patch, start, dense));

        for (auto row = 0; row < placedTileRows; ++row)
        {
            auto at = lane + (unsigned) (row * simdGroupWidth);
            write(tile, at, tileInput[at]);
        }

        barrier();
        write(tileLoaded, start, dense, simdMatrix(tile, offset, stride));
        barrier();
        write(tile, offset, stride, simdMatrix(patch, start, dense));
        barrier();

        for (auto row = 0; row < placedTileRows; ++row)
        {
            auto at = lane + (unsigned) (row * simdGroupWidth);
            write(tileStored, at, tile[at]);
        }
    }

    Uniform<InputBuffer> input;
    Uniform<InputBuffer> patch;
    Uniform<InputBuffer> tileInput;
    Uniform<OutputBuffer> loaded;
    Uniform<OutputBuffer> stored;
    Uniform<OutputBuffer> tileLoaded;
    Uniform<OutputBuffer> tileStored;
    Uniform<UInt> offset;
    Uniform<UInt> stride;

    EACP_SHADER(input,
                patch,
                tileInput,
                loaded,
                stored,
                tileLoaded,
                tileStored,
                offset,
                stride)
};

Vector<float> countingFrom(int first, int count)
{
    auto values = Vector<float> {};

    for (auto i = 0; i < count; ++i)
        values.add((float) (first + i));

    return values;
}

Vector<float> loadedOneByOne(const Vector<float>& values, PatchPlace place)
{
    auto patch = Vector<float> {};

    for (auto row = 0; row < side; ++row)
        for (auto column = 0; column < side; ++column)
            patch.add(
                CpuComputeTests::elementOr(values, place.elementAt(row, column)));

    return patch;
}

Vector<float> storedOneByOne(Vector<float> values,
                             const Vector<float>& patch,
                             PatchPlace place)
{
    for (auto row = 0; row < side; ++row)
        for (auto column = 0; column < side; ++column)
        {
            auto element = place.elementAt(row, column);

            if (element < (std::uint32_t) values.size())
                values[(int) element] = patch[row * side + column];
        }

    return values;
}

void checkPlacedPatch(PatchPlace place, int bufferSize)
{
    auto input = countingFrom(1, bufferSize);
    auto patch = countingFrom(1000, elements);
    auto tileInput = countingFrom(2000, placedTile);
    auto loaded = filledFloats(elements, unset);
    auto stored = filledFloats(bufferSize, unset);
    auto tileLoaded = filledFloats(elements, unset);
    auto tileStored = filledFloats(placedTile, unset);

    auto kernel = PlacedPatchKernel {};
    kernel.offset = place.offset;
    kernel.stride = place.stride;

    auto bindings = Bindings {};
    bindings.set(kernel.input, input);
    bindings.set(kernel.patch, patch);
    bindings.set(kernel.tileInput, tileInput);
    bindings.set(kernel.loaded, loaded);
    bindings.set(kernel.stored, stored);
    bindings.set(kernel.tileLoaded, tileLoaded);
    bindings.set(kernel.tileStored, tileStored);
    check(runsOver(kernel, bindings, simdGroupWidth));

    auto name = "offset " + Strings::toString(place.offset) + ", stride "
                + Strings::toString(place.stride) + ", buffer of "
                + Strings::toString(bufferSize);

    auto untouched = filledFloats(bufferSize, unset);

    check(loaded == loadedOneByOne(input, place), name + ", buffer load");
    check(stored == storedOneByOne(untouched, patch, place),
          name + ", buffer store");
    check(tileLoaded == loadedOneByOne(tileInput, place), name + ", shared load");
    check(tileStored == storedOneByOne(tileInput, patch, place),
          name + ", shared store");
}
} // namespace

auto tSimdMatrixPlacedPatches =
    test("SimdMatrix/loadsAndStoresMatchAnElementByElementReference") = []
{
    constexpr auto shorterThanARow = 5;

    for (auto place: patchPlaces)
        for (auto bufferSize: {placedTile, shorterThanARow})
            checkPlacedPatch(place, bufferSize);
};

// ---------------------------------------------------------------------------
// A blocked product staged through a threadgroup tile with barrier() inside a
// recorded loop, as SimdMatrixTests' TiledProduct does: C (8 x 16) = A (8 x K)
// times B (K x 16), K walked in slabs of 8, one SIMD group per 8 columns.

namespace
{
constexpr auto stagedInner = 24;
constexpr auto stagedColumns = 2 * side;
constexpr auto stagedWidth = 2 * simdGroupWidth;
constexpr auto slabA = side * side;

struct StagedProductKernel final : ComputeKernel
{
    StagedProductKernel()
        : ComputeKernel({stagedWidth})
    {
        compile();
    }

    void define() override
    {
        auto lane = localId();
        auto simd = simdGroupIndex();
        auto tile = shared<Float>(slabA + side * stagedColumns);
        auto accumulator = simdMatrix();
        auto k0 = var(0u);

        loop(k0.get() < inner,
             [&]
             {
                 auto row = lane / (unsigned) side;
                 auto depth = lane % (unsigned) side;
                 write(tile, lane, a[row * inner + k0.get() + depth]);

                 for (auto half = 0u; half < 2u; ++half)
                 {
                     auto at = lane + half * (unsigned) stagedWidth;
                     auto bRow = at / (unsigned) stagedColumns;
                     auto bColumn = at % (unsigned) stagedColumns;
                     write(
                         tile,
                         (unsigned) slabA + at,
                         b[(k0.get() + bRow) * (unsigned) stagedColumns + bColumn]);
                 }

                 barrier();

                 auto left = simdMatrix(
                     tile, unsignedInteger(0u), unsignedInteger((unsigned) side));
                 auto right = simdMatrix(tile,
                                         simd * (unsigned) side + (unsigned) slabA,
                                         unsignedInteger((unsigned) stagedColumns));
                 multiplyAccumulate(accumulator, left, right);

                 barrier();
                 k0 += (unsigned) side;
             });

        write(output,
              simd * (unsigned) side,
              unsignedInteger((unsigned) stagedColumns),
              accumulator);
    }

    Uniform<InputBuffer> a;
    Uniform<InputBuffer> b;
    Uniform<OutputBuffer> output;
    Uniform<UInt> inner;

    EACP_SHADER(a, b, output, inner)
};
} // namespace

auto tSimdMatrixStaged = test("SimdMatrix/aTileStagedInsideALoopWithBarriers") = []
{
    auto kernel = StagedProductKernel {};
    kernel.inner = (std::uint32_t) stagedInner;

    auto a = inexactValues(side * stagedInner, 8);
    auto b = inexactValues(stagedInner * stagedColumns, 9);
    auto output = filledFloats(side * stagedColumns, unset);

    auto bindings = Bindings {};
    bindings.set(kernel.a, a);
    bindings.set(kernel.b, b);
    bindings.set(kernel.output, output);
    check(runsOver(kernel, bindings, stagedWidth));

    auto matching = 0;

    for (auto m = 0; m < side; ++m)
        for (auto n = 0; n < stagedColumns; ++n)
        {
            auto sum = 0.f;

            for (auto k = 0; k < stagedInner; ++k)
                sum += a[m * stagedInner + k] * b[k * stagedColumns + n];

            matching += output[m * stagedColumns + n] == sum ? 1 : 0;
        }

    check(matching == side * stagedColumns);
};

// ---------------------------------------------------------------------------
// A packed half or bf16 load: the offset and the row stride count in sixteen-bit
// elements, element i is half i % 2 of word i / 2, widened through the helper
// the shader's own packed reads use. Odd offset and stride so the parity moves
// along every row, and a buffer that ends inside the patch so its last row
// reads 0. The packed fragment is the right operand of a product with the
// identity, which hands it back exactly.

namespace
{
constexpr auto packedOffset = 5;
constexpr auto packedStride = 11;
constexpr auto packedWords = 40;

struct PackedSource
{
    float value = 0.f;
    bool exact = false;
};

std::array<PackedSource, 10> packedSources(SimdMatrixElement element)
{
    if (element == SimdMatrixElement::Half)
        return {{{1.5f, true},
                 {-2.25f, true},
                 {65504.f, true},
                 {0x1p-14f, true},
                 {0x1p-24f, true},
                 {-7.75f, true},
                 {0.1f, false},
                 {1.f / 3.f, false},
                 {-2.7182817f, false},
                 {1000.1f, false}}};

    return {{{1.5f, true},
             {-2.25f, true},
             {0x1p100f, true},
             {0x1p-126f, true},
             {-384.f, true},
             {0.5f, true},
             {0.1f, false},
             {1.f / 3.f, false},
             {-3.1415927f, false},
             {1000.1f, false}}};
}

std::uint32_t packedPair(SimdMatrixElement element, float low, float high)
{
    return element == SimdMatrixElement::Half ? packHalf2({low, high})
                                              : packBFloat16x2({low, high});
}

float widenedElement(SimdMatrixElement element,
                     const Vector<float>& words,
                     int index)
{
    auto word = index / 2;
    auto bits = word < words.size() ? std::bit_cast<std::uint32_t>(words[word]) : 0u;
    auto parity = (std::uint32_t) (index % 2);

    return element == SimdMatrixElement::Half ? readHalf(bits, parity)
                                              : readBFloat16(bits, parity);
}

struct PackedLoadKernel final : ComputeKernel
{
    explicit PackedLoadKernel(SimdMatrixElement elementToUse)
        : ComputeKernel({simdGroupWidth})
        , element(elementToUse)
    {
        compile();
    }

    void define() override
    {
        auto start = unsignedInteger(0u);
        auto stride = unsignedInteger((unsigned) side);
        auto offset = unsignedInteger((unsigned) packedOffset);
        auto rowStride = unsignedInteger((unsigned) packedStride);

        auto packed = element == SimdMatrixElement::Half
                          ? simdMatrixHalf(weights, offset, rowStride)
                          : simdMatrixBFloat16(weights, offset, rowStride);

        auto accumulator = simdMatrix();
        multiplyAccumulate(accumulator, simdMatrix(identity, start, stride), packed);
        write(output, start, stride, accumulator);
    }

    SimdMatrixElement element;

    Uniform<InputBuffer> identity;
    Uniform<InputBuffer> weights;
    Uniform<OutputBuffer> output;

    EACP_SHADER(identity, weights, output)
};
} // namespace

auto tSimdMatrixPackedLoad =
    test("SimdMatrix/aPackedLoadWidensThroughTheHelpers") = []
{
    for (auto element: {SimdMatrixElement::Half, SimdMatrixElement::BFloat16})
    {
        auto name = element == SimdMatrixElement::Half ? "half" : "bf16";
        auto sources = packedSources(element);
        auto sourceAt = [&](int index) { return sources[index % sources.size()]; };

        auto weights = Vector<float> {};

        for (auto word = 0; word < packedWords; ++word)
            weights.add(std::bit_cast<float>(packedPair(
                element, sourceAt(2 * word).value, sourceAt(2 * word + 1).value)));

        auto identity = filledFloats(elements, 0.f);

        for (auto i = 0; i < side; ++i)
            identity[i * side + i] = 1.f;

        auto kernel = PackedLoadKernel {element};
        auto output = filledFloats(elements, unset);

        auto bindings = Bindings {};
        bindings.set(kernel.identity, identity);
        bindings.set(kernel.weights, weights);
        bindings.set(kernel.output, output);
        check(runsOver(kernel, bindings, simdGroupWidth), name);

        auto matching = 0;
        auto pastTheEnd = 0, zeroPastTheEnd = 0;
        auto exact = 0, exactAsWritten = 0;
        auto inexact = 0, narrowed = 0;

        for (auto row = 0; row < side; ++row)
            for (auto column = 0; column < side; ++column)
            {
                auto index = packedOffset + row * packedStride + column;
                auto value = output[row * side + column];
                matching += value == widenedElement(element, weights, index) ? 1 : 0;

                if (index / 2 >= packedWords)
                {
                    ++pastTheEnd;
                    zeroPastTheEnd += value == 0.f ? 1 : 0;
                    continue;
                }

                auto source = sourceAt(index);

                if (source.exact)
                {
                    ++exact;
                    exactAsWritten += value == source.value ? 1 : 0;
                }
                else
                {
                    ++inexact;
                    narrowed += value != source.value ? 1 : 0;
                }
            }

        check(matching == elements, name);
        check(pastTheEnd == side && zeroPastTheEnd == pastTheEnd, name);
        check(exact > 0 && exactAsWritten == exact, name);
        check(inexact > 0 && narrowed == inexact, name);
    }
};

// ---------------------------------------------------------------------------
// A fragment needs whole SIMD groups: a group of 48 leaves a partial second
// one, and a group of 16 is less than one. Both are refused at plan time,
// naming the thread count. Recorded on a bare builder, since emitting either
// trips the emitter's own assertion.

auto tSimdMatrixPartialGroup =
    test("SimdMatrix/aGroupOfPartialSimdGroupsIsRefused") = []
{
    for (auto threads: {48, 16})
    {
        auto builder = ShaderBuilder {};
        builder.setThreadGroupShape({threads});

        auto input = builder.inputBuffer();
        auto output = builder.outputBuffer();
        auto start = builder.unsignedInteger(0u);
        auto stride = builder.unsignedInteger((unsigned) side);

        auto accumulator = builder.simdMatrix();
        auto patch = builder.simdMatrix(input, start, stride);
        builder.multiplyAccumulate(accumulator, patch, patch);
        builder.write(output, start, stride, accumulator);

        auto executor = Executor {builder.graph()};
        const auto& reason = executor.reason();

        check(!executor.isValid(), Strings::toString(threads));
        check(Strings::contains(reason, "whole SIMD groups"), reason);
        check(Strings::contains(reason, Strings::toString(threads)), reason);
    }

    auto whole = ShaderBuilder {};
    whole.setThreadGroupShape({3 * simdGroupWidth});

    auto output = whole.outputBuffer();
    whole.write(output,
                whole.unsignedInteger(0u),
                whole.unsignedInteger((unsigned) side),
                whole.simdMatrix());

    auto executor = Executor {whole.graph()};
    check(executor.isValid(), executor.reason());
};
} // namespace SimdMatrixTests
