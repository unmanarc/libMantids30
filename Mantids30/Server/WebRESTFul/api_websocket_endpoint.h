#pragma once

#include "api_websocket_config.h"
#include "session.h"
#include <Mantids30/Protocol/HTTP/httpv1_server.h>
#include <Mantids30/Core/Threads/safe_map.h>

#include <Mantids30/DataFormat/JWT/jwt.h>
#include <Mantids30/Protocol/HTTP/websocket_eventtype.h>

namespace Mantids30::Server::WebRESTFul {
class APIServer_ClientHandler;
}

namespace Mantids30::Server::WebRESTFul::WebSocket {

// Forward declaration
class Endpoint;

// Struct to hold WebSocket request parameters
struct WebSocketParameters
{
    Mantids30::Protocol::HTTP::HTTPv1_Base::Request *clientRequest = nullptr; ///< Holds all the information from the initial client request
    Mantids30::DataFormat::JWT::Token emptyToken;                                                 ///< Holds a default empty token
    Mantids30::DataFormat::JWT::Token *jwtToken = &emptyToken;                                    ///< Holds JWT token data, if present and validated the pointer will be changed. (for restful servers only)
    std::shared_ptr<Mantids30::DataFormat::JWT> jwtValidator;                                     ///< Holds the JWT Validator
    std::shared_ptr<Mantids30::DataFormat::JWT> jwtSigner;                                        ///< Holds the JWT Signer
    std::shared_ptr<Mantids30::Server::WebRESTFul::Sessions::Session> session;                             ///< Holds the current session
    std::string webSocketSessionId;                                                    ///< Holds the current session id
    const Endpoint *currentWebSocketEndpoint = nullptr;                                ///< Holds the current web socket endpoint
};

// Callback function types for WebSocket events
using WebSocketEventFunctionType = void (*)(void *context, const std::shared_ptr<Mantids30::Core::Memory::Containers::B_Chunks> &content, const boost::json::value &jsonContent,
                                            const Mantids30::Server::WebRESTFul::WebSocket::WebSocketParameters &parameters, Mantids30::Server::WebRESTFul::Sessions::ClientDetails &authClientDetails);

class Endpoint
{
public:
    /** @brief Create an endpoint with an empty shared connection registry. */
    Endpoint();

    // Security Internal Class
    struct Security
    {
        bool requireJWTHeaderAuthentication = true;
        bool requireJWTCookieAuthentication = true;
        bool requireSession = true;
        std::set<std::string> requiredScopes;
    };

    // Event Managers...
    WebSocketEventFunctionType sessionStartHandler = nullptr;
    WebSocketEventFunctionType binaryMessageReceivedHandler = nullptr;
    WebSocketEventFunctionType textMessageReceivedHandler = nullptr;
    WebSocketEventFunctionType sessionEndHandler = nullptr;

    // Public Methods:
    /** @brief Count connections with an authenticated session matching userId. */
    [[nodiscard]] size_t getActiveUserConnectionsCount(std::string_view userId) const;
    /** @brief Send a JSON message to an existing connection. */
    [[nodiscard]] bool sendJSONToConnectionID(std::string_view sessionId, const boost::json::value &v) const;
    /** @brief Send a JSON message to the first connection matching userId. */
    [[nodiscard]] bool sendJSONToUser(std::string_view userId, const boost::json::value &v) const;
    /** @brief Send a JSON message to each connection subscribed to topicId. */
    [[nodiscard]] size_t sendJSONToSubscriptionTopic( std::string_view topicId, const boost::json::value &v) const;

    // User Functions:
    /** @brief Join a topic within the configured limit; repeated joins succeed. */
    [[nodiscard]] bool joinTopicSubscription( std::string_view sessionId,  std::string_view topicId) const;
    /** @brief Remove a topic; return false if the connection or subscription is absent. */
    [[nodiscard]] bool leaveTopicSubscription( std::string_view sessionId,  std::string_view topicId) const;

private:
    // Private Members:
    std::shared_ptr<Mantids30::Core::Threads::Safe::Map<std::string>> connectionsByIdMap;
    Security security;
    Config **config = nullptr; // autofilled
    void *context = nullptr;
    friend class Mantids30::Server::WebRESTFul::APIServer_ClientHandler;
    friend class Endpoints;
};

} // namespace Mantids30::Server::WebRESTFul::WebSocket
