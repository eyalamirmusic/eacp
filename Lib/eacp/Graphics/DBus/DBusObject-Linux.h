#pragma once

#include "DBusMessage-Linux.h"

namespace eacp::Graphics::DBus
{
namespace Errors
{
constexpr auto invalidArgs = "org.freedesktop.DBus.Error.InvalidArgs";
constexpr auto propertyReadOnly = "org.freedesktop.DBus.Error.PropertyReadOnly";
constexpr auto unknownInterface = "org.freedesktop.DBus.Error.UnknownInterface";
constexpr auto unknownMethod = "org.freedesktop.DBus.Error.UnknownMethod";
constexpr auto unknownProperty = "org.freedesktop.DBus.Error.UnknownProperty";
} // namespace Errors

struct Property
{
    std::string name;
    std::string signature;
    Writer::Fill write = [](Writer&) {};
};

Property textProperty(std::string name, std::string value);

// As an a{sv}.
void writeProperties(Writer& writer, const Vector<Property>& properties);

// Each argument is one complete type. `call` runs only when they match, and
// returns the reply or an error.
struct Method
{
    std::string name;
    Vector<std::string> inputs;
    Vector<std::string> outputs;
    std::function<MessagePtr(Message&)> call = [](Message&)
    { return MessagePtr {}; };
};

struct Signal
{
    std::string name;
    Vector<std::string> arguments;
};

// Also answers for its read-only properties and its introspection.
struct Object
{
    // Null when the call is for another path; otherwise a reply or an error.
    MessagePtr respondTo(Message& call) const;

    MessagePtr makeSignal(const std::string& name) const;

    std::string path;
    std::string interface;
    Vector<Property> properties;
    Vector<Method> methods;
    Vector<Signal> signals;

private:
    MessagePtr respondToPropertyCall(Message& call) const;
    MessagePtr respondToOwnCall(Message& call) const;
    MessagePtr getAllProperties(Message& call) const;
    const Property* findProperty(const std::string& name) const;
    std::string introspect() const;
};
} // namespace eacp::Graphics::DBus
