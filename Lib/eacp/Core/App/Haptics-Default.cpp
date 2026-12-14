#include "Haptics.h"

namespace eacp::Haptics
{
bool Detail::nativeIsAvailable()
{
    return false;
}

void Detail::playNative(const Feedback&) {}

void Detail::prepareNative() {}
} // namespace eacp::Haptics
