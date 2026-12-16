// Staunton online - cryptographic primitives for the session protocol
// (Online_PhaseA_Spec.md section 1). One interface, two backends:
// online_crypto.cpp is the reference implementation (FIPS 180-4,
// RFC 2104, RFC 5869) used by the test harness everywhere;
// online_crypto_cng.cpp is the Windows CNG backend the game ships.
// Both must pass the same published test vectors.
//
// Failure contract (Phase A source review): EVERY operation
// reports success explicitly. A false return means the output is
// zeroed/undefined and the caller must treat the operation as
// failed - never compare or use the output. Callers in the
// protocol propagate failure to a closed session.
#pragma once
#include <cstddef>
#include <cstdint>

// Streaming SHA-256 context (FIPS 180-4). Single-owner: a live
// context may hold a backend handle, so copying is forbidden.
struct Sha256Ctx {
    uint32_t h[8];
    uint64_t totalLen;
    uint8_t block[64];
    size_t blockLen;
    uint32_t failed;  // sticky backend failure flag (CNG backend)

    Sha256Ctx() : h{}, totalLen(0), block{}, blockLen(0), failed(0) {}
    Sha256Ctx(const Sha256Ctx&) = delete;
    Sha256Ctx& operator=(const Sha256Ctx&) = delete;
};

bool Sha256Init(Sha256Ctx& c);
bool Sha256Update(Sha256Ctx& c, const uint8_t* data, size_t len);
bool Sha256Final(Sha256Ctx& c, uint8_t out[32]);
// Abandon a context without producing a digest, releasing any
// backend resource it holds. Every path that stops using a
// context early (e.g. after a failed update) must call this or
// Sha256Final - a failed context still owns its handle until one
// of the two runs.
void Sha256Abort(Sha256Ctx& c);
bool Sha256(const uint8_t* data, size_t len, uint8_t out[32]);

// HMAC-SHA-256 (RFC 2104), one-shot.
bool HmacSha256(const uint8_t* key, size_t keyLen,
                const uint8_t* data, size_t dataLen, uint8_t out[32]);

// HKDF-SHA-256 (RFC 5869 Extract-then-Expand). salt may be nullptr
// (HashLen zeros). okmLen must be <= 255*32.
bool HkdfSha256(const uint8_t* salt, size_t saltLen,
                const uint8_t* ikm, size_t ikmLen,
                const uint8_t* info, size_t infoLen,
                uint8_t* okm, size_t okmLen);

// Constant-time equality for MAC/proof comparison. Returns true iff
// the two buffers are identical.
bool CryptoEqual(const uint8_t* a, const uint8_t* b, size_t len);

// Overwrite a buffer so secret material does not linger
// (SecureZeroMemory on Windows; a volatile burn elsewhere).
void CryptoBurn(void* p, size_t len);
