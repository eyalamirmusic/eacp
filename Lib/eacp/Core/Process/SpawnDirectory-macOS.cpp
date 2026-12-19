#include "SpawnDirectory-Posix.h"

namespace eacp::Processes
{
bool addSpawnWorkingDirectory(posix_spawn_file_actions_t& actions,
                              const std::string& directory)
{
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
    return posix_spawn_file_actions_addchdir_np(&actions, directory.c_str()) == 0;
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
}
} // namespace eacp::Processes
