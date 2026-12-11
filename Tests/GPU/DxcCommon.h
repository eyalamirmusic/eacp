#pragma once

#include <eacp/Core/Utils/FilePath.h>
#include <eacp/GPU/Shader/Dxc.h>

#include <optional>

// The DXC release CMake/PrecompiledShaders.cmake unpacked, where the build
// precompiles DXIL (Tests/GPU/CMakeLists.txt); nothing elsewhere.
inline std::optional<eacp::FilePath> testDxcDirectory()
{
#ifdef EACP_TEST_DXC_DIRECTORY
    return eacp::FilePath {EACP_TEST_DXC_DIRECTORY};
#else
    return std::nullopt;
#endif
}

// The process-wide DXC options, put back as they were when the scope ends.
struct RestoreDxcOptions
{
    RestoreDxcOptions()
        : saved(eacp::GPU::Dxc::getOptions())
    {
    }

    ~RestoreDxcOptions() { eacp::GPU::Dxc::setOptions(saved); }

    eacp::GPU::Dxc::Options saved;
};
