#include "NativeKernelRegistry.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Containers.h>
#include <eacp/Core/Utils/Singleton.h>

#include <algorithm>

namespace eacp::GPU::CpuCompute
{
namespace
{
struct NativeKernelRegistry
{
    Threads::Mutex mutex;
    Vector<const NativeKernelRegistration*> registrations;
};

NativeKernelRegistry& getNativeKernelRegistry()
{
    return Singleton::getImmortal<NativeKernelRegistry>();
}
} // namespace

NativeKernelRegistration::NativeKernelRegistration(std::uint64_t identityToMatch,
                                                   NativeKernel functionToRun)
    : NativeKernelRegistration(identityToMatch,
                               NativeKernelTiers {functionToRun, functionToRun})
{
}

NativeKernelRegistration::NativeKernelRegistration(std::uint64_t identityToMatch,
                                                   NativeKernelTiers tiersToRun)
    : kernelIdentity(identityToMatch)
    , kernelTiers(tiersToRun)
{
    auto& registry = getNativeKernelRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    registry.registrations.add(this);
}

NativeKernelRegistration::~NativeKernelRegistration()
{
    auto& registry = getNativeKernelRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    registry.registrations.eraseIf([&](const NativeKernelRegistration* registered)
                                   { return registered == this; });
}

bool hasRegisteredNativeKernels()
{
    auto& registry = getNativeKernelRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    return !registry.registrations.empty();
}

NativeKernelTiers findRegisteredNativeKernel(std::uint64_t identity)
{
    auto& registry = getNativeKernelRegistry();
    auto lock = Threads::ScopedLock {registry.mutex};
    auto found = std::ranges::find(
        registry.registrations, identity, &NativeKernelRegistration::identity);
    return found != registry.registrations.end() ? (*found)->tiers()
                                                 : NativeKernelTiers {};
}
} // namespace eacp::GPU::CpuCompute
