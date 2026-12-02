/** @file @brief Regression checks for JSON parsing, streams and JWT state. */
#include <Mantids30/Core/Helpers/encoders.h>
#include <Mantids30/DataFormat/JSON/datatables.h>
#include <Mantids30/DataFormat/JSON/streamable_json.h>
#include <Mantids30/DataFormat/JWT/jwt.h>

#include <iostream>
#include <atomic>
#include <chrono>
#include <memory>
#include <openssl/hmac.h>
#include <openssl/pem.h>
#include <openssl/rsa.h>
#include <stdexcept>
#include <thread>

using Mantids30::DataFormat::JWT;
using Mantids30::Core::Helpers::Encoders;
namespace JSON = Mantids30::DataFormat::JSON;

/** @brief Fail a regression with a diagnostic in every build configuration. */
static void require(bool condition, const char *message)
{
    if (!condition)
    {
        throw std::runtime_error(message);
    }
}

/** @brief Test scalar roots, intentional trailing-data acceptance and binary conversions. */
static void testJSON()
{
    for (const std::string document : {"42", "-2.5", "true", "false", "null", "\"text\"", "{}", "[]", " 42 \n"})
    {
        boost::json::value parsed;
        std::string errors = "previous error";
        require(JSON::parse(document, parsed, &errors), "Complete JSON document rejected");
        require(parsed == boost::json::parse(document) && errors.empty(), "Scalar JSON or diagnostics differ");
    }
    const std::pair<const char *, const char *> trailingDocuments[] = {
        {"{}{}", "{}"}, {"[] trailing", "[]"}, {"true false", "true"}, {"42x", "42"}};
    for (const auto &document : trailingDocuments)
    {
        boost::json::value parsed;
        require(JSON::parse(document.first, parsed) && parsed == boost::json::parse(document.second),
                "Intentional trailing JSON data changed the parsed value");
    }
    for (const std::string document : {"", "{", "[1,]", "1e"})
    {
        boost::json::value parsed = "unchanged";
        std::string errors;
        require(!JSON::parse(document, parsed, &errors), "Incomplete or invalid JSON input accepted");
        require(!errors.empty() && parsed == "unchanged", "Failed parse changed output or lost diagnostics");
    }
    const std::string binary("a\0b", 3);
    const boost::json::value array = boost::json::array{binary};
    require(JSON::toStringSet(array) == std::set<std::string>{binary}, "String set truncated embedded NUL");
    require(JSON::toMap(boost::json::object{{binary, binary}}).at(binary) == binary, "Map truncated embedded NUL");
    const boost::json::value filters = boost::json::object{
        {"columns", boost::json::array{boost::json::object{{"data", "item_id"}}}},
        {"order", boost::json::array{boost::json::object{{"column", 0}, {"dir", "desc"}}}}};
    require(JSON::DataTables::getOrderByStatement(filters) == "`item_id` DESC", "DataTables order changed");
    require(JSON::DataTables::getOrderByStatement(nullptr).empty(), "Invalid DataTables filters produced an order");
    JSON::Reader reader;
    boost::json::value parsed;
    require(!reader.parse("{", parsed) && !reader.getFormattedErrorMessages().empty(), "Reader lost parse failure");
    require(reader.parse("{} trailing", parsed) && reader.getFormattedErrorMessages().empty(), "Reader rejected trailing data or retained previous error");
    require(!JSON::parse(std::string_view{}, parsed), "Empty string view parsed successfully");
}

/** @brief Verify input survives size queries and clear starts a fresh stream. */
static void testStream()
{
    JSON::StreamableJSON stream;
    require(stream.writeString("{\"value\":"), "Partial JSON write failed");
    (void)stream.size();
    require(stream.writeString("1}") && stream.writeEOF(), "Size query destroyed pending JSON input");
    require(JSON::ASINT(*stream.getValue(), "value", 0) == 1, "Stream parsed a different value");
    stream.clear();
    require(stream.isEmpty(), "Cleared JSON stream is not empty");
    require(stream.writeFullStreamWithEOF("42", 2), "Cleared stream could not be reused after EOF");
    require(*stream.getValue() == 42, "Stream rejected a scalar root");
    stream.clear();
    stream.setMaxSize(2);
    require(!stream.writeString("123"), "Stream size limit was ignored");
    stream.clear();
    require(stream.writeFullStreamWithEOF("{}", 2), "Cleared stream retained full/error state");
    stream.clear();
    require(stream.writeString("1"), "Initial size-bound write failed");
    require(!stream.writeImpl("x", std::numeric_limits<size_t>::max()), "Stream size check overflowed");
    stream.clear();
    require(stream.writeString("{"), "Invalid JSON write failed too early");
    require(!stream.writeEOF() && !stream.writeStatus.succeed, "Incomplete JSON accepted at EOF");
    stream.clear();
    require(stream.writeFullStreamWithEOF("{}", 2), "Stream could not be reused after parse failure");
    require(stream.toString() == "{}", "Default stream serialization changed");
    stream.setIsFormatted(false);
    require(stream.toString() == "{}", "Compact stream serialization changed");
}

/** @brief Extract the raw signature used by the public revocation API. */
static std::string signatureOf(const std::string &token)
{
    return Encoders::decodeFromBase64(token.substr(token.rfind('.') + 1), true);
}

/** @brief Supply the successful remote verification path. */
static bool acceptToken(std::string_view)
{
    return true;
}

/** @brief Supply the failed remote verification path. */
static bool rejectToken(std::string_view)
{
    return false;
}

/** @brief Verify cache identity, revocation, callback diagnostics and output reuse. */
static void testJWT()
{
    JWT jwt;
    jwt.setSharedSecret("regression secret");
    jwt.m_cache.setCacheMaxByteCount(16384);
    jwt.m_cache.setEnabled(true);
    const std::string signedToken = jwt.sign(boost::json::object{{"sub", "first"}});
    JWT::Token token;
    JWT::VerifyError errors;
    require(jwt.verify(signedToken, &token, &errors), "Valid JWT rejected");
    require(errors == JWT::VerifyError::NONE && token.isValid(), "Valid JWT status differs");
    std::string changedToken = signedToken;
    const size_t signatureStart = changedToken.rfind('.') + 1;
    changedToken[signatureStart] = changedToken[signatureStart] == 'A' ? 'B' : 'A';
    require(!jwt.verify(changedToken, &token, &errors), "Cache reused a different token's result");
    require(!token.isValid() && errors != JWT::VerifyError::NONE, "Failed JWT retained valid output");
    require(jwt.verify(signedToken, &token), "Cached JWT rejected");
    require(!jwt.verify("invalid", &token, &errors) && !token.isValid(), "Malformed JWT retained valid output");
    jwt.m_revocation.addToRevocationList(signatureOf(signedToken), std::time(nullptr) + 300);
    require(!jwt.verify(signedToken, &token, &errors), "Cache skipped revocation");
    require(errors == JWT::VerifyError::REVOKED && token.isRevoked(), "Cached revocation diagnostics differ");
    jwt.m_revocation.clear();
    require(jwt.verify(signedToken, &token) && !token.isRevoked(), "Revocation clear retained old status");
    jwt.setSharedSecret("new secret");
    require(!jwt.verify(signedToken), "Secret change retained old cache entries");
    jwt.setSharedSecret("regression secret");

    JWT remote;
    remote.verificationCallback = acceptToken;
    const std::string expired = jwt.sign(boost::json::object{{"exp", std::time(nullptr) - 60}});
    require(!remote.verify(expired, &token, &errors) && errors == JWT::VerifyError::EXPIRED,
            "Callback path omitted expiration diagnostics");
    const std::string future = jwt.sign(boost::json::object{{"nbf", std::time(nullptr) + 300}});
    require(!remote.verify(future, &token, &errors) && errors == JWT::VerifyError::NOT_YET_VALID,
            "Callback path omitted not-before diagnostics");
    for (int repeat = 0; repeat < 2; ++repeat)
    {
        require(!jwt.verify(expired, &token, &errors) && errors == JWT::VerifyError::EXPIRED,
                "Local/cache path omitted expiration diagnostics");
        require(!jwt.verify(future, &token, &errors) && errors == JWT::VerifyError::NOT_YET_VALID,
                "Local/cache path omitted not-before diagnostics");
    }
    remote.m_revocation.addToRevocationList(signatureOf(signedToken), std::time(nullptr) + 300);
    require(!remote.verify(signedToken, &token, &errors) && errors == JWT::VerifyError::REVOKED,
            "Callback path skipped revocation");
    remote.verificationCallback = rejectToken;
    require(!remote.verify(signedToken, &token, &errors) && errors == JWT::VerifyError::CALLBACK_REJECTED,
            "Callback failure diagnostics differ");
    remote.verificationCallback = acceptToken;
    const std::string invalidPayload = jwt.sign(boost::json::array{1});
    require(!remote.verify(invalidPayload, &token, &errors), "Callback accepted a non-object JWT payload");
    require(!jwt.verify(invalidPayload, &token, &errors), "Local verification accepted a non-object JWT payload");
    require(errors != JWT::VerifyError::NONE, "Invalid JWT payload omitted diagnostics");

    require(token.decodePayload("{\"sub\":\"second\"}"), "Object JWT payload rejected");
    token.setSignatureVerified(true);
    require(!token.decodePayload("[]") && !token.isValid(), "Invalid payload retained verification state");
    require(token.decodePayload("{}"), "JWT payload could not be reused");
    token.setClaim("roles", false);
    token.setClaim("scopes", 1);
    token.addRole("reader");
    token.addScope("read");
    require(token.hasRole("reader") && token.hasScope("read"), "Malformed role/scope arrays were not replaced");
    require(!JWT::decodeNoVerify(signedToken, nullptr), "Null decode output accepted");
    token.setSignatureVerified(true);
    require(JWT::decodeNoVerify(signedToken, &token) && !token.isValid(), "Unverified decode retained verification state");
    require(!JWT::decodeNoVerify("invalid", &token) && token.getAllClaims().empty(), "Failed unverified decode retained old claims");
    require(!jwt.verify(signedToken + ".extra", &token, &errors) && errors == JWT::VerifyError::MALFORMED,
            "JWT with extra separator accepted");
    const std::string payloadPart = Encoders::encodeToBase64(std::string("{}"), true);
    require(!jwt.verify(Encoders::encodeToBase64(std::string("{bad"), true) + "." + payloadPart + ".eA", &token, &errors)
            && errors == JWT::VerifyError::HEADER_JSON_INVALID, "Invalid JWT header diagnostics differ");
    require(!jwt.verify(Encoders::encodeToBase64(std::string("{\"alg\":\"unsupported\"}"), true) + "." + payloadPart + ".eA", &token, &errors)
            && errors == JWT::VerifyError::ALG_NOT_SUPPORTED, "Unsupported JWT algorithm diagnostics differ");
    require(JWT::verifyErrorToString(JWT::VerifyError::UNKNOWN | JWT::VerifyError::REVOKED)
            == "revoked, unknown verification error", "Combined JWT errors omitted an error flag");
}

/** @brief Exercise duplicate insertion and byte accounting across cache resets. */
static void testCache()
{
    JWT::Cache cache;
    cache.setCacheMaxByteCount(4);
    cache.setEnabled(true);
    cache.add("aa");
    cache.add("aa");
    cache.add("bb");
    require(cache.checkToken("aa") && cache.checkToken("bb"), "Duplicate cache insert evicted a live entry");
    cache.clear();
    cache.setCacheMaxByteCount(0);
    cache.setCacheMaxByteCount(4);
    cache.add("cc");
    require(cache.checkToken("cc"), "Cache clear retained old byte count");
    cache.setEnabled(false);
    cache.setEnabled(true);
    cache.add("dd");
    require(cache.checkToken("dd"), "Cache disable retained old byte count");
    JWT::Cache copied(cache);
    JWT::Cache assigned;
    assigned = copied;
    require(assigned.checkToken("dd"), "Cache copy lost entries");
    cache.add("ee");
    require(cache.checkToken("dd") && cache.checkToken("ee"), "Cache reset caused premature eviction");
    cache.setCacheMaxByteCount(2);
    require(!cache.checkToken("dd") && cache.checkToken("ee"), "Cache FIFO eviction differs");
    cache.add("oversized");
    require(!cache.checkToken("oversized") && !cache.checkToken("ee"), "Oversized cache entry changed eviction behavior");
}

/** @brief Generate independent in-memory RSA keys for signing and verification. */
static std::pair<std::string, std::string> makeRSAKeys()
{
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> context(EVP_PKEY_CTX_new_id(EVP_PKEY_RSA, nullptr), EVP_PKEY_CTX_free);
    require(context && EVP_PKEY_keygen_init(context.get()) == 1
            && EVP_PKEY_CTX_set_rsa_keygen_bits(context.get(), 2048) == 1, "RSA key generation setup failed");
    EVP_PKEY *rawKey = nullptr;
    require(EVP_PKEY_keygen(context.get(), &rawKey) == 1, "RSA key generation failed");
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(rawKey, EVP_PKEY_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> privateBIO(BIO_new(BIO_s_mem()), BIO_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> publicBIO(BIO_new(BIO_s_mem()), BIO_free);
    require(privateBIO && publicBIO
            && PEM_write_bio_PrivateKey(privateBIO.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) == 1
            && PEM_write_bio_PUBKEY(publicBIO.get(), key.get()) == 1, "RSA PEM export failed");
    char *privateData = nullptr;
    char *publicData = nullptr;
    const long privateSize = BIO_get_mem_data(privateBIO.get(), &privateData);
    const long publicSize = BIO_get_mem_data(publicBIO.get(), &publicData);
    require(privateSize > 0 && publicSize > 0, "RSA PEM export was empty");
    return {std::string(privateData, static_cast<size_t>(privateSize)), std::string(publicData, static_cast<size_t>(publicSize))};
}

/** @brief Cross-check all algorithms against OpenSSL and reject mismatched inputs. */
static void testAlgorithms()
{
    const auto keys = makeRSAKeys();
    const auto wrongKeys = makeRSAKeys();
    const JWT::Algorithm algorithms[] = {JWT::Algorithm::HS256, JWT::Algorithm::HS384, JWT::Algorithm::HS512,
                                        JWT::Algorithm::RS256, JWT::Algorithm::RS384, JWT::Algorithm::RS512};
    for (const auto algorithm : algorithms)
    {
        JWT signer(algorithm);
        JWT verifier(algorithm);
        signer.setSharedSecret("algorithm test secret");
        verifier.setSharedSecret("algorithm test secret");
        signer.setPrivateSecret(keys.first);
        verifier.setPublicSecret(keys.second);
        const std::string signedToken = signer.sign(boost::json::object{{"sub", "algorithm"}});
        require(verifier.verify(signedToken), "JWT algorithm round trip failed");
        const auto signature = signatureOf(signedToken);
        const auto data = signedToken.substr(0, signedToken.rfind('.'));
        const JWT::AlgorithmDetails details(algorithm);
        const EVP_MD *digest = EVP_get_digestbynid(details.nid);
        if (details.isUsingHMAC)
        {
            unsigned char expected[EVP_MAX_MD_SIZE];
            unsigned int expectedSize = 0;
            const std::string secret = "algorithm test secret";
            require(HMAC(digest, secret.data(), static_cast<int>(secret.size()),
                         reinterpret_cast<const unsigned char *>(data.data()), data.size(), expected, &expectedSize),
                    "Reference HMAC failed");
            require(signature == std::string(reinterpret_cast<const char *>(expected), expectedSize), "HMAC differs from OpenSSL reference");
            const std::string otherAlgorithm = algorithm == JWT::Algorithm::HS256 ? "HS512" : "HS256";
            const std::string otherHeader = Encoders::encodeToBase64("{\"alg\":\"" + otherAlgorithm + "\"}", true);
            const std::string mismatchedData = otherHeader + data.substr(data.find('.'));
            require(HMAC(digest, secret.data(), static_cast<int>(secret.size()),
                         reinterpret_cast<const unsigned char *>(mismatchedData.data()), mismatchedData.size(), expected, &expectedSize),
                    "Mismatched-header reference HMAC failed");
            require(!verifier.verify(mismatchedData + '.' + Encoders::encodeToBase64(expected, expectedSize, true)),
                    "JWT ignored the declared algorithm");
            verifier.setSharedSecret("wrong secret");
        }
        else
        {
            std::unique_ptr<BIO, decltype(&BIO_free)> publicBIO(BIO_new_mem_buf(keys.second.data(), static_cast<int>(keys.second.size())), BIO_free);
            std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(PEM_read_bio_PUBKEY(publicBIO.get(), nullptr, nullptr, nullptr), EVP_PKEY_free);
            std::unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
            require(key && context && EVP_DigestVerifyInit(context.get(), nullptr, digest, nullptr, key.get()) == 1
                    && EVP_DigestVerifyUpdate(context.get(), data.data(), data.size()) == 1
                    && EVP_DigestVerifyFinal(context.get(), reinterpret_cast<const unsigned char *>(signature.data()), signature.size()) == 1,
                    "RSA signature differs from OpenSSL reference");
            verifier.setPublicSecret(wrongKeys.second);
        }
        require(!verifier.verify(signedToken), "JWT accepted a different key");
        require(!signer.verify(signedToken.substr(0, signedToken.rfind('.') + 1) + "eA"), "JWT accepted a truncated signature");
    }
    JWT invalid(static_cast<JWT::Algorithm>(255));
    require(signatureOf(invalid.sign(boost::json::object{})).empty(), "Invalid algorithm produced a signature");
    JWT::AlgorithmDetails invalidDetails(static_cast<JWT::Algorithm>(255));
    require(invalidDetails.nid == NID_undef, "Invalid algorithm left the digest identifier uninitialized");
    JWT emptyKey;
    require(signatureOf(emptyKey.sign(boost::json::object{})).empty(), "Empty shared key produced a signature");
    JWT invalidRSA(JWT::Algorithm::RS256);
    invalidRSA.setPrivateSecret("invalid PEM");
    require(signatureOf(invalidRSA.sign(boost::json::object{})).empty(), "Invalid private key produced a signature");

    JWT::RAWSignature signature;
    signature.m_digestSize = 3;
    signature.m_digest = new unsigned char[3]{1, 2, 3};
    JWT::RAWSignature copied(signature);
    JWT::RAWSignature assigned;
    assigned = copied;
    copied.m_digest[0] = 9;
    require(signature.m_digest[0] == 1 && assigned.m_digest[0] == 1, "Raw signature copy shared digest ownership");
}

/** @brief Check revocation deduplication, clear, copies and independent collection. */
static void testRevocation()
{
    JWT::Revocation revocation;
    const auto now = std::time(nullptr);
    revocation.addToRevocationList("first", now - 10);
    revocation.addToRevocationList("first", now + 300);
    revocation.addToRevocationList("second", now + 300);
    revocation.addToRevocationList("second", now - 10);
    revocation.addToRevocationList("expired", now - 10);
    revocation.removeExpiredTokensFromRevocationList();
    require(revocation.isSignatureRevoked("first") && revocation.isSignatureRevoked("second"), "Duplicate revocation expired too early");
    require(!revocation.isSignatureRevoked("expired"), "Expired revocation retained");
    revocation.clear();
    require(!revocation.isSignatureRevoked("first") && !revocation.isSignatureRevoked("second"), "Revocation clear retained entries");
    revocation.setGarbageCollectorInterval(std::chrono::seconds(1));
    revocation.addToRevocationList("copied", now + 300);
    JWT::Revocation copied(revocation);
    JWT::Revocation assigned;
    assigned = revocation;
    require(copied.isSignatureRevoked("copied") && assigned.isSignatureRevoked("copied"), "Revocation copy lost entries");
    // Insert after copying, so only each destination's own collector can remove it.
    copied.addToRevocationList("expired", now - 10);
    assigned.addToRevocationList("expired", now - 10);
    require(copied.garbageCollectorInterval() == std::chrono::seconds(1)
            && assigned.garbageCollectorInterval() == std::chrono::seconds(1), "Revocation copy lost interval");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(4);
    while ((copied.isSignatureRevoked("expired") || assigned.isSignatureRevoked("expired"))
           && std::chrono::steady_clock::now() < deadline)
    {
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    require(!copied.isSignatureRevoked("expired") && !assigned.isSignatureRevoked("expired"), "Copied revocation collector did not run");
}

/** @brief Exercise snapshots while cache, revocation and intervals are changing. */
static void testConcurrentCopies()
{
    JWT::Cache cache;
    cache.setCacheMaxByteCount(64);
    cache.setEnabled(true);
    JWT::Revocation revocation;
    std::atomic_bool done{false};
    std::thread writer([&]()
    {
        for (int iteration = 0; iteration < 2000; ++iteration)
        {
            cache.add(std::to_string(iteration));
            revocation.addToRevocationList("entry", std::time(nullptr) + iteration);
            revocation.setGarbageCollectorInterval(std::chrono::seconds(1 + iteration % 2));
        }
        done = true;
    });
    JWT::Cache assignedCache;
    JWT::Revocation assignedRevocation;
    do
    {
        JWT::Cache copiedCache(cache);
        assignedCache = copiedCache;
        JWT::Revocation copiedRevocation(revocation);
        assignedRevocation = copiedRevocation;
    } while (!done);
    writer.join();
    require(assignedCache.isEnabled(), "Concurrent cache copy lost configuration");
}

/** @brief Run one independent group so every regression has its own CTest result. */
int main(int argc, char **argv)
{
    try
    {
        require(argc == 2, "Expected a regression group");
        const std::string group = argv[1];
        if (group == "json")
        {
            testJSON();
        }
        else if (group == "stream")
        {
            testStream();
        }
        else if (group == "jwt")
        {
            testJWT();
        }
        else if (group == "cache")
        {
            testCache();
        }
        else if (group == "algorithms")
        {
            testAlgorithms();
        }
        else if (group == "revocation")
        {
            testRevocation();
        }
        else if (group == "copies")
        {
            testConcurrentCopies();
        }
        else
        {
            require(false, "Unknown regression group");
        }
        return 0;
    }
    catch (const std::exception &error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
