// Staunton online - protocol core (Online_PhaseA_Spec.md).
// Platform-neutral: no sockets, no engine, no UI. Bytes in (Feed),
// events out (DrainEvents), bytes to send out (TakeOutbox). The
// transport (online_net) moves the bytes; the game supplies chess
// decisions through the Send*/Commit* calls and the authoritative
// state registration. All cryptography goes through online_crypto.
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

// ------------------------------------------------------------------
// Position identifier (spec section 5): SHA-256 over a fixed-width
// canonical serialization of the complete state. board[] uses the
// engine's piece codes; ep is the en-passant square or -1. Returns
// false on cryptographic failure (out is then zeroed).
bool OnlinePositionId(const int board[64], bool whiteToMove, int castling,
                      int ep, int halfmove, int ply, uint8_t out[32]);

// Player-name validation (spec section 6): 1-24 Unicode scalar
// values, <= 96 UTF-8 bytes, strict UTF-8, no C0/C1 controls, no
// bidi-override code points. Arabic names pass.
bool OnlineValidateName(const std::string& name);

// Randomness is injected so the game can wire BCryptGenRandom and
// tests can be deterministic. It reports failure: a session must
// never proceed on randomness that was not actually generated.
typedef bool (*OnlineFillRandom)(uint8_t* dst, size_t len);

// Message types (spec section 4). HELLO subtypes share type 0x00
// and are told apart by their first body byte (the stage).
enum OnlineMsgType : uint8_t {
    OM_HELLO = 0x00,
    OM_START = 0x01,
    OM_START_ACK = 0x02,
    OM_MOVE_PROPOSE = 0x03,
    OM_MOVE_COMMIT = 0x04,
    OM_MOVE_REJECT = 0x05,
    OM_RESIGN = 0x06,
    OM_DRAW_OFFER = 0x07,
    OM_DRAW_ACCEPT = 0x08,
    OM_DRAW_DECLINE = 0x09,
    OM_SYNC = 0x0A,
    OM_SYNC_ACK = 0x0B,
    OM_PING = 0x0C,
    OM_PONG = 0x0D,
    OM_BYE = 0x0E
};

enum OnlineHelloStage : uint8_t {
    OH_CHALLENGE = 1,
    OH_PROOF = 2,
    OH_FINISH = 3
};

enum OnlineByeReason : uint8_t {
    // Intentional participant exit, sent by EITHER role on
    // teardown (the name predates joiner Leave; Batch 1D
    // honours it as final in both directions - same byte,
    // no wire change).
    OB_HOST_EXIT = 0,
    OB_PEER_EXIT = OB_HOST_EXIT,
    OB_VERSION = 1,
    OB_REJECTED = 2,
    OB_GAME_OVER = 3,
    OB_AUTH = 4,
    OB_PROTOCOL = 5
};

enum OnlineRejectReason : uint8_t {
    OR_STATE_MISMATCH = 0,  // expected ply/position did not match
    OR_ILLEGAL = 1,         // the engine refused the move
    OR_NOT_YOUR_TURN = 2,
    OR_GAME_OVER = 3
};

// Events surfaced to the game. Fields not relevant to a kind are
// zero/empty.
enum class OnlineEventKind {
    Authenticated,   // handshake complete; peerName, peerLastPly valid
    AuthFailed,      // proof rejected / version mismatch; session closed
    Closed,          // BYE received (byeReason) or protocol violation
    StartReceived,   // joiner: hostColourIsWhite, tcIndex, clocks
    StartAcked,      // host: joiner confirmed the initial state
    ProposeReceived, // host: a state-consistent proposal to validate
    MoveCommitted,   // both: an authoritative move landed
    MoveRejected,    // proposer: rejectReason + authoritative ply/id
    Resigned,        // the peer resigned
    DrawOffered,     // the peer offers a draw
    DrawAccepted,    // game over, draw agreed (peer accepted ours or we theirs via Send*)
    DrawDeclined,
    SyncReceived,    // joiner: full state snapshot to apply
    SyncAcked,       // host: joiner confirmed the restored state
    ClockSnapshot,   // joiner: a host PONG carried authoritative clocks
    PongReceived,    // valid PONG answering our outstanding PING (1C heartbeat)
    Violation        // authenticated but state-invalid message; ignored
};

struct OnlineEvent {
    OnlineEventKind kind;
    std::string peerName;
    uint32_t peerLastPly = 0;      // 0xFFFFFFFF = fresh join
    uint8_t byeReason = 0;
    bool hostColourIsWhite = true;
    int tcIndex = 0;
    int from = 0, to = 0, promo = 0;
    uint32_t ply = 0;
    uint8_t positionId[32] = {};
    uint8_t rejectReason = 0;
    uint32_t whiteClockMs = 0, blackClockMs = 0;
    // SYNC payload
    std::vector<uint8_t> syncMoves;  // 3 bytes per move: from,to,promo
    bool syncWhiteToMove = true;
    uint8_t syncDrawOffer = 0;       // 0 none, 1 offered by host, 2 by joiner
    uint8_t syncTerminal = 0;        // 0 live, 1 board-derived, 2 draw agreed,
                                     // 3 White resigned, 4 Black resigned,
                                     // 5 reserved, 6 legacy resignation, 7 flag
    // ClockSnapshot payload
    uint32_t correlation = 0;
};

class OnlineSession {
public:
    // A session is ONE connection. The host's app keeps the secret
    // and sessionId across reconnections and constructs a fresh
    // OnlineSession per accepted connection.
    static bool MakeSessionParams(OnlineFillRandom rng, uint8_t secret[32],
                                  uint8_t sessionId[16]);

    // Host side: after construction, call BeginHost() to emit the
    // challenge. Joiner side: BeginJoin() arms the state machine;
    // the challenge arrives through Feed().
    OnlineSession(bool isHost, const uint8_t secret[32],
                  const uint8_t sessionId[16], OnlineFillRandom rng,
                  const std::string& localName);
    ~OnlineSession();

    void BeginHost();
    void BeginJoin();

    // Joiner only: the ply the joiner last held, reported in
    // HELLO_PROOF so the host knows this is a reconnect (the game
    // sets it before BeginJoin; 0xFFFFFFFF means a fresh join).
    void SetLastKnownPly(uint32_t ply) { localLastPly_ = ply; }

    // Feed received bytes. nowMs is a monotonic millisecond clock
    // supplied by the caller (rate limiting). Returns false when
    // the session is closed (violation, BYE, auth failure) and no
    // further input should be fed.
    bool Feed(const uint8_t* data, size_t len, uint64_t nowMs);
    bool Feed(const std::vector<uint8_t>& data, uint64_t nowMs) {
        return Feed(data.data(), data.size(), nowMs);
    }

    std::vector<uint8_t> TakeOutbox();
    bool OutboxEmpty() const { return outbox_.empty(); }
    std::vector<OnlineEvent> DrainEvents();
    bool IsAuthenticated() const { return authenticated_; }
    bool IsClosed() const { return closed_; }
    bool IsGameOver() const { return gameOver_; }
    // Heartbeat evidence (Batch 1C): monotonic ms of the last
    // valid PONG answering a locally issued PING, and of the
    // last authenticated inbound frame. Only the PONG proves
    // the return path; arbitrary inbound traffic does not.
    uint64_t LastPongMs() const { return lastPongMs_; }
    uint64_t LastInboundMs() const { return lastInboundMs_; }
    bool PingOutstanding() const { return pingOutstanding_; }

    // The game registers the authoritative state after every
    // start/commit/sync it applies; proposals are checked against
    // it before the game ever sees them.
    void SetAuthoritativeState(uint32_t ply, const uint8_t positionId[32]);

    // ---- game-driven sends (post-auth; no-ops before) ----
    void SendStart(bool hostColourIsWhite, int tcIndex,
                   const uint8_t initialPositionId[32],
                   uint32_t whiteClockMs, uint32_t blackClockMs);
    bool SendStartAck(uint32_t ply, const uint8_t positionId[32]);
    // Testing seam: emits a signed frame with no send-side state
    // guards, so the suite can play a non-compliant peer against
    // the receive-side gates. The game never calls this, and the
    // seam exists only in test builds (STAUNTON_ONLINE_TESTING is
    // defined by the online test runners, never by the game build),
    // so the production binary carries no send-guard bypass.
#ifdef STAUNTON_ONLINE_TESTING
    bool SendRawForTest(uint8_t type, const std::vector<uint8_t>& body);
#endif
    void SendPropose(int from, int to, int promo, uint32_t expectedPly,
                     const uint8_t expectedPositionId[32]);
    // Host only: commit a validated move (the peer's proposal or
    // the host's own local move). resulting* describe the state
    // AFTER the move, computed by the host's own engine.
    void SendCommit(int from, int to, int promo, uint32_t resultingPly,
                    const uint8_t resultingPositionId[32],
                    uint32_t whiteClockMs, uint32_t blackClockMs);
    void SendReject(uint8_t reason);
    // Return false when the send-side gate refused: the caller
    // must not record a local result/offer the peer never saw.
    bool SendResign();
    bool SendDrawOffer();
    bool SendDrawAccept();
    bool SendDrawDecline();
    // Host: seed the standing draw offer (role code 0/1/2) into
    // a fresh session before SYNC, so a post-reconnect accept/
    // decline validates against the restored offer (Batch 1C).
    void SeedDrawOffer(uint8_t roleCode) {
        if (isHost_ && roleCode <= 2) drawOfferFrom_ = roleCode;
    }
    void SendSync(const std::vector<uint8_t>& moves3, uint32_t whiteClockMs,
                  uint32_t blackClockMs, bool whiteToMove, uint8_t drawOffer,
                  uint8_t terminal, uint32_t ply, const uint8_t positionId[32]);
    // The host records what a correct SYNC_ACK must report back -
    // ply, position identifier, and the digest of the host's own
    // repetition history, which the joiner must have rebuilt from
    // the move list. A mismatched or duplicate ack is a violation,
    // not an acknowledgement.
    void SetExpectedSyncAck(uint32_t ply, const uint8_t positionId[32],
                            const uint8_t historyDigest[32]);
    bool SendSyncAck(uint32_t ply, const uint8_t positionId[32],
                     const uint8_t historyDigest[32]);
    void SendPing(uint32_t correlation);
    // Clock snapshot the host attaches to its PONGs (spec 4/0x0C).
    void SetClockSnapshot(uint32_t whiteClockMs, uint32_t blackClockMs) {
        snapWhiteMs_ = whiteClockMs; snapBlackMs_ = blackClockMs;
    }
    void SendBye(uint8_t reason);

private:
    bool EmitSigned(uint8_t type, const std::vector<uint8_t>& body);
    bool EmitFrame(uint8_t type, const std::vector<uint8_t>& body);
    void FailCrypto();
    // Single handshake-failure cleanup: keys wiped, session
    // unauthenticated and closed, AuthFailed reported. A session
    // that failed any handshake step is never observable as
    // authenticated (Round 4 review).
    void FailHandshake();
    void EmitHello(const std::vector<uint8_t>& body);  // pre-auth, no seq/MAC
    void Close(uint8_t byeReason, bool sendBye);
    void RaiseViolation();
    void HandleHello(const uint8_t* body, size_t len);
    void HandleAuthed(uint8_t type, const uint8_t* body, size_t len, uint64_t nowMs);
    bool ConsumeOne(uint64_t nowMs);  // false: stop feeding (closed)
    // True when the receiving side must refuse gameplay messages:
    // the game is not fully live on this session yet (no START,
    // START unacknowledged on the host, or a reconnect SYNC is
    // still outstanding on either side).
    bool GameplayBlocked() const;
    void BuildTranscript(std::vector<uint8_t>& out) const;
    bool ComputeProof(bool forHost, uint8_t out[32]) const;
    bool DeriveKeys();
    void SendPong(uint32_t correlation);

    bool isHost_;
    bool closed_ = false;
    bool authenticated_ = false;
    bool begun_ = false;
    uint8_t secret_[32];
    uint8_t sessionId_[16];
    OnlineFillRandom rng_;
    std::string localName_;
    std::string peerName_;
    uint32_t peerLastPly_ = 0;
    uint32_t localLastPly_ = 0xFFFFFFFFu;
    bool started_ = false;

    uint8_t hostNonce_[32] = {};
    uint8_t joinerNonce_[32] = {};
    bool haveHostNonce_ = false, haveJoinerNonce_ = false;

    uint8_t sendKey_[32] = {}, recvKey_[32] = {};
    uint32_t sendSeq_ = 0, recvSeq_ = 0;

    std::vector<uint8_t> rx_;       // partial-frame buffer
    std::vector<uint8_t> outbox_;
    std::vector<OnlineEvent> events_;

    // authoritative state as registered by the game
    uint32_t authPly_ = 0;
    uint8_t authPosId_[32] = {};
    bool haveAuthState_ = false;

    bool gameOver_ = false;
    int drawOfferFrom_ = 0;  // 0 none, 1 host, 2 joiner
    uint32_t snapWhiteMs_ = 0, snapBlackMs_ = 0;

    // acknowledgement expectations (set when START / SYNC is sent)
    bool haveExpectedStartAck_ = false, startAcked_ = false;
    uint32_t expectedStartAckPly_ = 0;
    uint8_t expectedStartAckId_[32] = {};
    bool haveExpectedSyncAck_ = false, syncAcked_ = false;
    uint32_t expectedSyncAckPly_ = 0;
    uint8_t expectedSyncAckId_[32] = {};
    uint8_t expectedSyncAckHist_[32] = {};

    // reconnect state: a rejoining peer must be re-synced before
    // ordinary game messages flow again
    bool syncPending_ = false;    // host: authenticated rejoiner owes a SYNC cycle
    bool awaitingSync_ = false;   // joiner: rejoined, must not propose until SYNC
    bool awaitingStartAck_ = false;  // joiner: START parsed, ack not yet sent
    // A parsed SYNC's draw/terminal fields stay pending until
    // SendSyncAck commits them (the game must verify first).
    uint8_t pendingSyncDraw_ = 0;
    bool pendingSyncTerminal_ = false, havePendingSync_ = false;

    // ping correlation: one outstanding ping at a time; a PONG is
    // only honoured when it answers that ping
    bool pingOutstanding_ = false;
    uint32_t pingCorr_ = 0;
    uint64_t lastPongMs_ = 0, lastInboundMs_ = 0;

    // rate limiting: timestamps (ms) of recent received messages
    std::vector<uint64_t> rxTimes_;
};
