#pragma once

#include "Common.h"

namespace eacp
{

// A copy taken under the lock setEnv and unsetEnv take.
Vector<std::string> copyEnvironmentEntries();

} // namespace eacp
