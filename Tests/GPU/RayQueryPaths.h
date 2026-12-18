#pragma once

#include "Common.h"

#include <eacp/Core/Utils/Logging.h>

#include <string_view>
#include <utility>

#ifdef _WIN32
#include "DxcCommon.h"
#include <eacp/GPU/Dxc/DxcResource.h>
#endif

// The two paths a ray query runs on (Device::usesRayQueryFallback), for the
// device cases that trace: hardware ray queries where the device has them,
// and the compute fallback, which every valid device has.

namespace RayQueryPaths
{
inline bool hasRayQueries()
{
    auto& device = eacp::GPU::Device::shared();
    return device.isValid() && device.supportsRayQueries();
}

// On D3D12 a shader that traces in hardware compiles only through DXC: the
// build's precompile DXC where there is one, the online release otherwise.
// The options are put back when the case ends, so the rest of the suite keeps
// its compiler. The fallback's shaders need none of it.
struct RayQueryCompiler
{
#ifdef _WIN32
    bool isReady()
    {
        using namespace eacp::GPU;

        if (Dxc::status().state == Dxc::State::loaded)
            return true;

        if (const auto directory = testDxcDirectory())
            Dxc::setOptions({.enabled = true,
                             .locateLibrary = [directory] { return *directory; }});
        else
            Dxc::enableFromOnlineResource();

        const auto status = Dxc::load();

        if (status.state != Dxc::State::loaded)
            eacp::LOG("RayQuery: hardware path skipped, DXC did not load: ",
                      status.error);

        return status.state == Dxc::State::loaded;
    }

    RestoreDxcOptions restore;
#else
    bool isReady() { return true; }
#endif
};

// Device::setRayQueryFallback for one case, put back as it was when it ends.
struct ScopedRayQueryPath
{
    explicit ScopedRayQueryPath(bool fallback)
        : wasForced(eacp::GPU::Device::shared().isRayQueryFallbackForced())
    {
        eacp::GPU::Device::shared().setRayQueryFallback(fallback);
    }

    ~ScopedRayQueryPath()
    {
        eacp::GPU::Device::shared().setRayQueryFallback(wasForced);
    }

    ScopedRayQueryPath(const ScopedRayQueryPath&) = delete;
    ScopedRayQueryPath& operator=(const ScopedRayQueryPath&) = delete;

    bool wasForced;
};

// Whether the hardware path runs here: the device has ray queries, the
// environment does not force the fallback (EACP_RAY_QUERY_FALLBACK), and on
// D3D12 DXC loads, which the device asks before it takes the hardware path.
inline bool hardwarePathRuns(RayQueryCompiler& compiler)
{
    return hasRayQueries() && !eacp::GPU::Device::shared().isRayQueryFallbackForced()
           && compiler.isReady()
           && !eacp::GPU::Device::shared().usesRayQueryFallback();
}

// A case run on every path the device traces on: hardware ray queries where
// it has them, then the compute fallback, forced. Each path is logged first,
// so a failure reads under its name.
template <typename Body>
auto onEveryPath(Body body)
{
    return [body]
    {
        if (!eacp::GPU::Device::shared().isValid())
            return;

        {
            auto compiler = RayQueryCompiler {};

            if (hardwarePathRuns(compiler))
            {
                eacp::LOG("RayQuery: hardware ray queries");
                auto path = ScopedRayQueryPath {false};
                body();
            }
        }

        eacp::LOG("RayQuery: the compute fallback");
        auto path = ScopedRayQueryPath {true};
        body();
    };
}

// testOnEveryPath(name) = body: a tracing case written as any other, run
// onEveryPath.
struct EveryPathTest
{
    template <typename Body>
    nano::TestProxy operator=(Body body)
    {
        auto proxy = nano::test(name);
        proxy = onEveryPath(std::move(body));
        return proxy;
    }

    std::string_view name;
};

inline EveryPathTest testOnEveryPath(std::string_view name)
{
    return {name};
}
} // namespace RayQueryPaths
