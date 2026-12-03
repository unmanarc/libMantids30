#include <Mantids30/DataFormat/JSON/json.h>
#include "config_builder.h"
#include "Mantids30/DataFormat/JSON/json_detail.h"

#include <Mantids30/DataFormat/JWT/jwt.h>

#include <Mantids30/Core/Helpers/file.h>
#include <Mantids30/Core/Helpers/propertytree.h>
#include <Mantids30/Core/Helpers/random.h>
#include <Mantids30/Runtime/Logs/loglevels.h>

#include <openssl/evp.h>
#include <openssl/pem.h>

#include <fcntl.h>
#include <sys/stat.h>

#include <fstream>
#include <cstdio>
#include <memory>
#include <optional>
#include <charconv>
#include <limits>

using namespace Mantids30;
using Mantids30::Core::Helpers::PropertyTree;
using namespace Mantids30::ConfigBuilder::DataFormat_JWT;

std::shared_ptr<Mantids30::DataFormat::JWT> Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createJWTSigner(Mantids30::Runtime::Logs::AppLog *log, const boost::property_tree::ptree &ptr, const std::string &configClassName, const std::map<std::string, std::string> &vars)
{
    const auto algorithmName = PropertyTree::get<std::string>(ptr, configClassName + ".Algorithm", "HS256", vars);
    const bool createIfNotPresent = PropertyTree::get<bool>(ptr, configClassName + ".CreateIfNotPresent", true, vars);
    if (!validateAlgorithm(log, algorithmName))
    {
        return nullptr;
    }
    DataFormat::JWT::AlgorithmDetails algorithmDetails(algorithmName.c_str());
    if (algorithmDetails.isUsingHMAC)
    {
        const auto secret = loadHMACSecret(log, PropertyTree::get<std::string>(ptr, configClassName + ".HMACSecretFile", "jwt/jwt_secret.key", vars), createIfNotPresent);
        return createHMACJWT(log, algorithmDetails, secret, "signing");
    }
    const auto keySize = getGenerationKeySize(log, ptr, configClassName, algorithmDetails, vars);
    if (!keySize)
    {
        return nullptr;
    }
    const auto privateKey = loadPrivateKey(log,
        PropertyTree::get<std::string>(ptr, configClassName + ".PrivateKeyFile", "jwt.key", vars),
        PropertyTree::get<std::string>(ptr, configClassName + ".PublicKeyFile", "jwt.pub", vars),
        createIfNotPresent, algorithmDetails.algorithm, *keySize);
    if (privateKey.empty())
    {
        return nullptr;
    }
    auto signer = std::make_shared<DataFormat::JWT>(algorithmDetails.algorithm);
    signer->setPrivateSecret(privateKey);
    return signer;
}

std::shared_ptr<Mantids30::DataFormat::JWT> Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createJWTValidator(Mantids30::Runtime::Logs::AppLog *log, const boost::property_tree::ptree &ptr, const std::string &configClassName,
                                                                                           const std::map<std::string, std::string> &vars)
{
    const auto algorithmName = PropertyTree::get<std::string>(ptr, configClassName + ".Algorithm", "HS256", vars);
    const bool createIfNotPresent = PropertyTree::get<bool>(ptr, configClassName + ".CreateIfNotPresent", true, vars);
    if (!validateAlgorithm(log, algorithmName))
    {
        return nullptr;
    }
    DataFormat::JWT::AlgorithmDetails algorithmDetails(algorithmName.c_str());
    if (algorithmDetails.isUsingHMAC)
    {
        const auto secret = loadHMACSecret(log, PropertyTree::get<std::string>(ptr, configClassName + ".HMACSecretFile", "jwt/jwt_secret.key", vars), createIfNotPresent);
        return createHMACJWT(log, algorithmDetails, secret, "validation");
    }
    const auto keySize = getGenerationKeySize(log, ptr, configClassName, algorithmDetails, vars);
    if (!keySize)
    {
        return nullptr;
    }
    const auto publicKey = loadPublicKey(log,
        PropertyTree::get<std::string>(ptr, configClassName + ".PublicKeyFile", "jwt.pub", vars),
        PropertyTree::get<std::string>(ptr, configClassName + ".PrivateKeyFile", "jwt.key", vars),
        createIfNotPresent, algorithmDetails.algorithm, *keySize);
    if (publicKey.empty())
    {
        return nullptr;
    }
    auto validator = std::make_shared<DataFormat::JWT>(algorithmDetails.algorithm);
    validator->setPublicSecret(publicKey);
    return validator;
}

std::shared_ptr<Mantids30::DataFormat::JWT> Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createJWTValidator(Mantids30::Runtime::Logs::AppLog *log, const std::string &algorithm, const std::string &key)
{
    // Validate algorithm
    if (!validateAlgorithm(log, algorithm))
    {
        return nullptr;
    }

    Mantids30::DataFormat::JWT::AlgorithmDetails algorithmDetails(algorithm.c_str());

    if (algorithmDetails.isUsingHMAC)
    {
        // HMAC-based validation
        std::string hmacSecret = key;
        removeTrailingNewline(hmacSecret);
        return createHMACJWT(log, algorithmDetails, hmacSecret, "validation");
    }
    else
    {
        // RSA or ECDSA public-key validation
        if (key.empty())
        {
            log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::CRITICAL, "No JWT Public Validation Key Configured.");
            return nullptr;
        }

        std::shared_ptr<Mantids30::DataFormat::JWT> jwtValidator = std::make_shared<Mantids30::DataFormat::JWT>(algorithmDetails.algorithm);
        jwtValidator->setPublicSecret(key);
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::INFO, "JWT Public Validation Key Loaded.");
        return jwtValidator;
    }
}

// ==================== HELPER FUNCTIONS ====================

std::optional<uint16_t> Mantids30::ConfigBuilder::DataFormat_JWT::Builder::getGenerationKeySize(
    Mantids30::Runtime::Logs::AppLog *log, const boost::property_tree::ptree &ptr, const std::string &configClassName,
    const DataFormat::JWT::AlgorithmDetails &algorithmDetails, const std::map<std::string, std::string> &vars)
{
    const auto sizeOption = algorithmDetails.usingRSA ? ".CreateRSASize" : ".CreateECSize";
    const auto text = PropertyTree::get<std::string>(ptr, configClassName + sizeOption, std::to_string(algorithmDetails.keySize), vars);
    unsigned int size = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), size);
    // Invalid explicit options must fail rather than silently select a default.
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()
        || size > std::numeric_limits<uint16_t>::max()
        || (algorithmDetails.usingRSA ? size < 2048 : size != algorithmDetails.keySize))
    {
        log->log0(__func__, Runtime::Logs::LogLevel::ERROR, "Invalid JWT key size '%s' for %s.", text.c_str(), algorithmDetails.algorithmStr);
        return std::nullopt;
    }
    return static_cast<uint16_t>(size);
}

bool Mantids30::ConfigBuilder::DataFormat_JWT::Builder::validateAlgorithm(Mantids30::Runtime::Logs::AppLog *log, const std::string &algorithmName)
{
    if (!Mantids30::DataFormat::JWT::isAlgorithmSupported(algorithmName))
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "JWT algorithm '%s' not supported.", algorithmName.c_str());
        return false;
    }
    return true;
}

void Mantids30::ConfigBuilder::DataFormat_JWT::Builder::removeTrailingNewline(std::string &str)
{
    if (!str.empty() && str.back() == '\n')
    {
        str.pop_back();
    }
    // getline removes LF while leaving the CR of a CRLF line ending in place.
    if (!str.empty() && str.back() == '\r')
    {
        str.pop_back();
    }
}

bool Mantids30::ConfigBuilder::DataFormat_JWT::Builder::validateFilePermissions(Mantids30::Runtime::Logs::AppLog *log, const std::string &filePath, const std::string &fileType)
{
    bool insecureFile;

    if (!Mantids30::Core::Helpers::File::isSensitiveConfigPermissionInsecure(filePath, &insecureFile))
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to check permissions on %s file.", fileType.c_str());
        return false;
    }

    if (insecureFile)
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::SECURITY_ALERT,
                  "Insecure %s file permissions detected. For security reasons, "
                  "it is crucial to change this key immediately and reboot the service.",
                  fileType.c_str());
        return false;
    }

    return true;
}

std::ifstream Mantids30::ConfigBuilder::DataFormat_JWT::Builder::openFileWithCreation(const std::string &filePath, bool createIfNotPresent, const std::function<bool()>& createFunc)
{
    std::ifstream file(filePath.c_str());

    if (!file.is_open() && createIfNotPresent && createFunc())
    {
        file.open(filePath.c_str());
    }

    return file;
}

// ==================== HMAC FUNCTIONS ====================

std::string Mantids30::ConfigBuilder::DataFormat_JWT::Builder::loadHMACSecret(Mantids30::Runtime::Logs::AppLog *log, const std::string &hmacFilePath, bool createIfNotPresent)
{
    // Open file with optional creation
    std::ifstream hmacFile = openFileWithCreation(hmacFilePath, createIfNotPresent, [&]() { return createHMACSecret(log, hmacFilePath); });

    if (!hmacFile.is_open())
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to open HMAC secret file.");
        return "";
    }

    // Validate file permissions
    if (!validateFilePermissions(log, hmacFilePath, "HMAC secret"))
    {
        return "";
    }

    // Read secret
    std::string hmacSecret;
    std::getline(hmacFile, hmacSecret);
    removeTrailingNewline(hmacSecret);

    if (hmacSecret.empty())
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::DEBUG, "Empty JWT HMAC Key.");
        return "";
    }

    return hmacSecret;
}

std::shared_ptr<Mantids30::DataFormat::JWT> Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createHMACJWT(Mantids30::Runtime::Logs::AppLog *log, const Mantids30::DataFormat::JWT::AlgorithmDetails &algorithmDetails, const std::string &hmacSecret, const std::string &purpose)
{
    if (hmacSecret.empty())
    {
        return nullptr;
    }

    std::shared_ptr<Mantids30::DataFormat::JWT> jwt = std::make_shared<Mantids30::DataFormat::JWT>(algorithmDetails.algorithm);
    jwt->setSharedSecret(hmacSecret);

    Mantids30::DataFormat::JWT::AlgorithmDetails adt = Mantids30::DataFormat::JWT::AlgorithmDetails(algorithmDetails.algorithm);
    log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::INFO, "JWT HMAC %s key successfully loaded with algorithm: '%s'.", purpose.c_str(), adt.algorithmStr);

    return jwt;
}

bool Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createHMACSecret(Mantids30::Runtime::Logs::AppLog *log, const std::string &filePath)
{
    bool r = false;
    // Creation must not replace a file that already exists but could not be opened.
    int fd = open(filePath.c_str(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR); // 0600 permissions
    if (fd != -1)
    {
        FILE *pkeyFile = fdopen(fd, "w");
        if (pkeyFile)
        {
            const auto rndstr = Mantids30::Core::Helpers::Random::createRandomString(32);
            r = rndstr && fwrite(rndstr->data(), rndstr->size(), 1, pkeyFile) == 1;
            // Include errors reported when buffered output is closed.
            if (fclose(pkeyFile) != 0)
            {
                r = false;
            }

            if (r)
            {
                log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::WARNING, "Created JWT HMAC Secret File: %s", filePath.c_str());
            }
            else
            {
                log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to create JWT HMAC Secret File (3): %s", filePath.c_str());
            }
        }
        else
        {
            log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to create JWT HMAC Secret File (2): %s", filePath.c_str());
            close(fd);
        }
        if (!r)
        {
            std::remove(filePath.c_str());
        }
    }
    else
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to create JWT HMAC Secret File (1): %s", filePath.c_str());
    }

    return r;
}

// ==================== ASYMMETRIC KEY FUNCTIONS ====================

std::string Mantids30::ConfigBuilder::DataFormat_JWT::Builder::loadPrivateKey(Mantids30::Runtime::Logs::AppLog *log, const std::string &privateKeyFilePath, const std::string &publicKeyFilePath, bool createIfNotPresent, DataFormat::JWT::Algorithm algorithm, uint16_t keySize)
{
    if (privateKeyFilePath.empty())
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::INFO, "No JWT asymmetric signing key Configured.");
        return "";
    }

    // Try to open file with optional creation
    FILE *privateKeyFP = fopen(privateKeyFilePath.c_str(), "r");
    if (privateKeyFP == nullptr && createIfNotPresent && createAsymmetricSecret(log, privateKeyFilePath, publicKeyFilePath, algorithm, keySize))
    {
        privateKeyFP = fopen(privateKeyFilePath.c_str(), "r");
    }

    if (privateKeyFP == nullptr)
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to read the JWT Private Key from file '%s'.", privateKeyFilePath.c_str());
        return "";
    }

    // Validate file permissions
    if (!validateFilePermissions(log, privateKeyFilePath, "JWT asymmetric signing key secret"))
    {
        fclose(privateKeyFP);
        return "";
    }

    // Load and convert key
    std::string fileContent;
    EVP_PKEY *evpPrivateKey = PEM_read_PrivateKey(privateKeyFP, nullptr, nullptr, nullptr);

    if (evpPrivateKey)
    {
        BIO *privateKeyBio = BIO_new(BIO_s_mem());
        PEM_write_bio_PrivateKey(privateKeyBio, evpPrivateKey, nullptr, nullptr, 0, nullptr, nullptr);

        char *privateKeyStr;
        long privateKeyLen = BIO_get_mem_data(privateKeyBio, &privateKeyStr);
        fileContent.assign(privateKeyStr, privateKeyLen);

        BIO_free(privateKeyBio);
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::INFO, "JWT asymmetric signing key Loaded.");
    }
    else
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to load the JWT Private Key from file '%s'.", privateKeyFilePath.c_str());
    }

    EVP_PKEY_free(evpPrivateKey);
    fclose(privateKeyFP);

    return fileContent;
}

std::string Mantids30::ConfigBuilder::DataFormat_JWT::Builder::loadPublicKey(Mantids30::Runtime::Logs::AppLog *log, const std::string &publicKeyFilePath, const std::string &privateKeyFilePath, bool createIfNotPresent, DataFormat::JWT::Algorithm algorithm, uint16_t keySize)
{
    if (publicKeyFilePath.empty())
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::CRITICAL, "No JWT asymmetric validation key Configured.");
        return "";
    }

    // Try to open file with optional creation
    FILE *publicKeyFP = fopen(publicKeyFilePath.c_str(), "r");
    if (publicKeyFP == nullptr && createIfNotPresent && createAsymmetricSecret(log, privateKeyFilePath, publicKeyFilePath, algorithm, keySize))
    {
        publicKeyFP = fopen(publicKeyFilePath.c_str(), "r");
    }

    if (publicKeyFP == nullptr)
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::CRITICAL, "Failed to read the JWT Public Key from file '%s'.", publicKeyFilePath.c_str());
        return "";
    }

    // Load and convert key
    std::string fileContent;
    EVP_PKEY *evpPublicKey = PEM_read_PUBKEY(publicKeyFP, nullptr, nullptr, nullptr);

    if (evpPublicKey)
    {
        BIO *publicKeyBio = BIO_new(BIO_s_mem());
        PEM_write_bio_PUBKEY(publicKeyBio, evpPublicKey);

        char *publicKeyStr;
        long publicKeyLen = BIO_get_mem_data(publicKeyBio, &publicKeyStr);
        fileContent.assign(publicKeyStr, publicKeyLen);

        BIO_free(publicKeyBio);
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::INFO, "JWT asymmetric validation key Loaded.");
    }
    else
    {
        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::CRITICAL, "Failed to load the JWT Public Key from file '%s'.", publicKeyFilePath.c_str());
    }

    EVP_PKEY_free(evpPublicKey);
    fclose(publicKeyFP);

    return fileContent;
}

bool Mantids30::ConfigBuilder::DataFormat_JWT::Builder::createAsymmetricSecret(Mantids30::Runtime::Logs::AppLog *log, const std::string &keyPath, const std::string &crtPath, DataFormat::JWT::Algorithm algorithm, uint16_t keySize)
{
    // The two generated files must have distinct, nonempty destinations.
    if (keyPath.empty() || crtPath.empty() || keyPath == crtPath)
    {
        return false;
    }

    std::string privateKey;
    std::string publicKey;
    bool success = false;
    bool privateKeyCreated = false;
    bool publicKeyCreated = false;

    if (access(keyPath.c_str(), F_OK) && access(crtPath.c_str(), F_OK))
    {
        const DataFormat::JWT generator(algorithm);
        if (generator.generateKeyPair(privateKey, publicKey, keySize))
        {
            // Save private key
            int fd = open(keyPath.c_str(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR); // 0600 permissions
            if (fd != -1)
            {
                privateKeyCreated = true;
                FILE *pkeyFile = fdopen(fd, "w");
                if (pkeyFile)
                {
                    if (fwrite(privateKey.data(), 1, privateKey.size(), pkeyFile) == privateKey.size() && fflush(pkeyFile) == 0)
                    {
                        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::WARNING, "Created JWT asymmetric private key: %s", keyPath.c_str());

                        // Save public key
                        // Exclusive creation also rejects alternate spellings of the private-key path.
                        int publicFD = open(crtPath.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0666);
                        FILE *pubkeyFile = nullptr;
                        if (publicFD != -1)
                        {
                            publicKeyCreated = true;
                            pubkeyFile = fdopen(publicFD, "wb");
                            if (!pubkeyFile)
                            {
                                close(publicFD);
                            }
                        }
                        if (pubkeyFile)
                        {
                            success = fwrite(publicKey.data(), 1, publicKey.size(), pubkeyFile) == publicKey.size();
                            if (fclose(pubkeyFile) != 0)
                            {
                                success = false;
                            }
                            if (success)
                            {
                                log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::WARNING, "Created JWT asymmetric public key: %s", crtPath.c_str());
                            }
                            else
                            {
                                log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to write asymmetric public key (2): %s", crtPath.c_str());
                            }
                        }
                        else
                        {
                            log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to write asymmetric public key (1): %s", crtPath.c_str());
                        }
                    }
                    else
                    {
                        log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to write asymmetric private key (2): %s", keyPath.c_str());
                    }
                    if (fclose(pkeyFile) != 0)
                    {
                        success = false;
                    }
                }
                else
                {
                    log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to write asymmetric private key (1): %s", keyPath.c_str());
                    close(fd);
                }
            }
            else
            {
                log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to generate asymmetric keys (2)");
            }
        }
        else
        {
            log->log0(__func__, Mantids30::Runtime::Logs::LogLevel::ERROR, "Failed to generate asymmetric keys (1)");
        }
    }

    // Remove only files created by this attempt so a later start can retry the pair.
    if (!success)
    {
        if (privateKeyCreated)
        {
            std::remove(keyPath.c_str());
        }
        if (publicKeyCreated)
        {
            std::remove(crtPath.c_str());
        }
    }

    return success;
}
