# JWT key generation

`Mantids30::DataFormat::JWT` supports HS256/384/512, RS256/384/512 and
ES256/384/512. The default algorithm remains HS256.

For RSA, generated keys default to **4096 bits**. An explicit size must be at
least 2048 bits. The RS suffix selects the SHA digest, independently of key size.

For ECDSA, [RFC 7518 section 3.4](https://www.rfc-editor.org/rfc/rfc7518.html#section-3.4)
fixes the curve for each algorithm:

| Algorithm | Curve | Key size in bits |
| --- | --- | --- |
| ES256 | P-256 | 256 |
| ES384 | P-384 | 384 |
| ES512 | P-521 | 521 |

Select ES512 for the strongest supported EC option. ES512 uses a 521-bit key,
not a 512-bit key. Signatures use the JWS fixed-width R||S representation.
Keys on another curve are rejected during signing and verification.

## Direct API

```cpp
using JWT = Mantids30::DataFormat::JWT;
JWT jwt(JWT::Algorithm::RS512);
std::string privateKey;
std::string publicKey;
if (jwt.generateKeyPair(privateKey, publicKey, 4096))
{
    jwt.setPrivateSecret(privateKey);
    jwt.setPublicSecret(publicKey);
}
```

Omit the size, or pass zero, to select RSA 4096 or the EC size fixed by the
algorithm. `generateKeyPair` returns false for HMAC, invalid sizes, aliased
outputs or OpenSSL errors, leaving output strings unchanged on failure.
It produces an unencrypted private PEM and a SubjectPublicKeyInfo public PEM.

## Configuration builder

```ini
[JWT]
Algorithm=ES512
CreateECSize=521
CreateIfNotPresent=true
PrivateKeyFile=jwt.key
PublicKeyFile=jwt.pub
```

For RSA, use `Algorithm=RS512` and `CreateRSASize=4096`. `CreateRSASize` defaults
to 4096; `CreateECSize` defaults to the selected ES algorithm's required size.
Both options support configuration variable substitution. Explicit invalid,
out-of-range or incompatible sizes cause either factory to return `nullptr`.

Both signer and validator factories can create missing key pairs. Generation
options apply to newly created keys; existing files are never replaced or
resized. Failed file creation removes only files created by that attempt.
The REST configuration builder passes these JWT settings through unchanged.
