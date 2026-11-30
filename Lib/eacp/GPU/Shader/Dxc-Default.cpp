#include "Dxc.h"

#include <eacp/Core/Threads/Mutex.h>
#include <eacp/Core/Utils/Singleton.h>

// Every backend but D3D12 compiles its own dialect, so the options are kept for
// an app that sets them on every platform and change nothing.

namespace eacp::GPU::Dxc
{
namespace
{
struct DxcDefaultOptions
{
    Threads::Mutex mutex;
    Options options;
};

DxcDefaultOptions& dxcDefaultOptions()
{
    return Singleton::getImmortal<DxcDefaultOptions>();
}
} // namespace

void setOptions(Options options)
{
    auto& stored = dxcDefaultOptions();
    auto lock = Threads::ScopedLock {stored.mutex};
    stored.options = std::move(options);
}

Options getOptions()
{
    auto& stored = dxcDefaultOptions();
    auto lock = Threads::ScopedLock {stored.mutex};
    return stored.options;
}

bool isEnabled()
{
    return getOptions().enabled;
}

Status load()
{
    return status();
}

Status status()
{
    auto result = Status {};
    result.state = isEnabled() ? State::unsupported : State::disabled;
    return result;
}
} // namespace eacp::GPU::Dxc
