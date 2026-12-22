#include "AsyncPipelines.h"

#include "../WebGPU/WebGPUContext.h"

namespace eacp::GPU
{
bool AsyncPipelines::isSupported()
{
    return true;
}

AsyncPipelines::Stats AsyncPipelines::stats(Device& device)
{
    return getWebGPUContext(device).pipelines().stats();
}

AsyncPipelines::Scope::Scope(Device& device)
    : openScopes(getWebGPUContext(device).pipelines().getOpenScopes())
{
    ++*openScopes;
}

AsyncPipelines::Scope::~Scope()
{
    --*openScopes;
}
} // namespace eacp::GPU
