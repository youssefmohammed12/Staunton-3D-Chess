// Staunton online - Windows CNG backend for online_crypto.h.
// The game ships this on Windows; the reference backend
// (online_crypto.cpp) exists for the cross-platform test harness.
// Both implement the same interface and must produce identical
// outputs on the published vectors. Exactly one backend is linked
// into any binary.
//
// Fail-closed (Phase A source review): every operation reports
// success explicitly. Any CNG failure zeroes the output, marks
// the context failed (sticky), and returns false; the protocol
// treats a false return as a closed connection, never as a pass.
#ifdef _WIN32
#include "online_crypto.h"
#include <windows.h>
#include <bcrypt.h>
#include <cstring>

#pragma comment(lib, "bcrypt.lib")

namespace {

// One-shot hash (plain or HMAC). Zeroes out and returns false on
// any failure, including lengths CNG cannot express.
bool HashObject(const uint8_t* data, size_t len, uint8_t out[32],
                const uint8_t* key, size_t keyLen) {
    if (len > 0xFFFFFFFFull || keyLen > 0xFFFFFFFFull) {
        SecureZeroMemory(out, 32);
        return false;
    }
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    bool ok = false;
    DWORD flags = key ? BCRYPT_ALG_HANDLE_HMAC_FLAG : 0;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, flags)))
        goto done;
    if (!BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0,
                                         const_cast<PUCHAR>(key), ULONG(keyLen), 0)))
        goto done;
    if (!BCRYPT_SUCCESS(BCryptHashData(hash, const_cast<PUCHAR>(data), ULONG(len), 0)))
        goto done;
    if (!BCRYPT_SUCCESS(BCryptFinishHash(hash, out, 32, 0)))
        goto done;
    ok = true;
done:
    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    if (!ok) SecureZeroMemory(out, 32);
    return ok;
}

} // namespace

// The streaming context carries a live CNG hash handle inside the
// shared struct's storage. Audit notes (Phase A review, point 3):
// - Storage: BCRYPT_HASH_HANDLE is a pointer; the struct's h[8]
//   array provides 32 bytes, and the static_assert below pins the
//   fit at compile time.
// - Alignment: the handle is only ever moved with memcpy, never
//   through a typed pointer into the struct, so the array's
//   alignment cannot be violated.
// - Allocation: BCryptCreateHash is called with a NULL object
//   buffer, so CNG allocates the hash object internally; the
//   handle is released by BCryptDestroyHash in Sha256Final.
// - Failure paths: if provider-open or create fails, the stored
//   handle stays null and the context is marked failed; Update
//   and Final then write zeros and return false (fail-closed).
// - Copying: Sha256Ctx deletes its copy operations (see the
//   header), so a live handle can never be duplicated.
struct CngHashRef { BCRYPT_HASH_HANDLE h; };
static_assert(sizeof(BCRYPT_HASH_HANDLE) <= sizeof(((Sha256Ctx*)nullptr)->h),
              "CNG hash handle must fit in the shared context storage");

static void StoreHandle(Sha256Ctx& c, BCRYPT_HASH_HANDLE h) {
    CngHashRef ref{h};
    memcpy(c.h, &ref, sizeof ref);
}
static BCRYPT_HASH_HANDLE LoadHandle(const Sha256Ctx& c) {
    CngHashRef ref;
    memcpy(&ref, c.h, sizeof ref);
    return ref.h;
}

bool Sha256Init(Sha256Ctx& c) {
    SecureZeroMemory(&c, sizeof c);
    c.failed = 1;  // until creation succeeds
    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0)))
        return false;
    NTSTATUS st = BCryptCreateHash(alg, &hash, nullptr, 0, nullptr, 0, 0);
    BCryptCloseAlgorithmProvider(alg, 0);
    if (!BCRYPT_SUCCESS(st) || !hash) {
        if (hash) BCryptDestroyHash(hash);
        return false;
    }
    StoreHandle(c, hash);
    c.failed = 0;
    return true;
}

bool Sha256Update(Sha256Ctx& c, const uint8_t* data, size_t len) {
    if (c.failed) return false;
    if (len > 0xFFFFFFFFull) { c.failed = 1; return false; }
    BCRYPT_HASH_HANDLE h = LoadHandle(c);
    if (!h) { c.failed = 1; return false; }
    if (len && !BCRYPT_SUCCESS(BCryptHashData(h, const_cast<PUCHAR>(data), ULONG(len), 0))) {
        c.failed = 1;
        return false;
    }
    c.totalLen += len;
    return true;
}

bool Sha256Final(Sha256Ctx& c, uint8_t out[32]) {
    BCRYPT_HASH_HANDLE h = LoadHandle(c);
    bool ok = !c.failed && h &&
              BCRYPT_SUCCESS(BCryptFinishHash(h, out, 32, 0));
    if (h) BCryptDestroyHash(h);
    if (!ok) SecureZeroMemory(out, 32);
    SecureZeroMemory(&c, sizeof c);
    return ok;
}

void Sha256Abort(Sha256Ctx& c) {
    BCRYPT_HASH_HANDLE h = LoadHandle(c);
    if (h) BCryptDestroyHash(h);
    SecureZeroMemory(&c, sizeof c);
}

bool Sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    return HashObject(data, len, out, nullptr, 0);
}

bool HmacSha256(const uint8_t* key, size_t keyLen,
                const uint8_t* data, size_t dataLen, uint8_t out[32]) {
    return HashObject(data, dataLen, out, key, keyLen);
}

bool HkdfSha256(const uint8_t* salt, size_t saltLen,
                const uint8_t* ikm, size_t ikmLen,
                const uint8_t* info, size_t infoLen,
                uint8_t* okm, size_t okmLen) {
    // RFC 5869 built on CNG HMAC, mirroring the reference backend.
    // Every failure zeroes the whole output before returning.
    if (okmLen > 255 * 32) { SecureZeroMemory(okm, okmLen); return false; }
    if (infoLen > 0xFFFFFFFFull) { SecureZeroMemory(okm, okmLen); return false; }
    uint8_t zeroSalt[32];
    if (!salt) {
        SecureZeroMemory(zeroSalt, sizeof zeroSalt);
        salt = zeroSalt;
        saltLen = sizeof zeroSalt;
    }
    uint8_t prk[32];
    if (!HashObject(ikm, ikmLen, prk, salt, saltLen)) {
        SecureZeroMemory(okm, okmLen);
        return false;
    }
    uint8_t t[32];
    size_t tLen = 0, done = 0;
    uint8_t counter = 1;
    bool ok = true;
    while (done < okmLen) {
        // T(i) = HMAC(PRK, T(i-1) || info || i) via a streaming
        // HMAC hash so no large temporary is needed.
        BCRYPT_ALG_HANDLE alg = nullptr;
        BCRYPT_HASH_HANDLE hash = nullptr;
        if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG)) ||
            !BCRYPT_SUCCESS(BCryptCreateHash(alg, &hash, nullptr, 0, prk, 32, 0))) {
            if (hash) BCryptDestroyHash(hash);
            if (alg) BCryptCloseAlgorithmProvider(alg, 0);
            ok = false;
            break;
        }
        NTSTATUS st = 0;
        if (tLen) st = BCryptHashData(hash, t, ULONG(tLen), 0);
        if (BCRYPT_SUCCESS(st) && infoLen)
            st = BCryptHashData(hash, const_cast<PUCHAR>(info), ULONG(infoLen), 0);
        if (BCRYPT_SUCCESS(st))
            st = BCryptHashData(hash, &counter, 1, 0);
        if (BCRYPT_SUCCESS(st))
            st = BCryptFinishHash(hash, t, 32, 0);
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(alg, 0);
        if (!BCRYPT_SUCCESS(st)) { ok = false; break; }
        tLen = 32;
        size_t take = okmLen - done;
        if (take > 32) take = 32;
        memcpy(okm + done, t, take);
        done += take;
        counter++;
    }
    SecureZeroMemory(prk, sizeof prk);
    SecureZeroMemory(t, sizeof t);
    if (!ok) SecureZeroMemory(okm, okmLen);
    return ok;
}

bool CryptoEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++) diff |= uint8_t(a[i] ^ b[i]);
    return diff == 0;
}

void CryptoBurn(void* p, size_t len) { SecureZeroMemory(p, len); }

#endif // _WIN32
