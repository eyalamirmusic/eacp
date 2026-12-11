#pragma once

#include "Common.h"

// Element i is i * 0.5: cheap enough to be the light pass anywhere, and an
// element read from the wrong place or the wrong submission is off by a
// readable amount.
struct HalfRampKernel final : eacp::GPU::ComputeProgram
{
    HalfRampKernel() { compile(); }

    void define() override
    {
        auto i = threadId();
        write(output, i, toFloat(i) * 0.5f);
    }

    eacp::GPU::Uniform<eacp::GPU::OutputBuffer> output;

    EACP_SHADER(output)
};
