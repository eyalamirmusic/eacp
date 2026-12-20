#include <eacp/Core/Core.h>

// The app data directory kept across a reload of the page. The first run
// finds it mounted on IndexedDB, writes a file into appSupportDirectory() in
// place and one through a rename (writeFileAtomically), waits for both to
// reach the database and reloads the page; the run after the reload must find
// both as they were written. Under node there is no IndexedDB, and the
// directory is the in-memory one. Exits 0 when every check held.

using namespace eacp;

extern "C"
{
    int eacp_test_storage_is_persistent(const char* path);
    int eacp_test_storage_has_indexed_db();
    int eacp_test_storage_reloaded();
    void eacp_test_storage_reload();

    // eacp_test_storage_stored() is -1 until the check ends, then 1 when the
    // database holds both paths, else 0.
    void eacp_test_storage_check_stored(const char* database,
                                        const char* first,
                                        const char* second);
    int eacp_test_storage_stored();

    // eacp_test_storage_writing_back() is 1 from the moment an IDBFS
    // write-back starts.
    void eacp_test_storage_watch_write_back();
    int eacp_test_storage_writing_back();

    // Keeps a read-write transaction on the database busy for `ms`, so a
    // write-back that starts meanwhile waits for it;
    // eacp_test_storage_holding() is 1 once it holds the database.
    void eacp_test_storage_hold_database(const char* database, int ms);
    int eacp_test_storage_holding();
}

namespace
{
constexpr auto storageText = "kept across a reload";
constexpr auto storageAtomicText = "written through a rename";
} // namespace

struct PersistentStorageHarness
{
    PersistentStorageHarness()
    {
        Console::print(Strings::concat("app support: ", folder.str()));

        auto persistent =
            eacp_test_storage_is_persistent(dataRoot.str().c_str()) != 0;

        if (eacp_test_storage_has_indexed_db() == 0)
        {
            Console::print("no IndexedDB: the directory is the in-memory one");
            check(!persistent, "nothing is mounted on it");
            scope.call([this] { finish(nullptr); });
            return;
        }

        check(persistent, "the app data directory is mounted on IndexedDB");

        if (!persistent)
        {
            scope.call([this] { finish(nullptr); });
            return;
        }

        scope.callAfter(Time::MS {10000}, [this] { finish("timed out"); });

        if (eacp_test_storage_reloaded() != 0)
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
        eacp_test_storage_check_stored(
            dataRoot.str().c_str(), plain.str().c_str(), atomic.str().c_str());

        scope.callAfter(Time::MS {50},
                        [this, attempts]
                        {
                            auto stored = eacp_test_storage_stored();

                            if (stored == 1)
                            {
                                Console::print("ok   both files reached IndexedDB");
                                return eacp_test_storage_reload();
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

        eacp_test_storage_hold_database(dataRoot.str().c_str(), 500);
        writeWhileHeld(0);
    }

    // A file gone while a write-back that saw it is still waiting for the
    // database, and the program ended before the write-back goes on, as
    // OnlineResource renames its partial download and a console app quits:
    // the write-back must not call into the exited runtime.
    void writeWhileHeld(int attempts)
    {
        if (eacp_test_storage_holding() == 0 && attempts < 200)
        {
            scope.callAfter(Time::MS {1},
                            [this, attempts] { writeWhileHeld(attempts + 1); });
            return;
        }

        check(attempts < 200, "a test transaction holds the database");
        eacp_test_storage_watch_write_back();
        Files::writeFile(vanishing, storageText);
        quitWhileWritingBack(0);
    }

    void quitWhileWritingBack(int attempts)
    {
        if (eacp_test_storage_writing_back() == 0 && attempts < 200)
        {
            scope.callAfter(Time::MS {1},
                            [this, attempts]
                            { quitWhileWritingBack(attempts + 1); });
            return;
        }

        check(attempts < 200, "a write-back starts after a write");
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
    FilePath vanishing = folder / "vanishing.txt";

    int failures = 0;
    bool finished = false;
    Threads::AsyncScope scope;
};

int main()
{
    return Apps::run<PersistentStorageHarness>();
}
