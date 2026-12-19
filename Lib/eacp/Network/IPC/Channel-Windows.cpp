#include "ChannelInternal.h"

#include <eacp/Core/Utils/Strings.h>
#include <eacp/Core/Utils/UniqueHandle-Windows.h>

#include <aclapi.h>

namespace eacp::IPC::detail
{
namespace
{
constexpr auto pipeBufferSize = DWORD {1} << 20;

[[noreturn]] void fail(const std::string& context, DWORD reason)
{
    throw Error(context + ": Windows error " + std::to_string(reason));
}

[[noreturn]] void fail(const std::string& context)
{
    fail(context, ::GetLastError());
}

class Operation
{
public:
    Operation()
    {
        overlapped.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);

        if (overlapped.hEvent == nullptr)
            fail("cannot create a channel I/O event");
    }

    ~Operation() { ::CloseHandle(overlapped.hEvent); }

    Operation(const Operation&) = delete;
    Operation& operator=(const Operation&) = delete;

    OVERLAPPED* get() { return &overlapped; }
    HANDLE event() const { return overlapped.hEvent; }

private:
    OVERLAPPED overlapped = {};
};

bool completed(HANDLE pipe, Operation& operation, DWORD& transferred, DWORD& reason)
{
    if (::GetOverlappedResult(pipe, operation.get(), &transferred, TRUE) != 0)
        return true;

    reason = ::GetLastError();
    return false;
}

std::wstring pipePath(const std::string& safeName)
{
    return Strings::widen("\\\\.\\pipe\\eacp.channels." + safeName);
}

class CurrentUserOnlyPipeSecurity
{
public:
    CurrentUserOnlyPipeSecurity()
    {
        auto token = Windows::UniqueHandle {};

        if (::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, token.put()) == 0)
            fail("cannot open the process token");

        auto size = DWORD {0};

        if (::GetTokenInformation(token.get(), TokenUser, user, sizeof(user), &size)
            == 0)
            fail("cannot resolve the current user");

        token.reset();

        auto access = EXPLICIT_ACCESSW {};
        access.grfAccessPermissions = GENERIC_READ | GENERIC_WRITE;
        access.grfAccessMode = SET_ACCESS;
        access.grfInheritance = NO_INHERITANCE;
        access.Trustee.TrusteeForm = TRUSTEE_IS_SID;
        access.Trustee.TrusteeType = TRUSTEE_IS_USER;
        access.Trustee.ptstrName = (LPWCH) ((TOKEN_USER*) user)->User.Sid;

        if (::SetEntriesInAclW(1, &access, nullptr, &acl) != ERROR_SUCCESS)
            fail("cannot build the channel ACL");

        ::InitializeSecurityDescriptor(&descriptor, SECURITY_DESCRIPTOR_REVISION);
        ::SetSecurityDescriptorDacl(&descriptor, TRUE, acl, FALSE);

        attributes.nLength = sizeof(attributes);
        attributes.lpSecurityDescriptor = &descriptor;
        attributes.bInheritHandle = FALSE;
    }

    ~CurrentUserOnlyPipeSecurity()
    {
        if (acl != nullptr)
            ::LocalFree(acl);
    }

    CurrentUserOnlyPipeSecurity(const CurrentUserOnlyPipeSecurity&) = delete;
    CurrentUserOnlyPipeSecurity&
        operator=(const CurrentUserOnlyPipeSecurity&) = delete;

    SECURITY_ATTRIBUTES* get() { return &attributes; }

private:
    alignas(TOKEN_USER) BYTE user[sizeof(TOKEN_USER) + SECURITY_MAX_SID_SIZE] = {};
    PACL acl = nullptr;
    SECURITY_DESCRIPTOR descriptor = {};
    SECURITY_ATTRIBUTES attributes = {};
};

NativeChannel createInstance(const std::string& safeName, bool first)
{
    auto security = CurrentUserOnlyPipeSecurity {};

    auto open = (DWORD) (PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED
                         | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0));

    auto pipe = ::CreateNamedPipeW(pipePath(safeName).c_str(),
                                   open,
                                   PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT
                                       | PIPE_REJECT_REMOTE_CLIENTS,
                                   PIPE_UNLIMITED_INSTANCES,
                                   pipeBufferSize,
                                   pipeBufferSize,
                                   0,
                                   security.get());

    if (pipe == INVALID_HANDLE_VALUE)
        fail("cannot create channel '" + safeName + "'");

    return (NativeChannel) (std::intptr_t) pipe;
}

bool clientArrived(DWORD reason)
{
    return reason == ERROR_PIPE_CONNECTED || reason == ERROR_NO_DATA;
}

bool endOfStream(DWORD reason)
{
    return reason == ERROR_BROKEN_PIPE || reason == ERROR_NO_DATA
           || reason == ERROR_OPERATION_ABORTED;
}

bool waitForClient(HANDLE pipe, HANDLE wake, Time::MS timeout)
{
    auto operation = Operation {};

    if (::ConnectNamedPipe(pipe, operation.get()) != 0)
        return true;

    auto reason = ::GetLastError();

    if (clientArrived(reason))
        return true;

    if (reason != ERROR_IO_PENDING)
        fail("cannot wait for a channel client", reason);

    auto wait = timeout.count <= 0 ? INFINITE : (DWORD) timeout.count;
    HANDLE waitOn[] = {operation.event(), wake};
    auto count = wake != nullptr ? DWORD {2} : DWORD {1};

    if (::WaitForMultipleObjects(count, waitOn, FALSE, wait) == WAIT_OBJECT_0)
    {
        auto transferred = DWORD {0};

        if (completed(pipe, operation, transferred, reason))
            return true;

        if (clientArrived(reason))
            return true;

        fail("cannot wait for a channel client", reason);
    }

    ::CancelIoEx(pipe, operation.get());

    auto transferred = DWORD {0};

    if (completed(pipe, operation, transferred, reason))
        return true;

    return clientArrived(reason);
}
} // namespace

NativeChannel channelTryConnect(const std::string& safeName)
{
    auto handle = ::CreateFileW(pipePath(safeName).c_str(),
                                GENERIC_READ | GENERIC_WRITE,
                                0,
                                nullptr,
                                OPEN_EXISTING,
                                FILE_FLAG_OVERLAPPED | SECURITY_SQOS_PRESENT
                                    | SECURITY_IDENTIFICATION,
                                nullptr);

    if (handle != INVALID_HANDLE_VALUE)
        return (NativeChannel) (std::intptr_t) handle;

    auto reason = ::GetLastError();

    if (reason == ERROR_FILE_NOT_FOUND || reason == ERROR_PIPE_BUSY)
        return invalidChannel;

    fail("cannot connect to channel '" + safeName + "'");
}

NativeChannel channelBind(const std::string& safeName)
{
    return createInstance(safeName, true);
}

ChannelWaker channelWakerCreate()
{
    auto event = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);

    if (event == nullptr)
        fail("cannot create a channel waker");

    auto handle = (std::intptr_t) event;
    return {handle, handle};
}

void channelWakerSignal(const ChannelWaker& waker) noexcept
{
    if (waker.signalWith != -1)
        ::SetEvent((HANDLE) waker.signalWith);
}

void channelWakerClose(ChannelWaker& waker) noexcept
{
    if (waker.waitOn != -1)
        ::CloseHandle((HANDLE) waker.waitOn);

    waker = {};
}

NativeChannel channelAccept(NativeChannel& listener,
                            const std::string& safeName,
                            const ChannelWaker& waker,
                            Time::MS timeout)
{
    auto wake = waker.waitOn != -1 ? (HANDLE) waker.waitOn : nullptr;

    if (!waitForClient((HANDLE) listener, wake, timeout))
        return invalidChannel;

    auto connected = listener;
    listener = createInstance(safeName, false);
    return connected;
}

int channelSend(NativeChannel channel, const char* data, int length)
{
    auto pipe = (HANDLE) channel;
    auto toWrite = (DWORD) length;
    auto operation = Operation {};
    auto written = DWORD {0};

    if (::WriteFile(pipe, data, toWrite, &written, operation.get()) != 0)
        return (int) written;

    auto reason = ::GetLastError();

    if (reason != ERROR_IO_PENDING)
        fail("cannot send on channel", reason);

    if (!completed(pipe, operation, written, reason))
        fail("cannot send on channel", reason);

    return (int) written;
}

int channelReceive(NativeChannel channel, char* buffer, int length)
{
    auto pipe = (HANDLE) channel;
    auto toRead = (DWORD) length;
    auto operation = Operation {};
    auto received = DWORD {0};

    if (::ReadFile(pipe, buffer, toRead, &received, operation.get()) != 0)
        return (int) received;

    auto reason = ::GetLastError();

    if (reason == ERROR_IO_PENDING && completed(pipe, operation, received, reason))
        return (int) received;

    if (endOfStream(reason))
        return 0;

    fail("cannot receive on channel", reason);
}

void channelCancel(NativeChannel channel) noexcept
{
    if (channel != invalidChannel)
        ::CancelIoEx((HANDLE) channel, nullptr);
}

void channelClose(NativeChannel channel) noexcept
{
    if (channel == invalidChannel)
        return;

    ::FlushFileBuffers((HANDLE) channel);
    ::CloseHandle((HANDLE) channel);
}

void channelServerClose(NativeChannel listener, const std::string&) noexcept
{
    if (listener != invalidChannel)
        ::CloseHandle((HANDLE) listener);
}

} // namespace eacp::IPC::detail
