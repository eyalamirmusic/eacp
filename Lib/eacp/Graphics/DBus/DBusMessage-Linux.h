#pragma once

#include "DBusLibrary-Linux.h"

#include <eacp/Core/Utils/Containers.h>

#include <functional>
#include <memory>
#include <string>

namespace eacp::Graphics::DBus
{
// Everything here needs Library::get() to have returned a library.

struct ReleaseMessage
{
    void operator()(Message* message) const;
};

using MessagePtr = std::unique_ptr<Message, ReleaseMessage>;

MessagePtr makeCall(const std::string& destination,
                    const std::string& path,
                    const std::string& interface,
                    const std::string& method);
MessagePtr makeReply(Message& call);
MessagePtr
    makeError(Message& call, const std::string& name, const std::string& text);
MessagePtr makeSignal(const std::string& path,
                      const std::string& interface,
                      const std::string& name);

bool isMethodCall(Message& message);
bool isSignal(Message& message);

// Empty when the message has no such field.
std::string getPath(Message& message);
std::string getInterface(Message& message);
std::string getMember(Message& message);
std::string getSender(Message& message);
std::string getSignature(Message& message);
std::string getErrorName(Message& message);

// Appends arguments to a message. Text is made valid UTF-8 first, since
// libdbus aborts the process on anything else.
class Writer
{
public:
    using Fill = std::function<void(Writer&)>;

    explicit Writer(Message& message);

    void string(const std::string& value);
    void objectPath(const std::string& value);
    void int32(std::int32_t value);
    void uint32(std::uint32_t value);
    void boolean(bool value);
    void bytes(const Vector<std::uint8_t>& values);

    void array(const std::string& elementSignature, const Fill& fill);
    void structure(const Fill& fill);
    void dictEntry(const Fill& fill);
    void variant(const std::string& signature, const Fill& fill);

private:
    Writer() = default;

    void basic(int type, const void* value);
    void container(int type, const char* contents, const Fill& fill);

    MessageIterator iterator;
};

// Reads arguments in order. Reading a type the message does not hold there
// gives an empty value and moves on.
class Reader
{
public:
    explicit Reader(Message& message);

    std::string string();
    std::int32_t int32();
    std::uint32_t uint32();
    bool boolean();

    // The values inside the variant, array, structure or dictionary entry
    // here. Empty for anything else.
    Reader contents();

    bool isAtEnd() const { return atEnd; }

private:
    Reader() = default;

    int currentType();
    void advance();
    bool read(int type, void* value);

    MessageIterator iterator;
    bool atEnd = true;
};
} // namespace eacp::Graphics::DBus
