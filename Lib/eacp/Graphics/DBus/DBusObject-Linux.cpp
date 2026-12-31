#include "DBusObject-Linux.h"

#include <eacp/Core/Utils/Strings.h>

namespace eacp::Graphics::DBus
{
namespace
{
constexpr auto propertiesInterface = "org.freedesktop.DBus.Properties";
constexpr auto introspectableInterface = "org.freedesktop.DBus.Introspectable";

constexpr auto introspectionStart =
    R"(<!DOCTYPE node PUBLIC "-//freedesktop//DTD D-BUS Object Introspection 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd">
<node>
 <interface name="org.freedesktop.DBus.Introspectable">
  <method name="Introspect"><arg type="s" direction="out"/></method>
 </interface>
 <interface name="org.freedesktop.DBus.Properties">
  <method name="Get">
   <arg type="s" direction="in"/>
   <arg type="s" direction="in"/>
   <arg type="v" direction="out"/>
  </method>
  <method name="GetAll">
   <arg type="s" direction="in"/>
   <arg type="a{sv}" direction="out"/>
  </method>
  <method name="Set">
   <arg type="s" direction="in"/>
   <arg type="s" direction="in"/>
   <arg type="v" direction="in"/>
  </method>
 </interface>
)";

// A call may leave its interface out, and then only the member picks it.
bool isAddressedTo(Message& call, const std::string& interface)
{
    auto requested = getInterface(call);
    return requested.empty() || requested == interface;
}

MessagePtr invalidArgsError(Message& call)
{
    return makeError(
        call, Errors::invalidArgs, "Wrong arguments for " + getMember(call));
}

std::string argumentElements(const Vector<std::string>& types,
                             const std::string& attributes)
{
    auto xml = std::string {};

    for (const auto& type: types)
        xml += "   <arg type=\"" + type + "\"" + attributes + "/>\n";

    return xml;
}
} // namespace

Property textProperty(std::string name, std::string value)
{
    return {std::move(name),
            "s",
            [value = std::move(value)](Writer& writer) { writer.string(value); }};
}

void writeProperties(Writer& writer, const Vector<Property>& properties)
{
    writer.array("{sv}",
                 [&](Writer& entries)
                 {
                     for (const auto& property: properties)
                         entries.dictEntry(
                             [&property](Writer& entry)
                             {
                                 entry.string(property.name);
                                 entry.variant(property.signature, property.write);
                             });
                 });
}

MessagePtr Object::respondTo(Message& call) const
{
    if (getPath(call) != path)
        return {};

    if (isAddressedTo(call, introspectableInterface)
        && getMember(call) == "Introspect")
    {
        auto reply = makeReply(call);
        Writer {*reply}.string(introspect());
        return reply;
    }

    if (isAddressedTo(call, propertiesInterface))
        if (auto reply = respondToPropertyCall(call))
            return reply;

    if (isAddressedTo(call, interface))
        if (auto reply = respondToOwnCall(call))
            return reply;

    auto requested = getInterface(call);
    auto known = requested.empty()
                 || requested == interface || requested == propertiesInterface
                 || requested == introspectableInterface;

    if (!known)
        return makeError(
            call, Errors::unknownInterface, "No interface " + requested);

    return makeError(call, Errors::unknownMethod, "No method " + getMember(call));
}

MessagePtr Object::respondToPropertyCall(Message& call) const
{
    auto member = getMember(call);

    if (member != "Get" && member != "GetAll" && member != "Set")
        return {};

    auto expected = member == "Get" ? "ss" : member == "GetAll" ? "s" : "ssv";

    if (getSignature(call) != expected)
        return invalidArgsError(call);

    auto reader = Reader {call};
    auto requested = reader.string();

    if (!requested.empty() && requested != interface)
        return makeError(
            call, Errors::unknownInterface, "No interface " + requested);

    if (member == "GetAll")
        return getAllProperties(call);

    auto name = reader.string();
    auto* property = findProperty(name);

    if (property == nullptr)
        return makeError(call, Errors::unknownProperty, "No property " + name);

    if (member == "Set")
        return makeError(call, Errors::propertyReadOnly, name + " is read-only");

    auto reply = makeReply(call);
    Writer {*reply}.variant(property->signature, property->write);
    return reply;
}

MessagePtr Object::getAllProperties(Message& call) const
{
    auto reply = makeReply(call);
    auto writer = Writer {*reply};
    writeProperties(writer, properties);
    return reply;
}

MessagePtr Object::respondToOwnCall(Message& call) const
{
    auto member = getMember(call);

    for (const auto& method: methods)
    {
        if (method.name != member)
            continue;

        if (getSignature(call) != Strings::join(method.inputs, ""))
            return invalidArgsError(call);

        return method.call(call);
    }

    return {};
}

MessagePtr Object::makeSignal(const std::string& name) const
{
    return DBus::makeSignal(path, interface, name);
}

const Property* Object::findProperty(const std::string& name) const
{
    for (const auto& property: properties)
        if (property.name == name)
            return &property;

    return nullptr;
}

std::string Object::introspect() const
{
    auto xml = std::string {introspectionStart};
    xml += " <interface name=\"" + interface + "\">\n";

    for (const auto& property: properties)
        xml += "  <property name=\"" + property.name + "\" type=\""
               + property.signature + "\" access=\"read\"/>\n";

    for (const auto& method: methods)
        xml += "  <method name=\"" + method.name + "\">\n"
               + argumentElements(method.inputs, " direction=\"in\"")
               + argumentElements(method.outputs, " direction=\"out\"")
               + "  </method>\n";

    for (const auto& signal: signals)
        xml += "  <signal name=\"" + signal.name + "\">\n"
               + argumentElements(signal.arguments, "") + "  </signal>\n";

    return xml + " </interface>\n</node>\n";
}
} // namespace eacp::Graphics::DBus
