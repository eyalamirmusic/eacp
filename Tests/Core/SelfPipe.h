#pragma once

#include <eacp/Core/Utils/UniqueFd.h>

// A self-pipe standing in for a display connection: poke makes the read end
// readable, drain empties it again.
struct SelfPipe
{
    void poke() const
    {
        char byte = 1;
        auto written = ::write(ends.writeEnd.get(), &byte, 1);
        (void) written;
    }

    void drain() const
    {
        char buffer[16];
        auto got = ::read(ends.readEnd.get(), buffer, sizeof(buffer));
        (void) got;
    }

    void closeWriteEnd() { ends.writeEnd.reset(); }

    int readFd() const { return ends.readEnd.get(); }

    eacp::Posix::FdPipe ends = eacp::Posix::openCloseOnExecPipe();
};
