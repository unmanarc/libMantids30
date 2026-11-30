#include "test_support.h"

#include <Mantids30/ConfigBuilder/Server_WebRESTFul/config_builder.h>
#include <Mantids30/Core/Helpers/propertytree.h>
#include <Mantids30/Server/WebRESTFul/apiproxy_config.h>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>

namespace WebRESTFulTests::ConfigurationTests {

using Mantids30::Core::Helpers::PropertyTree;

/** @brief Check replacement behavior and preservation of the source tree. */
static void checkStringReads()
{
    boost::property_tree::ptree config;
    const std::map<std::string, std::string> vars{{"ROOT", "/srv"}, {"EMPTY", ""}, {"SELF", "%SELF%/tail"},
                                                  {"CHAIN_A", "%CHAIN_B%"}, {"CHAIN_B", "resolved"}};
    config.put("Path", "%ROOT%/%ROOT%/%UNKNOWN%/%EMPTY%/%root%");
    require(PropertyTree::getString(config, "Path", "", vars) == "/srv//srv/%UNKNOWN%//%root%", "Incorrect variable replacement");
    require(PropertyTree::getString(config, "Missing", "%ROOT%/default", vars) == "/srv/default", "Default was not resolved");
    require(PropertyTree::getString(config, "Missing", "", vars).empty(), "Empty default changed");
    require(PropertyTree::getString(config, "Path", "") == config.get<std::string>("Path"), "Empty variable map changed a value");
    config.put_value("%SELF%/%CHAIN_A%");
    require(PropertyTree::getString(config, "", "", vars) == "%SELF%/tail/resolved", "Proxy replacement order changed");
    require(config.data() == "%SELF%/%CHAIN_A%", "Source configuration was modified");
    config.put("Empty", "");
    require(PropertyTree::getString(config, "Empty", "fallback", vars).empty(), "Explicit empty string used the default");
}

/** @brief Check proxy strings while preserving strict typed option validation. */
static void checkProxy()
{
    boost::property_tree::ptree config;
    config.put("RemoteHost", "%HOST%");
    config.put("RemotePort", 8443);
    config.put("TLS.PrivateCAPath", "%ROOT%/ca.pem");
    config.put("MatchExpression", "%EXPRESSION%");
    config.put("ExtraHeaders.Authorization", "Bearer %TOKEN%:%TOKEN%:%UNKNOWN%");
    const std::map<std::string, std::string> vars{{"HOST", "backend.test"}, {"ROOT", "/srv"}, {"TOKEN", "secret"},
                                                  {"EXPRESSION", "IS_EQUAL($request.method,\"GET\")"}};
    const auto params = WebRESTFul::APIProxyConfig::createAPIProxyParams(nullptr, config, vars);
    require(bool(params), "Resolved proxy configuration was rejected");
    require(params->remoteHost == "backend.test" && params->remotePort == 8443, "Incorrect proxy destination");
    require(params->privateCAPath == "/srv/ca.pem", "Proxy CA path was not resolved");
    require(params->matchExpression && params->matchExpression->isCompiled(), "Proxy expression was not resolved before compilation");
    require(params->extraHeaders.at("Authorization") == "Bearer secret:secret:%UNKNOWN%", "Proxy headers changed behavior");
    config.put("RemotePort", "invalid");
    require(!WebRESTFul::APIProxyConfig::createAPIProxyParams(nullptr, config, vars), "Invalid typed proxy option was accepted");
}

/** @brief Own temporary resources, JWT secret and web logs for builder checks. */
struct Files
{
    std::filesystem::path root;

    /** @brief Create isolated fixture files with private secret permissions. */
    Files()
    {
        root = std::filesystem::temp_directory_path() / ("mantids-config-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(std::filesystem::create_directories(root / "assets"), "Cannot create configuration test directory");
        std::ofstream secret(root / "secret.key");
        secret << "configuration-test-secret\n";
        secret.close();
        require(bool(secret), "Cannot write configuration test secret");
        std::filesystem::permissions(root / "secret.key", std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
    }

    /** @brief Remove all fixture files after the engine has been destroyed. */
    ~Files()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }
};

/** @brief Build an engine with variables in resources, authentication, logs and redirects. */
static void checkRESTBuilder(bool explicitResources)
{
    Files files;
    boost::property_tree::ptree config;
    config.put("Listener_TCP.Protocol", "%PROTOCOL%");
    config.put("Listener_TCP.ListenAddr", "%ADDRESS%");
    config.put("Listener_TCP.ListenPort", 0);
    config.put("Threads.UseThreadPool", false);
    if (explicitResources)
    {
        config.put("ResourcesPath", "%ROOT%");
    }
    config.put("OverlappedDirectories./assets.Path", "%ROOT%/assets");
    config.put("API.Origins", "%ORIGIN%,%ORIGIN%");
    config.put("Login.Origins", "%ORIGIN%");
    config.put("Login.CallbackEndpointName", "%CALLBACK%");
    config.put("Login.RedirectURL", "%ORIGIN%/login");
    config.put("RedirectPathOn404", "/%CALLBACK%");
    config.put("Redirections./old", "%ORIGIN%/new");
    config.put("JWT.Algorithm", "%ALGORITHM%");
    config.put("JWT.HMACSecretFile", "%ROOT%/secret.key");
    config.put("JWT.CreateIfNotPresent", false);
    config.put("Logs.Dir", "%ROOT%");
    config.put("Logs.File", "%LOGFILE%");
    config.put("Logs.MaxFileSize", "%SIZE%");
    config.put("Logs.LogFormat", "%FORMAT%");
    config.put("Logs.RotateSchedule.Minute", "%MINUTE%");
    // Keep fixture logging synchronous so the engine owns no logging worker threads.
    config.put("Logs.UseThreadedQueue", false);
    config.put("Logs.RotateOnSchedule", false);
    config.put("Logs.RotateOnStartup", false);
    const std::map<std::string, std::string> vars{{"ROOT", files.root.string()}, {"ORIGIN", "https://app.test"}, {"CALLBACK", "return"},
                                                  {"ALGORITHM", "HS256"}, {"PROTOCOL", "TCP"}, {"ADDRESS", "127.0.0.1"}, {"LOGFILE", "test.log"},
                                                  {"SIZE", "2Kb"}, {"FORMAT", "COMBINED"}, {"MINUTE", "15"}};
    const auto log = std::make_shared<Mantids30::Runtime::Logs::AppLog>();
    using Builder = Mantids30::ConfigBuilder::Server_WebRESTFul::Builder;
    // Bind an ephemeral loopback port; do not start accepting connections.
    const std::unique_ptr<WebRESTFul::Engine> engine(Builder::createRESTfulEngine(config, log, {}, "config-test", "%ROOT%", 0, vars));
    require(bool(engine), "Cannot build REST engine with configuration variables");
    require(engine->config.getDocumentRootPath() == files.root.string(), "Resource path was not resolved");
    require(engine->config.getOverlappedDirectories().front().second == (files.root / "assets").string(), "Overlapped directory path was not resolved");
    require(engine->config.permittedAPIOrigins == std::set<std::string>{"https://app.test"}, "API origins were not resolved before splitting");
    require(engine->config.permittedLoginOrigins == std::set<std::string>{"https://app.test"}, "Login origins were not resolved");
    require(engine->config.loginCallbackAPIEndpointName == "return", "Callback name was not resolved");
    require(engine->config.defaultLoginRedirect == "https://app.test/login", "Login redirect was not resolved");
    require(engine->config.redirectPathOn404 == "/return", "404 redirect was not resolved");
    require(engine->config.redirections.at("/old") == "https://app.test/new", "Redirection node value was not resolved");
    require(engine->config.jwtSigner && engine->config.jwtValidator, "JWT strings were not resolved");
    const auto &webLog = engine->config.webLog->config;
    require(webLog.logDirectory == files.root.string() && webLog.logFile == "test.log", "Web log path was not resolved");
    require(webLog.getMaxFileSize() == 2048 && webLog.getLogFormat() == Mantids30::Runtime::Logs::WebLog::Config::COMBINED, "Web log format or size was not resolved");
    require(webLog.rotationSchedule.minute == 15 && !webLog.rotationSchedule.hour, "Log rotation defaults or variables failed");
}

} // namespace WebRESTFulTests::ConfigurationTests

/** @brief Run configuration substitution regressions. */
int main()
{
    try
    {
        using namespace WebRESTFulTests::ConfigurationTests;
        checkStringReads();
        checkProxy();
        checkRESTBuilder(true);
        checkRESTBuilder(false);
        std::cout << "Configuration substitution checks passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
