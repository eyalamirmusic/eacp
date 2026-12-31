#pragma once

#include <mach/mach.h>

#include <utility>

namespace eacp::GPU
{
// Owns one reference to a right in this task and gives it back with Release.
template <auto Release>
class MachRight
{
public:
    MachRight() = default;

    explicit MachRight(mach_port_t nameToOwn)
        : name(nameToOwn)
    {
    }

    ~MachRight() { reset(); }

    MachRight(MachRight&& other) noexcept
        : name(std::exchange(other.name, MACH_PORT_NULL))
    {
    }

    MachRight& operator=(MachRight&& other) noexcept
    {
        if (this != &other)
            reset(std::exchange(other.name, MACH_PORT_NULL));

        return *this;
    }

    MachRight(const MachRight&) = delete;
    MachRight& operator=(const MachRight&) = delete;

    bool isValid() const { return MACH_PORT_VALID(name); }

    mach_port_t get() const { return name; }

    void reset(mach_port_t nameToOwn = MACH_PORT_NULL)
    {
        const auto old = std::exchange(name, nameToOwn);

        if (MACH_PORT_VALID(old))
            Release(old);
    }

private:
    mach_port_t name = MACH_PORT_NULL;
};

inline void releaseSendRight(mach_port_t name)
{
    mach_port_deallocate(mach_task_self(), name);
}

inline void releaseReceiveRight(mach_port_t name)
{
    mach_port_mod_refs(mach_task_self(), name, MACH_PORT_RIGHT_RECEIVE, -1);
}

inline void releasePortSet(mach_port_t name)
{
    mach_port_mod_refs(mach_task_self(), name, MACH_PORT_RIGHT_PORT_SET, -1);
}

using MachSendRight = MachRight<releaseSendRight>;
using MachReceiveRight = MachRight<releaseReceiveRight>;
using MachPortSet = MachRight<releasePortSet>;

inline mach_port_t allocateMachPort(mach_port_right_t right)
{
    auto name = mach_port_t {MACH_PORT_NULL};

    if (mach_port_allocate(mach_task_self(), right, &name) != KERN_SUCCESS)
        return MACH_PORT_NULL;

    return name;
}
} // namespace eacp::GPU
