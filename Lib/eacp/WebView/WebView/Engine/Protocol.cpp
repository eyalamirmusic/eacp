#include "Protocol.h"

#include <Miro/Json.h>

#include <concepts>
#include <exception>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace eacp::Graphics::WebEngine
{
namespace
{
template <typename T>
concept CarriesBody = requires(T& message) {
    { message.body } -> std::same_as<Body&>;
};

void appendLength(std::string& out, std::uint32_t value)
{
    for (auto index = 0; index < 4; ++index)
        out.push_back((char) ((value >> (index * 8)) & 0xff));
}

std::uint32_t readLength(std::string_view bytes)
{
    auto value = std::uint32_t {0};

    for (auto index = 0; index < 4; ++index)
        value |= (std::uint32_t) (unsigned char) bytes[(std::size_t) index]
                 << (index * 8);

    return value;
}

template <typename Variant>
std::string_view bodyOf(const Variant& message)
{
    return std::visit(
        [](const auto& alternative) -> std::string_view
        {
            using T = std::decay_t<decltype(alternative)>;

            if constexpr (CarriesBody<T>)
                return {reinterpret_cast<const char*>(alternative.body.data()),
                        (std::size_t) alternative.body.size()};
            else
                return {};
        },
        message);
}

template <typename Variant>
void attachBody(Variant& message, Body body)
{
    std::visit(
        [&body](auto& alternative)
        {
            using T = std::decay_t<decltype(alternative)>;

            if constexpr (CarriesBody<T>)
                alternative.body = std::move(body);
        },
        message);
}

template <typename Variant>
std::string encodeVariant(const Variant& message)
{
    auto json = Miro::toJSONString(message);
    auto body = bodyOf(message);

    if (json.size() > maxFrameJsonSize || body.size() > maxFrameBodySize)
        throw std::runtime_error("WebEngine: message too large to frame");

    auto frame = std::string {};
    frame.reserve(frameHeaderSize + json.size() + body.size());
    appendLength(frame, (std::uint32_t) json.size());
    appendLength(frame, (std::uint32_t) body.size());
    frame += json;
    frame += body;
    return frame;
}

template <typename... Ts>
bool isAlternativeName(const std::variant<Ts...>*, std::string_view tag)
{
    return ((Miro::Detail::typeNameOf<Ts>() == tag) || ...);
}

template <typename Variant>
std::optional<Variant> decodeVariant(Frame frame)
{
    try
    {
        auto json = Miro::Json::parse(frame.json);

        if (!json.isObject() || json.asObject().size() != 1)
            return std::nullopt;

        auto& tag = json.asObject().begin()->first;

        if (!isAlternativeName(static_cast<const Variant*>(nullptr), tag))
            return std::nullopt;

        auto message = Variant {};
        Miro::fromJSON(message, json);
        attachBody(message, std::move(frame.body));
        return message;
    }
    catch (const std::exception&)
    {
        return std::nullopt;
    }
}
} // namespace

std::string encodeFrame(const Command& command)
{
    return encodeVariant(command);
}

std::string encodeFrame(const Event& event)
{
    return encodeVariant(event);
}

std::optional<Command> decodeCommand(Frame frame)
{
    return decodeVariant<Command>(std::move(frame));
}

std::optional<Event> decodeEvent(Frame frame)
{
    return decodeVariant<Event>(std::move(frame));
}

void FrameReader::append(std::string_view bytes)
{
    if (failed)
        return;

    if (readOffset > 0 && readOffset == buffer.size())
    {
        buffer.clear();
        readOffset = 0;
    }

    buffer.append(bytes);
}

std::optional<Frame> FrameReader::next()
{
    if (failed)
        return std::nullopt;

    auto pending = std::string_view {buffer}.substr(readOffset);

    if (pending.size() < (std::size_t) frameHeaderSize)
        return std::nullopt;

    auto jsonSize = readLength(pending);
    auto bodySize = readLength(pending.substr(4));

    if (jsonSize > maxFrameJsonSize || bodySize > maxFrameBodySize)
    {
        failed = true;
        return std::nullopt;
    }

    auto total = (std::size_t) frameHeaderSize + jsonSize + bodySize;

    if (pending.size() < total)
        return std::nullopt;

    auto frame = Frame {};
    frame.json = std::string {pending.substr(frameHeaderSize, jsonSize)};

    auto body = pending.substr(frameHeaderSize + jsonSize, bodySize);
    frame.body.assign(body.begin(), body.end());

    readOffset += total;

    if (readOffset * 2 > buffer.size())
    {
        buffer.erase(0, readOffset);
        readOffset = 0;
    }

    return frame;
}

bool FrameReader::hasFailed() const
{
    return failed;
}
} // namespace eacp::Graphics::WebEngine
