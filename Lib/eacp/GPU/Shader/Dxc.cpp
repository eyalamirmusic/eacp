#include "Dxc.h"

namespace eacp::GPU::Dxc
{
std::string_view stateName(State state)
{
    switch (state)
    {
        case State::disabled:
            return "disabled";
        case State::notLoaded:
            return "not loaded";
        case State::loading:
            return "loading";
        case State::loaded:
            return "loaded";
        case State::failed:
            return "failed";
        case State::unsupported:
            return "unsupported";
    }

    return "unknown";
}
} // namespace eacp::GPU::Dxc
