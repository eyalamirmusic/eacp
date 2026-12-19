#include "DynamicLibrary.h"
#include "DynamicLibraryPlatform.h"
#include "../Platform/ScopedAutoReleasePool.h"
#include "../Threads/EventLoop.h"
#include "../Threads/Mutex.h"
#include "../Utils/Singleton.h"

#include <map>
#include <memory>
#include <utility>

namespace eacp::Plugins
{
namespace
{
struct LoadedImage
{
    void* handle = nullptr;
    int referenceCount = 0;
};

struct ImageRegistry
{
    Threads::Mutex mutex;
    std::map<std::string, LoadedImage> images;
};

// Never destroyed: a DynamicLibrary kept for the whole process closes into it.
ImageRegistry& registry()
{
    return Singleton::getImmortal<ImageRegistry>();
}
} // namespace

DynamicLibrary::DynamicLibrary(const FilePath& pathToOpen)
{
    open(pathToOpen);
}

DynamicLibrary::~DynamicLibrary()
{
    close();
}

DynamicLibrary::DynamicLibrary(DynamicLibrary&& other) noexcept
    : handle(std::exchange(other.handle, nullptr))
    , path(std::exchange(other.path, {}))
    , error(std::exchange(other.error, {}))
{
}

DynamicLibrary& DynamicLibrary::operator=(DynamicLibrary&& other) noexcept
{
    if (this != &other)
    {
        close();
        handle = std::exchange(other.handle, nullptr);
        path = std::exchange(other.path, {});
        error = std::exchange(other.error, {});
    }

    return *this;
}

bool DynamicLibrary::open(const FilePath& pathToOpen)
{
    close();
    error.clear();

    auto guard = Threads::ScopedLock {registry().mutex};
    auto& entry = registry().images[pathToOpen.str()];

    if (entry.handle == nullptr)
    {
        entry.handle = Detail::loadImage(pathToOpen);

        if (entry.handle == nullptr)
        {
            error = Detail::lastLoadError();
            registry().images.erase(pathToOpen.str());
            return false;
        }
    }

    ++entry.referenceCount;
    handle = entry.handle;
    path = pathToOpen.str();
    return true;
}

void DynamicLibrary::close()
{
    if (handle == nullptr)
        return;

    {
        auto guard = Threads::ScopedLock {registry().mutex};
        auto found = registry().images.find(path);

        if (found != registry().images.end() && --found->second.referenceCount == 0)
        {
            Detail::unloadImage(found->second.handle);
            registry().images.erase(found);
        }
    }

    handle = nullptr;
    path.clear();
}

bool DynamicLibrary::isOpen() const
{
    return handle != nullptr;
}

void* DynamicLibrary::findSymbol(const std::string& name) const
{
    if (handle == nullptr)
        return nullptr;

    return Detail::findImageSymbol(handle, name);
}

const std::string& DynamicLibrary::lastError() const
{
    return error;
}

void unload(DynamicLibrary library, const Callback& quiesce)
{
    {
        auto pool = ScopedAutoReleasePool {};
        quiesce();
    }

    if (!Threads::isEventLoopRunning())
        return;

    auto shared = std::make_shared<DynamicLibrary>(std::move(library));
    Threads::callAsync([shared] { shared->close(); });
}
} // namespace eacp::Plugins
