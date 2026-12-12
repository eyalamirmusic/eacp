// Keeps the app data directory - FilePath::appDataDirectory(), under which
// every appSupportDirectory() lies - across reloads of the page. A --pre-js on
// every web executable that can run in a page (eacp_web_link_options): before
// main() it mounts Emscripten's IDBFS on that directory, $XDG_DATA_HOME or
// $HOME/.local/share as the program will read them (a page's own preRun may
// set either in ENV first), and holds the program back with a run dependency
// until what the origin's IndexedDB holds for it has been read in. From then
// on IDBFS's autoPersist writes a file back once it is closed, and a rename,
// an unlink, a new directory or a removed one as it happens, a turn later; the
// page being hidden or left writes everything back at once as well. Under
// node, which has no IndexedDB, nothing is mounted and the directory is the
// in-memory one, as it is everywhere when Module.eacpPersistentStorage is
// false.

Module['preRun'] = [].concat(Module['preRun'] || [], [function()
{
    if (Module['eacpPersistentStorage'] === false || typeof indexedDB === 'undefined'
        || typeof FS === 'undefined' || typeof IDBFS === 'undefined')
        return;

    var report = function(text)
    {
        (Module['printErr'] || console.error)(text);
    };

    var env = typeof ENV !== 'undefined' ? ENV : {};
    var home = (env['HOME'] || '/home/web_user').replace(/(.)\/$/, '$1');
    var directory = env['XDG_DATA_HOME'] || home + '/.local/share';
    var mount;

    try
    {
        FS.mkdirTree(directory);
        mount = FS.mount(IDBFS, {autoPersist: true}, directory).mount;
    }
    catch (error)
    {
        report('eacp: ' + directory + ' is not kept across reloads: ' + error);
        return;
    }

    // IDBFS closes its database as the runtime exits, which would fail a sync
    // still under way - a file saved just before Apps::quit() - and throw in
    // the page; it is closed once the last sync has finished instead. A sync
    // started after the exit (autoPersist's, a turn after the write) opens it
    // again, and the page's end closes it.
    var syncing = 0;
    var quitRequested = false;
    var quit = IDBFS.quit;

    // IDBFS's own syncfs lists the files in memory, then waits for the
    // database's list. The program runs meanwhile, so a file it renames or
    // removes in between - a partial download put in place - is then missing,
    // and the error raised for it calls into the program, which may have
    // exited by then (an abort in a Debug build). Here the database is read
    // first and the files in memory listed and written out in the same turn,
    // with nothing running in between.
    var syncfs = function(syncedMount, populate, callback)
    {
        IDBFS.getRemoteSet(syncedMount, function(error, remote)
        {
            if (error)
                return callback(error);

            IDBFS.getLocalSet(syncedMount, function(error, local)
            {
                if (error)
                    return callback(error);

                IDBFS.reconcile(populate ? remote : local,
                                populate ? local : remote,
                                callback);
            });
        });
    };

    IDBFS.syncfs = function(syncedMount, populate, callback)
    {
        ++syncing;

        syncfs(syncedMount, populate, function(error)
        {
            if (--syncing === 0 && quitRequested)
            {
                quitRequested = false;
                quit();
            }

            callback(error);
        });
    };

    IDBFS.quit = function()
    {
        if (syncing > 0)
            quitRequested = true;
        else
            quit();
    };

    var persist = function()
    {
        IDBFS.syncfs(mount, false, function(error)
        {
            if (error)
                report('eacp: could not save ' + directory + ': ' + error);
        });
    };

    // Reading it in makes every file it holds, which autoPersist would write
    // back - from a set still being read in, deleting from the database what
    // has not arrived yet - so it waits until the whole of it is here.
    var queuePersist = IDBFS.queuePersist;
    IDBFS.queuePersist = function() {};

    addRunDependency('eacp-persistent-storage');

    IDBFS.syncfs(mount, true, function(error)
    {
        IDBFS.queuePersist = queuePersist;

        if (error)
            report('eacp: could not read ' + directory + ' back: ' + error);

        if (typeof addEventListener === 'function')
        {
            addEventListener('pagehide', persist);
            addEventListener('visibilitychange', function()
            {
                if (document.visibilityState === 'hidden')
                    persist();
            });
        }

        removeRunDependency('eacp-persistent-storage');
    });
}]);
