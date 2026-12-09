#include "Common.h"

// GPU::RetainedInstances: runs that stay where they were put, reuse of a
// released run of the same length, and uploads of only what changed - once
// per buffer in flight, each catching up on its own.
//
// Frames are advanced with Device::beginFrame(), as StreamingBufferTests does,
// so the bookkeeping runs without a device. Only the read-back needs one.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace RetainedInstancesTests
{
using Store = RetainedInstances<float>;

constexpr auto framesInFlight = Store::framesInFlight;

Vector<float> valuesFrom(float first, int count)
{
    auto values = Vector<float> {};

    for (auto index = 0; index < count; ++index)
        values.add(first + (float) index);

    return values;
}

int syncNextFrame(Store& store)
{
    Device::shared().beginFrame();
    store.sync();
    return store.lastUploadCount();
}

auto tRunReuse = test("RetainedInstances/aReleasedRunIsTakenByOneOfItsLength") = []
{
    auto store = Store {};
    auto three = valuesFrom(0.f, 3);
    auto five = valuesFrom(10.f, 5);
    auto two = valuesFrom(20.f, 2);

    auto first = store.add(three.data(), 3);
    auto second = store.add(five.data(), 5);

    check(first == RetainedRun {0, 3});
    check(second == RetainedRun {3, 5});

    store.release(first);
    check(store.countFree() == 3);

    check(store.add(two.data(), 2) == RetainedRun {8, 2},
          "a shorter run does not split a free one");
    check(store.add(three.data(), 3) == RetainedRun {0, 3}, "the same length does");
    check(store.countFree() == 0);
    check(store.size() == 10);
    check(store.add(nullptr, 0).isEmpty());
};

auto tDirtyRuns = test("RetainedInstances/uploadsOnlyWhatChangedOncePerBuffer") = []
{
    auto store = Store {};
    auto values = valuesFrom(0.f, 40);
    store.add(values.data(), 40);

    for (auto frame = 0; frame < framesInFlight; ++frame)
        check(syncNextFrame(store) == 40, "every buffer starts by taking it all");

    check(syncNextFrame(store) == 0, "and then nothing while nothing changes");

    auto same = 5.f;
    check(store.write(5, &same, 1) == 0, "writing what is there changes nothing");
    check(syncNextFrame(store) == 0);

    auto changed = 100.f;
    check(store.write(5, &changed, 1) == 1);

    for (auto frame = 0; frame < framesInFlight; ++frame)
        check(syncNextFrame(store) == 1, "one element, once on each buffer");

    check(syncNextFrame(store) == 0);
    check(store[5] == 100.f);
};

auto tBridging = test("RetainedInstances/nearbyChangesUploadAsOneRun") = []
{
    auto store = Store {};
    auto values = valuesFrom(0.f, 100);
    store.add(values.data(), 100);

    auto since = store.getLatestWrite();
    auto changed = -1.f;
    store.write(2, &changed, 1);
    store.write(10, &changed, 1);
    store.write(80, &changed, 1);

    auto runs = Vector<RetainedRun> {};
    store.forEachRunWrittenSince(
        since, [&](int offset, int count) { runs.add({offset, count}); });

    check(runs.size() == 2);
    check(runs[0] == RetainedRun {2, 9}, "a gap under bridgedGap is bridged");
    check(runs[1] == RetainedRun {80, 1}, "a wider one is not");
};

auto tClear = test("RetainedInstances/clearRewritesEveryBufferWhole") = []
{
    auto store = Store {};
    auto values = valuesFrom(0.f, 8);
    store.add(values.data(), 8);

    for (auto frame = 0; frame <= framesInFlight; ++frame)
        syncNextFrame(store);

    store.clear();
    check(store.size() == 0);
    check(syncNextFrame(store) == 0, "an empty store has no buffer");

    store.add(values.data(), 4);
    check(syncNextFrame(store) == 4);
};

auto tKeptOnRelease =
    test("RetainedInstances/aReleasedRunKeepsItsElementsByDefault") = []
{
    auto store = Store {};
    auto values = valuesFrom(1.f, 6);
    store.add(values.data(), 6);

    for (auto frame = 0; frame <= framesInFlight; ++frame)
        syncNextFrame(store);

    check(!store.blanksOnRelease());
    store.release({2, 3});

    check(store[2] == 3.f && store[4] == 5.f, "left where they were");
    check(syncNextFrame(store) == 0, "and nothing to upload");
};

auto tBlankedOnRelease =
    test("RetainedInstances/blankOnReleaseOverwritesAndUploadsTheRun") = []
{
    auto store = Store {};
    store.setBlankOnRelease(true, -1.f);
    check(store.blanksOnRelease());

    auto values = valuesFrom(1.f, 6);
    store.add(values.data(), 6);

    for (auto frame = 0; frame <= framesInFlight; ++frame)
        syncNextFrame(store);

    store.release({2, 3});

    check(store[1] == 2.f);
    check(store[2] == -1.f && store[3] == -1.f && store[4] == -1.f);
    check(store[5] == 6.f);
    check(store.countFree() == 3, "still free to be taken again");

    for (auto frame = 0; frame < framesInFlight; ++frame)
        check(syncNextFrame(store) == 3, "the blank reaches every buffer");

    check(syncNextFrame(store) == 0);

    auto refill = valuesFrom(50.f, 3);
    check(store.add(refill.data(), 3) == RetainedRun {2, 3});
    check(store[3] == 51.f, "and a run taken again is written whole");
};

auto tZeroBlank = test("RetainedInstances/theDefaultBlankIsAValueInitialisedT") = []
{
    auto store = Store {};
    store.setBlankOnRelease(true);

    auto values = valuesFrom(1.f, 2);
    auto run = store.add(values.data(), 2);
    store.release(run);

    check(store[0] == 0.f && store[1] == 0.f);

    store.setBlankOnRelease(false);
    check(!store.blanksOnRelease());

    run = store.add(values.data(), 2);
    store.release(run);
    check(store[0] == 1.f, "and turning it off keeps released elements again");
};

auto tReadBack = test("RetainedInstances/theBufferHoldsWhatWasWritten") = []
{
    if (!Device::shared().isValid())
        return;

    auto store = Store {};
    auto values = valuesFrom(1.f, 600);
    store.add(values.data(), 600);

    Device::shared().beginFrame();
    store.sync();

    auto changed = 42.f;
    store.write(300, &changed, 1);

    for (auto frame = 0; frame < framesInFlight; ++frame)
    {
        Device::shared().beginFrame();
        const auto* buffer = store.sync();
        check(buffer != nullptr && buffer->isValid());

        auto readBack = Vector<float> {};
        readBack.resize(600);
        buffer->read(readBack.data(), 600 * (std::int64_t) sizeof(float));

        check(readBack[0] == 1.f);
        check(readBack[300] == 42.f);
        check(readBack[599] == 600.f);
    }
};
} // namespace RetainedInstancesTests
