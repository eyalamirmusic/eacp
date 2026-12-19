#pragma once

#include "../Common.h"

namespace eacp::ML
{
// Constants are left out.
struct ComputePlan
{
    enum class Device
    {
        cpu,
        gpu,
        neuralEngine,
        unknown
    };

    struct Op
    {
        // The op's first output.
        std::string name;

        // The MIL operator, such as "linear".
        std::string type;

        Device device = Device::unknown;
        Vector<Device> supported;

        // A plan's costs sum to about 1; negative when the plan gave none.
        double cost = -1.0;
    };

    bool isEmpty() const;
    bool allOn(Device device) const;
    const Op* find(const std::string& type) const;

    Vector<Op> ops;
};

std::string toString(ComputePlan::Device device);
} // namespace eacp::ML
