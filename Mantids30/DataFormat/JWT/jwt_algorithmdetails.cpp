#include "jwt.h"
#include <openssl/obj_mac.h>
#include <cstring>

using namespace Mantids30::DataFormat;

JWT::AlgorithmDetails::AlgorithmDetails(Algorithm algorithm)
{
    isUsingHMAC = false;
    this->algorithm = algorithm;
    usingRSA = false;
    algorithmStr[0] = 0;
    nid = NID_undef;

    switch (algorithm)
    {
    case Algorithm::HS256:
        nid = NID_sha256;
        isUsingHMAC = true;
        strcpy(algorithmStr, "HS256");
        break;
    case Algorithm::HS384:
        nid = NID_sha384;
        isUsingHMAC = true;
        strcpy(algorithmStr, "HS384");
        break;
    case Algorithm::HS512:
        nid = NID_sha512;
        isUsingHMAC = true;
        strcpy(algorithmStr, "HS512");
        break;
    case Algorithm::RS256:
        nid = NID_sha256;
        usingRSA = true;
        keySize = 4096;
        strcpy(algorithmStr, "RS256");
        break;
    case Algorithm::RS384:
        nid = NID_sha384;
        usingRSA = true;
        keySize = 4096;
        strcpy(algorithmStr, "RS384");
        break;
    case Algorithm::RS512:
        nid = NID_sha512;
        usingRSA = true;
        keySize = 4096;
        strcpy(algorithmStr, "RS512");
        break;
    case Algorithm::ES256:
        nid = NID_sha256;
        usingEC = true;
        curveNid = NID_X9_62_prime256v1;
        keySize = 256;
        strcpy(algorithmStr, "ES256");
        break;
    case Algorithm::ES384:
        nid = NID_sha384;
        usingEC = true;
        curveNid = NID_secp384r1;
        keySize = 384;
        strcpy(algorithmStr, "ES384");
        break;
    case Algorithm::ES512:
        nid = NID_sha512;
        usingEC = true;
        curveNid = NID_secp521r1;
        keySize = 521;
        strcpy(algorithmStr, "ES512");
        break;
    }
}

JWT::AlgorithmDetails::AlgorithmDetails(const char *algorithm)
{
    // Preserve the default algorithm for unknown names, including a null name.
    if (!algorithm)
    {
        *this = AlgorithmDetails(JWT::Algorithm::RS512);
        return;
    }
    if (!strncmp(algorithm, "HS256", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::HS256);
    }
    else if (!strncmp(algorithm, "HS384", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::HS384);
    }
    else if (!strncmp(algorithm, "HS512", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::HS512);
    }
    else if (!strncmp(algorithm, "RS256", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::RS256);
    }
    else if (!strncmp(algorithm, "RS384", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::RS384);
    }
    else if (!strncmp(algorithm, "ES256", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::ES256);
    }
    else if (!strncmp(algorithm, "ES384", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::ES384);
    }
    else if (!strncmp(algorithm, "ES512", 16))
    {
        *this = AlgorithmDetails(JWT::Algorithm::ES512);
    }
    else
    {
        // DEFAULT RS512
        *this = AlgorithmDetails(JWT::Algorithm::RS512);
    }
}
