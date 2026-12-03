#pragma once

#include "api_websocket_endpoint.h"

namespace Mantids30::Server::WebRESTFul {
class APIServerCore;
}

namespace Mantids30::Server::WebRESTFul::WebSocket {

/**
* @class Endpoints
*
* @brief Handles the mapping of WebSocket URIs to corresponding handlers,
* manages security requirements, and invokes the appropriate callbacks.
*/
class Endpoints
{
public:
    /**
     * @enum HandleResult
     *
     * @brief Enumeration for possible error codes.
     */
    enum class HandleResult : int8_t
    {
        SUCCESS = 0,
        INVALID_EVENT_TYPE = -1,
        ENDPOINT_NOT_FOUND = -2,
        AUTHENTICATION_REQUIRED = -3,
        INVALID_SCOPE = -4,
        INTERNAL_ERROR = -5
    };

    enum Security : uint8_t
    {
        NO_AUTH = 0,
        JWT_HEADER_AUTH = 1 << 0,
        JWT_COOKIE_AUTH = 1 << 1,
        REQUIRE_SESSION = 1 << 2
    };

    struct SecurityParameters
    {
        bool haveJWTAuthHeader = false;
        bool haveJWTAuthCookie = false;
        // Session-based auth:
        bool haveSession = false;
    };

    /**
     * @brief Default constructor for Endpoints.
     */
    Endpoints()
        : it(m_endpoints.end())
    {}

    /**
     * @brief Add a new WebSocket endpoint with full definition struct.
     *
     * @param endpointPath The WebSocket URI path.
     * @param endpointDefinition The Mantids30::Server::WebRESTFul::WebSocket::Endpoint struct.
     * @return Returns true if the endpoint was added successfully, false otherwise.
     */
    bool addEndpoint(const std::string &endpointPath, const Mantids30::Server::WebRESTFul::WebSocket::Endpoint &endpointDefinition);

    /**
     * @brief checkEndpoint
     * @param endpointPath
     * @param currentScopes
     * @param isAdmin
     * @param securityParameters
     * @return
     */
    HandleResult checkEndpoint(const std::string &endpointPath, const std::set<std::string> &currentScopes, bool isAdmin, const SecurityParameters &securityParameters);

    /**
     * @brief Handle WebSocket event and return the error code.
     *
     * @param eventType The type of WebSocket event (EventType::SESSION_START, EventType::MESSAGE_RECEIVED, EventType::SESSION_END).
     * @param parameters The WebSocket parameters.
     * Use currentWebSocketEndpoint to keep event dispatch attached to a connection.
     * Without it, dispatch uses the most recent checkEndpoint() selection.
     * @return The error code indicating the result of event handling.
     */
    HandleResult handleEvent(const Mantids30::Protocol::HTTP::WebSocket::EventType &eventType, const std::shared_ptr<Mantids30::Core::Memory::Containers::B_Chunks> &content, Mantids30::Server::WebRESTFul::WebSocket::WebSocketParameters &parameters);

    /**
     * @brief getWebSocketEndpointByURI
     * @param uri
     * @return
     */
    [[nodiscard]] const Mantids30::Server::WebRESTFul::WebSocket::Endpoint *getWebSocketEndpointByURI(std::string_view uri) const;

private:
    Config *config = nullptr;

    std::map<std::string, Mantids30::Server::WebRESTFul::WebSocket::Endpoint, std::less<>> m_endpoints; ///< Map of WebSocket endpoints by URI path.
    std::map<std::string, Mantids30::Server::WebRESTFul::WebSocket::Endpoint>::iterator it;

    Mantids30::Server::WebRESTFul::Sessions::ClientDetails extractClientDetails(const WebSocketParameters &parameters);

    bool invokeHandler(const Mantids30::Server::WebRESTFul::WebSocket::Endpoint &endpointDef, const Mantids30::Protocol::HTTP::WebSocket::EventType &eventType, const std::shared_ptr<Mantids30::Core::Memory::Containers::B_Chunks> &content,
                       const WebSocketParameters &parameters);

    friend class Mantids30::Server::WebRESTFul::APIServerCore;
};

} // namespace Mantids30::Server::WebRESTFul::WebSocket
