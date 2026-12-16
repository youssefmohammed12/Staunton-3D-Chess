// Staunton online - protocol test suite (Phase A).
// This file covers the crypto foundation against published vectors;
// the protocol state machine and adversarial cases join it as the
// proto layer lands. Standalone runner: online-work/run_online_tests.sh
#include "../online_crypto.h"
#include "../online_proto.h"
#include "../online_engine.h"
#include "../online_game.h"
#include "../Staunton.h"
#include "../online_net.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <chrono>
#include <utility>
#include <vector>
#ifndef _WIN32
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

// ---- inert doubles for engine.cpp's cross-module dependencies,
// the same set tests/engine_tests.cpp uses (the real versions live
// in main.cpp / pawn.cpp / ui_text.cpp and are covered by their own
// suites; this suite asserts protocol and engine-gluestate only).
Settings settings;
void Snd(int) {}
void PawnNoteMove(int, bool, bool) {}
void PawnNoteHintDisplayed() {}
void PawnNoteGameFinished() {}
void PawnNoteGameResigned(bool, int) {}
void PawnNoteQueenCapture(int, int) {}
void PawnRecorderImportBegin() {}
void PawnRecorderImportEnd(bool) {}
#ifndef _WIN32
// On Linux these two doubles satisfy engine.cpp's GLUT calls
// windowlessly. On Windows freeglut.lib exports the real symbols
// and a second definition fails the link, so the real ones are
// used there (the paths this suite exercises never call them).
void glutPostRedisplay() {}
static int g_testElapsedMs = 0;
int glutGet(int) { return g_testElapsedMs; }
#endif
const char* UiStringIn(UiStrId, int) { return ""; }
int UiCommittedLang() { return 0; }
string GameStatusDisplayIn(const GameStatus&, const GameEndState&, int) { return ""; }

static int g_checks = 0, g_failed = 0;

static std::vector<uint8_t> Hex(const char* s) {
    std::vector<uint8_t> v;
    auto nib = [](char ch) -> uint8_t {
        if (ch >= '0' && ch <= '9') return uint8_t(ch - '0');
        if (ch >= 'a' && ch <= 'f') return uint8_t(ch - 'a' + 10);
        return uint8_t(ch - 'A' + 10);
    };
    for (size_t i = 0; s[2 * i] && s[2 * i + 1]; i++)
        v.push_back(uint8_t((nib(s[2 * i]) << 4) | nib(s[2 * i + 1])));
    return v;
}

static void CheckHash(const char* name, const uint8_t* got, const char* wantHex) {
    g_checks++;
    std::vector<uint8_t> want = Hex(wantHex);
    if (want.size() != 32 || memcmp(got, want.data(), 32) != 0) {
        g_failed++;
        printf("FAIL %s\n  got  ", name);
        for (int i = 0; i < 32; i++) printf("%02x", got[i]);
        printf("\n  want %s\n", wantHex);
    }
}

static void CheckTrue(const char* name, bool cond) {
    g_checks++;
    if (!cond) { g_failed++; printf("FAIL %s\n", name); }
}

// Raw message bodies for the non-compliant-peer tests (sent via
// SendRawForTest, bypassing the send-side guards).
static void RawPut32(std::vector<uint8_t>& v, uint32_t x) {
    v.push_back(uint8_t(x >> 24)); v.push_back(uint8_t(x >> 16));
    v.push_back(uint8_t(x >> 8)); v.push_back(uint8_t(x));
}
static std::vector<uint8_t> RawCommitBody(int from, int to, int promo,
                                          uint32_t ply, const uint8_t* id,
                                          uint32_t wc, uint32_t bc) {
    std::vector<uint8_t> b;
    b.push_back(uint8_t(from)); b.push_back(uint8_t(to)); b.push_back(uint8_t(promo));
    RawPut32(b, ply);
    b.insert(b.end(), id, id + 32);
    RawPut32(b, wc); RawPut32(b, bc);
    return b;
}
static std::vector<uint8_t> RawProposeBody(int from, int to, int promo,
                                           uint32_t ply, const uint8_t* id) {
    std::vector<uint8_t> b;
    b.push_back(uint8_t(from)); b.push_back(uint8_t(to)); b.push_back(uint8_t(promo));
    RawPut32(b, ply);
    b.insert(b.end(), id, id + 32);
    return b;
}

// ---------------- protocol-core test scaffolding ----------------
static uint64_t g_rngState = 0x9E3779B97F4A7C15ull;
static bool TestRng(uint8_t* dst, size_t len) {
    for (size_t i = 0; i < len; i++) {
        g_rngState ^= g_rngState << 13;
        g_rngState ^= g_rngState >> 7;
        g_rngState ^= g_rngState << 17;
        dst[i] = uint8_t(g_rngState >> 32);
    }
    return true;
}

static bool HasKind(const std::vector<OnlineEvent>& evs, OnlineEventKind k) {
    for (auto& e : evs) if (e.kind == k) return true;
    return false;
}
static const OnlineEvent* FindKind(const std::vector<OnlineEvent>& evs, OnlineEventKind k) {
    for (auto& e : evs) if (e.kind == k) return &e;
    return nullptr;
}

// Shuttle outboxes between two sessions until both are empty.
static void Pump(OnlineSession& a, OnlineSession& b, uint64_t& nowMs) {
    for (int round = 0; round < 20; round++) {
        bool moved = false;
        std::vector<uint8_t> ab = a.TakeOutbox();
        if (!ab.empty()) { b.Feed(ab, nowMs); moved = true; }
        std::vector<uint8_t> ba = b.TakeOutbox();
        if (!ba.empty()) { a.Feed(ba, nowMs); moved = true; }
        nowMs += 50;
        if (!moved) break;
    }
}

struct Pair {
    OnlineSession host, joiner;
    uint8_t secret[32], sid[16];
    uint64_t now = 1000;
    Pair(const uint8_t* sec, const char* joinerName)
        : host(true, sec, DummySid(sec), TestRng, "Host"),
          joiner(false, sec, DummySid(sec), TestRng, joinerName) {
        memcpy(secret, sec, 32);
        memcpy(sid, DummySid(sec), 16);
    }
    static const uint8_t* DummySid(const uint8_t* sec) {
        static uint8_t s[16];
        for (int i = 0; i < 16; i++) s[i] = uint8_t(sec[i] ^ 0x5A);
        return s;
    }
    void Handshake() {
        host.BeginHost();
        joiner.BeginJoin();
        Pump(host, joiner, now);
        host.DrainEvents(); joiner.DrainEvents();
    }
};

static void ProtoTests() {
    uint8_t secret[32];
    for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);

    // --- name validation ---
    CheckTrue("name simple", OnlineValidateName("Youssef"));
    CheckTrue("name arabic", OnlineValidateName("\xd9\x8a\xd9\x88\xd8\xb3\xd9\x81"));  // يوسف
    CheckTrue("name 24 chars", OnlineValidateName(std::string(24, 'x')));
    CheckTrue("name 25 chars rejected", !OnlineValidateName(std::string(25, 'x')));
    CheckTrue("name empty rejected", !OnlineValidateName(""));
    CheckTrue("name newline rejected", !OnlineValidateName("a\nb"));
    CheckTrue("name bidi override rejected",
              !OnlineValidateName("a\xe2\x80\xae" "b"));  // U+202E inside
    CheckTrue("name bad utf8 rejected", !OnlineValidateName("a\xff" "b"));

    // --- position identifier sensitivity ---
    {
        int board[64] = {};
        board[60] = 6; board[4] = -6;  // kings
        uint8_t base[32], v[32];
        OnlinePositionId(board, true, 15, -1, 0, 0, base);
        OnlinePositionId(board, false, 15, -1, 0, 0, v);
        CheckTrue("posid side matters", memcmp(base, v, 32) != 0);
        OnlinePositionId(board, true, 14, -1, 0, 0, v);
        CheckTrue("posid castling matters", memcmp(base, v, 32) != 0);
        OnlinePositionId(board, true, 15, 20, 0, 0, v);
        CheckTrue("posid en-passant matters", memcmp(base, v, 32) != 0);
        OnlinePositionId(board, true, 15, -1, 0, 2, v);
        CheckTrue("posid ply matters", memcmp(base, v, 32) != 0);
        OnlinePositionId(board, true, 15, -1, 0, 0, v);
        CheckTrue("posid deterministic", memcmp(base, v, 32) == 0);
    }

    // --- handshake: happy path ---
    {
        Pair p(secret, "Youssef");
        p.host.BeginHost();
        p.joiner.BeginJoin();
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        auto jev = p.joiner.DrainEvents();
        CheckTrue("hs host authenticated", HasKind(hev, OnlineEventKind::Authenticated));
        CheckTrue("hs joiner authenticated", HasKind(jev, OnlineEventKind::Authenticated));
        const OnlineEvent* a = FindKind(hev, OnlineEventKind::Authenticated);
        CheckTrue("hs joiner name arrived", a && a->peerName == "Youssef");
        CheckTrue("hs fresh-join ply marker", a && a->peerLastPly == 0xFFFFFFFFu);
    }

    // --- handshake: wrong secret ---
    {
        uint8_t wrong[32]; memcpy(wrong, secret, 32); wrong[0] ^= 1;
        OnlineSession host(true, secret, Pair::DummySid(secret), TestRng, "Host");
        OnlineSession joiner(false, wrong, Pair::DummySid(secret), TestRng, "Mallory");
        uint64_t now = 1000;
        host.BeginHost(); joiner.BeginJoin();
        Pump(host, joiner, now);
        auto hev = host.DrainEvents();
        CheckTrue("wrong secret: host AuthFailed", HasKind(hev, OnlineEventKind::AuthFailed));
        CheckTrue("wrong secret: host not authenticated", !host.IsAuthenticated());
        CheckTrue("wrong secret: joiner not authenticated", !joiner.IsAuthenticated());
    }

    // --- handshake: replayed proof from a previous connection ---
    {
        // connection 1: capture the joiner's proof frame
        OnlineSession h1(true, secret, Pair::DummySid(secret), TestRng, "Host");
        OnlineSession j1(false, secret, Pair::DummySid(secret), TestRng, "Youssef");
        uint64_t now = 1000;
        h1.BeginHost(); j1.BeginJoin();
        std::vector<uint8_t> challenge = h1.TakeOutbox();
        j1.Feed(challenge, now);
        std::vector<uint8_t> proofFrame = j1.TakeOutbox();
        // connection 2: fresh host session (fresh host nonce); replay
        OnlineSession h2(true, secret, Pair::DummySid(secret), TestRng, "Host");
        h2.BeginHost();
        h2.TakeOutbox();  // discard the new challenge
        h2.Feed(proofFrame, now);
        auto hev = h2.DrainEvents();
        CheckTrue("replayed proof rejected", HasKind(hev, OnlineEventKind::AuthFailed));
        CheckTrue("replayed proof: not authenticated", !h2.IsAuthenticated());
    }

    // --- full game flow: start, propose, commit, stale propose ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32], id1[32];
        OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("start received", HasKind(jev, OnlineEventKind::StartReceived));
        p.joiner.SetAuthoritativeState(0, id0);
        p.joiner.SendStartAck(0, id0);
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("start acked", HasKind(hev, OnlineEventKind::StartAcked));
        // joiner proposes e2e4 (52 -> 36)
        p.joiner.SendPropose(52, 36, 0, 0, id0);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        const OnlineEvent* pr = FindKind(hev, OnlineEventKind::ProposeReceived);
        CheckTrue("propose received", pr && pr->from == 52 && pr->to == 36);
        board[36] = board[52]; board[52] = 0;
        OnlinePositionId(board, false, 15, -1, 0, 1, id1);
        p.host.SendCommit(52, 36, 0, 1, id1, 599000, 600000);
        p.host.SetAuthoritativeState(1, id1);
        Pump(p.host, p.joiner, p.now);
        jev = p.joiner.DrainEvents();
        const OnlineEvent* mc = FindKind(jev, OnlineEventKind::MoveCommitted);
        CheckTrue("commit received", mc && mc->ply == 1 && memcmp(mc->positionId, id1, 32) == 0);
        // stale propose (old ply/id) -> MOVE_REJECT with authoritative state
        p.joiner.SendPropose(50, 34, 0, 0, id0);
        Pump(p.host, p.joiner, p.now);
        jev = p.joiner.DrainEvents();
        const OnlineEvent* mr = FindKind(jev, OnlineEventKind::MoveRejected);
        CheckTrue("stale propose rejected", mr && mr->ply == 1 &&
                  mr->rejectReason == OR_STATE_MISMATCH &&
                  memcmp(mr->positionId, id1, 32) == 0);
        // a second consecutive commit must also land: the first
        // commit advances the joiner's authoritative registration
        // (regression: the two-process match test found the ply
        // gate rejecting every commit after the first)
        {
            int board2[64];
            memcpy(board2, board, sizeof board2);
            board2[27] = board2[11]; board2[11] = 0;
            uint8_t id2[32];
            OnlinePositionId(board2, true, 15, -1, 0, 2, id2);
            p.host.SendCommit(11, 27, 0, 2, id2, 599000, 599000);
            p.host.SetAuthoritativeState(2, id2);
            Pump(p.host, p.joiner, p.now);
            auto jev2 = p.joiner.DrainEvents();
            const OnlineEvent* mc2 = FindKind(jev2, OnlineEventKind::MoveCommitted);
            CheckTrue("second consecutive commit received",
                      mc2 && mc2->ply == 2 && !HasKind(jev2, OnlineEventKind::Violation));
        }
    }

    // --- tampered commit: one flipped body byte kills the session ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32]; OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SendStartAck(0, id0);  // the host may only commit
        Pump(p.host, p.joiner, p.now);  // once the ack has landed
        p.host.DrainEvents();
        p.host.SendCommit(52, 36, 0, 1, id0, 1, 1);
        std::vector<uint8_t> frame = p.host.TakeOutbox();
        frame[10] ^= 0x01;  // inside the payload body
        bool alive = p.joiner.Feed(frame, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("tampered commit: no MoveCommitted", !HasKind(jev, OnlineEventKind::MoveCommitted));
        CheckTrue("tampered commit: session closed", !alive && p.joiner.IsClosed());
    }

    // --- replayed frame: second delivery breaks the sequence ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.host.SendPing(7);
        std::vector<uint8_t> frame = p.host.TakeOutbox();
        CheckTrue("ping first delivery ok", p.joiner.Feed(frame, p.now));
        p.joiner.TakeOutbox();  // drop the PONG
        CheckTrue("replayed frame closes session", !p.joiner.Feed(frame, p.now));
    }

    // --- skipped sequence ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.host.SendPing(1);
        std::vector<uint8_t> f1 = p.host.TakeOutbox();
        p.host.SendPing(2);
        std::vector<uint8_t> f2 = p.host.TakeOutbox();
        (void)f1;  // never delivered
        CheckTrue("skipped sequence closes session", !p.joiner.Feed(f2, p.now));
    }

    // --- forged-but-authenticated state violation: draw accept
    //     with no standing offer (valid MAC, invalid state) ---
    {
        Pair p(secret, "Youssef");
        // run the handshake manually to capture the wire material
        p.host.BeginHost();
        p.joiner.BeginJoin();
        std::vector<uint8_t> challenge = p.host.TakeOutbox();
        // challenge frame: len(4) type(1) stage(1) sid(16) hostNonce(32) ver(2)
        uint8_t hostNonce[32], sid[16];
        memcpy(sid, challenge.data() + 6, 16);
        memcpy(hostNonce, challenge.data() + 22, 32);
        p.joiner.Feed(challenge, p.now);
        std::vector<uint8_t> proof = p.joiner.TakeOutbox();
        // proof frame: len(4) type(1) stage(1) joinerNonce(32) ...
        uint8_t joinerNonce[32];
        memcpy(joinerNonce, proof.data() + 6, 32);
        p.host.Feed(proof, p.now);
        std::vector<uint8_t> finish = p.host.TakeOutbox();
        p.joiner.Feed(finish, p.now);
        p.host.DrainEvents(); p.joiner.DrainEvents();
        // derive the joiner->host key exactly as a real peer would
        uint8_t salt[64];
        memcpy(salt, hostNonce, 32); memcpy(salt + 32, joinerNonce, 32);
        uint8_t j2h[32];
        HkdfSha256(salt, 64, secret, 32, (const uint8_t*)"staunton-j2h", 12, j2h, 32);
        // forge DRAW_ACCEPT, seq 0, empty body, valid MAC
        std::vector<uint8_t> macIn;
        macIn.insert(macIn.end(), sid, sid + 16);
        macIn.push_back(0); macIn.push_back(0); macIn.push_back(0); macIn.push_back(0);  // seq
        macIn.push_back(OM_DRAW_ACCEPT);
        uint32_t payloadLen = 1 + 4 + 0 + 32;
        macIn.push_back(uint8_t(payloadLen >> 24)); macIn.push_back(uint8_t(payloadLen >> 16));
        macIn.push_back(uint8_t(payloadLen >> 8)); macIn.push_back(uint8_t(payloadLen));
        uint8_t mac[32];
        HmacSha256(j2h, 32, macIn.data(), macIn.size(), mac);
        std::vector<uint8_t> frame;
        frame.push_back(uint8_t(payloadLen >> 24)); frame.push_back(uint8_t(payloadLen >> 16));
        frame.push_back(uint8_t(payloadLen >> 8)); frame.push_back(uint8_t(payloadLen));
        frame.push_back(OM_DRAW_ACCEPT);
        frame.insert(frame.end(), {0, 0, 0, 0});
        frame.insert(frame.end(), mac, mac + 32);
        bool alive = p.host.Feed(frame, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("forged draw-accept: violation, not acceptance",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::DrawAccepted));
        CheckTrue("forged draw-accept: session survives, game live",
                  alive && !p.host.IsClosed() && !p.host.IsGameOver());
    }

    // --- draw flow + post-game-over propose ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32]; OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SetAuthoritativeState(0, id0);
        p.joiner.SendStartAck(0, id0);
        Pump(p.host, p.joiner, p.now);
        p.host.DrainEvents();
        p.host.SendDrawOffer();
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("draw offered", HasKind(jev, OnlineEventKind::DrawOffered));
        p.joiner.SendDrawAccept();
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("draw accepted ends game", HasKind(hev, OnlineEventKind::DrawAccepted) &&
                  p.host.IsGameOver());
        p.joiner.SendPropose(52, 36, 0, 0, id0);
        Pump(p.host, p.joiner, p.now);
        jev = p.joiner.DrainEvents();
        const OnlineEvent* mr = FindKind(jev, OnlineEventKind::MoveRejected);
        CheckTrue("post-game-over propose rejected", mr && mr->rejectReason == OR_GAME_OVER);
    }

    // --- SYNC round trip ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        std::vector<uint8_t> moves = {52, 36, 0, 12, 28, 0};
        uint8_t idS[32]; for (int i = 0; i < 32; i++) idS[i] = uint8_t(i);
        p.host.SendSync(moves, 500000, 510000, true, 0, 0, 2, idS);
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        const OnlineEvent* sy = FindKind(jev, OnlineEventKind::SyncReceived);
        CheckTrue("sync received intact", sy && sy->syncMoves == moves &&
                  sy->ply == 2 && sy->whiteClockMs == 500000 &&
                  memcmp(sy->positionId, idS, 32) == 0);
        uint8_t histD[32]; for (int i = 0; i < 32; i++) histD[i] = uint8_t(0x40 + i);
        p.host.SetExpectedSyncAck(2, idS, histD);
        p.joiner.SendSyncAck(2, idS, histD);
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("sync acked", HasKind(hev, OnlineEventKind::SyncAcked));
    }

    // --- malformed length prefix closes before allocation ---
    {
        Pair p(secret, "Youssef");
        p.joiner.BeginJoin();
        std::vector<uint8_t> junk = {0xFF, 0xFF, 0xFF, 0xFF, 1, 2, 3};
        CheckTrue("huge length closes session", !p.joiner.Feed(junk, p.now));
    }

    // --- byte-by-byte feeding equals whole-buffer feeding ---
    {
        Pair p(secret, "Youssef");
        p.host.BeginHost();
        p.joiner.BeginJoin();
        std::vector<uint8_t> challenge = p.host.TakeOutbox();
        for (uint8_t byte : challenge) p.joiner.Feed(&byte, 1, p.now);
        std::vector<uint8_t> proof = p.joiner.TakeOutbox();
        for (uint8_t byte : proof) p.host.Feed(&byte, 1, p.now);
        std::vector<uint8_t> finish = p.host.TakeOutbox();
        for (uint8_t byte : finish) p.joiner.Feed(&byte, 1, p.now);
        CheckTrue("byte-by-byte handshake authenticates",
                  p.host.IsAuthenticated() && p.joiner.IsAuthenticated());
    }

    // --- rate limit: 31 messages inside one second closes ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        bool alive = true;
        for (int i = 0; i < 31 && alive; i++) {
            p.joiner.SendPing(uint32_t(i));
            std::vector<uint8_t> f = p.joiner.TakeOutbox();
            alive = p.host.Feed(f, 5000);  // frozen clock: all in-window
            p.host.TakeOutbox();
        }
        CheckTrue("rate limit closes the flooder", !alive && p.host.IsClosed());
    }
}

// ------------- Phase A review round: added coverage -------------
// Mirrors the spec's transcript construction so tests can forge
// handshake material the way a real (or malicious) peer would.
static void TestTranscript(std::vector<uint8_t>& out, const uint8_t sid[16],
                           const uint8_t hostNonce[32], const uint8_t joinerNonce[32]) {
    auto field = [&out](const uint8_t* p, size_t n) {
        out.push_back(uint8_t(n >> 8)); out.push_back(uint8_t(n));
        out.insert(out.end(), p, p + n);
    };
    const char* magic = "staunton-online-v1";
    field((const uint8_t*)magic, strlen(magic));
    field(sid, 16);
    field(hostNonce, 32);
    field(joinerNonce, 32);
    uint8_t ver[2] = {0, 1};
    field(ver, 2);
}
static void TestProof(const uint8_t secret[32], bool hostRole, const uint8_t sid[16],
                      const uint8_t hostNonce[32], const uint8_t joinerNonce[32],
                      uint8_t out[32]) {
    std::vector<uint8_t> msg;
    const char* label = hostRole ? "staunton-proof-H" : "staunton-proof-J";
    msg.insert(msg.end(), label, label + strlen(label));
    TestTranscript(msg, sid, hostNonce, joinerNonce);
    HmacSha256(secret, 32, msg.data(), msg.size(), out);
}
static std::vector<uint8_t> TestFrame(const std::vector<uint8_t>& payload) {
    std::vector<uint8_t> f;
    uint32_t n = uint32_t(payload.size());
    f.push_back(uint8_t(n >> 24)); f.push_back(uint8_t(n >> 16));
    f.push_back(uint8_t(n >> 8)); f.push_back(uint8_t(n));
    f.insert(f.end(), payload.begin(), payload.end());
    return f;
}

static void ProtoTests2() {
    uint8_t secret[32];
    for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);

    // --- position id: placement and halfmove sensitivity ---
    {
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t a[32], b[32];
        OnlinePositionId(board, true, 15, -1, 0, 0, a);
        board[52] = 1;
        OnlinePositionId(board, true, 15, -1, 0, 0, b);
        CheckTrue("posid placement matters", memcmp(a, b, 32) != 0);
        board[52] = 0;
        OnlinePositionId(board, true, 15, -1, 5, 0, b);
        CheckTrue("posid halfmove matters", memcmp(a, b, 32) != 0);
    }

    // --- HKDF RFC 5869 test case 3 (no salt, no info) ---
    {
        uint8_t ikm[22]; memset(ikm, 0x0b, sizeof ikm);
        uint8_t okm[42];
        CheckTrue("hkdf case3 runs", HkdfSha256(nullptr, 0, ikm, sizeof ikm,
                                                nullptr, 0, okm, sizeof okm));
        std::vector<uint8_t> want = Hex("8da4e775a563c18f715f802a063c5a31b8"
                                        "a11f5c5ee1879ec3454e5f3c738d2d9d2"
                                        "01395faa4b61a96c8");
        CheckTrue("hkdf rfc5869 case3 okm", want.size() == 42 && memcmp(okm, want.data(), 42) == 0);
    }

    // --- role reflection: the HOST-role proof is not a joiner proof ---
    {
        OnlineSession host(true, secret, Pair::DummySid(secret), TestRng, "Host");
        host.BeginHost();
        std::vector<uint8_t> challenge = host.TakeOutbox();
        uint8_t sid[16], hostNonce[32];
        memcpy(sid, challenge.data() + 6, 16);
        memcpy(hostNonce, challenge.data() + 22, 32);
        uint8_t joinerNonce[32]; memset(joinerNonce, 0x11, 32);
        uint8_t proofH[32];
        TestProof(secret, true, sid, hostNonce, joinerNonce, proofH);
        std::vector<uint8_t> payload;
        payload.push_back(OM_HELLO); payload.push_back(OH_PROOF);
        payload.insert(payload.end(), joinerNonce, joinerNonce + 32);
        payload.push_back(3);
        payload.insert(payload.end(), {'E', 'v', 'e'});
        payload.insert(payload.end(), {0xFF, 0xFF, 0xFF, 0xFF});
        payload.insert(payload.end(), proofH, proofH + 32);
        host.Feed(TestFrame(payload), 1000);
        auto hev = host.DrainEvents();
        CheckTrue("role reflection rejected", HasKind(hev, OnlineEventKind::AuthFailed) &&
                  !host.IsAuthenticated());
    }

    // --- nonce substitution: proof bound to the original nonce ---
    {
        OnlineSession host(true, secret, Pair::DummySid(secret), TestRng, "Host");
        OnlineSession joiner(false, secret, Pair::DummySid(secret), TestRng, "Youssef");
        uint64_t now = 1000;
        host.BeginHost(); joiner.BeginJoin();
        std::vector<uint8_t> challenge = host.TakeOutbox();
        joiner.Feed(challenge, now);
        std::vector<uint8_t> proof = joiner.TakeOutbox();
        proof[10] ^= 0x40;  // inside the joiner nonce field
        host.Feed(proof, now);
        auto hev = host.DrainEvents();
        CheckTrue("nonce substitution rejected", HasKind(hev, OnlineEventKind::AuthFailed));
    }

    // --- cross-session replay: another session's proof is worthless ---
    {
        OnlineSession hostA(true, secret, Pair::DummySid(secret), TestRng, "Host");
        OnlineSession joinerA(false, secret, Pair::DummySid(secret), TestRng, "Youssef");
        uint64_t now = 1000;
        hostA.BeginHost(); joinerA.BeginJoin();
        joinerA.Feed(hostA.TakeOutbox(), now);
        std::vector<uint8_t> proofA = joinerA.TakeOutbox();
        uint8_t secretB[32]; for (int i = 0; i < 32; i++) secretB[i] = uint8_t(0x50 + i);
        OnlineSession hostB(true, secretB, Pair::DummySid(secretB), TestRng, "Host");
        hostB.BeginHost();
        hostB.TakeOutbox();
        hostB.Feed(proofA, now);
        auto hev = hostB.DrainEvents();
        CheckTrue("cross-session proof rejected", HasKind(hev, OnlineEventKind::AuthFailed) &&
                  !hostB.IsAuthenticated());
    }

    // --- coalesced frames: two frames in one delivery ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32]; OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        p.host.SendPing(9);
        std::vector<uint8_t> both = p.host.TakeOutbox();  // START+PING in one buffer
        CheckTrue("coalesced feed accepted", p.joiner.Feed(both, p.now));
        auto jev = p.joiner.DrainEvents();
        CheckTrue("coalesced: start parsed", HasKind(jev, OnlineEventKind::StartReceived));
        CheckTrue("coalesced: ping answered", !p.joiner.TakeOutbox().empty());
    }

    // --- frame cap boundary: exactly 65,536 accepted, 65,537 closed ---
    {
        Pair p(secret, "Youssef");
        p.host.BeginHost();
        p.joiner.BeginJoin();
        std::vector<uint8_t> challenge = p.host.TakeOutbox();
        uint8_t hostNonce[32], sid[16];
        memcpy(sid, challenge.data() + 6, 16);
        memcpy(hostNonce, challenge.data() + 22, 32);
        p.joiner.Feed(challenge, p.now);
        std::vector<uint8_t> proof = p.joiner.TakeOutbox();
        uint8_t joinerNonce[32];
        memcpy(joinerNonce, proof.data() + 6, 32);
        p.host.Feed(proof, p.now);
        p.joiner.Feed(p.host.TakeOutbox(), p.now);
        p.host.DrainEvents(); p.joiner.DrainEvents();
        uint8_t salt[64];
        memcpy(salt, hostNonce, 32); memcpy(salt + 32, joinerNonce, 32);
        uint8_t h2j[32];
        HkdfSha256(salt, 64, secret, 32, (const uint8_t*)"staunton-h2j", 12, h2j, 32);
        auto forgePong = [&](uint32_t seq, uint32_t payloadLen) {
            uint32_t bodyLen = payloadLen - 37;
            std::vector<uint8_t> macIn;
            macIn.insert(macIn.end(), sid, sid + 16);
            macIn.push_back(uint8_t(seq >> 24)); macIn.push_back(uint8_t(seq >> 16));
            macIn.push_back(uint8_t(seq >> 8)); macIn.push_back(uint8_t(seq));
            macIn.push_back(OM_PONG);
            macIn.push_back(uint8_t(payloadLen >> 24)); macIn.push_back(uint8_t(payloadLen >> 16));
            macIn.push_back(uint8_t(payloadLen >> 8)); macIn.push_back(uint8_t(payloadLen));
            std::vector<uint8_t> zeros(bodyLen, 0);
            macIn.insert(macIn.end(), zeros.begin(), zeros.end());
            // MAC covers the body only up to its real bytes; rebuild properly:
            macIn.resize(16 + 4 + 1 + 4);
            macIn.insert(macIn.end(), zeros.begin(), zeros.end());
            uint8_t mac[32];
            HmacSha256(h2j, 32, macIn.data(), macIn.size(), mac);
            std::vector<uint8_t> payload;
            payload.push_back(OM_PONG);
            payload.push_back(uint8_t(seq >> 24)); payload.push_back(uint8_t(seq >> 16));
            payload.push_back(uint8_t(seq >> 8)); payload.push_back(uint8_t(seq));
            payload.insert(payload.end(), zeros.begin(), zeros.end());
            payload.insert(payload.end(), mac, mac + 32);
            return TestFrame(payload);
        };
        CheckTrue("frame at exactly 65,536 accepted", p.joiner.Feed(forgePong(0, 65536), p.now) &&
                  !p.joiner.IsClosed());
        CheckTrue("frame at 65,537 closes the session", !p.joiner.Feed(forgePong(1, 65537), p.now));
    }

    // --- pre-auth frame over the 4,096 cap closes immediately ---
    {
        OnlineSession host(true, secret, Pair::DummySid(secret), TestRng, "Host");
        std::vector<uint8_t> payload(4097, 0);
        payload[0] = OM_HELLO; payload[1] = OH_PROOF;
        CheckTrue("pre-auth 4,097-byte frame closed", !host.Feed(TestFrame(payload), 1000));
    }

    // --- name boundaries: 1 char; 24 four-byte chars = 96 bytes ---
    {
        CheckTrue("name 1 char", OnlineValidateName("x"));
        std::string emoji;
        for (int i = 0; i < 24; i++) emoji += "\xf0\x9f\x98\x80";  // U+1F600
        CheckTrue("name 24 emoji = 96 bytes accepted", emoji.size() == 96 &&
                  OnlineValidateName(emoji));
    }

    // --- engine: en-passant, underpromotion, check, mate, purity ---
    {
        GameState s{};
        s.b[60] = KING; s.b[4] = -KING; s.b[28] = PAWN; s.b[27] = -PAWN;
        s.wt = true; s.castling = 0; s.ep = 19; s.half = 0;
        CheckTrue("engine: en-passant legal", OnlineTryMove(s, 28, 19, 0));
        CheckTrue("engine: en-passant removes the pawn", s.b[19] == PAWN && s.b[27] == 0);
    }
    {
        const int promos[3] = {KNIGHT, BISHOP, ROOK};
        const char* names[3] = {"knight", "bishop", "rook"};
        for (int i = 0; i < 3; i++) {
            GameState s{};
            s.b[60] = KING; s.b[4] = -KING; s.b[8] = PAWN;
            s.wt = true; s.castling = 0; s.ep = -1; s.half = 0;
            char buf[64];
            snprintf(buf, sizeof buf, "engine: underpromote to %s", names[i]);
            CheckTrue(buf, OnlineTryMove(s, 8, 0, promos[i]) && s.b[0] == promos[i]);
        }
    }
    {
        GameState s{};
        s.b[63] = KING; s.b[4] = -KING; s.b[56] = ROOK;
        s.wt = true; s.castling = 0; s.ep = -1; s.half = 0;
        CheckTrue("engine: rook lift applies", OnlineTryMove(s, 56, 60, 0));
        CheckTrue("engine: the move gives check", InCheck(s, false));
    }
    {
        GameState s = InitialState();
        bool seq = OnlineTryMove(s, 53, 45, 0) && OnlineTryMove(s, 12, 28, 0) &&
                   OnlineTryMove(s, 54, 38, 0) && OnlineTryMove(s, 3, 39, 0);
        CheckTrue("engine: fool's mate sequence applies", seq);
        CheckTrue("engine: checkmate via normal handling",
                  seq && LegalMoves(s, true).empty() && InCheck(s, true));
    }
    {
        GameState s{};
        s.b[60] = KING; s.b[63] = ROOK; s.b[4] = -KING; s.b[27] = -PAWN;
        s.wt = true; s.castling = 9; s.ep = 20; s.half = 7; s.wc = 123.5f; s.bc = 456.25f;
        GameState before = s;
        bool moved = OnlineTryMove(s, 60, 40, 0);
        bool same = !moved && memcmp(s.b, before.b, sizeof s.b) == 0 &&
                    s.wt == before.wt && s.castling == before.castling &&
                    s.ep == before.ep && s.half == before.half &&
                    s.wc == before.wc && s.bc == before.bc;
        CheckTrue("engine: rejected move leaves EVERY field unchanged", same);
    }
    {
        // repetition history: the game's own pattern (push the
        // initial key, then the key after every move) rebuilt from
        // the bare move list must equal the live history, and the
        // initial position must occur three times after two
        // knight-shuffle cycles.
        const int mv[8][2] = {{62,45},{6,21},{45,62},{21,6},{62,45},{6,21},{45,62},{21,6}};
        GameState live = InitialState();
        std::vector<std::string> liveHist{PositionKey(live)};
        bool ok = true;
        for (auto& m : mv) { ok = OnlineTryMove(live, m[0], m[1], 0) && ok; liveHist.push_back(PositionKey(live)); }
        GameState rebuilt = InitialState();
        std::vector<std::string> rebuiltHist{PositionKey(rebuilt)};
        for (auto& m : mv) { OnlineTryMove(rebuilt, m[0], m[1], 0); rebuiltHist.push_back(PositionKey(rebuilt)); }
        CheckTrue("history: shuffle applies", ok);
        CheckTrue("history: SYNC move list rebuilds identical history", liveHist == rebuiltHist);
        int count = 0;
        for (auto& k : liveHist) if (k == liveHist[0]) count++;
        CheckTrue("history: initial position occurs 3 times", count == 3);
    }
}

// ------------- Phase A source-review round: corrections -------------
static void ProtoTests3() {
    uint8_t secret[32];
    for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);

    // --- HELLO metadata is authenticated: name tamper ---
    {
        OnlineSession host(true, secret, Pair::DummySid(secret), TestRng, "Host");
        OnlineSession joiner(false, secret, Pair::DummySid(secret), TestRng, "Youssef");
        uint64_t now = 1000;
        host.BeginHost(); joiner.BeginJoin();
        joiner.Feed(host.TakeOutbox(), now);
        std::vector<uint8_t> proof = joiner.TakeOutbox();
        proof[39] ^= 0x01;  // first name byte ('Y' in "Youssef")
        host.Feed(proof, now);
        auto hev = host.DrainEvents();
        CheckTrue("tampered name rejected", HasKind(hev, OnlineEventKind::AuthFailed) &&
                  !host.IsAuthenticated());
    }
    // --- HELLO metadata: last-known ply tamper ---
    {
        OnlineSession host(true, secret, Pair::DummySid(secret), TestRng, "Host");
        OnlineSession joiner(false, secret, Pair::DummySid(secret), TestRng, "Youssef");
        uint64_t now = 1000;
        host.BeginHost(); joiner.BeginJoin();
        joiner.Feed(host.TakeOutbox(), now);
        std::vector<uint8_t> proof = joiner.TakeOutbox();
        proof[46] ^= 0x01;  // first ply byte (name is 7 bytes: ply at 39+7)
        host.Feed(proof, now);
        auto hev = host.DrainEvents();
        CheckTrue("tampered ply rejected", HasKind(hev, OnlineEventKind::AuthFailed) &&
                  !host.IsAuthenticated());
    }
    // --- same secret, different session id: proof is worthless ---
    {
        OnlineSession hostA(true, secret, Pair::DummySid(secret), TestRng, "Host");
        OnlineSession joinerA(false, secret, Pair::DummySid(secret), TestRng, "Youssef");
        uint64_t now = 1000;
        hostA.BeginHost(); joinerA.BeginJoin();
        joinerA.Feed(hostA.TakeOutbox(), now);
        std::vector<uint8_t> proofA = joinerA.TakeOutbox();
        uint8_t sidB[16]; for (int i = 0; i < 16; i++) sidB[i] = uint8_t(0x77 + i);
        OnlineSession hostB(true, secret, sidB, TestRng, "Host");
        hostB.BeginHost();
        hostB.TakeOutbox();
        hostB.Feed(proofA, now);
        auto hev = hostB.DrainEvents();
        CheckTrue("same-secret other-session proof rejected",
                  HasKind(hev, OnlineEventKind::AuthFailed) && !hostB.IsAuthenticated());
    }
    // --- joiner with an invalid local name never gets on the wire ---
    {
        OnlineSession host(true, secret, Pair::DummySid(secret), TestRng, "Host");
        std::string longName(25, 'x');
        OnlineSession joiner(false, secret, Pair::DummySid(secret), TestRng, longName);
        uint64_t now = 1000;
        host.BeginHost(); joiner.BeginJoin();
        joiner.Feed(host.TakeOutbox(), now);
        auto jev = joiner.DrainEvents();
        CheckTrue("invalid local name: joiner refuses to prove",
                  HasKind(jev, OnlineEventKind::AuthFailed) && joiner.TakeOutbox().empty());
    }
    // --- START_ACK must match the expected state; duplicates rejected ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32], idWrong[32];
        OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        OnlinePositionId(board, false, 15, -1, 0, 0, idWrong);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SendStartAck(0, idWrong);
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("wrong START_ACK is a violation, not an ack",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::StartAcked));
        p.joiner.SendStartAck(0, id0);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("correct START_ACK accepted", HasKind(hev, OnlineEventKind::StartAcked));
        p.joiner.SendStartAck(0, id0);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("duplicate START_ACK is a violation",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::StartAcked));
    }
    // --- SYNC_ACK must match ply, id AND history digest ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        std::vector<uint8_t> moves = {52, 36, 0};
        uint8_t idS[32]; for (int i = 0; i < 32; i++) idS[i] = uint8_t(i);
        uint8_t histGood[32]; for (int i = 0; i < 32; i++) histGood[i] = uint8_t(0x40 + i);
        uint8_t histBad[32]; memcpy(histBad, histGood, 32); histBad[0] ^= 1;
        p.host.SendSync(moves, 500000, 510000, false, 0, 0, 1, idS);
        p.host.SetExpectedSyncAck(1, idS, histGood);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SendSyncAck(1, idS, histBad);
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("SYNC_ACK with wrong history digest is a violation",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::SyncAcked));
        p.joiner.SendSyncAck(1, idS, histGood);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("SYNC_ACK with correct digest accepted",
                  HasKind(hev, OnlineEventKind::SyncAcked));
    }
    // --- ACK payload matrix (Round 4): a correctly authenticated
    // acknowledgement with a wrong ply, wrong position id or wrong
    // history digest must not activate the host session, and
    // gameplay must stay blocked until the exact ack lands ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32];
        OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SendStartAck(7, id0);  // right id, wrong ply
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("START_ACK with wrong ply is a violation, not an ack",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::StartAcked));
        p.joiner.SendPropose(52, 36, 0, 0, id0);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("propose after a wrong START_ACK stays blocked",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::ProposeReceived));
        p.joiner.SendStartAck(0, id0);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("correct START_ACK after wrong ones accepted",
                  HasKind(hev, OnlineEventKind::StartAcked));
        p.host.SetAuthoritativeState(0, id0);
        p.joiner.SendPropose(52, 36, 0, 0, id0);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("propose flows once the exact ack landed",
                  HasKind(hev, OnlineEventKind::ProposeReceived));
    }
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        std::vector<uint8_t> moves = {52, 36, 0};
        uint8_t idS[32]; for (int i = 0; i < 32; i++) idS[i] = uint8_t(i);
        uint8_t idWrong[32]; memcpy(idWrong, idS, 32); idWrong[0] ^= 1;
        uint8_t histGood[32]; for (int i = 0; i < 32; i++) histGood[i] = uint8_t(0x40 + i);
        p.host.SendSync(moves, 500000, 510000, false, 0, 0, 1, idS);
        p.host.SetExpectedSyncAck(1, idS, histGood);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SendSyncAck(2, idS, histGood);  // wrong ply
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("SYNC_ACK with wrong ply is a violation, not an ack",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::SyncAcked));
        p.joiner.SendSyncAck(1, idWrong, histGood);  // wrong position id
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("SYNC_ACK with wrong position id is a violation",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::SyncAcked));
        // While the host still waits for the exact ack, a proposal
        // is blocked, not played. (The state-mismatch REJECT path
        // for a genuinely sync-pending host is covered by the
        // reconnect scenario in ProtoTests5; this synthetic host
        // never armed syncPending_, so the ack gate fires first.)
        p.joiner.SendPropose(52, 36, 0, 1, idS);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("propose before the exact SYNC_ACK is blocked, not played",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::ProposeReceived));
        p.joiner.SendSyncAck(1, idS, histGood);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("exact SYNC_ACK after wrong ones accepted",
                  HasKind(hev, OnlineEventKind::SyncAcked));
        p.joiner.SendSyncAck(1, idS, histGood);  // duplicate
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("duplicate SYNC_ACK is a violation",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::SyncAcked));
    }
    // --- pre-start game messages are violations ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.joiner.SendResign();
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("pre-start resign is a violation",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::Resigned) && !p.host.IsGameOver());
    }
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.joiner.SendDrawOffer();
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("pre-start draw offer is a violation",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::DrawOffered));
    }
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32]; OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SetAuthoritativeState(0, id0);
        p.joiner.SendPropose(52, 36, 0, 0, id0);
        std::vector<uint8_t> pf = p.joiner.TakeOutbox();
        p.host.Feed(pf, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("pre-start propose is a violation with no reply",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::ProposeReceived) &&
                  p.host.TakeOutbox().empty());
    }
    // --- MOVE_COMMIT for the wrong ply is a violation ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32]; OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SetAuthoritativeState(0, id0);
        p.host.SendRawForTest(OM_MOVE_COMMIT, RawCommitBody(52, 36, 0, 5, id0, 1, 1));  // ply 5, expected 1
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("commit with wrong ply is a violation",
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::MoveCommitted));
    }
    // --- forged START with an out-of-range time-control index ---
    {
        Pair p(secret, "Youssef");
        p.host.BeginHost();
        p.joiner.BeginJoin();
        std::vector<uint8_t> challenge = p.host.TakeOutbox();
        uint8_t hostNonce[32], sid[16];
        memcpy(sid, challenge.data() + 6, 16);
        memcpy(hostNonce, challenge.data() + 22, 32);
        p.joiner.Feed(challenge, p.now);
        std::vector<uint8_t> proof = p.joiner.TakeOutbox();
        uint8_t joinerNonce[32];
        memcpy(joinerNonce, proof.data() + 6, 32);
        p.host.Feed(proof, p.now);
        p.joiner.Feed(p.host.TakeOutbox(), p.now);
        p.host.DrainEvents(); p.joiner.DrainEvents();
        uint8_t salt[64];
        memcpy(salt, hostNonce, 32); memcpy(salt + 32, joinerNonce, 32);
        uint8_t h2j[32];
        HkdfSha256(salt, 64, secret, 32, (const uint8_t*)"staunton-h2j", 12, h2j, 32);
        // START body: colour(1) tc(9!) id(32) clocks(8) = 42 bytes
        std::vector<uint8_t> body(42, 0);
        body[0] = 0; body[1] = 9;
        uint32_t payloadLen = 1 + 4 + 42 + 32;
        std::vector<uint8_t> macIn;
        macIn.insert(macIn.end(), sid, sid + 16);
        macIn.insert(macIn.end(), {0, 0, 0, 0});
        macIn.push_back(OM_START);
        macIn.push_back(uint8_t(payloadLen >> 24)); macIn.push_back(uint8_t(payloadLen >> 16));
        macIn.push_back(uint8_t(payloadLen >> 8)); macIn.push_back(uint8_t(payloadLen));
        macIn.insert(macIn.end(), body.begin(), body.end());
        uint8_t mac[32];
        HmacSha256(h2j, 32, macIn.data(), macIn.size(), mac);
        std::vector<uint8_t> payload;
        payload.push_back(OM_START);
        payload.insert(payload.end(), {0, 0, 0, 0});
        payload.insert(payload.end(), body.begin(), body.end());
        payload.insert(payload.end(), mac, mac + 32);
        p.joiner.Feed(TestFrame(payload), p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("START with tc index 9 is a violation",
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::StartReceived));
    }
}

// ------------- Phase A source review, round 2 corrections -------------
static void ProtoTests4() {
    uint8_t secret[32];
    for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);

    // --- PONG carries the host clock snapshot to the joiner ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.host.SetClockSnapshot(450000, 460000);
        p.joiner.SendPing(42);
        Pump(p.host, p.joiner, p.now);
        p.host.DrainEvents();
        auto jev = p.joiner.DrainEvents();
        bool snapOk = false;
        for (auto& e : jev)
            if (e.kind == OnlineEventKind::ClockSnapshot)
                snapOk = e.correlation == 42 && e.whiteClockMs == 450000 &&
                         e.blackClockMs == 460000;
        CheckTrue("host PONG delivers a ClockSnapshot with both clocks", snapOk);
        // a second ping supersedes the first; the stale PONG is a violation
        p.joiner.SendPing(43);
        p.joiner.SendPing(44);
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        jev = p.joiner.DrainEvents();
        CheckTrue("stale-correlation PONG is a violation",
                  HasKind(jev, OnlineEventKind::Violation));
        (void)hev;
    }
    // --- propose before START_ACK is refused; after, accepted ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t id0[32]; OnlinePositionId(board, true, 15, -1, 0, 0, id0);
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.joiner.SetAuthoritativeState(0, id0);
        p.joiner.SendRawForTest(OM_MOVE_PROPOSE, RawProposeBody(52, 36, 0, 0, id0));  // no ack yet
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("propose before START_ACK is a violation",
                  HasKind(hev, OnlineEventKind::Violation) &&
                  !HasKind(hev, OnlineEventKind::ProposeReceived));
        p.joiner.SendStartAck(0, id0);
        Pump(p.host, p.joiner, p.now);
        p.host.DrainEvents();
        p.joiner.SendPropose(52, 36, 0, 0, id0);
        Pump(p.host, p.joiner, p.now);
        hev = p.host.DrainEvents();
        CheckTrue("propose after START_ACK accepted",
                  HasKind(hev, OnlineEventKind::ProposeReceived));
    }
    // --- reconnect: gameplay is gated until the SYNC cycle completes ---
    {
        uint8_t sid[16]; for (int i = 0; i < 16; i++) sid[i] = uint8_t(0x30 + i);
        int board[64] = {}; board[60] = 6; board[4] = -6;
        uint8_t idX[32]; OnlinePositionId(board, false, 15, -1, 0, 5, idX);
        uint8_t hist[32]; for (int i = 0; i < 32; i++) hist[i] = uint8_t(0x40 + i);
        OnlineSession host(true, secret, sid, TestRng, "Host");
        host.SetAuthoritativeState(5, idX);
        OnlineSession joiner(false, secret, sid, TestRng, "Youssef");
        joiner.SetLastKnownPly(5);
        uint64_t now = 1000;
        host.BeginHost(); joiner.BeginJoin();
        joiner.Feed(host.TakeOutbox(), now);
        host.Feed(joiner.TakeOutbox(), now);
        joiner.Feed(host.TakeOutbox(), now);
        host.DrainEvents(); joiner.DrainEvents();
        std::vector<uint8_t> moves = {52, 36, 0, 12, 28, 0};
        host.SendSync(moves, 500000, 510000, false, 0, 0, 5, idX);
        host.SetExpectedSyncAck(5, idX, hist);
        joiner.Feed(host.TakeOutbox(), now);
        auto jev = joiner.DrainEvents();
        CheckTrue("rejoiner receives SYNC", HasKind(jev, OnlineEventKind::SyncReceived));
        joiner.SendResign();  // SYNC parsed but not yet acked: the
                              // round-3 lifecycle keeps the joiner
                              // blocked, so its own send is suppressed
                              // and the host sees nothing at all
        std::vector<uint8_t> early = joiner.TakeOutbox();
        host.Feed(early, now);
        auto hev = host.DrainEvents();
        CheckTrue("resign before SYNC_ACK never leaves the joiner",
                  early.empty() &&
                  !HasKind(hev, OnlineEventKind::Resigned) && !host.IsGameOver());
        joiner.SendSyncAck(5, idX, hist);
        host.Feed(joiner.TakeOutbox(), now);
        hev = host.DrainEvents();
        CheckTrue("SYNC_ACK completes the cycle", HasKind(hev, OnlineEventKind::SyncAcked));
        joiner.SendResign();
        host.Feed(joiner.TakeOutbox(), now);
        hev = host.DrainEvents();
        CheckTrue("resign after SYNC_ACK accepted", HasKind(hev, OnlineEventKind::Resigned));
    }
    // --- a host PONG with a joiner-shaped (short) body is malformed ---
    {
        Pair p(secret, "Youssef");
        p.host.BeginHost();
        p.joiner.BeginJoin();
        std::vector<uint8_t> challenge = p.host.TakeOutbox();
        uint8_t hostNonce[32], sid[16];
        memcpy(sid, challenge.data() + 6, 16);
        memcpy(hostNonce, challenge.data() + 22, 32);
        p.joiner.Feed(challenge, p.now);
        std::vector<uint8_t> proof = p.joiner.TakeOutbox();
        uint8_t joinerNonce[32];
        memcpy(joinerNonce, proof.data() + 6, 32);
        p.host.Feed(proof, p.now);
        p.joiner.Feed(p.host.TakeOutbox(), p.now);
        p.host.DrainEvents(); p.joiner.DrainEvents();
        uint8_t salt[64];
        memcpy(salt, hostNonce, 32); memcpy(salt + 32, joinerNonce, 32);
        uint8_t h2j[32];
        HkdfSha256(salt, 64, secret, 32, (const uint8_t*)"staunton-h2j", 12, h2j, 32);
        std::vector<uint8_t> body = {0, 0, 0, 42};  // correlation only, no clocks
        uint32_t payloadLen = 1 + 4 + 4 + 32;
        std::vector<uint8_t> macIn;
        macIn.insert(macIn.end(), sid, sid + 16);
        macIn.insert(macIn.end(), {0, 0, 0, 0});
        macIn.push_back(OM_PONG);
        macIn.push_back(uint8_t(payloadLen >> 24)); macIn.push_back(uint8_t(payloadLen >> 16));
        macIn.push_back(uint8_t(payloadLen >> 8)); macIn.push_back(uint8_t(payloadLen));
        macIn.insert(macIn.end(), body.begin(), body.end());
        uint8_t mac[32];
        HmacSha256(h2j, 32, macIn.data(), macIn.size(), mac);
        std::vector<uint8_t> payload;
        payload.push_back(OM_PONG);
        payload.insert(payload.end(), {0, 0, 0, 0});
        payload.insert(payload.end(), body.begin(), body.end());
        payload.insert(payload.end(), mac, mac + 32);
        p.joiner.Feed(TestFrame(payload), p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("short host PONG is a violation, no snapshot",
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::ClockSnapshot));
    }
    // --- one oversized span: frames processed incrementally, then close ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.joiner.SendPing(1);
        p.joiner.SendPing(2);
        std::vector<uint8_t> span = p.joiner.TakeOutbox();
        span.insert(span.end(), 100000, 0xFF);  // junk tail in the same span
        bool alive = p.host.Feed(span, p.now);
        std::vector<uint8_t> out = p.host.TakeOutbox();
        int frames = 0;
        for (size_t i = 0; i + 4 <= out.size();) {
            uint32_t l = (uint32_t(out[i]) << 24) | (uint32_t(out[i + 1]) << 16) |
                         (uint32_t(out[i + 2]) << 8) | uint32_t(out[i + 3]);
            i += 4 + l;
            frames++;
            if (i > out.size()) { frames = -1; break; }
        }
        CheckTrue("oversized span: both PINGs answered before the junk closes",
                  !alive && p.host.IsClosed() && frames == 2);
    }
}


static void ProtoTests5() {
    uint8_t secret[32];
    for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);
    int board0[64] = {}; board0[60] = 6; board0[4] = -6;
    uint8_t id0[32]; OnlinePositionId(board0, true, 15, -1, 0, 0, id0);
    int board1[64] = {}; board1[60] = 6; board1[4] = -6; board1[36] = 1;
    uint8_t id1[32]; OnlinePositionId(board1, false, 15, -1, 0, 1, id1);

    // --- START parsed but not yet acked: gameplay is blocked ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: start received", HasKind(jev, OnlineEventKind::StartReceived));
        p.host.SendRawForTest(OM_RESIGN, {});
        Pump(p.host, p.joiner, p.now);
        jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: resign before START_ACK rejected",
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::Resigned));
    }
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        p.host.SendRawForTest(OM_MOVE_COMMIT, RawCommitBody(52, 36, 0, 1, id1, 599000, 600000));
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: commit before START_ACK rejected",
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::MoveCommitted));
    }
    // --- the same pair of frames in ONE coalesced Feed ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        p.host.SendRawForTest(OM_RESIGN, {});
        std::vector<uint8_t> both = p.host.TakeOutbox();
        CheckTrue("ack-gate: coalesced feed accepted", p.joiner.Feed(both, p.now));
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: coalesced START+RESIGN blocked",
                  HasKind(jev, OnlineEventKind::StartReceived) &&
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::Resigned));
    }
    // --- after START_ACK the joiner is live ---
    {
        Pair p(secret, "Youssef");
        p.Handshake();
        p.host.SetAuthoritativeState(0, id0);
        p.host.SendStart(true, 1, id0, 600000, 600000);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
        CheckTrue("ack-gate: SendStartAck succeeds", p.joiner.SendStartAck(0, id0));
        Pump(p.host, p.joiner, p.now);
        p.host.DrainEvents();
        p.host.SendResign();
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: resign after START_ACK lands",
                  HasKind(jev, OnlineEventKind::Resigned) &&
                  !HasKind(jev, OnlineEventKind::Violation));
    }

    // --- SYNC parsed but not yet acked: gameplay stays blocked ---
    auto rejoinPair = [&](Pair& p) {
        p.joiner.SetLastKnownPly(2);
        p.host.BeginHost();
        p.joiner.BeginJoin();
        Pump(p.host, p.joiner, p.now);
        p.host.DrainEvents(); p.joiner.DrainEvents();
    };
    auto sendSync = [&](Pair& p, const uint8_t* hist) {
        std::vector<uint8_t> moves = {52, 36, 0, 11, 27, 0};
        p.host.SetExpectedSyncAck(2, id1, hist);
        p.host.SendSync(moves, 599000, 599000, true, 0, 0, 2, id1);
        Pump(p.host, p.joiner, p.now);
        p.joiner.DrainEvents();
    };
    uint8_t hist[32] = {};
    {
        Pair p(secret, "Youssef");
        rejoinPair(p);
        sendSync(p, hist);
        p.host.SendRawForTest(OM_RESIGN, {});
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: resign before SYNC_ACK rejected",
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::Resigned));
    }
    {
        Pair p(secret, "Youssef");
        rejoinPair(p);
        sendSync(p, hist);
        uint8_t id3[32]; OnlinePositionId(board1, true, 15, -1, 0, 3, id3);
        p.host.SendRawForTest(OM_MOVE_COMMIT, RawCommitBody(62, 45, 0, 3, id3, 598000, 599000));
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: commit before SYNC_ACK rejected",
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::MoveCommitted));
    }
    {
        Pair p(secret, "Youssef");
        rejoinPair(p);
        std::vector<uint8_t> moves = {52, 36, 0, 11, 27, 0};
        p.host.SetExpectedSyncAck(2, id1, hist);
        p.host.SendSync(moves, 599000, 599000, true, 0, 0, 2, id1);
        p.host.SendRawForTest(OM_RESIGN, {});
        std::vector<uint8_t> both = p.host.TakeOutbox();
        CheckTrue("ack-gate: coalesced sync feed accepted", p.joiner.Feed(both, p.now));
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: coalesced SYNC+RESIGN blocked",
                  HasKind(jev, OnlineEventKind::SyncReceived) &&
                  HasKind(jev, OnlineEventKind::Violation) &&
                  !HasKind(jev, OnlineEventKind::Resigned));
    }
    // --- after SYNC_ACK the joiner is live again ---
    {
        Pair p(secret, "Youssef");
        rejoinPair(p);
        sendSync(p, hist);
        CheckTrue("ack-gate: SendSyncAck succeeds", p.joiner.SendSyncAck(2, id1, hist));
        Pump(p.host, p.joiner, p.now);
        auto hev = p.host.DrainEvents();
        CheckTrue("ack-gate: host saw SYNC_ACK", HasKind(hev, OnlineEventKind::SyncAcked));
        p.host.SendResign();
        Pump(p.host, p.joiner, p.now);
        auto jev = p.joiner.DrainEvents();
        CheckTrue("ack-gate: resign after SYNC_ACK lands",
                  HasKind(jev, OnlineEventKind::Resigned) &&
                  !HasKind(jev, OnlineEventKind::Violation));
    }
}

int main(int, char**) {
    uint8_t out[32];

    // --- SHA-256, FIPS 180-4 examples ---
    Sha256((const uint8_t*)"", 0, out);
    CheckHash("sha256 empty", out,
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    Sha256((const uint8_t*)"abc", 3, out);
    CheckHash("sha256 abc", out,
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const char* m56 = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
    Sha256((const uint8_t*)m56, strlen(m56), out);
    CheckHash("sha256 56-byte", out,
              "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    // streaming in odd-sized chunks must match one-shot
    {
        Sha256Ctx c; Sha256Init(c);
        const uint8_t* p = (const uint8_t*)m56;
        size_t left = strlen(m56);
        while (left) { size_t t = left > 7 ? 7 : left; Sha256Update(c, p, t); p += t; left -= t; }
        uint8_t out2[32]; Sha256Final(c, out2);
        CheckTrue("sha256 streaming == one-shot", memcmp(out, out2, 32) == 0);
    }
    // long input: 1,000,000 x 'a' (the FIPS example)
    {
        Sha256Ctx c; Sha256Init(c);
        uint8_t chunk[1000]; memset(chunk, 'a', sizeof chunk);
        for (int i = 0; i < 1000; i++) Sha256Update(c, chunk, sizeof chunk);
        Sha256Final(c, out);
        CheckHash("sha256 million a", out,
                  "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    }

    // --- HMAC-SHA-256, RFC 4231 ---
    {
        uint8_t key[20]; memset(key, 0x0b, sizeof key);
        HmacSha256(key, sizeof key, (const uint8_t*)"Hi There", 8, out);
        CheckHash("hmac rfc4231 case1", out,
                  "b0344c61d8db38535ca8afceaf0bf12b881dc200c9833da726e9376c2e32cff7");
    }
    {
        const char* data = "what do ya want for nothing?";
        HmacSha256((const uint8_t*)"Jefe", 4, (const uint8_t*)data, strlen(data), out);
        CheckHash("hmac rfc4231 case2", out,
                  "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    }
    {
        uint8_t key[131]; memset(key, 0xaa, sizeof key);
        const char* data = "Test Using Larger Than Block-Size Key - Hash Key First";
        HmacSha256(key, sizeof key, (const uint8_t*)data, strlen(data), out);
        CheckHash("hmac rfc4231 case6 (key > block)", out,
                  "60e431591ee0b67f0d8a26aacbf5b77f8e0bc6213728c5140546040f0ee37f54");
    }

    // --- HKDF-SHA-256, RFC 5869 test case 1 ---
    {
        uint8_t ikm[22]; memset(ikm, 0x0b, sizeof ikm);
        uint8_t salt[13]; for (int i = 0; i < 13; i++) salt[i] = uint8_t(i);
        uint8_t info[10]; for (int i = 0; i < 10; i++) info[i] = uint8_t(0xf0 + i);
        uint8_t okm[42];
        CheckTrue("hkdf case1 runs", HkdfSha256(salt, sizeof salt, ikm, sizeof ikm,
                                                info, sizeof info, okm, sizeof okm));
        std::vector<uint8_t> want = Hex("3cb25f25faacd57a90434f64d0362f2a"
                                        "2d2d0a90cf1a5a4c5db02d56ecc4c5bf"
                                        "34007208d5b887185865");
        CheckTrue("hkdf rfc5869 case1 okm", want.size() == 42 && memcmp(okm, want.data(), 42) == 0);
        uint8_t big[255 * 32 + 1];
        CheckTrue("hkdf oversize rejected", !HkdfSha256(salt, sizeof salt, ikm, sizeof ikm,
                                                        info, sizeof info, big, sizeof big));
    }

    // --- constant-time equality helper semantics ---
    {
        uint8_t a[4] = {1, 2, 3, 4}, b[4] = {1, 2, 3, 4}, c[4] = {1, 2, 3, 5};
        CheckTrue("cryptoEqual same", CryptoEqual(a, b, 4));
        CheckTrue("cryptoEqual diff", !CryptoEqual(a, c, 4));
    }

    // ================= protocol core =================
    ProtoTests();
    ProtoTests2();
    ProtoTests3();
    ProtoTests4();
    ProtoTests5();

    // ================= engine glue =================
    {
        GameState s = InitialState();
        std::vector<std::string> hist{PositionKey(s)};
        uint8_t idInit[32], idAfter[32];
        CheckTrue("engine: state id computes", OnlineStateId(s, 0, hist, idInit));
        CheckTrue("engine: e2e4 legal", OnlineTryMove(s, 52, 36, 0));
        hist.push_back(PositionKey(s));
        OnlineStateId(s, 1, hist, idAfter);
        CheckTrue("engine: state advanced", memcmp(idInit, idAfter, 32) != 0);
        // the glue id is the protocol fingerprint combined with
        // the history digest - recompute it by hand and compare
        uint8_t base[32], hd[32], both[64], manual[32];
        OnlinePositionId(s.b, s.wt, s.castling, s.ep, s.half, 1, base);
        OnlineHistoryDigest(hist, hd);
        memcpy(both, base, 32); memcpy(both + 32, hd, 32);
        Sha256(both, 64, manual);
        CheckTrue("engine: glue id == fingerprint + history digest",
                  memcmp(idAfter, manual, 32) == 0);
        // the same board with a different repetition history is a
        // DIFFERENT state identity (the review's core scenario)
        std::vector<std::string> hist3{hist[0], hist[1], hist[0], hist[1], hist[0]};
        uint8_t idHist3[32];
        OnlineStateId(s, 1, hist3, idHist3);
        CheckTrue("engine: repetition history separates identities",
                  memcmp(idAfter, idHist3, 32) != 0);
        uint8_t hd2[32];
        OnlineHistoryDigest(hist, hd2);
        CheckTrue("engine: history digest deterministic", memcmp(hd, hd2, 32) == 0);
        std::vector<std::string> huge{std::string(70000, 'k')};
        uint8_t hdBig[32];
        CheckTrue("engine: oversized history key refused",
                  !OnlineHistoryDigest(huge, hdBig));
    }
    {
        GameState s = InitialState();
        std::vector<std::string> hist0{PositionKey(s)};
        uint8_t before[32], after[32];
        OnlineStateId(s, 0, hist0, before);
        CheckTrue("engine: e2e5 illegal", !OnlineTryMove(s, 52, 28, 0));
        CheckTrue("engine: black move on white turn illegal", !OnlineTryMove(s, 12, 28, 0));
        CheckTrue("engine: blocked bishop illegal", !OnlineTryMove(s, 61, 34, 0));
        OnlineStateId(s, 0, hist0, after);
        CheckTrue("engine: failed tries leave state untouched",
                  memcmp(before, after, 32) == 0);
    }
    {
        // promotion: white pawn on a7, kings tucked away
        GameState s{};
        s.b[60] = KING; s.b[4] = -KING; s.b[8] = PAWN;
        s.wt = true; s.castling = 0; s.ep = -1; s.half = 0;
        CheckTrue("engine: promotion needs a piece choice", !OnlineTryMove(s, 8, 0, 0));
        CheckTrue("engine: promote to queen", OnlineTryMove(s, 8, 0, QUEEN));
        CheckTrue("engine: queen on a8", s.b[0] == QUEEN);
    }
    {
        // castling: cleared kingside, rights intact
        GameState s{};
        s.b[60] = KING; s.b[63] = ROOK; s.b[4] = -KING;
        s.wt = true; s.castling = 1; s.ep = -1; s.half = 0;
        Move applied;
        CheckTrue("engine: castle kingside legal", OnlineTryMove(s, 60, 62, 0, &applied));
        CheckTrue("engine: castle flags + rook placed",
                  applied.isCastleK && s.b[62] == KING && s.b[61] == ROOK && s.b[63] == 0);
    }

    {
        // Round 6 (Packet 8 review): the manual-address status
        // decision and the UPnP specific-entry parser - the two
        // pure pieces of the router/address corrections.
        using S = OnlineStatus;
        CheckTrue("r6: private manual address warns",
                  OnlineManualAddrStatus(true, true, true) == S::CgnatWarning);
        CheckTrue("r6: private manual address warns even unmapped",
                  OnlineManualAddrStatus(true, false, false) == S::CgnatWarning);
        CheckTrue("r6: public manual + agreeing mapping is ready",
                  OnlineManualAddrStatus(false, true, true) == S::HostingWait);
        CheckTrue("r6: public manual + different mapping warns mismatch",
                  OnlineManualAddrStatus(false, true, false) == S::AddrMismatch);
        CheckTrue("r6: public manual + no mapping is manual-forward",
                  OnlineManualAddrStatus(false, false, false) == S::ManualForward);
        const char* kEntry =
            "<u:GetSpecificPortMappingEntryResponse "
            "xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\">"
            "<NewInternalPort>51820</NewInternalPort>"
            "<NewInternalClient>192.168.1.50</NewInternalClient>"
            "<NewPortMappingDescription>Staunton-a1b2c3d4</NewPortMappingDescription>"
            "<NewEnabled>1</NewEnabled></u:GetSpecificPortMappingEntryResponse>";
        std::string client, desc;
        int port = 0;
        CheckTrue("r6: specific entry parses",
                  upnp::ParseSpecificMappingEntry(kEntry, client, port, desc));
        CheckTrue("r6: specific entry values",
                  client == "192.168.1.50" && port == 51820 &&
                  desc == "Staunton-a1b2c3d4");
        CheckTrue("r6: fault body does not parse as an entry",
                  !upnp::ParseSpecificMappingEntry(
                      "<s:Fault><faultstring>UPnPError</faultstring></s:Fault>",
                      client, port, desc));
    }
    {
        // Round 7 (Packet 9 review): the UPnP query has three
        // outcomes, and only a recognised 714 fault may claim
        // NotFound; the address classifier excludes every
        // special-purpose range.
        using Q = upnp::MappingQuery;
        std::string client, desc;
        int port = 0;
        const char* kEntry =
            "<NewInternalPort>51820</NewInternalPort>"
            "<NewInternalClient>192.168.1.50</NewInternalClient>"
            "<NewPortMappingDescription>Staunton-a1b2c3d4</NewPortMappingDescription>";
        CheckTrue("r7: answered 200 with entry is Found",
                  upnp::ClassifySpecificEntry(true, true, 0, kEntry,
                                              client, port, desc) == Q::Found);
        CheckTrue("r7: fault 714 is NotFound",
                  upnp::ClassifySpecificEntry(true, false, 714, "",
                                              client, port, desc) == Q::NotFound);
        CheckTrue("r7: fault 401 is Unknown, not NotFound",
                  upnp::ClassifySpecificEntry(true, false, 401, "",
                                              client, port, desc) == Q::Unknown);
        CheckTrue("r7: unanswered is Unknown",
                  upnp::ClassifySpecificEntry(false, false, 0, "",
                                              client, port, desc) == Q::Unknown);
        CheckTrue("r7: 200 with unparseable body is Unknown",
                  upnp::ClassifySpecificEntry(true, true, 0, "<html>nope</html>",
                                              client, port, desc) == Q::Unknown);
        CheckTrue("r7: link-local is not public",
                  upnp::IpIsPrivateOrShared("169.254.1.1"));
        CheckTrue("r7: TEST-NET-2 is not public",
                  upnp::IpIsPrivateOrShared("198.51.100.7"));
        CheckTrue("r7: TEST-NET-3 is not public",
                  upnp::IpIsPrivateOrShared("203.0.113.9"));
        CheckTrue("r7: benchmarking range is not public",
                  upnp::IpIsPrivateOrShared("198.18.0.5"));
        CheckTrue("r7: multicast is not public",
                  upnp::IpIsPrivateOrShared("224.0.0.1"));
        CheckTrue("r7: ordinary public address stays public",
                  !upnp::IpIsPrivateOrShared("8.8.8.8"));
    }
    {
        // Round 8 (Packet 10 review): strict IPv4 parsing and
        // the two globally-reachable exceptions inside
        // 192.0.0.0/24.
        unsigned o[4] = {0, 0, 0, 0};
        CheckTrue("r8: strict parser accepts a dotted quad",
                  upnp::ParseIpv4Strict("192.168.0.1", o) &&
                  o[0] == 192 && o[1] == 168 && o[2] == 0 && o[3] == 1);
        CheckTrue("r8: strict parser rejects an octet over 255",
                  !upnp::ParseIpv4Strict("256.1.1.1", o));
        CheckTrue("r8: strict parser rejects trailing characters",
                  !upnp::ParseIpv4Strict("1.2.3.4x", o));
        CheckTrue("r8: strict parser rejects a missing octet",
                  !upnp::ParseIpv4Strict("1.2.3", o));
        CheckTrue("r8: strict parser rejects an extra octet",
                  !upnp::ParseIpv4Strict("1.2.3.4.5", o));
        CheckTrue("r8: strict parser rejects an empty octet",
                  !upnp::ParseIpv4Strict("1..2.3", o));
        CheckTrue("r8: 192.0.0.9 is globally reachable",
                  !upnp::IpIsPrivateOrShared("192.0.0.9"));
        CheckTrue("r8: 192.0.0.10 is globally reachable",
                  !upnp::IpIsPrivateOrShared("192.0.0.10"));
        CheckTrue("r8: the rest of 192.0.0.0/24 is not public",
                  upnp::IpIsPrivateOrShared("192.0.0.8"));
        CheckTrue("r8: malformed input is not public",
                  upnp::IpIsPrivateOrShared("999.1.1.1"));
    }
    {
        // Round 9 (Packet 11 review): a creation response lost
        // after the router applied the mapping must not orphan
        // it. A fake router on loopback scripts the SOAP
        // exchanges; an empty script step means "apply, then
        // drop the connection without answering". Entry
        // responses echo the client/port/marker captured from
        // the creation request, as a real router would store
        // them; the HTTP framing is built after substitution,
        // so Content-Length describes the final body.
        OnlineNetInit();
        struct FakeRouter {
            OnlineSock listener = OnlineInvalidSock();
            uint16_t port = 0;
            std::thread th;
            std::vector<std::string> script;
            std::vector<std::string> requests;
            std::string capClient, capDesc;
            int capPort = 0;

            static std::string Tag(const std::string& xml, const char* tag) {
                std::string open = std::string("<") + tag + ">",
                            close = std::string("</") + tag + ">";
                size_t a = xml.find(open), b = xml.find(close);
                if (a == std::string::npos || b == std::string::npos || b < a)
                    return "";
                return xml.substr(a + open.size(), b - a - open.size());
            }
            std::string ReadRequest(OnlineSock c) {
                std::string buf;
                char tmp[1024];
                for (;;) {
                    fd_set rf;
                    FD_ZERO(&rf);
                    FD_SET(c, &rf);
                    timeval tv{2, 0};
                    if (select(int(c) + 1, &rf, nullptr, nullptr, &tv) <= 0)
                        break;
                    int n = recv(c, tmp, int(sizeof tmp), 0);
                    if (n <= 0) break;
                    buf.append(tmp, size_t(n));
                    if (buf.find("</s:Envelope>") != std::string::npos) break;
                }
                return buf;
            }
            std::string Fill(std::string resp) {
                auto sub = [&resp](const char* ph, const std::string& v) {
                    size_t p = resp.find(ph);
                    if (p != std::string::npos)
                        resp.replace(p, strlen(ph), v);
                };
                sub("%CLIENT%", capClient);
                sub("%PORT%", std::to_string(capPort));
                sub("%DESC%", capDesc);
                return resp;
            }
            void Run() {
                for (const std::string& step : script) {
                    OnlineSock c = OnlineAccept(listener, 5000);
                    if (c == OnlineInvalidSock()) return;
                    std::string req = ReadRequest(c);
                    requests.push_back(req);
                    if (req.find("AddPortMapping") != std::string::npos) {
                        capClient = Tag(req, "NewInternalClient");
                        capDesc = Tag(req, "NewPortMappingDescription");
                        capPort = atoi(Tag(req, "NewInternalPort").c_str());
                    }
                    if (!step.empty()) {
                        bool fault = step.rfind("FAULT\n", 0) == 0;
                        std::string body =
                            Fill(step.substr(step.find('\n') + 1));
                        std::string resp =
                            std::string(fault
                                ? "HTTP/1.1 500 Internal Server Error\r\n"
                                : "HTTP/1.1 200 OK\r\n") +
                            "Content-Type: text/xml\r\nContent-Length: " +
                            std::to_string(body.size()) +
                            "\r\nConnection: close\r\n\r\n" + body;
                        send(c, resp.data(), int(resp.size()), 0);
                    }
                    OnlineCloseSock(c);
                }
            }
            void Start(std::vector<std::string> s) {
                script = std::move(s);
                th = std::thread([this] { Run(); });
            }
            void Join() { if (th.joinable()) th.join(); }
        };
        // Script steps carry a status tag and a body template;
        // the router frames the response after substitution.
        auto httpOk = [](const std::string& body) { return "OK\n" + body; };
        auto httpFault = [](int code) {
            return "FAULT\n"
                "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\">"
                "<s:Body><s:Fault><faultcode>s:Client</faultcode>"
                "<faultstring>UPnPError</faultstring><detail><UPnPError>"
                "<errorCode>" + std::to_string(code) +
                "</errorCode></UPnPError></detail></s:Fault></s:Body>"
                "</s:Envelope>";
        };
        const std::string entryBody =
            "<u:GetSpecificPortMappingEntryResponse "
            "xmlns:u=\"urn:schemas-upnp-org:service:WANIPConnection:1\">"
            "<NewInternalPort>%PORT%</NewInternalPort>"
            "<NewInternalClient>%CLIENT%</NewInternalClient>"
            "<NewPortMappingDescription>%DESC%</NewPortMappingDescription>"
            "<NewEnabled>1</NewEnabled>"
            "</u:GetSpecificPortMappingEntryResponse>";

        FakeRouter fr;
        fr.listener = OnlineListen(0, &fr.port);
        CheckTrue("r9: fake router listening",
                  fr.listener != OnlineInvalidSock() && fr.port != 0);
        const std::string ctrl =
            "http://127.0.0.1:" + std::to_string(fr.port) + "/ctl";
        const char* svc = "urn:schemas-upnp-org:service:WANIPConnection:1";
        bool owned = true;

        // The router applies the mapping; the answer is lost.
        fr.Start({httpFault(714), ""});
        bool ok = upnp::AddMappingAt(ctrl, svc, 51820, owned,
                                     "Staunton-testmarker");
        fr.Join();
        CheckTrue("r9: lost creation response reports no mapping",
                  !ok && !owned);
        CheckTrue("r9: provisional record survives the lost response",
                  upnp::MappingRecordActive());
        // Round 10 (Packet 12 review): a direct call into the
        // creation core must not overwrite the outstanding
        // record. The router cannot resolve it (401: Unknown),
        // so the attempt on another port must refuse, send no
        // AddPortMapping, and leave the record untouched -
        // proven by the verified delete below still matching
        // the original entry.
        {
            size_t before = fr.requests.size();
            fr.Start({httpFault(401)});
            bool ok2 = upnp::AddMappingAt(ctrl, svc, 51821, owned,
                                          "Staunton-othermarker");
            fr.Join();
            CheckTrue("r10: direct creation refuses over an active record",
                      !ok2 && !owned);
            CheckTrue("r10: the original record is still held",
                      upnp::MappingRecordActive());
            CheckTrue("r10: no AddPortMapping was sent by the refusal",
                      fr.requests.size() == before + 1 &&
                      fr.requests.back().find("AddPortMapping") ==
                          std::string::npos);
        }
        // Teardown resolves it through the normal checks.
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        CheckTrue("r9: teardown resolves the provisional record",
                  upnp::RemoveMapping());
        fr.Join();
        CheckTrue("r9: record cleared after the verified delete",
                  !upnp::MappingRecordActive());
        CheckTrue("r9: the delete was actually sent",
                  !fr.requests.empty() &&
                  fr.requests.back().find("DeletePortMapping") !=
                      std::string::npos);
        // An explicit fault creates nothing and clears at once.
        fr.Start({httpFault(714), httpFault(718)});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned,
                                "Staunton-testmarker");
        fr.Join();
        CheckTrue("r9: explicit creation fault reports failure",
                  !ok && !owned);
        CheckTrue("r9: explicit fault clears the provisional record",
                  !upnp::MappingRecordActive());
        // Clean creation and removal, end to end.
        fr.Start({httpFault(714), httpOk("<u:AddPortMappingResponse/>")});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned,
                                "Staunton-testmarker");
        fr.Join();
        CheckTrue("r9: clean creation succeeds and is owned",
                  ok && owned && upnp::MappingRecordActive());
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        CheckTrue("r9: clean removal succeeds", upnp::RemoveMapping());
        fr.Join();
        CheckTrue("r9: record cleared after clean removal",
                  !upnp::MappingRecordActive());
        // Batch 1A (audit M2): creation asks for a finite
        // lease, so a crash cannot leave a permanent forward.
        {
            bool leaseSeen = false;
            for (const std::string& r : fr.requests)
                if (r.find("<NewLeaseDuration>3600</NewLeaseDuration>") !=
                    std::string::npos)
                    leaseSeen = true;
            CheckTrue("1a: creation requests a finite lease", leaseSeen);
        }
        // A permanent-only router (fault 725) is refused by
        // owner policy: no automatic permanent forward, ever.
        fr.Start({httpFault(714), httpFault(725)});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned,
                                "Staunton-testmarker");
        fr.Join();
        CheckTrue("1a: 725 permanent-only router is refused",
                  !ok && !owned && !upnp::MappingRecordActive());
        // A stale Staunton entry forwarding to us (crashed or
        // window-closed earlier session) is re-adopted under
        // the current marker with a fresh finite lease, so it
        // cannot lapse mid-session (1A review).
        const std::string staleMarker =
            "Staunton-0123456789abcdef0123456789abcdef";
        const std::string newMarker =
            "Staunton-fedcba9876543210fedcba9876543210";
        fr.capDesc = staleMarker;
        fr.capPort = 51820;
        fr.Start({httpOk(entryBody),
                  httpOk("<u:AddPortMappingResponse/>")});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        CheckTrue("1a: stale Staunton entry re-adopted with fresh lease",
                  ok && owned && upnp::MappingRecordActive() &&
                  fr.requests.back().find(newMarker) != std::string::npos &&
                  fr.requests.back().find(
                      "<NewLeaseDuration>3600</NewLeaseDuration>") !=
                      std::string::npos);
        // Renewal gates (1A review blockers): not entitled ->
        // no request at all, even past the deadline.
        {
            size_t before = fr.requests.size();
            upnp::RenewMappingIfDue(1000, true);   // seeds schedule
            upnp::RenewMappingIfDue(1000 + 3600 * 1000, false);
            CheckTrue("1a: no renewal without entitlement",
                      fr.requests.size() == before);
        }
        // Entitled at the deadline: ownership query, then renew.
        fr.capDesc = newMarker;
        fr.Start({httpOk(entryBody),
                  httpOk("<u:AddPortMappingResponse/>")});
        upnp::RenewMappingIfDue(1000 + 1800 * 1000, true);
        fr.Join();
        CheckTrue("1a: entitled renewal re-verifies then renews",
                  fr.requests.size() >= 2 &&
                  fr.requests.back().find("AddPortMapping") !=
                      std::string::npos &&
                  upnp::MappingRecordActive());
        // Entry replaced under us: renewal refuses, record drops.
        fr.capDesc = "OtherApplication";
        fr.Start({httpOk(entryBody)});
        upnp::RenewMappingIfDue(1000 + 3600 * 1000, true);
        fr.Join();
        CheckTrue("1a: renewal refuses a replaced entry",
                  fr.requests.back().find("AddPortMapping") ==
                      std::string::npos &&
                  !upnp::MappingRecordActive());
        // Pending cleanup: never renewed, removal retried.
        fr.Start({httpFault(714), httpOk("<u:AddPortMappingResponse/>")});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        fr.capDesc = newMarker;
        upnp::MarkPendingCleanup();
        {
            size_t before = fr.requests.size();
            upnp::RenewMappingIfDue(5000, true);
            upnp::RenewMappingIfDue(5000 + 3600 * 1000, true);
            CheckTrue("1a: pending cleanup is never renewed",
                      fr.requests.size() == before &&
                      upnp::MappingRecordActive());
        }
        upnp::RetryPendingRemoval(10000);        // seeds schedule
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        upnp::RetryPendingRemoval(10000 + 30000);  // backoff elapsed
        fr.Join();
        CheckTrue("1a: pending cleanup removal retries and clears",
                  !upnp::MappingRecordActive() &&
                  fr.requests.back().find("DeletePortMapping") !=
                      std::string::npos);
        // A foreign entry forwarding to us is used, never claimed;
        // a malformed Staunton- prefix is foreign too.
        fr.capDesc = "Staunton-nothex";
        fr.Start({httpOk(entryBody)});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        CheckTrue("1a: malformed marker is not claimed",
                  ok && !owned && !upnp::MappingRecordActive());
        // A disabled foreign entry forwards nothing: not usable.
        {
            std::string disabledBody = entryBody;
            size_t p = disabledBody.find("<NewEnabled>1</NewEnabled>");
            disabledBody.replace(p, 26, "<NewEnabled>0</NewEnabled>");
            fr.capDesc = "OtherApplication";
            fr.Start({httpOk(disabledBody)});
            ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
            fr.Join();
            CheckTrue("1a: disabled foreign entry is not usable",
                      !ok && !owned && !upnp::MappingRecordActive());
        }
        // Re-adoption failure is reported as failure even when
        // the stale entry is enabled (1A review round 2).
        fr.capDesc = staleMarker;
        fr.capPort = 51820;
        fr.Start({httpOk(entryBody), httpFault(718)});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        CheckTrue("1a: failed re-adoption reports failure",
                  !ok && !owned && upnp::MappingRecordActive());
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        CheckTrue("1a: claimed stale entry still deletes",
                  upnp::RemoveMapping());
        fr.Join();
        // Lost re-adoption response: ambiguous, reported as
        // failure, both markers recorded; renewal resolves.
        fr.capDesc = staleMarker;
        fr.Start({httpOk(entryBody), ""});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        CheckTrue("1a: ambiguous re-adoption reports failure",
                  !ok && !owned && upnp::MappingRecordActive());
        fr.capDesc = newMarker;  // the new marker did land
        fr.Start({httpOk(entryBody),
                  httpOk("<u:AddPortMappingResponse/>")});
        upnp::RenewMappingIfDue(2000, true);  // due immediately
        fr.Join();
        CheckTrue("1a: renewal resolves ambiguous re-adoption",
                  fr.requests.back().find("AddPortMapping") !=
                      std::string::npos &&
                  upnp::MappingRecordActive());
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        CheckTrue("1a: resolved entry deletes cleanly",
                  upnp::RemoveMapping());
        fr.Join();
        // Empty description never matches ownership (round 3
        // blocker): not deleted, not renewed, not promoted.
        fr.Start({httpFault(714), httpOk("<u:AddPortMappingResponse/>")});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        {
            std::string noDesc = entryBody;
            size_t p = noDesc.find("%DESC%");
            noDesc.replace(p, 6, "");
            fr.Start({httpOk(noDesc)});
            CheckTrue("1a: empty description is not deleted",
                      upnp::RemoveMapping() &&
                      !upnp::MappingRecordActive() &&
                      fr.requests.back().find("DeletePortMapping") ==
                          std::string::npos);
            fr.Join();
        }
        // Ambiguous re-adoption, old marker remained: prompt
        // resolution re-adopts under the new marker (round 3).
        fr.capDesc = staleMarker;
        fr.capPort = 51820;
        fr.Start({httpOk(entryBody), ""});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        CheckTrue("1a: ambiguous re-adoption (old remained) fails first",
                  !ok && upnp::MappingRecordActive());
        fr.Start({httpOk(entryBody),
                  httpOk("<u:AddPortMappingResponse/>")});
        upnp::RenewMappingIfDue(3000, true);  // due immediately
        fr.Join();
        CheckTrue("1a: prompt resolution re-adopts under new marker",
                  fr.requests.back().find("AddPortMapping") !=
                      std::string::npos &&
                  fr.requests.back().find(newMarker) !=
                      std::string::npos &&
                  upnp::MappingRecordActive());
        fr.capDesc = newMarker;
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        CheckTrue("1a: resolved entry deletes cleanly (old-remained)",
                  upnp::RemoveMapping());
        fr.Join();
        // Ambiguous re-adoption, entry gone: recreation uses
        // the NEW marker, never the stale one (round 4).
        fr.capDesc = staleMarker;
        fr.capPort = 51820;
        fr.Start({httpOk(entryBody), ""});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        fr.Start({httpFault(714),
                  httpOk("<u:AddPortMappingResponse/>")});
        upnp::RenewMappingIfDue(4000, true);
        fr.Join();
        CheckTrue("1a: NotFound recreation uses the new marker",
                  fr.requests.back().find(newMarker) !=
                      std::string::npos &&
                  fr.requests.back().find(staleMarker) ==
                      std::string::npos &&
                  upnp::MappingRecordActive());
        fr.capDesc = newMarker;
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        CheckTrue("1a: recreated entry deletes cleanly",
                  upnp::RemoveMapping());
        fr.Join();
        // Empty description is not renewed either.
        fr.Start({httpFault(714), httpOk("<u:AddPortMappingResponse/>")});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        {
            std::string noDesc = entryBody;
            size_t p = noDesc.find("%DESC%");
            noDesc.replace(p, 6, "");
            size_t before = fr.requests.size();
            fr.Start({httpOk(noDesc)});
            upnp::RenewMappingIfDue(5000, true);
            upnp::RenewMappingIfDue(5000 + 1800 * 1000, true);
            fr.Join();
            CheckTrue("1a: empty description is not renewed",
                      fr.requests.size() == before + 1 &&
                      fr.requests.back().find("AddPortMapping") ==
                          std::string::npos &&
                      !upnp::MappingRecordActive());
        }
        // Lost then restored: the warning state clears when a
        // later renewal verifies forwarding again (1B).
        fr.Start({httpFault(714), httpOk("<u:AddPortMappingResponse/>")});
        ok = upnp::AddMappingAt(ctrl, svc, 51820, owned, newMarker);
        fr.Join();
        upnp::RenewMappingIfDue(6000, true);  // first tick schedules
        fr.Start({httpFault(714), httpFault(718)});
        upnp::RenewMappingIfDue(6000 + 1800000, true);  // due: gone, recreation fails
        fr.Join();
        CheckTrue("1b: recreation failure reports mapping lost",
                  upnp::ConsumeMappingLost() &&
                  !upnp::ConsumeMappingRestored());
        fr.Start({httpFault(714),
                  httpOk("<u:AddPortMappingResponse/>")});
        upnp::RenewMappingIfDue(6000 + 1800000 + 60000, true);
        fr.Join();
        CheckTrue("1b: successful retry reports mapping restored",
                  upnp::ConsumeMappingRestored() &&
                  upnp::MappingRecordActive());
        fr.capDesc = newMarker;
        fr.Start({httpOk(entryBody),
                  httpOk("<u:DeletePortMappingResponse/>")});
        CheckTrue("1b: restored entry deletes cleanly",
                  upnp::RemoveMapping());
        fr.Join();
        // Second-bind exclusivity: the stale-adoption argument
        // rests on a successful bind excluding another owner.
        {
            uint16_t boundPort = 0;
            OnlineSock first = OnlineListen(0, &boundPort);
            CheckTrue("1a: first listener binds",
                      first != OnlineInvalidSock() && boundPort != 0);
            uint16_t p2 = 0;
            OnlineSock second = OnlineListen(boundPort, &p2);
            CheckTrue("1a: second bind to same port fails",
                      second == OnlineInvalidSock());
            if (second != OnlineInvalidSock()) OnlineCloseSock(second);
#ifdef _WIN32
            // Even a SO_REUSEADDR bind must fail against the
            // exclusive listener.
            OnlineSock raw = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            BOOL reuse = TRUE;
            CheckTrue("1a: reuse test socket valid and configured",
                      raw != OnlineInvalidSock() &&
                      setsockopt(raw, SOL_SOCKET, SO_REUSEADDR,
                                 (const char*)&reuse, sizeof reuse) == 0);
            sockaddr_in a{};
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = htonl(INADDR_ANY);
            a.sin_port = htons(boundPort);
            CheckTrue("1a: SO_REUSEADDR bind also fails (Windows)",
                      bind(raw, (sockaddr*)&a, sizeof a) != 0);
            OnlineCloseSock(raw);
#endif
            OnlineCloseSock(first);
        }
        OnlineCloseSock(fr.listener);
    }


    // ---- Batch 1B: mutation firewall + mapping restoration ----
    {
        Restart();
        // e2e4 locally, before any session.
        for (const Move& m : LegalMoves(state, state.wt))
            if (m.from == 52 && m.to == 36) { DoMove(m, true); break; }
        CheckTrue("1b: local move applies with no session",
                  moveLog.size() == 1);
        CheckTrue("1b: LAN host session begins",
                  OnlineHostBegin(0, 0, 51999, false, "") &&
                  OnlineSessionActive() && OnlineLocalMutationBlocked());
        Restart();
        CheckTrue("1b: Restart refused while session owns game",
                  moveLog.size() == 1);
        Undo();
        CheckTrue("1b: Undo refused while session owns game",
                  moveLog.size() == 1);
        CheckTrue("1b: ParsePGN refused whole",
                  ParsePGN("1. d4 d5") == PgnLoadResult::OnlineLocked && moveLog.size() == 1);
        // Batch 2B: the session guard precedes ALL new parsing -
        // a FEN/variant file hears OnlineLocked, never a refusal
        // reason computed from its contents
        CheckTrue("2B: FEN/variant PGN refused OnlineLocked before parsing",
                  ParsePGN("[Variant \"Atomic\"]\n[SetUp \"1\"]\n"
                           "[FEN \"4k3/8/8/8/8/8/8/4K2R w - - 0 1\"]\n\n") ==
                      PgnLoadResult::OnlineLocked &&
                  moveLog.size() == 1 && !gameSetup.fromFen);
        for (const Move& m : LegalMoves(state, state.wt))
            if (m.from == 12 && m.to == 28) { DoMove(m, true); break; }
        CheckTrue("1b: direct DoMove refused (AI path)",
                  moveLog.size() == 1);
        // Fix round: EnterReview refuses WITH the locked status,
        // review never begins, live position untouched.
        SetGameStatus(GS_NONE);
        EnterReview();
        CheckTrue("1b-fix: EnterReview refused with locked status",
                  !reviewing && moveLog.size() == 1 &&
                  gameStatus.code == GS_ONLINE_LOCKED);
        // Fix round: LoadPGN entry guard refuses before file read.
        SetGameStatus(GS_NONE);
        CheckTrue("1b-fix: LoadPGN refused at entry, locked status",
                  LoadPGN() == PgnLoadResult::OnlineLocked && moveLog.size() == 1 &&
                  gameStatus.code == GS_ONLINE_LOCKED);
        // The internal allowance is implementation-private now;
        // authoritative setup/commit paths are exercised by the
        // loopback match suite, not by constructing the scope here.
        OnlineShutdown();
        CheckTrue("1b: teardown lifts the firewall",
                  !OnlineSessionActive() && !OnlineLocalMutationBlocked());
        for (const Move& m : LegalMoves(state, state.wt))
            if (m.from == 52 && m.to == 36) { DoMove(m, true); break; }
        Restart();
        CheckTrue("1b: local play restored after teardown",
                  moveLog.empty());
    }


    // ================= Batch 1C: reconnect + recovery =================
    {
        // ---- helpers: raw peer over a real socket against the
        // manager (host or joiner side), driven on a synthetic
        // monotonic clock. Loopback only: real-network gates are
        // owner tests, not established here.
        static uint64_t tNow = 1000000;
        auto tick = [&](uint64_t ms) {
            tNow += ms;
#ifndef _WIN32
            g_testElapsedMs = int(tNow & 0x7fffffff);
#endif
        };
        auto b64dec = [](const std::string& s, uint8_t out[32]) {
            auto val = [](char ch) -> int {
                if (ch >= 'A' && ch <= 'Z') return ch - 'A';
                if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
                if (ch >= '0' && ch <= '9') return ch - '0' + 52;
                if (ch == '-') return 62;
                if (ch == '_') return 63;
                return -1;
            };
            uint32_t acc = 0; int bits = 0, n = 0;
            for (char ch : s) {
                int v = val(ch); if (v < 0) return false;
                acc = (acc << 6) | uint32_t(v); bits += 6;
                if (bits >= 8) { bits -= 8; if (n < 32) out[n++] = uint8_t(acc >> bits); }
            }
            return n == 32;
        };
        auto b64enc = [](const uint8_t* d, size_t len) {
            static const char* T =
                "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
            std::string out;
            for (size_t i = 0; i < len; i += 3) {
                uint32_t v = uint32_t(d[i]) << 16;
                int rem = int(len - i);
                if (rem > 1) v |= uint32_t(d[i + 1]) << 8;
                if (rem > 2) v |= d[i + 2];
                out += T[(v >> 18) & 63]; out += T[(v >> 12) & 63];
                if (rem > 1) out += T[(v >> 6) & 63];
                if (rem > 2) out += T[v & 63];
            }
            return out;
        };
        struct RawPeer {
            OnlineSock sock = OnlineInvalidSock();
            OnlineSession* sess = nullptr;
            OnlineChannel* chan = nullptr;
            std::vector<OnlineEvent> ev;
            void PumpRaw(uint64_t now) {
                if (!chan) return;
                chan->Pump(now, 0);
                auto e = sess->DrainEvents();
                ev.insert(ev.end(), e.begin(), e.end());
            }
            bool Has(OnlineEventKind k) const { return HasKind(ev, k); }
            const OnlineEvent* Find(OnlineEventKind k) const { return FindKind(ev, k); }
            void Clear() { ev.clear(); }
            void Drop() {
                if (sock != OnlineInvalidSock()) OnlineCloseSock(sock);
                sock = OnlineInvalidSock();
                delete chan; chan = nullptr;
                delete sess; sess = nullptr;
            }
        };
        auto drive = [&](RawPeer* raw, int rounds = 60) {
            for (int i = 0; i < rounds; i++) {
                OnlinePoll(tNow);
                if (raw) raw->PumpRaw(tNow);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            OnlinePoll(tNow);
            if (raw) raw->PumpRaw(tNow);
        };
        auto computeId = [](const std::vector<uint8_t>& moves,
                            uint8_t id[32], uint8_t hist[32]) {
            GameState s = InitialState();
            std::vector<std::string> h{PositionKey(s)};
            for (size_t i = 0; i + 3 <= moves.size(); i += 3) {
                OnlineTryMove(s, moves[i], moves[i + 1], moves[i + 2]);
                h.push_back(PositionKey(s));
            }
            OnlineStateId(s, int(moves.size() / 3), h, id);
            OnlineHistoryDigest(h, hist);
        };

        // ---------- manager as HOST, raw joiner ----------
        auto hostSetup = [&](int colour, RawPeer& raw, uint8_t secret[32]) {
            OnlineShutdown();
            Restart();
            tick(1000);
            static int hostPort = 21000 + int(getpid() % 15000);
            bool ok = OnlineHostBegin(colour, 1, hostPort++, false, "");
            CheckTrue("1c: host begins", ok);
            std::string code = gOnline.connectCode;
            b64dec(code.substr(code.rfind('#') + 1), secret);
            raw.sock = OnlineConnect("127.0.0.1", uint16_t(gOnline.port), 3000);
            uint8_t zeroSid[16] = {};
            raw.sess = new OnlineSession(false, secret, zeroSid, TestRng, "Raw");
            raw.chan = new OnlineChannel{raw.sock, raw.sess};
            raw.sess->BeginJoin();
            drive(&raw);
            CheckTrue("1c: raw joiner authenticated, PeerWaiting",
                      gOnline.phase == OnlinePhase::PeerWaiting);
            OnlineHostStartGame();
            drive(&raw);
            const OnlineEvent* st = raw.Find(OnlineEventKind::StartReceived);
            CheckTrue("1c: raw got START", st != nullptr);
            if (st) raw.sess->SendStartAck(0, st->positionId);
            drive(&raw);
            CheckTrue("1c: host live after START_ACK",
                      gOnline.sessionLive &&
                      gOnline.peerState == OnlinePeerState::Live);
            raw.Clear();
        };
        auto rawRejoin = [&](RawPeer& raw, const uint8_t secret[32],
                             uint32_t lastPly) {
            raw.Drop();
            raw.sock = OnlineConnect("127.0.0.1", uint16_t(gOnline.port), 3000);
            uint8_t zeroSid[16] = {};
            raw.sess = new OnlineSession(false, secret, zeroSid, TestRng, "Raw");
            raw.sess->SetLastKnownPly(lastPly);
            raw.chan = new OnlineChannel{raw.sock, raw.sess};
            raw.sess->BeginJoin();
            drive(&raw);
        };

        // Host White: move, drop, host resigns while gone,
        // reconnect lands on terminal SYNC code 3.
        {
            RawPeer raw; uint8_t secret[32];
            hostSetup(0, raw, secret);
            CheckTrue("1c: host move e2e4", OnlineLocalMove(52, 36, 0));
            drive(&raw);
            CheckTrue("1c: raw saw commit", raw.Has(OnlineEventKind::MoveCommitted));
            // generation isolation: stale event discarded whole
            OnlineStatus stBefore = gOnline.status;
            OnlineTestInjectStaleEvent();
            CheckTrue("1c: stale-generation event discarded",
                      gOnline.phase == OnlinePhase::InGame &&
                      gOnline.status == stBefore && moveLog.size() == 1);
            raw.Drop();
            tick(100);
            drive(nullptr);
            CheckTrue("1c: host PeerGone after drop",
                      gOnline.phase == OnlinePhase::PeerGone && gOnline.peerGone);
            float wcBefore = state.wc;
            tick(5000);
            drive(nullptr);
            CheckTrue("1c: host clock frozen while gone", state.wc == wcBefore);
            // draw refused while gone, nothing recorded
            CheckTrue("1c: host draw refused while gone",
                      !OnlineLocalDrawOffer() && !drawOfferPending);
            // host resignation while gone: authoritative, own colour
            anim.active = false;  // move animation settled
            Resign(); Resign();
            CheckTrue("1c: host resign while gone recorded (White)",
                      gameOver && gameResult == "0-1" &&
                      gameEnd.kind == GameEndKind::Resignation &&
                      gameEnd.side == Side::White);
            rawRejoin(raw, secret, 1);
            CheckTrue("1c: host syncing, not Connected, before ACK",
                      gOnline.status == OnlineStatus::Syncing &&
                      gOnline.peerGone && !gOnline.sessionLive &&
                      !OnlineHumanTurn());
            const OnlineEvent* sy = raw.Find(OnlineEventKind::SyncReceived);
            CheckTrue("1c: terminal SYNC code 3 (White resigned)",
                      sy && sy->syncTerminal == 3);
            if (sy) {
                uint8_t id[32], hist[32];
                computeId(sy->syncMoves, id, hist);
                raw.sess->SendSyncAck(sy->ply, sy->positionId, hist);
            }
            drive(&raw);
            // 1D: terminal SYNC acked -> Finished+Live, never
            // back to InGame.
            CheckTrue("1c/1d: host Finished+Live after terminal SYNC_ACK",
                      gOnline.sessionLive && !gOnline.peerGone &&
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.status == OnlineStatus::GameFinished);
            raw.Drop();
            OnlineShutdown();
        }

        // Host Black, host offered draw, drop, reconnect:
        // role byte 1, seeded session accepts the accept.
        {
            RawPeer raw; uint8_t secret[32];
            hostSetup(1, raw, secret);  // host Black, raw White
            raw.sess->SendPropose(52, 36, 0, 0,
                [&]{ static uint8_t id[32]; std::vector<uint8_t> m;
                     uint8_t h[32]; computeId(m, id, h); return id; }());
            drive(&raw);
            CheckTrue("1c: proposal committed by host", moveLog.size() == 1);
            anim.active = false;
            OfferDraw();
            CheckTrue("1c: host (Black) draw offer sent", drawOfferPending);
            drive(&raw);
            CheckTrue("1c: raw saw draw offer", raw.Has(OnlineEventKind::DrawOffered));
            raw.Drop(); tick(100); drive(nullptr);
            rawRejoin(raw, secret, 1);
            const OnlineEvent* sy = raw.Find(OnlineEventKind::SyncReceived);
            CheckTrue("1c: SYNC draw byte is role 1 (host offered)",
                      sy && sy->syncDrawOffer == 1);
            if (sy) {
                uint8_t id[32], hist[32];
                computeId(sy->syncMoves, id, hist);
                raw.sess->SendSyncAck(sy->ply, sy->positionId, hist);
            }
            drive(&raw);
            CheckTrue("1c: joiner accept after SYNC sends (seeded)",
                      raw.sess->SendDrawAccept());
            drive(&raw);
            CheckTrue("1c: host recorded agreed draw",
                      gameOver && gameResult == "1/2-1/2");
            raw.Drop();
            OnlineShutdown();
        }

        // Host Black, JOINER offered, drop, reconnect: role
        // byte 2; host decline validates against seeded offer.
        {
            RawPeer raw; uint8_t secret[32];
            hostSetup(1, raw, secret);
            CheckTrue("1c: raw draw offer sends", raw.sess->SendDrawOffer());
            drive(&raw);
            CheckTrue("1c: host sees offer by White",
                      drawOfferPending && drawOfferByWhite);
            raw.Drop(); tick(100); drive(nullptr);
            rawRejoin(raw, secret, 0);
            const OnlineEvent* sy = raw.Find(OnlineEventKind::SyncReceived);
            CheckTrue("1c: SYNC draw byte is role 2 (joiner offered)",
                      sy && sy->syncDrawOffer == 2);
            if (sy) {
                uint8_t id[32], hist[32];
                computeId(sy->syncMoves, id, hist);
                raw.sess->SendSyncAck(sy->ply, sy->positionId, hist);
            }
            drive(&raw);
            CheckTrue("1c: host decline after SYNC sends (seeded)",
                      OnlineLocalDrawAnswer(false));
            drive(&raw);
            CheckTrue("1c: raw saw decline", raw.Has(OnlineEventKind::DrawDeclined));
            raw.Drop();
            OnlineShutdown();
        }

        // Double reconnect race + SYNC timeout + half-open.
        {
            RawPeer raw, raw2; uint8_t secret[32];
            hostSetup(0, raw, secret);
            OnlineLocalMove(52, 36, 0);
            drive(&raw);
            raw.Drop(); tick(100); drive(nullptr);
            rawRejoin(raw, secret, 1);  // candidate 1 syncing
            CheckTrue("1c: candidate 1 syncing",
                      gOnline.peerState == OnlinePeerState::Syncing);
            // candidate 2 authenticates during the SYNC cycle
            raw2.sock = OnlineConnect("127.0.0.1", uint16_t(gOnline.port), 3000);
            uint8_t zeroSid[16] = {};
            raw2.sess = new OnlineSession(false, secret, zeroSid, TestRng, "Raw2");
            raw2.sess->SetLastKnownPly(1);
            raw2.chan = new OnlineChannel{raw2.sock, raw2.sess};
            raw2.sess->BeginJoin();
            for (int i = 0; i < 60; i++) {
                OnlinePoll(tNow); raw.PumpRaw(tNow); raw2.PumpRaw(tNow);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            CheckTrue("1c: second candidate rejected, first still syncing",
                      raw2.Has(OnlineEventKind::Closed) &&
                      gOnline.peerState == OnlinePeerState::Syncing);
            raw2.Drop();
            // SYNC_ACK never arrives: deadline poisons generation
            tick(11000);
            drive(&raw);
            CheckTrue("1c: SYNC timeout returns host to PeerGone",
                      gOnline.phase == OnlinePhase::PeerGone &&
                      gOnline.peerState == OnlinePeerState::Gone &&
                      !gOnline.sessionLive);
            raw.Drop();
            // fresh reconnect after timeout works
            rawRejoin(raw, secret, 1);
            const OnlineEvent* sy = raw.Find(OnlineEventKind::SyncReceived);
            if (sy) {
                uint8_t id[32], hist[32];
                computeId(sy->syncMoves, id, hist);
                raw.sess->SendSyncAck(sy->ply, sy->positionId, hist);
            }
            drive(&raw);
            CheckTrue("1c: reconnect after SYNC timeout goes live",
                      gOnline.sessionLive);
            // half-open: raw goes silent (never pumps, PINGs
            // unanswered); a reconnect candidate replaces it
            // only after the stale threshold.
            tick(3000); drive(&raw);          // ping/pong round trip
            tick(9000); drive(nullptr);       // raw silent 9s
            CheckTrue("1c: peer still live before stale threshold",
                      gOnline.sessionLive);
            tick(3000);                        // now >10s silent
            raw2.sock = OnlineConnect("127.0.0.1", uint16_t(gOnline.port), 3000);
            raw2.sess = new OnlineSession(false, secret, zeroSid, TestRng, "Raw2");
            raw2.sess->SetLastKnownPly(1);
            raw2.chan = new OnlineChannel{raw2.sock, raw2.sess};
            raw2.sess->BeginJoin();
            for (int i = 0; i < 60; i++) {
                OnlinePoll(tNow); raw2.PumpRaw(tNow);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            CheckTrue("1c: stale half-open peer replaced by reconnect",
                      gOnline.peerState == OnlinePeerState::Syncing &&
                      raw2.Has(OnlineEventKind::SyncReceived));
            const OnlineEvent* sy2 = raw2.Find(OnlineEventKind::SyncReceived);
            if (sy2) {
                uint8_t id[32], hist[32];
                computeId(sy2->syncMoves, id, hist);
                raw2.sess->SendSyncAck(sy2->ply, sy2->positionId, hist);
            }
            drive(&raw2);
            CheckTrue("1c: replacement generation goes live",
                      gOnline.sessionLive);
            // missed PONGs alone declare the peer gone
            tick(12000);
            drive(nullptr);
            CheckTrue("1c-hb: missed PONGs declare PeerGone",
                      gOnline.phase == OnlinePhase::PeerGone &&
                      !gOnline.sessionLive);
            raw.Drop(); raw2.Drop();
            OnlineShutdown();
        }

        // Fresh joiner mid-game + second joiner while live.
        {
            RawPeer raw, raw2; uint8_t secret[32];
            hostSetup(0, raw, secret);
            raw2.sock = OnlineConnect("127.0.0.1", uint16_t(gOnline.port), 3000);
            uint8_t zeroSid[16] = {};
            raw2.sess = new OnlineSession(false, secret, zeroSid, TestRng, "Raw2");
            raw2.chan = new OnlineChannel{raw2.sock, raw2.sess};
            raw2.sess->BeginJoin();  // fresh (lastPly = FFFFFFFF)
            for (int i = 0; i < 60; i++) {
                OnlinePoll(tNow); raw.PumpRaw(tNow); raw2.PumpRaw(tNow);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            CheckTrue("1c: second/fresh joiner rejected while live",
                      raw2.Has(OnlineEventKind::Closed) && gOnline.sessionLive);
            raw.Drop(); raw2.Drop();
            OnlineShutdown();
        }

        // ---------- manager as JOINER, raw host ----------
        struct RawHost {
            OnlineSock listener = OnlineInvalidSock();
            uint16_t port = 0;
            RawPeer peer;
            uint8_t secret[32];
            uint8_t sid[16];
            bool Listen(int p, const uint8_t* sec) {
                memcpy(secret, sec, 32);
                for (int i = 0; i < 16; i++) sid[i] = uint8_t(sec[i] ^ 0x5A);
                listener = OnlineListen(uint16_t(p), &port);
                return listener != OnlineInvalidSock();
            }
            void Accept() {
                peer.sock = OnlineAccept(listener, 3000);
                peer.sess = new OnlineSession(true, secret, sid, TestRng, "Host");
                peer.chan = new OnlineChannel{peer.sock, peer.sess};
                peer.sess->BeginHost();
            }
            void CloseAll() {
                peer.Drop();
                if (listener != OnlineInvalidSock()) OnlineCloseSock(listener);
                listener = OnlineInvalidSock();
            }
        };
        int joinPort = 37000 + int(getpid() % 15000);
        auto joinerSetup = [&](RawHost& rh, bool hostWhite) {
            OnlineShutdown();
            Restart();
            tick(1000);
            uint8_t sec[32];
            for (int i = 0; i < 32; i++) sec[i] = uint8_t(0x40 + i);
            CheckTrue("1c: raw host listens", rh.Listen(joinPort++, sec));
            std::string code = "127.0.0.1:" + std::to_string(rh.port) +
                               "#" + b64enc(sec, 32);
            CheckTrue("1c: joiner begins", OnlineJoinBegin(code, "Youssef"));
            rh.Accept();
            drive(&rh.peer);
            uint8_t id0[32], h0[32];
            std::vector<uint8_t> none;
            computeId(none, id0, h0);
            rh.peer.sess->SetAuthoritativeState(0, id0);
            rh.peer.sess->SendStart(hostWhite, 1, id0, 600000, 600000);
            drive(&rh.peer);
            CheckTrue("1c: joiner in game", gOnline.phase == OnlinePhase::InGame);
            rh.peer.Clear();
        };

        // Proposal pending across drop; refused actions while
        // gone; failed SYNC keeps proposal; good SYNC clears it.
        {
            RawHost rh;
            joinerSetup(rh, true);  // joiner Black
            uint8_t id1[32], h1[32];
            std::vector<uint8_t> m1 = {52, 36, 0};
            computeId(m1, id1, h1);
            rh.peer.sess->SetAuthoritativeState(1, id1);
            rh.peer.sess->SendCommit(52, 36, 0, 1, id1, 599000, 600000);
            drive(&rh.peer);
            CheckTrue("1c: joiner applied commit", moveLog.size() == 1);
            CheckTrue("1c: joiner proposes e7e5", OnlineLocalMove(12, 28, 0));
            CheckTrue("1c: proposal pending", gOnline.proposalPending);
            rh.peer.Drop();
            tick(100); drive(nullptr);
            CheckTrue("1c: joiner PeerGone", gOnline.phase == OnlinePhase::PeerGone);
            // D7: resign/draw refused, nothing recorded
            anim.active = false;
            Resign(); Resign();
            CheckTrue("1c: joiner resign refused while gone",
                      !gameOver && gameStatus.code == GS_ONLINE_RECONNECT_FIRST);
            OfferDraw();
            CheckTrue("1c: joiner draw refused while gone",
                      !drawOfferPending &&
                      gameStatus.code == GS_ONLINE_RECONNECT_FIRST);
            // no premature mutation while gone
            OnlineLocalMove(12, 28, 0);
            CheckTrue("1c: move refused while gone", moveLog.size() == 1);
            // reconnect (double press guarded), raw host returns
            OnlineReconnect();
            CheckTrue("1c: reconnect attempt in progress", gOnline.reconnecting);
            OnlineReconnect();
            CheckTrue("1c: duplicate reconnect refused", gOnline.reconnecting);
            rh.Accept();
            rh.peer.sess->SetAuthoritativeState(1, id1);
            drive(&rh.peer);
            CheckTrue("1c: joiner syncing after auth",
                      gOnline.status == OnlineStatus::Syncing &&
                      gOnline.proposalPending);
            // failed SYNC (wrong identity): proposal survives
            uint8_t badId[32] = {};
            rh.peer.sess->SetExpectedSyncAck(1, badId, h1);
            rh.peer.sess->SendSync(m1, 599000, 600000, false, 0, 0, 1, badId);
            drive(&rh.peer);
            CheckTrue("1c: bad SYNC fails closed, proposal kept",
                      gOnline.desynced && gOnline.proposalPending &&
                      gOnline.phase == OnlinePhase::PeerGone);
            rh.peer.Drop(); tick(100); drive(nullptr);
            // reconnect again: desync latch must not eat the
            // new generation's events
            OnlineReconnect();
            rh.Accept();
            rh.peer.sess->SetAuthoritativeState(1, id1);
            drive(&rh.peer);
            rh.peer.sess->SetExpectedSyncAck(1, id1, h1);
            rh.peer.sess->SendSync(m1, 599000, 600000, false, 0, 0, 1, id1);
            drive(&rh.peer);
            CheckTrue("1c: SYNC rebuild clears proposal + desync",
                      !gOnline.proposalPending && !gOnline.desynced &&
                      gOnline.phase == OnlinePhase::InGame);
            CheckTrue("1c: host got SYNC_ACK",
                      rh.peer.Has(OnlineEventKind::SyncAcked));
            CheckTrue("1c: joiner can move after recovery",
                      OnlineLocalMove(12, 28, 0) && gOnline.proposalPending);
            rh.CloseAll();
            OnlineShutdown();
        }

        // Terminal SYNC reconstruction matrix (joiner side).
        auto terminalCase = [&](const char* name, uint8_t term,
                                std::vector<uint8_t> moves,
                                uint32_t wc, uint32_t bc,
                                bool wantOver, const char* wantResult,
                                bool wantAck, bool hostWhite = true) {
            RawHost rh;
            joinerSetup(rh, hostWhite);
            rh.peer.Drop(); tick(100); drive(nullptr);
            OnlineReconnect();
            rh.Accept();
            uint8_t id[32], hist[32];
            computeId(moves, id, hist);
            rh.peer.sess->SetAuthoritativeState(
                uint32_t(moves.size() / 3), id);
            drive(&rh.peer);
            bool wt = (moves.size() / 3) % 2 == 0;
            rh.peer.sess->SetExpectedSyncAck(
                uint32_t(moves.size() / 3), id, hist);
            rh.peer.sess->SendSync(moves, wc, bc, wt, 0, term,
                                   uint32_t(moves.size() / 3), id);
            drive(&rh.peer);
            bool acked = rh.peer.Has(OnlineEventKind::SyncAcked);
            CheckTrue(name, gameOver == wantOver &&
                      (!wantOver || gameResult == wantResult) &&
                      acked == wantAck);
            rh.CloseAll();
            OnlineShutdown();
        };
        std::vector<uint8_t> e4 = {52, 36, 0};
        std::vector<uint8_t> mate = {53, 45, 0, 12, 28, 0,
                                     54, 38, 0, 3, 39, 0};  // fool's mate
        terminalCase("1c-term: code1 mate replay ends game",
                     1, mate, 599000, 599000, true, "0-1", true);
        terminalCase("1c-term: code1 live replay fails closed, no ACK",
                     1, e4, 599000, 600000, false, "", false);
        terminalCase("1c-term: code2 draw agreement",
                     2, e4, 599000, 600000, true, "1/2-1/2", true);
        terminalCase("1c-term: code3 White resigned",
                     3, e4, 599000, 600000, true, "0-1", true);
        terminalCase("1c-term: code4 Black resigned",
                     4, e4, 599000, 600000, true, "1-0", true);
        terminalCase("1c-term: code7 flag, White expired",
                     7, e4, 0, 600000, true, "0-1", true);
        terminalCase("1c-term: code7 flag, Black expired",
                     7, e4, 599000, 0, true, "1-0", true);
        terminalCase("1c-term: code7 both zero ambiguous, no ACK",
                     7, e4, 0, 0, false, "", false);
        terminalCase("1c-term: code7 both positive ambiguous, no ACK",
                     7, e4, 599000, 600000, false, "", false);
        // 1C fix round: code 7 must not overwrite a
        // board-derived result - mate replay + unambiguous
        // flag snapshot fails closed, no ACK.
        terminalCase("1c-fix: code7 over mate replay fails closed, no ACK",
                     7, mate, 0, 599000, true, "0-1", false);
        terminalCase("1c-term: host Black, code3 White resigned",
                     3, e4, 599000, 600000, true, "0-1", true, false);
        terminalCase("1c-term: host Black, code4 Black resigned",
                     4, e4, 599000, 600000, true, "1-0", true, false);
        terminalCase("1c-term: host Black, code2 draw agreement",
                     2, e4, 599000, 600000, true, "1/2-1/2", true, false);
        {
            // legacy code 6: honest status, no ACK
            RawHost rh;
            joinerSetup(rh, true);
            rh.peer.Drop(); tick(100); drive(nullptr);
            OnlineReconnect();
            rh.Accept();
            uint8_t id[32], hist[32];
            computeId(e4, id, hist);
            rh.peer.sess->SetAuthoritativeState(1, id);
            drive(&rh.peer);
            rh.peer.sess->SetExpectedSyncAck(1, id, hist);
            rh.peer.sess->SendSync(e4, 599000, 600000, false, 0, 6, 1, id);
            drive(&rh.peer);
            CheckTrue("1c-term: legacy code6 fails closed, no ACK, honest status",
                      !rh.peer.Has(OnlineEventKind::SyncAcked) &&
                      gOnline.status == OnlineStatus::LegacySession &&
                      gOnline.phase == OnlinePhase::PeerGone);
            // 1D fix: LegacySession is final - direct
            // OnlineReconnect refused in PeerGone AND in
            // Finished+Gone/Failed (no retry loop, 1C rule).
            OnlineReconnect();
            CheckTrue("1d-fix: no Reconnect from PeerGone+Legacy",
                      gOnline.phase == OnlinePhase::PeerGone &&
                      gOnline.status == OnlineStatus::LegacySession &&
                      !gOnline.reconnecting);
            gOnline.phase = OnlinePhase::Finished;
            OnlineReconnect();
            CheckTrue("1d-fix: no Reconnect from Finished+Legacy",
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.status == OnlineStatus::LegacySession &&
                      !gOnline.reconnecting);
            rh.CloseAll();
            OnlineShutdown();
        }

        // Stale secret reconnect: auth failure, no hang.
        {
            RawHost rh;
            joinerSetup(rh, true);
            rh.peer.Drop(); tick(100); drive(nullptr);
            // host restarted with a different secret, same port
            uint8_t sec2[32];
            for (int i = 0; i < 32; i++) sec2[i] = uint8_t(0x90 + i);
            memcpy(rh.secret, sec2, 32);
            for (int i = 0; i < 16; i++) rh.sid[i] = uint8_t(sec2[i] ^ 0x5A);
            OnlineReconnect();
            rh.Accept();
            drive(&rh.peer);
            CheckTrue("1c: stale-secret reconnect -> AuthFailed PeerGone",
                      gOnline.phase == OnlinePhase::PeerGone &&
                      gOnline.status == OnlineStatus::AuthFailed &&
                      !gOnline.reconnecting);
            rh.CloseAll();
            OnlineShutdown();
        }

        // Joiner deadlines: silent host (handshake) and
        // authenticated-but-no-SYNC both return to PeerGone.
        {
            RawHost rh;
            joinerSetup(rh, true);
            rh.peer.Drop(); tick(100); drive(nullptr);
            OnlineReconnect();
            // accept the socket but never speak HELLO
            OnlineSock silent = OnlineAccept(rh.listener, 3000);
            tick(11000);
            drive(nullptr);
            CheckTrue("1c: handshake timeout -> PeerGone ConnectFailed",
                      gOnline.phase == OnlinePhase::PeerGone &&
                      gOnline.status == OnlineStatus::ConnectFailed &&
                      !gOnline.reconnecting);
            OnlineCloseSock(silent);
            // reconnect, authenticate, but host never sends SYNC
            OnlineReconnect();
            rh.Accept();
            uint8_t id0[32], h0[32];
            std::vector<uint8_t> none;
            computeId(none, id0, h0);
            rh.peer.sess->SetAuthoritativeState(0, id0);
            drive(&rh.peer);
            CheckTrue("1c: joiner syncing before SYNC timeout",
                      gOnline.status == OnlineStatus::Syncing);
            tick(11000);
            drive(nullptr);
            CheckTrue("1c: SYNC timeout -> PeerGone, reconnectable",
                      gOnline.phase == OnlinePhase::PeerGone &&
                      !gOnline.reconnecting);
            rh.CloseAll();
            OnlineShutdown();
        }


        // Draw-offer status side (1C fix round): payload.side
        // is the RESPONDER ("Black/White: D accepts"), for
        // both offerers x both host colours, via SYNC.
        {
            auto drawCase = [&](const char* name, bool hostWhite,
                                uint8_t roleByte, bool wantByWhite,
                                Side wantResponder) {
                RawHost rh;
                joinerSetup(rh, hostWhite);
                rh.peer.Drop(); tick(100); drive(nullptr);
                OnlineReconnect();
                rh.Accept();
                std::vector<uint8_t> none;
                uint8_t id[32], hist[32];
                computeId(none, id, hist);
                rh.peer.sess->SetAuthoritativeState(0, id);
                drive(&rh.peer);
                rh.peer.sess->SetExpectedSyncAck(0, id, hist);
                rh.peer.sess->SendSync(none, 600000, 600000, true,
                                       roleByte, 0, 0, id);
                drive(&rh.peer);
                CheckTrue(name,
                          drawOfferPending &&
                          drawOfferByWhite == wantByWhite &&
                          gameStatus.code == GS_DRAW_OFFER_OPEN &&
                          gameStatus.payload.side == wantResponder &&
                          rh.peer.Has(OnlineEventKind::SyncAcked));
                rh.CloseAll();
                OnlineShutdown();
            };
            // host White: role1 host offered (White) -> Black responds
            drawCase("1c-fix-draw: hostW host offered, Black responds",
                     true, 1, true, Side::Black);
            // host White: role2 joiner offered (Black) -> White responds
            drawCase("1c-fix-draw: hostW joiner offered, White responds",
                     true, 2, false, Side::White);
            // host Black: role1 host offered (Black) -> White responds
            drawCase("1c-fix-draw: hostB host offered, White responds",
                     false, 1, false, Side::White);
            // host Black: role2 joiner offered (White) -> Black responds
            drawCase("1c-fix-draw: hostB joiner offered, Black responds",
                     false, 2, true, Side::Black);
        }

        // PONG race (1C fix round, real socket): a PONG that
        // is already in the host's receive buffer before the
        // stale threshold must be read before the stale
        // decision on the first poll after it.
        {
            RawPeer raw; uint8_t secret[32];
            hostSetup(0, raw, secret);
            tick(3000); drive(&raw);   // ping/pong round trip
            CheckTrue("1c-fix-pong: live after round trip",
                      gOnline.sessionLive);
            tick(9000); drive(nullptr);  // host pings; raw silent
            // raw answers now: PONG enters host receive buffer
            // at ~9s, before the 10s threshold - but the host
            // does not poll again until after it.
            raw.PumpRaw(tNow);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            raw.PumpRaw(tNow);  // flush the queued PONG
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            tick(2000);  // first poll is now past the threshold
            OnlinePoll(tNow);
            CheckTrue("1c-fix-pong: buffered PONG read before stale decision",
                      gOnline.sessionLive &&
                      gOnline.phase == OnlinePhase::InGame &&
                      gOnline.peerState == OnlinePeerState::Live);
            raw.Drop();
            OnlineShutdown();
        }

        // Retained generation tuple (1C fix round): capture
        // the live connection's tuple, replace the peer via
        // reconnect, deliver the old tuple - discarded whole.
        {
            RawPeer raw; uint8_t secret[32];
            hostSetup(0, raw, secret);
            OnlineLocalMove(52, 36, 0);
            drive(&raw);
            OnlineTestRetainPeerEvent();
            raw.Drop(); tick(100); drive(nullptr);
            rawRejoin(raw, secret, 1);
            const OnlineEvent* sy = raw.Find(OnlineEventKind::SyncReceived);
            if (sy) {
                uint8_t id[32], hist[32];
                computeId(sy->syncMoves, id, hist);
                raw.sess->SendSyncAck(sy->ply, sy->positionId, hist);
            }
            drive(&raw);
            CheckTrue("1c-fix-gen: replacement generation live",
                      gOnline.sessionLive &&
                      gOnline.phase == OnlinePhase::InGame);
            OnlineStatus stBefore = gOnline.status;
            OnlineTestDeliverRetainedPeerEvent();
            CheckTrue("1c-fix-gen: retained old tuple discarded whole",
                      gOnline.sessionLive &&
                      gOnline.phase == OnlinePhase::InGame &&
                      gOnline.status == stBefore &&
                      moveLog.size() == 1);
            raw.Drop();
            OnlineShutdown();
        }

        // START_ACK window (1C fix round): host clock/status
        // frozen until the joiner acknowledges START; only
        // then Connected + live. Separate from reconnect SYNC.
        {
            RawPeer raw; uint8_t secret[32];
            OnlineShutdown(); Restart(); tick(1000);
            static int startPort = 26000 + int(getpid() % 15000);
            CheckTrue("1c-fix-start: host begins",
                      OnlineHostBegin(0, 1, startPort++, false, ""));
            std::string code = gOnline.connectCode;
            b64dec(code.substr(code.rfind('#') + 1), secret);
            raw.sock = OnlineConnect("127.0.0.1",
                                     uint16_t(gOnline.port), 3000);
            uint8_t zeroSid[16] = {};
            raw.sess = new OnlineSession(false, secret, zeroSid,
                                         TestRng, "Raw");
            raw.chan = new OnlineChannel{raw.sock, raw.sess};
            raw.sess->BeginJoin();
            drive(&raw);
            OnlineHostStartGame();
            drive(&raw);  // START delivered; no ACK yet
            CheckTrue("1c-fix-start: frozen Syncing before START_ACK",
                      gOnline.peerGone && !gOnline.sessionLive &&
                      gOnline.status == OnlineStatus::Syncing &&
                      gOnline.peerState == OnlinePeerState::Syncing &&
                      !OnlineHumanTurn());
            const OnlineEvent* st = raw.Find(OnlineEventKind::StartReceived);
            if (st) raw.sess->SendStartAck(0, st->positionId);
            drive(&raw);
            CheckTrue("1c-fix-start: Connected + live after START_ACK",
                      !gOnline.peerGone && gOnline.sessionLive &&
                      gOnline.status == OnlineStatus::Connected &&
                      gOnline.peerState == OnlinePeerState::Live);
            raw.Drop();
            OnlineShutdown();
        }

        // Waiting-for-Start heartbeat guard (13 Dec 2026,
        // owner directive): no 10s auto-disconnect while the
        // host decides. The wait ends on Start, Leave/Reject,
        // transport drop, or a provably stale heartbeat.
        {
            // Joiner survives 30s of waiting with PONGs
            // flowing; host starts at 30s; game begins.
            RawHost rh;
            OnlineShutdown(); Restart(); tick(1000);
            uint8_t sec[32];
            for (int i = 0; i < 32; i++) sec[i] = uint8_t(0x40 + i);
            CheckTrue("waitstart: raw host listens",
                      rh.Listen(joinPort++, sec));
            std::string code = "127.0.0.1:" + std::to_string(rh.port) +
                               "#" + b64enc(sec, 32);
            CheckTrue("waitstart: joiner begins",
                      OnlineJoinBegin(code, "Youssef"));
            rh.Accept();
            drive(&rh.peer);
            CheckTrue("waitstart: joiner waiting for start",
                      gOnline.phase == OnlinePhase::WaitingStart);
            // ClockSnapshot sentinel (fix round): pre-game
            // PONGs carry no meaningful clock snapshot; the
            // joiner's display clocks must survive 30s of
            // them untouched, then START installs the real
            // game clocks.
            state.wc = 123.0f; state.bc = 456.0f;
            for (int i = 0; i < 15; i++) { tick(2000); drive(&rh.peer, 10); }
            CheckTrue("waitstart: still waiting at 30s, no 10s disconnect",
                      gOnline.phase == OnlinePhase::WaitingStart &&
                      gOnline.status == OnlineStatus::WaitingStart);
            CheckTrue("waitstart: pre-game PONGs leave display clocks untouched",
                      state.wc == 123.0f && state.bc == 456.0f);
            uint8_t id0[32], h0[32];
            std::vector<uint8_t> none;
            computeId(none, id0, h0);
            rh.peer.sess->SetAuthoritativeState(0, id0);
            rh.peer.sess->SendStart(true, 1, id0, 600000, 600000);
            drive(&rh.peer);
            CheckTrue("waitstart: late START begins the game",
                      gOnline.phase == OnlinePhase::InGame &&
                      gOnline.peerState == OnlinePeerState::Live);
            CheckTrue("waitstart: START installs the real game clocks",
                      state.wc == 600.0f && state.bc == 600.0f);
            rh.CloseAll();
            OnlineShutdown();
        }
        {
            // Joiner: host vanishes silently pre-game (socket
            // open, no PONGs) -> stale heartbeat ends the wait.
            RawHost rh;
            OnlineShutdown(); Restart(); tick(1000);
            uint8_t sec[32];
            for (int i = 0; i < 32; i++) sec[i] = uint8_t(0x40 + i);
            rh.Listen(joinPort++, sec);
            std::string code = "127.0.0.1:" + std::to_string(rh.port) +
                               "#" + b64enc(sec, 32);
            OnlineJoinBegin(code, "Youssef");
            rh.Accept();
            drive(&rh.peer);
            CheckTrue("waitstart-stale: waiting before silence",
                      gOnline.phase == OnlinePhase::WaitingStart);
            tick(3000); drive(&rh.peer, 10);  // PONG baseline
            tick(11000); drive(nullptr);      // host silent >10s
            CheckTrue("waitstart-stale: stale heartbeat -> Failed HostEnded",
                      gOnline.phase == OnlinePhase::Failed &&
                      gOnline.status == OnlineStatus::HostEnded);
            rh.CloseAll();
            OnlineShutdown();
        }
        {
            // Out-of-order: START lands in the joiner's
            // receive buffer after the stale threshold but
            // before its next poll - the buffered START is
            // read first (ServicePeerChannel precedes every
            // stale decision), so the game begins.
            RawHost rh;
            OnlineShutdown(); Restart(); tick(1000);
            uint8_t sec[32];
            for (int i = 0; i < 32; i++) sec[i] = uint8_t(0x40 + i);
            rh.Listen(joinPort++, sec);
            std::string code = "127.0.0.1:" + std::to_string(rh.port) +
                               "#" + b64enc(sec, 32);
            OnlineJoinBegin(code, "Youssef");
            rh.Accept();
            drive(&rh.peer);
            tick(3000); drive(&rh.peer, 10);  // PONG baseline ~now
            uint8_t id0[32], h0[32];
            std::vector<uint8_t> none;
            computeId(none, id0, h0);
            rh.peer.sess->SetAuthoritativeState(0, id0);
            tick(9000); drive(nullptr);  // joiner pings; host silent
            // host answers: PONG enters the joiner's receive
            // buffer at ~9s, before the threshold - but the
            // joiner does not poll again until after it. The
            // host also presses Start in that window.
            rh.peer.PumpRaw(tNow);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            rh.peer.PumpRaw(tNow);  // flush the queued PONG
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            tick(2000);  // first poll is now past the threshold
            rh.peer.sess->SendStart(true, 1, id0, 600000, 600000);
            rh.peer.chan->Flush(tNow, 100);
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            OnlinePoll(tNow);  // buffered PONG + START read first
            // The stale decision must not fire on this poll:
            // either the START already landed (InGame) or the
            // buffered PONG refreshed liveness (still waiting).
            CheckTrue("waitstart-ooo: no stale drop on first poll",
                      gOnline.phase == OnlinePhase::InGame ||
                      gOnline.phase == OnlinePhase::WaitingStart);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            OnlinePoll(tNow);
            drive(&rh.peer, 20);  // frame loop drains the rest
            CheckTrue("waitstart-ooo: buffered START beats stale decision",
                      gOnline.phase == OnlinePhase::InGame &&
                      gOnline.peerState == OnlinePeerState::Live);
            rh.CloseAll();
            OnlineShutdown();
        }
        {
            // Host side: PeerWaiting survives 30s with the
            // joiner answering PINGs; late Start works. Then
            // a second wait where the joiner goes silent:
            // stale heartbeat returns the host to Hosting.
            RawPeer raw; uint8_t secret[32];
            OnlineShutdown(); Restart(); tick(1000);
            static int waitPort = 28000 + int(getpid() % 15000);
            CheckTrue("waitstart-host: host begins",
                      OnlineHostBegin(0, 1, waitPort++, false, ""));
            std::string code = gOnline.connectCode;
            b64dec(code.substr(code.rfind('#') + 1), secret);
            raw.sock = OnlineConnect("127.0.0.1",
                                     uint16_t(gOnline.port), 3000);
            uint8_t zeroSid[16] = {};
            raw.sess = new OnlineSession(false, secret, zeroSid,
                                         TestRng, "Raw");
            raw.chan = new OnlineChannel{raw.sock, raw.sess};
            raw.sess->BeginJoin();
            drive(&raw);
            CheckTrue("waitstart-host: PeerWaiting after auth",
                      gOnline.phase == OnlinePhase::PeerWaiting);
            for (int i = 0; i < 15; i++) { tick(2000); drive(&raw, 10); }
            CheckTrue("waitstart-host: still PeerWaiting at 30s",
                      gOnline.phase == OnlinePhase::PeerWaiting);
            OnlineHostStartGame();
            drive(&raw);
            const OnlineEvent* st = raw.Find(OnlineEventKind::StartReceived);
            CheckTrue("waitstart-host: raw got late START", st != nullptr);
            if (st) raw.sess->SendStartAck(0, st->positionId);
            drive(&raw);
            CheckTrue("waitstart-host: live after late START_ACK",
                      gOnline.sessionLive &&
                      gOnline.peerState == OnlinePeerState::Live);
            raw.Drop();
            OnlineShutdown();

            // silent joiner variant
            OnlineShutdown(); Restart(); tick(1000);
            CheckTrue("waitstart-host-stale: host begins",
                      OnlineHostBegin(0, 1, waitPort++, false, ""));
            code = gOnline.connectCode;
            b64dec(code.substr(code.rfind('#') + 1), secret);
            raw.sock = OnlineConnect("127.0.0.1",
                                     uint16_t(gOnline.port), 3000);
            raw.sess = new OnlineSession(false, secret, zeroSid,
                                         TestRng, "Raw");
            raw.chan = new OnlineChannel{raw.sock, raw.sess};
            raw.sess->BeginJoin();
            drive(&raw);
            tick(3000); drive(&raw, 10);  // PONG baseline
            tick(11000); drive(nullptr);  // joiner silent >10s
            CheckTrue("waitstart-host-stale: back to Hosting",
                      gOnline.phase == OnlinePhase::Hosting &&
                      gOnline.status == OnlineStatus::HostingWait &&
                      gOnline.peerState == OnlinePeerState::NoPeer);
            raw.Drop();
            OnlineShutdown();
        }
        {
            // Ordering race (fix round): a fresh joiner
            // completes authentication on the very poll that
            // retires the stale PeerWaiting peer. The stale
            // retirement runs before pending processing, so
            // the candidate sees the freed slot and is
            // accepted - not OB_REJECTED against a peer that
            // is already gone.
            RawPeer raw, raw2; uint8_t secret[32];
            OnlineShutdown(); Restart(); tick(1000);
            static int racePort = 30000 + int(getpid() % 15000);
            CheckTrue("waitstart-race: host begins",
                      OnlineHostBegin(0, 1, racePort++, false, ""));
            std::string code = gOnline.connectCode;
            b64dec(code.substr(code.rfind('#') + 1), secret);
            uint8_t zeroSid[16] = {};
            raw.sock = OnlineConnect("127.0.0.1",
                                     uint16_t(gOnline.port), 3000);
            raw.sess = new OnlineSession(false, secret, zeroSid,
                                         TestRng, "Raw");
            raw.chan = new OnlineChannel{raw.sock, raw.sess};
            raw.sess->BeginJoin();
            drive(&raw);
            CheckTrue("waitstart-race: PeerWaiting after auth",
                      gOnline.phase == OnlinePhase::PeerWaiting);
            tick(3000); drive(&raw, 10);  // PONG baseline
            tick(8000);                   // 8s silent, not stale yet
            // raw2 handshakes to its final step: host accepts
            // and challenges on one poll; raw2's proof lands
            // in the host's receive buffer, unprocessed.
            raw2.sock = OnlineConnect("127.0.0.1",
                                      uint16_t(gOnline.port), 3000);
            raw2.sess = new OnlineSession(false, secret, zeroSid,
                                          TestRng, "Raw2");
            raw2.chan = new OnlineChannel{raw2.sock, raw2.sess};
            raw2.sess->BeginJoin();
            raw2.PumpRaw(tNow);
            OnlinePoll(tNow);  // accept + challenge; old peer not stale yet
            raw2.PumpRaw(tNow);
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            raw2.PumpRaw(tNow);  // proof flushed to the host
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            tick(3000);  // old peer now >10s silent: stale
            OnlinePoll(tNow);  // retire stale peer, then auth completes
            CheckTrue("waitstart-race: fresh joiner accepted on retirement poll",
                      gOnline.phase == OnlinePhase::PeerWaiting &&
                      gOnline.peerState == OnlinePeerState::Live &&
                      !raw2.Has(OnlineEventKind::Closed));
            drive(&raw2);
            CheckTrue("waitstart-race: new peer holds the slot",
                      gOnline.phase == OnlinePhase::PeerWaiting);
            OnlineHostStartGame();
            drive(&raw2);
            const OnlineEvent* st = raw2.Find(OnlineEventKind::StartReceived);
            CheckTrue("waitstart-race: new peer got START", st != nullptr);
            if (st) raw2.sess->SendStartAck(0, st->positionId);
            drive(&raw2);
            CheckTrue("waitstart-race: live with the replacement joiner",
                      gOnline.sessionLive &&
                      gOnline.peerState == OnlinePeerState::Live);
            raw.Drop(); raw2.Drop();
            OnlineShutdown();
        }

        // 1D fix: actual mutation boundaries after remote
        // retirement (Failed, board still locally owned).
        // StartGame lives in ui.cpp; its boundary is asserted
        // in ui_tests under the same retired state.
        auto mutationBoundariesBlocked = [&]() {
            size_t plies = moveLog.size();
            GameState before = state;
            // Legal black move (e7-e5) in the actual
            // post-departure position (e4 played): the
            // engine alone would accept it, so only the
            // Online firewall can be what blocks it.
            Move m; m.from = 12; m.to = 28; m.promo = 0;
            m.isEP = false; m.isCastleK = m.isCastleQ = false;
            DoMove(m, true, PAWN_SRC_PLAYER);
            Undo(); Restart();
            bool pgn = ParsePGN("1. d4 d5") == PgnLoadResult::Loaded;
            EnterReview();
            return OnlineSessionActive() && !OnlineActive() &&
                   gOnline.remoteRetired &&
                   moveLog.size() == plies && !pgn && !reviewing &&
                   state.wt == before.wt &&
                   memcmp(state.b, before.b, sizeof state.b) == 0;
        };

        // ================= Batch 1D: terminal / Leave / prefs ==
        // Preference round-trip (host) + Finished funnel +
        // firewall in Finished + PeerLeft retirement: prefs
        // restore only on the host's OWN Leave.
        {
            RawPeer raw; uint8_t secret[32];
            tcIndex = 2; aiEnabled = true; aiPlaysWhite = false;
            hostSetup(0, raw, secret);  // captures tc2/ai-on
            CheckTrue("1d-prefs: online setup overwrote prefs",
                      tcIndex == 0 && !aiEnabled && boardFromOnline);
            OnlineLocalMove(52, 36, 0);
            drive(&raw);
            drawOfferPending = true;
            gOnline.proposalPending = true;  // unresolved proposal
            CheckTrue("1d-term: local resign recorded",
                      OnlineLocalResign());
            CheckTrue("1d-term: Finished+Live, offer cleared, "
                      "proposal NOT cleared by terminal alone",
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.peerState == OnlinePeerState::Live &&
                      gOnline.status == OnlineStatus::GameFinished &&
                      !drawOfferPending && gOnline.proposalPending);
            Restart(); Undo();
            bool pgnBlocked = ParsePGN("1. d4 d5") == PgnLoadResult::OnlineLocked;
            EnterReview();
            CheckTrue("1d-term: firewall holds in Finished",
                      moveLog.size() == 1 && OnlineActive() &&
                      pgnBlocked && !reviewing);
            int hostPort = gOnline.port;
            raw.sess->SendBye(OB_HOST_EXIT);  // joiner leaves
            drive(&raw);
            CheckTrue("1d-leave: joiner Leave -> Finished+Gone PeerLeft",
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.peerState == OnlinePeerState::Gone &&
                      gOnline.status == OnlineStatus::PeerLeft &&
                      OnlineSessionActive());
            CheckTrue("1d-leave: prefs NOT restored by remote leave",
                      tcIndex == 0 && !aiEnabled);
            OnlineSock again = OnlineConnect("127.0.0.1",
                                             uint16_t(hostPort), 500);
            CheckTrue("1d-leave: old code cannot rejoin (no listener)",
                      again == OnlineInvalidSock());
            if (again != OnlineInvalidSock()) OnlineCloseSock(again);
            raw.Drop();
            OnlineShutdown();  // host's own Leave
            CheckTrue("1d-prefs: restored on own Leave, board still online",
                      tcIndex == 2 && aiEnabled && boardFromOnline &&
                      !OnlineSessionActive());
            tcIndex = 3; aiEnabled = false;
            OnlineShutdown();  // no snapshot held
            CheckTrue("1d-prefs: teardown without snapshot overwrites nothing",
                      tcIndex == 3 && !aiEnabled);
        }
        // Joiner Leave live game: host PeerLeft, Failed, no
        // resignation invented.
        {
            RawPeer raw; uint8_t secret[32];
            tcIndex = 1; aiEnabled = true; aiPlaysWhite = false;
            hostSetup(0, raw, secret);
            OnlineLocalMove(52, 36, 0);  // e4 on the owned board
            drive(&raw);
            raw.sess->SendBye(OB_HOST_EXIT);
            drive(&raw);
            CheckTrue("1d-leave: live joiner Leave -> Failed PeerLeft, no result",
                      gOnline.phase == OnlinePhase::Failed &&
                      gOnline.status == OnlineStatus::PeerLeft &&
                      !gameOver && OnlineSessionActive() &&
                      tcIndex == 0 && !aiEnabled);
            CheckTrue("1d-fix: mutation boundaries blocked after PeerLeft",
                      mutationBoundariesBlocked());
            raw.Drop();
            OnlineShutdown();
            CheckTrue("1d-prefs: host prefs restored at own Leave",
                      tcIndex == 1 && aiEnabled);
        }
        // Host leaves live game: joiner HostEnded, Failed, no
        // Reconnect, prefs held until joiner's own Leave.
        {
            RawHost rh;
            tcIndex = 2; aiEnabled = true; aiPlaysWhite = false;
            joinerSetup(rh, true);
            CheckTrue("1d-prefs: joiner setup overwrote prefs",
                      tcIndex == 0 && !aiEnabled && boardFromOnline);
            {
                std::vector<uint8_t> m1 = {52, 36, 0};
                uint8_t id[32], hist[32];
                computeId(m1, id, hist);
                rh.peer.sess->SetAuthoritativeState(1, id);
                rh.peer.sess->SendCommit(52, 36, 0, 1, id,
                                         599000, 600000);
                drive(&rh.peer);
            }
            rh.peer.sess->SendBye(OB_HOST_EXIT);
            drive(&rh.peer);
            CheckTrue("1d-leave: host Leave -> Failed HostEnded, no result",
                      gOnline.phase == OnlinePhase::Failed &&
                      gOnline.status == OnlineStatus::HostEnded &&
                      !gameOver && tcIndex == 0 && !aiEnabled);
            OnlineReconnect();
            CheckTrue("1d-leave: no Reconnect after HostEnded",
                      gOnline.phase == OnlinePhase::Failed &&
                      !gOnline.reconnecting);
            CheckTrue("1d-fix: mutation boundaries blocked after HostEnded",
                      mutationBoundariesBlocked());
            rh.CloseAll();
            OnlineShutdown();
            CheckTrue("1d-prefs: joiner prefs restored at own Leave",
                      tcIndex == 2 && aiEnabled && boardFromOnline);
        }
        // Cable drop in Finished stays reconnectable; terminal
        // SYNC re-carried; ack lands Finished+Live (host side).
        {
            RawPeer raw; uint8_t secret[32];
            hostSetup(0, raw, secret);
            OnlineLocalMove(52, 36, 0);
            drive(&raw);
            OnlineLocalResign();
            drive(&raw);
            raw.Drop(); tick(100); drive(nullptr);
            CheckTrue("1d-term: cable drop -> Finished+Gone PeerGone",
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.peerState == OnlinePeerState::Gone &&
                      gOnline.status == OnlineStatus::PeerGone);
            rawRejoin(raw, secret, 1);
            const OnlineEvent* sy = raw.Find(OnlineEventKind::SyncReceived);
            CheckTrue("1d-term: terminal SYNC re-carried after drop",
                      sy && sy->syncTerminal == 3 &&
                      gOnline.phase == OnlinePhase::Finished);
            if (sy) {
                uint8_t id[32], hist[32];
                computeId(sy->syncMoves, id, hist);
                raw.sess->SendSyncAck(sy->ply, sy->positionId, hist);
            }
            drive(&raw);
            CheckTrue("1d-term: ack -> Finished+Live, never InGame",
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.peerState == OnlinePeerState::Live &&
                      gOnline.status == OnlineStatus::GameFinished);
            // heartbeat stale in Finished+Live -> Finished+Gone
            tick(12000); drive(nullptr);
            CheckTrue("1d-term: stale peer in Finished -> Finished+Gone",
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.peerState == OnlinePeerState::Gone);
            raw.Drop();
            OnlineShutdown();
        }
        // Reconnect after Finished (joiner): proposal survives
        // until terminal SYNC ack, then Finished+Live.
        {
            RawHost rh;
            joinerSetup(rh, true);
            gOnline.proposalPending = true;
            rh.peer.Drop(); tick(100); drive(nullptr);
            OnlineReconnect();
            rh.Accept();
            std::vector<uint8_t> m1 = {52, 36, 0};
            uint8_t id[32], hist[32];
            computeId(m1, id, hist);
            rh.peer.sess->SetAuthoritativeState(1, id);
            drive(&rh.peer);
            CheckTrue("1d-term: proposal kept through reconnect auth",
                      gOnline.proposalPending);
            rh.peer.sess->SetExpectedSyncAck(1, id, hist);
            rh.peer.sess->SendSync(m1, 599000, 600000, false, 0, 3, 1, id);
            drive(&rh.peer);
            CheckTrue("1d-term: terminal SYNC -> Finished+Live, proposal resolved",
                      gOnline.phase == OnlinePhase::Finished &&
                      gOnline.peerState == OnlinePeerState::Live &&
                      gOnline.status == OnlineStatus::GameFinished &&
                      !gOnline.proposalPending && gameOver &&
                      rh.peer.Has(OnlineEventKind::SyncAcked));
            rh.CloseAll();
            OnlineShutdown();
        }
        // Failed Begin restoration (both roles) + cross-role.
        {
            OnlineShutdown(); Restart();
            tcIndex = 2; aiEnabled = true; aiPlaysWhite = false;
            uint16_t bp = 0;
            OnlineSock occ = OnlineListen(0, &bp);
            CheckTrue("1d-prefs: host bind failure returns false",
                      occ != OnlineInvalidSock() &&
                      !OnlineHostBegin(0, 1, bp, false, ""));
            CheckTrue("1d-prefs: failed HostBegin restored prefs",
                      tcIndex == 2 && aiEnabled && !OnlineSessionActive());
            OnlineCloseSock(occ);
            std::string dead = "127.0.0.1:" + std::to_string(bp) +
                               "#" + b64enc((const uint8_t*)"01234567890123456789012345678901", 32);
            CheckTrue("1d-prefs: join connect failure returns false",
                      !OnlineJoinBegin(dead, "Youssef"));
            CheckTrue("1d-prefs: failed JoinBegin restored prefs, Failed shown",
                      tcIndex == 2 && aiEnabled &&
                      gOnline.phase == OnlinePhase::Failed &&
                      gOnline.status == OnlineStatus::ConnectFailed);
            tcIndex = 3; aiEnabled = false;
            OnlineShutdown();
            CheckTrue("1d-prefs: Failed Leave overwrites nothing",
                      tcIndex == 3 && !aiEnabled);
            // cross-role: Host -> restore -> Join -> restore
            tcIndex = 2; aiEnabled = true;
            RawPeer raw; uint8_t secret[32];
            hostSetup(0, raw, secret);
            raw.Drop(); OnlineShutdown();
            CheckTrue("1d-prefs: cross-role host leg restored",
                      tcIndex == 2 && aiEnabled);
            RawHost rh;
            joinerSetup(rh, true);
            rh.CloseAll(); OnlineShutdown();
            CheckTrue("1d-prefs: cross-role join leg restored originals",
                      tcIndex == 2 && aiEnabled);
        }
        // Peer resign + agreed draw clear a standing offer and
        // enter Finished (funnel completeness).
        {
            RawHost rh;
            joinerSetup(rh, true);
            drawOfferPending = true;
            rh.peer.sess->SendResign();
            drive(&rh.peer);
            CheckTrue("1d-term: peer resign -> Finished, offer cleared",
                      gOnline.phase == OnlinePhase::Finished &&
                      !drawOfferPending && gameResult == "0-1");
            rh.CloseAll(); OnlineShutdown();
        }
        {
            RawPeer raw; uint8_t secret[32];
            hostSetup(0, raw, secret);
            OfferDraw();  // real offer on the wire
            drive(&raw);
            raw.sess->SendDrawAccept();
            drive(&raw);
            CheckTrue("1d-term: agreed draw -> Finished, offer cleared",
                      gOnline.phase == OnlinePhase::Finished &&
                      !drawOfferPending && gameResult == "1/2-1/2");
            raw.Drop(); OnlineShutdown();
        }


        // ---------- protocol-level 1C ----------
        {
            uint8_t secret[32];
            for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);
            // D3 ordering over real channels: SYNC_ACK and an
            // immediate MOVE_PROPOSE share one ordered FIFO;
            // the host must process ACK before proposal.
            uint16_t port = 0;
            OnlineSock listener = OnlineListen(0, &port);
            OnlineSock cs = OnlineConnect("127.0.0.1", port, 3000);
            OnlineSock hs = OnlineAccept(listener, 3000);
            uint8_t sid[16];
            for (int i = 0; i < 16; i++) sid[i] = uint8_t(secret[i] ^ 0x5A);
            OnlineSession hostS(true, secret, sid, TestRng, "Host");
            OnlineSession joinS(false, secret, sid, TestRng, "Raw");
            OnlineChannel hChan{hs, &hostS}, jChan{cs, &joinS};
            std::vector<uint8_t> m1 = {52, 36, 0};
            uint8_t id1[32], h1[32];
            computeId(m1, id1, h1);
            hostS.SetAuthoritativeState(1, id1);
            joinS.SetLastKnownPly(1);
            hostS.BeginHost();
            joinS.BeginJoin();
            uint64_t now = tNow;
            for (int i = 0; i < 60; i++) {
                hChan.Pump(now, 0); jChan.Pump(now, 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            hostS.DrainEvents(); joinS.DrainEvents();
            hostS.SetExpectedSyncAck(1, id1, h1);
            hostS.SendSync(m1, 599000, 600000, false, 0, 0, 1, id1);
            for (int i = 0; i < 60; i++) {
                hChan.Pump(now, 0); jChan.Pump(now, 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            joinS.DrainEvents();
            CheckTrue("1c-d3: ACK queued", joinS.SendSyncAck(1, id1, h1));
            joinS.SendPropose(12, 28, 0, 1, id1);  // immediately after
            for (int i = 0; i < 60; i++) {
                jChan.Pump(now, 0); hChan.Pump(now, 0);
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            auto hev = hostS.DrainEvents();
            int ackAt = -1, propAt = -1;
            for (int i = 0; i < (int)hev.size(); i++) {
                if (hev[i].kind == OnlineEventKind::SyncAcked) ackAt = i;
                if (hev[i].kind == OnlineEventKind::ProposeReceived) propAt = i;
            }
            CheckTrue("1c-d3: host processes ACK before proposal (real FIFO)",
                      ackAt >= 0 && propAt > ackAt);
            OnlineCloseSock(cs); OnlineCloseSock(hs);
            OnlineCloseSock(listener);
        }
        {
            // Heartbeat: only a valid PONG stamps liveness.
            uint8_t secret[32];
            for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);
            Pair p(secret, "Youssef");
            p.Handshake();
            uint8_t id0[32], h0[32];
            std::vector<uint8_t> none;
            computeId(none, id0, h0);
            p.host.SetAuthoritativeState(0, id0);
            p.host.SendStart(true, 1, id0, 600000, 600000);
            Pump(p.host, p.joiner, p.now);
            p.joiner.DrainEvents();
            p.joiner.SendStartAck(0, id0);
            Pump(p.host, p.joiner, p.now);
            p.host.DrainEvents(); p.joiner.DrainEvents();
            // arbitrary inbound (draw offer) is not PONG evidence
            p.joiner.SendDrawOffer();
            std::vector<uint8_t> bytes = p.joiner.TakeOutbox();
            p.host.Feed(bytes, 50000);
            CheckTrue("1c-hb: arbitrary inbound does not stamp PONG",
                      p.host.LastPongMs() == 0 &&
                      p.host.LastInboundMs() == 50000);
            p.host.DrainEvents();
            p.host.SendPing(77);
            bytes = p.host.TakeOutbox();
            p.joiner.Feed(bytes, 51000);
            bytes = p.joiner.TakeOutbox();
            p.host.Feed(bytes, 51500);
            CheckTrue("1c-hb: valid PONG stamps liveness",
                      p.host.LastPongMs() == 51500);
            CheckTrue("1c-hb: PongReceived event raised",
                      HasKind(p.host.DrainEvents(),
                              OnlineEventKind::PongReceived));
            // reserved terminal code 5 is a violation
            Pair q(secret, "Youssef");
            q.joiner.SetLastKnownPly(1);
            q.host.BeginHost(); q.joiner.BeginJoin();
            Pump(q.host, q.joiner, q.now);
            q.host.DrainEvents(); q.joiner.DrainEvents();
            std::vector<uint8_t> m1 = {52, 36, 0};
            uint8_t id1[32], h1[32];
            computeId(m1, id1, h1);
            q.host.SetExpectedSyncAck(1, id1, h1);
            q.host.SendSync(m1, 599000, 600000, false, 0, 5, 1, id1);
            Pump(q.host, q.joiner, q.now);
            auto jev = q.joiner.DrainEvents();
            CheckTrue("1c-term: reserved code5 rejected at protocol",
                      HasKind(jev, OnlineEventKind::Violation) &&
                      !HasKind(jev, OnlineEventKind::SyncReceived));
        }
        {
            // Draw-seed protocol gates: seeded role validates
            // accept/decline from the correct side only.
            uint8_t secret[32];
            for (int i = 0; i < 32; i++) secret[i] = uint8_t(0xA0 + i);
            auto livePair = [&](Pair& p) {
                p.Handshake();
                uint8_t id0[32], h0[32];
                std::vector<uint8_t> none;
                computeId(none, id0, h0);
                p.host.SetAuthoritativeState(0, id0);
                p.host.SendStart(true, 1, id0, 600000, 600000);
                Pump(p.host, p.joiner, p.now);
                p.joiner.DrainEvents();
                p.joiner.SendStartAck(0, id0);
                Pump(p.host, p.joiner, p.now);
                p.host.DrainEvents(); p.joiner.DrainEvents();
            };
            { Pair p(secret, "Youssef"); livePair(p);
              p.host.SeedDrawOffer(2);  // joiner offered
              CheckTrue("1c-draw: seeded host accept sends",
                        p.host.SendDrawAccept()); }
            { Pair p(secret, "Youssef"); livePair(p);
              p.host.SeedDrawOffer(2);
              CheckTrue("1c-draw: seeded host decline sends",
                        p.host.SendDrawDecline()); }
            { Pair p(secret, "Youssef"); livePair(p);
              p.host.SeedDrawOffer(1);  // host's own offer
              CheckTrue("1c-draw: host cannot accept own seeded offer",
                        !p.host.SendDrawAccept()); }
            { Pair p(secret, "Youssef"); livePair(p);
              CheckTrue("1c-draw: unseeded host accept refused",
                        !p.host.SendDrawAccept()); }
        }
        OnlineShutdown();
        Restart();
    }

    printf("online: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed;
}
