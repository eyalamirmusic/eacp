#include "Common.h"
#include <eacp/Network/WebSocket/Protocol.h>

using namespace nano;

namespace WebSocketProtocolTests
{
using eacp::Vector;
using eacp::WebSocket::CloseStatus;
using eacp::WebSocket::Protocol::acceptKeyFor;
using eacp::WebSocket::Protocol::clientHandshakeRequest;
using eacp::WebSocket::Protocol::decode;
using eacp::WebSocket::Protocol::decodeClose;
using eacp::WebSocket::Protocol::encode;
using eacp::WebSocket::Protocol::encodeClose;
using eacp::WebSocket::Protocol::Error;
using eacp::WebSocket::Protocol::Frame;
using eacp::WebSocket::Protocol::Opcode;
using eacp::WebSocket::Protocol::parseUrl;
using eacp::WebSocket::Protocol::randomClientKey;
using eacp::WebSocket::Protocol::validateHandshakeResponse;

namespace ProtocolNames = eacp::WebSocket::Protocol;

namespace
{
Vector<int> protocolPayloadSizes()
{
    return {0, 1, 125, 126, 127, 65535, 65536, 200000};
}

Vector<Opcode> protocolOpcodes()
{
    return {Opcode::continuation,
            Opcode::text,
            Opcode::binary,
            Opcode::close,
            Opcode::ping,
            Opcode::pong};
}

bool protocolIsControl(Opcode opcode)
{
    return ((std::uint8_t) opcode & 0x08) != 0;
}

bool protocolRoundTrips(const Frame& frame, bool masked)
{
    auto wire = encode(frame, masked);
    auto decoded = decode(wire);

    return decoded.has_value() && decoded->consumed == (int) wire.size()
           && decoded->frame.opcode == frame.opcode
           && decoded->frame.fin == frame.fin
           && decoded->frame.payload == frame.payload;
}

bool protocolThrowsOn(std::string_view wire)
{
    try
    {
        decode(wire);
    }
    catch (const Error&)
    {
        return true;
    }

    return false;
}

constexpr auto protocolSampleKey = "dGhlIHNhbXBsZSBub25jZQ==";

std::string protocolUpgradeAnswer(const std::string& status,
                                  const std::string& acceptKey,
                                  const std::string& extraHeaders = {})
{
    return status + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
           + "Sec-WebSocket-Accept: " + acceptKey + "\r\n" + extraHeaders + "\r\n";
}

std::string protocolValidAnswer(const std::string& extraHeaders = {})
{
    return protocolUpgradeAnswer("HTTP/1.1 101 Switching Protocols",
                                 acceptKeyFor(protocolSampleKey),
                                 extraHeaders);
}

using ProtocolInbound = ProtocolNames::Inbound;
using ProtocolInboundKind = ProtocolNames::Inbound::Kind;

ProtocolNames::FrameReader protocolServerReader(std::int64_t maxSize = 1024)
{
    return ProtocolNames::FrameReader(ProtocolNames::Role::server, maxSize);
}

ProtocolNames::FrameReader protocolClientReader(std::int64_t maxSize = 1024)
{
    return ProtocolNames::FrameReader(ProtocolNames::Role::client, maxSize);
}

std::string protocolFromClient(Opcode opcode, bool fin, const std::string& payload)
{
    return encode({opcode, fin, payload}, true);
}

std::string protocolFromServer(Opcode opcode, bool fin, const std::string& payload)
{
    return encode({opcode, fin, payload}, false);
}

Vector<ProtocolInbound> protocolReadAll(ProtocolNames::FrameReader& reader,
                                        std::string_view bytes)
{
    auto inbound = Vector<ProtocolInbound>();
    reader.append(bytes);

    while (auto next = reader.next())
        inbound.add(std::move(*next));

    return inbound;
}

bool protocolFailsWith(const Vector<ProtocolInbound>& inbound, int code)
{
    return !inbound.empty() && inbound.back().kind == ProtocolInboundKind::failure
           && inbound.back().status.code == code;
}

// A masked frame header with a length byte no encoder here would write for
// the opcode: a control frame claiming 126 bytes, or one with FIN clear.
std::string protocolMaskedHeader(std::uint8_t first, std::uint8_t length)
{
    auto header = std::string();
    header.push_back((char) first);
    header.push_back((char) (0x80 | length));
    header.append(4, '\0');
    return header;
}

Vector<int> protocolMaskedPayloadSizes()
{
    auto sizes = Vector<int>();

    for (auto size = 0; size <= 70; ++size)
        sizes.add(size);

    for (auto size: {125, 126, 65535, 65536})
        sizes.add(size);

    return sizes;
}

std::string protocolMaskedBinaryHeader(int size)
{
    auto header = std::string("\x82");
    auto lengthBytes = size < 126 ? 0 : size <= 0xFFFF ? 2 : 8;
    auto lengthCode = lengthBytes == 0 ? size : lengthBytes == 2 ? 126 : 127;
    header.push_back((char) (0x80 | lengthCode));

    for (auto i = lengthBytes - 1; i >= 0; --i)
        header.push_back((char) ((std::uint64_t) size >> (8 * i)));

    return header;
}

std::string protocolMaskedBinaryWire(std::string_view key,
                                     const std::string& payload)
{
    auto wire = protocolMaskedBinaryHeader((int) payload.size());
    wire += key;

    for (auto i = std::size_t {0}; i < payload.size(); ++i)
        wire.push_back((char) (payload[i] ^ key[i % 4]));

    return wire;
}
} // namespace

auto tAcceptKeyVector = test("WebSocketProtocol/acceptKeyMatchesRfc6455") = []
{
    // RFC 6455 §1.3's worked example, which is also the SHA-1 and base64
    // implementations' only vector that matters.
    check(acceptKeyFor("dGhlIHNhbXBsZSBub25jZQ==")
          == "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=");
};

auto tAcceptKeyOtherVectors =
    test("WebSocketProtocol/acceptKeyHashesKnownInputs") = []
{
    // Independently computed against a reference SHA-1: the guarantee is that
    // the digest is right for inputs that straddle the 64-byte block boundary.
    check(acceptKeyFor("x3JJHMbDL1EzLkh9GBhXDw==")
          == "HSmrc0sMlYUkAGmm5OPpG2HaGWk=");
    check(acceptKeyFor("AAAAAAAAAAAAAAAAAAAAAA==")
          == "ICX+Yqv66kxgM0FcWaLWlFLwTAI=");
    check(acceptKeyFor("") == "Kfh9QIsMVZcl6xEPYxPHzW8SZ8w=");
};

auto tRoundTripSizes = test("WebSocketProtocol/roundTripsEverySizeAndOpcode") = []
{
    auto ok = true;

    for (auto opcode: protocolOpcodes())
    {
        for (auto size: protocolPayloadSizes())
        {
            if (protocolIsControl(opcode) && size > 125)
                continue;

            auto frame = Frame {opcode, true, pattern(0, size)};

            ok = ok && protocolRoundTrips(frame, false);
            ok = ok && protocolRoundTrips(frame, true);
        }
    }

    check(ok);
};

auto tRoundTripFragments = test("WebSocketProtocol/roundTripsANonFinalFrame") = []
{
    auto frame = Frame {Opcode::text, false, "half a message"};

    check(protocolRoundTrips(frame, false));
    check(protocolRoundTrips(frame, true));
};

auto tLengthForms = test("WebSocketProtocol/picksTheShortestLengthForm") = []
{
    check(encode({Opcode::text, true, std::string(125, 'a')}).size() == 125 + 2);
    check(encode({Opcode::text, true, std::string(126, 'a')}).size() == 126 + 4);
    check(encode({Opcode::text, true, std::string(65535, 'a')}).size() == 65535 + 4);
    check(encode({Opcode::text, true, std::string(65536, 'a')}).size()
          == 65536 + 10);
};

auto tMaskingChangesTheBytes =
    test("WebSocketProtocol/aMaskedFrameCarriesTheKeyAndHidesThePayload") = []
{
    auto payload = std::string(64, 'A');
    auto masked = encode({Opcode::binary, true, payload}, true);

    check(((std::uint8_t) masked[1] & 0x80) != 0);
    check(masked.size() == payload.size() + 2 + 4);
    check(masked.substr(6) != payload);
    check(decode(masked)->frame.payload == payload);
};

auto tMaskedRfcExample =
    test("WebSocketProtocol/decodesTheMaskedFrameOfRfc6455") = []
{
    auto wire = std::string("\x81\x85\x37\xFA\x21\x3D\x7F\x9F\x4D\x51\x58");
    auto decoded = decode(wire);

    check(decoded.has_value());
    check(decoded->frame.payload == "Hello");
};

auto tDecodesKnownMaskedFrames =
    test("WebSocketProtocol/decodesAKnownMaskedFrameOfEverySize") = []
{
    auto key = std::string("\x37\xFA\x21\x3D");

    for (auto size: protocolMaskedPayloadSizes())
    {
        auto payload = pattern(size, size);
        auto wire = protocolMaskedBinaryWire(key, payload);
        auto decoded = decode(wire);

        check(decoded.has_value());
        check(decoded->masked);
        check(decoded->consumed == (int) wire.size());
        check(decoded->frame.payload == payload);
    }
};

auto tEncodesTheMaskedWireBytes =
    test("WebSocketProtocol/encodesTheMaskedWireBytesOfEverySize") = []
{
    for (auto size: protocolMaskedPayloadSizes())
    {
        auto payload = pattern(size, size);
        auto wire = encode({Opcode::binary, true, payload}, true);
        auto key = wire.substr(protocolMaskedBinaryHeader(size).size(), 4);

        check(wire == protocolMaskedBinaryWire(key, payload));
        check(decode(wire)->frame.payload == payload);
    }
};

auto tTruncatedNeverThrows =
    test("WebSocketProtocol/aTruncatedFrameIsIncompleteAtEveryPrefix") = []
{
    auto ok = true;

    for (auto size: Vector<int> {0, 125, 126, 65536})
    {
        for (auto masked: {false, true})
        {
            auto wire = encode({Opcode::binary, true, pattern(0, size)}, masked);

            for (auto prefix = 0; prefix < (int) wire.size(); ++prefix)
            {
                auto decoded = std::optional<eacp::WebSocket::Protocol::Decoded>();

                try
                {
                    decoded = decode(
                        std::string_view(wire).substr(0, (std::size_t) prefix));
                }
                catch (const Error&)
                {
                    ok = false;
                }

                ok = ok && !decoded.has_value();
            }
        }
    }

    check(ok);
};

auto tTrailingBytesAreLeft =
    test("WebSocketProtocol/decodeConsumesOneFrameAndLeavesTheRest") = []
{
    auto first = encode({Opcode::text, true, "one"});
    auto second = encode({Opcode::text, true, "two"});

    auto decoded = decode(first + second);

    check(decoded.has_value());
    check(decoded->consumed == (int) first.size());
    check(decoded->frame.payload == "one");

    auto next = decode((first + second).substr((std::size_t) decoded->consumed));

    check(next.has_value());
    check(next->frame.payload == "two");
};

auto tMalformedHeaders = test("WebSocketProtocol/refusesHeadersNoPeerMaySend") = []
{
    check(protocolThrowsOn(std::string("\x40\x00", 2))); // RSV1 set
    check(protocolThrowsOn(std::string("\x20\x00", 2))); // RSV2 set
    check(protocolThrowsOn(std::string("\x10\x00", 2))); // RSV3 set
    check(protocolThrowsOn(std::string("\x83\x00", 2))); // opcode 3
    check(protocolThrowsOn(std::string("\x8B\x00", 2))); // opcode B
    check(protocolThrowsOn(std::string("\x08\x00", 2))); // fragmented close
    check(protocolThrowsOn(std::string("\x89\x7E", 2))); // ping of 126 bytes
    check(protocolThrowsOn(std::string("\x8A\x7F", 2))); // pong of 127+ bytes
};

auto tOversizedLength =
    test("WebSocketProtocol/refusesALengthWithItsHighBitSet") = []
{
    auto header =
        std::string("\x82\x7F", 2) + std::string("\xFF", 1) + std::string(7, '\0');

    check(protocolThrowsOn(header));
};

auto tCloseRoundTrip = test("WebSocketProtocol/closePayloadRoundTrips") = []
{
    auto encoded = encodeClose(1000, "done");
    auto status = decodeClose(encoded);

    check(encoded.size() == 6);
    check((std::uint8_t) encoded[0] == 0x03);
    check((std::uint8_t) encoded[1] == 0xE8);
    check(status.code == 1000);
    check(status.reason == "done");
};

auto tCloseEmpty = test("WebSocketProtocol/anEmptyClosePayloadIs1005") = []
{
    check(decodeClose("").code == 1005);
    check(decodeClose("").reason.empty());
    check(encodeClose(1005, "ignored").empty());
};

auto tCloseUtf8Reason = test("WebSocketProtocol/closeCarriesAUtf8Reason") = []
{
    auto reason = std::string("adiós — 見えない");
    auto status = decodeClose(encodeClose(4000, reason));

    check(status.code == 4000);
    check(status.reason == reason);
};

auto tCloseApplicationCodes =
    test("WebSocketProtocol/closeCarriesApplicationCodes") = []
{
    check(decodeClose(encodeClose(4999, "")).code == 4999);
    check(decodeClose(encodeClose(1001, "going away")).reason == "going away");
};

auto tCloseSingleByte = test("WebSocketProtocol/aOneBytePayloadIsRefused") = []
{
    auto threw = false;

    try
    {
        decodeClose(std::string("\x03", 1));
    }
    catch (const Error&)
    {
        threw = true;
    }

    check(threw);
};

auto tCloseThroughAFrame = test("WebSocketProtocol/aCloseFrameCarriesItsStatus") = []
{
    auto frame = Frame {Opcode::close, true, encodeClose(1001, "going away")};
    auto decoded = decode(encode(frame, true));

    check(decoded.has_value());
    check(decoded->frame.opcode == Opcode::close);

    auto status = decodeClose(decoded->frame.payload);

    check(status.code == 1001);
    check(status.reason == "going away");
};

auto tParseUrlParts = test("WebSocketProtocol/parseUrlSplitsAWsUrl") = []
{
    auto plain = parseUrl("ws://example.com/chat?room=1#top");

    check(plain.has_value());
    check(!plain->secure);
    check(plain->host == "example.com");
    check(plain->port == 80);
    check(plain->target == "/chat?room=1");

    auto secure = parseUrl("WSS://user@example.com:8443");

    check(secure.has_value());
    check(secure->secure);
    check(secure->host == "example.com");
    check(secure->port == 8443);
    check(secure->target == "/");

    auto query = parseUrl("ws://127.0.0.1:9?x=1");

    check(query.has_value());
    check(query->port == 9);
    check(query->target == "/?x=1");

    auto literal = parseUrl("wss://[::1]:9000/socket");

    check(literal.has_value());
    check(literal->host == "::1");
    check(literal->port == 9000);
    check(parseUrl("wss://[::1]/")->port == 443);
};

auto tParseUrlRefuses = test("WebSocketProtocol/parseUrlRefusesWhatIsNotWs") = []
{
    check(!parseUrl("http://example.com/").has_value());
    check(!parseUrl("example.com").has_value());
    check(!parseUrl("ws:///path").has_value());
    check(!parseUrl("ws://host:0/").has_value());
    check(!parseUrl("ws://host:65536/").has_value());
    check(!parseUrl("ws://host:12ab/").has_value());
    check(!parseUrl("ws://[::1/").has_value());
};

auto tRandomKey = test("WebSocketProtocol/aClientKeyIsSixteenRandomBytes") = []
{
    auto key = randomClientKey();
    auto decoded = eacp::Base64::decode(key);

    check(key.size() == 24);
    check(decoded.has_value() && decoded->size() == 16);
    check(randomClientKey() != key);
};

auto tRequestShape =
    test("WebSocketProtocol/theUpgradeRequestCarriesTheHandshake") = []
{
    auto options = eacp::WebSocket::Options();
    options.protocols.add("chat");
    options.protocols.add("superchat");
    options.headers["Origin"] = "https://eacp.test";
    options.headers["Sec-WebSocket-Key"] = "forged";
    options.headers["X-Injected"] = "a\r\nEvil: yes";

    auto request = clientHandshakeRequest(
        *parseUrl("ws://example.com:8080/chat?a=b"), protocolSampleKey, options);

    check(request.starts_with("GET /chat?a=b HTTP/1.1\r\n"));
    check(request.ends_with("\r\n\r\n"));
    check(eacp::Strings::contains(request, "\r\nHost: example.com:8080\r\n"));
    check(eacp::Strings::contains(request, "\r\nUpgrade: websocket\r\n"));
    check(eacp::Strings::contains(request, "\r\nConnection: Upgrade\r\n"));
    check(eacp::Strings::contains(request, "\r\nSec-WebSocket-Version: 13\r\n"));
    check(eacp::Strings::contains(request,
                                  std::string("\r\nSec-WebSocket-Key: ")
                                      + protocolSampleKey + "\r\n"));
    check(eacp::Strings::contains(
        request, "\r\nSec-WebSocket-Protocol: chat, superchat\r\n"));
    check(eacp::Strings::contains(request, "\r\nOrigin: https://eacp.test\r\n"));
    check(!eacp::Strings::contains(request, "forged"));
    check(!eacp::Strings::contains(request, "Evil"));
};

auto tRequestHostPort =
    test("WebSocketProtocol/theHostNamesThePortOnlyWhenNeeded") = []
{
    auto options = eacp::WebSocket::Options();

    auto hostOf = [&options](std::string_view url)
    { return clientHandshakeRequest(*parseUrl(url), "k", options); };

    check(eacp::Strings::contains(hostOf("ws://a.test/"), "\r\nHost: a.test\r\n"));
    check(
        eacp::Strings::contains(hostOf("ws://a.test:80/"), "\r\nHost: a.test\r\n"));
    check(eacp::Strings::contains(hostOf("wss://a.test:443/"),
                                  "\r\nHost: a.test\r\n"));
    check(eacp::Strings::contains(hostOf("wss://a.test:80/"),
                                  "\r\nHost: a.test:80\r\n"));
    check(eacp::Strings::contains(hostOf("ws://a.test:443/"),
                                  "\r\nHost: a.test:443\r\n"));
    check(eacp::Strings::contains(hostOf("ws://[::1]:9/"), "\r\nHost: [::1]:9\r\n"));
    check(
        !eacp::Strings::contains(hostOf("ws://a.test/"), "Sec-WebSocket-Protocol"));
};

auto tValidAnswer = test("WebSocketProtocol/aValidUpgradeAnswerIsAccepted") = []
{
    auto offered = Vector<std::string> {"chat", "superchat"};

    auto plain =
        validateHandshakeResponse(protocolValidAnswer(), protocolSampleKey, {});

    check(plain.ok);
    check(plain.error.empty());
    check(plain.protocol.empty());

    auto chosen = validateHandshakeResponse(
        protocolValidAnswer("Sec-WebSocket-Protocol: superchat\r\n"),
        protocolSampleKey,
        offered);

    check(chosen.ok);
    check(chosen.protocol == "superchat");
};

auto tAnswerIgnoresCase =
    test("WebSocketProtocol/theUpgradeAnswerIgnoresHeaderCase") = []
{
    auto answer = std::string("HTTP/1.1 101 Switching Protocols\r\n"
                              "upgrade: WebSocket\r\n"
                              "CONNECTION: keep-alive, upgrade\r\n"
                              "sec-websocket-accept: ")
                  + acceptKeyFor(protocolSampleKey) + "\r\n\r\n";

    check(validateHandshakeResponse(answer, protocolSampleKey, {}).ok);
};

auto tWrongAccept = test("WebSocketProtocol/aWrongAcceptKeyIsRefused") = []
{
    auto answer = protocolUpgradeAnswer("HTTP/1.1 101 Switching Protocols",
                                        acceptKeyFor("another key"));
    auto result = validateHandshakeResponse(answer, protocolSampleKey, {});

    check(!result.ok);
    check(eacp::Strings::contains(result.error, "Accept"));
};

auto tWrongStatus = test("WebSocketProtocol/anAnswerThatIsNot101IsRefused") = []
{
    auto notFound = protocolUpgradeAnswer("HTTP/1.1 404 Not Found",
                                          acceptKeyFor(protocolSampleKey));
    auto result = validateHandshakeResponse(notFound, protocolSampleKey, {});

    check(!result.ok);
    check(eacp::Strings::contains(result.error, "404"));
    check(!validateHandshakeResponse("garbage\r\n\r\n", protocolSampleKey, {}).ok);
    check(!validateHandshakeResponse("", protocolSampleKey, {}).ok);
};

auto tMissingUpgrade =
    test("WebSocketProtocol/anAnswerThatDoesNotUpgradeIsRefused") = []
{
    auto accept = acceptKeyFor(protocolSampleKey);

    auto noUpgrade = "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Accept: "
                     + accept + "\r\n\r\n";
    auto noConnection = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
                        "Sec-WebSocket-Accept: "
                        + accept + "\r\n\r\n";

    check(!validateHandshakeResponse(noUpgrade, protocolSampleKey, {}).ok);
    check(!validateHandshakeResponse(noConnection, protocolSampleKey, {}).ok);
};

auto tUnrequestedProtocol =
    test("WebSocketProtocol/aSubprotocolNobodyOfferedIsRefused") = []
{
    auto answer = protocolValidAnswer("Sec-WebSocket-Protocol: mqtt\r\n");

    auto offeredOthers =
        validateHandshakeResponse(answer, protocolSampleKey, {"chat"});
    auto offeredNone = validateHandshakeResponse(answer, protocolSampleKey, {});

    check(!offeredOthers.ok);
    check(eacp::Strings::contains(offeredOthers.error, "mqtt"));
    check(!offeredNone.ok);
};

auto tSendableHeaders =
    test("WebSocketProtocol/sendableHeadersDropWhatTheHandshakeOwns") = []
{
    auto headers = std::map<std::string, std::string> {
        {"Origin", "https://eacp.test"},
        {"Authorization", "Bearer token"},
        {"host", "elsewhere.test"},
        {"UPGRADE", "h2c"},
        {"Connection", "close"},
        {"Sec-WebSocket-Key", "forged"},
        {"sec-websocket-version", "8"},
        {"Sec-WebSocket-Protocol", "mqtt"},
        {"X-Injected", "a\r\nEvil: yes"},
        {"X-Bare-Newline", "a\nb"},
        {"X-Bad\rName", "value"},
        {"", "nameless"},
    };

    auto sendable = ProtocolNames::sendableHeaders(headers);

    check(sendable.size() == 2);
    check(sendable["Origin"] == "https://eacp.test");
    check(sendable["Authorization"] == "Bearer token");
};

auto tSendableHeadersEmpty =
    test("WebSocketProtocol/sendableHeadersOfNothingIsNothing") = []
{ check(ProtocolNames::sendableHeaders({}).empty()); };

auto tProtocolHeaderValue =
    test("WebSocketProtocol/theProtocolHeaderJoinsTheOffers") = []
{
    check(ProtocolNames::protocolHeaderValue({}).empty());
    check(ProtocolNames::protocolHeaderValue({"chat"}) == "chat");
    check(ProtocolNames::protocolHeaderValue({"chat", "superchat"})
          == "chat, superchat");
    check(ProtocolNames::protocolHeaderValue({"chat", "a\r\nEvil: yes", ""})
          == "chat");
};

auto tListHasToken = test("WebSocketProtocol/aHeaderListMatchesWholeTokens") = []
{
    check(ProtocolNames::listHasToken("Upgrade", "upgrade"));
    check(ProtocolNames::listHasToken("keep-alive, Upgrade", "upgrade"));
    check(ProtocolNames::listHasToken(" UPGRADE ,keep-alive", "upgrade"));
    check(!ProtocolNames::listHasToken("notupgrade", "upgrade"));
    check(!ProtocolNames::listHasToken("upgrade-insecure-requests", "upgrade"));
    check(!ProtocolNames::listHasToken("keep-alive", "upgrade"));
    check(!ProtocolNames::listHasToken("", "upgrade"));
};

auto tCloseReasonFits = test("WebSocketProtocol/aCloseReasonIsCutTo123Bytes") = []
{
    auto shortReason = std::string("going away");
    check(ProtocolNames::fittingCloseReason(shortReason) == shortReason);

    auto exact = std::string(123, 'x');
    check(ProtocolNames::fittingCloseReason(exact) == exact);

    auto longReason = std::string(200, 'y');
    check(ProtocolNames::fittingCloseReason(longReason) == std::string(123, 'y'));

    check(encodeClose(1000, ProtocolNames::fittingCloseReason(longReason)).size()
          == 125);
};

auto tCloseReasonKeepsUtf8 =
    test("WebSocketProtocol/aCutCloseReasonSplitsNoCharacter") = []
{
    // 122 ASCII bytes and then a three-byte character straddling byte 123
    auto reason = std::string(122, 'a') + "\xE2\x82\xAC" + "tail";
    auto fitted = ProtocolNames::fittingCloseReason(reason);

    check(fitted == std::string(122, 'a'));
    check(eacp::Strings::isValidUtf8(fitted));
};

auto tEchoableCloseCode = test("WebSocketProtocol/codesNoPeerMaySendEchoAs1000") = []
{
    check(ProtocolNames::echoableCloseCode(1005) == 1000);
    check(ProtocolNames::echoableCloseCode(1006) == 1000);
    check(ProtocolNames::echoableCloseCode(1000) == 1000);
    check(ProtocolNames::echoableCloseCode(1001) == 1001);
    check(ProtocolNames::echoableCloseCode(4002) == 4002);
};

auto tDecodeReportsMasking =
    test("WebSocketProtocol/decodeSaysWhetherAFrameWasMasked") = []
{
    check(decode(encode({Opcode::text, true, "x"}, true))->masked);
    check(!decode(encode({Opcode::text, true, "x"}, false))->masked);
};

auto tReaderMessage = test("WebSocketProtocol/aReaderHandsOverAMessage") = []
{
    auto reader = protocolServerReader();
    auto inbound = protocolReadAll(
        reader,
        protocolFromClient(Opcode::text, true, "hello")
            + protocolFromClient(Opcode::binary, true, std::string("\0\1", 2)));

    check(inbound.size() == 2);
    check(inbound[0].kind == ProtocolInboundKind::message);
    check(inbound[0].message.data == "hello");
    check(inbound[0].message.type == eacp::WebSocket::MessageType::text);
    check(inbound[1].kind == ProtocolInboundKind::message);
    check(inbound[1].message.data == std::string("\0\1", 2));
    check(inbound[1].message.type == eacp::WebSocket::MessageType::binary);
};

auto tReaderByteAtATime =
    test("WebSocketProtocol/aReaderWaitsForTheRestOfAFrame") = []
{
    auto reader = protocolServerReader();
    auto wire = protocolFromClient(Opcode::text, true, std::string(300, 'z'));
    auto inbound = Vector<ProtocolInbound>();

    for (auto byte: wire)
    {
        auto more = protocolReadAll(reader, std::string_view(&byte, 1));

        for (auto& item: more)
            inbound.add(std::move(item));
    }

    check(inbound.size() == 1);
    check(inbound[0].message.data == std::string(300, 'z'));
};

auto tReaderFragments =
    test("WebSocketProtocol/aReaderReassemblesFragmentsAroundAPing") = []
{
    auto reader = protocolServerReader();
    auto inbound = protocolReadAll(
        reader,
        protocolFromClient(Opcode::binary, false, "one ")
            + protocolFromClient(Opcode::ping, true, "p")
            + protocolFromClient(Opcode::continuation, false, "two ")
            + protocolFromClient(Opcode::pong, true, "q")
            + protocolFromClient(Opcode::continuation, true, "three"));

    check(inbound.size() == 3);
    check(inbound[0].kind == ProtocolInboundKind::ping);
    check(inbound[0].payload == "p");
    check(inbound[1].kind == ProtocolInboundKind::pong);
    check(inbound[1].payload == "q");
    check(inbound[2].kind == ProtocolInboundKind::message);
    check(inbound[2].message.data == "one two three");
    check(inbound[2].message.type == eacp::WebSocket::MessageType::binary);
};

auto tReaderLoneContinuation =
    test("WebSocketProtocol/aReaderRefusesAContinuationWithNoMessage") = []
{
    auto reader = protocolServerReader();
    auto inbound =
        protocolReadAll(reader, protocolFromClient(Opcode::continuation, true, "x"));

    check(inbound.size() == 1);
    check(protocolFailsWith(inbound, 1002));
};

auto tReaderNewMessageMidway =
    test("WebSocketProtocol/aReaderRefusesANewMessageBeforeTheLastEnds") = []
{
    auto reader = protocolServerReader();
    auto inbound =
        protocolReadAll(reader,
                        protocolFromClient(Opcode::text, false, "half")
                            + protocolFromClient(Opcode::text, true, "again"));

    check(inbound.size() == 1);
    check(protocolFailsWith(inbound, 1002));
};

auto tReaderUnmaskedFromClient =
    test("WebSocketProtocol/aServerReaderRefusesAnUnmaskedFrame") = []
{
    auto reader = protocolServerReader();
    auto inbound =
        protocolReadAll(reader, protocolFromServer(Opcode::text, true, "plain"));

    check(inbound.size() == 1);
    check(protocolFailsWith(inbound, 1002));
};

auto tReaderMaskedFromServer =
    test("WebSocketProtocol/aClientReaderRefusesAMaskedFrame") = []
{
    auto client = protocolClientReader();
    auto refused =
        protocolReadAll(client, protocolFromClient(Opcode::text, true, "masked"));

    check(refused.size() == 1);
    check(protocolFailsWith(refused, 1002));

    auto accepting = protocolClientReader();
    auto accepted =
        protocolReadAll(accepting, protocolFromServer(Opcode::text, true, "plain"));

    check(accepted.size() == 1);
    check(accepted[0].kind == ProtocolInboundKind::message);
    check(accepted[0].message.data == "plain");
};

auto tReaderControlRules =
    test("WebSocketProtocol/aReaderRefusesOversizedOrFragmentedControlFrames") = []
{
    auto longPing = protocolServerReader();
    check(protocolFailsWith(
        protocolReadAll(longPing, protocolMaskedHeader(0x89, 126)), 1002));

    auto fragmentedPing = protocolServerReader();
    check(protocolFailsWith(
        protocolReadAll(fragmentedPing, protocolMaskedHeader(0x09, 0)), 1002));

    auto fragmentedClose = protocolServerReader();
    check(protocolFailsWith(
        protocolReadAll(fragmentedClose, protocolMaskedHeader(0x08, 0)), 1002));
};

auto tReaderOversizedMessage =
    test("WebSocketProtocol/aReaderRefusesAMessageOverTheLimit") = []
{
    auto whole = protocolServerReader(1024);
    check(protocolFailsWith(
        protocolReadAll(
            whole, protocolFromClient(Opcode::text, true, std::string(2000, 'x'))),
        1009));

    auto assembled = protocolServerReader(1024);
    check(protocolFailsWith(
        protocolReadAll(
            assembled,
            protocolFromClient(Opcode::text, false, std::string(600, 'a'))
                + protocolFromClient(
                    Opcode::continuation, true, std::string(600, 'b'))),
        1009));

    // The declared length alone is past the limit: refused before the whole
    // body has arrived.
    auto declared = protocolServerReader(1024);
    auto wire = protocolFromClient(Opcode::binary, true, std::string(100000, 'c'));
    check(protocolFailsWith(protocolReadAll(declared, wire.substr(0, 2000)), 1009));
};

auto tReaderSmallMessagesTogether =
    test("WebSocketProtocol/manySmallMessagesInOneReadAreNotTooBig") = []
{
    auto reader = protocolServerReader(1024);
    auto wire = std::string();

    for (auto i = 0; i < 10; ++i)
        wire += protocolFromClient(Opcode::text, true, std::string(500, 'm'));

    auto inbound = protocolReadAll(reader, wire);

    check(inbound.size() == 10);

    for (const auto& item: inbound)
        check(item.kind == ProtocolInboundKind::message);
};

auto tReaderClose = test("WebSocketProtocol/aReaderEndsAtAClose") = []
{
    auto reader = protocolServerReader();
    auto payload = encodeClose(4002, "bye");
    auto inbound = protocolReadAll(
        reader,
        protocolFromClient(Opcode::close, true, payload)
            + protocolFromClient(Opcode::text, true, "after the close"));

    check(inbound.size() == 1);
    check(inbound[0].kind == ProtocolInboundKind::close);
    check(inbound[0].status.code == 4002);
    check(inbound[0].status.reason == "bye");
    check(inbound[0].payload == payload);

    check(protocolReadAll(reader, protocolFromClient(Opcode::text, true, "more"))
              .empty());
};

auto tReaderBadClose =
    test("WebSocketProtocol/aReaderRefusesAOneByteClosePayload") = []
{
    auto reader = protocolServerReader();
    auto inbound = protocolReadAll(
        reader, protocolFromClient(Opcode::close, true, std::string(1, '\x03')));

    check(inbound.size() == 1);
    check(protocolFailsWith(inbound, 1002));
};

auto tReaderStopsAfterFailure =
    test("WebSocketProtocol/aReaderHandsOverNothingAfterAFailure") = []
{
    auto reader = protocolServerReader();
    auto inbound = protocolReadAll(
        reader,
        protocolFromClient(Opcode::continuation, true, "x")
            + protocolFromClient(Opcode::text, true, "never delivered"));

    check(inbound.size() == 1);
    check(protocolFailsWith(inbound, 1002));
    check(protocolReadAll(reader, protocolFromClient(Opcode::text, true, "more"))
              .empty());
};
} // namespace WebSocketProtocolTests
