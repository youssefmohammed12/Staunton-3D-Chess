// Staunton online - engine glue (Phase A). The functions the
// online host needs: fingerprint a GameState for the protocol,
// digest the repetition history, and validate + apply a proposed
// move against the real rules. The wire promo byte IS the
// engine's Move.promo (0 = none, else KNIGHT/BISHOP/ROOK/QUEEN =
// 2..5, colour applied by Apply). All id functions return false
// on cryptographic failure (outputs zeroed).
#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include "Staunton.h"

// SHA-256 over the canonical (length-prefixed) sequence of the
// engine's PositionKey history entries. The game's threefold
// adjudication state is exactly this list, so its digest is part
// of the state identity: two peers with the same board but
// different repetition counts have different identities.
bool OnlineHistoryDigest(const std::vector<std::string>& history,
                         uint8_t out[32]);

// The game's state identity for the protocol: the position
// fingerprint (OnlinePositionId) combined with the repetition-
// history digest. This is the identifier START, MOVE_COMMIT and
// SYNC carry, and the one SYNC_ACK must report back.
bool OnlineStateId(const GameState& s, int ply,
                   const std::vector<std::string>& history,
                   uint8_t out[32]);

// If (from,to,promo) is a legal move in s, apply it to s and
// return true (appliedOut, when given, receives the engine's
// Move, with castling/en-passant flags resolved). Otherwise
// return false and leave s untouched.
bool OnlineTryMove(GameState& s, int from, int to, int promo,
                   Move* appliedOut = nullptr);
