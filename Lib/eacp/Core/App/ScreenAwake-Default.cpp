#include "ScreenAwake.h"

namespace eacp::Apps::Detail
{
bool platformCanKeepScreenAwake()
{
    return false;
}

void setPlatformScreenAwake(bool) {}
} // namespace eacp::Apps::Detail
