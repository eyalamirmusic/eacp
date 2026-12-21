#pragma once

#include "CommandBuffer.h"

#include "../Timing/CommandTimer.h"

namespace eacp::GPU
{
struct CommandBuffer::State
{
    explicit State(Device& deviceToUse)
        : device(&deviceToUse)
    {
    }

    Device* device = nullptr;
    CommandTimer timer;
    bool committed = false;
};
} // namespace eacp::GPU
