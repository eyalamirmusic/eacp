#include "GeneratedKernels.h"

#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Files.h>
#include <eacp/Core/Utils/Format.h>
#include <eacp/GPU/CpuCompute/NativeKernelEmitter.h>

#if EACP_GENERATE_BINNING
#include <eacp/GPUWidgets/GPUWidgets.h>
#include <eacp/GPUWidgets/Path/BinKernels.h>
#endif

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

bool generateKernels(const std::string& directory)
{
    auto succeeded = true;

    forEachKernel(
        [&](const GPU::ComputeKernel& kernel, std::string_view name)
        {
            auto source =
                GPU::CpuCompute::emitRegisteredNativeKernel(kernel.graph());

            if (source.isValid())
            {
                writeIfChanged(
                    Strings::format("{}/generated{}.cpp", directory, name),
                    source.text);
                return;
            }

            Console::printError(Strings::format("{}: {}", name, source.reason));
            succeeded = false;
        });

    return succeeded;
}
} // namespace

int main(int argumentCount, char* arguments[])
{
    if (argumentCount != 2)
    {
        Console::printError("usage: GenerateKernels <output directory>");
        return 2;
    }

    try
    {
        return generateKernels(arguments[1]) ? 0 : 1;
    }
    catch (const std::exception& error)
    {
        Console::printError(error.what());
        return 1;
    }
}
