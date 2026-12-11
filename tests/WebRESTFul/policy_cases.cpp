#include "test_support.h"
#include <Mantids30/Server/WebRESTFul/clienthandler.h>
#include <Mantids30/Server/WebRESTFul/htmliengine.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <chrono>
#include <regex>
#include <thread>
#include <unistd.h>

namespace WebRESTFulTests {
namespace PolicyCases
{

class FilterFile
{
public:
    explicit FilterFile(const std::string &text)
    {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        directory = std::filesystem::temp_directory_path() / ("mantids-webrestful-" + std::to_string(stamp));
        require(std::filesystem::create_directory(directory), "Cannot create fixture directory");
        path = directory / "resources.conf";
        std::ofstream output(path);
        output << text;
        require(bool(output), "Cannot write filter fixture");
    }
    ~FilterFile()
    {
        std::error_code error;
        std::filesystem::remove_all(directory, error);
    }
    std::filesystem::path path;
    std::filesystem::path directory;
};

using Filter = WebRESTFul::ResourcesFilter;
using Action = Filter::Action;
using ActionType = Filter::ActionType;

class LoggingHandler : public WebRESTFul::ClientHandler
{
public:
    using WebRESTFul::ClientHandler::ClientHandler;
    using WebRESTFul::APIServer_ClientHandler::handleAPIRequestFromFile;
    using WebRESTFul::APIServer_ClientHandler::log;
    bool isEmbeddedAPICall() const { return m_isEmbeddedAPICall; }
    APIReturn handleAPIRequest(const std::string &base, const uint32_t &version, const std::string &method,
                               const std::string &endpoint, const boost::json::value &parameters) override
    {
        if (endpoint == "throw")
        {
            require(m_isEmbeddedAPICall, "Embedded call state was not set before dispatch");
            log(Mantids30::Runtime::Logs::LogLevel::WARNING, "test", 2048, "inner failure");
            throw std::runtime_error("API failure");
        }
        if (endpoint == "nested")
        {
            try
            {
                handleAPIRequestFromFile("/inner.html", base, version, method, "throw", parameters);
            }
            catch (const std::runtime_error &)
            {
                require(m_isEmbeddedAPICall, "Nested exception lost the outer embedded call state");
                log(Mantids30::Runtime::Logs::LogLevel::WARNING, "test", 2048, "outer restored");
            }
        }
        return WebRESTFul::ClientHandler::handleAPIRequest(base, version, method, endpoint, parameters);
    }
};

/** @brief Captures a log stream while executing a synchronous test action. */
std::string captureLogs(const std::function<void()> &action, FILE *stream = stdout)
{
    const auto closeFile = [](FILE *file) { std::fclose(file); };
    std::unique_ptr<FILE, decltype(closeFile)> output(std::tmpfile(), closeFile);
    require(bool(output), "Cannot create log capture");
    std::fflush(stream);
    const int descriptor = ::fileno(stream);
    const int saved = ::dup(descriptor);
    require(saved >= 0, "Cannot save log stream");
    struct RestoreOutput
    {
        int saved;
        FILE *stream;
        int descriptor;
        ~RestoreOutput()
        {
            std::fflush(stream);
            ::dup2(saved, descriptor);
            ::close(saved);
        }
    } restore{saved, stream, descriptor};
    require(::dup2(::fileno(output.get()), descriptor) >= 0, "Cannot redirect log stream");
    action();
    std::fflush(stream);
    std::rewind(output.get());
    std::string result;
    char buffer[1024];
    while (const auto count = std::fread(buffer, 1, sizeof(buffer), output.get()))
    {
        result.append(buffer, count);
    }
    return result;
}

Filter::Filter denyFilter()
{
    Filter::Filter rule;
    rule.uriRegexs = {"/private/.*", "/settings"};
    Action deny;
    deny.type = ActionType::DENY;
    deny.statusCode = 403;
    rule.actions = {deny};
    return rule;
}

} // namespace PolicyCases

using namespace PolicyCases;

std::vector<Case> policyCases(const std::string &suite)
{
    std::vector<Case> cases;
    if (suite == "cors")
    {
        cases.push_back({"defaults", []
        {
            WebRESTFul::OptionsHandlerConfig config;
            Endpoints endpoints;
            require(!endpoints.isOptionsEnabled(), "OPTIONS enabled by default");
            const auto response = endpoints.buildCORSOptionsResponse(config);
            require(response.getHTTPResponseCode() == Code::S_204_NO_CONTENT, "Wrong preflight status");
            const auto &headers = response.httpExtraHeaders;
            require(headers.at("Access-Control-Allow-Methods") == "GET, POST, PUT, DELETE, OPTIONS", "Wrong default methods");
            require(headers.at("Access-Control-Allow-Headers") == "Content-Type, Authorization", "Wrong default headers");
            require(headers.at("Access-Control-Max-Age") == "86400", "Wrong default max age");
            require(headers.count("Access-Control-Allow-Origin") == 0 && headers.count("Access-Control-Allow-Credentials") == 0
                        && headers.count("Access-Control-Expose-Headers") == 0, "Unexpected optional header");
        }});
        cases.push_back({"fluent_setters_and_deduplication", []
        {
            WebRESTFul::OptionsHandlerConfig config;
            auto &same = config.setAllowedOrigins({"https://b.test"}).insertAllowedOrigin("https://a.test")
                .setAllowedMethods({"POST"}).insertAllowedMethod("GET").insertAllowedMethod("GET")
                .setAllowedHeaders({"Content-Type"}).insertAllowedHeader("Authorization")
                .setExposeHeaders({"X-Z"}).insertExposeHeader("X-A").setAllowCredentials(true).setMaxAgeSeconds(120);
            require(&same == &config, "Fluent setter returned another object");
            require(config.getMethodsHeader() == "GET, POST" && config.getHeadersHeader() == "Authorization, Content-Type"
                        && config.getExposeHeadersHeader() == "X-A, X-Z", "Header lists are not sorted/deduplicated");
            require(!config.allowsAllOrigins() && config.allowsOrigin("https://a.test") && !config.allowsOrigin("https://evil.test"),
                    "Origin allowlist incorrect");
            require(!config.allowsOrigin("https://a.test.evil") && !config.allowsOrigin("https://A.test"), "Origin matching is not exact");
            APIReturn response;
            config.configureAPIReturnOptionsHeaders(response, "https://b.test");
            require(response.httpExtraHeaders.at("Access-Control-Allow-Origin") == "https://b.test", "Allowed origin not reflected");
            require(response.httpExtraHeaders.at("Access-Control-Allow-Credentials") == "true"
                        && response.httpExtraHeaders.at("Access-Control-Max-Age") == "120", "Credentials or max age missing");
            require(response.httpExtraHeaders.at("Access-Control-Expose-Headers") == "X-A, X-Z", "Exposed headers missing");
            config.setAllowedMethods({"PATCH"}).setAllowedHeaders({"X-Key"}).setExposeHeaders({}).setAllowedOrigins({"*"});
            require(config.getMethodsHeader() == "PATCH" && config.getHeadersHeader() == "X-Key"
                        && config.getExposeHeadersHeader().empty(), "Setters appended instead of replacing");
        }});
        for (const std::string origin : {"", "https://app.test", "null"})
        {
            cases.push_back({"wildcard." + origin, [origin]
            {
                WebRESTFul::OptionsHandlerConfig config;
                config.insertAllowedOrigin("*");
                APIReturn response;
                config.configureAPIReturnOptionsHeaders(response, origin);
                require(config.allowsAllOrigins() && config.allowsOrigin(origin) && config.getOriginsHeader() == "*",
                        "Wildcard matching failed");
                require(response.httpExtraHeaders.at("Access-Control-Allow-Origin") == "*", "Wildcard header missing");
            }});
        }
        for (int age : {0, -1, 1, 3600})
        {
            cases.push_back({"max_age." + std::to_string(age), [age]
            {
                WebRESTFul::OptionsHandlerConfig config;
                config.setMaxAgeSeconds(age);
                APIReturn response;
                config.configureAPIReturnOptionsHeaders(response, "");
                require(response.httpExtraHeaders.count("Access-Control-Max-Age") == (age > 0 ? 1U : 0U), "Wrong max-age presence");
            }});
        }
        cases.push_back({"endpoint_configuration_is_independent_copy", []
        {
            Endpoints endpoints;
            WebRESTFul::OptionsHandlerConfig config;
            config.insertAllowedMethod("POST");
            endpoints.setEndpointOptions(config);
            config.setAllowedMethods({"GET"});
            endpoints.setEndpointOptions("special", config);
            config.setAllowedMethods({"DELETE"});
            require(endpoints.isOptionsEnabled(), "OPTIONS not enabled");
            require(endpoints.getGlobalOptionsConfig()->getMethodsHeader() == "POST", "Global config aliased source");
            require(endpoints.getOptionsConfigOnEndpoint("special")->getMethodsHeader() == "GET", "Endpoint config aliased source");
            require(endpoints.getOptionsConfigOnEndpoint("missing") == nullptr, "Missing endpoint has override");
            endpoints.setEndpointOptions("special", config);
            require(endpoints.getOptionsConfigOnEndpoint("special")->getMethodsHeader() == "DELETE", "Override not replaced");
        }});
    }
    else if (suite == "filters")
    {
        for (const std::string query : {"", "?", "?name=alice&submit=1", "?tag=url&tag=other&empty=",
                                       "?name=a%2Bb+space&redirect=%2Fnext", "?%7B%22url%22%3Atrue%7D", "?%7B", "?%5B1%2C%5D"})
        {
            for (const std::string arguments : {"{}", "{\"tag\":42}", "null", "[]", "true", "42", "\"hello\"",
                                               "{\"nested\":[1,{\"unicode\":\"ñ\",\"text\":\"a+b & =\"}]}"})
            {
                cases.push_back({"embedded_api_uses_tag_arguments." + query + "." + arguments, [query, arguments]
                {
                    Engine engine;
                    Probe probe;
                    auto endpoints = std::make_shared<Endpoints>();
                    for (const auto method : {Method::_GET, Method::_POST, Method::_PUT, Method::_PATCH, Method::_DELETE})
                    {
                        require(endpoints->addEndpoint(method, "echo", WebRESTFul::Security::NONE, {}, &probe, Probe::invoke),
                                "Cannot register embedded endpoint");
                    }
                    engine.endpointsHandler[1] = endpoints;
                    auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
                    auto handler = engine.createNewAPIServer_ClientHandler(&engine, socket);
                    handler->config = &engine.config;
                    const std::string line = "GET /page.html" + query + " HTTP/1.1\r\n";
                    require(handler->clientRequest.requestLine.writeIntoSubParser(line.data(), line.size()) == line.size(),
                            "Cannot parse page URL");
                    for (const std::string endpoint : {"GET/v1/echo", "POST/v1/echo", "PUT/v1/echo", "PATCH/v1/echo", "DELETE/v1/echo", "echo"})
                    {
                        FilterFile file("<!--<%jfunc/a:" + endpoint + "(" + arguments + ")%>-->");
                        probe.calls = 0;
                        require(WebRESTFul::HTMLIEngine::processResourceFile(handler.get(), file.path.string()) == Code::S_200_OK,
                                "Template processing failed");
                        require(probe.calls == 1 && probe.input == boost::json::parse(arguments),
                                "Embedded endpoint did not receive tag arguments");
                        const auto rendered = handler->getResponseContentStreamableObject()->toString();
                        require(rendered.find("\"httpResponseCode\":200") != std::string::npos
                                    && rendered.find("invalid_invokation") == std::string::npos,
                                "Embedded API failed in rendered page");
                    }
                }});
            }
        }
        cases.push_back({"embedded_api_logs_source_file", []
        {
            FilterFile file("<!--<%jfunc/a:GET/v9/missing({})%>-->\n<!--<%jfunc/b:missing({})%>-->");
            Engine engine;
            engine.config.rpcLog = std::make_shared<Mantids30::Runtime::Logs::RPCLog>();
            engine.config.rpcLog->enableColorLogging = false;
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            LoggingHandler handler(&engine, socket);
            handler.config = &engine.config;
            const auto output = captureLogs([&]
            {
                require(WebRESTFul::HTMLIEngine::processResourceFile(&handler, file.path.string()) == Code::S_200_OK, "Template processing failed");
                handler.handleAPIRequest("/", 1, "POST", "plain", {});
            });
            const std::string marker = "[source=" + file.path.string() + "]";
            const auto first = output.find(marker);
            require(first != std::string::npos && output.find(marker, first + marker.size()) != std::string::npos,
                    "Explicit/default JFUNC calls lost their source file");
            const auto message = output.find("endpoint=plain");
            const auto plain = output.rfind('\n', message);
            require(message != std::string::npos && plain != std::string::npos && output.substr(plain).find("[source=") == std::string::npos,
                    "Template source leaked into a normal API call");
        }});
        cases.push_back({"embedded_api_context_restored_after_uncaught_exception", []
        {
            Engine engine;
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            LoggingHandler handler(&engine, socket);
            handler.config = &engine.config;
            for (const std::string source : {"", "/page.html"})
            {
                bool caught = false;
                try
                {
                    handler.handleAPIRequestFromFile(source, "/", 1, "GET", "throw", boost::json::object{});
                }
                catch (const std::runtime_error &error)
                {
                    caught = true;
                    require(std::string(error.what()) == "API failure", "Unexpected embedded exception");
                }
                require(caught && !handler.isEmbeddedAPICall(), "Uncaught exception leaked embedded call state");
            }
        }});
        cases.push_back({"embedded_api_log_context_restored_after_exception", []
        {
            Engine engine;
            engine.config.rpcLog = std::make_shared<Mantids30::Runtime::Logs::RPCLog>();
            engine.config.rpcLog->enableColorLogging = false;
            auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
            LoggingHandler handler(&engine, socket);
            handler.config = &engine.config;
            const auto output = captureLogs([&]
            {
                handler.handleAPIRequestFromFile("/outer%s.html", "/", 1, "POST", "nested", {});
                require(!handler.isEmbeddedAPICall(), "Embedded call state was not restored after an exception");
                handler.log(Mantids30::Runtime::Logs::LogLevel::WARNING, "test", 2048, "plain %s", "message");
            });
            require(output.find("[source=/inner.html] inner failure") != std::string::npos, "Nested source missing");
            require(output.find("[source=/outer%s.html] outer restored") != std::string::npos, "Outer source not restored or percent interpreted");
            const auto message = output.find("plain message");
            const auto plain = output.rfind('\n', message);
            require(message != std::string::npos && plain != std::string::npos && output.substr(plain).find("[source=") == std::string::npos,
                    "Source context survived the embedded API call");
        }});
        cases.push_back({"default_accept_and_clear", []
        {
            Filter filter;
            const auto result = filter.evaluateURI("/anything", {}, {}, false, false);
            require(!result.matched && result.actions.size() == 1 && result.actions[0].type == ActionType::ACCEPT
                        && result.actions[0].statusCode == 200, "Default policy is not accept");
            filter.addFilter(denyFilter());
            require(filter.evaluateURI("/private/file", {}, {}, false, false).matched, "Registered filter did not match");
            filter.clearFilters();
            require(!filter.evaluateURI("/private/file", {}, {}, false, false).matched, "Cleared filter still matches");
        }});
        for (const std::string uri : {"/private/a", "/settings", "/private/", "/private", "/settings/child", "/SETTINGS", "/public"})
        {
            cases.push_back({"regex_full_match." + uri, [uri]
            {
                Filter filter;
                filter.addFilter(denyFilter());
                const bool expected = uri == "/settings" || uri.rfind("/private/", 0) == 0;
                require(filter.evaluateURI(uri, {}, {}, false, false).matched == expected, "Wrong regex URI matching");
            }});
        }
        for (unsigned flags = 0; flags < 64; ++flags)
        {
            cases.push_back({"requirements_matrix." + std::to_string(flags), [flags]
            {
                Filter filter;
                auto rule = denyFilter();
                rule.requiredScopes = {"READ", "WRITE"};
                rule.requiredRoles = {"EDITOR"};
                rule.rejectedScopes = {"BLOCKED"};
                rule.rejectedRoles = {"BANNED"};
                rule.requireSession = true;
                filter.addFilter(rule);
                std::set<std::string> scopes, roles;
                if (flags & 1U)
                {
                    scopes = {"READ", "WRITE"};
                }
                if (flags & 2U)
                {
                    roles.insert("EDITOR");
                }
                if (flags & 4U)
                {
                    scopes.insert("BLOCKED");
                }
                if (flags & 8U)
                {
                    roles.insert("BANNED");
                }
                const bool session = flags & 16U;
                const bool admin = flags & 32U;
                const bool expected = ((flags & 1U) || admin) && ((flags & 2U) || admin)
                    && !(flags & 4U) && !(flags & 8U) && session;
                require(filter.evaluateURI("/settings", scopes, roles, session, admin).matched == expected,
                        "Requirements/admin bypass policy incorrect");
            }});
        }
        cases.push_back({"disallow_session", []
        {
            Filter filter;
            auto rule = denyFilter();
            rule.disallowSession = true;
            filter.addFilter(rule);
            require(filter.evaluateURI("/settings", {}, {}, false, false).matched, "Anonymous rule did not match");
            require(!filter.evaluateURI("/settings", {}, {}, true, true).matched, "Admin bypassed disallowSession");
        }});
        for (const auto terminal : {ActionType::ACCEPT, ActionType::DENY, ActionType::REDIRECT})
        {
            cases.push_back({"terminal_action." + std::to_string(static_cast<int>(terminal)), [terminal]
            {
                Filter filter;
                auto rule = denyFilter();
                Action header;
                header.type = ActionType::ADD_HEADERS;
                header.httpHeaders = {{"X-First", "yes"}};
                rule.actions = {header};
                filter.addFilter(rule);
                Action stop;
                stop.type = terminal;
                rule.actions = {stop, header};
                filter.addFilter(rule);
                filter.addFilter(denyFilter());
                const auto result = filter.evaluateURI("/settings", {}, {}, false, false);
                require(result.matched && result.actions.size() == 2 && result.actions[0].type == ActionType::ADD_HEADERS
                            && result.actions[1].type == terminal, "Terminal action did not stop evaluation in order");
                require(result.toJSON().at("actions").as_array()[0].at("httpHeaders").as_array()[0].at("name") == "X-First",
                        "Action headers missing from JSON diagnostics");
            }});
        }
        cases.push_back({"empty_actions_are_safe", []
        {
            Filter filter;
            auto rule = denyFilter();
            rule.actions.clear();
            filter.addFilter(rule);
            filter.addFilter(denyFilter());
            const auto result = filter.evaluateURI("/settings", {}, {}, false, false);
            require(result.matched && result.actions.size() == 1 && result.actions[0].type == ActionType::DENY,
                    "Empty action list prevented the following filter");
        }});
        cases.push_back({"load_actions_aliases_and_defaults", []
        {
            FilterFile file(R"([{"uriRegexs":["/settings"],"actions":[
                {"type":" add-headers ","headers":{"X-A":"one"}},
                {"type":"replace headers","httpExtraHeaders":{"X-B":"two"}},
                {"type":"process","mode":"htmli"},
                {"type":"process_as_mantids_lang"},
                {"type":"process_as_raw"},
                {"action":"redirect","redirectLocation":"/login","code":307}]}])");
            Filter filter;
            require(filter.loadFiltersFromFile(file.path.string()), "Filter file not loaded");
            const auto result = filter.evaluateURI("/settings", {}, {}, false, false);
            require(result.actions.size() == 6, "Actions missing from file");
            require(result.actions[0].httpHeaders[0] == std::make_pair(std::string("X-A"), std::string("one")), "Header parsing failed");
            require(result.actions[1].type == ActionType::REPLACE_HEADERS && result.actions[1].httpHeaders[0].first == "X-B", "Header alias failed");
            require(result.actions[2].processingMode == Filter::ProcessingMode::HTMLIENGINE
                        && result.actions[3].processingMode == Filter::ProcessingMode::MANTIDSLANG
                        && result.actions[4].processingMode == Filter::ProcessingMode::RAW, "Processing aliases failed");
            require(result.actions[5].redirectLocation == "/login" && result.actions[5].statusCode == 307, "Redirect aliases failed");
        }});
        for (const std::string text : {"{", R"([{"uriRegexs":["["],"actions":["deny"]}])",
                 R"([{"actions":[{"type":"unknown"}]}])", R"([{"actions":[{"type":"deny","statusCode":65536}]}])"})
        {
            cases.push_back({"invalid_file_is_atomic." + text, [text]
            {
                Filter filter;
                FilterFile initial(R"([{"uriRegexs":["/public"],"actions":["deny"]}])");
                FilterFile invalid("[{\"uriRegexs\":[\"/settings\"],\"actions\":[\"deny\"]},"
                                   + text.substr(text.front() == '[' ? 1 : 0));
                require(filter.loadFiltersFromFile(initial.path.string()), "Initial filter load failed");
                bool threw = false;
                try
                {
                    filter.loadFiltersFromFile(invalid.path.string());
                }
                catch (const std::exception &)
                {
                    threw = true;
                }
                require(threw, "Invalid filter configuration accepted");
                require(filter.evaluateURI("/public", {}, {}, false, false).matched
                            && !filter.evaluateURI("/settings", {}, {}, false, false).matched, "Failed load partially changed filters");
            }});
        }
        cases.push_back({"document_root_autoload", []
        {
            FilterFile file(R"([{"uriRegexs":["/private/.*"],"actions":["deny"]}])");
            WebRESTFul::APIServerConfig config;
            require(config.setDocumentRootPath(file.directory.string()), "Document root rejected");
            require(config.resourceFilter && config.resourceFilter->evaluateURI("/private/file", {}, {}, false, false).matched,
                    "resources.conf was not autoloaded");
            require(!config.setDocumentRootPath((file.directory / "missing").string()), "Nonexistent root accepted");
            require(config.getDocumentRootPath() == file.directory.string(), "Invalid path replaced document root");
        }});
    }
    if (suite == "timing")
    {
        for (const double queueWait : {0.0, 12.345})
        {
            for (const bool rejectFirst : {false, true})
            {
                cases.push_back({"endpoint_timing." + std::to_string(queueWait) + (rejectFirst ? ".rejected_first" : ".keep_alive"), [queueWait, rejectFirst]
                {
                    FilterFile files("[]");
                    Engine engine;
                    auto endpoints = std::make_shared<Endpoints>();
                    require(endpoints->addEndpoint(Method::_POST, "timed", WebRESTFul::Security::NONE, {}, nullptr,
                        +[](void *, const RequestContext &, WebRESTFul::Sessions::ClientDetails &) -> APIReturn
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(5));
                            return APIReturn(boost::json::object{{"ok", true}});
                        }), "Cannot register timed endpoint");
                    engine.endpointsHandler[1] = endpoints;
                    engine.config.rpcLog = std::make_shared<Mantids30::Runtime::Logs::RPCLog>();
                    engine.config.rpcLog->enableColorLogging = false;
                    engine.config.rpcLog->setDebug(true);
                    engine.config.webLog = std::make_shared<Mantids30::Runtime::Logs::WebLog>();
                    engine.config.webLog->config.useThreadedQueue = false;
                    engine.config.webLog->config.logDirectory = files.directory.string();
                    engine.config.webLog->config.logFile = "access.json";
                    require(engine.config.webLog->start(), "Cannot start JSON access log");
                    auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
                    socket->setExecutionQueueWaitTimeMs(queueWait);
                    auto handler = engine.createNewAPIServer_ClientHandler(&engine, socket);
                    handler->config = &engine.config;
                    auto first = rawRequest("POST", rejectFirst ? "/api/v99/missing" : "/api/v1/timed", "{}");
                    first.replace(first.find("Connection: close"), 17, "Connection: keep-alive");
                    const auto output = captureLogs([&]
                    {
                        feed(*handler, first + rawRequest("POST", "/api/v1/timed", "{}"), 7);
                    }, stderr);

                    // A rejected first request must consume the connection wait as well.
                    const std::regex timing(R"(API REST Endpoint Executed \{ver=1, mode=POST, endpoint=timed, executionTimeMs=([0-9]+\.[0-9]{3}), queueWaitTimeMs=([0-9]+\.[0-9]{3})\})");
                    size_t count = 0;
                    for (auto it = std::sregex_iterator(output.begin(), output.end(), timing); it != std::sregex_iterator(); ++it)
                    {
                        require(std::stod((*it)[1].str()) >= 5.0, "Execution timing omitted endpoint work");
                        const double expectedQueueWait = !rejectFirst && count == 0 ? queueWait : 0.0;
                        require(std::stod((*it)[2].str()) == expectedQueueWait, "Queue wait leaked across keep-alive requests");
                        ++count;
                    }
                    require(count == (rejectFirst ? 1U : 2U), "Missing endpoint timing logs or fractional milliseconds");

                    // Verify actual file output, including numeric JSON types and one entry per request.
                    std::ifstream accessLog(files.directory / "access.json");
                    std::string line;
                    count = 0;
                    while (std::getline(accessLog, line))
                    {
                        const auto entry = boost::json::parse(line);
                        require(entry.at("executionTimeMs").is_double() && entry.at("queueWaitTimeMs").is_double(),
                                "JSON access log timings must be numbers");
                        require(entry.at("queueWaitTimeMs").as_double() == (count == 0 ? queueWait : 0.0),
                                "JSON access log reused a previous request's queue wait");
                        const double executionTime = entry.at("executionTimeMs").as_double();
                        require(executionTime >= 0.0 && (rejectFirst && count == 0 ? true : executionTime >= 5.0),
                                "JSON access log omitted internal processing time");
                        ++count;
                    }
                    require(count == 2, "Expected one JSON access log entry per HTTP request");
                }});
            }
        }
        for (const std::string format : {"json", "combined"})
        {
            cases.push_back({"web_log_protocol_rejection." + format, [format]
            {
                FilterFile files("[]");
                Engine engine;
                engine.config.webLog = std::make_shared<Mantids30::Runtime::Logs::WebLog>();
                auto &log = *engine.config.webLog;
                log.config.useThreadedQueue = false;
                log.config.logDirectory = files.directory.string();
                log.config.logFile = "access.log";
                log.config.setLogFormat(format);
                require(log.start(), "Cannot start access log");
                auto socket = std::make_shared<Mantids30::Network::Sockets::Socket_Stream_Dummy>();
                socket->setExecutionQueueWaitTimeMs(12.345);
                auto handler = engine.createNewAPIServer_ClientHandler(&engine, socket);
                handler->config = &engine.config;
                // Missing Host rejects the request before application dispatch.
                feed(*handler, "GET / HTTP/1.1\r\nConnection: close\r\n\r\n", 7);
                std::ifstream accessLog(files.directory / "access.log");
                std::string line;
                require(bool(std::getline(accessLog, line)), "Missing rejected request access log");
                if (format == "json")
                {
                    const auto entry = boost::json::parse(line);
                    require(entry.at("executionTimeMs").as_double() == 0.0
                                && entry.at("queueWaitTimeMs").as_double() == 12.345,
                            "Protocol rejection lost access log timings");
                }
                else
                {
                    require(line.find(" executionTimeMs=0.000 queueWaitTimeMs=12.345") != std::string::npos,
                            "Combined access log lost fractional millisecond timings");
                }
                require(!std::getline(accessLog, line), "Rejected request produced duplicate access log entries");
            }});
        }
    }
    return cases;
}

} // namespace WebRESTFulTests
