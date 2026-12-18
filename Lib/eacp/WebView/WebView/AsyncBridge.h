#pragma once

#include "../Common.h"

#include <eacp/Network/Rpc/AsyncCommand.h>

namespace eacp::Graphics
{

using Rpc::CommandExecution;
using Rpc::mapJson;
using Rpc::resolveWith;
using Rpc::runCommand;
using Rpc::runOnWorkerThread;

} // namespace eacp::Graphics
