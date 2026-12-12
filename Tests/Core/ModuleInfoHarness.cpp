// Fixture for ModuleInfoTests: prints this executable's role and application
// path, after `--chdir <directory>` when given one.
#include <eacp/Core/Plugins/ModuleInfo.h>
#include <eacp/Core/Utils/Console.h>
#include <eacp/Core/Utils/Files.h>

#include <filesystem>
#include <string_view>

int main(int argc, char** argv)
{
    if (argc > 2 && std::string_view {argv[1]} == "--chdir")
        std::filesystem::current_path(argv[2]);

    eacp::Console::print(eacp::Plugins::isDynamicLibrary() ? "plugin"
                                                           : "standalone");
    eacp::Console::print(eacp::Files::applicationPath().str());

    return 0;
}
