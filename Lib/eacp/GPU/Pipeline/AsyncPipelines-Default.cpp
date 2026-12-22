#include "AsyncPipelines.h"

namespace eacp::GPU
{
bool AsyncPipelines::isSupported()
{
    return false;
}

AsyncPipelines::Stats AsyncPipelines::stats(Device&)
{
    return {};
}

AsyncPipelines::Scope::Scope(Device&) {}

AsyncPipelines::Scope::~Scope() = default;
} // namespace eacp::GPU
