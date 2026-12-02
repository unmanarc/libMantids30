#include "httpv1_server.h"
#include "websocket_framecontent.h"
#include <boost/algorithm/string/predicate.hpp>
#include <boost/algorithm/string.hpp>
#include <algorithm>
#include <vector>

#include <Mantids30/Core/Helpers/crypto.h>
#include <Mantids30/Core/Helpers/encoders.h>

using namespace std;
using namespace Mantids30::Protocol;
using namespace Mantids30;

bool Mantids30::Protocol::HTTP::HTTPv1_Server::isWebSocketConnectionRequest()
{
    const string connectionHeader = clientRequest.headers.getOptionValueStringByName("CONNECTION");
    const string upgradeHeader = clientRequest.headers.getOptionValueStringByName("UPGRADE");

    std::vector<std::string> connectionTokens;
    boost::split(connectionTokens, connectionHeader, boost::is_any_of(","));
    return boost::iequals(upgradeHeader, "websocket")
        && std::any_of(connectionTokens.begin(), connectionTokens.end(), [](const std::string &token)
                       { return boost::iequals(boost::trim_copy(token), "upgrade"); });
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::setupAndSendWebSocketHeaderResponse()
{
    // WebSocket magic string as per RFC 6455
    const string WEBSOCKET_MAGIC_STRING = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";

    // Get the Sec-WebSocket-Key from client
    const string clientKey = clientRequest.headers.getOptionValueStringByName("Sec-WebSocket-Key");

    // Check if key exists and is valid (should be 16 bytes base64 encoded = 24 chars)
    if (clientKey.empty() || clientKey.length() != 24)
    {
        serverResponse.status.setCode(Mantids30::Protocol::HTTP::Status::Code::S_400_BAD_REQUEST);
        connectionContinue = false;
        sendFullHTTPResponse();
        return false;
    }

    // Check WebSocket version (we only support version 13 as per RFC 6455)
    const string wsVersion = clientRequest.headers.getOptionValueStringByName("Sec-WebSocket-Version");
    if (wsVersion != "13")
    {
        // Optionally send back supported version
        serverResponse.headers.add("Sec-WebSocket-Version", "13");
        serverResponse.status.setCode(Mantids30::Protocol::HTTP::Status::Code::S_426_UPGRADE_REQUIRED);
        connectionContinue = false;
        sendFullHTTPResponse();
        return false;
    }

    // Calculate accept key: base64(sha1(key + magic))
    const string concatenated = clientKey + WEBSOCKET_MAGIC_STRING;
    const string sha1Hash = Mantids30::Core::Helpers::Crypto::calcSHA1(concatenated);
    // Crypto returns hexadecimal text; the accept key encodes the binary digest.
    std::array<unsigned char, 20> digest{};
    Mantids30::Core::Helpers::Encoders::fromHex(sha1Hash, digest.data(), digest.size());
    const string acceptKey = Mantids30::Core::Helpers::Encoders::encodeToBase64(digest.data(), digest.size(), false);

    // Set response headers for successful WebSocket upgrade
    serverResponse.status.setCode(Mantids30::Protocol::HTTP::Status::Code::S_101_SWITCHING_PROTOCOLS);

    serverResponse.headers.add("Upgrade", "websocket");
    serverResponse.headers.add("Connection", "Upgrade");
    serverResponse.headers.add("Sec-WebSocket-Accept", acceptKey);

    // Handle optional protocol if requested by client
    const string requestedProtocol = clientRequest.headers.getOptionValueStringByName("Sec-WebSocket-Protocol");
    if (!requestedProtocol.empty())
    {
        // Here you should validate if the requested protocol is supported
        // For now, we'll echo back the first protocol if multiple are requested
        size_t commaPos = requestedProtocol.find(',');
        if (commaPos != std::string_view::npos)
        {
            // Multiple protocols requested, select first one
            std::string selectedProtocol = requestedProtocol.substr(0, commaPos);
            // Trim whitespace if any
            size_t start = selectedProtocol.find_first_not_of(" \t");
            if (start != std::string::npos)
            {
                selectedProtocol = selectedProtocol.substr(start);
            }
            serverResponse.headers.add("Sec-WebSocket-Protocol", selectedProtocol);
        }
        else
        {
            // Single protocol requested
            serverResponse.headers.add("Sec-WebSocket-Protocol", requestedProtocol);
        }
    }

    // Stream Server HTTP Headers
    serverResponse.immutableHeaders = true;
    // A successful upgrade sends headers directly rather than a full HTTP response.
    boost::property_tree::ptree jWebLog;
    fillLogInformation(jWebLog);
    log(jWebLog);
    return serverResponse.status.streamToUpstream() && sendHTTPHeadersResponse();
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::sendWebSocketData(const char *data, const size_t &len, Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OpCode mode)
{
    const size_t MAX_FRAME_SIZE = 65535;
    bool isFinal = false;
    size_t bytesSent = 0;

    do
    {
        size_t remaining = len - bytesSent;
        size_t frameSize = (remaining > MAX_FRAME_SIZE) ? MAX_FRAME_SIZE : remaining;

        // Check if this is the last frame
        isFinal = (bytesSent + frameSize >= len);

        // Determine opcode: first frame is TEXT, continuation frames are CONTINUATION
        Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OpCode opcode = (bytesSent == 0) ? mode : Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_CONTINUATION;

        // Create and send frame header
        Mantids30::Protocol::HTTP::WebSocket::FrameHeader frmhdr;
        frmhdr.initElemParser(m_streamableObject.get(), false);
        frmhdr.prepareHeader(isFinal, opcode, frameSize, false); // not masked (server to client)
        if (!frmhdr.streamToUpstream())
        {
            return false;
        }

        // Send frame content
        Mantids30::Protocol::HTTP::WebSocket::FrameContent frmcontent;
        frmcontent.initElemParser(m_streamableObject.get(), false);
        frmcontent.getContent().get()->append(data + bytesSent, frameSize);
        if (!frmcontent.streamToUpstream())
        {
            return false;
        }

        bytesSent += frameSize;
    }
    while (bytesSent < len);

    return true;
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::changeToNextParserFromWebSocketFrameHeader()
{
    if (!webSocketCurrentFrame.content.isFirstFrame())
    {
        if (webSocketCurrentFrame.header.isControlFrame())
        {
            // Keep unfinished data separate from the independent control payload.
            m_webSocketFragmentedContent = std::make_shared<Core::Memory::Containers::B_Chunks>();
            if (!webSocketCurrentFrame.content.getContent()->streamTo(m_webSocketFragmentedContent.get()))
            {
                return false;
            }
            m_webSocketFragmentedType = webSocketCurrentFrame.frameType;
            webSocketCurrentFrame.content.reset();
        }
        else if (webSocketCurrentFrame.header.getOpCode() != WebSocket::FrameHeader::OPCODE_CONTINUATION)
        {
            return false;
        }
    }
    if (webSocketCurrentFrame.content.isFirstFrame())
    {
        webSocketCurrentFrame.frameType = webSocketCurrentFrame.header.getOpCode();
        switch (webSocketCurrentFrame.frameType)
        {
        case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_TEXT:
            webSocketCurrentFrame.content.setValidateUtf8(true);
            break;
        case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_CONTINUATION:
            // First frame can't be continuation... should specify what type of websocket type is. Drop the connection...
            m_currentSubParser = nullptr;
            return false;
        default:
            // Others... Don´t require manipulation.
            break;
        }
    }

    uint64_t payloadLength = webSocketCurrentFrame.header.getPayloadLength();
    webSocketCurrentFrame.content.setComplete(webSocketCurrentFrame.header.isFinalFragment());

    // Pass to the content.
    if (payloadLength)
    {
        // Set the data to be absorved by the content.
        bool isMasked = webSocketCurrentFrame.header.isMasked();
        webSocketCurrentFrame.content.setMasked(isMasked);
        if (isMasked)
        {
            webSocketCurrentFrame.content.setMaskingKey(webSocketCurrentFrame.header.getMaskingKey());
        }
        webSocketCurrentFrame.content.setPayloadLength(payloadLength);

        // Set the parser to introduce the data into the content.
        m_currentSubParser = &webSocketCurrentFrame.content;
    }
    else
    {
        // No payload, call immediatly.
        webSocketCurrentFrame.content.setPayloadLength(0);
        return changeToNextParserFromWebSocketFrameContent();
    }

    return true;
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::changeToNextParserFromWebSocketFrameContent()
{
    if (webSocketCurrentFrame.header.isFinalFragment())
    {
        if (webSocketCurrentFrame.content.validateContent() != WebSocket::FrameContent::ValidationResult::SUCCESS)
        {
            return false;
        }
        return callOnFinalFragmentReceived();
    }
    else
    {
        // Receive again the header:
        webSocketCurrentFrame.header.reset();
        m_currentSubParser = &webSocketCurrentFrame.header;
        // but the content will be kept in append mode with the previous data.
        return true;
    }
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::callOnFinalFragmentReceived()
{
    switch (webSocketCurrentFrame.frameType)
    {
    case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_CONTINUATION:
        throw std::runtime_error("The first frame should be text/binary/close/ping/pong...");
        break;
    case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_TEXT:
        onWebSocketTextFrameReceived();
        break;
    case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_BINARY:
        onWebSocketBinaryDataFrameReceived();
        break;
    case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_CLOSE:
    {
        onWebSocketConnectionFinished();
        Mantids30::Protocol::HTTP::WebSocket::FrameHeader closeHeader;
        closeHeader.initElemParser(m_streamableObject.get(), false);
        closeHeader.prepareCloseFrame(0);
        closeHeader.streamToUpstream();
        webSocketCurrentFrame.content.reset();
        webSocketCurrentFrame.header.reset();
        m_webSocketFragmentedContent.reset();
        m_currentSubParser = nullptr;
        return true;
    }
    break;
    case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_PING:
    {
        Mantids30::Protocol::HTTP::WebSocket::FrameHeader pongHeader;
        pongHeader.initElemParser(m_streamableObject.get(), false);
        pongHeader.preparePongFrame(webSocketCurrentFrame.content.getContent()->size());
        if (!pongHeader.streamToUpstream() || !webSocketCurrentFrame.content.getContent()->streamTo(m_streamableObject.get()))
        {
            // Pong failed! bye and close.
            webSocketCurrentFrame.content.reset();
            webSocketCurrentFrame.header.reset();
            m_currentSubParser = nullptr;
            return false;
        }
        onWebSocketPingReceived();
    }
    break;
    case Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_PONG:
    {
        webSocketCurrentFrame.lastPongReceived = time(nullptr);
        onWebSocketPongReceived();
    }
    break;
    }
    // 0 bytes = Next header...
    // Reset the content.
    webSocketCurrentFrame.content.reset();
    webSocketCurrentFrame.header.reset();
    if (m_webSocketFragmentedContent)
    {
        // Resume the data message after ping/pong dispatch without validating a partial codepoint.
        if (!m_webSocketFragmentedContent->streamTo(webSocketCurrentFrame.content.getContent().get()))
        {
            return false;
        }
        webSocketCurrentFrame.frameType = m_webSocketFragmentedType;
        webSocketCurrentFrame.content.setPayloadLength(0);
        webSocketCurrentFrame.content.setValidateUtf8(m_webSocketFragmentedType == WebSocket::FrameHeader::OPCODE_TEXT);
        m_webSocketFragmentedContent.reset();
    }
    m_currentSubParser = &webSocketCurrentFrame.header;
    return true;
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::sendWebSocketText(const char *data, const size_t &len)
{
    return sendWebSocketData(data, len, Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_TEXT);
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::sendWebSocketBinaryData(const char *data, const size_t &len)
{
    return sendWebSocketData(data, len, Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_BINARY);
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::sendWebSocketPing(const char *data, size_t len)
{
    if (len > 125)
    {
        len = 125;
    }

    Mantids30::Protocol::HTTP::WebSocket::FrameHeader pingHeader;
    pingHeader.initElemParser(m_streamableObject.get(), false);
    pingHeader.preparePingFrame(len);
    if (!pingHeader.streamToUpstream())
    {
        return false;
    }

    Mantids30::Protocol::HTTP::WebSocket::FrameContent frmcontent;
    frmcontent.initElemParser(m_streamableObject.get(), false);
    frmcontent.getContent().get()->append(data, len);

    return frmcontent.streamToUpstream();
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::sendWebSocketText(const std::string &data)
{
    return sendWebSocketText(data.c_str(), data.size());
}
