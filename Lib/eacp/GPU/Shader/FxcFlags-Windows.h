#pragma once

#include "Fxc.h"

#include <d3dcompiler.h>

namespace eacp::GPU::Fxc
{
inline UINT compileFlags(Optimization optimization)
{
    constexpr auto strict = UINT {D3DCOMPILE_ENABLE_STRICTNESS};

    switch (optimization)
    {
        case Optimization::standard:
            return strict;
        case Optimization::skip:
            return strict | D3DCOMPILE_SKIP_OPTIMIZATION;
        case Optimization::level0:
            return strict | D3DCOMPILE_OPTIMIZATION_LEVEL0;
        case Optimization::level1:
            return strict | D3DCOMPILE_OPTIMIZATION_LEVEL1;
        case Optimization::level2:
            return strict | D3DCOMPILE_OPTIMIZATION_LEVEL2;
        case Optimization::level3:
            return strict | D3DCOMPILE_OPTIMIZATION_LEVEL3;
    }

    return strict;
}
} // namespace eacp::GPU::Fxc
