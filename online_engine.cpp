// Staunton online - engine glue implementation. See online_engine.h.
#include "online_engine.h"
#include "online_crypto.h"
#include "online_proto.h"
#include <cstring>

bool OnlineHistoryDigest(const std::vector<std::string>& history,
                         uint8_t out[32]) {
    Sha256Ctx c;
    if (!Sha256Init(c)) { memset(out, 0, 32); return false; }
    for (const std::string& key : history) {
        if (key.size() > 0xFFFF) {  // the length prefix is 2 bytes
            Sha256Abort(c);
            memset(out, 0, 32);
            return false;
        }
        uint8_t lenBuf[2] = {uint8_t(key.size() >> 8), uint8_t(key.size())};
        if (!Sha256Update(c, lenBuf, 2) ||
            !Sha256Update(c, (const uint8_t*)key.data(), key.size())) {
            // A failed update leaves the context owning its
            // backend handle; abandon it properly.
            Sha256Abort(c);
            memset(out, 0, 32);
            return false;
        }
    }
    return Sha256Final(c, out);
}

bool OnlineStateId(const GameState& s, int ply,
                   const std::vector<std::string>& history,
                   uint8_t out[32]) {
    uint8_t base[32], hist[32];
    if (!OnlinePositionId(s.b, s.wt, s.castling, s.ep, s.half, ply, base) ||
        !OnlineHistoryDigest(history, hist)) {
        memset(out, 0, 32);
        return false;
    }
    uint8_t both[64];
    memcpy(both, base, 32);
    memcpy(both + 32, hist, 32);
    if (!Sha256(both, sizeof both, out)) { memset(out, 0, 32); return false; }
    return true;
}

bool OnlineTryMove(GameState& s, int from, int to, int promo, Move* appliedOut) {
    std::vector<Move> legal = LegalMoves(s, s.wt);
    for (const Move& m : legal) {
        if (m.from == from && m.to == to && m.promo == promo) {
            Apply(s, m);
            if (appliedOut) *appliedOut = m;
            return true;
        }
    }
    return false;
}
