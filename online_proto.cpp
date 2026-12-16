// Staunton online - protocol core implementation. See
// online_proto.h and Online_PhaseA_Spec.md. The core never touches
// a socket or the chess engine; it turns byte streams into events
// and game decisions back into byte streams, enforcing framing,
// the authenticated handshake, per-message MACs and exact sequence
// numbers, and the protocol's state rules (draw offers, game over,
// start/sync acknowledgements).
#include "online_proto.h"
#include "online_crypto.h"
#include <cstring>

namespace {

const uint16_t kProtocolVersion = 1;
const size_t kMaxFrameAuthed = 65536;
const size_t kMaxFramePreAuth = 4096;
const size_t kRateLimit = 30;        // messages per 1000 ms window
const char kMagic[] = "staunton-online-v1";

void Put16(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x));
}
void Put32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x >> 24)); v.push_back(uint8_t(x >> 16));
    v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x));
}
uint32_t Get32(const uint8_t* p) {
    return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) |
           (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}
void PutRaw(std::vector<uint8_t>& v, const uint8_t* p, size_t n) {
    v.insert(v.end(), p, p + n);
}
void PutField(std::vector<uint8_t>& v, const uint8_t* p, size_t n) {
    Put16(v, uint32_t(n)); PutRaw(v, p, n);
}

} // namespace

// ------------------------------------------------------------------
bool OnlinePositionId(const int board[64], bool whiteToMove, int castling,
                      int ep, int halfmove, int ply, uint8_t out[32]) {
    uint8_t ser[64 + 1 + 1 + 1 + 2 + 4];
    for (int i = 0; i < 64; i++) ser[i] = uint8_t(board[i] + 6);
    ser[64] = whiteToMove ? 1 : 0;
    ser[65] = uint8_t(castling);
    ser[66] = uint8_t(ep + 1);  // 0 = no en-passant square
    ser[67] = uint8_t(uint32_t(halfmove) >> 8);
    ser[68] = uint8_t(uint32_t(halfmove));
    ser[69] = uint8_t(uint32_t(ply) >> 24);
    ser[70] = uint8_t(uint32_t(ply) >> 16);
    ser[71] = uint8_t(uint32_t(ply) >> 8);
    ser[72] = uint8_t(uint32_t(ply));
    if (!Sha256(ser, sizeof ser, out)) { memset(out, 0, 32); return false; }
    return true;
}

// ------------------------------------------------------------------
bool OnlineValidateName(const std::string& name) {
    if (name.empty() || name.size() > 96) return false;
    size_t i = 0, scalars = 0;
    while (i < name.size()) {
        uint8_t c = uint8_t(name[i]);
        uint32_t cp; size_t extra;
        if (c < 0x80) { cp = c; extra = 0; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; if (cp < 2) return false; }  // overlong
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; }
        else return false;
        if (i + extra >= name.size() && extra > 0) return false;
        for (size_t k = 1; k <= extra; k++) {
            uint8_t cc = uint8_t(name[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (extra == 2 && cp < 0x800) return false;                 // overlong
        if (extra == 3 && (cp < 0x10000 || cp > 0x10FFFF)) return false;
        if (cp >= 0xD800 && cp <= 0xDFFF) return false;             // surrogate
        if (cp < 0x20 || (cp >= 0x7F && cp <= 0x9F)) return false;  // controls
        if ((cp >= 0x202A && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069))
            return false;                                           // bidi overrides
        scalars++;
        if (scalars > 24) return false;
        i += extra + 1;
    }
    return scalars >= 1;
}

// ------------------------------------------------------------------
bool OnlineSession::MakeSessionParams(OnlineFillRandom rng, uint8_t secret[32],
                                      uint8_t sessionId[16]) {
    // On any failure both outputs are wiped: a caller that simply
    // returns early can never be left holding a partially
    // generated secret (Round 5 review).
    if (!rng(secret, 32)) {
        CryptoBurn(secret, 32);
        CryptoBurn(sessionId, 16);
        return false;
    }
    if (!rng(sessionId, 16)) {
        CryptoBurn(secret, 32);
        CryptoBurn(sessionId, 16);
        return false;
    }
    return true;
}

OnlineSession::OnlineSession(bool isHost, const uint8_t secret[32],
                             const uint8_t sessionId[16], OnlineFillRandom rng,
                             const std::string& localName)
    : isHost_(isHost), rng_(rng), localName_(localName) {
    memcpy(secret_, secret, 32);
    memcpy(sessionId_, sessionId, 16);
}

OnlineSession::~OnlineSession() {
    CryptoBurn(secret_, sizeof secret_);
    CryptoBurn(sendKey_, sizeof sendKey_);
    CryptoBurn(recvKey_, sizeof recvKey_);
}

std::vector<uint8_t> OnlineSession::TakeOutbox() {
    std::vector<uint8_t> out;
    out.swap(outbox_);
    return out;
}

std::vector<OnlineEvent> OnlineSession::DrainEvents() {
    std::vector<OnlineEvent> out;
    out.swap(events_);
    return out;
}

void OnlineSession::EmitHello(const std::vector<uint8_t>& body) {
    // Pre-auth frame: payload = type(1) || body. Used for HELLO and
    // for a pre-auth BYE (body is then just the reason byte, and
    // the caller passes type through body[0] convention below).
    Put32(outbox_, uint32_t(body.size()));
    PutRaw(outbox_, body.data(), body.size());
}

bool OnlineSession::EmitSigned(uint8_t type, const std::vector<uint8_t>& body) {
    uint32_t payloadLen = uint32_t(1 + 4 + body.size() + 32);
    // MAC over sessionId || seq || type || payloadLen || body
    std::vector<uint8_t> macIn;
    PutRaw(macIn, sessionId_, 16);
    Put32(macIn, sendSeq_);
    macIn.push_back(type);
    Put32(macIn, payloadLen);
    PutRaw(macIn, body.data(), body.size());
    uint8_t mac[32];
    if (!HmacSha256(sendKey_, 32, macIn.data(), macIn.size(), mac))
        return false;
    Put32(outbox_, payloadLen);
    outbox_.push_back(type);
    Put32(outbox_, sendSeq_);
    PutRaw(outbox_, body.data(), body.size());
    PutRaw(outbox_, mac, 32);
    sendSeq_++;
    return true;
}

bool OnlineSession::EmitFrame(uint8_t type, const std::vector<uint8_t>& body) {
    if (closed_ || !authenticated_) return false;
    if (!EmitSigned(type, body)) {
        // A frame that cannot be authenticated must never be
        // queued; the session fails closed instead.
        FailCrypto();
        return false;
    }
    return true;
}

void OnlineSession::FailCrypto() {
    if (closed_) return;
    closed_ = true;
    OnlineEvent e; e.kind = OnlineEventKind::Closed; e.byeReason = OB_PROTOCOL;
    events_.push_back(e);
    CryptoBurn(sendKey_, sizeof sendKey_);
    CryptoBurn(recvKey_, sizeof recvKey_);
}

void OnlineSession::FailHandshake() {
    CryptoBurn(sendKey_, sizeof sendKey_);
    CryptoBurn(recvKey_, sizeof recvKey_);
    authenticated_ = false;
    closed_ = true;
    OnlineEvent e; e.kind = OnlineEventKind::AuthFailed; e.byeReason = OB_AUTH;
    events_.push_back(e);
}

void OnlineSession::Close(uint8_t byeReason, bool sendBye) {
    if (closed_) return;
    if (sendBye) {
        if (authenticated_) {
            std::vector<uint8_t> body{byeReason};
            EmitSigned(OM_BYE, body);
        } else {
            std::vector<uint8_t> frame;
            frame.push_back(OM_BYE);
            frame.push_back(byeReason);
            EmitHello(frame);
        }
    }
    closed_ = true;
    OnlineEvent e; e.kind = OnlineEventKind::Closed; e.byeReason = byeReason;
    events_.push_back(e);
    CryptoBurn(sendKey_, sizeof sendKey_);
    CryptoBurn(recvKey_, sizeof recvKey_);
}

void OnlineSession::RaiseViolation() {
    OnlineEvent e; e.kind = OnlineEventKind::Violation;
    events_.push_back(e);
}

void OnlineSession::BuildTranscript(std::vector<uint8_t>& out) const {
    PutField(out, (const uint8_t*)kMagic, strlen(kMagic));
    PutField(out, sessionId_, 16);
    PutField(out, hostNonce_, 32);
    PutField(out, joinerNonce_, 32);
    uint8_t ver[2] = {uint8_t(kProtocolVersion >> 8), uint8_t(kProtocolVersion)};
    PutField(out, ver, 2);
    // Every variable handshake field is authenticated: the
    // joiner's name and reconnect ply travel in HELLO_PROOF, so
    // they are bound into the transcript both proofs cover. The
    // host builds this from the values it received; the joiner
    // from the values it sent - a tampered field changes the
    // transcript and the proof fails.
    const std::string& name = isHost_ ? peerName_ : localName_;
    PutField(out, (const uint8_t*)name.data(), name.size());
    uint32_t ply = isHost_ ? peerLastPly_ : localLastPly_;
    uint8_t plyBuf[4] = {uint8_t(ply >> 24), uint8_t(ply >> 16),
                         uint8_t(ply >> 8), uint8_t(ply)};
    PutField(out, plyBuf, 4);
}

bool OnlineSession::ComputeProof(bool forHost, uint8_t out[32]) const {
    std::vector<uint8_t> msg;
    const char* label = forHost ? "staunton-proof-H" : "staunton-proof-J";
    PutRaw(msg, (const uint8_t*)label, strlen(label));
    BuildTranscript(msg);
    if (!HmacSha256(secret_, 32, msg.data(), msg.size(), out)) {
        memset(out, 0, 32);
        return false;
    }
    return true;
}

bool OnlineSession::DeriveKeys() {
    uint8_t salt[64];
    memcpy(salt, hostNonce_, 32);
    memcpy(salt + 32, joinerNonce_, 32);
    uint8_t h2j[32], j2h[32];
    bool ok = HkdfSha256(salt, sizeof salt, secret_, 32,
                         (const uint8_t*)"staunton-h2j", 12, h2j, 32) &&
              HkdfSha256(salt, sizeof salt, secret_, 32,
                         (const uint8_t*)"staunton-j2h", 12, j2h, 32);
    if (!ok) {
        // Never copy unwritten or partial key material.
        CryptoBurn(h2j, sizeof h2j);
        CryptoBurn(j2h, sizeof j2h);
        memset(sendKey_, 0, sizeof sendKey_);
        memset(recvKey_, 0, sizeof recvKey_);
        return false;
    }
    memcpy(sendKey_, isHost_ ? h2j : j2h, 32);
    memcpy(recvKey_, isHost_ ? j2h : h2j, 32);
    CryptoBurn(h2j, sizeof h2j);
    CryptoBurn(j2h, sizeof j2h);
    return true;
}

void OnlineSession::BeginHost() {
    if (!isHost_ || begun_) return;
    begun_ = true;
    if (!rng_(hostNonce_, 32)) {
        OnlineEvent e; e.kind = OnlineEventKind::AuthFailed; e.byeReason = OB_AUTH;
        events_.push_back(e);
        closed_ = true;
        return;
    }
    haveHostNonce_ = true;
    std::vector<uint8_t> body;
    body.push_back(OM_HELLO);
    body.push_back(OH_CHALLENGE);
    PutRaw(body, sessionId_, 16);
    PutRaw(body, hostNonce_, 32);
    Put16(body, kProtocolVersion);
    EmitHello(body);
}

void OnlineSession::BeginJoin() {
    if (isHost_ || begun_) return;
    begun_ = true;
}

// ------------------------------------------------------------------
bool OnlineSession::Feed(const uint8_t* data, size_t len, uint64_t nowMs) {
    if (closed_) return false;
    // Incremental input: only the bytes needed to reach the next
    // decision point (the 4-byte prefix, then the declared frame)
    // are ever appended, so rx_ can never exceed one maximum
    // frame no matter how large the caller's span is.
    size_t off = 0;
    while (off < len) {
        size_t want;
        if (rx_.size() < 4) {
            want = 4 - rx_.size();
        } else {
            uint32_t declared = Get32(rx_.data());
            size_t cap = authenticated_ ? kMaxFrameAuthed : kMaxFramePreAuth;
            if (declared == 0 || declared > cap) { Close(OB_PROTOCOL, false); return false; }
            want = 4 + size_t(declared) - rx_.size();
        }
        size_t take = len - off;
        if (take > want) take = want;
        PutRaw(rx_, data + off, take);
        off += take;
        if (!ConsumeOne(nowMs)) return false;
    }
    return !closed_;
}

// Consume one complete frame from rx_ if one is buffered.
// Returns false when the session closed during handling.
bool OnlineSession::ConsumeOne(uint64_t nowMs) {
    if (rx_.size() < 4) return true;
    uint32_t payloadLen = Get32(rx_.data());
    size_t cap = authenticated_ ? kMaxFrameAuthed : kMaxFramePreAuth;
    if (payloadLen == 0 || payloadLen > cap) { Close(OB_PROTOCOL, false); return false; }
    if (rx_.size() < 4 + payloadLen) return true;  // partial frame: wait
    std::vector<uint8_t> payload(rx_.begin() + 4, rx_.begin() + 4 + payloadLen);
    rx_.erase(rx_.begin(), rx_.begin() + 4 + payloadLen);

    // rate limiting over a sliding 1000 ms window
    while (!rxTimes_.empty() && nowMs - rxTimes_.front() >= 1000)
        rxTimes_.erase(rxTimes_.begin());
    rxTimes_.push_back(nowMs);
    if (rxTimes_.size() > kRateLimit) { Close(OB_PROTOCOL, false); return false; }

    if (!authenticated_) {
        if (payload.size() < 2 || payload[0] != OM_HELLO) {
            // a pre-auth BYE from the peer is the one exception
            if (payload.size() == 2 && payload[0] == OM_BYE) {
                OnlineEvent e; e.kind = OnlineEventKind::Closed;
                e.byeReason = payload[1];
                events_.push_back(e);
                closed_ = true;
                return false;
            }
            Close(OB_PROTOCOL, false);
            return false;
        }
        HandleHello(payload.data() + 1, payload.size() - 1);
        return !closed_;
    }
    if (payload.size() < 1 + 4 + 32) { Close(OB_PROTOCOL, false); return false; }
    uint8_t type = payload[0];
    uint32_t seq = Get32(payload.data() + 1);
    if (seq != recvSeq_) { Close(OB_PROTOCOL, false); return false; }
    const uint8_t* body = payload.data() + 5;
    size_t bodyLen = payload.size() - 5 - 32;
    const uint8_t* mac = payload.data() + payload.size() - 32;
    std::vector<uint8_t> macIn;
    PutRaw(macIn, sessionId_, 16);
    Put32(macIn, seq);
    macIn.push_back(type);
    Put32(macIn, uint32_t(payload.size()));
    PutRaw(macIn, body, bodyLen);
    uint8_t want[32];
    if (!HmacSha256(recvKey_, 32, macIn.data(), macIn.size(), want)) {
        Close(OB_PROTOCOL, false);
        return false;
    }
    bool ok = CryptoEqual(want, mac, 32);
    CryptoBurn(want, sizeof want);
    if (!ok) { Close(OB_PROTOCOL, false); return false; }
    recvSeq_++;
    lastInboundMs_ = nowMs;  // authenticated inbound (MAC verified)
    if (type == OM_BYE) {
        OnlineEvent e; e.kind = OnlineEventKind::Closed;
        e.byeReason = bodyLen >= 1 ? body[0] : uint8_t(OB_PROTOCOL);
        events_.push_back(e);
        closed_ = true;
        return false;
    }
    HandleAuthed(type, body, bodyLen, nowMs);
    return !closed_;
}

// ------------------------------------------------------------------
void OnlineSession::HandleHello(const uint8_t* body, size_t len) {
    if (len < 1) { Close(OB_PROTOCOL, false); return; }
    uint8_t stage = body[0];
    if (isHost_) {
        if (stage != OH_PROOF) { Close(OB_PROTOCOL, false); return; }
        // stage || joinerNonce(32) || nameLen(1) || name ||
        // lastPly(4) || proof(32)
        if (len < 1 + 32 + 1 + 4 + 32) { Close(OB_PROTOCOL, false); return; }
        memcpy(joinerNonce_, body + 1, 32);
        haveJoinerNonce_ = true;
        size_t nameLen = body[33];
        if (len != 1 + 32 + 1 + nameLen + 4 + 32) { Close(OB_PROTOCOL, false); return; }
        std::string name((const char*)body + 34, nameLen);
        if (!OnlineValidateName(name)) { Close(OB_PROTOCOL, true); return; }
        peerName_ = name;
        peerLastPly_ = Get32(body + 34 + nameLen);
        const uint8_t* proof = body + 34 + nameLen + 4;
        uint8_t want[32];
        bool ok = ComputeProof(false, want) && CryptoEqual(want, proof, 32);
        CryptoBurn(want, sizeof want);
        if (!ok) {
            std::vector<uint8_t> frame;
            frame.push_back(OM_BYE);
            frame.push_back(OB_AUTH);
            EmitHello(frame);
            OnlineEvent e; e.kind = OnlineEventKind::AuthFailed; e.byeReason = OB_AUTH;
            events_.push_back(e);
            closed_ = true;
            return;
        }
        // The host's own proof is computed BEFORE key derivation
        // and before authenticated_ is set: a crypto failure here
        // must never leave an observable authenticated session
        // (Round 4 review). Order: verify joiner proof -> compute
        // host proof -> derive keys -> queue HELLO_FINISH -> only
        // then mark authenticated.
        uint8_t hostProof[32];
        if (!ComputeProof(true, hostProof)) { FailHandshake(); return; }
        if (!DeriveKeys()) { CryptoBurn(hostProof, sizeof hostProof); FailHandshake(); return; }
        std::vector<uint8_t> fin;
        fin.push_back(OM_HELLO);
        fin.push_back(OH_FINISH);
        PutRaw(fin, hostProof, 32);
        CryptoBurn(hostProof, sizeof hostProof);
        // HELLO_FINISH is the last pre-auth frame; it goes out
        // WITHOUT seq/MAC even though authentication completes as
        // it is queued.
        Put32(outbox_, uint32_t(fin.size()));
        PutRaw(outbox_, fin.data(), fin.size());
        authenticated_ = true;
        if (peerLastPly_ != 0xFFFFFFFFu && haveAuthState_) syncPending_ = true;
        OnlineEvent e; e.kind = OnlineEventKind::Authenticated;
        e.peerName = peerName_; e.peerLastPly = peerLastPly_;
        events_.push_back(e);
    } else {
        if (stage == OH_CHALLENGE) {
            // stage || sessionId(16) || hostNonce(32) || version(2)
            if (len != 1 + 16 + 32 + 2) { Close(OB_PROTOCOL, false); return; }
            uint32_t ver = (uint32_t(body[49]) << 8) | body[50];
            if (ver != kProtocolVersion) {
                std::vector<uint8_t> frame;
                frame.push_back(OM_BYE);
                frame.push_back(OB_VERSION);
                EmitHello(frame);
                OnlineEvent e; e.kind = OnlineEventKind::AuthFailed; e.byeReason = OB_VERSION;
                events_.push_back(e);
                closed_ = true;
                return;
            }
            memcpy(sessionId_, body + 1, 16);
            memcpy(hostNonce_, body + 17, 32);
            haveHostNonce_ = true;
            // The local name is validated before it is ever put on
            // the wire (the host validates it again on receipt).
            if (!OnlineValidateName(localName_) || !rng_(joinerNonce_, 32)) {
                FailHandshake();
                return;
            }
            haveJoinerNonce_ = true;
            std::vector<uint8_t> proof;
            proof.push_back(OM_HELLO);
            proof.push_back(OH_PROOF);
            PutRaw(proof, joinerNonce_, 32);
            proof.push_back(uint8_t(localName_.size()));
            PutRaw(proof, (const uint8_t*)localName_.data(), localName_.size());
            Put32(proof, localLastPly_);
            uint8_t jp[32];
            if (!ComputeProof(false, jp)) {
                FailHandshake();
                return;
            }
            PutRaw(proof, jp, 32);
            CryptoBurn(jp, sizeof jp);
            EmitHello(proof);
        } else if (stage == OH_FINISH) {
            if (len != 1 + 32 || !haveJoinerNonce_) { Close(OB_PROTOCOL, false); return; }
            uint8_t want[32];
            bool ok = ComputeProof(true, want) && CryptoEqual(want, body + 1, 32);
            CryptoBurn(want, sizeof want);
            if (!ok || !DeriveKeys()) {
                FailHandshake();
                return;
            }
            authenticated_ = true;
            if (localLastPly_ != 0xFFFFFFFFu) awaitingSync_ = true;
            OnlineEvent e; e.kind = OnlineEventKind::Authenticated;
            events_.push_back(e);
        } else {
            Close(OB_PROTOCOL, false);
        }
    }
}

// ------------------------------------------------------------------
bool OnlineSession::GameplayBlocked() const {
    if (!started_) return true;
    if (isHost_) {
        // A session is live once the peer has confirmed the state
        // it is playing from: START_ACK on a fresh connection,
        // SYNC_ACK on a reconnect - and never while a SYNC is
        // still outstanding.
        return syncPending_ || (!startAcked_ && !syncAcked_);
    }
    return awaitingStartAck_ || awaitingSync_;
}

void OnlineSession::HandleAuthed(uint8_t type, const uint8_t* body, size_t len, uint64_t nowMs) {
    switch (type) {
    case OM_START: {
        if (isHost_ || started_ || len != 1 + 1 + 32 + 4 + 4) { RaiseViolation(); return; }
        if (body[0] > 1 || body[1] > 3) { RaiseViolation(); return; }  // colour, time control
        started_ = true;
        awaitingStartAck_ = true;  // gameplay stays blocked until
                                    // the game installs the state
                                    // and SendStartAck succeeds
        // The authoritative state registers atomically with the
        // START itself: a commit may legally arrive in the same
        // input batch, before the application has drained the
        // StartReceived event, and it must not find the gate
        // unregistered (found by the two-process match test).
        authPly_ = 0;
        memcpy(authPosId_, body + 2, 32);
        haveAuthState_ = true;
        OnlineEvent e; e.kind = OnlineEventKind::StartReceived;
        e.hostColourIsWhite = body[0] == 0;
        e.tcIndex = body[1];
        memcpy(e.positionId, body + 2, 32);
        e.whiteClockMs = Get32(body + 34);
        e.blackClockMs = Get32(body + 38);
        e.ply = 0;
        events_.push_back(e);
        return;
    }
    case OM_START_ACK: {
        if (!isHost_ || len != 4 + 32) { RaiseViolation(); return; }
        if (!haveExpectedStartAck_ || startAcked_ ||
            Get32(body) != expectedStartAckPly_ ||
            !CryptoEqual(body + 4, expectedStartAckId_, 32)) {
            RaiseViolation();
            return;
        }
        startAcked_ = true;
        OnlineEvent e; e.kind = OnlineEventKind::StartAcked;
        e.ply = Get32(body);
        memcpy(e.positionId, body + 4, 32);
        events_.push_back(e);
        return;
    }
    case OM_MOVE_PROPOSE: {
        if (!isHost_ || len != 3 + 4 + 32) { RaiseViolation(); return; }
        if (!started_) { RaiseViolation(); return; }
        if (syncPending_) { SendReject(OR_STATE_MISMATCH); return; }
        if (!startAcked_ && !syncAcked_) { RaiseViolation(); return; }
        if (gameOver_) { SendReject(OR_GAME_OVER); return; }
        uint32_t expectedPly = Get32(body + 3);
        if (!haveAuthState_ || expectedPly != authPly_ ||
            !CryptoEqual(body + 7, authPosId_, 32)) {
            SendReject(OR_STATE_MISMATCH);
            return;
        }
        OnlineEvent e; e.kind = OnlineEventKind::ProposeReceived;
        e.from = body[0]; e.to = body[1]; e.promo = body[2];
        e.ply = expectedPly;
        events_.push_back(e);
        return;
    }
    case OM_MOVE_COMMIT: {
        if (isHost_ || len != 3 + 4 + 32 + 4 + 4) { RaiseViolation(); return; }
        if (!started_ || awaitingStartAck_ || awaitingSync_ || gameOver_ || !haveAuthState_ ||
            Get32(body + 3) != authPly_ + 1) {
            RaiseViolation();
            return;
        }
        drawOfferFrom_ = 0;
        // The commit IS the new authoritative state: advance the
        // registration or the NEXT commit fails the ply gate
        // (found by the two-process match test - the Phase A
        // suite only ever committed once per session).
        authPly_ = Get32(body + 3);
        memcpy(authPosId_, body + 7, 32);
        OnlineEvent e; e.kind = OnlineEventKind::MoveCommitted;
        e.from = body[0]; e.to = body[1]; e.promo = body[2];
        e.ply = Get32(body + 3);
        memcpy(e.positionId, body + 7, 32);
        e.whiteClockMs = Get32(body + 39);
        e.blackClockMs = Get32(body + 43);
        events_.push_back(e);
        return;
    }
    case OM_MOVE_REJECT: {
        if (isHost_ || len != 4 + 32 + 1) { RaiseViolation(); return; }
        OnlineEvent e; e.kind = OnlineEventKind::MoveRejected;
        e.ply = Get32(body);
        memcpy(e.positionId, body + 4, 32);
        e.rejectReason = body[36];
        events_.push_back(e);
        return;
    }
    case OM_RESIGN: {
        if (GameplayBlocked() || gameOver_) { RaiseViolation(); return; }
        gameOver_ = true;
        OnlineEvent e; e.kind = OnlineEventKind::Resigned;
        events_.push_back(e);
        return;
    }
    case OM_DRAW_OFFER: {
        if (GameplayBlocked() || gameOver_ || drawOfferFrom_ != 0) { RaiseViolation(); return; }
        drawOfferFrom_ = isHost_ ? 2 : 1;
        OnlineEvent e; e.kind = OnlineEventKind::DrawOffered;
        events_.push_back(e);
        return;
    }
    case OM_DRAW_ACCEPT: {
        int mySide = isHost_ ? 1 : 2;
        if (GameplayBlocked() || gameOver_ || drawOfferFrom_ != mySide) { RaiseViolation(); return; }
        drawOfferFrom_ = 0;
        gameOver_ = true;
        OnlineEvent e; e.kind = OnlineEventKind::DrawAccepted;
        events_.push_back(e);
        return;
    }
    case OM_DRAW_DECLINE: {
        int mySide = isHost_ ? 1 : 2;
        if (GameplayBlocked() || gameOver_ || drawOfferFrom_ != mySide) { RaiseViolation(); return; }
        drawOfferFrom_ = 0;
        OnlineEvent e; e.kind = OnlineEventKind::DrawDeclined;
        events_.push_back(e);
        return;
    }
    case OM_SYNC: {
        if (isHost_ || len < 2) { RaiseViolation(); return; }
        size_t n = (size_t(body[0]) << 8) | body[1];
        size_t need = 2 + 3 * n + 4 + 4 + 1 + 1 + 1 + 4 + 32;
        if (len != need) { RaiseViolation(); return; }
        const uint8_t* tail = body + 2 + 3 * n;
        if (tail[8] > 1 || tail[9] > 2 || tail[10] > 7 || tail[10] == 5) { RaiseViolation(); return; }  // side, draw-offer, terminal ranges (5 reserved, 1C)
        OnlineEvent e; e.kind = OnlineEventKind::SyncReceived;
        e.syncMoves.assign(body + 2, body + 2 + 3 * n);
        const uint8_t* p = body + 2 + 3 * n;
        e.whiteClockMs = Get32(p); p += 4;
        e.blackClockMs = Get32(p); p += 4;
        e.syncWhiteToMove = *p++ != 0;
        e.syncDrawOffer = *p++;
        e.syncTerminal = *p++;
        started_ = true;
        awaitingSync_ = true;  // stays blocked until SendSyncAck:
                                // parsing the snapshot is not
                                // applying it - the game replays
                                // and verifies first
        pendingSyncDraw_ = e.syncDrawOffer;
        pendingSyncTerminal_ = e.syncTerminal != 0;
        havePendingSync_ = true;
        e.ply = Get32(p); p += 4;
        memcpy(e.positionId, p, 32);
        // Same atomic registration as START: the synced state is
        // authoritative from this message, not from the event drain.
        authPly_ = e.ply;
        memcpy(authPosId_, e.positionId, 32);
        haveAuthState_ = true;
        events_.push_back(e);
        return;
    }
    case OM_SYNC_ACK: {
        if (!isHost_ || len != 4 + 32 + 32) { RaiseViolation(); return; }
        if (!haveExpectedSyncAck_ || syncAcked_ ||
            Get32(body) != expectedSyncAckPly_ ||
            !CryptoEqual(body + 4, expectedSyncAckId_, 32) ||
            !CryptoEqual(body + 36, expectedSyncAckHist_, 32)) {
            RaiseViolation();
            return;
        }
        syncAcked_ = true;
        syncPending_ = false;
        OnlineEvent e; e.kind = OnlineEventKind::SyncAcked;
        e.ply = Get32(body);
        memcpy(e.positionId, body + 4, 32);
        events_.push_back(e);
        return;
    }
    case OM_PING: {
        if (len != 4) { RaiseViolation(); return; }
        SendPong(Get32(body));
        return;
    }
    case OM_PONG: {
        // A PONG is only honoured as the answer to our outstanding
        // ping, and its shape depends on direction: a joiner's
        // PONG is correlation only; a host's PONG also carries
        // the authoritative clock snapshot.
        size_t wantLen = isHost_ ? 4 : 12;
        if (len != wantLen) { RaiseViolation(); return; }
        uint32_t corr = Get32(body);
        if (!pingOutstanding_ || corr != pingCorr_) { RaiseViolation(); return; }
        pingOutstanding_ = false;
        lastPongMs_ = nowMs;  // round-trip liveness proof (1C)
        { OnlineEvent pe; pe.kind = OnlineEventKind::PongReceived;
          pe.correlation = corr; events_.push_back(pe); }
        if (!isHost_) {
            OnlineEvent e; e.kind = OnlineEventKind::ClockSnapshot;
            e.correlation = corr;
            e.whiteClockMs = Get32(body + 4);
            e.blackClockMs = Get32(body + 8);
            events_.push_back(e);
        }
        return;
    }
    default:
        RaiseViolation();
        return;
    }
}

// ------------------------------------------------------------------
void OnlineSession::SetAuthoritativeState(uint32_t ply, const uint8_t positionId[32]) {
    authPly_ = ply;
    memcpy(authPosId_, positionId, 32);
    haveAuthState_ = true;
}

void OnlineSession::SendStart(bool hostColourIsWhite, int tcIndex,
                              const uint8_t initialPositionId[32],
                              uint32_t whiteClockMs, uint32_t blackClockMs) {
    if (!isHost_) return;
    started_ = true;
    haveExpectedStartAck_ = true;
    startAcked_ = false;
    expectedStartAckPly_ = 0;
    memcpy(expectedStartAckId_, initialPositionId, 32);
    std::vector<uint8_t> body;
    body.push_back(hostColourIsWhite ? 0 : 1);
    body.push_back(uint8_t(tcIndex));
    PutRaw(body, initialPositionId, 32);
    Put32(body, whiteClockMs);
    Put32(body, blackClockMs);
    EmitFrame(OM_START, body);
}

#ifdef STAUNTON_ONLINE_TESTING
bool OnlineSession::SendRawForTest(uint8_t type, const std::vector<uint8_t>& body) {
    return EmitFrame(type, body);
}
#endif

bool OnlineSession::SendStartAck(uint32_t ply, const uint8_t positionId[32]) {
    std::vector<uint8_t> body;
    Put32(body, ply);
    PutRaw(body, positionId, 32);
    bool ok = EmitFrame(OM_START_ACK, body);
    if (ok) awaitingStartAck_ = false;  // the game has installed
                                        // the initial state; only
                                        // now is the joiner live
    return ok;
}

void OnlineSession::SendPropose(int from, int to, int promo, uint32_t expectedPly,
                                const uint8_t expectedPositionId[32]) {
    if (isHost_ || awaitingStartAck_ || awaitingSync_) return;
    std::vector<uint8_t> body;
    body.push_back(uint8_t(from)); body.push_back(uint8_t(to)); body.push_back(uint8_t(promo));
    Put32(body, expectedPly);
    PutRaw(body, expectedPositionId, 32);
    EmitFrame(OM_MOVE_PROPOSE, body);
}

void OnlineSession::SendCommit(int from, int to, int promo, uint32_t resultingPly,
                               const uint8_t resultingPositionId[32],
                               uint32_t whiteClockMs, uint32_t blackClockMs) {
    if (!isHost_ || syncPending_ || (!startAcked_ && !syncAcked_)) return;
    drawOfferFrom_ = 0;
    std::vector<uint8_t> body;
    body.push_back(uint8_t(from)); body.push_back(uint8_t(to)); body.push_back(uint8_t(promo));
    Put32(body, resultingPly);
    PutRaw(body, resultingPositionId, 32);
    Put32(body, whiteClockMs);
    Put32(body, blackClockMs);
    EmitFrame(OM_MOVE_COMMIT, body);
}

void OnlineSession::SendReject(uint8_t reason) {
    if (!isHost_) return;
    std::vector<uint8_t> body;
    Put32(body, authPly_);
    PutRaw(body, authPosId_, 32);
    body.push_back(reason);
    EmitFrame(OM_MOVE_REJECT, body);
}

bool OnlineSession::SendResign() {
    if (gameOver_) return false;
    if (isHost_ ? (syncPending_ || (!startAcked_ && !syncAcked_))
               : (awaitingStartAck_ || awaitingSync_)) return false;
    if (!EmitFrame(OM_RESIGN, {})) return false;
    gameOver_ = true;
    return true;
}

bool OnlineSession::SendDrawOffer() {
    if (gameOver_ || drawOfferFrom_ != 0) return false;
    if (isHost_ ? (syncPending_ || (!startAcked_ && !syncAcked_))
               : (awaitingStartAck_ || awaitingSync_)) return false;
    if (!EmitFrame(OM_DRAW_OFFER, {})) return false;
    drawOfferFrom_ = isHost_ ? 1 : 2;
    return true;
}

bool OnlineSession::SendDrawAccept() {
    int peerSide = isHost_ ? 2 : 1;
    if (gameOver_ || drawOfferFrom_ != peerSide) return false;
    if (isHost_ ? (syncPending_ || (!startAcked_ && !syncAcked_))
               : (awaitingStartAck_ || awaitingSync_)) return false;
    if (!EmitFrame(OM_DRAW_ACCEPT, {})) return false;
    drawOfferFrom_ = 0;
    gameOver_ = true;
    return true;
}

bool OnlineSession::SendDrawDecline() {
    int peerSide = isHost_ ? 2 : 1;
    if (gameOver_ || drawOfferFrom_ != peerSide) return false;
    if (isHost_ ? (syncPending_ || (!startAcked_ && !syncAcked_))
               : (awaitingStartAck_ || awaitingSync_)) return false;
    if (!EmitFrame(OM_DRAW_DECLINE, {})) return false;
    drawOfferFrom_ = 0;
    return true;
}

void OnlineSession::SendSync(const std::vector<uint8_t>& moves3, uint32_t whiteClockMs,
                             uint32_t blackClockMs, bool whiteToMove, uint8_t drawOffer,
                             uint8_t terminal, uint32_t ply, const uint8_t positionId[32]) {
    if (!isHost_) return;
    started_ = true;
    std::vector<uint8_t> body;
    Put16(body, uint32_t(moves3.size() / 3));
    PutRaw(body, moves3.data(), moves3.size());
    Put32(body, whiteClockMs);
    Put32(body, blackClockMs);
    body.push_back(whiteToMove ? 1 : 0);
    body.push_back(drawOffer);
    body.push_back(terminal);
    Put32(body, ply);
    PutRaw(body, positionId, 32);
    EmitFrame(OM_SYNC, body);
}

void OnlineSession::SetExpectedSyncAck(uint32_t ply, const uint8_t positionId[32],
                                       const uint8_t historyDigest[32]) {
    haveExpectedSyncAck_ = true;
    syncAcked_ = false;
    expectedSyncAckPly_ = ply;
    memcpy(expectedSyncAckId_, positionId, 32);
    memcpy(expectedSyncAckHist_, historyDigest, 32);
}

bool OnlineSession::SendSyncAck(uint32_t ply, const uint8_t positionId[32],
                                const uint8_t historyDigest[32]) {
    std::vector<uint8_t> body;
    Put32(body, ply);
    PutRaw(body, positionId, 32);
    PutRaw(body, historyDigest, 32);
    bool ok = EmitFrame(OM_SYNC_ACK, body);
    if (ok) {
        awaitingSync_ = false;
        if (havePendingSync_) {  // commit the snapshot's fields
            drawOfferFrom_ = pendingSyncDraw_;
            gameOver_ = pendingSyncTerminal_;
            havePendingSync_ = false;
        }
    }
    return ok;
}

void OnlineSession::SendPing(uint32_t correlation) {
    pingCorr_ = correlation;
    pingOutstanding_ = true;
    std::vector<uint8_t> body;
    Put32(body, correlation);
    EmitFrame(OM_PING, body);
}

void OnlineSession::SendPong(uint32_t correlation) {
    std::vector<uint8_t> body;
    Put32(body, correlation);
    if (isHost_) {
        Put32(body, snapWhiteMs_);
        Put32(body, snapBlackMs_);
    }
    EmitFrame(OM_PONG, body);
}

void OnlineSession::SendBye(uint8_t reason) { Close(reason, true); }
