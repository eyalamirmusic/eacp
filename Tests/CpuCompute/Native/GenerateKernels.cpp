#include "GeneratedKernels.h"

#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/GPU/CpuCompute/NativeKernelEmitter.h>

#if EACP_GENERATE_BINNING
#include <eacp/GPUWidgets/GPUWidgets.h>
#include <eacp/GPUWidgets/Path/BinKernels.h>
#endif

#include <cstdint>
#include <exception>
#include <string>
#include <string_view>

using namespace eacp;

namespace
{
void writeIfChanged(const std::string& path, std::string_view text)
{
    if (!Files::exists(path) || Files::readFile(path) != text)
        Files::writeFile(path, text);
}

template <typename Visit>
void forEachKernel(const Visit& visit)
{
    CpuComputeTests::forEachGeneratedKernel(visit);

#if EACP_GENERATE_BINNING
    visit(GPUWidgets::BinKernel {}, "Binning");
#endif
}

bool generateKernels(const std::string& directory, std::string_view setName)
{
    auto succeeded = true;
    auto identities = Vector<std::uint64_t> {};

    forEachKernel(
        [&](const GPU::ComputeKernel& kernel, std::string_view name)
        {
            auto [source, identity] =
                GPU::CpuCompute::emitExportedNativeKernel(kernel.graph(), setName);

            if (source.isValid())
            {
                writeIfChanged(
                    Strings::format("{}/generated{}.cpp", directory, name),
                    source.text);
                identities.add(identity);
                return;
            }

            Console::printError(Strings::format("{}: {}", name, source.reason));
            succeeded = false;
        });

    writeIfChanged(
        Strings::format("{}/KernelRegistrations.cpp", directory),
        GPU::CpuCompute::emitNativeKernelRegistrations(identities, setName));

    return succeeded;
}
} // namespace

int main(int argumentCount, char* arguments[])
{
    if (argumentCount != 3)
    {
        Console::printError("usage: GenerateKernels <output directory> <set name>");
        return 2;
    }

    try
    {
        return generateKernels(arguments[1], arguments[2]) ? 0 : 1;
    }
    catch (const std::exception& error)
    {
        Console::printError(error.what());
        return 1;
    }
}
