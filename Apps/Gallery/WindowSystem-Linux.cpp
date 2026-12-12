#include "WindowSystem.h"

#include <eacp/Graphics/Window/LinuxWindowSystem-Linux.h>

namespace eacp::Gallery
{
void keepX11Preference(bool keep)
{
    if (!keep)
        Graphics::linuxPreferX11(false);
}
} // namespace eacp::Gallery
