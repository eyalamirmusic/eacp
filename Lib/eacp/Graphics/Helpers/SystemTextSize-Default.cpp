#include "SystemTextSize.h"

namespace eacp::Graphics
{
struct SystemTextSizeObserver::Native
{
};

SystemTextFonts getSystemTextFonts()
{
    return {};
}

SystemTextSizeObserver::SystemTextSizeObserver(const ChangeCallback&) {}
} // namespace eacp::Graphics
