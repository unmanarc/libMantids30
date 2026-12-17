/** @file @brief Regression checks for configuration builder defaults and initialization failures. */
#include <Mantids30/ConfigBuilder/DataFormat_JWT/config_builder.h>
#include <Mantids30/ConfigBuilder/Runtime_Logs/config_builder.h>
#include <Mantids30/ConfigBuilder/Server_WebRESTFul/config_builder.h>

#include <Mantids30/Core/Helpers/encoders.h>
#include <openssl/pem.h>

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
    require(!engine->config.getPWAConfig(), "REST builder enabled PWA by default");
}

/** @brief Build PWA settings from general web configuration and reject invalid enabled blocks. */
static void checkRESTPWA()
{
    Files files;
    const auto log = std::make_shared<AppLog>(0);
    auto config = files.restConfig();
    config.put("PWA.Enabled", "%ENABLED%");
    config.put("PWA.Name", "%NAME%");
    config.put("PWA.ShortName", "Test");
    config.put("PWA.Scope", "/app/");
    config.put("PWA.StartURL", "/app/home?source=pwa");
    config.put("PWA.ThemeColor", "#123456");
    config.put("PWA.ManifestPath", "/app/manifest.webmanifest");
    config.put("PWA.ServiceWorkerPath", "/assets/worker.js");
    config.put("PWA.RegistrationScriptPath", "/app/register.js");
    config.put("PWA.Icons.Small.Src", "%ICON_ROOT%/192.png");
    config.put("PWA.Icons.Small.Sizes", "192x192");
    config.put("PWA.Icons.Large.Src", "%ICON_ROOT%/512.png");
    config.put("PWA.Icons.Large.Sizes", "512x512");
    config.put("PWA.Icons.Large.Purpose", "any maskable");
    const std::map<std::string, std::string> vars{{"ENABLED", "true"}, {"NAME", "Configured application"}, {"ICON_ROOT", "/assets"}};
    const std::unique_ptr<Engine> engine(RESTBuilder::createRESTfulEngine(config, log, {}, "test", "", REST_ENGINE_NOCONFIG_JWT | REST_ENGINE_DISABLE_RESOURCES, vars));
    require(bool(engine), "REST builder rejected valid PWA configuration");
    const auto pwa = engine->config.getPWAConfig();
    require(pwa && pwa->name == "Configured application" && pwa->shortName == "Test", "PWA names or variables lost");
    require(pwa->scope == "/app/" && pwa->startURL == "/app/home?source=pwa", "PWA launch settings lost");
    require(pwa->themeColor == "#123456" && pwa->icons[0].src == "/assets/192.png", "PWA theme or icons lost");
    require(pwa->serviceWorkerPath == "/assets/worker.js" && pwa->registrationScriptPath == "/app/register.js", "PWA resource paths lost");
    require(config.get<std::string>("PWA.Name") == "%NAME%", "PWA builder modified its input");
    for (const auto &field : {"PWA.Enabled", "PWA.Scope", "PWA.Display", "PWA.Icons.Small.Src"})
    {
        auto invalid = config;
        invalid.put(field, "invalid");
        const auto references = log.use_count();
        const std::unique_ptr<Engine> rejected(RESTBuilder::createRESTfulEngine(invalid, log, {}, "test", "", REST_ENGINE_NOCONFIG_JWT, vars));
        require(!rejected, "REST builder accepted invalid PWA configuration");
        require(log.use_count() == references, "Invalid PWA configuration leaked engine or logs");
    }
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

/** @brief Inspect generated PEM material using OpenSSL rather than configuration metadata. */
static int keyBits(const std::string &pem, bool isPrivate)
{
    std::unique_ptr<BIO, decltype(&BIO_free)> bio(BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size())), BIO_free);
    require(bool(bio), "Cannot allocate key reader");
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(isPrivate
        ? PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr)
        : PEM_read_bio_PUBKEY(bio.get(), nullptr, nullptr, nullptr), EVP_PKEY_free);
    require(bool(key), "Cannot parse generated PEM key");
    return EVP_PKEY_bits(key.get());
}

/** @brief RSA defaults and substituted sizes must produce keys with the requested bit count. */
static void checkJWTKeySizes()
{
    using JWT = Mantids30::DataFormat::JWT;
    AppLog log(0);
    for (const int bits : {4096, 3072})
    {
        Files files;
        auto config = files.rsaConfig();
        config.get_child("JWT").erase("CreateRSASize");
        if (bits != 4096)
        {
            config.put("JWT.CreateRSASize", "%BITS%");
        }
        const std::map<std::string, std::string> vars{{"BITS", std::to_string(bits)}};
        // Generate the default pair through the validator and the custom pair through the signer.
        const auto first = bits == 4096 ? JWTBuilder::createJWTValidator(&log, config, "JWT", vars)
            : JWTBuilder::createJWTSigner(&log, config, "JWT", vars);
        require(bool(first), "Cannot generate RSA key pair");
        require(keyBits(readFile(files.root / "jwt.key"), true) == bits, "Unexpected RSA private key size");
        require(keyBits(readFile(files.root / "jwt.pub"), false) == bits, "Unexpected RSA public key size");
        const auto signer = JWTBuilder::createJWTSigner(&log, config, "JWT", vars);
        const auto validator = JWTBuilder::createJWTValidator(&log, config, "JWT", vars);
        require(signer && validator && validator->verify(signer->sign(boost::json::object{})), "RSA key size broke signing");
    }

    std::string privateKey;
    std::string publicKey;
    JWT rsa(JWT::Algorithm::RS512);
    require(rsa.generateKeyPair(privateKey, publicKey), "JWT API cannot generate its default RSA keys");
    require(keyBits(privateKey, true) == 4096 && keyBits(publicKey, false) == 4096, "JWT API RSA default is not 4096 bits");
    require(rsa.generateKeyPair(privateKey, publicKey, 2048), "JWT API cannot select an RSA key size");
    require(keyBits(privateKey, true) == 2048 && keyBits(publicKey, false) == 2048, "JWT API ignored RSA key size");
    require(!rsa.generateKeyPair(privateKey, publicKey, 1024), "JWT API generated an undersized RSA key");
    require(keyBits(privateKey, true) == 2048, "Failed key generation changed the output");
    require(!JWT().generateKeyPair(privateKey, publicKey), "HMAC generated an asymmetric key pair");
    require(!rsa.generateKeyPair(privateKey, privateKey), "Key generation accepted aliased outputs");
}

/** @brief Invalid sizes must fail both factories without producing files or silently using defaults. */
static void checkJWTInvalidSizes()
{
    AppLog log(0);
    for (const auto &algorithm : {"RS512", "ES256", "ES384", "ES512"})
    {
        Files files;
        auto config = files.rsaConfig();
        config.put("JWT.Algorithm", algorithm);
        const std::string option = algorithm[0] == 'R' ? "JWT.CreateRSASize" : "JWT.CreateECSize";
        for (const auto &invalid : {"", "invalid", "0", "-1", "1024", "512", "65536", "4294967296", "4096suffix"})
        {
            config.put(option, invalid);
            require(!JWTBuilder::createJWTSigner(&log, config, "JWT"), "JWT signer accepted an invalid key size");
            require(!JWTBuilder::createJWTValidator(&log, config, "JWT"), "JWT validator accepted an invalid key size");
            require(!std::filesystem::exists(files.root / "jwt.key") && !std::filesystem::exists(files.root / "jwt.pub"),
                    "Invalid key size produced files");
        }
    }
}

/** @brief All JWA EC curves must generate, reopen and validate fixed-width signatures. */
static void checkJWTECDSA()
{
    using JWT = Mantids30::DataFormat::JWT;
    using Mantids30::Core::Helpers::Encoders;
    AppLog log(0);
    const struct { const char *name; JWT::Algorithm algorithm; int bits; } cases[] = {
        {"ES256", JWT::Algorithm::ES256, 256}, {"ES384", JWT::Algorithm::ES384, 384}, {"ES512", JWT::Algorithm::ES512, 521}};
    for (const auto &test : cases)
    {
        for (const bool explicitSize : {false, true})
        {
            Files files;
            auto config = files.rsaConfig();
            config.put("JWT.Algorithm", test.name);
            if (explicitSize)
            {
                config.put("JWT.CreateECSize", "%BITS%");
            }
            const std::map<std::string, std::string> vars{{"BITS", std::to_string(test.bits)}};
            // Exercise generation from each factory, followed by reopening from the other.
            const auto first = explicitSize ? JWTBuilder::createJWTValidator(&log, config, "JWT", vars)
                : JWTBuilder::createJWTSigner(&log, config, "JWT", vars);
            require(bool(first), "EC key generation failed");
            const auto signer = JWTBuilder::createJWTSigner(&log, config, "JWT", vars);
            const auto validator = JWTBuilder::createJWTValidator(&log, config, "JWT", vars);
            require(signer && validator, "Cannot reopen EC keys");
            const auto privateKey = readFile(files.root / "jwt.key");
            const auto publicKey = readFile(files.root / "jwt.pub");
            require(keyBits(privateKey, true) == test.bits && keyBits(publicKey, false) == test.bits, "Incorrect EC key size");
            const auto token = signer->sign(boost::json::object{{"sub", "ecdsa"}});
            require(validator->verify(token), "ECDSA round trip failed");
            const auto inlineValidator = JWTBuilder::createJWTValidator(&log, test.name, publicKey);
            require(inlineValidator && inlineValidator->verify(token), "Inline EC public-key validation failed");
            const auto signatureOffset = token.rfind('.') + 1;
            auto signature = Encoders::decodeFromBase64(token.substr(signatureOffset), true);
            require(signature.size() == static_cast<size_t>(2 * ((test.bits + 7) / 8)), "ECDSA signature is not JWS R||S");
            signature[0] ^= 1;
            require(!validator->verify(token.substr(0, signatureOffset) + Encoders::encodeToBase64(signature, true)), "ECDSA accepted a damaged signature");
            signature.pop_back();
            require(!validator->verify(token.substr(0, signatureOffset) + Encoders::encodeToBase64(signature, true)), "ECDSA accepted a truncated signature");
            signature.assign(2 * ((test.bits + 7) / 8), '\0');
            require(!validator->verify(token.substr(0, signatureOffset) + Encoders::encodeToBase64(signature, true)), "ECDSA accepted a zero signature");

            JWT direct(test.algorithm);
            std::string otherPrivate;
            std::string otherPublic;
            require(direct.generateKeyPair(otherPrivate, otherPublic, explicitSize ? test.bits : 0), "JWT API cannot generate EC keys");
            direct.setPrivateSecret(otherPrivate);
            validator->setPublicSecret(otherPublic);
            require(validator->verify(direct.sign(boost::json::object{})), "JWT API EC pair does not match");
            require(!validator->verify(token), "ECDSA accepted another key");
            require(!direct.generateKeyPair(otherPrivate, otherPublic, test.bits == 521 ? 384 : 521), "ECDSA accepted a size incompatible with its algorithm");

            // An ES algorithm must reject a different curve for both signing and validation.
            JWT wrongCurve(test.bits == 256 ? JWT::Algorithm::ES512 : JWT::Algorithm::ES256);
            wrongCurve.setPrivateSecret(privateKey);
            wrongCurve.setPublicSecret(publicKey);
            const auto unsignedToken = wrongCurve.sign(boost::json::object{});
            require(unsignedToken.back() == '.', "ECDSA signed with an incompatible curve");
            const auto wrongHeader = Encoders::encodeToBase64(boost::json::serialize(boost::json::object{{"alg", test.bits == 256 ? "ES512" : "ES256"}}), true);
            require(!wrongCurve.verify(wrongHeader + token.substr(token.find('.'))), "ECDSA accepted a token with an incompatible curve");
        }
    }

    // EC output failures must preserve the same retry behavior as RSA.
    Files files;
    auto config = files.rsaConfig();
    config.put("JWT.Algorithm", "ES512");
    config.put("JWT.PublicKeyFile", (files.root / "missing" / "jwt.pub").string());
    require(!JWTBuilder::createJWTSigner(&log, config, "JWT"), "EC builder ignored a public-key write failure");
    require(!std::filesystem::exists(files.root / "jwt.key"), "EC output failure left a partial pair");
    require(std::filesystem::create_directory(files.root / "missing"), "Cannot create EC public-key directory");
    require(bool(JWTBuilder::createJWTSigner(&log, config, "JWT")), "EC generation cannot retry after failure");
}

/** @brief Check the independent ES512 signature vector from RFC 7515 Appendix A.4. */
static void checkJWTECDSAVector()
{
    using JWT = Mantids30::DataFormat::JWT;
    // SubjectPublicKeyInfo encoding of the RFC's public JWK coordinates.
    const std::string publicKey = R"PEM(-----BEGIN PUBLIC KEY-----
MIGbMBAGByqGSM49AgEGBSuBBAAjA4GGAAQB6SkFDxJPxrxVx9U5M2Xfne9KsMIs
sleY+TTrBOPGuuNwGlenkQ6dgb82MVno68sVXWNJ9L22zPipTFxZx6rBAaQANKZE
DjdnUNI3H9G9wsjztx0vTuXqNDLIFcyjFWD+XZOH7HdLVYOGMOXLv1qMvgqR3QBk
xpmaH25uZ/rd7eTIyPY=
-----END PUBLIC KEY-----
)PEM";
    const std::string token = "eyJhbGciOiJFUzUxMiJ9.UGF5bG9hZA."
        "AdwMgeerwtHoh-l192l60hp9wAHZFVJbLfD_UxMi70cwnZOYaRI1bKPWROc-mZZq"
        "wqT2SI-KGDKB34XO0aw_7XdtAG8GaSwFKdCAPZgoXD2YBJZCPEX3xKpRwcdOO8Kp"
        "EHwJjyqOgzDO7iKvU8vcnwNrmxYbSW9ERBXukOXolLzeO_Jn";
    JWT validator(JWT::Algorithm::ES512);
    validator.setPublicSecret(publicKey);
    JWT::VerifyError error;
    // The RFC signs the non-JSON text "Payload". Its signature must pass before payload decoding fails.
    require(!validator.verify(token, nullptr, &error) && error == JWT::VerifyError::UNKNOWN,
            "RFC ES512 signature did not pass cryptographic verification");
    std::string corrupted = token;
    corrupted[corrupted.rfind('.') + 2] = 'A';
    require(!validator.verify(corrupted, nullptr, &error) && error == JWT::VerifyError::SIGNATURE_MISMATCH,
            "RFC ES512 vector accepted a modified signature");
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
            {"rest_cleanup", checkRESTCleanup}, {"rest_pwa", checkRESTPWA}, {"log_schedule", checkLogSchedule}, {"log_format", checkLogFormat},
            {"log_start", checkLogStart}, {"jwt_newlines", checkJWTNewlines}, {"jwt_creation", checkJWTCreation},
            {"jwt_key_sizes", checkJWTKeySizes}, {"jwt_invalid_sizes", checkJWTInvalidSizes},
            {"jwt_ecdsa", checkJWTECDSA}, {"jwt_ecdsa_vector", checkJWTECDSAVector}, {"jwt_retry", checkJWTRetry}, {"jwt_same_path", checkJWTSamePath}, {"jwt_existing", checkJWTExisting}};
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
