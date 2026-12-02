#include "httpv1_server.h"
#include <boost/algorithm/string/predicate.hpp>

using namespace Mantids30::Protocol;
using namespace Mantids30;

using namespace std;

void Mantids30::Protocol::HTTP::HTTPv1_Server::fillLogInformation(boost::property_tree::ptree &jWebLog)
{
    jWebLog.put("remoteHost", std::string(clientRequest.networkClientInfo.REMOTE_ADDR));
    jWebLog.put("timestamp", static_cast<int64_t>(time(nullptr)));
    jWebLog.put("requestLine", clientRequest.requestLine.toString());
    jWebLog.put("referer", clientRequest.getHeaderOption("Referer"));
    jWebLog.put("userAgent", clientRequest.getHeaderOption("User-Agent"));
    jWebLog.put("responseStatus", static_cast<uint16_t>(serverResponse.status.getCode()));
    jWebLog.put("executionTimeMs", m_requestExecutionTimeMs);
    jWebLog.put("queueWaitTimeMs", m_requestQueueWaitTimeMs);

    size_t strsize;
    if ((strsize = serverResponse.content.getStreamSize()) != std::numeric_limits<size_t>::max())
    {
        jWebLog.put("bytesSent", strsize);
    }
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::sendFullHTTPResponse()
{
    boost::property_tree::ptree jWebLog;
    fillLogInformation(jWebLog);
    log(jWebLog);

    if (!serverResponse.status.streamToUpstream())
    {
        // Bye... upstream failed (don't continue).
        m_currentSubParser = nullptr;
        return false;
    }

    // Stream Server HTTP Headers
    if (!sendHTTPHeadersResponse())
    {
        // Bye... upstream failed (don't continue).
        m_currentSubParser = nullptr;
        return false;
    }

    // The answer is the last thing... we move to the start or we drop the connection...
    if (connectionContinue)
    {
        // The connection must continue, because we have not reported or it's not marked as continue:
        m_currentSubParser = &clientRequest.requestLine;
        // Only the first request can upgrade a channel:
        prohibitConnectionUpgrade = true;
    }
    else
    {
        // Next parser is nullptr, means: no parsing handler for the next request.
        m_currentSubParser = nullptr;
    }

    // Stream content:
    const auto status = static_cast<unsigned>(serverResponse.status.getCode());
    const bool bodyAllowed = clientRequest.requestLine.getHTTPMethod() != "HEAD"
        && status >= 200 && status != 204 && status != 304;
    bool streamedOK = !bodyAllowed || serverResponse.content.streamToUpstream();

    // Destroy the binary content container here:
    serverResponse.content.setStreamableObject(nullptr);

    if (!streamedOK)
    {
        // Bye... upstream failed.
        m_currentSubParser = nullptr;
    }

    // Prepare the HTTP server for the next request...
    if (connectionContinue)
    {
        // Here we reset everything to the default values...
        reset();
    }

    return streamedOK;
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::sendHTTPHeadersResponse()
{
    // Act as a server. Send data from here.
    size_t strsize;

    // Not connection continue:
    if (!connectionContinue || clientRequest.getHeaderOption("Connection") == "close")
    {
        connectionContinue = false;
        serverResponse.headers.replace("Connection", "close");
    }

    // TODO: connection keep alive.
    // Size not specified...
    const auto status = static_cast<unsigned>(serverResponse.status.getCode());
    if (status < 200 || status == 204)
    {
        serverResponse.headers.remove("Content-Length");
        serverResponse.headers.remove("Transfer-Encoding");
    }
    else if (serverResponse.content.getTransmissionMode() == Content::TransmissionMode::CHUNKS)
    {
        // Chunk framing applies even when the underlying container has a known size.
        serverResponse.headers.remove("Content-Length");
        serverResponse.headers.replace("Transfer-Encoding", "Chunked");
    }
    else if ((strsize = serverResponse.content.getStreamSize()) == std::numeric_limits<size_t>::max())
    {
        serverResponse.headers.remove("Content-Length");
        serverResponse.headers.remove("Transfer-Encoding");
        // An unknown length without chunk framing ends when the connection closes.
        connectionContinue = false;
        serverResponse.headers.replace("Connection", "close");
    }
    else
    {
        serverResponse.headers.remove("Transfer-Encoding");
        serverResponse.headers.replace("Content-Length", std::to_string(strsize));
    }

    Mantids30::Protocol::HTTP::Date currentDate;
    currentDate.setCurrentTime();

    if (serverResponse.includeDate)
    {
        serverResponse.headers.replace("Date", currentDate.toString());
    }
    else
    {
        serverResponse.headers.remove("Date");
        serverResponse.headers.remove("Last-Modified");
    }

    if (serverResponse.immutableHeaders)
    {
        // No futher headers will be modified...
        bool r = serverResponse.headers.streamToUpstream();
        /*if (!r)
        {
            r = !r;
            r = !r;
        }*/
        return r;
    }

    if (!serverResponse.sWWWAuthenticateRealm.empty())
    {
        serverResponse.headers.replace("WWW-Authenticate", "Basic realm=\"" + serverResponse.sWWWAuthenticateRealm + "\"");
    }

    // Establish the cookies
    serverResponse.headers.remove("Set-Cookie");
    serverResponse.cookies.putOnHeaders(&serverResponse.headers);

    // Security Options...
    serverResponse.headers.replace("X-XSS-Protection", serverResponse.security.XSSProtection.toString());

    std::string cacheOptions = serverResponse.cacheControl.toString();
    if (!cacheOptions.empty())
    {
        serverResponse.headers.replace("Cache-Control", cacheOptions);
    }

    // ETag header
    std::string etagStr = serverResponse.etag.toString();
    if (!etagStr.empty())
    {
        serverResponse.headers.replace("ETag", etagStr);
    }

    if (!serverResponse.security.XFrameOptions.isNotActivated())
    {
        serverResponse.headers.replace("X-Frame-Options", serverResponse.security.XFrameOptions.toString());
    }

    // TODO: check if this is a secure connection.. (Over TLS?)
    if (serverResponse.security.HSTS.isActivated)
    {
        serverResponse.headers.replace("Strict-Transport-Security", serverResponse.security.HSTS.toString());
    }

    // Content Type...
    if (!serverResponse.contentType.empty())
    {
        serverResponse.headers.replace("Content-Type", serverResponse.contentType);
        if (serverResponse.security.disableNoSniffContentType)
        {
            serverResponse.headers.replace("X-Content-Type-Options", "nosniff");
        }
    }

    return serverResponse.headers.streamToUpstream();
}

bool Mantids30::Protocol::HTTP::HTTPv1_Server::copyStreamToInternalResponseContent(const std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> &source)
{
    if (!source || !serverResponse.content.getStreamableObject())
    {
        return false;
    }
    // Stream in place:
    return source->streamTo(serverResponse.content.getStreamableObject().get());
}

std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> Mantids30::Protocol::HTTP::HTTPv1_Server::getResponseContentStreamableObject()
{
    return serverResponse.content.getStreamableObject();
}
