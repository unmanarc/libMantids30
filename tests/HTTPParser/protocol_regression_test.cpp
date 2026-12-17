#include "test_support.h"

#include <Mantids30/Protocol/HTTP/common_content_chunked_subparser.h>
#include <Mantids30/Protocol/MIME/mime_message.h>

#include <cstdlib>
#include <iostream>
#include <map>

namespace HTTPProtocolTests {

using namespace HTTPParserTests;
using namespace Mantids30::Protocol::HTTP::WebSocket;
using namespace Mantids30::Protocol::MIME;
using Mantids30::Core::Memory::Streams::SubParser;

/** @brief Feed a subparser through each requested fragment without crossing its boundary. */
bool feedSubParser(SubParser &parser, const std::string &raw, size_t fragment)
{
    size_t consumed = 0;
    while (consumed < raw.size())
    {
        const size_t count = std::min(fragment, raw.size() - consumed);
        parser.setParseResult(SubParser::ParseResult::GET_MORE_DATA);
        const auto written = parser.writeIntoSubParser(raw.data() + consumed, count);
        if (!written || parser.getParseStatus() == SubParser::ParseResult::PARSE_ERROR
            || parser.getParseStatus() == SubParser::ParseResult::ERROR_STREAM_WRITE)
        {
            return false;
        }
        require(*written > 0 && *written <= count, "Invalid subparser progress");
        consumed += *written;
        if (parser.getParseStatus() == SubParser::ParseResult::GOTO_NEXT_SUBPARSER)
        {
            require(consumed == raw.size(), "Subparser completed before the message boundary");
            return true;
        }
    }
    return parser.getParseStatus() == SubParser::ParseResult::GOTO_NEXT_SUBPARSER;
}

/** @brief Encode a masked frame using the production writer and an independent payload mask. */
std::string frame(const std::string &payload, FrameHeader::OpCode opcode = FrameHeader::OPCODE_TEXT, bool final = true)
{
    StreamableString output;
    FrameHeader header;
    const std::array<uint8_t, 4> key = {0x12, 0x34, 0x56, 0x78};
    header.initElemParser(&output, false);
    header.prepareHeader(final, opcode, payload.size(), true, key);
    require(header.streamToUpstream(), "Cannot serialize frame header");
    std::string masked = payload;
    for (size_t i = 0; i < masked.size(); ++i)
    {
        masked[i] = static_cast<char>(static_cast<unsigned char>(masked[i]) ^ key[i % key.size()]);
    }
    return output.getValue() + masked;
}

/** @brief Test server that records complete WebSocket messages. */
class WebSocketServer : public Server
{
public:
    WebSocketServer() { setConnectionContinue(true); }
    std::vector<std::string> messages;
    size_t pings = 0;

    /** @brief Set a small message limit for continuation and control-frame tests. */
    void setMessageLimit(size_t limit) { webSocketCurrentFrame.content.setMaxContentSize(limit); }

protected:
    bool onWebSocketHTTPClientHeadersReceived() override { return true; }
    void onWebSocketTextFrameReceived() override
    {
        messages.push_back(webSocketCurrentFrame.content.getContentAsString().value_or(""));
    }
    void onWebSocketBinaryDataFrameReceived() override
    {
        messages.push_back(webSocketCurrentFrame.content.getContentAsString().value_or(""));
    }
    void onWebSocketPingReceived() override { ++pings; }
};

/** @brief Return a standard version 13 opening request with a known accept value. */
std::string upgrade(const std::string &connection = "Upgrade")
{
    return "GET /chat HTTP/1.1\r\nHost: example.test\r\nConnection: " + connection
        + "\r\nUpgrade: websocket\r\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\nSec-WebSocket-Version: 13\r\n\r\n";
}

/** @brief Build one multipart field with a fixed boundary. */
std::string multipart(const std::string &value)
{
    return "--sample\r\nContent-Disposition: form-data; name=\"field\"\r\n\r\n" + value + "\r\n--sample--\r\n";
}

/** @brief Exercise protocol regressions without sockets or external services. */
std::map<std::string, std::function<void()>> cases()
{
    return {
        {"websocket_lengths", []()
         {
             for (size_t length : {size_t(0), size_t(125), size_t(126), size_t(65535), size_t(65536)})
             {
                 const std::string raw = frame(std::string(length, 'x'));
                 const size_t headerSize = raw.size() - length;
                 for (size_t fragment : {size_t(1), size_t(3), size_t(14)})
                 {
                     FrameHeader header;
                     require(feedSubParser(header, raw.substr(0, headerSize), fragment), "Frame header rejected");
                     require(header.getPayloadLength() == length, "Wrong extended payload length");
                     require(header.getMaskingKey() == std::array<uint8_t, 4>{0x12, 0x34, 0x56, 0x78}, "Wrong masking key");
                 }
             }
         }},
        {"websocket_limits", []()
         {
             FrameHeader header;
             header.setRequireMasking(false);
             header.setMaxPayloadSize(3);
             require(!feedSubParser(header, std::string("\x82\x04", 2), 1), "Short frame bypassed payload limit");
             require(header.getLastError() == FrameHeader::LastError::PAYLOAD_TOO_LARGE, "Missing payload error");
         }},
        {"websocket_utf8", []()
         {
             for (const std::string &payload : {std::string("\xc0\xaf", 2), std::string("\xe0\x80\xaf", 3),
                                               std::string("\xf0\x80\x80\xaf", 4), std::string("\xe2\x82", 2),
                                               std::string("\xed\xa0\x80", 3), std::string("\xf4\x90\x80\x80", 4)})
             {
                 FrameContent content;
                 content.setValidateUtf8(true);
                 content.setComplete(true);
                 content.setPayloadLength(payload.size());
                 require(!feedSubParser(content, payload, 1), "Invalid UTF-8 accepted");
             }
             FrameContent content;
             content.setValidateUtf8(true);
             content.setComplete(true);
             content.setPayloadLength(7);
             require(feedSubParser(content, std::string("\xe2\x82\xac\xf0\x9f\x98\x80", 7), 1), "Valid UTF-8 rejected");
         }},
        {"websocket_content_limit", []()
         {
             FrameContent content;
             content.setMaxContentSize(3);
             content.setPayloadLength(2);
             require(feedSubParser(content, "ab", 1), "First fragment rejected");
             content.setPayloadLength(2);
             require(!feedSubParser(content, "cd", 1), "Accumulated message bypassed content limit");
         }},
        {"websocket_upgrade", []()
         {
             for (const std::string connection : {"Upgrade", "keep-alive, Upgrade"})
             {
                 WebSocketServer server;
                 require(!feed(server, upgrade(connection), {1}, false).rejected, "Upgrade rejected");
                 require(server.response().rfind("HTTP/1.1 101 ", 0) == 0, "Missing switching-protocols status line");
                 require(server.response().find("Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=") != std::string::npos,
                         "Incorrect WebSocket accept digest");
             }
         }},
        {"websocket_messages", []()
         {
             for (size_t fragment : {size_t(1), size_t(7), size_t(4096)})
             {
                 WebSocketServer server;
                 const std::string raw = upgrade() + frame("hello") + frame("\xe2", FrameHeader::OPCODE_TEXT, false)
                     + frame("\x82\xac", FrameHeader::OPCODE_CONTINUATION) + frame("", FrameHeader::OPCODE_TEXT, false)
                     + frame("end", FrameHeader::OPCODE_CONTINUATION) + frame("ping", FrameHeader::OPCODE_PING)
                     + frame("", FrameHeader::OPCODE_CLOSE);
                 completed(server, feed(server, raw, {fragment}), raw.size());
                 require(server.messages == std::vector<std::string>{"hello", "\xe2\x82\xac", "end"}, "Wrong WebSocket callbacks");
                 require(server.pings == 1, "Ping callback missing");
                 require(server.response().find(std::string("\x8a\x04ping", 6)) != std::string::npos, "Pong did not echo ping payload");
             }
         }},
        {"websocket_interleaved", []()
         {
             for (size_t fragment : {size_t(1), size_t(7), size_t(4096)})
             {
                 WebSocketServer server;
                 server.setMessageLimit(3);
                 const std::string raw = upgrade() + frame("\xe2", FrameHeader::OPCODE_TEXT, false)
                     + frame(std::string("\xff\xfe", 2), FrameHeader::OPCODE_PING)
                     + frame("", FrameHeader::OPCODE_PONG) + frame("\x82\xac", FrameHeader::OPCODE_CONTINUATION)
                     + frame("", FrameHeader::OPCODE_CLOSE);
                 completed(server, feed(server, raw, {fragment}), raw.size());
                 require(server.messages == std::vector<std::string>{"\xe2\x82\xac"} && server.pings == 1,
                         "Control frame interrupted a fragmented text message");
                 require(server.response().find(std::string("\x8a\x02\xff\xfe", 4)) != std::string::npos, "Interleaved pong payload changed");
             }
             WebSocketServer invalid;
             require(feed(invalid, upgrade() + frame("one", FrameHeader::OPCODE_TEXT, false) + frame("two"), {1}, false).rejected,
                     "New data frame accepted before a fragmented message ended");
         }},
        {"mime_clear", []()
         {
             auto message = MIME_Message::create();
             require(message && message->addStringVar("old", "value"), "Cannot create multipart field");
             message->clear();
             message->setMaxHeaderOptionSize(1024);
             require(message->addStringVar("new", "value") && message->varCount("old") == 0, "Multipart reuse failed");
             message->clear();
             message->setMultiPartBoundary("sample");
             const std::string raw = multipart("first");
             completed(*message, feed(*message, raw, {1}), raw.size());
             message->clear();
             completed(*message, feed(*message, raw, {3}), raw.size());
         }},
        {"mime_empty", []()
         {
             auto source = MIME_Message::create();
             source->setMultiPartBoundary("sample");
             auto destination = MIME_Message::create();
             destination->setMultiPartBoundary("sample");
             const std::string raw = source->toString();
             completed(*destination, feed(*destination, raw, {1}), raw.size());
             require(destination->isEmpty(), "Empty multipart gained a field");
         }},
        {"mime_truncated", []()
         {
             everyPrefix(multipart("value"), [](const std::string &prefix)
             {
                 auto message = MIME_Message::create();
                 message->setMultiPartBoundary("sample");
                 require(feed(*message, prefix, {1}).rejected, "Truncated multipart accepted");
             });
         }},
        {"mime_endpoint", []()
         {
             auto message = MIME_Message::create();
             message->setMultiPartBoundary("sample");
             std::string raw = multipart("value");
             raw.insert(raw.size() - 4, "garbage");
             require(feed(*message, raw, {1}).rejected, "Unexpected boundary suffix accepted");
         }},
        {"mime_content_limit", []()
         {
             for (size_t fragment : {size_t(1), size_t(4096)})
             {
                 auto message = MIME_Message::create();
                 message->setMultiPartBoundary("sample");
                 message->setMaxVarContentSize(3);
                 require(feed(*message, multipart("1234"), {fragment}).rejected, "Multipart field exceeded content limit");
             }
         }},
        {"mime_header_limit", []()
         {
             MIME_Sub_Header headers;
             headers.setMaxOptions(2);
             require(headers.add("First", "one") && headers.add("Second", "two"), "Cannot populate headers");
             headers.setMaxOptions(1);
             require(!headers.add("Third", "three"), "Lowered header limit was bypassed");
             auto message = MIME_Message::create();
             message->setMaxParts(1);
             require(message->getMaxParts() == 1 && message->addStringVar("one", "1"), "Part count configuration failed");
             require(!message->addStringVar("two", "2"), "Part count limit bypassed");
         }},
        {"mime_parameters", []()
         {
             Server server;
             const std::string raw = request(multipart("value"), "multipart/form-data; BOUNDARY=sample");
             completed(server, feed(server, raw, {1}), raw.size());
             require(server.clientRequest.content.getMultiPartVars()->getValue("field")->toString() == "value", "Parameter case changed its value");
             MIME_Sub_Header headers;
             headers.setMaxSubOptionCount(1);
             require(headers.add("Type", "one; two=2"), "Cannot add limited header");
             require(headers.getOptionByName("Type")->getAllSubVars().size() == 1, "Parameter count setting ignored");
             headers.clear();
             headers.setMaxSubOptionSize(3);
             require(headers.add("Type", "long=value"), "Cannot add size-limited header");
             require(headers.getOptionByName("Type")->getAllSubVars().empty(), "Parameter size setting ignored");
         }},
        {"headers_date", []()
         {
             Date date;
             require(date.fromString("Sun, 06 Nov 1994 08:49:37 GMT"), "Cannot parse HTTP date");
             require(date.getUnixTime() == time_t(784111777), "HTTP date interpreted in local time");
             require(date.toString() == "Sun, 06 Nov 1994 08:49:37 GMT", "HTTP date did not round trip");
         }},
        {"headers_directives", []()
         {
             Headers::CacheControl cache;
             cache.fromString("must-revalidate, max-age=12");
             require(cache.optionMustRevalidate && cache.maxAge == 12, "Cache directive lost");
             Headers::Security::HSTS hsts;
             hsts.fromString("max-age=120; includeSubDomains");
             require(hsts.toString() == "max-age=120; includeSubDomains", "Header age lost");
             require(Headers::Security::HSTS(0).toString() == "max-age=0", "Zero header age omitted");
         }},
        {"content_reuse", []()
         {
             Content content;
             content.setSecurityMaxPostDataSize(3);
             content.setTransmissionMode(Content::TransmissionMode::CONTENT_LENGTH);
             require(content.setCurrentSize(3), "Cannot set initial content length");
             content.setTransmissionMode(Content::TransmissionMode::CHUNKS);
             require(feedSubParser(content, "3\r\nabc\r\n0\r\n\r\n", 1), "Previous length leaked into chunk accounting");
         }},
        {"content_chunked_eof", []()
         {
             StreamableString output;
             {
                 ContentChunkedTransformer transformer(&output);
                 require(transformer.writeString("hello") && transformer.writeEOF(), "Cannot write chunked content");
             }
             require(output.getValue() == "5\r\nhello\r\n0\r\n\r\n", "Chunk terminator emitted twice");
         }},
        {"response_head", []()
         {
             Server server;
             server.inspectContent = [](Server &current) { current.serverResponse.content.getStreamableObject()->writeString("body"); };
             const std::string raw = "HEAD / HTTP/1.1\r\nHost: example.test\r\n\r\n";
             completed(server, feed(server, raw, {1}), raw.size());
             require(server.response().find("Content-Length: 4\r\n") != std::string::npos, "HEAD representation length missing");
             require(server.response().substr(server.response().find("\r\n\r\n") + 4).empty(), "HEAD response contains a body");
         }},
        {"response_chunked", []()
         {
             Server server;
             server.inspectContent = [](Server &current)
             {
                 current.serverResponse.content.getStreamableObject()->writeString("body");
                 current.serverResponse.content.setTransmissionMode(Content::TransmissionMode::CHUNKS);
             };
             const std::string raw = "GET / HTTP/1.1\r\nHost: example.test\r\n\r\n";
             completed(server, feed(server, raw, {1}), raw.size());
             require(server.response().find("Transfer-Encoding: Chunked\r\n") != std::string::npos, "Chunked response header missing");
             require(server.response().find("Content-Length:") == std::string::npos, "Chunked response has a fixed length");
         }},
        {"response_copy", []()
         {
             Server server;
             server.serverResponse.content.setStreamableObject(std::make_shared<FailingSink>(false));
             require(!server.copyStreamToInternalResponseContent(std::make_shared<Mantids30::Core::Memory::Containers::B_Chunks>("body")), "Copy failure reported success");
         }},
        {"static_content", []()
         {
             Server server;
             HTTPv1_Server::StaticContentElement element;
             auto data = std::make_shared<Mantids30::Core::Memory::Containers::B_MEM>("asset", 5);
             element.setData(data, 0);
             server.addStaticContent("/asset.txt", element);
             server.clientRequest.requestLine.setRequestURI("/asset.txt");
             HTTPv1_Server::LocalRequestedFileInfo info;
             require(server.resolveLocalFilePathFromURI2("/tmp/", {}, &info, "", false), "Registered static content not found");
             require(info.exists, "Registered static content marked missing");
             require(server.serverResponse.content.getStreamableObject()->toString() == "asset", "Wrong registered static content");
             // String-backed entries own their data even after the source and entry are gone.
             {
                 HTTPv1_Server::StaticContentElement owned;
                 owned.setData(std::string("owned asset"));
                 owned.contentType = "application/example";
                 owned.httpHeaders["X-Resource"] = "memory";
                 server.addStaticContent("/owned", owned);
             }
             server.clientRequest.requestLine.setRequestURI("/owned");
             require(server.resolveLocalFilePathFromURI2("", {}, &info), "Memory resource required a document root");
             require(server.serverResponse.content.getStreamableObject()->toString() == "owned asset", "Static resource lost owned bytes");
             require(server.serverResponse.contentType == "application/example", "Static MIME override was ignored");
             require(server.serverResponse.headers.getOptionValueStringByName("X-Resource") == "memory", "Static response metadata missing");
             require(!server.serverResponse.headers.exist("Last-Modified"), "Memory resource retained a connection timestamp");
         }}
    };
}

} // namespace HTTPProtocolTests

/** @brief Run an isolated regression so failures do not hide unrelated cases. */
int main(int argc, char **argv)
{
    const auto tests = HTTPProtocolTests::cases();
    if (argc != 2 || tests.find(argv[1]) == tests.end())
    {
        return 2;
    }
    try
    {
        tests.at(argv[1])();
        std::cout << argv[1] << ": passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << argv[1] << ": " << error.what() << '\n';
        return 1;
    }
}
