// Staunton online - game integration manager (Phase B). Owns the
// listener/connection state machine, the UPnP mapping, the
// connect code, and the bridge between OnlineSession events and
// the live game (DoMove, clocks, position history). ui.cpp talks
// to this header only; the protocol/transport layers stay below.
#pragma once
#include <cstdint>
#include <string>

// Online time controls (protocol START carries this index):
//   0 = None, 1 = 10+0, 2 = 15+10, 3 = 30+0
// Batch 4B (D6): identities are named; the numeric values are
// wire-visible and must never reorder. ONLINE_TC_COUNT is the
// shared compile-time extent the name/definition tables in
// online_game.cpp are checked against.
enum OnlineTcId { ONLINE_TC_NONE = 0, ONLINE_TC_10_0 = 1, ONLINE_TC_15_10 = 2, ONLINE_TC_30_0 = 3, ONLINE_TC_ID_COUNT = 4 };
constexpr int ONLINE_TC_COUNT = ONLINE_TC_ID_COUNT;
extern const char* const kOnlineTcNames[ONLINE_TC_COUNT];

enum class OnlineRole { Off, Host, Joiner };
enum class OnlinePhase {
    Idle, Hosting, PeerWaiting, Connecting, WaitingStart,
    InGame, PeerGone, Failed,
    Finished, // Batch 1D: terminal game; connection state is
              // the orthogonal OnlinePeerState axis, so
              // Finished+Live / +Gone / +Syncing all exist
              // and a reconnect never revives the game
    Count     // Batch 4C (L18): enumeration sentinel
};
// UI-facing status, mapped to bilingual strings by ui.cpp.
enum class OnlineStatus {
    Clear, HostingWait, UpnpFailed, CgnatWarning, PeerWaiting,
    Connecting, WaitingStart, Connected, PeerGone, Reconnecting,
    BadCode, ConnectFailed, AuthFailed, Rejected, Desync, HostEnded,
    ManualForward, AddrMismatch,
    Syncing,        // reconnect authenticated, SYNC/ACK outstanding (1C)
    LegacySession,  // peer's SYNC terminal semantics predate 1C (1C)
    PeerLeft,       // joiner intentionally left: final (1D D4b)
    GameFinished,   // terminal, connected: Leave when ready (1D)
    Count           // Batch 4C (L18): enumeration sentinel - not a status
};

// Explicit peer-connection states (Batch 1C, D4): replacement
// decisions read THIS, never sessionLive alone - a syncing
// candidate must not be displaced for not being live yet.
enum class OnlinePeerState {
    NoPeer,         // no peer connection (hosting / idle)
    Authenticating, // connection exists, handshake incomplete
    Syncing,        // authenticated, SYNC/ACK cycle outstanding
    Live,           // acknowledged: gameplay may flow
    Gone,           // peer declared gone; reconnectable
    Failed          // desync/legacy/timeout poisoned this generation
};

struct OnlineGameState {
    OnlineRole role = OnlineRole::Off;
    OnlinePhase phase = OnlinePhase::Idle;
    OnlineStatus status = OnlineStatus::Clear;
    bool localIsWhite = true;
    bool peerGone = false;
    bool upnpOk = false;
    bool cgnat = false;
    bool publicMode = true;    // host: the code targets internet
                               // play (false = same-network only)
    std::string peerName;
    std::string connectCode;   // host: the code to share
    std::string externalIp;    // host: as encoded in the code
    int port = 51820;
    int tcIndex = ONLINE_TC_10_0; // online TC identity (OnlineTcId)
    int colourChoice = 0;      // host: 0 white, 1 black, 2 random
    bool proposalPending = false;  // joiner: a proposal awaits its commit
    bool sessionLive = false;  // host: the peer has confirmed the
                               // state it plays from (START_ACK on a
                               // fresh game, SYNC_ACK on a reconnect);
                               // the host must not move before it
    bool fwdLost = false;      // automatic forwarding was
                               // verified, then lost mid-session:
                               // reconnect may fail (1A round 3)
    bool desynced = false;     // generation-scoped (1C): latched
                               // when a committed move or a SYNC
                               // snapshot fails to apply or verify;
                               // poisons that connection only and
                               // clears when a new generation
                               // authenticates
    OnlinePeerState peerState = OnlinePeerState::NoPeer;
    bool reconnecting = false; // joiner: a reconnect attempt (incl.
                               // its SYNC cycle) is in progress;
                               // duplicate Reconnect is refused
    uint64_t peerGoneSinceMs = 0; // poll clock when PeerGone began
                                  // (0 = not gone); HUD elapsed (D6)
    bool remoteRetired = false; // 1D fix: intentional remote
                                  // Leave retired reconnectability
                                  // but local ownership/presentation
                                  // remain until own Leave. This
                                  // distinguishes a remotely retired
                                  // Failed game (board still owned,
                                  // HUD/pause show HostEnded/PeerLeft)
                                  // from a failed initial connection
                                  // that never owned the game.
};
extern OnlineGameState gOnline;

// Lifecycle (OnlineInit is idempotent). OnlineShutdown is the
// one teardown for every exit route - Leave, Cancel, mode
// switch, window close, process shutdown: idempotent and
// role-independent, it sends BYE, destroys peer/pending/
// listener, removes the UPnP mapping, burns the session secret
// and resets the manager state, whatever role (if any) was
// live. OnlineSessionActive is true from Begin until that
// teardown; the session owns the game for exactly that span
// (Batch 1A contract, audit 10 Dec 2026).
void OnlineInit();
void OnlineShutdown();
bool OnlineSessionActive();

// Batch 1B mutation firewall. While a session owns the game,
// no local-only operation may mutate its board, history,
// clocks or result. The gate sits at the mutation boundary
// (engine.cpp: DoMove/Undo/Restart/ParsePGN/EnterReview),
// not at each shortcut. The session's own mutations - setup,
// commits, SYNC reconstruction - run inside an
// an internal-mutation scope, which is the only allowance.
// That scope type is implementation-private to online_game.cpp
// (1B fix round): no other translation unit can construct the
// allowance, only query the gate.
bool OnlineLocalMutationBlocked();

// Strict dotted-quad IPv4 validation for the manual public-IP
// field (four decimal octets 0-255, nothing else).
bool OnlineValidIpv4(const std::string& s);

// The status shown for a hosting session whose code carries a
// manually entered address (Round 5 review): the address IN THE
// CODE is judged, not the router's - a private/shared manual
// address warns, a UPnP mapping for a DIFFERENT address warns
// differently, an agreeing mapping is ordinary readiness, and
// no mapping means the user forwards the port by hand.
OnlineStatus OnlineManualAddrStatus(bool addrPrivate, bool mapped,
                                    bool addrMatches);

namespace upnp {
// True when the address is NOT globally routable (private,
// loopback, CGNAT shared space, link-local, documentation,
// benchmarking, multicast, reserved). Exposed for the suite.
bool IpIsPrivateOrShared(const std::string& ip);

// Strict dotted-quad parser: exactly four decimal octets,
// each 0-255, no trailing characters. Exposed for the suite.
bool ParseIpv4Strict(const std::string& ip, unsigned octets[4]);

// The three outcomes of asking the router about one exact
// mapping (Round 6 review). NotFound is claimed only for the
// recognised UPnP fault 714 (NoSuchEntryInArray); everything
// else that is not a parseable entry is Unknown, and Unknown
// never authorises adding or deleting anything.
enum class MappingQuery { Found, NotFound, Unknown };

// Parses a GetSpecificPortMappingEntry response body into the
// internal client/port/description it names. Exposed for the
// test suite, together with the classifier below.
bool ParseSpecificMappingEntry(const std::string& body,
                               std::string& clientOut, int& portOut,
                               std::string& descOut,
                               bool* enabledOut = nullptr);
MappingQuery ClassifySpecificEntry(bool answered, bool ok, int faultCode,
                                   const std::string& body,
                                   std::string& clientOut, int& portOut,
                                   std::string& descOut,
                                   bool* enabledOut = nullptr);

// The mapping-creation core against a discovered control URL,
// and whether an ownership record (confirmed or provisional)
// is currently held. Exposed for the suite's fake-router
// regression test of the lost-creation-response path.
bool AddMappingAt(const std::string& controlUrl, const std::string& serviceType,
                  int port, bool& ownedOut, const std::string& marker);
bool RemoveMapping();
bool MappingRecordActive();
void MarkPendingCleanup();
bool ConsumeMappingLost();
bool ConsumeMappingRestored(); // a lost mapping verified again (1B carry-forward)
// Finite-lease renewal, driven from OnlinePoll's clock
// (Batch 1A). Renewal happens only while entitled - an
// active host session holding its listener - and only after
// the entry is re-verified as still ours. A mapping whose
// teardown removal failed is pending cleanup: it is retried
// for removal with backoff, never renewed, so the finite
// lease can actually expire it.
void RenewMappingIfDue(uint64_t nowMs, bool entitled);
void RetryPendingRemoval(uint64_t nowMs);
} // namespace upnp

// Host flow. OnlineHostBegin creates the session secret, opens
// the listener and, for public play, attempts the UPnP mapping
// (short timeouts; a failure never blocks hosting). The address
// encoded in the connect code follows Brief v3: LAN mode uses
// the local address and skips UPnP entirely; public mode uses a
// manually entered public IP when one is given, else the UPnP
// external address, else the LAN address with the failure
// reported. Address choice is independent of forwarding method:
// the forward-it-yourself status is shown only when a manual
// address is used AND no UPnP mapping was created. Invalid
// arguments (port outside 1024-65535, bad colour/time-control
// index, an invalid nonempty manual address) are rejected.
// Returns false on invalid arguments or when the listener
// itself cannot be opened.
bool OnlineHostBegin(int colourChoice, int tcIndex, int port,
                     bool publicMode, const std::string& manualIp);
void OnlineHostCancel();              // stop hosting / end the session
void OnlineHostStartGame();           // the Start button (PeerWaiting)
void OnlineHostRejectPeer();          // the Reject button (PeerWaiting)

// Joiner flow. The code is "IP:PORT#SECRET" (IPv4). The name is
// the display name sent in HELLO_PROOF.
bool OnlineJoinBegin(const std::string& code, const std::string& name);
void OnlineJoinCancel();
void OnlineReconnect();               // PeerGone -> rejoin with lastKnownPly

// Per-frame service: accepts, pumps channels, enforces the
// pending-connection limits, and applies session events to the
// game. Call from the game's tick with a monotonic millisecond
// clock.
void OnlinePoll(uint64_t nowMs);

// Move routing for the input path. OnlineActive() is true while
// an online game is playable/recoverable (InGame, PeerGone or
// Finished). It deliberately excludes Failed: a remotely retired
// unfinished game is Failed+remoteRetired - gameplay is over but
// local ownership (OnlineSessionActive, the 1B firewall, held
// preferences) persists until the local player's own Leave, while
// a failed initial connection is Failed without remoteRetired and
// never owned the board (1D fix round).
// OnlineHumanTurn()
// is true when the local player may move right now.
// OnlineLocalMove consumes a human move attempt: the host
// validates, commits and applies it; the joiner proposes it and
// applies it when the commit returns. Returns true when the
// online layer took the move (the caller must not apply it too).
bool OnlineActive();
bool OnlineHumanTurn();
bool OnlineLocalMove(int from, int to, int promo);

// Local player's game-ending actions, routed online when
// active. False = refused BEFORE any local state changed
// (Batch 1C, D7): a disconnected joiner's resign/draw, and
// draw actions with no live peer, never record locally. The
// one asymmetry: a disconnected HOST's resignation is an
// authoritative terminal action - recorded with the host's
// own colour, retained without a peer, and carried in the
// next terminal SYNC. It is an explicitly permitted Online
// operation; the 1B firewall is not weakened for it.
bool OnlineLocalResign();
bool OnlineLocalDrawOffer();
bool OnlineLocalDrawAnswer(bool accept);

// The host's authoritative clocks in milliseconds, for commits
// and PONG snapshots.
void OnlineClocksMs(uint32_t& whiteMs, uint32_t& blackMs);

// Clipboard (Windows implementation; a no-op pair elsewhere).
bool OnlineClipboardSet(const std::string& text);
bool OnlineClipboardGet(std::string& out);

// Test hook: skip UPnP (headless match driver).
void OnlineTestDisableUpnp();

// Test hook: drop the peer connection abruptly (no BYE), as a
// crash or a pulled cable would. The local phase becomes
// PeerGone; OnlineReconnect() rejoins.
void OnlineTestDropConnection();

// Test hook (1C generation isolation): deliver a synthetic
// Closed event stamped with a stale generation, as an old
// worker's queued event would arrive after promotion. It must
// be discarded without touching board, clocks or status.
void OnlineTestInjectStaleEvent();

// Test hooks (1C fix round, retained tuple; 1D seam cleanup):
// retain the current (generation, Closed event) ONLY - no
// session pointer, dangling or otherwise - replace the peer,
// then deliver the retained pair; the generation guard itself
// must discard it whole.
void OnlineTestRetainPeerEvent();
void OnlineTestDeliverRetainedPeerEvent();
