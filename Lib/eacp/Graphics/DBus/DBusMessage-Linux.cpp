#include "DBusMessage-Linux.h"

#include <eacp/Core/Utils/Strings.h>

#include <new>

namespace eacp::Graphics::DBus
{
namespace
{
const Library& messageLibrary()
{
    return *Library::get();
}

void requireDBusMemory(bool succeeded)
{
    if (!succeeded)
        throw std::bad_alloc();
}

MessagePtr ownedMessage(Message* message)
{
    requireDBusMemory(message != nullptr);
    return MessagePtr {message};
}

std::string textOrEmpty(const char* text)
{
    return text != nullptr ? std::string {text} : std::string {};
}
} // namespace

void ReleaseMessage::operator()(Message* message) const
{
    messageLibrary().messageUnref(message);
}

MessagePtr makeCall(const std::string& destination,
                    const std::string& path,
                    const std::string& interface,
                    const std::string& method)
{
    return ownedMessage(messageLibrary().messageNewMethodCall(
        destination.c_str(), path.c_str(), interface.c_str(), method.c_str()));
}

MessagePtr makeReply(Message& call)
{
    return ownedMessage(messageLibrary().messageNewMethodReturn(&call));
}

MessagePtr makeError(Message& call, const std::string& name, const std::string& text)
{
    return ownedMessage(
        messageLibrary().messageNewError(&call, name.c_str(), text.c_str()));
}

MessagePtr makeSignal(const std::string& path,
                      const std::string& interface,
                      const std::string& name)
{
    return ownedMessage(messageLibrary().messageNewSignal(
        path.c_str(), interface.c_str(), name.c_str()));
}

bool isMethodCall(Message& message)
{
    return messageLibrary().messageGetType(&message)
           == (int) MessageType::MethodCall;
}

bool isSignal(Message& message)
{
    return messageLibrary().messageGetType(&message) == (int) MessageType::Signal;
}

std::string getPath(Message& message)
{
    return textOrEmpty(messageLibrary().messageGetPath(&message));
}

std::string getInterface(Message& message)
{
    return textOrEmpty(messageLibrary().messageGetInterface(&message));
}

std::string getMember(Message& message)
{
    return textOrEmpty(messageLibrary().messageGetMember(&message));
}

std::string getSender(Message& message)
{
    return textOrEmpty(messageLibrary().messageGetSender(&message));
}

std::string getSignature(Message& message)
{
    return textOrEmpty(messageLibrary().messageGetSignature(&message));
}

std::string getErrorName(Message& message)
{
    return textOrEmpty(messageLibrary().messageGetErrorName(&message));
}

Writer::Writer(Message& message)
{
    messageLibrary().iterInitAppend(&message, &iterator);
}

void Writer::basic(int type, const void* value)
{
    requireDBusMemory(messageLibrary().iterAppendBasic(&iterator, type, value) != 0);
}

void Writer::string(const std::string& value)
{
    auto valid = Strings::sanitizeUtf8(value);
    auto* text = valid.c_str();
    basic('s', &text);
}

void Writer::objectPath(const std::string& value)
{
    auto* text = value.c_str();
    basic('o', &text);
}

void Writer::int32(std::int32_t value)
{
    basic('i', &value);
}

void Writer::uint32(std::uint32_t value)
{
    basic('u', &value);
}

void Writer::boolean(bool value)
{
    auto asBool = Bool {value};
    basic('b', &asBool);
}

void Writer::bytes(const Vector<std::uint8_t>& values)
{
    array("y",
          [&](Writer& contents)
          {
              if (values.empty())
                  return;

              auto* data = &values.front();
              requireDBusMemory(messageLibrary().iterAppendFixedArray(
                                    &contents.iterator, 'y', &data, values.size())
                                != 0);
          });
}

void Writer::container(int type, const char* contents, const Fill& fill)
{
    auto inner = Writer {};
    requireDBusMemory(messageLibrary().iterOpenContainer(
                          &iterator, type, contents, &inner.iterator)
                      != 0);
    fill(inner);
    requireDBusMemory(messageLibrary().iterCloseContainer(&iterator, &inner.iterator)
                      != 0);
}

void Writer::array(const std::string& elementSignature, const Fill& fill)
{
    container('a', elementSignature.c_str(), fill);
}

void Writer::structure(const Fill& fill)
{
    container('r', nullptr, fill);
}

void Writer::dictEntry(const Fill& fill)
{
    container('e', nullptr, fill);
}

void Writer::variant(const std::string& signature, const Fill& fill)
{
    container('v', signature.c_str(), fill);
}

Reader::Reader(Message& message)
    : atEnd(messageLibrary().iterInit(&message, &iterator) == 0)
{
}

int Reader::currentType()
{
    return atEnd ? 0 : messageLibrary().iterGetArgType(&iterator);
}

void Reader::advance()
{
    atEnd = atEnd || messageLibrary().iterNext(&iterator) == 0;
}

bool Reader::read(int type, void* value)
{
    auto matches = currentType() == type;

    if (matches)
        messageLibrary().iterGetBasic(&iterator, value);

    advance();
    return matches;
}

Reader Reader::contents()
{
    auto inner = Reader {};
    auto type = currentType();

    if (type == 'v' || type == 'a' || type == 'r' || type == 'e')
    {
        messageLibrary().iterRecurse(&iterator, &inner.iterator);
        inner.atEnd = messageLibrary().iterGetArgType(&inner.iterator) == 0;
    }

    advance();
    return inner;
}

std::string Reader::string()
{
    const char* text = nullptr;
    return read('s', &text) ? textOrEmpty(text) : std::string {};
}

std::int32_t Reader::int32()
{
    auto value = std::int32_t {};
    read('i', &value);
    return value;
}

std::uint32_t Reader::uint32()
{
    auto value = std::uint32_t {};
    read('u', &value);
    return value;
}

bool Reader::boolean()
{
    auto value = Bool {};
    read('b', &value);
    return value != 0;
}
} // namespace eacp::Graphics::DBus
