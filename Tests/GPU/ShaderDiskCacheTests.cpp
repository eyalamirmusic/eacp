#include "Buffers.h"
#include "Common.h"

#include <eacp/Core/Utils/Files.h>
#include <eacp/GPU/Shader/PrecompiledShaders.h>

#include <string>

// The on-disk cache of compiled shaders (Precompiled::setDiskCache): a library
// compiled from source writes its binaries under the names an embedded one
// would have, and the next library of that source - in practice the next
// launch - loads them instead of compiling. Vulkan stores SPIR-V and D3D12
// DXBC or DXIL; Metal stores nothing and leaves relaunches to its driver's own
// cache. The whole cache is a directory under the temp root, removed after.
//
// Every case self-skips without a GPU device.

using namespace nano;
using namespace eacp;
using namespace eacp::GPU;

namespace ShaderDiskCacheTests
{
namespace
{
constexpr auto storesBinaries = !Platform::isApple();

// A disk cache in a fresh directory for the length of one case.
struct ScopedDiskCache
{
    ScopedDiskCache()
        : directory(Files::nonexistentChild(
            FilePath::tempDirectory(), "eacp-shader-cache-", ""))
    {
        Precompiled::setDiskCache(directory);
    }

    ~ScopedDiskCache()
    {
        Precompiled::setDiskCache({});
        Files::removeAll(directory);
    }

    ScopedDiskCache(const ScopedDiskCache&) = delete;
    ScopedDiskCache& operator=(const ScopedDiskCache&) = delete;

    int fileCount() const
    {
        return Files::isDirectory(directory) ? Files::listFiles(directory).size() : 0;
    }

    FilePath directory;
};

struct QuadrupleKernel final : ComputeProgram
{
    QuadrupleKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, input[i] * 4.0f + 0.25f);
    }

    Uniform<InputBuffer> input;
    Uniform<OutputBuffer> output;

    EACP_SHADER(input, output)
};
} // namespace

// The first library compiles and stores; the second loads what was stored.
auto tStoresAndLoads = test("ShaderDiskCache/aCompiledKernelIsLoadedTheNextTime") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    const auto cache = ScopedDiskCache {};
    auto kernel = QuadrupleKernel {};

    check(Precompiled::diskCache() == cache.directory);

    auto first = device.makeShaderLibrary(kernel.source());
    check(first.isValid(), first.compilationInfo().describe());
    check(!first.isPrecompiled());
    check((cache.fileCount() > 0) == storesBinaries,
          std::to_string(cache.fileCount()));

    auto second = device.makeShaderLibrary(kernel.source());
    check(second.isValid(), second.compilationInfo().describe());
    check(second.isPrecompiled() == storesBinaries);

    // And the program, prepared after the store, computes from it.
    const auto values = Vector<float> {1.f, 2.f, 3.f, -4.f};
    auto input = storageBufferOf(values);
    auto output = outputBuffer<float>(values.size());

    kernel.input = input;
    kernel.output = output;
    kernel.prepare();

    check(kernel.isValid());
    check(kernel.isPrecompiled() == storesBinaries);

    if (!kernel.isValid())
        return;

    dispatchAndWait(kernel, values.size());

    auto result = readBack<float>(output, values.size());

    for (auto i = 0; i < values.size(); ++i)
        check(result[i] == values[i] * 4.f + 0.25f);
};

// With the cache off nothing is written, and a damaged file is the source
// compiled again rather than a broken library.
auto tOffAndDamaged = test("ShaderDiskCache/aDamagedBinaryCompilesTheSource") = []
{
    auto& device = Device::shared();

    if (!device.isValid())
        return;

    auto kernel = QuadrupleKernel {};
    auto cache = ScopedDiskCache {};

    auto stored = device.makeShaderLibrary(kernel.source());
    check(stored.isValid(), stored.compilationInfo().describe());

    if (!storesBinaries)
        return;

    for (const auto& file: Files::listFiles(cache.directory))
        Files::writeFile(file, std::string_view {"not a shader binary"});

    // A new configuration, so the lookup reads the files again.
    Precompiled::setDiskCache({});
    Precompiled::setDiskCache(cache.directory);

    auto reloaded = device.makeShaderLibrary(kernel.source());
    check(reloaded.isValid(), reloaded.compilationInfo().describe());
    check(!reloaded.isPrecompiled());

    Precompiled::setDiskCache({});
    auto files = cache.fileCount();
    auto off = device.makeShaderLibrary(kernel.source());
    check(off.isValid());
    check(cache.fileCount() == files);
};
} // namespace ShaderDiskCacheTests
