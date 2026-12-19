#pragma once

// Weak "cannot suspend" in eacp-core; eacp-core-nested-pump replaces them.
extern "C"
{
    bool eacpWebHasNestedPump();

    // False inside a handler the browser calls directly.
    bool eacpWebCanSuspend();

    // A negative timeout waits until woken. A wake with nobody suspended is kept
    // for the next suspension, which then returns at once.
    void eacpWebSuspendUntilWoken(double timeoutMs);
    void eacpWebWakeSuspended();
}
