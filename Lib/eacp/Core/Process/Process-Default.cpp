#include "Process.h"

namespace eacp::Processes
{
struct Process::Native
{
    explicit Native(const ProcessOptions&) {}

    bool launched() const { return false; }
    bool isRunning() const { return false; }
    long id() const { return -1; }

    bool writeToInput(const std::string&) { return false; }
    void closeInput() {}

    int wait() { return -1; }
    bool timedOut() const { return false; }
    void terminate() {}
    void kill() {}
    bool requestStop() { return false; }
    bool sendSignal(int) { return false; }

    std::string output() const { return {}; }
    std::string errorOutput() const { return {}; }
};

Process::Process(ProcessOptions options)
    : impl(std::move(options))
{
}

Process::~Process() = default;

bool Process::launched() const
{
    return impl->launched();
}

bool Process::isRunning() const
{
    return impl->isRunning();
}

long Process::id() const
{
    return impl->id();
}

bool Process::writeToInput(const std::string& data)
{
    return impl->writeToInput(data);
}

void Process::closeInput()
{
    impl->closeInput();
}

int Process::wait()
{
    return impl->wait();
}

bool Process::timedOut() const
{
    return impl->timedOut();
}

void Process::terminate()
{
    impl->terminate();
}

void Process::kill()
{
    impl->kill();
}

bool Process::requestStop()
{
    return impl->requestStop();
}

bool Process::sendSignal(int signal)
{
    return impl->sendSignal(signal);
}

std::string Process::output() const
{
    return impl->output();
}

std::string Process::errorOutput() const
{
    return impl->errorOutput();
}
} // namespace eacp::Processes
