#pragma once

#include <Mantids30/Server/WebRESTFul/engine.h>
#include <Mantids30/Runtime/Logs/applog.h>
#include <Mantids30/Runtime/Logs/rpclog.h>
#include <boost/property_tree/ptree.hpp>

namespace Mantids30::ConfigBuilder::Server_WebRESTFul {

// Define options as bit flags
constexpr uint64_t REST_ENGINE_NOCONFIG_JWT = 1ULL << 0;      // Bit 0: Do not configure JWT
constexpr uint64_t REST_ENGINE_NO_SSL = 1ULL << 1;            // Bit 1: Do not configure SSL/TLS
constexpr uint64_t REST_ENGINE_DISABLE_RESOURCES = 1ULL << 2; // Bit 2: Disable Resources (don't look for resource path)
constexpr uint64_t REST_ENGINE_MANDATORY_SSL = 1ULL << 3;     // Bit 3: The SSL is mandatory...

class Builder
{
public:
    Builder() = default;
    /**
     * @brief Create a REST engine with listeners, resources, authentication, optional PWA metadata and proxies.
     * @param ptr Web server configuration.
     * @param log Application logger.
     * @param rpcLog RPC logger.
     * @param serviceName Service name used in logs.
     * @param defaultResourcePath Default document root, also subject to variable substitution.
     * @param options REST_ENGINE_* configuration flags.
     * @param vars Variables substituted in configuration values, excluding expressions and regex patterns.
     * @return Owning engine pointer, or nullptr on initialization failure.
     */
    static Mantids30::Server::WebRESTFul::Engine *createRESTfulEngine(const boost::property_tree::ptree &ptr, const std::shared_ptr<Mantids30::Runtime::Logs::AppLog> &log,
                                                                  const std::shared_ptr<Mantids30::Runtime::Logs::RPCLog> &rpcLog, const std::string &serviceName,
                                                                  const std::string &defaultResourcePath, uint64_t options = 0, const std::map<std::string, std::string> &vars = {});

private:
    static bool handleProtocolInitializationFailure(void *data, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock);
    static bool handleClientAcceptTimeoutOccurred(void *data, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock);
    static bool handleClientConnectionLimitPerIPReached(void *data, const std::shared_ptr<Mantids30::Network::Sockets::Socket_Stream> &sock);
};

} // namespace Mantids30::ConfigBuilder::Server_WebRESTFul
