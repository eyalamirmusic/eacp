#include <eacp/Core/Core.h>

#include <emscripten/emscripten.h>

// The app data directory kept across a reload of the page. The first run
// finds it mounted on IndexedDB, writes a file into appSupportDirectory() in
// place and one through a rename (writeFileAtomically), waits for both to
// reach the database and reloads the page; the run after the reload must find
// both as they were written. Under node there is no IndexedDB, and the
// directory is the in-memory one. Exits 0 when every check held.

using namespace eacp;

namespace
{
// clang-format off
EM_JS(int, storageIsPersistent, (const char* path), {
    if (typeof IDBFS === 'undefined') return 0;
    try {
        return FS.lookupPath(UTF8ToString(path)).node.mount.type === IDBFS ? 1 : 0;
    } catch (e) {
        return 0;
    }
});

EM_JS(int, storageHasIndexedDB, (), {
    return typeof indexedDB !== 'undefined' ? 1 : 0;
});

EM_JS(int, storageReloaded, (), {
    if (typeof sessionStorage === 'undefined') return 0;
    const reloaded = sessionStorage.getItem('eacpPersistentStorageHarness') === '1';
    sessionStorage.removeItem('eacpPersistentStorageHarness');
    return reloaded ? 1 : 0;
});

EM_JS(void, storageReload, (), {
    sessionStorage.setItem('eacpPersistentStorageHarness', '1');
    location.reload();
});

// Sets Module.eacpStored to 1 once the database holds both paths, else 0.
EM_JS(void, storageCheckStored, (const char* database, const char* first,
                                 const char* second), {
    const keys = [UTF8ToString(first), UTF8ToString(second)];
    Module['eacpStored'] = -1;
    const request = indexedDB.open(UTF8ToString(database));
    request.onerror = () => { Module['eacpStored'] = 0; };
    request.onsuccess = () => {
        const db = request.result;
        let found = 0;
        try {
            const transaction = db.transaction(['FILE_DATA'], 'readonly');
            const store = transaction.objectStore('FILE_DATA');
            for (const key of keys) {
                const get = store.getKey(key);
                get.onsuccess = () => { if (get.result !== undefined) ++found; };
            }
            transaction.oncomplete = () => {
                db.close();
                Module['eacpStored'] = found === keys.length ? 1 : 0;
            };
        } catch (e) {
            db.close();
            Module['eacpStored'] = 0;
        }
    };
});

EM_JS(int, storageStored, (), {
    return Module['eacpStored'];
});
// clang-format on

constexpr auto storageText = "kept across a reload";
constexpr auto storageAtomicText = "written through a rename";
} // namespace

struct PersistentStorageHarness
{
    PersistentStorageHarness()
    {
        Console::print(Strings::concat("app support: ", folder.str()));

        auto persistent = storageIsPersistent(dataRoot.str().c_str()) != 0;

        if (storageHasIndexedDB() == 0)
        {
            Console::print("no IndexedDB: the directory is the in-memory one");
            check(!persistent, "nothing is mounted on it");
            Threads::callAsync([this] { finish(nullptr); });
            return;
        }

        check(persistent, "the app data directory is mounted on IndexedDB");

        if (!persistent)
        {
            Threads::callAsync([this] { finish(nullptr); });
            return;
        }

        Threads::callAfter(Time::MS {10000}, [this] { finish("timed out"); });

        if (storageReloaded() != 0)
        {
            checkAfterReload();
            return;
        }

        check(!Files::exists(plain), "a fresh page starts with nothing saved");

        Files::createDirectories(folder);
        Files::writeFile(plain, storageText);
        Files::writeFileAtomically(atomic, storageAtomicText);
        waitUntilStored(0);
    }

    void waitUntilStored(int attempts)
    {
        storageCheckStored(
            dataRoot.str().c_str(), plain.str().c_str(), atomic.str().c_str());

        Threads::callAfter(
            Time::MS {50},
            [this, attempts]
            {
                auto stored = storageStored();

                if (stored == 1)
                {
                    Console::print("ok   both files reached IndexedDB");
                    return storageReload();
                }

                if (attempts > 100)
                    return finish("the files never reached IndexedDB");

                waitUntilStored(attempts + 1);
            });
    }

    void checkAfterReload()
    {
        check(Files::readFile(plain) == storageText,
              "a file written in place is there after a reload");
        check(Files::readFile(atomic) == storageAtomicText,
              "a file written through a rename is there after a reload");

        Files::removeAll(folder);
        finish(nullptr);
    }

    void check(bool condition, const char* what)
    {
        Console::print(Strings::concat(condition ? "ok   " : "FAIL ", what));

        if (!condition)
            ++failures;
    }

    void finish(const char* reason)
    {
        if (finished)
            return;

        finished = true;

        if (reason != nullptr)
            check(false, reason);

        Console::print(failures == 0 ? "PASS" : "FAIL");
        Apps::quit(failures == 0 ? 0 : 1);
    }

    FilePath dataRoot = FilePath::appDataDirectory();
    FilePath folder = FilePath::appSupportDirectory();
    FilePath plain = folder / "saved.txt";
    FilePath atomic = folder / "atomic.txt";

    int failures = 0;
    bool finished = false;
};

int main()
{
    return Apps::run<PersistentStorageHarness>();
}
