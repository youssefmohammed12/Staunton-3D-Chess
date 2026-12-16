// Staunton online - reference crypto backend. Written from the
// public specifications (FIPS 180-4 SHA-256, RFC 2104 HMAC,
// RFC 5869 HKDF) so the protocol's cryptography can be verified
// against published test vectors on any machine, including the
// Linux harness. The Windows build ships the CNG backend under
// the same header; both must produce identical outputs.
#include "online_crypto.h"
#include <cstring>

namespace {

const uint32_t K256[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u
};

inline uint32_t RotR(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

void Compress(Sha256Ctx& c, const uint8_t* p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t(p[4 * i]) << 24) | (uint32_t(p[4 * i + 1]) << 16) |
               (uint32_t(p[4 * i + 2]) << 8) | uint32_t(p[4 * i + 3]);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = RotR(w[i - 15], 7) ^ RotR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = RotR(w[i - 2], 17) ^ RotR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = c.h[0], b = c.h[1], cc = c.h[2], d = c.h[3];
    uint32_t e = c.h[4], f = c.h[5], g = c.h[6], h = c.h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = RotR(e, 6) ^ RotR(e, 11) ^ RotR(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = RotR(a, 2) ^ RotR(a, 13) ^ RotR(a, 22);
        uint32_t mj = (a & b) ^ (a & cc) ^ (b & cc);
        uint32_t t2 = S0 + mj;
        h = g; g = f; f = e; e = d + t1; d = cc; cc = b; b = a; a = t1 + t2;
    }
    c.h[0] += a; c.h[1] += b; c.h[2] += cc; c.h[3] += d;
    c.h[4] += e; c.h[5] += f; c.h[6] += g; c.h[7] += h;
}

} // namespace

bool Sha256Init(Sha256Ctx& c) {
    static const uint32_t H0[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                                   0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
    memcpy(c.h, H0, sizeof H0);
    c.totalLen = 0;
    c.blockLen = 0;
    c.failed = 0;
    return true;
}

bool Sha256Update(Sha256Ctx& c, const uint8_t* data, size_t len) {
    c.totalLen += len;
    while (len > 0) {
        size_t take = 64 - c.blockLen;
        if (take > len) take = len;
        memcpy(c.block + c.blockLen, data, take);
        c.blockLen += take;
        data += take;
        len -= take;
        if (c.blockLen == 64) {
            Compress(c, c.block);
            c.blockLen = 0;
        }
    }
    return true;
}

bool Sha256Final(Sha256Ctx& c, uint8_t out[32]) {
    uint64_t bits = c.totalLen * 8;
    uint8_t pad = 0x80;
    Sha256Update(c, &pad, 1);
    uint8_t zero = 0;
    while (c.blockLen != 56) Sha256Update(c, &zero, 1);
    // The length append must not go through Sha256Update (it would
    // count toward totalLen, which we have already captured).
    uint8_t lenBuf[8];
    for (int i = 0; i < 8; i++) lenBuf[i] = uint8_t(bits >> (56 - 8 * i));
    memcpy(c.block + c.blockLen, lenBuf, 8);
    c.blockLen = 64;
    Compress(c, c.block);
    for (int i = 0; i < 8; i++) {
        out[4 * i] = uint8_t(c.h[i] >> 24);
        out[4 * i + 1] = uint8_t(c.h[i] >> 16);
        out[4 * i + 2] = uint8_t(c.h[i] >> 8);
        out[4 * i + 3] = uint8_t(c.h[i]);
    }
    CryptoBurn(&c, sizeof c);
    return true;
}

void Sha256Abort(Sha256Ctx& c) { CryptoBurn(&c, sizeof c); }

bool Sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    Sha256Ctx c;
    return Sha256Init(c) && Sha256Update(c, data, len) && Sha256Final(c, out);
}

bool HmacSha256(const uint8_t* key, size_t keyLen,
                const uint8_t* data, size_t dataLen, uint8_t out[32]) {
    uint8_t keyBlock[64];
    memset(keyBlock, 0, sizeof keyBlock);
    if (keyLen > 64) {
        if (!Sha256(key, keyLen, keyBlock)) { CryptoBurn(keyBlock, sizeof keyBlock); return false; }
    } else if (keyLen > 0) {
        memcpy(keyBlock, key, keyLen);
    }
    uint8_t pad[64];
    Sha256Ctx c;
    bool okAll = true;
    for (int i = 0; i < 64; i++) pad[i] = uint8_t(keyBlock[i] ^ 0x36);
    okAll = Sha256Init(c) && okAll;
    okAll = Sha256Update(c, pad, 64) && okAll;
    okAll = Sha256Update(c, data, dataLen) && okAll;
    uint8_t inner[32];
    okAll = Sha256Final(c, inner) && okAll;
    for (int i = 0; i < 64; i++) pad[i] = uint8_t(keyBlock[i] ^ 0x5c);
    okAll = Sha256Init(c) && okAll;
    okAll = Sha256Update(c, pad, 64) && okAll;
    okAll = Sha256Update(c, inner, 32) && okAll;
    okAll = Sha256Final(c, out) && okAll;
    if (!okAll) memset(out, 0, 32);
    CryptoBurn(keyBlock, sizeof keyBlock);
    CryptoBurn(pad, sizeof pad);
    CryptoBurn(inner, sizeof inner);
    return okAll;
}

bool HkdfSha256(const uint8_t* salt, size_t saltLen,
                const uint8_t* ikm, size_t ikmLen,
                const uint8_t* info, size_t infoLen,
                uint8_t* okm, size_t okmLen) {
    if (okmLen > 255 * 32) { memset(okm, 0, okmLen); return false; }
    uint8_t zeroSalt[32];
    if (!salt) {
        memset(zeroSalt, 0, sizeof zeroSalt);
        salt = zeroSalt;
        saltLen = sizeof zeroSalt;
    }
    uint8_t prk[32];
    if (!HmacSha256(salt, saltLen, ikm, ikmLen, prk)) {
        memset(okm, 0, okmLen);
        return false;
    }
    uint8_t t[32];
    size_t tLen = 0;
    size_t done = 0;
    uint8_t counter = 1;
    while (done < okmLen) {
        // T(i) = HMAC(PRK, T(i-1) || info || i). The concatenation is
        // fed through the streaming context via a small HMAC built on
        // Sha256Ctx so no large temporary is needed.
        uint8_t keyBlock[64];
        memset(keyBlock, 0, sizeof keyBlock);
        memcpy(keyBlock, prk, 32);
        uint8_t pad[64];
        Sha256Ctx c;
        for (int i = 0; i < 64; i++) pad[i] = uint8_t(keyBlock[i] ^ 0x36);
        bool ok = Sha256Init(c);
        ok = Sha256Update(c, pad, 64) && ok;
        if (tLen) ok = Sha256Update(c, t, tLen) && ok;
        if (infoLen) ok = Sha256Update(c, info, infoLen) && ok;
        ok = Sha256Update(c, &counter, 1) && ok;
        uint8_t inner[32];
        ok = Sha256Final(c, inner) && ok;
        for (int i = 0; i < 64; i++) pad[i] = uint8_t(keyBlock[i] ^ 0x5c);
        ok = Sha256Init(c) && ok;
        ok = Sha256Update(c, pad, 64) && ok;
        ok = Sha256Update(c, inner, 32) && ok;
        ok = Sha256Final(c, t) && ok;
        CryptoBurn(inner, sizeof inner);
        if (!ok) {
            CryptoBurn(keyBlock, sizeof keyBlock);
            CryptoBurn(prk, sizeof prk);
            CryptoBurn(t, sizeof t);
            memset(okm, 0, okmLen);
            return false;
        }
        tLen = 32;
        size_t take = okmLen - done;
        if (take > 32) take = 32;
        memcpy(okm + done, t, take);
        done += take;
        counter++;
        CryptoBurn(keyBlock, sizeof keyBlock);
    }
    CryptoBurn(prk, sizeof prk);
    CryptoBurn(t, sizeof t);
    return true;
}

bool CryptoEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; i++) diff |= uint8_t(a[i] ^ b[i]);
    return diff == 0;
}

void CryptoBurn(void* p, size_t len) {
    volatile uint8_t* v = static_cast<volatile uint8_t*>(p);
    for (size_t i = 0; i < len; i++) v[i] = 0;
}
