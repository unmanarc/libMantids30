#pragma once

#include "httpv1_base.h"

#include "websocket_framecontent.h"
#include "websocket_frameheader.h"

#include <atomic>
#include <memory>
#include <string>

#include <boost/property_tree/ptree.hpp>

#ifdef _WIN32
#define SLASHB '\\'
#define SLASH "\\"
#include <boost/algorithm/string/predicate.hpp>
#include <cstdlib>
#define realpath(N, R) _fullpath((R), (N), _MAX_PATH)
#else
#define SLASH "/"
#define SLASHB '/'
#endif

// TODO: https://developer.mozilla.org/en-US/docs/Web/HTTP/Headers/Access-Control-Allow-Credentials

#ifndef INET6_ADDRSTRLEN
#define INET6_ADDRSTRLEN 46
#endif

namespace Mantids30::Protocol::HTTP {

class HTTPv1_Server : public HTTPv1_Base
{
public:
    class StaticContentElement
    {
    public:
        /** @brief Reference shared memory and compute its content validator. */
        void setData(const std::shared_ptr<Mantids30::Core::Memory::Containers::B_MEM>& data, const time_t &lastModifiedTime);
        /** @brief Copy content into owned memory retained by this entry and its shared data views. */
        void setData(const std::string &content, const time_t &lastModifiedTime = 0);
        /** @brief Return the shared memory view and retain its storage lifetime. */
        std::shared_ptr<Mantids30::Core::Memory::Containers::B_MEM> getData() const { return data; }
        /** @brief Return the precomputed content validator. */
        std::string getETag() const;

        std::string contentType; ///< Optional MIME override; otherwise infer it from the path.
        std::map<std::string, std::string> httpHeaders; ///< Response headers applied before resource filters.

    private:
        std::shared_ptr<Mantids30::Core::Memory::Containers::B_MEM> data;
        std::string etagHash;
        time_t lastModifiedTime = 0;
    };

    struct LocalRequestedFileInfo
    {
        // Default constructor (implicitly defaulted)
        LocalRequestedFileInfo() = default;
        void reset()
        {
            // Reassign using aggregate initialization
            *this = LocalRequestedFileInfo{};
        }

        std::string relativePath;
        std::string fullPath;
        bool isDirectory = false;
        bool isExecutable = false;
        bool isTransversal = false;
        bool exists = false;
    };

    HTTPv1_Server(const std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> &connectionStream);

    //////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // RESPONSE:
    /**
     * @brief addFileExtensionMimeType Add/Replace File Extension to Mime Content Type Association (no Thread-Safe, must be done before start the server)
     * @param ext extension (important!!: should be in lowercase)
     * @param content type
     */
    void setMimeTypeForFileExtension(const std::string &ext, const std::string &type);

    /**
     * @brief getResponseContentStreamableObject Get the response data streamer
     * @return
     */
    std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> getResponseContentStreamableObject();

    /**
     * @brief copyStreamToInternalResponseContent Stream Response to data streamer container (may copy bytes into a container, don't use for massive data transfers)
     * @return Status of the Operation
     */
    bool copyStreamToInternalResponseContent(const std::shared_ptr<Mantids30::Core::Memory::Streams::StreamableObject> &source);

    //////////////////////////////////////////////////////////////////////////////////////////////////////////////////
    // OTHER FUNCTIONS:
    /**
     * @brief addStaticContent Adds a static content element mapped to a specific path.
     * This function allows adding a memory-based content element (e.g., a file or resource) to the server's static content map.
     * The content is associated with a specific path, which will be used to serve it when requested.
     * @param path The path under which the content will be served.
     * @param contentElement The static content element to be served.
     */
    void addStaticContent(const std::string &path, const StaticContentElement &contentElement);

    /**
     * @brief setStaticContentElements Sets the entire map of static content elements.
     * This function replaces the current static content map with the provided one.
     * It's useful for bulk updates or initialization of static content.
     * @param value A map of paths to StaticContentElement objects.
     */
    void setStaticContentElements(const std::map<std::string, StaticContentElement> &value);

    /**
     * @brief htmlEncode Encodes a raw string into HTML-safe format.
     * This function escapes special HTML characters (like <, >, &, ", ') to prevent XSS vulnerabilities.
     * @param rawStr The input string to be HTML-encoded.
     * @return The HTML-encoded version of the input string.
     */
    static std::string htmlEncode(const std::string &rawStr);

    bool sendWebSocketText(const std::string &data);
    bool sendWebSocketText(const char *data, const size_t &len);
    bool sendWebSocketBinaryData(const char *data, const size_t &len);
    bool sendWebSocketPing(const char *data, size_t len);

    /**
     * @brief resolveLocalFilePathFromURI2 Get the local and relative path from the URL, it also checks for transversal escape attempts and set the cache control and other things
     * @param defaultWebRootWithEndingSlash URI
     * @param info Output with the Relative and full path of the requested resource, and other file information (dir/exec/etc)
     * @param defaultFileToAppend  Append default suffix (eg. /index.html), default is not to append.
     * @param preventMappingExecutables Don't map the executable file as the response
     * @return true if there is a positive resource that should be served, otherwise false.
     */
    bool resolveLocalFilePathFromURI2(std::string defaultWebRootWithEndingSlash, const std::list<std::pair<std::string, std::string>> &overlappedDirectories, LocalRequestedFileInfo *info,
                                      const std::string &defaultFileToAppend = "", const bool &preventMappingExecutables = false);

    /**
     * @brief resolveLocalFilePathFromURI0NE Only Get the local and relative path from the URL for non-existent file, it also checks for transversal escape attempts
     * @param sServerDir URI
     * @param info Output with the Relative and full path of the requested resource, and other file information (dir/exec/etc)
     * @return true if there is a positive resource that should be served, otherwise false.
     */
    static bool resolveLocalFilePathFromURI0NE(const std::string &uri, std::string sServerDir, LocalRequestedFileInfo *info);

    /**
     * @brief resolveLocalFilePathFromURI0E Only Get the local and relative path from the URL for existent file, it also checks for transversal escape attempts
     * @param sServerDir URI
     * @param info Output with the Relative and full path of the requested resource, and other file information (dir/exec/etc)
     * @return true if there is a positive resource that should be served, otherwise false.
     */
    static bool resolveLocalFilePathFromURI0E(const std::string &uri, std::string sServerDir, LocalRequestedFileInfo *info);

protected:
    // Pool timing is provided by the connection handler and consumed before URI validation.
    double m_requestQueueWaitTimeMs = 0.0; ///< Queue wait attributed only to the first HTTP request.
    double m_pendingQueueWaitTimeMs = 0.0; ///< Connection queue wait not yet attributed to a request.

    virtual void log(boost::property_tree::ptree &jWebLog) {}

    /**
     * @brief verifyStaticContentExistence Check if the path exist in the static content
     * @param path URI to be verified
     * @return true if exist, or false if not.
     */
    bool verifyStaticContentExistence(const std::string &path);

    /**
    * @brief onHTTPClientURIReceived Virtual function called when the Client URI request
    *                         (ex. GET / HTTP/1.1) is available.
    * @return true continue with the parsing / false end parsing and close connection.
    */

    virtual bool onHTTPClientURIReceived() { return true; }
    /**
    * @brief onHTTPClientHeadersReceived Virtual function called when the HTTP Client Headers are available.
    * @return true continue with the parsing / false end parsing and close connection.
    */

    virtual bool onHTTPClientHeadersReceived() { return true; }
    /**
    * @brief onHTTPClientContentReceived Virtual function called when the whole client request
    *                             is available (GET/Options/Post Data).
    * @return HTTP Status Code (will be delivered in the HTTP Response Header)
    */
    virtual Mantids30::Protocol::HTTP::Status::Code onHTTPClientContentReceived() { return Mantids30::Protocol::HTTP::Status::Code::S_200_OK; }

    void *getThis() override { return this; }
    bool changeToNextParser() override;

    /**
     * @brief setContentTypeByFileName Automatically set the content type depending the file extension from a preset
     * @param sFilePath filename string
     */

    bool detectContentTypeFromFilePath(const std::string &sFilePath);
    /**
     * @brief getCurrentFileExtension Get Current File Extension
     * @return File Extension
     */
    std::string getCurrentFileExtension() const;

    /*
     * * *********************** WEB SOCKETS *********************** *
     */

    /**
     * @brief Called when HTTP client headers are received for WebSocket connection
     * @return true to continue WebSocket handshake, false to send HTTP error response.
     *
     * You should validates header, authorization, cookies, and path here.
     * Set serverResponse.status for error code.
     */
    virtual bool onWebSocketHTTPClientHeadersReceived()
    {
        // Here you can validate the headers, cookies, check the path
        // and/or send response indicating that the connection is not continuing.
        serverResponse.status.setCode(Mantids30::Protocol::HTTP::Status::Code::S_404_NOT_FOUND);
        return false;
    }
    /**
     * @brief Called when WebSocket connection is successfully established
     * Use to start threads, initialize connection-specific resources, or trigger events
     */
    virtual void onWebSocketConnectionEstablished() {}
    /**
     * @brief Called when a WebSocket binary frame is received
     * Process incoming frame in this callback
     */
    virtual void onWebSocketBinaryDataFrameReceived() {}
    /**
     * @brief Called when a WebSocket text frame is received
     * Process incoming frame in this callback
     */
    virtual void onWebSocketTextFrameReceived() {}
    /**
     * @brief Called when a WebSocket ping is received
     * Update keepalive monitors and connection health status here
     */
    virtual void onWebSocketPingReceived() {}
    /**
     * @brief Called when a WebSocket pong is received
     * Update keepalive monitors and connection health status here
     */
    virtual void onWebSocketPongReceived() {}
    /**
     * @brief Called when WebSocket connection is terminated
     * Clean up resources and perform connection cleanup operations
     */
    virtual void onWebSocketConnectionFinished() {}

    struct WebSocketFrame
    {
        Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OpCode frameType = Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_CONTINUATION;
        Mantids30::Protocol::HTTP::WebSocket::FrameHeader header;
        Mantids30::Protocol::HTTP::WebSocket::FrameContent content;
        std::atomic<time_t> lastPongReceived;
    };

    WebSocketFrame webSocketCurrentFrame;

    void reset();

    /*
     * * *********************************************************** *
     */
    void setConnectionContinue(bool newConnectionContinue) { connectionContinue = newConnectionContinue; }

private:
    // Control frames may arrive between fragments of a data message.
    std::shared_ptr<Mantids30::Core::Memory::Containers::B_Chunks> m_webSocketFragmentedContent;
    Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OpCode m_webSocketFragmentedType = Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OPCODE_CONTINUATION;

    bool changeToNextParserFromClientHeaders();
    bool changeToNextParserFromClientRequestLine();
    bool changeToNextParserFromClientContentData();
    bool changeToNextParserFromWebSocketFrameHeader();
    bool changeToNextParserFromWebSocketFrameContent();

    bool callOnFinalFragmentReceived();

    bool sendHTTPHeadersResponse();
    bool prepareServerVersionOnURI();
    bool sendFullHTTPResponse();

    // WebSocket:
    bool isWebSocketConnectionRequest();
    bool setupAndSendWebSocketHeaderResponse();
    bool sendWebSocketData(const char *data, const size_t &len, Mantids30::Protocol::HTTP::WebSocket::FrameHeader::OpCode mode);

    // Headers:
    void parseAllClientHeaders();
    void parseHostHeader();
    void parsePort(std::string_view portStr);
    bool validateHTTPv11Requirements();
    void parseAuthenticationHeaders();
    bool parseBasicAuth(std::string_view authHeader);
    void parseUserAgent();
    bool setupContentHandling(size_t &contentLength);

    /**
     * @brief Builds an access log entry with fractional millisecond processing and queue times.
     * @param logValues Receives metadata and timings, excluding request reception and response transmission.
     */
    void fillLogInformation(boost::property_tree::ptree &logValues);

    double m_requestExecutionTimeMs = 0.0; ///< Application handling time; zero when rejected before dispatch.

    /////
    /// \brief m_staticContentElements
    std::map<std::string, StaticContentElement> m_staticContentElements;

    std::string m_currentFileExtension;
    std::map<std::string, std::string> m_mimeTypes;
    void loadDefaultMIMETypes();

    bool connectionContinue = true, prohibitConnectionUpgrade = false;
};

} // namespace Mantids30::Protocol::HTTP
