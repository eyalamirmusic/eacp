#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string_view>
#include <unistd.h>

// The program the WasmJob cases run, one behaviour per first argument: a
// standalone module that Emscripten's C library serves over WASI. That library
// opens no files there, so the file calls are WASI's own.

#define WASI_FUNCTION(name)                                                         \
    __attribute__((import_module("wasi_snapshot_preview1"), import_name(#name)))

extern "C"
{
    WASI_FUNCTION(path_open)
    int wasiPathOpen(int directory,
                     int lookupFlags,
                     const char* path,
                     std::size_t pathSize,
                     int openFlags,
                     std::uint64_t rights,
                     std::uint64_t inheritedRights,
                     int flags,
                     int* file);

    WASI_FUNCTION(path_create_directory)
    int wasiCreateDirectory(int directory, const char* path, std::size_t pathSize);

    WASI_FUNCTION(path_unlink_file)
    int wasiUnlink(int directory, const char* path, std::size_t pathSize);

    WASI_FUNCTION(path_rename)
    int wasiRename(int fromDirectory,
                   const char* from,
                   std::size_t fromSize,
                   int toDirectory,
                   const char* to,
                   std::size_t toSize);

    WASI_FUNCTION(path_filestat_get)
    int wasiStatus(int directory,
                   int lookupFlags,
                   const char* path,
                   std::size_t pathSize,
                   std::uint64_t* status);

    WASI_FUNCTION(fd_readdir)
    int wasiReadDirectory(int file,
                          void* buffer,
                          std::size_t size,
                          std::uint64_t cookie,
                          std::size_t* used);
}

namespace
{
constexpr auto root = 3;
constexpr auto createFlag = 1;
constexpr auto truncateFlag = 8;
constexpr auto appendFlag = 1;
constexpr auto allRights = std::uint64_t {(1 << 30) - 1};
constexpr auto writeRight = std::uint64_t {1 << 6};
constexpr auto isDirectory = 31;
constexpr auto noSuchFile = 44;
constexpr auto alreadyExists = 20;
constexpr auto outsideRoot = 76;

void require(bool condition, const char* what)
{
    if (condition)
        return;

    std::fprintf(stderr, "failed: %s\n", what);
    std::exit(1);
}

int openPath(std::string_view path,
             int openFlags = 0,
             int flags = 0,
             std::uint64_t rights = allRights)
{
    auto file = -1;
    auto error = wasiPathOpen(root,
                              0,
                              path.data(),
                              path.size(),
                              openFlags,
                              rights,
                              allRights,
                              flags,
                              &file);
    return error == 0 ? file : -error;
}

int createDirectory(std::string_view path)
{
    return wasiCreateDirectory(root, path.data(), path.size());
}

void writeText(int file, std::string_view text)
{
    require(write(file, text.data(), text.size()) == (ssize_t) text.size(), "write");
}

void printEverything(int argc, char** argv)
{
    for (auto index = 0; index < argc; ++index)
        std::printf("[%s]", argv[index]);

    std::printf("[%s]", std::getenv("NAME"));

    for (auto character = std::getchar(); character != EOF;
         character = std::getchar())
        std::putchar(character);
}

void printOneCharacterInTwoWrites()
{
    writeText(STDOUT_FILENO, "h\xc3");
    writeText(STDOUT_FILENO, "\xa9!");
}

void copyInputToOutput()
{
    char bytes[64];
    auto input = openPath("in/data.bin");
    require(input > root, "open the input");

    auto size = read(input, bytes, sizeof(bytes));
    require(size == 4, "read the input");
    require(read(input, bytes, sizeof(bytes)) == 0, "the input's end");
    require(lseek(input, 1, SEEK_SET) == 1, "seek");
    require(read(input, bytes + 1, 3) == 3, "read again");
    require(close(input) == 0, "close");

    require(createDirectory("/out") == 0, "make a directory");
    require(createDirectory("out") == alreadyExists, "make it twice");

    auto output = openPath("./out/../out/copy.bin", createFlag | truncateFlag);
    require(output > root, "open the output");
    writeText(output, {bytes, 4});
    require(lseek(output, 6, SEEK_SET) == 6, "seek past the end");
    writeText(output, "end");
    close(output);

    auto appended = openPath("out/copy.bin", 0, appendFlag);
    writeText(appended, "+");
    close(appended);
}

void checkDirectoryAndStatus()
{
    std::uint64_t status[8];
    constexpr auto copy = std::string_view {"out/copy.bin"};
    require(wasiStatus(root, 0, copy.data(), copy.size(), status) == 0, "status");
    require(status[4] == 10, "the size in the status");

    unsigned char entries[256];
    auto used = std::size_t {0};
    require(openPath("out") == -isDirectory, "a directory is not written");
    auto directory = openPath("out", 0, 0, allRights & ~writeRight);
    require(wasiReadDirectory(directory, entries, sizeof(entries), 0, &used) == 0,
            "read the directory");

    constexpr auto headerSize = std::size_t {24};
    constexpr auto name = std::string_view {"copy.bin"};
    require(used == headerSize + name.size(), "one entry");
    require(std::memcmp(entries + headerSize, name.data(), name.size()) == 0,
            "the entry's name");
}

void checkRemovalAndRenaming()
{
    constexpr auto path = std::string_view {"temporary"};
    constexpr auto renamed = std::string_view {"out/renamed"};

    close(openPath(path, createFlag));
    require(wasiRename(
                root, path.data(), path.size(), root, renamed.data(), renamed.size())
                == 0,
            "rename");
    require(openPath(path) == -noSuchFile, "the old name is gone");
    require(wasiUnlink(root, renamed.data(), renamed.size()) == 0, "unlink");
    require(openPath(renamed) == -noSuchFile, "the file is gone");
    require(openPath("../outside") == -outsideRoot, "nothing above the root");
}

void useFiles()
{
    copyInputToOutput();
    checkDirectoryAndStatus();
    checkRemovalAndRenaming();
}

[[noreturn]] void runForever()
{
    std::puts("started");
    static volatile auto turns = 0u;

    while (true)
        turns = turns + 1;
}

__attribute__((noinline)) int recurse(int depth)
{
    static volatile auto limit = -1;
    return depth == limit ? 0 : recurse(depth + 1) + limit;
}
} // namespace

int main(int argc, char** argv)
{
    const auto behaviour = std::string_view {argc > 1 ? argv[1] : ""};

    if (behaviour == "print")
        printEverything(argc, argv);
    else if (behaviour == "split")
        printOneCharacterInTwoWrites();
    else if (behaviour == "files")
        useFiles();
    else if (behaviour == "loop")
        runForever();
    else if (behaviour == "trap")
        __builtin_trap();
    else if (behaviour == "recurse")
        return recurse(0);

    std::fputs("error text", stderr);
    std::exit(7);
}
