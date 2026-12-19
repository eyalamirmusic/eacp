#pragma once

#include <eacp/Core/Utils/Environment.h>

namespace eacp::Testing
{
// True under EACP_TEST_FULL_STRESS=1, which the nightly CI run sets.
inline bool isFullStress()
{
    return eacp::getEnvFlag("EACP_TEST_FULL_STRESS");
}

template <typename T>
T stressSize(T quick, T full)
{
    return isFullStress() ? full : quick;
}
} // namespace eacp::Testing
