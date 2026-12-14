#include "Motion.h"

namespace eacp::Motion
{
bool isAvailable()
{
    return false;
}

bool Detail::startSensor(Sensor&)
{
    return false;
}

void Detail::stopSensor(Sensor&) {}
} // namespace eacp::Motion
