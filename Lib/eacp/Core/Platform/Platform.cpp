#include "Platform.h"
#include "../Plugins/ModuleInfo.h"

namespace eacp::Platform
{

bool isStandalone()
{
    return !isDLL();
}

bool isDLL()
{
    if constexpr (isAndroid())
        return false;

    return Plugins::isDynamicLibrary();
}

} // namespace eacp::Platform
