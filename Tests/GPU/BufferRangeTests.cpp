#include "Common.h"

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

// Buffer::update and Buffer::read take a byte offset, so a caller owning one
// large buffer can move a slice of it without touching the rest — the shape
// an arena-style user needs, where constants upload once and only the small
// live region moves per frame. Pins the offset arithmetic and the clamping
// at the buffer's end on both backends. Self-skips without a GPU device.
auto tBufferRangedTransfers = test("GPU/bufferRangedTransfers") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    float initial[16] = {};

    for (auto i = 0; i < 16; ++i)
        initial[i] = (float) i;

    auto buffer = device.makeBuffer(initial, sizeof(initial), BufferUsage::Storage);
    check(buffer.isValid());

    // A ranged update rewrites its slice and nothing else.
    const float patch[] = {100.0f, 101.0f, 102.0f, 103.0f};
    buffer.update(patch, sizeof(patch), 4 * sizeof(float));

    float whole[16] = {};
    buffer.read(whole, sizeof(whole));

    for (auto i = 0; i < 16; ++i)
    {
        auto patched = i >= 4 && i < 8;
        check(whole[i] == (patched ? 96.0f + (float) i : (float) i));
    }

    // A ranged read starts at the offset.
    float slice[4] = {};
    buffer.read(slice, sizeof(slice), 8 * sizeof(float));

    for (auto i = 0; i < 4; ++i)
        check(slice[i] == (float) (8 + i));

    // Both directions clamp at the buffer's end rather than running past it.
    const float tail[] = {200.0f, 201.0f, 202.0f, 203.0f};
    buffer.update(tail, sizeof(tail), 14 * sizeof(float));

    float clamped[4] = {-1.0f, -1.0f, -1.0f, -1.0f};
    buffer.read(clamped, sizeof(clamped), 14 * sizeof(float));
    check(clamped[0] == 200.0f);
    check(clamped[1] == 201.0f);
    check(clamped[2] == -1.0f);
    check(clamped[3] == -1.0f);

    // An offset past the end moves nothing and touches nothing.
    float untouched[2] = {-1.0f, -1.0f};
    buffer.read(untouched, sizeof(untouched), sizeof(initial));
    buffer.update(tail, sizeof(tail), sizeof(initial));
    check(untouched[0] == -1.0f);
    check(untouched[1] == -1.0f);
};

// A buffer made from typed elements holds a copy of them, sizeof(T) bytes
// each, whether they come as a Vector or as a span.
auto tBufferFromElements = test("GPU/bufferFromElementsHoldsThem") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    const auto words = Vector<std::uint32_t> {1u, 2u, 3u, 0xdeadbeefu};
    auto fromVector = device.makeBuffer(words, BufferUsage::Storage);
    check(fromVector.size() == (std::int64_t) sizeof(std::uint32_t) * words.size());

    auto wordsBack = Vector<std::uint32_t>(words.size());
    fromVector.read(wordsBack.data(), fromVector.size());
    check(wordsBack == words);

    const float values[] = {0.5f, -1.0f, 2.25f};
    auto fromSpan =
        device.makeBuffer(std::span<const float> {values}, BufferUsage::Storage);
    check(fromSpan.size() == (std::int64_t) sizeof(values));

    float valuesBack[3] = {};
    fromSpan.read(valuesBack, sizeof(valuesBack));

    for (auto i = 0; i < 3; ++i)
        check(valuesBack[i] == values[i]);
};

// The grid a ranged storage bind's offset has to sit on is a device property
// rather than a constant - four on Metal and D3D12, the descriptor's own limit
// on Vulkan. Whatever it answers is a positive multiple of four, so the
// word-aligned offsets the rest of the API takes are always a superset of it,
// and a device that never came up answers four rather than nothing.
auto tStorageOffsetAlignmentIsAWordMultiple =
    test("GPU/storageOffsetAlignmentIsAWordMultiple") = []
{
    const auto alignment = Device::shared().storageBufferOffsetAlignment();

    LOG("storage buffer offset alignment: ", alignment);

    check(alignment > 0);
    check(alignment % (int) sizeof(std::uint32_t) == 0);
};
