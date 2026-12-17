#include "config_builder.h"

#include <Mantids30/Core/Helpers/propertytree.h>

#include <Mantids30/ConfigBuilder/Runtime_Logs/config_builder.h>
#include <Mantids30/ConfigBuilder/DataFormat_JWT/config_builder.h>
#include <Mantids30/Server/WebRESTFul/apiproxy_config.h>

#include <Mantids30/Network/Sockets/socket_tcp.h>
#include <Mantids30/Network/Sockets/socket_tls.h>
#include <boost/algorithm/string/classification.hpp>
#include <boost/algorithm/string/split.hpp>
#include <cerrno>
#include <cinttypes>
#include <filesystem>
#include <openssl/err.h>
#include <system_error>
#include <cstring>
#include <memory>

using namespace Mantids30;
using Mantids30::Core::Helpers::PropertyTree;
using namespace Mantids30::Network;
using namespace Mantids30::Runtime::Logs;

namespace Mantids30::ConfigBuilder::Server_WebRESTFul::Detail::EngineConfiguration
{
/** @brief Split comma-separated values into unique nonempty entries, preserving whitespace. */
static std::set<std::string> parseCommaSeparatedString(const std::string &input)
{
    std::set<std::string> result;
    boost::split(result, input, boost::is_any_of(","));
    result.erase("");
    return result;
}

/** @brief Resolve each node once in a local configuration subtree before downstream parsing. */
static void resolveConfigurationVariables(boost::property_tree::ptree &config, const std::map<std::string, std::string> &vars)
{
    config.data() = PropertyTree::get<std::string>(config, "", vars);
    for (auto &option : config)
    {
        resolveConfigurationVariables(option.second, vars);
    }
}

/** @brief Read optional PWA settings with variable substitution and report invalid configuration. */
static bool configurePWA(Mantids30::Server::WebRESTFul::APIServerConfig &webConfig, const boost::property_tree::ptree &config,
                         Mantids30::Runtime::Logs::AppLog *appLog, const std::string &serviceName,
                         const std::map<std::string, std::string> &vars)
{
    try
    {
        if (!config.get_child_optional("PWA.Enabled") || !PropertyTree::get<bool>(config, "PWA.Enabled", vars))
        {
            return true;
        }
        Mantids30::Server::WebRESTFul::PWAConfig pwa;
        pwa.name = serviceName;
        // Keep option names and their value-object destinations together to share default handling.
        const std::pair<const char *, std::string *> fields[] = {
            {"Name", &pwa.name}, {"ShortName", &pwa.shortName}, {"Description", &pwa.description},
            {"StartURL", &pwa.startURL}, {"Scope", &pwa.scope}, {"Display", &pwa.display},
            {"ThemeColor", &pwa.themeColor}, {"BackgroundColor", &pwa.backgroundColor},
            {"ManifestPath", &pwa.manifestPath}, {"ServiceWorkerPath", &pwa.serviceWorkerPath},
            {"RegistrationScriptPath", &pwa.registrationScriptPath}};
        for (const auto &field : fields)
        {
            *field.second = PropertyTree::get<std::string>(config, std::string("PWA.") + field.first, *field.second, vars);
        }
        if (const auto icons = config.get_child_optional("PWA.Icons"))
        {
            pwa.icons.clear();
            for (const auto &entry : *icons)
            {
                Mantids30::Server::WebRESTFul::PWAConfig::Icon icon;
                icon.src = PropertyTree::get<std::string>(entry.second, "Src", vars);
                icon.sizes = PropertyTree::get<std::string>(entry.second, "Sizes", vars);
                icon.type = PropertyTree::get<std::string>(entry.second, "Type", icon.type, vars);
                icon.purpose = PropertyTree::get<std::string>(entry.second, "Purpose", icon.purpose, vars);
                pwa.icons.push_back(std::move(icon));
            }
        }
        std::string error;
        if (webConfig.setAsPWA(pwa, &error))
        {
            return true;
        }
        appLog->log0(__func__, LogLevel::CRITICAL, "Invalid PWA configuration: %s", error.c_str());
    }
    catch (const boost::property_tree::ptree_error &error)
    {
        appLog->log0(__func__, LogLevel::CRITICAL, "Invalid PWA configuration: %s", error.what());
    }
    return false;
}

/**
 * @brief Describe a failed TLS credential load using its OS and OpenSSL errors.
 * @param filePath Resolved credential filename, relative to the current working directory or absolute.
 * @param systemError errno captured immediately after the failed load.
 * @return Absolute filename and diagnostic reasons, without credential contents.
 * @note Consumes the calling thread's OpenSSL error queue.
 */
static std::string describeTLSFileError(const std::string &filePath, int systemError)
{
    std::string reasons;
    if (systemError != 0)
    {
        reasons = std::error_code(systemError, std::generic_category()).message();
    }
    while (const auto error = ERR_get_error())
    {
        char description[256];
        ERR_error_string_n(error, description, sizeof(description));
        if (!reasons.empty())
        {
            reasons += "; ";
        }
        reasons += description;
    }
    if (reasons.empty())
    {
        reasons = "Unable to read or parse PEM file";
    }
    std::error_code pathError;
    const auto absolutePath = std::filesystem::absolute(filePath, pathError);
    return "'" + (pathError ? filePath : absolutePath.string()) + "': " + reasons;
}

/** @brief Create a TCP or TLS listener according to its configuration and required transport options. */
static std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> createListenerSocket(const boost::property_tree::ptree &listenerConfig, Mantids30::Runtime::Logs::AppLog *appLog,
                                                                                        const std::string &listenerName, uint64_t options, const std::map<std::string, std::string> &vars)
{
    using namespace Mantids30::Network;
    using namespace Mantids30::Runtime::Logs;

    std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> sock;
    std::string protocol = PropertyTree::get<std::string>(listenerConfig, "Protocol", "TCP", vars);

    bool isTLS = (protocol == "TLS");

    if (!isTLS && (options & Mantids30::ConfigBuilder::Server_WebRESTFul::REST_ENGINE_MANDATORY_SSL))
    {
        appLog->log0(__func__, LogLevel::CRITICAL, "Error creating listener %s: %s", listenerName.c_str(), "TLS is required/mandatory for this service.");
        return nullptr;
    }
    if (isTLS && (options & Mantids30::ConfigBuilder::Server_WebRESTFul::REST_ENGINE_NO_SSL))
    {
        appLog->log0(__func__, LogLevel::CRITICAL, "Error creating listener %s: %s", listenerName.c_str(), "TLS is not available on this service.");
        return nullptr;
    }

    if (isTLS)
    {
        std::shared_ptr<Mantids30::Network::Sockets::Socket_TLS> tlsSocket = std::make_shared<Mantids30::Network::Sockets::Socket_TLS>();
        tlsSocket->tlsKeys.setSecurityLevel(-1);

        const auto crtFile = PropertyTree::get<std::string>(listenerConfig, "TLS.CertFile", "snakeoil.crt", vars);
        // Isolate this load's diagnostics from earlier OpenSSL operations on this thread.
        ERR_clear_error();
        errno = 0;
        if (!tlsSocket->tlsKeys.loadPublicKeyFromPEMFile(crtFile.c_str()))
        {
            const int systemError = errno;
            const auto detail = describeTLSFileError(crtFile, systemError);
            appLog->log0(__func__, LogLevel::CRITICAL, "Error creating listener %s: TLS.CertFile=%s", listenerName.c_str(), detail.c_str());
            return nullptr;
        }
        const auto keyFile = PropertyTree::get<std::string>(listenerConfig, "TLS.KeyFile", "snakeoil.key", vars);
        // Isolate this load's diagnostics from earlier OpenSSL operations on this thread.
        ERR_clear_error();
        errno = 0;
        if (!tlsSocket->tlsKeys.loadPrivateKeyFromPEMFile(keyFile.c_str()))
        {
            const int systemError = errno;
            const auto detail = describeTLSFileError(keyFile, systemError);
            appLog->log0(__func__, LogLevel::CRITICAL, "Error creating listener %s: TLS.KeyFile=%s", listenerName.c_str(), detail.c_str());
            return nullptr;
        }
        sock = tlsSocket;
    }
    else
    {
        sock = std::make_shared<Mantids30::Network::Sockets::Socket_TCP>();
    }

    sock->setUseIPv6(PropertyTree::get<bool>(listenerConfig, "UseIPv6", false, vars));
    return sock;
}

} // namespace Mantids30::ConfigBuilder::Server_WebRESTFul::Detail::EngineConfiguration

using namespace Mantids30::ConfigBuilder::Server_WebRESTFul::Detail::EngineConfiguration;

Mantids30::Server::WebRESTFul::Engine *Mantids30::ConfigBuilder::Server_WebRESTFul::Builder::createRESTfulEngine(const boost::property_tree::ptree &config,
                                                                                                               const std::shared_ptr<Mantids30::Runtime::Logs::AppLog> &appLog,
                                                                                                               const std::shared_ptr<Mantids30::Runtime::Logs::RPCLog> &rpcLog,
                                                                                                               const std::string &serviceName, const std::string &defaultResourcePath, uint64_t options,
                                                                                                               const std::map<std::string, std::string> &vars)
{
    using namespace Mantids30;
    std::list<std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream>> listenerSockets;

    // Parse all Listener_* blocks
    for (const auto &kv : config)
    {
        if (kv.first.find("Listener_") != 0)
        {
            continue;
        }

        const std::string &listenerName = kv.first;
        const boost::property_tree::ptree &listenerConfig = kv.second;

        uint16_t listenPort = PropertyTree::get<uint16_t>(listenerConfig, "ListenPort", 0, vars);
        std::string listenAddr = PropertyTree::get<std::string>(listenerConfig, "ListenAddr", "0.0.0.0", vars);

        std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> sock = createListenerSocket(listenerConfig, appLog.get(), listenerName, options, vars);
        if (!sock)
        {
            return nullptr;
        }

        if (sock->listenOn(listenPort, listenAddr.c_str()))
        {
            listenerSockets.push_back(sock);
            appLog->log0(__func__, LogLevel::DEBUG, "[%s] Listener %s is now listening at %s:%" PRIu16 "", serviceName.c_str(), listenerName.c_str(), listenAddr.c_str(),
                         listenPort);
        }
        else
        {
            appLog->log0(__func__, LogLevel::CRITICAL, "Error starting %s Service listener %s @%s:%" PRIu16 ": %s", serviceName.c_str(), listenerName.c_str(),
                         listenAddr.c_str(), listenPort, sock->getLastError().c_str());
            return nullptr;
        }
    }

    if (listenerSockets.empty())
    {
        appLog->log0(__func__, LogLevel::CRITICAL, "Error starting %s Service: %s", serviceName.c_str(), "No valid listeners configured.");
        return nullptr;
    }

    // Create and configure the web server instance
    {
        // Retain ownership until every initialization step has succeeded.
        std::unique_ptr<Mantids30::Server::WebRESTFul::Engine> webServerOwner = std::make_unique<Mantids30::Server::WebRESTFul::Engine>();
        Mantids30::Server::WebRESTFul::Engine *webServer = webServerOwner.get();
        // Setup the App Log
        webServer->config.appLog = appLog;
        // Setup the RPC Log:
        webServer->config.rpcLog = rpcLog;
        // Setup the WEB Log:
        webServer->config.webLog = Mantids30::ConfigBuilder::Runtime_Logs::Builder::createWebLog(appLog, config, vars);
        if (!webServer->config.webLog)
        {
            return nullptr;
        }

        appLog->log0(__func__, LogLevel::DEBUG, "[%p] %s service listeners configured", reinterpret_cast<void *>(webServer), serviceName.c_str());

        std::string resourcesPath = PropertyTree::get<std::string>(config, "ResourcesPath", defaultResourcePath, vars);
        if ((options & REST_ENGINE_DISABLE_RESOURCES) == 0)
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] Setting document root path to %s", reinterpret_cast<void *>(webServer), resourcesPath.c_str());
            if (!webServer->config.setDocumentRootPath(resourcesPath))
            {
                appLog->log0(__func__, LogLevel::CRITICAL, "[%p] Error locating web server resources at %s", reinterpret_cast<void *>(webServer), resourcesPath.c_str());
                return nullptr;
            }
        }

        // Handle Overlapped Directories
        try
        {
            const boost::property_tree::ptree &overlappedDirs = config.get_child("OverlappedDirectories");
            for (const auto &dirPair : overlappedDirs)
            {
                const std::string &mountPoint = dirPair.first;
                const boost::property_tree::ptree &dirConfig = dirPair.second;

                std::string path = PropertyTree::get<std::string>(dirConfig, "Path", "", vars);
                if (!path.empty())
                {
                    appLog->log0(__func__, LogLevel::DEBUG, "[%p] Adding overlapped directory at %s -> %s", reinterpret_cast<void *>(webServer), mountPoint.c_str(), path.c_str());
                    webServer->config.addOverlappedDirectory(mountPoint, path);
                }
                else
                {
                    appLog->log0(__func__, LogLevel::WARNING, "[%p] Skipped overlapped directory at %s due to missing Path", reinterpret_cast<void *>(webServer), mountPoint.c_str());
                }
            }
        }
        catch (const boost::property_tree::ptree_error &)
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] No OverlappedDirectories configuration found", reinterpret_cast<void *>(webServer));
        }

        // All the API will be accessible from this Origins...
        std::string rawOrigins = PropertyTree::get<std::string>(config, "API.Origins", "", vars);

        if (!rawOrigins.empty())
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] Setting permitted API origins from %s", reinterpret_cast<void *>(webServer), rawOrigins.c_str());
        }
        else
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] API Origins are not set. External calls to this API will be blocked", reinterpret_cast<void *>(webServer));
        }

        webServer->config.permittedAPIOrigins = parseCommaSeparatedString(rawOrigins);

        // All the API will be accessible from this Origins...
        std::string loginCallbackAPIEndpointName = PropertyTree::get<std::string>(config, "Login.CallbackEndpointName", "callback", vars);
        appLog->log0(__func__, LogLevel::DEBUG, "[%p] Setting API Login callback endpoint name to /api/v1/%s", reinterpret_cast<void *>(webServer), loginCallbackAPIEndpointName.c_str());
        webServer->config.loginCallbackAPIEndpointName = loginCallbackAPIEndpointName;

        // The login can be made from this origins (will receive)
        // Set the permitted origin (login IAM location Origin)
        std::string loginOrigins = PropertyTree::get<std::string>(config, "Login.Origins", "", vars);

        if (loginOrigins.empty())
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] This web server does not allow any Login Origin (Callback Disabled)", reinterpret_cast<void *>(webServer));
        }
        else
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] Setting permitted login origins from %s", reinterpret_cast<void *>(webServer), loginOrigins.c_str());
        }

        webServer->config.debugResourceFilter = PropertyTree::get<bool>(config, "ResourcesFilter.Debug", false, vars);

        webServer->config.permittedLoginOrigins = parseCommaSeparatedString(loginOrigins);

        // Set the login redirect on 404:
        std::string redirectPathOn404 = PropertyTree::get<std::string>(config, "RedirectPathOn404", "", vars);
        appLog->log0(__func__, LogLevel::DEBUG, "[%p] Setting login redirect path on 404 to %s", reinterpret_cast<void *>(webServer), redirectPathOn404.c_str());
        webServer->config.redirectPathOn404 = redirectPathOn404;

        // Set the login IAM location:
        std::string loginRedirectURL = PropertyTree::get<std::string>(config, "Login.RedirectURL", "/login", vars);
        appLog->log0(__func__, LogLevel::DEBUG, "[%p] Setting default login redirect URL to %s", reinterpret_cast<void *>(webServer), loginRedirectURL.c_str());
        webServer->config.defaultLoginRedirect = loginRedirectURL;

        if ((options & REST_ENGINE_NOCONFIG_JWT) == 0)
        {
            // JWT
            webServer->config.jwtSigner = Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createJWTSigner(appLog.get(), config, "JWT", vars);
            webServer->config.jwtValidator = Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createJWTValidator(appLog.get(), config, "JWT", vars);

            if (!webServer->config.jwtValidator)
            {
                appLog->log0(__func__, LogLevel::CRITICAL, "[%p] We need at least a JWT Validator.", reinterpret_cast<void *>(webServer));
                return nullptr;
            }
        }

        if (!configurePWA(webServer->config, config, appLog.get(), serviceName, vars))
        {
            return nullptr;
        }

        // Setup the callbacks:
        webServer->callbacks.onProtocolInitializationFailure = handleProtocolInitializationFailure;
        webServer->callbacks.onClientAcceptTimeoutOccurred = handleClientAcceptTimeoutOccurred;
        webServer->callbacks.onClientConnectionLimitPerIPReached = handleClientConnectionLimitPerIPReached;

        bool bTranslateTextMessagesToJSON = PropertyTree::get<bool>(config, "WebSockets.TranslateTextMessagesToJSON", true, vars);
        webServer->config.webSockets.translateWebSocketTextMessagesToJSON = bTranslateTextMessagesToJSON;

        bool bSendWebSocketSessionIDAtConnection = PropertyTree::get<bool>(config, "WebSockets.SendWebSocketSessionIDAtConnection", true, vars);
        webServer->config.webSockets.sendWebSocketSessionIDAtConnection = bSendWebSocketSessionIDAtConnection;

        size_t bMaxSubscriptionTopicsPerConnection = PropertyTree::get<size_t>(config, "WebSockets.MaxSubscriptionTopicsPerConnection", 64, vars);
        webServer->config.webSockets.maxSubscriptionTopicsPerConnection = bMaxSubscriptionTopicsPerConnection;

        size_t bMaxConnectionsPerUserPerEndpoint = PropertyTree::get<size_t>(config, "WebSockets.MaxConnectionsPerUserPerEndpoint", 64, vars);
        webServer->config.webSockets.maxConnectionsPerUserPerEndpoint = bMaxConnectionsPerUserPerEndpoint;

        // Use a thread pool or multi-threading based on configuration
        bool useThreadPool = PropertyTree::get<bool>(config, "Threads.UseThreadPool", false, vars);

        appLog->log0(__func__, LogLevel::DEBUG, "[%p] Using %s", reinterpret_cast<void *>(webServer), useThreadPool ? "thread pool" : "multi-threading");

        // Resolve a local copy before acceptors parse their typed thread settings.
        const boost::property_tree::ptree defaultThreadConfig;
        auto threadConfig = config.get_child("Threads", defaultThreadConfig);
        resolveConfigurationVariables(threadConfig, vars);

        if (useThreadPool)
        {
            webServer->setAcceptPoolThreaded(listenerSockets, threadConfig);
        }
        else
        {
            webServer->setAcceptMultiThreaded(listenerSockets, threadConfig);
        }

        // WebServer Extras:
        if (config.find("Proxies") != config.not_found())
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] Loading proxies...", reinterpret_cast<void *>(webServer));
            // Loading proxies...

            for (const auto &proxy : config.get_child("Proxies"))
            {
                std::shared_ptr<Mantids30::Server::WebRESTFul::APIProxyParameters> param = Mantids30::Server::WebRESTFul::APIProxyConfig::createAPIProxyParams(appLog.get(), proxy.second, vars);
                if (!param)
                {
                    appLog->log0(__func__, LogLevel::CRITICAL, "Invalid proxy configuration for path '%s'", proxy.first.c_str());
                    return nullptr;
                }
                param->proxyPath = proxy.first;
                param->appLog = appLog.get();

                appLog->log0(__func__, LogLevel::INFO, "[%p] Loading proxy to path '%s' at %s Service", reinterpret_cast<void *>(webServer), param->proxyPath.c_str(), serviceName.c_str());

                webServer->config.dynamicRequestHandlersByRoute.emplace_back(
                    param->proxyPath, Mantids30::Server::WebRESTFul::APIServerConfig::DynamicRequestHandlerDef{&Mantids30::Server::WebRESTFul::APIProxy, param, param->matchExpression});
            }
        }

        if (config.find("Redirections") != config.not_found())
        {
            appLog->log0(__func__, LogLevel::DEBUG, "[%p] Loading redirections...", reinterpret_cast<void *>(webServer));
            // Loading redirections...

            for (const auto &redirection : config.get_child("Redirections"))
            {
                std::string path = redirection.first;
                std::string url = PropertyTree::get<std::string>(redirection.second, "", "/", vars);

                appLog->log0(__func__, LogLevel::INFO, "[%p] Loading transparent redirection to path '%s' for URL '%s'", reinterpret_cast<void *>(webServer), path.c_str(), url.c_str());

                webServer->config.redirections[path] = url;
            }
        }

        return webServerOwner.release();
    }
}

bool Mantids30::ConfigBuilder::Server_WebRESTFul::Builder::handleProtocolInitializationFailure(void *data, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock)
{
    if (!sock->isSecure())
    {
        return true;
    }

    Mantids30::Server::WebRESTFul::APIServerCore *core = static_cast<Mantids30::Server::WebRESTFul::APIServerCore *>(data);

    std::shared_ptr<Mantids30::Network::Sockets::Socket_TLS> secSocket = std::dynamic_pointer_cast<Mantids30::Network::Sockets::Socket_TLS>(sock);

    for (const std::string &i : secSocket->getTLSErrorsAndClear())
    {
        if (!strstr(i.c_str(), "certificate unknown"))
        {
            // A peer that drops the connection during the handshake (health
            // checks, keep-alive probes, abrupt client aborts) produces an
            // "unexpected eof" / zero-return error. Log those at DEBUG level
            // instead of ERR.
            const bool isPeerAbort = strstr(i.c_str(), "unexpected eof") != nullptr || strstr(i.c_str(), "zero return") != nullptr;
            core->config.appLog->log1(__func__, sock->getRemotePairStr(), isPeerAbort ? LogLevel::DEBUG : LogLevel::ERR, "TLS: %s", i.c_str());
        }
    }
    return true;
}

bool Mantids30::ConfigBuilder::Server_WebRESTFul::Builder::handleClientAcceptTimeoutOccurred(void *data, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock)
{
    Mantids30::Server::WebRESTFul::APIServerCore *core = static_cast<Mantids30::Server::WebRESTFul::APIServerCore *>(data);

    core->config.appLog->log1(__func__, sock->getRemotePairStr(), LogLevel::ERR, "RESTful Service Timed Out.");
    return true;
}

bool Mantids30::ConfigBuilder::Server_WebRESTFul::Builder::handleClientConnectionLimitPerIPReached(void *data, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock)
{
    Mantids30::Server::WebRESTFul::APIServerCore *core = static_cast<Mantids30::Server::WebRESTFul::APIServerCore *>(data);

    core->config.appLog->log1(__func__, sock->getRemotePairStr(), LogLevel::DEBUG, "Client Connection Limit Per IP Reached...");
    return true;
}
