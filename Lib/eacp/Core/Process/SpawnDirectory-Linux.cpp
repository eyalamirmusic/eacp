#include "SpawnDirectory-Posix.h"

#include <dlfcn.h>

namespace eacp::Processes
{
bool addSpawnWorkingDirectory(posix_spawn_file_actions_t& actions,
                              const std::string& directory)
{
    using AddChdir = int (*)(posix_spawn_file_actions_t*, const char*);

    static auto* const addChdir = reinterpret_cast<AddChdir>(
        dlsym(RTLD_DEFAULT, "posix_spawn_file_actions_addchdir_np"));

    return addChdir != nullptr && addChdir(&actions, directory.c_str()) == 0;
}
} // namespace eacp::Processes
