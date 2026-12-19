#include "SystemAppearance.h"

#include "../Window/WebWindowSystem-Web.h"

namespace eacp::Graphics
{
bool isSystemDarkMode()
{
    return eacp_web_prefers_dark_scheme() != 0;
}
} // namespace eacp::Graphics
