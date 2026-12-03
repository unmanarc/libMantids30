#include "jwt.h"
#include <Mantids30/Core/Helpers/encoders.h>
#include <Mantids30/DataFormat/JSON/json.h>
#include <openssl/hmac.h>
#include <openssl/ec.h>
#include <openssl/rsa.h>
#include <openssl/pem.h>

#include <iterator>
#include <limits>
#include <memory>
#include <vector>

using namespace Mantids30::DataFormat;

namespace Mantids30::DataFormat::JWTCrypto {

/** @brief Require the key family and, for ECDSA, the exact curve mandated by JWA. */
static bool matchesKey(EVP_PKEY *key, const JWT::AlgorithmDetails &details)
{
    if (details.usingRSA)
    {
        return EVP_PKEY_base_id(key) == EVP_PKEY_RSA;
    }
    if (!details.usingEC || EVP_PKEY_base_id(key) != EVP_PKEY_EC)
    {
        return false;
    }
#if OPENSSL_VERSION_NUMBER >= 0x30000000L
    char groupName[80]{};
    size_t length = 0;
    return EVP_PKEY_get_group_name(key, groupName, sizeof(groupName), &length) == 1
        && OBJ_txt2nid(groupName) == details.curveNid;
#else
    const EC_KEY *ec = EVP_PKEY_get0_EC_KEY(key);
    return ec && EC_GROUP_get_curve_name(EC_KEY_get0_group(ec)) == details.curveNid;
#endif
}

/** @brief Convert OpenSSL's DER signature to the fixed-width unsigned R||S required by JWS. */
static bool toRaw(JWT::RAWSignature &signature, unsigned int coordinateSize)
{
    const unsigned char *cursor = signature.m_digest;
    std::unique_ptr<ECDSA_SIG, decltype(&ECDSA_SIG_free)> parsed(
        d2i_ECDSA_SIG(nullptr, &cursor, signature.m_digestSize), ECDSA_SIG_free);
    if (!parsed || cursor != signature.m_digest + signature.m_digestSize)
    {
        return false;
    }
    const BIGNUM *r = nullptr;
    const BIGNUM *s = nullptr;
    ECDSA_SIG_get0(parsed.get(), &r, &s);
    auto raw = std::make_unique<unsigned char[]>(coordinateSize * 2);
    if (BN_bn2binpad(r, raw.get(), coordinateSize) != static_cast<int>(coordinateSize)
        || BN_bn2binpad(s, raw.get() + coordinateSize, coordinateSize) != static_cast<int>(coordinateSize))
    {
        return false;
    }
    delete[] signature.m_digest;
    signature.m_digest = raw.release();
    signature.m_digestSize = coordinateSize * 2;
    return true;
}

/** @brief Convert a correctly sized JWS R||S signature to DER for OpenSSL verification. */
static std::vector<unsigned char> toDER(const char *signature, unsigned int length, unsigned int coordinateSize)
{
    if (length != coordinateSize * 2)
    {
        return {};
    }
    const auto bytes = reinterpret_cast<const unsigned char *>(signature);
    std::unique_ptr<ECDSA_SIG, decltype(&ECDSA_SIG_free)> parsed(ECDSA_SIG_new(), ECDSA_SIG_free);
    std::unique_ptr<BIGNUM, decltype(&BN_free)> r(BN_bin2bn(bytes, coordinateSize, nullptr), BN_free);
    std::unique_ptr<BIGNUM, decltype(&BN_free)> s(BN_bin2bn(bytes + coordinateSize, coordinateSize, nullptr), BN_free);
    if (!parsed || !r || !s || ECDSA_SIG_set0(parsed.get(), r.get(), s.get()) != 1)
    {
        return {};
    }
    // ECDSA_SIG owns both integers after a successful set0.
    r.release();
    s.release();
    const int derSize = i2d_ECDSA_SIG(parsed.get(), nullptr);
    if (derSize <= 0)
    {
        return {};
    }
    std::vector<unsigned char> der(derSize);
    unsigned char *cursor = der.data();
    if (i2d_ECDSA_SIG(parsed.get(), &cursor) != derSize)
    {
        return {};
    }
    return der;
}

} // namespace Mantids30::DataFormat::JWTCrypto

bool JWT::generateKeyPair(std::string &privateKey, std::string &publicKey, uint16_t keySize) const
{
    const AlgorithmDetails details(m_algorithm);
    if (keySize == 0)
    {
        keySize = details.keySize;
    }
    if ((!details.usingRSA && !details.usingEC) || (details.usingRSA && keySize < 2048)
        || (details.usingEC && keySize != details.keySize) || &privateKey == &publicKey)
    {
        return false;
    }
    std::unique_ptr<EVP_PKEY_CTX, decltype(&EVP_PKEY_CTX_free)> ctx(
        EVP_PKEY_CTX_new_id(details.usingRSA ? EVP_PKEY_RSA : EVP_PKEY_EC, nullptr), EVP_PKEY_CTX_free);
    if (!ctx || EVP_PKEY_keygen_init(ctx.get()) <= 0)
    {
        return false;
    }
    const int configured = details.usingRSA ? EVP_PKEY_CTX_set_rsa_keygen_bits(ctx.get(), keySize)
        : EVP_PKEY_CTX_set_ec_paramgen_curve_nid(ctx.get(), details.curveNid);
    EVP_PKEY *generated = nullptr;
    const int result = configured > 0 ? EVP_PKEY_keygen(ctx.get(), &generated) : 0;
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(generated, EVP_PKEY_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> privateBio(BIO_new(BIO_s_mem()), BIO_free);
    std::unique_ptr<BIO, decltype(&BIO_free)> publicBio(BIO_new(BIO_s_mem()), BIO_free);
    if (result <= 0 || !key || !privateBio || !publicBio
        || PEM_write_bio_PrivateKey(privateBio.get(), key.get(), nullptr, nullptr, 0, nullptr, nullptr) <= 0
        || PEM_write_bio_PUBKEY(publicBio.get(), key.get()) <= 0)
    {
        return false;
    }
    char *privateData = nullptr;
    char *publicData = nullptr;
    const long privateLength = BIO_get_mem_data(privateBio.get(), &privateData);
    const long publicLength = BIO_get_mem_data(publicBio.get(), &publicData);
    if (privateLength <= 0 || publicLength <= 0)
    {
        return false;
    }
    // Publish both PEM strings only after every generation and serialization step succeeds.
    privateKey.assign(privateData, privateLength);
    publicKey.assign(publicData, publicLength);
    return true;
}

std::string JWT::createHeader()
{
    const boost::json::object header{{"typ", "JWT"}, {"alg", AlgorithmDetails(m_algorithm).algorithmStr}};
    return Mantids30::Core::Helpers::Encoders::encodeToBase64(boost::json::serialize(header), true);
}

bool JWT::isAlgorithmSupported(std::string_view algorithm)
{
    constexpr std::string_view algorithms[] = {"HS256", "HS384", "HS512", "RS256", "RS384", "RS512", "ES256", "ES384", "ES512"};
    return std::find(std::begin(algorithms), std::end(algorithms), algorithm) != std::end(algorithms);
}

std::shared_ptr<JWT::RAWSignature> JWT::createSignature(const std::string &data)
{
    std::shared_ptr<JWT::RAWSignature> r;

    AlgorithmDetails algorithmDetails(m_algorithm);

    if (algorithmDetails.isUsingHMAC)
    {
        r = createHMACSignature(algorithmDetails.nid, data);
    }
    else if (algorithmDetails.usingRSA || algorithmDetails.usingEC)
    {
        r = createAsymmetricSignature(algorithmDetails.nid, data);
    }
    else
    {
        r = std::make_shared<JWT::RAWSignature>();
    }

    return r;
}

std::shared_ptr<JWT::RAWSignature> JWT::createHMACSignature(int hashType, const std::string &data)
{
    std::shared_ptr<JWT::RAWSignature> r = std::make_shared<JWT::RAWSignature>();

    r->m_digestSize = EVP_MAX_MD_SIZE + 1;
    r->m_digest = new unsigned char[r->m_digestSize];

    if (m_sharedSecret.empty())
    {
        r->m_result = RAWSignature::Result::EMPTY_KEY;
        return r;
    }
    r->m_result = RAWSignature::Result::ERROR_CREATING_SIGNATURE;
    if (m_sharedSecret.size() <= static_cast<size_t>(std::numeric_limits<int>::max())
        && HMAC(EVP_get_digestbynid(hashType), m_sharedSecret.data(), static_cast<int>(m_sharedSecret.size()),
                reinterpret_cast<const unsigned char *>(data.data()), data.size(), r->m_digest, &(r->m_digestSize)))
    {
        r->m_result = RAWSignature::Result::SUCCESS;
    }
    return r;
}

std::shared_ptr<JWT::RAWSignature> JWT::createAsymmetricSignature(int hashType, const std::string &data)
{
    std::shared_ptr<JWT::RAWSignature> r = std::make_shared<JWT::RAWSignature>();

    r->m_result = RAWSignature::Result::ERROR_CREATING_RSA_OBJECT;
    EVP_PKEY *pkey = nullptr;
    BIO *bio = nullptr;

    // Read the private key from a string
    if (m_privateSecret.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
    {
        return r;
    }
    bio = BIO_new_mem_buf(m_privateSecret.data(), m_privateSecret.size());
    if (bio)
    {
        pkey = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
        BIO_free(bio);
        if (pkey)
        {
            EVP_MD_CTX *mdctx = EVP_MD_CTX_new();

            if (mdctx)
            {
                if (JWTCrypto::matchesKey(pkey, AlgorithmDetails(m_algorithm))
                    && EVP_DigestSignInit(mdctx, nullptr, EVP_get_digestbynid(hashType), nullptr, pkey) == 1
                    && EVP_DigestSignUpdate(mdctx, data.c_str(), data.length()) == 1)
                {
                    size_t signature_len = 0;

                    if (EVP_DigestSignFinal(mdctx, nullptr, &signature_len) == 1 && signature_len > 0
                        && signature_len <= std::numeric_limits<unsigned int>::max())
                    {
                        r->m_digest = new unsigned char[signature_len];
                        if (EVP_DigestSignFinal(mdctx, r->m_digest, &signature_len) == 1)
                        {
                            // The second call supplies the actual signature length.
                            r->m_digestSize = static_cast<unsigned int>(signature_len);
                            r->m_result = RAWSignature::Result::SUCCESS;
                        }
                        else
                        {
                            r->m_result = RAWSignature::Result::ERROR_CREATING_SIGNATURE;
                        }
                    }
                    else
                    {
                        r->m_result = RAWSignature::Result::ERROR_CREATING_SIGNATURE;
                    }
                }
                else
                {
                    r->m_result = RAWSignature::Result::ERROR_CREATING_SIGNATURE;
                }

                EVP_MD_CTX_free(mdctx);
            }
            else
            {
                r->m_result = RAWSignature::Result::ERROR_CREATING_SIGNATURE;
            }

            EVP_PKEY_free(pkey);
        }
        else
        {
            // Error reading the private key
            r->m_result = RAWSignature::Result::ERROR_READING_KEY;
        }
    }

    const AlgorithmDetails details(m_algorithm);
    if (r->m_result == RAWSignature::Result::SUCCESS && details.usingEC
        && !JWTCrypto::toRaw(*r, (details.keySize + 7) / 8))
    {
        r->m_result = RAWSignature::Result::ERROR_CREATING_SIGNATURE;
    }
    return r;
}

int JWT::validateAsymmetricSignature(int hashType, const std::string &data, const char *signature, unsigned int signatureLength)
{
    // EVP verifies DER ECDSA signatures; JWT carries fixed-width R||S instead.
    const AlgorithmDetails details(m_algorithm);
    std::vector<unsigned char> der;
    if (details.usingEC)
    {
        der = JWTCrypto::toDER(signature, signatureLength, (details.keySize + 7) / 8);
        if (der.empty())
        {
            return -1;
        }
        signature = reinterpret_cast<const char *>(der.data());
        signatureLength = static_cast<unsigned int>(der.size());
    }
    int error = -1;
    EVP_PKEY *pkey = nullptr;
    BIO *bio = nullptr;

    // Read the public key from a string
    if (m_publicSecret.size() > static_cast<size_t>(std::numeric_limits<int>::max()))
    {
        return error;
    }
    bio = BIO_new_mem_buf(m_publicSecret.data(), m_publicSecret.size());
    if (bio)
    {
        pkey = PEM_read_bio_PUBKEY(bio, nullptr, nullptr, nullptr);
        BIO_free(bio);
        if (pkey)
        {
            // Verify every operation before accepting the final result.
            EVP_MD_CTX *mdctx = EVP_MD_CTX_new();
            if (mdctx)
            {
                if (JWTCrypto::matchesKey(pkey, AlgorithmDetails(m_algorithm))
                    && EVP_DigestVerifyInit(mdctx, nullptr, EVP_get_digestbynid(hashType), nullptr, pkey) == 1
                    && EVP_DigestVerifyUpdate(mdctx, data.c_str(), data.length()) == 1)
                {
                    error = EVP_DigestVerifyFinal(mdctx, reinterpret_cast<const unsigned char *>(signature), signatureLength) == 1 ? 0 : -1;
                }

                // Release the verification context on either result.
                EVP_MD_CTX_free(mdctx);
            }

            EVP_PKEY_free(pkey);
        }
        else
        {
            // Error reading the public key
            error = -3;
        }
    }
    return error;
}

int JWT::getHashTypeNumber()
{
    return AlgorithmDetails(m_algorithm).nid;
}

std::time_t JWT::defaultMaxTimeBeforeInSeconds() const
{
    return m_defaultMaxTimeBeforeInSeconds;
}

std::time_t JWT::defaultExpirationTimeInSeconds() const
{
    return m_defaultExpirationTimeInSeconds;
}

void JWT::setDefaultMaxTimeBeforeInSeconds(std::time_t newMaxTimeBeforeInSeconds)
{
    m_defaultMaxTimeBeforeInSeconds = newMaxTimeBeforeInSeconds;
}

void JWT::setDefaultMaxExpirationTimeInSeconds(std::time_t newMaxExpirationTimeInSeconds)
{
    m_defaultExpirationTimeInSeconds = newMaxExpirationTimeInSeconds;
}

void JWT::setPrivateSecret(const std::string &newPrivateSecret)
{
    m_privateSecret = newPrivateSecret;
}

bool JWT::isHMACAlgorithm(std::string_view algorithm)
{
    if (algorithm == "HS256")
    {
        return true;
    }
    if (algorithm == "HS384")
    {
        return true;
    }
    if (algorithm == "HS512")
    {
        return true;
    }
    return false;
}

bool JWT::isRSAAlgorithm(std::string_view algorithm)
{
    if (algorithm == "RS256")
    {
        return true;
    }
    if (algorithm == "RS384")
    {
        return true;
    }
    if (algorithm == "RS512")
    {
        return true;
    }
    return false;
}

void JWT::setPublicSecret(const std::string &newPublicSecret)
{
    m_publicSecret = newPublicSecret;
    m_cache.clear();
}

void JWT::setSharedSecret(const std::string &newSharedSecret)
{
    m_sharedSecret = newSharedSecret;
    m_cache.clear();
}

std::string JWT::sign(const boost::json::value &payload)
{
    std::string payload_str = boost::json::serialize(payload);
    std::string header_str = createHeader();
    std::string signature;

    std::shared_ptr<JWT::RAWSignature> eSignature = createSignature(header_str + '.' + Mantids30::Core::Helpers::Encoders::encodeToBase64(payload_str, true));

    if (eSignature->m_result == RAWSignature::Result::SUCCESS)
    {
        signature = Mantids30::Core::Helpers::Encoders::encodeToBase64(eSignature->m_digest, eSignature->m_digestSize, true);
    }

    return header_str + '.' + Mantids30::Core::Helpers::Encoders::encodeToBase64(payload_str, true) + '.' + signature;
}

std::string JWT::signFromToken(Token &token, bool updateDefaultTimeValues)
{
    if (updateDefaultTimeValues)
    {
        token.setExpirationTime(time(nullptr) + m_defaultExpirationTimeInSeconds);
        token.setIssuedAt(time(nullptr));
        token.setNotBefore(time(nullptr) - m_defaultMaxTimeBeforeInSeconds);
    }

    return sign(*(token.getClaimsPTR()));
}

std::string JWT::verifyErrorToString(VerifyError errors)
{
    const auto v = static_cast<uint16_t>(errors);

    // Single flag (or NONE) -> its name.
    if ((v & (v - 1)) == 0)
    {
        switch (errors)
        {
            case VerifyError::NONE:                return "none";
            case VerifyError::MALFORMED:           return "malformed token";
            case VerifyError::BASE64_INVALID:      return "invalid base64";
            case VerifyError::HEADER_JSON_INVALID: return "header is not valid JSON";
            case VerifyError::ALG_NOT_SUPPORTED:   return "unsupported algorithm";
            case VerifyError::SIGNATURE_MISMATCH:  return "signature mismatch";
            case VerifyError::REVOKED:             return "token revoked";
            case VerifyError::EXPIRED:             return "token expired";
            case VerifyError::NOT_YET_VALID:       return "token not yet valid";
            case VerifyError::CALLBACK_REJECTED:   return "remote verification rejected token";
            case VerifyError::UNKNOWN:             return "unknown verification error";
        }
        return "unknown verification error";
    }

    // Multiple flags -> comma-joined.
    std::string combined;
    const struct
    {
        uint16_t mask;
        const char *name;
    } table[] = {
        { 1u << 0, "malformed" }, { 1u << 1, "invalid base64" }, { 1u << 2, "bad header json" },
        { 1u << 3, "unsupported algorithm" }, { 1u << 4, "signature mismatch" },
        { 1u << 5, "revoked" }, { 1u << 6, "expired" }, { 1u << 7, "not yet valid" },
        { 1u << 8, "callback rejected" }, { 1u << 15, "unknown verification error" }
    };
    for (const auto &entry : table)
    {
        if (v & entry.mask)
        {
            if (!combined.empty())
            {
                combined += ", ";
            }
            combined += entry.name;
        }
    }
    if (combined.empty())
    {
        return "unknown verification error";
    }
    return combined;
}

bool JWT::verify(std::string_view fullSignedToken, Token *tokenPayloadOutput, VerifyError *errors)
{
    if (errors)
    {
        *errors = VerifyError::NONE;
    }
    const auto report = [&](VerifyError e) -> bool
    {
        if (errors)
        {
            *errors |= e;
        }
        return false;
    };

    JWT::Token dummyToken;
    if (!tokenPayloadOutput)
    {
        tokenPayloadOutput = &dummyToken;
    }
    // Reusing an output token must not preserve a previous verification result.
    *tokenPayloadOutput = Token{};

    // Find the positions of the '.' characters that separate the header, payload, and signature
    size_t pos_header = fullSignedToken.find('.');
    size_t pos_payload = fullSignedToken.rfind('.');

    // If any of the '.' characters are not found or are in the wrong order, return false
    if (pos_header == std::string::npos || pos_payload == std::string::npos || pos_header >= pos_payload
        || fullSignedToken.find('.', pos_header + 1) != pos_payload)
    {
        return report(VerifyError::MALFORMED);
    }

    // Extract the base64-encoded header, payload, and signature substrings from the token
    std::string header_b64(fullSignedToken.substr(0, pos_header));
    std::string payload_b64(fullSignedToken.substr(pos_header + 1, pos_payload - pos_header - 1));
    std::string signature_b64(fullSignedToken.substr(pos_payload + 1));

    // Decode the base64-encoded header, payload, and signature strings
    std::string header_str = Mantids30::Core::Helpers::Encoders::decodeFromBase64(header_b64, true);
    std::string payload_str = Mantids30::Core::Helpers::Encoders::decodeFromBase64(payload_b64, true);
    std::string signature_str = Mantids30::Core::Helpers::Encoders::decodeFromBase64(signature_b64, true);

    // If any part decoded to an empty string, the token is not usable.
    if (header_str.empty() || payload_str.empty() || signature_str.empty())
    {
        return report(VerifyError::BASE64_INVALID);
    }

    bool isSignatureVerified = false;
    const std::string cacheKey(fullSignedToken);

    // Remote, cached and local results share payload and claim checks below.
    if (verificationCallback)
    {
        isSignatureVerified = verificationCallback(fullSignedToken);
        if (!isSignatureVerified)
        {
            // Failed to validate remotely, don't continue locally.
            return report(VerifyError::CALLBACK_REJECTED);
        }
    }
    else
    {
        // Parse the JSON header using the Boost.JSON library
        boost::json::value header_json;
        Mantids30::DataFormat::JSON::Reader charReader;
        if (!charReader.parse(header_str, header_json))
        {
            // If the header cannot be parsed, return false
            return report(VerifyError::HEADER_JSON_INVALID);
        }

        // Check that the header algorithm is supported
        std::string_view incomingAlgorithm = Mantids30::DataFormat::JSON::ASSTRING(header_json, "alg", "");
        if (!isAlgorithmSupported(incomingAlgorithm))
        {
            return report(VerifyError::ALG_NOT_SUPPORTED);
        }
        if (incomingAlgorithm != AlgorithmDetails(m_algorithm).algorithmStr)
        {
            return report(VerifyError::SIGNATURE_MISMATCH);
        }

        isSignatureVerified = m_cache.checkToken(cacheKey);
        if (!isSignatureVerified && isHMACAlgorithm(incomingAlgorithm))
        {
            // Create the signature using the header and payload, and compare with the decoded signature
            std::shared_ptr<RAWSignature> computed_signature = createSignature(header_b64 + '.' + payload_b64);
            if (computed_signature->m_result != RAWSignature::Result::SUCCESS)
            {
                return report(VerifyError::SIGNATURE_MISMATCH);
            }

            isSignatureVerified = false;

            if (computed_signature->m_digestSize > 0 && computed_signature->m_digestSize == signature_str.size())
            {
                isSignatureVerified = memcmp(computed_signature->m_digest, signature_str.data(), computed_signature->m_digestSize) == 0;
            }
        }
        else if (!isSignatureVerified && (isRSAAlgorithm(incomingAlgorithm) || AlgorithmDetails(m_algorithm).usingEC)
                 && signature_str.size() <= std::numeric_limits<unsigned int>::max())
        {
            // Create the signature using the header and payload, and compare with the decoded signature
            isSignatureVerified = validateAsymmetricSignature(getHashTypeNumber(), header_b64 + '.' + payload_b64, signature_str.data(), signature_str.size()) == 0;
        }
    }

    if (isSignatureVerified)
    {
        if (!tokenPayloadOutput->decodePayload(payload_str))
        {
            return report(VerifyError::UNKNOWN);
        }
        if (!verificationCallback)
        {
            m_cache.add(cacheKey);
        }
    }
    tokenPayloadOutput->setSignatureVerified(isSignatureVerified);
    tokenPayloadOutput->setRevoked(m_revocation.isSignatureRevoked(signature_str));

    if (!isSignatureVerified)
    {
        if (errors)
        {
            *errors |= VerifyError::SIGNATURE_MISMATCH;
        }
    }

    // Report the claim-level failures (exp / nbf / revoked) so every cause is visible.
    if (errors)
    {
        if (tokenPayloadOutput->isRevoked())
        {
            *errors |= VerifyError::REVOKED;
        }
        const std::time_t now = std::time(nullptr);
        if (tokenPayloadOutput->hasClaim("exp") && now >= tokenPayloadOutput->getExpirationTime())
        {
            *errors |= VerifyError::EXPIRED;
        }
        if (tokenPayloadOutput->hasClaim("nbf") && now < tokenPayloadOutput->getNotBefore())
        {
            *errors |= VerifyError::NOT_YET_VALID;
        }
    }
    return tokenPayloadOutput->isValid();
}

bool JWT::decodeNoVerify(std::string_view fullSignedToken, Token *tokenPayloadOutput)
{
    if (!tokenPayloadOutput)
    {
        return false;
    }
    *tokenPayloadOutput = Token{};
    // Find the positions of the '.' characters that separate the header, payload, and signature
    size_t pos_header = fullSignedToken.find('.');
    size_t pos_payload = fullSignedToken.rfind('.');

    // If any of the '.' characters are not found or are in the wrong order, return false
    if (pos_header == std::string::npos || pos_payload == std::string::npos || pos_header >= pos_payload
        || fullSignedToken.find('.', pos_header + 1) != pos_payload)
    {
        return false;
    }

    // Extract the base64-encoded header, payload, and signature substrings from the token
//    std::string header_b64(fullSignedToken.substr(0, pos_header));
    std::string payload_b64(fullSignedToken.substr(pos_header + 1, pos_payload - pos_header - 1));
    //std::string signature_b64 = fullSignedToken.substr(pos_payload + 1);

    // Decode the base64-encoded header, payload, and signature strings
    //std::string header_str = Mantids30::Core::Helpers::Encoders::decodeFromBase64(header_b64, true);
    std::string payload_str = Mantids30::Core::Helpers::Encoders::decodeFromBase64(payload_b64, true);
    //std::string signature_str = Mantids30::Core::Helpers::Encoders::decodeFromBase64(signature_b64, true);

    return tokenPayloadOutput->decodePayload(payload_str);
}

JWT::Token JWT::verifyAndDecodeTokenPayload(std::string_view fullSignedToken)
{
    JWT::Token r, empty;
    if (verify(fullSignedToken, &r))
    {
        return r;
    }
    else
    {
        return empty;
    }
}
