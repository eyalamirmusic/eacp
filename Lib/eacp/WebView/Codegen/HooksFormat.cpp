#include "HooksFormat.h"

#include <Miro/CommandExport/ResolvedTypes.h>

#include <eacp/Core/Utils/Strings.h>

#include <ResEmbed/ResEmbed.h>

#include <initializer_list>
#include <sstream>
#include <stdexcept>

namespace eacp::Graphics::Codegen
{

namespace
{

using Miro::CommandExport::CommandEntry;
using Miro::CommandExport::ResolvedTypes;
using Miro::CommandExport::resolveTypes;
using Miro::TypeTree::PrimitiveKind;
using Miro::TypeTree::TypeNode;

std::string_view tsPrimitiveLocal(PrimitiveKind kind)
{
    switch (kind)
    {
        case PrimitiveKind::Boolean:
            return "boolean";
        case PrimitiveKind::String:
            return "string";
        case PrimitiveKind::Number:
        case PrimitiveKind::Integer:
        case PrimitiveKind::Int64:
            return "number";
    }
    return "unknown";
}

Vector<std::string_view> splitOnDot(std::string_view name)
{
    auto out = Vector<std::string_view> {};
    auto start = 0;

    for (auto i = 0; i < (int) name.size(); ++i)
    {
        if (name[i] == '.')
        {
            out.add(name.substr(start, i - start));
            start = i + 1;
        }
    }
    out.add(name.substr(start));

    return out;
}

// "clock.tick" → "ClockTick"
std::string toPascalConcat(std::string_view name)
{
    auto out = std::string {};
    for (auto seg: splitOnDot(name))
        out += Strings::capitalize(seg);
    return out;
}

// "clock.tick" → "clockTick"
std::string toCamelConcat(std::string_view name)
{
    auto segments = splitOnDot(name);
    if (segments.empty())
        return {};

    auto out = std::string {Strings::uncapitalize(segments.front())};
    for (auto i = 1; i < segments.size(); ++i)
        out += Strings::capitalize(segments[i]);
    return out;
}

// "prefix.local" → "prefix.getLocal"
std::string getCommandNameFor(std::string_view eventName)
{
    auto segments = splitOnDot(eventName);
    if (segments.empty())
        return {};

    auto out = std::string {};
    for (auto i = 0; i + 1 < segments.size(); ++i)
    {
        out += segments[i];
        out += '.';
    }
    out += "get";
    out += Strings::capitalize(segments.back());
    return out;
}

std::string stripTrailing(std::string s, std::string_view suffix)
{
    if (s.size() >= suffix.size()
        && std::string_view {s}.substr(s.size() - suffix.size()) == suffix)
        s.resize(s.size() - suffix.size());

    return s;
}

const TypeNode* findRootByQualified(Span<const TypeNode> roots,
                                    std::string_view qualified)
{
    for (auto& r: roots)
        if (r.qualifiedName == qualified)
            return &r;

    return nullptr;
}

const TypeNode::Field* findField(const TypeNode& node, std::string_view name)
{
    for (auto& f: node.fields)
        if (f.name == name)
            return &f;

    return nullptr;
}

struct KeyedInfo
{
    const TypeNode* itemType = nullptr;
    std::string_view keyTsType;
};

std::optional<KeyedInfo> resolveKeyedInfo(const TypeNode& payload,
                                          const EventEntry& event)
{
    if (!event.isKeyed)
        return std::nullopt;

    auto* collField = findField(payload, event.collectionField);
    if (collField == nullptr || collField->type == nullptr)
        return std::nullopt;

    auto& collNode = *collField->type;
    if (collNode.shape != TypeNode::Shape::Array || collNode.inner == nullptr)
        return std::nullopt;

    auto& itemNode = *collNode.inner;
    if (itemNode.shape != TypeNode::Shape::Object)
        return std::nullopt;

    auto* keyField = findField(itemNode, event.keyField);
    if (keyField == nullptr || keyField->type == nullptr)
        return std::nullopt;

    auto& keyNode = *keyField->type;
    if (keyNode.shape != TypeNode::Shape::Primitive)
        return std::nullopt;

    return KeyedInfo {&itemNode, tsPrimitiveLocal(keyNode.primitive)};
}

bool commandExists(Span<const CommandEntry> commands, std::string_view name)
{
    for (auto& c: commands)
        if (c.name == name)
            return true;

    return false;
}

std::string initialJsonFor(const EventEntry& event)
{
    if (!event.defaultPayloadJson)
        return "{}";

    return Miro::Json::print(event.defaultPayloadJson());
}

struct TemplateField
{
    std::string_view name;
    std::string_view value;
};

std::string loadTemplate(const std::string& fileName)
{
    auto view = ResEmbed::get(fileName, "EacpWebViewCodegen");
    if (!view)
        throw std::runtime_error("eacp-webview-codegen: embedded template "
                                 + fileName + " not found");
    return view.toString();
}

std::string_view valueFor(const std::string& fileName,
                          std::initializer_list<TemplateField> fields,
                          std::string_view name)
{
    for (auto& field: fields)
        if (field.name == name)
            return field.value;

    throw std::runtime_error("eacp-webview-codegen: " + fileName
                             + " has no value for {{" + std::string {name} + "}}");
}

std::string fillTemplate(const std::string& fileName,
                         std::initializer_list<TemplateField> fields)
{
    auto text = loadTemplate(fileName);
    auto out = std::string {};
    auto pos = std::string::size_type {0};

    while (true)
    {
        auto open = text.find("{{", pos);
        if (open == std::string::npos)
            break;

        auto close = text.find("}}", open + 2);
        if (close == std::string::npos)
            break;

        auto name = std::string_view {text}.substr(open + 2, close - open - 2);

        out.append(text, pos, open - pos);
        out += valueFor(fileName, fields, name);
        pos = close + 2;
    }

    out.append(text, pos);
    return out;
}

} // namespace

std::string formatHooksModule(Span<TypeNode> typeRoots,
                              Span<const CommandEntry> commands,
                              Span<const EventEntry> events,
                              std::string_view /*baseName*/)
{
    auto resolved = resolveTypes(typeRoots);

    auto body = std::ostringstream {};
    auto usedKeyed = false;
    auto usedBridge = false;
    auto usedNative = false;

    for (auto& event: events)
    {
        auto* payloadNode =
            findRootByQualified(typeRoots, event.payloadQualifiedName);
        if (payloadNode == nullptr)
            continue;

        auto getCmdName = getCommandNameFor(event.name);
        auto hasGetCmd = commandExists(commands, getCmdName);
        auto fetchAccess = std::string {"backend."} + getCmdName;
        auto stateHookName = "use" + toPascalConcat(event.name);
        auto initialJson = initialJsonFor(event);

        if (event.isKeyed && hasGetCmd)
        {
            auto keyed = resolveKeyedInfo(*payloadNode, event);
            if (!keyed)
                continue;

            auto itemTypeName = resolved.nameFor(keyed->itemType->qualifiedName,
                                                 keyed->itemType->typeName);
            auto idsBase = stripTrailing(itemTypeName, "Item");
            auto storeVar = toCamelConcat(event.name) + "Store";

            body << '\n'
                 << fillTemplate("keyed-store.ts",
                                 {{"storeVar", storeVar},
                                  {"event", event.name},
                                  {"fetch", fetchAccess},
                                  {"initial", initialJson},
                                  {"collectionField", event.collectionField},
                                  {"keyField", event.keyField},
                                  {"stateHook", stateHookName},
                                  {"idsBase", idsBase},
                                  {"itemType", itemTypeName}});

            usedKeyed = true;
            continue;
        }

        if (hasGetCmd)
        {
            body << '\n'
                 << fillTemplate("bridge-store.ts",
                                 {{"stateHook", stateHookName},
                                  {"event", event.name},
                                  {"fetch", fetchAccess},
                                  {"initial", initialJson}});

            usedBridge = true;
            continue;
        }

        body << '\n'
             << fillTemplate("native-event.ts",
                             {{"stateHook", stateHookName},
                              {"event", event.name},
                              {"initial", initialJson}});

        usedNative = true;
    }

    auto out = std::ostringstream {};
    out << loadTemplate("hooks-header.ts");

    if (!usedKeyed && !usedBridge && !usedNative)
    {
        out << '\n' << loadTemplate("hooks-empty.ts");
        return out.str();
    }

    auto backendImports = Vector<std::string> {"backend"};
    if (usedBridge || usedKeyed)
        backendImports.add("isBackendAvailable");

    auto reactImports = Vector<std::string> {};
    if (usedBridge)
        reactImports.add("makeBridgeStore");
    if (usedKeyed)
        reactImports.add("makeKeyedStore");
    if (usedNative)
        reactImports.add("makeNativeEvent");

    out << '\n'
        << fillTemplate("hooks-imports.ts",
                        {{"backendImports", Strings::join(backendImports, ", ")},
                         {"reactImports", Strings::join(reactImports, ", ")}});

    out << body.str();

    return out.str();
}

} // namespace eacp::Graphics::Codegen
