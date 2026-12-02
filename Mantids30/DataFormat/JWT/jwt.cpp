#include "jwt.h"
#include <Mantids30/Core/Helpers/encoders.h>
#include <Mantids30/DataFormat/JSON/json.h>
#include <openssl/hmac.h>
#include <openssl/pem.h>

#include <memory>
#include <limits>

using namespace Mantids30::DataFormat;

std::string JWT::createHeader()
{
    boost::json::value header = boost::json::object{};
    header.as_object()["typ"] = "JWT";

    switch (m_algorithm)
    {
    case Algorithm::HS256:
        header.as_object()["alg"] = "HS256";
        break;
    case Algorithm::HS384:
        header.as_object()["alg"] = "HS384";
        break;
    case Algorithm::HS512:
        header.as_object()["alg"] = "HS512";
        break;
    case Algorithm::RS256:
        header.as_object()["alg"] = "RS256";
        break;
    case Algorithm::RS384:
        header.as_object()["alg"] = "RS384";
        break;
    case Algorithm::RS512:
        header.as_object()["alg"] = "RS512";
        break;
    }

    std::string header_str = boost::json::serialize(header);

    return Mantids30::Core::Helpers::Encoders::encodeToBase64(header_str, true);
}

bool JWT::isAlgorithmSupported(std::string_view algorithm)
{
    if (algorithm == "HS256")
    {
        return true;
    }
    if (algorithm == "RS256")
    {
        return true;
    }
    if (algorithm == "HS384")
    {
        return true;
    }
    if (algorithm == "RS384")
    {
        return true;
    }
    if (algorithm == "HS512")
    {
        return true;
    }
    if (algorithm == "RS512")
    {
        return true;
    }

    return false;
}

std::shared_ptr<JWT::RAWSignature> JWT::createSignature(const std::string &data)
{
    std::shared_ptr<JWT::RAWSignature> r;

    AlgorithmDetails algorithmDetails(m_algorithm);

    if (algorithmDetails.isUsingHMAC)
    {
        r = createHMACSignature(algorithmDetails.nid, data);
    }
    else if (algorithmDetails.usingRSA)
    {
        r = createRSASignature(algorithmDetails.nid, data);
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

std::shared_ptr<JWT::RAWSignature> JWT::createRSASignature(int hashType, const std::string &data)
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
                if (EVP_PKEY_base_id(pkey) == EVP_PKEY_RSA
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

    return r;
}

int JWT::validateRSASignature(int hashType, const std::string &data, const char *signature, unsigned int signatureLength)
{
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
                if (EVP_PKEY_base_id(pkey) == EVP_PKEY_RSA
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
    int hashType = 0;
    switch (m_algorithm)
    {
    case Algorithm::HS256:
        hashType = NID_sha256;
        break;
    case Algorithm::HS384:
        hashType = NID_sha384;
        break;
    case Algorithm::HS512:
        hashType = NID_sha512;
        break;
    case Algorithm::RS256:
        hashType = NID_sha256;
        break;
    case Algorithm::RS384:
        hashType = NID_sha384;
        break;
    case Algorithm::RS512:
        hashType = NID_sha512;
        break;
    }
    return hashType;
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
        else if (!isSignatureVerified && isRSAAlgorithm(incomingAlgorithm)
                 && signature_str.size() <= std::numeric_limits<unsigned int>::max())
        {
            // Create the signature using the header and payload, and compare with the decoded signature
            isSignatureVerified = validateRSASignature(getHashTypeNumber(), header_b64 + '.' + payload_b64, signature_str.data(), signature_str.size()) == 0;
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
