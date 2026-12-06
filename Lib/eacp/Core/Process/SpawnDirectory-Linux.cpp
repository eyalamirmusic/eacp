#include "SpawnDirectory-Posix.h"

#include <dlfcn.h>

namespace eacp::Processes
{
// glibc has the call from 2.29 only, Bionic from API 34 only (and hides its
// declaration below the API level a build targets), so it is looked up at run
// time: where it is missing, a spawn with a working directory fails.
bool addSpawnWorkingDirectory(posix_spawn_file_actions_t& actions,
                              const std::string& directory)
{
    using AddChdir = int (*)(posix_spawn_file_actions_t*, const char*);

    static auto* const addChdir = reinterpret_cast<AddChdir>(
        dlsym(RTLD_DEFAULT, "posix_spawn_file_actions_addchdir_np"));

    return addChdir != nullptr && addChdir(&actions, directory.c_str()) == 0;
}
} // namespace eacp::Processes
