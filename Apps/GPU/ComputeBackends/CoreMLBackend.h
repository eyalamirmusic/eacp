#pragma once

#include "Backends.h"

namespace ComputeBackendsDemo
{
// Whether this build has a Core ML backend.
bool hasCoreML();

// Unavailable for a kernel with no Core ML version, and without hasCoreML().
OwningPointer<Backend> makeCoreMLBackend(KernelKind kernel,
                                         CoreMLUnits units,
                                         const BlockFormat& format,
                                         const KernelParameters& initialParameters);
} // namespace ComputeBackendsDemo
