// Fixture for Process/inheritStdio/streamsWhileRunning: prints its first
// argument to the stdout it inherited, flushes, and stays alive until it is
// killed or the process whose id is its second argument is gone. Only the
// test decides when it ends, and a test that dies first cannot orphan it.
#include <eacp/Core/Utils/Time.h>

#include <cstdio>
#include <string>

#ifdef _WIN32
#include <eacp/Core/Utils/UniqueHandle-Windows.h>
#else
#include <unistd.h>
#endif

namespace
{
void waitForParentToExit(long parent)
{
#ifdef _WIN32
    auto handle = eacp::Windows::UniqueHandle {
        OpenProcess(SYNCHRONIZE, FALSE, (DWORD) parent)};

    if (handle)
        WaitForSingleObject(handle.get(), INFINITE);
#else
    while (getppid() == (pid_t) parent)
        eacp::Time::sleep(eacp::Time::MS {50});
#endif
}
} // namespace

int main(int argc, char** argv)
{
    if (argc < 3)
        return 2;

    std::printf("%s\n", argv[1]);
    std::fflush(stdout);

    waitForParentToExit(std::stol(argv[2]));
    return 0;
}
