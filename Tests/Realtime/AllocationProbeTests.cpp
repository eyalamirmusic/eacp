#include "Common.h"

#include <stdexcept>

using namespace nano;
using namespace eacp;

namespace RealtimeTests
{
auto tAllocationInsideCppRuntimeIsOwn =
    test("Realtime/allocationInsideCppRuntimeIsOwn") = []
{
    auto violations = Violations {};

    {
        auto probe = AllocationProbe {violations};
        auto error = std::runtime_error {"copied by the runtime"};
    }

    check(violations.count > 0);
    check(violations.ownCount == violations.count);
};
} // namespace RealtimeTests
