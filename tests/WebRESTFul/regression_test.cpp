#include "test_support.h"

#include <Mantids30/Server/WebRESTFul/clienthandler.h>
#include <Mantids30/Server/WebRESTFul/htmliengine.h>
#include <Mantids30/Network/Sockets/socket_tcp.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <thread>

namespace WebRESTFulTests::RegressionCases {

using WSEndpoints = WebRESTFul::WebSocket::Endpoints;
using WSEndpoint = WebRESTFul::WebSocket::Endpoint;
using WSParameters = WebRESTFul::WebSocket::WebSocketParameters;
using WSResult = WSEndpoints::HandleResult;
using Event = HTTP::WebSocket::EventType;
using Chunks = Mantids30::Core::Memory::Containers::B_Chunks;

/** @brief Own an isolated document root and remove it after each case. */
struct Files
{
    std::filesystem::path root;

    /** @brief Create a unique directory for resource fixtures. */
    Files()
    {
        root = std::filesystem::temp_directory_path() / ("mantids-server-regression-"
            + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(std::filesystem::create_directory(root), "Cannot create resource directory");
    }

    /** @brief Remove fixture files without throwing during cleanup. */
    ~Files()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    /** @brief Write a resource used by a file-serving test. */
    void write(const std::string &name, const std::string &content)
    {
        std::ofstream output(root / name);
        output << content;
        require(bool(output), "Cannot write resource");
    }
};

/** @brief Expose connection lifecycle hooks without changing production access. */
class Handler : public WebRESTFul::ClientHandler
{
public:
    using WebRESTFul::ClientHandler::ClientHandler;
    using WebRESTFul::ClientHandler::checkWebSocketRequestURI;
    using WebRESTFul::ClientHandler::handleWebSocketEvent;
    using WebRESTFul::APIServer_ClientHandler::log;
    using WebRESTFul::APIServer_ClientHandler::onWebSocketConnectionEstablished;
    using WebRESTFul::APIServer_ClientHandler::onWebSocketConnectionFinished;

    /** @brief Attach an endpoint and optional identity as an established connection. */
    void attach(const std::shared_ptr<WSEndpoints> &endpoints, const std::string &path,
                const std::string &sessionId, const std::string &user = "account")
    {
        m_websocketEndpoints = endpoints;
        m_webSocketCurrentEndpoint = endpoints->getWebSocketEndpointByURI(path);
        m_webSocketSessionId = sessionId;
        if (!user.empty())
        {
            JWT::Token token;
            token.setSubject(user);
            currentSessionInfo.authSession = std::make_shared<WebRESTFul::Sessions::Session>(token);
        }
    }

};

/** @brief Capture access-log users after the normal enrichment hook. */
class AccessLogHandler : public Handler
{
public:
    using Handler::Handler;
    std::vector<std::string> users;

    /** @brief Record the user that would be written for each HTTP response. */
    void log(boost::property_tree::ptree &entry) override
    {
        Handler::log(entry);
        users.push_back(entry.get<std::string>("user", ""));
    }
};

/** @brief Keep callback counters alive until acceptor threads have stopped. */
struct CallbackProbe
{
    static inline std::atomic<unsigned> connected{0};
    static inline std::atomic<unsigned> limited{0};
    static inline std::atomic<unsigned> timedOut{0};
    static inline std::atomic<bool> release{false};
    static inline std::promise<void> exited;
};

/** @brief Record callbacks and verify dispatch stays attached to its connection. */
struct Events
{
    static inline std::atomic<unsigned> first{0};
    static inline std::atomic<unsigned> second{0};
    static inline std::atomic<unsigned> wrong{0};

    /** @brief Count events for the first endpoint. */
    static void onFirst(void *, const std::shared_ptr<Chunks> &, const boost::json::value &,
                        const WSParameters &parameters, WebRESTFul::Sessions::ClientDetails &)
    {
        ++first;
        if (parameters.webSocketSessionId != "first")
        {
            ++wrong;
        }
    }

    /** @brief Count events for the second endpoint. */
    static void onSecond(void *, const std::shared_ptr<Chunks> &, const boost::json::value &,
                         const WSParameters &parameters, WebRESTFul::Sessions::ClientDetails &)
    {
        ++second;
        if (parameters.webSocketSessionId != "second")
        {
            ++wrong;
        }
    }
};

/** @brief Build independent regression cases, including previously crashing inputs. */
std::vector<Case> cases()
{
    return {
        {"nullable_output", []
        {
            Fixture fixture;
            fixture.add(Method::_GET);
            const std::string line = "GET /resource?not-json HTTP/1.1\r\n";
            require(fixture.request.requestLine.writeIntoSubParser(line.data(), line.size()) == line.size(), "Invalid fixture line");
            require(fixture.endpoints.handleEndpoint(Method::_GET, "resource", fixture.context, {}, false, {}, nullptr)
                        == Result::INTERNAL_ERROR, "Malformed GET with null output returned the wrong result");
            require(fixture.probe.calls == 0, "Malformed input invoked endpoint");
        }},
        {"version_overflow", []
        {
            Engine engine;
            Probe probe;
            engine.endpointsHandler[1] = std::make_shared<Endpoints>();
            engine.endpointsHandler[1]->addEndpoint(Method::_POST, "echo", WebRESTFul::Security::NONE, {}, &probe, Probe::invoke);
            for (const std::string &version : std::vector<std::string>{"4294967297", "18446744073709551616", std::string(200, '9')})
            {
                const auto reply = sendRequest(engine, rawRequest("POST", "/api/v" + version + "/echo", "{}"));
                require(reply.status == 400 && probe.calls == 0, "Overflowing API version dispatched or returned the wrong status");
            }
            require(sendRequest(engine, rawRequest("POST", "/api/v0001/echo", "{}")).status == 200 && probe.calls == 1,
                    "Leading-zero API version stopped working");
        }},
        {"null_version_handler", []
        {
            Engine engine;
            engine.endpointsHandler[1] = nullptr;
            require(sendRequest(engine, rawRequest("POST", "/api/v1/echo", "{}")).status == 404, "Null API handler was not treated as missing");
            require(sendRequest(engine, rawRequest("OPTIONS", "/api/v1/echo")).status == 404, "Null OPTIONS handler was not treated as missing");
        }},
        {"document_root_reset", []
        {
            Files files;
            WebRESTFul::APIServerConfig config;
            require(config.setDocumentRootPath(files.root.string()), "Cannot set document root");
            require(config.setDocumentRootPath("") && config.getDocumentRootPath().empty(), "Empty document root did not reset configuration");
        }},
        {"optional_web_log", []
        {
            Engine engine;
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            auto handler = engine.createNewAPIServer_ClientHandler(&engine, socket);
            handler->config = &engine.config;
            feed(*handler, rawRequest("GET", "/missing"));
            require(socket->getReceiver()->toString().value().find("HTTP/1.1 404") == 0, "Request without a web log failed");
        }},
        {"virtual_connection", []
        {
            Engine engine;
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            const auto raw = rawRequest("GET", "/api/info");
            require(socket->getSender()->append(raw.data(), raw.size()).has_value(), "Cannot seed virtual connection");
            engine.handleVirtualConnection(socket);
            require(socket->getReceiver()->toString().value().find("HTTP/1.1 200") == 0, "Virtual connection was not served");
        }},
        {"optional_websockets", []
        {
            Engine engine;
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            Handler handler(nullptr, socket);
            handler.config = &engine.config;
            require(handler.checkWebSocketRequestURI("/missing") == Code::S_404_NOT_FOUND, "Missing WebSocket registry was not rejected");
            engine.setWebsocketEndpoints(nullptr);
            engine.config.dynamicTokenValidator = [](const std::string &, std::string_view, JWT::Token *token)
            {
                token->addScope("WSTOPICS");
                return true;
            };
            const auto headers = "Cookie: AccessToken=test\r\n";
            const auto body = R"({"uri":"/events","webSocketSessionId":"id","topicId":"topic"})";
            require(sendRequest(engine, rawRequest("PUT", "/api/v0/websockets/topics/subscribe", body, headers)).status == 404,
                    "Subscription without WebSockets was not rejected");
            require(sendRequest(engine, rawRequest("DELETE", "/api/v0/websockets/topics/unsubscribe", body, headers)).status == 404,
                    "Unsubscription without WebSockets was not rejected");
        }},
        {"optional_jwt_validator", []
        {
            Engine engine;
            engine.config.dynamicTokenValidator = [](const std::string &, std::string_view, JWT::Token *token)
            {
                token->addScope("IAM");
                return true;
            };
            require(sendRequest(engine, rawRequest("POST", "/api/v0/jwt/revoke", "{}")).status == 403,
                    "Revocation without an authentication header was accepted");
            const auto raw = rawRequest("POST", "/api/v0/jwt/revoke", "{}", "Authorization: Bearer test\r\n");
            require(sendRequest(engine, raw).status == 503, "Revocation without a local JWT validator was not rejected");
            engine.config.jwtValidator = std::make_shared<JWT>();
            require(sendRequest(engine, raw).status == 200, "Revocation with a JWT validator stopped working");
        }},
        {"event_before_check", []
        {
            WSEndpoints endpoints;
            WSParameters parameters;
            require(endpoints.handleEvent(Event::SESSION_START, std::make_shared<Chunks>(), parameters) == WSResult::ENDPOINT_NOT_FOUND,
                    "Fresh registry dispatched an event");
        }},
        {"connection_event_dispatch", []
        {
            Engine engine;
            auto endpoints = std::make_shared<WSEndpoints>();
            engine.setWebsocketEndpoints(endpoints);
            WSEndpoint first;
            first.textMessageReceivedHandler = Events::onFirst;
            WSEndpoint second;
            second.textMessageReceivedHandler = Events::onSecond;
            endpoints->addEndpoint("/first", first);
            endpoints->addEndpoint("/second", second);
            Events::first = Events::second = Events::wrong = 0;
            WSParameters parameters;
            parameters.currentWebSocketEndpoint = endpoints->getWebSocketEndpointByURI("/first");
            parameters.webSocketSessionId = "first";
            require(endpoints->checkEndpoint("/second", {}, false, {true, true, true}) == WSResult::SUCCESS, "Cannot select second endpoint");
            require(endpoints->handleEvent(Event::RECEIVED_MESSAGE_TEXT, std::make_shared<Chunks>(), parameters) == WSResult::SUCCESS,
                    "Event dispatch failed");
            require(Events::first == 1 && Events::second == 0 && Events::wrong == 0, "Another connection changed event dispatch");
            // A failed lookup on another connection must not invalidate this endpoint.
            (void)endpoints->checkEndpoint("/missing", {}, false, {});
            require(endpoints->handleEvent(Event::SESSION_END, std::make_shared<Chunks>(), parameters) == WSResult::SUCCESS,
                    "Another connection invalidated an established endpoint");
        }},
        {"concurrent_events", []
        {
            Engine engine;
            auto endpoints = std::make_shared<WSEndpoints>();
            engine.setWebsocketEndpoints(endpoints);
            WSEndpoint first;
            first.textMessageReceivedHandler = Events::onFirst;
            WSEndpoint second;
            second.textMessageReceivedHandler = Events::onSecond;
            endpoints->addEndpoint("/first", first);
            endpoints->addEndpoint("/second", second);
            Events::first = Events::second = Events::wrong = 0;
            std::atomic<bool> good{true};
            std::vector<std::thread> workers;
            for (unsigned worker = 0; worker < 8; ++worker)
            {
                workers.emplace_back([&, worker]
                {
                    const std::string name = worker % 2 == 0 ? "first" : "second";
                    WSParameters parameters;
                    parameters.webSocketSessionId = name;
                    parameters.currentWebSocketEndpoint = endpoints->getWebSocketEndpointByURI("/" + name);
                    auto content = std::make_shared<Chunks>();
                    for (unsigned iteration = 0; iteration < 250; ++iteration)
                    {
                        (void)endpoints->checkEndpoint("/" + name, {}, false, {true, true, true});
                        if (endpoints->handleEvent(Event::RECEIVED_MESSAGE_TEXT, content, parameters) != WSResult::SUCCESS)
                        {
                            good = false;
                        }
                    }
                });
            }
            for (auto &worker : workers)
            {
                worker.join();
            }
            require(good && Events::first == 1000 && Events::second == 1000 && Events::wrong == 0,
                    "Concurrent event dispatch crossed connection endpoints");
        }},
        {"standalone_event_config", []
        {
            WSEndpoints endpoints;
            WSEndpoint endpoint;
            endpoint.textMessageReceivedHandler = Events::onFirst;
            endpoints.addEndpoint("/first", endpoint);
            (void)endpoints.checkEndpoint("/first", {}, false, {true, true, true});
            WSParameters parameters;
            parameters.webSocketSessionId = "first";
            require(endpoints.handleEvent(Event::RECEIVED_MESSAGE_TEXT, std::make_shared<Chunks>(), parameters) == WSResult::SUCCESS,
                    "Standalone WebSocket registry ignored default configuration");
        }},
        {"topic_limits", []
        {
            Engine engine;
            engine.config.webSockets.maxSubscriptionTopicsPerConnection = 1;
            auto endpoints = std::make_shared<WSEndpoints>();
            engine.setWebsocketEndpoints(endpoints);
            WSEndpoint endpoint;
            endpoints->addEndpoint("/events", endpoint);
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            Handler handler(nullptr, socket);
            handler.config = &engine.config;
            handler.attach(endpoints, "/events", "connection");
            handler.onWebSocketConnectionEstablished();
            const auto registered = endpoints->getWebSocketEndpointByURI("/events");
            require(registered->joinTopicSubscription("connection", "one"), "First subscription failed");
            require(registered->joinTopicSubscription("connection", "one"), "Repeated subscription failed at its limit");
            require(!registered->joinTopicSubscription("connection", "two"), "Topic limit was exceeded");
            require(!registered->leaveTopicSubscription("connection", "missing"), "Missing topic reported as removed");
            require(registered->leaveTopicSubscription("connection", "one"), "Cannot remove subscription");
            require(!registered->leaveTopicSubscription("connection", "one"), "Repeated removal succeeded");
            handler.onWebSocketConnectionFinished();
        }},
        {"anonymous_connections", []
        {
            Engine engine;
            auto endpoints = std::make_shared<WSEndpoints>();
            engine.setWebsocketEndpoints(endpoints);
            WSEndpoint endpoint;
            endpoints->addEndpoint("/events", endpoint);
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            Handler handler(nullptr, socket);
            handler.config = &engine.config;
            handler.attach(endpoints, "/events", "anonymous", "");
            handler.onWebSocketConnectionEstablished();
            require(endpoint.getActiveUserConnectionsCount("account") == 0, "Anonymous connection counted as a user");
            require(!endpoint.sendJSONToUser("account", nullptr), "Anonymous connection received a user message");
            handler.onWebSocketConnectionFinished();
        }},
        {"memory_template", []
        {
            Engine engine;
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            Handler handler(nullptr, socket);
            handler.config = &engine.config;
            const std::string text = "<p>memory</p>";
            handler.serverResponse.setContentDataStreamer(std::make_shared<Mantids30::Core::Memory::Containers::B_MEM>(text.data(), text.size()));
            require(WebRESTFul::HTMLIEngine::processResourceFile(&handler, "MEM:/page.html") == Code::S_200_OK, "Memory template failed");
            require(handler.getResponseContentStreamableObject()->toString() == text, "Memory template content was discarded");
        }},
        {"javascript_include", []
        {
            Files files;
            files.write("part.js", "const included = 1;");
            files.write("page.js", "//<%include:/part.js%>//");
            Engine engine;
            require(engine.config.setDocumentRootPath(files.root.string()), "Cannot set resource root");
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            Handler handler(nullptr, socket);
            handler.config = &engine.config;
            handler.serverResponse.setContentType("application/javascript");
            require(WebRESTFul::HTMLIEngine::processResourceFile(&handler, (files.root / "page.js").string()) == Code::S_200_OK,
                    "JavaScript resource failed");
            require(handler.getResponseContentStreamableObject()->toString() == "const included = 1;", "JavaScript include was not expanded");
        }},
        {"include_cycles", []
        {
            Files files;
            files.write("page.html", "before<!--<%include:/part.html%>-->after");
            files.write("part.html", "inside<!--<%include:/./page.html%>-->");
            Engine engine;
            require(engine.config.setDocumentRootPath(files.root.string()), "Cannot set document root");
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            Handler handler(nullptr, socket);
            handler.config = &engine.config;
            handler.serverResponse.setContentType("text/html");
            require(WebRESTFul::HTMLIEngine::processResourceFile(&handler, (files.root / "page.html").string()) == Code::S_200_OK,
                    "Cyclic template did not complete");
            auto output = handler.getResponseContentStreamableObject()->toString();
            require(output.find("RECURSIVE INCLUDE") != std::string::npos && output.size() < 256, "Include cycle was not bounded");

            // Repeated acyclic includes and wrapper tags retain their normal output.
            files.write("part.html", "middle<!--<%include:/leaf.html%>-->");
            files.write("leaf.html", "leaf");
            files.write("page.html", "<!--<%include/div:/part.html%>--><!--<%include/div:/part.html%>-->");
            require(WebRESTFul::HTMLIEngine::processResourceFile(&handler, (files.root / "page.html").string()) == Code::S_200_OK,
                    "Nested template failed");
            output = handler.getResponseContentStreamableObject()->toString();
            require(output == "<div>middleleaf</div><div>middleleaf</div>", "Nested or repeated include behavior changed");
        }},
        {"configured_static_content", []
        {
            Files files;
            Engine engine;
            require(engine.config.setDocumentRootPath(files.root.string()), "Cannot set document root");
            engine.config.addStaticContentElement("/memory.txt", "configured memory");
            const auto reply = sendRequest(engine, rawRequest("GET", "/memory.txt"));
            require(reply.status == 200 && reply.body == "configured memory", "Configured static content did not reach the server");
            engine.config.resourceFilter = std::make_shared<WebRESTFul::ResourcesFilter>();
            WebRESTFul::ResourcesFilter::Filter filter;
            filter.uriRegexs = {".*"};
            WebRESTFul::ResourcesFilter::Action action;
            action.type = WebRESTFul::ResourcesFilter::ActionType::PROCESS_AS;
            action.processingMode = WebRESTFul::ResourcesFilter::ProcessingMode::HTMLIENGINE;
            filter.actions.push_back(action);
            engine.config.resourceFilter->addFilter(filter);
            engine.config.softwareVersion = "memory version";
            engine.config.addStaticContentElement("/memory.html", "<!--<%jVAR/version:softwareVersion%>-->");
            const auto html = sendRequest(engine, rawRequest("GET", "/memory.html"));
            require(html.status == 200 && html.body.find("const version = \"memory version\"") != std::string::npos,
                    "Configured memory template was not processed");
        }},
        {"access_log_identity", []
        {
            Engine engine;
            engine.config.dynamicTokenValidator = [](const std::string &, std::string_view, JWT::Token *token)
            {
                token->setSubject("account");
                return true;
            };
            engine.config.dynamicInitialChecks = [](HTTP::HTTPv1_Base::Request *request, HTTP::HTTPv1_Base::Response *)
            {
                return request->getURI() == "/reject" ? Code::S_400_BAD_REQUEST : Code::S_200_OK;
            };
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            AccessLogHandler handler(nullptr, socket);
            handler.config = &engine.config;
            auto first = rawRequest("GET", "/api/info", "", "Authorization: Bearer test\r\n");
            first.replace(first.find("Connection: close"), 17, "Connection: keep-alive");
            feed(handler, first + rawRequest("GET", "/reject"));
            require(handler.users == std::vector<std::string>{"account", ""}, "Access logs lost or reused request identity");
            auto rejectedSocket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            AccessLogHandler rejected(nullptr, rejectedSocket);
            rejected.config = &engine.config;
            feed(rejected, first + "GET /api/info HTTP/2.0\r\n");
            require(rejected.users == std::vector<std::string>{"account", ""}, "Protocol rejection reused an earlier request identity");
        }},
        {"connection_limit_callback", []
        {
            using namespace std::chrono_literals;
            Engine engine;
            CallbackProbe::connected = CallbackProbe::limited = CallbackProbe::timedOut = 0;
            CallbackProbe::release = false;
            auto exited = CallbackProbe::exited.get_future();
            auto listener = std::make_shared<Mantids30::Network::Sockets::Socket_TCP>();
            require(listener->listenOn(0, "127.0.0.1"), "Cannot create loopback listener");
            engine.callbacks.onClientConnected.callbackFunction = [](void *, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &)
            {
                ++CallbackProbe::connected;
                CallbackProbe::exited.set_value_at_thread_exit();
                const auto deadline = std::chrono::steady_clock::now() + 3s;
                while (!CallbackProbe::release && std::chrono::steady_clock::now() < deadline)
                {
                    std::this_thread::yield();
                }
                return false;
            };
            engine.callbacks.onClientConnectionLimitPerIPReached.callbackFunction = [](void *, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &)
            {
                ++CallbackProbe::limited;
                return false;
            };
            engine.callbacks.onClientAcceptTimeoutOccurred.callbackFunction = [](void *, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &)
            {
                ++CallbackProbe::timedOut;
                return false;
            };
            // Release callbacks before fixture destruction, including assertion failures.
            struct Release
            {
                std::atomic<bool> &flag;
                std::future<void> &finished;
                /** @brief Allow the in-flight connection callback to finish. */
                ~Release()
                {
                    flag = true;
                    finished.wait_for(4s);
                }
            } release{CallbackProbe::release, exited};
            boost::property_tree::ptree parameters;
            parameters.put("MaxConcurrentConnectionsPerIP", 1);
            engine.setAcceptMultiThreaded({listener}, parameters);
            engine.startInBackground();
            Mantids30::Network::Sockets::Socket_TCP first;
            Mantids30::Network::Sockets::Socket_TCP second;
            require(first.connectTo("127.0.0.1", listener->getLocalPort(), 2), "First loopback connection failed");
            auto deadline = std::chrono::steady_clock::now() + 2s;
            while (CallbackProbe::connected == 0 && std::chrono::steady_clock::now() < deadline)
            {
                std::this_thread::yield();
            }
            require(CallbackProbe::connected == 1, "Connection callback did not start");
            require(second.connectTo("127.0.0.1", listener->getLocalPort(), 2), "Second loopback connection failed");
            deadline = std::chrono::steady_clock::now() + 2s;
            while (CallbackProbe::limited == 0 && CallbackProbe::timedOut == 0 && std::chrono::steady_clock::now() < deadline)
            {
                std::this_thread::yield();
            }
            require(CallbackProbe::limited == 1 && CallbackProbe::timedOut == 0, "Connection limit invoked the wrong callback");
            CallbackProbe::release = true;
            require(exited.wait_for(2s) == std::future_status::ready, "Connection thread did not finish its cleanup");
        }},
        {"server_shutdown", []
        {
            for (const bool pooled : {false, true})
            {
                auto listener = std::make_shared<Mantids30::Network::Sockets::Socket_TCP>();
                require(listener->listenOn(0, "127.0.0.1"), "Cannot create shutdown listener");
                const auto port = listener->getLocalPort();
                {
                    Engine engine;
                    if (pooled)
                    {
                        boost::property_tree::ptree parameters;
                        parameters.put("ThreadsCount", 1);
                        parameters.put("TaskQueues", 1);
                        engine.setAcceptPoolThreaded({listener}, parameters);
                    }
                    else
                    {
                        engine.setAcceptMultiThreaded({listener});
                    }
                    engine.startInBackground();
                }
                Mantids30::Network::Sockets::Socket_TCP client;
                require(!client.connectTo("127.0.0.1", port, 1), "Destroyed server retained a live listener");
            }
        }},
        {"template_json_escape", []
        {
            Files files;
            files.write("page.js", "//<%jVAR/version:softwareVersion%>//");
            Engine engine;
            engine.config.softwareVersion = "<release>";
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            Handler handler(nullptr, socket);
            handler.config = &engine.config;
            handler.serverResponse.setContentType("application/javascript");
            require(WebRESTFul::HTMLIEngine::processResourceFile(&handler, (files.root / "page.js").string()) == Code::S_200_OK,
                    "Template processing failed");
            const auto output = handler.getResponseContentStreamableObject()->toString();
            const auto start = output.find("= ");
            const auto end = output.rfind(';');
            require(start != std::string::npos && end != std::string::npos, "Missing variable declaration");
            boost::system::error_code error;
            const auto value = boost::json::parse(output.substr(start + 2, end - start - 2), error);
            require(!error && value == "<release>", "Template generated invalid JSON escapes");
        }},
        {"template_function_arguments", []
        {
            Files files;
            Engine engine;
            Probe probe;
            engine.endpointsHandler[1] = std::make_shared<Endpoints>();
            engine.endpointsHandler[1]->addEndpoint(Method::_POST, "echo", WebRESTFul::Security::NONE, {}, &probe, Probe::invoke);
            require(engine.config.setDocumentRootPath(files.root.string()), "Cannot set document root");
            engine.config.resourceFilter = std::make_shared<WebRESTFul::ResourcesFilter>();
            WebRESTFul::ResourcesFilter::Filter filter;
            filter.uriRegexs = {".*"};
            WebRESTFul::ResourcesFilter::Action action;
            action.type = WebRESTFul::ResourcesFilter::ActionType::PROCESS_AS;
            action.processingMode = WebRESTFul::ResourcesFilter::ProcessingMode::HTMLIENGINE;
            filter.actions.push_back(action);
            engine.config.resourceFilter->addFilter(filter);
            files.write("page.html", "<!--<%jFUNC/result:POST/v1/echo({\n\"text\":\"a)b(c\"\n})%>-->");
            const auto reply = sendRequest(engine, rawRequest("GET", "/page.html"));
            require(reply.status == 200 && probe.calls == 1 && probe.input == boost::json::object{{"text", "a)b(c"}},
                    "JFUNC truncated JSON arguments at a string parenthesis");
            files.write("page.html", "<!--<%jFUNC/result:POST/v4294967297/echo({})%>-->");
            const auto invalid = sendRequest(engine, rawRequest("GET", "/page.html"));
            require(invalid.status == 200 && probe.calls == 1 && invalid.body.find("Invalid API version") != std::string::npos,
                    "JFUNC narrowed an overflowing version and invoked a different API");
        }},
        {"file_success_status", []
        {
            Files files;
            files.write("page.txt", "accepted content");
            Engine engine;
            require(engine.config.setDocumentRootPath(files.root.string()), "Cannot set resource root");
            engine.config.resourceFilter = std::make_shared<WebRESTFul::ResourcesFilter>();
            WebRESTFul::ResourcesFilter::Filter filter;
            filter.uriRegexs = {".*"};
            WebRESTFul::ResourcesFilter::Action action;
            action.type = WebRESTFul::ResourcesFilter::ActionType::ACCEPT;
            action.statusCode = 201;
            filter.actions.push_back(action);
            engine.config.resourceFilter->addFilter(filter);
            const auto reply = sendRequest(engine, rawRequest("GET", "/page.txt"));
            require(reply.status == 201 && reply.body == "accepted content", "Successful non-200 file response lost its body");
        }}
    };
}

} // namespace WebRESTFulTests::RegressionCases

/** @brief Run one case per process so a crash identifies its regression. */
int main(int argc, char **argv)
{
    if (argc != 2)
    {
        return 2;
    }
    for (const auto &test : WebRESTFulTests::RegressionCases::cases())
    {
        if (test.name == argv[1])
        {
            try
            {
                test.run();
                std::cout << test.name << ": passed\n";
                return 0;
            }
            catch (const std::exception &error)
            {
                std::cerr << test.name << ": " << error.what() << '\n';
                return 1;
            }
        }
    }
    return 2;
}
