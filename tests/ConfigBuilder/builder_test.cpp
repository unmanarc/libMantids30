/** @file @brief Regression checks for configuration builder defaults and initialization failures. */
#include <Mantids30/ConfigBuilder/DataFormat_JWT/config_builder.h>
#include <Mantids30/ConfigBuilder/Runtime_Logs/config_builder.h>
#include <Mantids30/ConfigBuilder/Server_WebRESTFul/config_builder.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace ConfigBuilderTests {

using JWTBuilder = Mantids30::ConfigBuilder::DataFormat_JWT::Builder;
using LogBuilder = Mantids30::ConfigBuilder::Runtime_Logs::Builder;
using RESTBuilder = Mantids30::ConfigBuilder::Server_WebRESTFul::Builder;
using Mantids30::Runtime::Logs::AppLog;
using Mantids30::Server::WebRESTFul::Engine;
using namespace Mantids30::ConfigBuilder::Server_WebRESTFul;

/** @brief Keep regression assertions enabled in every build type. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Own isolated configuration files and remove them on every exit path. */
struct Files
{
    std::filesystem::path root;

    /** @brief Create a unique directory for this test process. */
    Files()
    {
        root = std::filesystem::temp_directory_path() / ("mantids-builder-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        require(std::filesystem::create_directory(root), "Cannot create fixture directory");
    }

    /** @brief Remove fixture files after all builders have released them. */
    ~Files()
    {
        std::error_code error;
        std::filesystem::remove_all(root, error);
    }

    /** @brief Configure a synchronous web log without startup rotation. */
    boost::property_tree::ptree logConfig() const
    {
        boost::property_tree::ptree config;
        config.put("Logs.Dir", root.string());
        config.put("Logs.UseThreadedQueue", false);
        config.put("Logs.RotateOnStartup", false);
        return config;
    }

    /** @brief Add a loopback listener and document root while omitting optional thread settings. */
    boost::property_tree::ptree restConfig() const
    {
        auto config = logConfig();
        config.put("Listener_TCP.ListenAddr", "127.0.0.1");
        config.put("Listener_TCP.ListenPort", 0);
        config.put("ResourcesPath", root.string());
        return config;
    }

    /** @brief Configure short-lived RSA fixtures with creation enabled. */
    boost::property_tree::ptree rsaConfig() const
    {
        boost::property_tree::ptree config;
        config.put("JWT.Algorithm", "RS256");
        config.put("JWT.PrivateKeyFile", (root / "jwt.key").string());
        config.put("JWT.PublicKeyFile", (root / "jwt.pub").string());
        config.put("JWT.CreateRSASize", 2048);
        return config;
    }
};

/** @brief Missing thread options must use the acceptor defaults without throwing. */
static void checkRESTDefaults()
{
    Files files;
    const auto log = std::make_shared<AppLog>(0);
    const auto config = files.restConfig();
    const std::unique_ptr<Engine> engine(RESTBuilder::createRESTfulEngine(config, log, {}, "test", "", REST_ENGINE_NOCONFIG_JWT));
    require(bool(engine), "REST builder rejected missing optional Threads block");
    require(engine->config.getDocumentRootPath() == files.root.string(), "REST builder changed the configured root");
    require(!config.get_child_optional("Threads"), "REST builder changed its input configuration");
}

/** @brief Disabling resources must bypass path lookup for both empty and nonexistent roots. */
static void checkRESTResources()
{
    Files files;
    const auto log = std::make_shared<AppLog>(0);
    for (const auto &path : {std::string(), (files.root / "missing").string(), files.root.string()})
    {
        auto config = files.restConfig();
        config.put("Threads.UseThreadPool", false);
        config.put("ResourcesPath", path);
        const std::unique_ptr<Engine> engine(RESTBuilder::createRESTfulEngine(config, log, {}, "test", "", REST_ENGINE_NOCONFIG_JWT | REST_ENGINE_DISABLE_RESOURCES));
        require(bool(engine), "Disabled resources caused engine initialization to fail");
        require(engine->config.getDocumentRootPath().empty(), "Disabled resources configured a document root");
    }
}

/** @brief Failed resource, JWT and proxy setup must release the engine and its log references. */
static void checkRESTCleanup()
{
    Files files;
    const auto log = std::make_shared<AppLog>(0);
    for (const auto &failure : {"resources", "jwt", "proxy"})
    {
        auto config = files.restConfig();
        config.put("Threads.UseThreadPool", false);
        uint64_t options = REST_ENGINE_NOCONFIG_JWT;
        if (std::string(failure) == "resources")
        {
            config.put("ResourcesPath", (files.root / "missing").string());
        }
        else if (std::string(failure) == "jwt")
        {
            config.put("JWT.HMACSecretFile", (files.root / "missing.key").string());
            config.put("JWT.CreateIfNotPresent", false);
            options = 0;
        }
        else
        {
            config.put("Proxies./backend.RemotePort", "invalid");
        }
        const auto references = log.use_count();
        const std::unique_ptr<Engine> engine(RESTBuilder::createRESTfulEngine(config, log, {}, "test", "", options));
        require(!engine, "REST builder accepted failed initialization");
        require(log.use_count() == references, "Failed REST builder leaked its engine or web log");
    }
}

/** @brief Accept wildcard and valid schedule boundaries; reject malformed and impossible values. */
static void checkLogSchedule()
{
    Files files;
    struct Field
    {
        const char *name;
        uint32_t minimum;
        uint32_t maximum;
    };
    const Field fields[] = {{"Minute", 0, 59}, {"Hour", 0, 23}, {"DayOfWeek", 0, 6}, {"DayOfMonth", 1, 31}, {"Month", 1, 12}};
    for (const auto &field : fields)
    {
        const std::string key = std::string("Logs.RotateSchedule.") + field.name;
        for (const auto &invalid : {std::string(), std::string("invalid"), std::string("1suffix"), std::string("-1"),
                                   std::string("4294967296"), std::string("184467440737095516160"), std::to_string(field.maximum + 1)})
        {
            auto config = files.logConfig();
            config.put(key, invalid);
            require(!LogBuilder::createWebLog(nullptr, config), "Web log accepted an invalid rotation schedule");
        }
        for (const auto &valid : {std::string("*"), std::to_string(field.minimum), std::to_string(field.maximum)})
        {
            auto config = files.logConfig();
            config.put(key, valid);
            require(bool(LogBuilder::createWebLog(nullptr, config)), "Web log rejected a valid rotation schedule");
        }
        if (field.minimum != 0)
        {
            auto config = files.logConfig();
            config.put(key, 0);
            require(!LogBuilder::createWebLog(nullptr, config), "Web log accepted zero for a one-based calendar field");
        }
    }
}

/** @brief Invalid log formats must report initialization failure without propagating an exception. */
static void checkLogFormat()
{
    Files files;
    auto config = files.logConfig();
    config.put("Logs.LogFormat", "invalid");
    require(!LogBuilder::createWebLog(nullptr, config), "Web log accepted an invalid format");
    config.put("Logs.LogFormat", " combined ");
    require(bool(LogBuilder::createWebLog(nullptr, config)), "Web log changed valid format normalization");
}

/** @brief A failed log open must return nullptr, and CreateDir must allow retrying. */
static void checkLogStart()
{
    Files files;
    auto config = files.logConfig();
    config.put("Logs.Dir", (files.root / "missing").string());
    require(!LogBuilder::createWebLog(nullptr, config), "Web log returned an unopened instance");
    config.put("Logs.CreateDir", true);
    require(bool(LogBuilder::createWebLog(nullptr, config)), "Web log cannot create its requested directory");
}

/** @brief HMAC files and inline keys must interpret LF and CRLF line endings consistently. */
static void checkJWTNewlines()
{
    Files files;
    AppLog log(0);
    for (const auto &algorithm : {"HS256", "HS384", "HS512"})
    {
        for (const auto &ending : {"", "\n", "\r\n"})
        {
            const auto path = files.root / "hmac.key";
            std::ofstream file(path, std::ios::binary);
            file << "test-secret" << ending;
            file.close();
            require(bool(file), "Cannot write HMAC fixture");
            std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
            boost::property_tree::ptree config;
            config.put("JWT.Algorithm", algorithm);
            config.put("JWT.HMACSecretFile", path.string());
            config.put("JWT.CreateIfNotPresent", false);
            const auto signer = JWTBuilder::createJWTSigner(&log, config, "JWT");
            const auto validator = JWTBuilder::createJWTValidator(&log, algorithm, "test-secret");
            const auto inlineValidator = JWTBuilder::createJWTValidator(&log, algorithm, std::string("test-secret") + ending);
            require(signer && validator && inlineValidator, "Cannot build HMAC fixtures");
            const auto token = signer->sign(boost::json::object{{"sub", "test"}});
            require(validator->verify(token) && inlineValidator->verify(token), "HMAC line endings changed the configured secret");
        }
    }
}

/** @brief Generated HMAC and RSA keys must survive reopening and sign/validate round trips. */
static void checkJWTCreation()
{
    Files files;
    AppLog log(0);
    auto config = files.rsaConfig();
    for (const auto &algorithm : {"HS256", "HS384", "HS512", "RS256", "RS384", "RS512"})
    {
        config.put("JWT.Algorithm", algorithm);
        config.put("JWT.HMACSecretFile", (files.root / "hmac.key").string());
        const auto signer = JWTBuilder::createJWTSigner(&log, config, "JWT");
        const auto validator = JWTBuilder::createJWTValidator(&log, config, "JWT");
        require(signer && validator, "JWT builder failed to create or reopen key files");
        require(validator->verify(signer->sign(boost::json::object{{"sub", "test"}})), "Generated JWT keys failed their round trip");
    }
}

/** @brief Failed public-key output must remove the newly created private key so creation can retry. */
static void checkJWTRetry()
{
    Files files;
    AppLog log(0);
    auto config = files.rsaConfig();
    config.put("JWT.PublicKeyFile", (files.root / "missing" / "jwt.pub").string());
    require(!JWTBuilder::createJWTSigner(&log, config, "JWT"), "JWT builder ignored failed public-key output");
    require(!std::filesystem::exists(files.root / "jwt.key"), "Failed RSA generation left a partial key pair");
    require(std::filesystem::create_directory(files.root / "missing"), "Cannot create public-key directory");
    const auto signer = JWTBuilder::createJWTSigner(&log, config, "JWT");
    const auto validator = JWTBuilder::createJWTValidator(&log, config, "JWT");
    require(signer && validator, "RSA generation cannot recover after an output failure");
    require(validator->verify(signer->sign(boost::json::object{{"sub", "retry"}})), "Retried RSA generation produced mismatched keys");
}

/** @brief Identical RSA output filenames must fail before writing either key. */
static void checkJWTSamePath()
{
    Files files;
    AppLog log(0);
    auto config = files.rsaConfig();
    for (const auto &path : {files.root / "jwt.key", files.root / "." / "jwt.key"})
    {
        config.put("JWT.PublicKeyFile", path.string());
        require(!JWTBuilder::createJWTSigner(&log, config, "JWT"), "JWT builder accepted identical RSA output paths");
        require(!std::filesystem::exists(files.root / "jwt.key"), "RSA generation overwrote its private key with a public key");
    }
}

/** @brief Read fixture contents to detect unintended changes during a failed creation attempt. */
static std::string readFile(const std::filesystem::path &path)
{
    std::ifstream input(path, std::ios::binary);
    require(input.is_open(), "Cannot read key fixture");
    return std::string(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
}

/** @brief Existing HMAC and partial RSA fixtures must retain their original contents. */
static void checkJWTExisting()
{
    Files files;
    AppLog log(0);
    const auto path = files.root / "hmac.key";
    std::ofstream output(path);
    output << "existing-secret";
    output.close();
    require(bool(output), "Cannot write existing-secret fixture");
    boost::property_tree::ptree config;
    config.put("JWT.HMACSecretFile", path.string());
    std::filesystem::permissions(path, std::filesystem::perms::owner_write);
    // Privileged test runners may still be able to read a write-only fixture.
    if (!std::ifstream(path).is_open())
    {
        require(!JWTBuilder::createJWTSigner(&log, config, "JWT"), "JWT builder accepted an unreadable existing secret");
    }
    std::filesystem::permissions(path, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write);
    require(readFile(path) == "existing-secret", "JWT builder replaced an unreadable existing secret");

    config = files.rsaConfig();
    // Exercise initial RSA generation through the validator factory as well.
    require(bool(JWTBuilder::createJWTValidator(&log, config, "JWT")), "JWT validator cannot generate a new RSA pair");
    const auto privateKey = readFile(files.root / "jwt.key");
    require(std::filesystem::remove(files.root / "jwt.pub"), "Cannot remove public-key fixture");
    require(!JWTBuilder::createJWTValidator(&log, config, "JWT"), "JWT builder replaced an existing incomplete RSA pair");
    require(readFile(files.root / "jwt.key") == privateKey, "JWT builder changed the existing private key");
}

} // namespace ConfigBuilderTests

/** @brief Run one independently registered builder regression. */
int main(int argc, char **argv)
{
    using namespace ConfigBuilderTests;
    try
    {
        require(argc == 2, "Expected a test case name");
        const std::map<std::string, void (*)()> cases{{"rest_defaults", checkRESTDefaults}, {"rest_resources", checkRESTResources},
            {"rest_cleanup", checkRESTCleanup}, {"log_schedule", checkLogSchedule}, {"log_format", checkLogFormat},
            {"log_start", checkLogStart}, {"jwt_newlines", checkJWTNewlines}, {"jwt_creation", checkJWTCreation},
            {"jwt_retry", checkJWTRetry}, {"jwt_same_path", checkJWTSamePath}, {"jwt_existing", checkJWTExisting}};
        const auto test = cases.find(argv[1]);
        require(test != cases.end(), "Unknown test case");
        test->second();
        std::cout << argv[1] << " passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
