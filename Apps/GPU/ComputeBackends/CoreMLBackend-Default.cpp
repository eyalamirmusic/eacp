#include "CoreMLBackend.h"

namespace ComputeBackendsDemo
{
bool hasCoreML()
{
    return false;
}

OwningPointer<Backend> makeCoreMLBackend(KernelKind,
                                         CoreMLUnits,
                                         const BlockFormat&,
                                         const KernelParameters&)
{
    return makeUnavailableBackend("no Core ML on this platform");
}
} // namespace ComputeBackendsDemo
