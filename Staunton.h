// Staunton - shared header: platform, types, globals, prototypes.
#pragma once

// =====================================================================
#ifdef _WIN32
#include <windows.h>
#endif
#include <GL/glut.h>
#ifndef _WIN32
#include <GL/glx.h> // glXGetProcAddress for the Rich renderer
#endif
// Batch 4C (A5): post-GL-1.1 tokens, each guarded INDIVIDUALLY
// (the presence of one proves nothing about the rest on the
// owner's 1.1-era headers). This header is the single guard site:
// every TU that uses these tokens (rich/scenes/main/ui_text)
// includes Staunton.h before any use, so the guards are in force
// there - verified by include-order sweep in the 4C packet.
#ifndef GL_MULTISAMPLE
#define GL_MULTISAMPLE 0x809D // ARB multisample token; the 1.1-era headers omit it
#endif
// GL 2.0 tokens for the Rich renderer: the same 1.1-era headers
// omit these too; the values are the spec constants, so defining
// them when absent is exact on every implementation.
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif
#ifndef GL_TEXTURE2
#define GL_TEXTURE2 0x84C2
#endif
#ifndef GL_TEXTURE3
#define GL_TEXTURE3 0x84C3
#endif
#ifndef GL_TEXTURE4
#define GL_TEXTURE4 0x84C4
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_VERTEX_SHADER
#define GL_VERTEX_SHADER 0x8B31
#endif
#ifndef GL_FRAGMENT_SHADER
#define GL_FRAGMENT_SHADER 0x8B30
#endif
#ifndef GL_COMPILE_STATUS
#define GL_COMPILE_STATUS 0x8B81
#endif
#ifndef GL_LINK_STATUS
#define GL_LINK_STATUS 0x8B82
#endif

#include <math.h>
#include <string>
#include <map>
#include <vector>
#include <array>
#include <fstream>
#include <sstream>
#include <atomic>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>
using namespace std;

#define STAUNTON_VERSION "v3.0"
const int PAWN = 1, KNIGHT = 2, BISHOP = 3, ROOK = 4, QUEEN = 5, KING = 6;


// ------------------------------ types ------------------------------
struct Settings {
    int musicVol = 35;
    int musicTrack = 0; // the menu music switcher's track index (the audio.cpp track table); clamped to [0, MusicTrackCount()-1] at load; written only after a successful switch
    bool musicAuto = true; // auto-play rotation, on by default - advance to the next track every 3 minutes; toggled from the switcher's caption / the A key
    int sfxVol = 100;
    int shadows = 1;  // 0 off, 1 low, 2 high
    bool anim = true;
    int camSpeed = 1; // 0 slow, 1 normal, 2 fast
    int scene = 0;    // index into SCENES (rendering section)
    int quality = 2;  // 0 Low, 1 Medium, 2 High (Graphics tab)
    bool perf = false; // performance overlay (Graphics tab)
    bool fullscreen = false; // start fullscreen (Graphics tab / F11)
    bool panel = true; // info side plate expanded (Tab toggles)
    bool uianim = true; // UI animations - entrance fades, arrow nudge/pop, promotion spin/hover ease, menu camera drift. Default On so older settings files keep animations
    bool cine = false; // cinematic camera (Graphics tab / V)
    bool rich = false; // Rich renderer: per-pixel PBR-ish lighting (Graphics tab)
    int sceneshadow = 1; // scene shadow map on/off, its own switch (Graphics tab)
    int mapsize = 2048;  // shadow map resolution: 512 / 1024 / 2048 / 4096 (Graphics tab)
    int studymap = 1;    // in Rich, the Study's furniture shadows come from the shadow map (1) or the stencil pass (0) - an A/B switch kept until the map passes the owner's motion gate
    int snapmode = -1;   // texel-snap investigation key: -1 = the config table's policy, 0 = unsnapped, 1 = snapped, 2 = snapped + sub-texel sampling correction
    int perftiming = 0;  // per-pass GPU profiler gate (settings.txt only, no menu row): 0 = off - every profiler entry point returns on this one test and no timer query is ever issued
    int bench = 0;       // deterministic benchmark request (settings.txt only, no menu row): one-shot - a 1 is latched at startup, immediately consumed back to 0 on disk and verified, and that one launch runs the fixed benchmark (all four scenes, fixed camera, frozen scene-animation clock, uncapped) and writes benchlog.csv. 0 = the game starts exactly as before
    int benchmatrix = 0; // settings-audit matrix request (settings.txt only, alongside bench=1): one-shot like bench - the run cycles the audit's graphics configurations itself (see BenchMatrix in main.cpp) instead of measuring only the launched configuration. Consumed and cleared with the bench flag
    char benchlabel[64] = ""; // the benchmark's build label (settings.txt only): written into benchlog.csv so two builds of the same version (e.g. an A/B pair) can be told apart. Empty = the CSV falls back to the version string. Persists like any other setting
    int fpscap = 0;      // frame-rate cap: 0 = 60, 1 = 120, 2 = unlimited (Graphics tab). The render gate lives in DisplayAll; the 16 ms logic timer is not the only redisplay source (mouse motion posts its own), so without a gate the rate runs away while the camera moves
    int post = 1;        // HDR post processing (Graphics tab): 1 = the Rich world renders into a float target and is finished by one composite (bloom, the same ACES curve, gamma, vignette) plus an FXAA pass; 0 = Rich draws straight to the screen. Rich-only; Classic never engages it, and any init failure falls back to the direct Rich path silently
    int hdrmsaa = 4;     // HDR MSAA sample count (0/2/4) - the world renders into a multisample HDR target and resolves into the post texture before the composite. 4 is the provisional default, pending the acceptance gate. Rich + Post only; persisted
    int fxaa = 1;        // the FXAA pass switch (Graphics row), so comparing MSAA with and without FXAA needs no environment variable. The STAUNTON_FXAA=0 diagnostic kill still overrides it. Rich + Post only; persisted
    int aniso = 8;       // anisotropic filtering REQUESTED value (1 = off, 2/4/8) - the hardware may honour less; the effective value is computed from capability and never written back over the request. Both renderers (shared texture loaders); persisted
    int boarddetail = 1; // the generated wood detail normal on the board (Rich only; board only - on the frame it moired; the ARM grain roughness covers both and is NOT toggled by this); persisted
    int autopreset = 0;  // 1 = the active preset state is Recommended (picked on the Preset row, or applied by the first run); cleared the moment a bundled option's value actually changes by hand - never by the game itself after that first application
    int rectier = 0;     // the tier RecommendTier() last resolved to (0 Low .. 3 Very High) - meaningful only while autopreset is 1; persisted so the Recommended label survives restarts without re-guessing the hardware
    int resw = 0;        // the resolution preference - (0,0) = Native; validated at load as an exact ladder pair (RES_LADDER), anything else resolves to Native for the session. A preference is NOT an applied mode and NOT a confirmation
    int resh = 0;        // see resw
    int confw = 0;       // the fullscreen confirmation record - the mode the user accepted: dimensions...
    int confh = 0;       // ...height
    int confbpp = 0;     // ...bit depth
    int confrate = 0;    // ...and rate identity: >0 = that many Hz, -1 = the hardware-default option was the accepted one, 0 = no record
    string confmon;      // ...on this physical monitor (its device-interface name, from the two-level EnumDisplayDevicesA); empty = no record. Compared complete and exact - a truncated or missing identity means confirmation required
    int culltight = 0;   // tight-cascade caster culling (a Graphics option): 0 = off (the default) - the tight map receives every caster; 1 = casters certainly outside the tight frustum are skipped in the tight passes only. Pixel-identical either way; it only avoids drawing what the tight map cannot see
};
struct GameState {
    int b[64] = {0};
    bool wt = true;
    int castling = 15;     // bits: 1 WK, 2 WQ, 4 BK, 8 BQ
    int ep = -1;
    int half = 0;
    float wc = 0.0f, bc = 0.0f;
};
// Batch 2B (D1): the local game's starting-position record. A
// standard game carries the standard start with fromFen=false; a
// FEN import carries the validated set-up position (clocks filled
// from the imported time control) and its fullmove number. It is
// ply 0's identity: BuildPGN numbering/tags, HUD rows and the
// captured-tray baselines all derive from it. Restart() clears it
// back to standard (online setup reaches Restart too, so no
// set-up record ever leaks into a session game).
struct GameSetup {
    bool fromFen = false;
    GameState initial;
    int fullmove = 1;
};
extern GameSetup gameSetup;
struct Move {
    int from, to;
    int promo;
    bool isEP;
    bool isCastleK, isCastleQ;
};
struct AnimState {
    bool active = false;
    int code = 0;
    int from = -1, to = -1;
    int capturedCode = 0;
    int capturedSq = -1;
    bool castle = false;
    int rookFrom = -1, rookTo = -1, rookCode = 0;
    float t = 0.0f, dur = 0.3f, hop = 0.2f;
};
struct CapFlight {
    bool active = false;
    int code = 0;
    float sx = 0, sz = 0, tx = 0, tz = 0;
    float t = 0.0f, dur = 0.6f;
};
// Batch 4B (D6): a time control's identity is an enum value, not
// its table position or its display name. The numeric values are
// the persisted/wire-adjacent indices and must never reorder.
enum TcId { TC_10_0 = 0, TC_5_0 = 1, TC_3_2 = 2, TC_5_3 = 3, TC_15_10 = 4, TC_NO_CLOCK = 5, TC_ID_COUNT = 6 };
struct TimeControl { TcId id; const char* name; float base; float inc; };
// Batch 4B (D2 as amended): domain counts are shared compile-time
// extents declared once here; each defining TU writes its table
// unsized and static_asserts the actual initializer count, so a
// table/count drift fails compilation in either direction.
constexpr int TC_COUNT = TC_ID_COUNT;
constexpr int THEME_COUNT = 4;
constexpr int SCENE_COUNT = 4;
constexpr int RES_LADDER_COUNT = 7;
constexpr int MUSIC_TRACK_COUNT = 5;
struct Theme { const char* name; float light[3]; float dark[3]; float frame[3]; float coord[3]; };
enum UiState { UI_MENU, UI_CONTROLS, UI_GAME, UI_SETTINGS, UI_GRAPHICS, UI_TESTS };
typedef GLuint (*PFNCREATESHADER)(GLenum);
typedef void (*PFNSHADERSOURCE)(GLuint, GLsizei, const char* const*, const GLint*);
typedef void (*PFNCOMPILESHADER)(GLuint);
typedef void (*PFNGETSHADERIV)(GLuint, GLenum, GLint*);
typedef void (*PFNGETSHADERINFOLOG)(GLuint, GLsizei, GLsizei*, char*);
typedef GLuint (*PFNCREATEPROGRAM)(void);
typedef void (*PFNATTACHSHADER)(GLuint, GLuint);
typedef void (*PFNLINKPROGRAM)(GLuint);
typedef void (*PFNGETPROGRAMIV)(GLuint, GLenum, GLint*);
typedef void (*PFNUSEPROGRAM)(GLuint);
typedef GLint (*PFNGETUNIFORMLOC)(GLuint, const char*);
typedef void (*PFNUNIFORM1I)(GLint, GLint);
typedef void (*PFNUNIFORM1F)(GLint, GLfloat);
typedef void (*PFNUNIFORM2F)(GLint, GLfloat, GLfloat);
typedef void (*PFNUNIFORM3F)(GLint, GLfloat, GLfloat, GLfloat);
typedef void (*PFNUNIFORMMATRIX3FV)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void (*PFNUNIFORMMATRIX4FV)(GLint, GLsizei, GLboolean, const GLfloat*);
typedef void (*PFNACTIVETEX)(GLenum);
typedef void (*PFNDELETESHADER)(GLuint);   // init-failure cleanup
typedef void (*PFNDELETEPROGRAM)(GLuint);
struct ObjCorner { float px, py, pz, nx, ny, nz, tu, tv; };
struct ObjCacheHdr { char magic[4]; unsigned ver; long long objSize; long long objMtime; unsigned corners; unsigned recSize; }; // recSize = sizeof(ObjCorner) at write time, so a cache written by a build with a different record layout is rejected instead of silently misread
struct RoomGroup { GLuint list; GLuint tex; GLuint texNor; GLuint texArm; float kd[3]; };
struct RoomModel { vector<RoomGroup> groups; bool ok; float h; float minY; float cx; float cz; float bc[3]; float br; }; // bc/br = the local bounding sphere (centre + radius) from the parsed extents, for tight-cascade caster culling. (The hullPts support points the old marker pass consumed were removed with it, 9 Dec 2026.)
struct SceneDef {
    const char* name;
    float bg[3];
    float lightPos[3];
    float lightCol[3];
    float amb[3];
    float fogCol[3];
    float fogDensity; // 0 = no fog
    int kind;         // 0 none, 1 study, 2 garden, 3 midnight
};
struct LiveScene {
    float lightPos[3], lightCol[3], amb[3], bg[3], fogCol[3];
};

// ------------------------------ globals ------------------------------
extern int perfFrames;
extern int perfWindowStart;
extern int perfLastFrameMs;
extern int perfWorstMs;
extern int perfWorstShown;
extern float perfFps;
extern int aiThinkMs;
extern Settings settings;
extern bool fullscreenOn;
extern int savedWinX;
extern int savedWinY;
extern int savedWinW;
extern int savedWinH;
extern bool musicOn;
extern GameState state;
extern vector<GameState> undoStack;
extern vector<string> positionHistory;
extern vector<string> moveLog;
extern vector<string> coordHistory;
extern vector<Move> currentLegal;
extern bool gameOver;
extern string gameResult;
extern bool started;
// ---------------- language-independent status identity ----------------
// Full-game Arabic, Step 2 (Arabic_Expansion_Status_Enum_Spec.md):
// a status is (code, typed payload); display text is produced only
// at the point of display from (code, payload, committed language)
// through the string table (renderers in ui_text.cpp). No logic
// compares, searches, or parses display text in any language.
enum class Side { White, Black };
inline Side SideOfWt(bool wt) { return wt ? Side::White : Side::Black; } // state.wt: true = White to move
enum GameStatusId {
    GS_NONE = 0,
    GS_SIDE_TO_MOVE, GS_CHECKMATE, GS_STALEMATE, GS_DRAW_FIFTY, GS_DRAW_MATERIAL, GS_DRAW_THREEFOLD,
    GS_RESIGN_ARM, GS_RESIGNED, GS_FLAG_FALL,
    GS_DRAW_DECLINED_ONCE, GS_DRAW_AGREED_AI, GS_DRAW_DECLINED_AI, GS_DRAW_AGREED,
    GS_DRAW_OFFER_WAITING, GS_DRAW_OFFER_OPEN,
    GS_PGN_WRITE_FAILED, GS_PGN_SAVED, GS_PGN_MALFORMED, GS_PGN_NO_MOVES,
    GS_PGN_FAILED_AT, GS_PGN_NOT_FOUND, GS_PGN_LOADED,
    GS_REVIEWING,
    GS_MUSIC_NO_RESPONSE, GS_MUSIC_SAVE_FAILED, GS_MUSIC_TRACK_UNREADABLE,
    GS_MUSIC_OUTPUT_STUCK, GS_MUSIC_SWITCH_RESTORED, GS_MUSIC_SWITCH_STOPPED,
    GS_TC_SET, GS_TC_NEXT_GAME,
    GS_ONLINE_LOCKED, // Batch 1B: a local-only operation refused while a session owns the game
    GS_ONLINE_RECONNECT_FIRST, // Batch 1C: resign/draw refused while disconnected - reconnect first
    GS_PGN_REFUSED, // Batch 2B: a named PGN refusal; the reason rides the payload (PgnRefusalReason)
    GS_COUNT // Batch 4C (L18): enumeration sentinel - not a status; the display test sweeps [0, GS_COUNT)
    // GS_PROMO_CHOICE / GS_HINT fit the census inventory (ST-39/40)
    // but never travel through this channel (spec F3): their
    // identities live at their own draw sites.
};
enum class PgnLoadedEndingKind { SideToMove, WhiteWins, BlackWins, Draw };
// Batch 2B (D6/D9): the typed PGN load outcome every caller
// branches on - never display text, never re-derived from the
// status after the fact.
enum class PgnLoadResult {
    Loaded, OnlineLocked, NotFound, ReadError, TooLarge, Malformed,
    NoMoves, FailedSan, SetupInvalid, ConflictingResult,
    MultipleGames, Variant
};
// The GS_PGN_REFUSED payload reason (D9): one status identity,
// typed reasons rendered EN/AR in ui_text.cpp.
enum class PgnRefusalReason {
    NoReason, SetupInvalid, ConflictingResult, MultipleGames, Variant,
    TooLarge, ReadFailed
};
struct PgnLoadedPayload {
    int moveCount = 0;
    PgnLoadedEndingKind ending = PgnLoadedEndingKind::SideToMove;
    Side sideToMove = Side::White; // meaningful only for SideToMove; the check state is derived at display time, never stored (spec Note C)
};
struct GameStatusPayload {
    Side side = Side::White;   // role per code: side to move / winner / resigner / responder
    bool inCheck = false;      // GS_SIDE_TO_MOVE
    int count = 0;             // GS_PGN_FAILED_AT: moves applied before the failure
    int ply = 0, total = 0;    // GS_REVIEWING
    int tcIndex = 0;           // GS_TC_SET / GS_TC_NEXT_GAME
    string san;                // GS_PGN_FAILED_AT: notation, never translated
    string filename;           // GS_PGN_WRITE_FAILED / _SAVED / _NOT_FOUND (today always "game.pgn")
    PgnLoadedPayload pgn;      // GS_PGN_LOADED
    PgnRefusalReason pgnReason = PgnRefusalReason::NoReason; // GS_PGN_REFUSED
};
struct GameStatus {
    GameStatusId code = GS_SIDE_TO_MOVE;
    GameStatusPayload payload;
};
// The independent end state (spec §0): the board-ending identity,
// held beside gameResult and independent of the displayed status.
// Invariant: gameOver == (gameEnd.kind != GameEndKind::NoEnd).
// Written only by end-producing events; changing the displayed
// status never writes it.
enum class GameEndKind {
    NoEnd, Checkmate, Stalemate, FiftyMove, InsufficientMaterial, Threefold,
    Resignation,          // side = resigner
    FlagFall,             // side = winner
    DrawAgreement, DrawAgreementAI, ImportedResult
};
struct GameEndState {
    GameEndKind kind = GameEndKind::NoEnd;
    Side side = Side::White; // winner (Checkmate/FlagFall) or resigner (Resignation)
    // The imported result kind, meaningful only when
    // kind == ImportedResult (Step 2 fix round): the token-ended
    // game's winner/draw lives HERE, in the end state - not in
    // GS_PGN_LOADED's payload - so the game-over panel still
    // renders the imported result after the displayed status is
    // replaced. Rides the same snapshot carriers as the rest of
    // this struct (ParsePGN's Snap, the review backup pair,
    // g_gameSnap), which copy GameEndState whole.
    PgnLoadedEndingKind imported = PgnLoadedEndingKind::SideToMove;
};
extern GameStatus gameStatus;
extern GameEndState gameEnd;
void SetGameStatus(GameStatusId code); // assign the code with a fresh payload (engine.cpp)
string GameStatusDisplayIn(const GameStatus& st, const GameEndState& end, int lang); // ui_text.cpp
string GameStatusDisplay(const GameStatus& st, const GameEndState& end); // committed language
// The resolution family (spec §5): a second status channel,
// display-only - no logic anywhere keys on its text.
enum ResStatusId {
    RS_NONE = 0, RS_RESTORED, RS_RECOVERY, RS_NO_DISPLAY, RS_NO_CAPTURE,
    RS_SAVE_FAILED, RS_NO_ORIGINAL, RS_SAVE_REVERTED, RS_STILL_FULLSCREEN,
    RS_WINDOW_FIT, RS_NOT_APPLIED, RS_TOO_BIG, RS_NOT_OFFERED, RS_REFUSED,
    RS_CONFIRM_SAVE_REVERTED, // gap G5 (Step 2): the confirmation-save wording the census and the spec both missed - its own identity rather than a folded text change
    RS_COUNT // Batch 4C (L18): enumeration sentinel
};
struct ResStatus {
    ResStatusId code = RS_NONE;
    int w = 0, h = 0;   // the requested size (payload of the %dx%d families)
    int cw = 0, ch = 0; // the display's ceiling (RS_TOO_BIG)
};
string ResStatusDisplayIn(const ResStatus& rs, int lang); // ui_text.cpp
string ResCountdownDisplayIn(int secs, int lang); // RES-05, count-formatted (addendum §2)
// Pawn status posts (spec §6): a post is (id, payload); dismissal
// and matching compare the identity only, never display text.
enum PawnChoiceId { PCHOICE_AUTOPLAY = 0, PCHOICE_MUSIC, PCHOICE_GUIDER, PCHOICE_GUIDE, PCHOICE_TOUR, PCHOICE_LANGUAGE, PCHOICE_SETTINGS, PCHOICE_COUNT }; // PCHOICE_COUNT: Batch 4C (L18) enumeration sentinel // Batch 2A: generic settings save-failure (dedicated persistence channel)
enum PawnPostId {
    POST_NONE = 0,
    POST_CHOICE_SAVE_FAILED, // payload: choice
    POST_PGN_NOT_FOUND, POST_QUESTION_THIS_PAGE, POST_QUESTION_ON_SETTINGS, POST_QUESTION_AT_MAIN,
    POST_GUIDE_GFX_IN_PROGRESS, POST_GUIDE_SET_IN_PROGRESS, POST_TOUR_IN_PROGRESS,
    POST_MUSIC_NO_RESPONSE, POST_MUSIC_OUTPUT_STUCK, POST_MUSIC_VOLUME_REFUSED,
    POST_MUSIC_SWITCH_STOPPED, POST_MUSIC_SWITCH_RESTORED, POST_TRACK_UNREADABLE,
    POST_GUIDER_RESET, POST_RESET_SAVE_RETRY, POST_RESET_VERIFY_RETRY, POST_RESET_VERIFY_NO_RETRY,
    POST_GUIDE_CONTINUES_HERE, POST_RESET_SAVE_FAILED, POST_TOUR_ENDED,
    POST_TOUR_BEGIN_MAIN,   // payload: again
    POST_GUIDE_BEGIN_HERE,  // payload: page (0 Settings, 1 Graphics), again
    POST_COND_RESET_ARM,    // DERIVED (spec §6.3): identity without storage
    POST_COND_TOUR_PAUSED,  // DERIVED: payload cell 0..8 selects the matrix text
    POST_PGN_LOAD_FAILED,   // Batch 2B (L3): generic PGN load failure - not "not found" unless the file is absent
    POST_COUNT // Batch 4C (L18): enumeration sentinel - not a post
};
struct PawnPostPayload {
    PawnChoiceId choice = PCHOICE_AUTOPLAY;
    bool again = false;
    int page = 0;
    int cell = 0;
};
inline bool operator==(const PawnPostPayload& a, const PawnPostPayload& b) {
    return a.choice == b.choice && a.again == b.again && a.page == b.page && a.cell == b.cell;
}
inline bool operator!=(const PawnPostPayload& a, const PawnPostPayload& b) { return !(a == b); }
string PawnPostDisplayIn(PawnPostId id, const PawnPostPayload& payload, int lang); // ui_text.cpp
extern int selectedFrom;
extern int hoverSq;
extern int lastMoveFrom;
extern int lastMoveTo;
extern bool promoPending;
extern int promoFrom;
extern int promoTo;
extern bool aiEnabled;
extern bool boardFromOnline; // Batch 1D: the displayed board belongs to an online session (set by online setup/SYNC, cleared by a local StartGame or a successful local PGN import (Batch 2B)); the AI tick refuses it even after aiEnabled is restored as a preference
extern bool aiPlaysWhite;
extern int aiLevel;
extern bool aiPending;
extern bool aiAfterAnim;
extern float aiWait;
extern AnimState anim;
extern CapFlight capFlight;
extern unsigned long long g_c0HitsTotal, g_c0MissTotal; // scene-0 cache session totals (scenes.cpp), read by the perf overlay
extern int g_c0LastMiss; // the latest cache-miss reason code, -1 = none yet
extern unsigned long long g_c0MissWhy[6]; // cumulative per-reason cache misses (scenes.cpp) - the self-test driver's evidence
extern unsigned long long g_cullTestedTotal, g_cullSkippedTotal; // culling session totals (scenes.cpp), read by the Tests screen
extern unsigned long long g_smWritesTotal; // total renders into the shared shadow textures (scenes.cpp) - the test driver's proof another scene overwrote them
extern unsigned long long g_c0FlightHitViolations; // cache hits served mid-flight, counted at the decision - the self-test asserts it never moves
extern float promoSpin;
extern int lastTickMs;
extern void OnTimer(int);
extern void KickTimer();
extern int hintFrom;
extern int hintTo;
extern int hintUntilMs;
extern string hintSan; // the standing hint's SAN only (notation, never translated); the display composes it through UIS_ST_40 at draw time (spec §1G/F3)
extern const TimeControl TC_LIST[TC_COUNT];
extern int tcIndex;
extern int activeTc;
extern bool clocksOn;
extern const Theme THEMES[THEME_COUNT];
extern int themeIndex;
extern bool reviewing;
extern int reviewPly;
extern GameState liveBackup;
extern void ExitReview();
extern int EvalBoard(const GameState& s);
extern bool resignArmed;
extern int resignArmUntilMs;
extern bool drawOfferPending;
extern bool drawOfferByWhite;
extern int lastDrawDeclinePly;
extern UiState ui;
extern bool paused;
// the main menu is two pages inside UI_MENU, each with its own
// remembered selection. mainMenuSel starts on New Game.
// Main page stop order: 0 Look cards, 1 New Game, 2 Online,
// 3 Load PGN, 4 Settings, 5 Graphics, 6 Controls, 7 Quit
// (8 = the music switcher). The Quit stop is named here
// because the Pawn's quit dwell and its tests key on it -
// when the Online row joined, a bare 6 silently moved the
// dwell onto Online.
constexpr int MAIN_QUIT_STOP = 7;
enum class MenuPage { Main, NewGame, Online };
extern MenuPage menuPage;
extern int mainMenuSel;
extern int newGameSel;
extern int pauseSel;
extern int controlsReturn;
extern int settingsSel;
extern int settingsReturn;
extern int graphicsSel;
extern int graphicsReturn;
extern int testsSel;
extern int testsReturn;
extern int arrowPopRow;
extern int arrowPopDir;
extern int arrowPopStartMs;
extern bool playAsBlack;
// v1.98.4 (Separation §10): menuStatus is no longer a global
// string sites write and forget. The status line is a mechanism
// owned by pawn.cpp: posts go through the seam (stamped with the
// tick clock and the page-visit generation, expiring after
// 6000 ms or at any page change), and every reader goes through
// the view helper, which derives the two standing conditions
// (the reset-arm confirm, the tour-paused note) from live state
// instead of stored text. See pawn.cpp's status section.
void PawnStatusPost(PawnPostId id, const PawnPostPayload& payload = PawnPostPayload()); // post a transient status (a repost of the same identity refreshes its stamp)
void PawnStatusDismiss(); // dismiss the live transient now (the success-path clears of §10.1c)
void PawnStatusDismissIfPost(PawnPostId id, const PawnPostPayload& payload = PawnPostPayload()); // dismiss the live transient only if it is this site's own note, by (id, payload) - the own-note discipline; reaches the transient store only, never a derived condition (spec F6)
const char* PawnStatusView();
const char* PawnStatusLogical(); // Batch 3A: same standing post, logical order (wrap-then-shape) // the status line's current content, display-ready in the committed language: a standing condition's derived text, else the live transient, else ""
extern const int PST_PAWN[64];
extern const int PST_KNIGHT[64];
extern const int PST_BISHOP[64];
extern const int PST_ROOK[64];
extern const int PST_QUEEN[64];
extern const int PST_KING[64];
extern long long searchDeadlineMs;
extern std::atomic<bool> searchAborted;
extern long searchNodes;
extern const char* BOOK_LINES[];
extern float camTheta;
extern float camPhi;
extern float camDist;
extern float camThetaT;
extern float camPhiT;
extern float camDistT;
extern bool leftDown;
extern bool dragging;
extern int pressX;
extern int pressY;
extern int lastX;
extern int lastY;
extern int winW;
extern int winH;
extern GLUquadric* gQuad;
extern GLuint pieceLists[7];
extern const float MODEL_ROT[7];
extern const float MODEL_SHADOW_R[7];
extern GLuint woodLightTex;
extern GLuint woodDarkTex;
extern GLuint grainTex;
extern GLuint boardArmTex, frameArmTex, boardNorTex; // generated grain ARM maps + the shared detail normal
extern GLuint grassTex;
extern GLuint pieceListsHi[7];
extern GLuint pieceListsLo[7];
extern float MODEL_SHADOW_R_HI[7];
extern float MODEL_SHADOW_R_LO[7];
extern GLuint pieceTexLight[2][7]; // Texture chapter: baked per-piece maps, [tier 0=hi, 1=lo][piece]; 0 = no map for that slot (procedural fallback, diagnosed at load)
extern GLuint pieceTexDark[2][7];
extern GLuint pieceTexLightClassic[2][7]; // Option A (ChatGPT decision, 6 Dec 2026): Classic-presentation derivatives of the canonical maps - Classic samples maps raw (no linearisation), so it binds these; Rich binds the canonical arrays above. 0 = no derivative for that slot (canonical used, diagnosed at load)
extern GLuint pieceTexDarkClassic[2][7];
extern GLuint boardTex;
extern RoomModel rmTable;
extern RoomModel rmArmchair;
extern RoomModel rmShelf;
extern RoomModel rmLamp;
extern RoomModel rmBooks;
extern RoomModel rmFrame;
extern RoomModel rmClock;
extern RoomModel rmSideTable;
extern RoomModel rmVase;
extern RoomModel rmChairMid;
extern RoomModel rmChairCn;
extern RoomModel rmChairMod;
extern RoomModel rmLampMod;
extern RoomModel rmShelf01;
extern RoomModel rmKLounge;
extern RoomModel rmKChair;
extern RoomModel rmKShelf;
extern RoomModel rmKTable;
extern RoomModel rmKLamp;
extern bool roomLoaded;
extern bool baseLoaded;
extern bool hiLoaded;
extern bool loLoaded;
extern const SceneDef SCENES[SCENE_COUNT];
extern float liveLightPos[3];
extern int soloIdx;
// Batch 4A (D2): row counts are shared compile-time extents,
// declared once here so every translation unit sizes layout
// storage and static_asserts against the same value. An
// extern const int would not be usable in another TU's array
// extent or static_assert.
constexpr int PAUSE_ROWS = 7;
constexpr int SETTINGS_ROWS = 12; // six player rows, five Guider rows (6..10), Back
constexpr int GRAPHICS_ROWS = 20; // row 18 is the Guider's guide row, row 19 is Back

// ------------------------------ functions ------------------------------
bool SaveSettings(); // Batch 2A: PID temp + write-through + preserved unknown lines; reports the checked save's end-to-end success (temp write + close + replace) - most callers ignore it; the first-run path checks it
bool SaveSettingsOrStatus(); // Batch 2A L6: value stands for session; failure posts generic persistence status on any screen, success clears that note
bool SettingsParseIntLine(const char* line, const char* key, int& out); // Batch 2A L9 shared robust key=value integer parse (BOM/space tolerant, strtol range-checked)
bool SettingsLineKey(const char* line, string& key); // extract normalized key before '=' (false for comment/blank/malformed)
string SettingsTmpPath(); // this process's settings temp path (PID-suffixed, L8)
bool PersistenceSaveFailed(); // a save failure is standing (startup/perftiming included)
void DiagnosticSceneRichOverrideBegin(bool scene,bool rich); void SceneOverrideClear(); void RichOverrideClear(); // explicit player choice ends only its own env override (M7)
bool SceneOverrideActive(); bool RichOverrideActive();
int SceneOverrideFileValue(); bool RichOverrideFileValue();
void SceneRichOverrideRestore(bool sa,int sv,bool ra,bool rv);
void ApplyPreset(int p); // the nine-option preset bundles (ui.cpp) - non-static so the first run in LoadSettings can apply Recommended before LoadModels
int RecommendTier(); // the hardware guess for the Recommended preset (ui.cpp): renderer string + GLUT-reported display size

// the resolution machinery (main.cpp; the Win32 display-mode core is
// Windows-only). The preference lives in Settings (resw/resh); applied modes,
// the confirmation transaction and restoration live behind these calls so
// ui.cpp never touches a display mode directly.
extern const int RES_LADDER[RES_LADDER_COUNT][2]; // the Resolution row's cycle: {0,0} Native first, then ascending
extern int gNativeDispW, gNativeDispH; // the display size captured at startup BEFORE any mode application - RecommendTier's stable input for the whole session (0 = not captured yet)
void ResApplyChoice(int w, int h); // the Resolution row's entry point: windowed apply+save, Native handling, or the fullscreen confirmation transaction
bool ResConfirmActive(); // a fullscreen mode change is verifying or awaiting the user's answer - input is modal while true
void ResConfirmAnswer(bool keep); // Enter / Esc during the confirmation
int ResConfirmPhase(); // 0 none, 1 verifying, 2 awaiting the answer (the countdown runs once the overlay has been presented)
void ResConfirmPendingSize(int& w, int& h);
int ResConfirmSecondsLeft();
void ResConfirmFramePresented(); // DisplayAll reports the swap of a frame that drew the overlay - the countdown starts at presentation, not at the draw call
void ResConfirmTick(); // DisplayAll drives the verification deadline and the countdown timeout here
string ResStatusText(); // the last resolution problem, rendered in the committed language, for the row's description ("" when none)
bool ResNoticeActive();
string ResNoticeText(); // the standing notice, rendered in the committed language
void ResNoticeDismiss();
bool ResIsConfirmed(int w, int h); // the stored confirmation record matches this size on the current monitor (the one rule, shared by the row text and the apply paths)
bool ResModeOffered(int w, int h); // the current display enumerates a usable mode at this size
bool ResAboveCeiling(int w, int h, int& ceilW, int& ceilH); // the size exceeds the monitor's preferred physical mode (or its fallback ceiling) - refused in fullscreen, by name
bool ResWindowedCapped(); // the stored windowed size does not fit the current monitor's work area
float UiScale();
void UpdateUiScale(bool startup = false);
void ShutdownGame();
void OnlineUiShutdown(); // burns UI-owned online secret copies (ui.cpp); called by ShutdownGame // display restoration, then AIThinkShutdown - every exit path and the window close go through it
void DrawResConfirmOverlay(); // ui.cpp: the modal confirmation prompt, drawn over everything
void MapSizeOverrideClear(); // an explicit mapsize change (Graphics row / preset) ends the STAUNTON_MAPSIZE session override
bool MapSizeOverrideActive(); // Wave 2 (§9.4): the session override's state, for GraphicsAdjust's whole-settings snapshot around the forestall's unified commit
int MapSizeOverrideFileValue(); // the file mapsize the override preserves
void MapSizeOverrideRestore(bool active, int fileValue); // restore a snapshotted override state whole (the forestall commit's rollback)
// Batch 2A fix L7: publication and durability are distinct outcomes.
enum class FileReplaceResult { Failed, PublishedUnconfirmed, PublishedDurable };
FileReplaceResult FileReplaceEx(const char* tmpPath, const char* finalPath); // Failed=before publication (old target survives); PublishedUnconfirmed=new target published but directory durability unconfirmed (callers must NOT roll back as if old survived); PublishedDurable=both
bool FileReplace(const char* tmpPath, const char* finalPath); // true = published (durability durable or unconfirmed), false = not published (old target survives); the shared publish step for checked-temp writers (caches, settings/PGN, diagnostics) - the caller creates and owns the temp, and removes it itself when this returns false
extern bool gFileReplaceFailDirSyncForTest; // test seam: force PublishedUnconfirmed after publication
bool FileSync(FILE* f); // fflush then fsync/_commit; conservative false on any failure
// Batch 5A (L12): diagnostic outputs are explicit-path only and
// publish through a checked temp file beside the target. The temp
// is created exclusively (collision moves to the next candidate),
// so a writer never truncates or removes a file it did not create
// in that call. The old target survives every failure before
// publication; success is reported only after the complete write,
// sync, close and replace.
bool PathHasSuffixCI(const char* path, const char* suffix); // ASCII case-insensitive suffix test; null/empty inputs refuse
bool DiagnosticWriteBytesAtomic(const char* path, const unsigned char* data, size_t size);
bool DiagnosticWritePPM(const char* path, const unsigned char* rgbBottomUp, int w, int h); // validates a .ppm suffix, flips GL's bottom-up rows, then publishes atomically
bool RichWriteEnvAsset(const char* assetPath, vector<vector<unsigned char> >& out, const vector<unsigned char>& irr, int w, int h, int levels, unsigned long long srcHash); // STAUNTON_GGXGEN's writer; declared here so the fixture can pin its explicit-path contract
void LoadSettings();
extern bool benchActive; // defined in main.cpp - latched at startup from the one-shot bench=1 (see BenchConsume there)
extern bool gAnimFreeze; // diagnostic (STAUNTON_AB_DUMP): while set, the scene-animation clock holds at gAnimFreezeT so an A/B capture pair differs only by the marker pass
extern float gAnimFreezeT;
inline float SceneAnimSeconds() { // the scene-visual animation clock (the Study lamp sway, the Midnight moon and braziers, tree sway, motes). Normal play: the live elapsed seconds. Benchmark mode: frozen at phase 0 so every run renders the identical pose. Nothing else reads time through this - the game timer, clocks, AI and frame cap keep the raw elapsed clock. Inline in the header so the normal path carries no cross-unit call
    if (benchActive) return 0.0f;
    if (gAnimFreeze) return gAnimFreezeT;
    return glutGet(GLUT_ELAPSED_TIME) / 1000.0f;
}
float CamFactor();
void ToggleFullscreen();
void MusicStart();
bool MusicToggle(); // false = the device refused the transport change; musicOn is unchanged
bool MusicApplyVolume(); // false = the device refused the new volume (live Settings adjustments report it; track commits check it as part of the load)
// What one auto-play poll completed (Phase 3, Stage 3): the Pawn's
// music reactions key off completions, and a switch that deferred
// at request time completes HERE, ticks later, so the poll reports
// it. manualTo is a deferred MANUAL switch landing; rotatedTo is a
// rotation landing (directly, or a deferred rotation completing).
// -1 = nothing of that kind completed in this poll. The type is
// audio's own - it carries no Pawn dependency.
struct MusPollResult {
    int manualTo = -1;
    int rotatedTo = -1;
};
MusPollResult MusicAutoPoll(int nowMs); // the auto-play rotation tick (OnTimer feeds it the elapsed clock; a no-op while muted or switched off)
void MusicAutoRearm(); // restart the rotation interval (called by the state-changing actions themselves: a successful MusicToggle, the auto-play toggle)
void AudioShutdown();
// the Main-menu music switcher. The track table in audio.cpp
// is the single source of truth for (file, display name). A switch
// is transactional: the new file is parsed and format-validated
// before the playing stream is touched, the old stream is released
// through a checked release, and the new stream is committed in
// the order open -> (pause, if muted) -> volume -> prepare ->
// write. The result says exactly which of those stages decided
// the outcome; on every failure the displayed index stays the old
// track's.
enum class MusSwitchResult { Switched, AbortedParse, AbortedBlocked, FailedRestored, FailedSilent, Deferred };
int MusicTrackCount();
const char* MusicTrackName(int i);
int MusicActiveTrack();
int MusicPendingTrack(); // a deferred switch's target (the stream-age guard), or -1
MusSwitchResult MusicSwitchTrack(int i);
void Snd(int kind);
// generated effects (the Pawn's blips): procedurally built PCM
// submitted through the same effects voice pool as Snd's clips,
// under the same preparation/release rules - but waveOut ONLY:
// no PlayWav fallback, no MessageBeep; failure is silence. The
// samples are copied into the voice's own buffer, which stays
// owned by the voice until its prepared header is safely
// released by the pool's ordinary reuse path.
bool PlaySfxGenerated(const short* samples, unsigned long sampleCount); // 22050 Hz mono 16-bit, scaled by the effects volume like the clips
void StopSfxGenerated(); // stop the voice currently holding a generated buffer (safe release: reset only, the buffer is never freed early); a voice since reused by an ordinary clip is left untouched

// ------------------------------ the Pawn (pawn.cpp) ------------------------------
// Pawn the Guider: one persisted state object, a narrow settings
// interface (main.cpp's loader/serializer never reach into the
// fields), the dialogue/typewriter runtime, the presence pass and
// the reset one-shot. All pawn activity is gated on consent AND
// enablement. Presence lives in the menus; the single exception
// is the guided tour (Phase 2), which puts him in the corner of
// the game page while - and only while - the tour is running.
struct PawnState {
    int consent = 0;    // 0 Unasked / 1 Accepted / 2 Declined (a missing key is Unasked)
    int enabled = 1;    // the Settings on/off, separate from consent; meaningful only when Accepted
    int defer = 0;      // the tour defer question: 0 pending / 1 answered (Phase 2 asks it after the opt-in)
    int lang = -1;      // -1 unset / 0 English (IDs reserved; later locales append)
    int tour = 0;       // the tour's CURRENT-RUN state (Phase 3 split it from its history): 0 Not started / 1 In progress / 2 Naturally Completed / 3 Ended - pawn.cpp's helpers are the only readers/writers
    int beat = 0;       // the packed tutorial record: low byte = the NEXT pending core beat (0 first game, 1 first move, 2 music toggle, 3 scene, 4 hint, 5 core complete); high bits are the one-shot flags (promotion seen, check seen, resume owed) - bit 15 is natural_ever, the tour's sticky natural-completion HISTORY (Phase 3) - pawn.cpp's helpers are the only readers/writers
    int resetArmed = 0; // the one-shot reset flag (pawnreset)
    int guide = 0;      // the packed Settings-guide record (pawnguide, Phase 3; separated in v1.98.4): state, stop cursor, the SHARED offer resolution (bits 6-7 - the one offer lives here, §5 of the Separation brief), the guide_done marker, guide_natural_ever, the Settings jokes' flags and BUGS_SPENT - pawn.cpp's helpers are the only readers/writers
    int stats = 0;      // the stats record (pawnstats, Phase 3): the last-visit day stamp as a local YYYYMMDD value; 0 = never stamped
    int covered = 0;    // the Settings guide's covered record (pawncovered, Wave 2; narrowed in v1.98.4): bit k stands when stop Sk of the Settings guide has been covered - by the guide itself, or (bit 3) by the tour's scene beat; mask 0x3FF (ten stops, bits 0-9) after the separation migration (the loader holds the unified 0x3FFF width until the migration consumes it); the guide reads it for the scene stop's variant line, the tour never reads it
    int guideacc = 0;   // the accident disposition (guideacc, Wave 2): the Graphics guide's G1 eligibility snapshot, written in the same checked transaction that lands the Graphics cursor on G1 - 0 none recorded / 1 Eligible / 2 Already Low; cleared to 0 inside G1's completion transactions
    int guidegfx = 0;   // the packed Graphics-guide record (pawnguidegfx, v1.98.4): state, stop cursor, the accident's flags (ACCIDENT/OWED), the done marker, guide_natural_ever and the budget joke's flag - same packing style as pawnguide, no offer field - pawn.cpp's helpers are the only readers/writers
    int coveredgfx = 0; // the Graphics guide's covered record (pawncoveredgfx, v1.98.4): bit k stands when stop Gk has been covered; mask 0x1F
    int langHome = -1; // Batch 2A M9 (pawnlanghome): -1 no sample outstanding; 0/1 home language recorded in same save as sample flip. Additive pawnfmt=3 key before guideacc. Older build save may drop it (loading compat only)
    int qualityOwed = -1; // Batch 2A M10 (pawnqualityowed): -1 nothing owed; 0..2 prior quality guide accident must restore. Explicit player quality choice supersedes/clears it
};
PawnState& PawnStateRef(); // the one state object (pawn.cpp owns it)
bool PawnSettingsParse(const char* line); // accept one settings.txt line; true when it was a pawn key
int PawnSettingsWrite(FILE* f); // write the pawn keys; returns the fprintf result
void PawnSettingsLoaded(); // post-parse normalization, called once after the whole settings file is read (the legacy tour migration needs pawnbeat's bit 15, which the file may carry after pawntour)
int PawnQualityOwedClearForExplicitChoice(); void PawnQualityOwedRestore(int v); // Batch 2A D3
void PawnTick(int nowMs); // the frame tick (OnTimer feeds it the elapsed clock): dialogue, duck envelope, idle life
void PawnDrawPass(); // presence + bubble, drawn after the page; internally gated to the Main menu page, plus the game page under the tour's strict gate
bool PawnClickAt(float mx, float gy); // the Pawn's own hit regions (bubble, pawn, onboarding chips); true when consumed - menu targets are never inside them
void PawnNoteInput(int nowMs); // any menu input resets the long-idle clock
// the tutorial's event seam (Phase 2): the rest of the game
// reports what happened through these notes and stays ignorant
// of beats; pawn.cpp decides whether an event advances the
// tour, fires a floating line, or means nothing. Sources tag
// who caused the event - only genuine player actions complete
// beats or fire floating lines.
enum { PAWN_SRC_PLAYER = 0, PAWN_SRC_TUTORIAL = 1, PAWN_SRC_SYSTEM = 2 };
void PawnNoteGameStarted(); // a fresh game began through StartGame (ui.cpp) - the Load-PGN path never calls this, so a loaded game is not the tour's first game
void PawnNoteMove(int source, bool promotion, bool givesCheck); // the live-move seam (DoMove in engine.cpp), facts captured around Apply
void PawnNoteMusicToggled(int source); // a keyboard M press actually toggled the music (ui.cpp calls this only when MusicToggle() succeeded)
void PawnNoteSceneChanged(); // the in-game B handler changed the room (ui.cpp, game handler only - review-mode B never calls this)
void PawnNoteHintDisplayed(); // HintService() actually landed a hint on screen (engine.cpp) - the H keypress alone never calls this
// the Settings guide's seams (Phase 3, Stage 2): the focus note
// is fed by EVERY path that can set a family page's selection
// (page entry's initial focus, mouse hover, mouse click,
// keyboard navigation) and carries the raw row; the guide thinks
// in semantic targets, and ui.cpp owns the translation both ways
// (PawnTargetForRow) so a row reorder can never silently
// retarget a chapter. Focus events are player-sourced by
// definition - the note carries no source.
enum {
    PGT_NONE = 0, PGT_SETTINGS_MUSIC, PGT_SETTINGS_CAMERA, PGT_SETTINGS_UIANIM,
    PGT_GRAPHICS_PRESET, PGT_GRAPHICS_QUALITY, PGT_GRAPHICS_RENDERER,
    PGT_GRAPHICS_SHADOWS, PGT_GUIDE_OFFSWITCH,
    PGT_GUIDE_RESET // Stage 3: the Reset row's SECOND membership, riding alongside through PawnTarget2ForRow (Wave 2: the row's primary membership is PGT_NONE - the his-rows chapter is retired, and no consumer of PGT_GUIDE_HIS_ROWS or PGT_GRAPHICS_SCREEN remained, so both constants went with their chapters)
};
void PawnNoteSettingsFocus(int page, int row); // page is UI_SETTINGS or UI_GRAPHICS
int PawnTargetForRow(int page, int row); // a PGT_* target, or PGT_NONE (ui.cpp)
int PawnTarget2ForRow(int page, int row); // a row's SECOND semantic target, or PGT_NONE (ui.cpp); only the Settings Reset row has one (PGT_GUIDE_RESET) - the primary mapping above is the guide's and never moves
void PawnNoteGraphicsAdjusted(int source, int qualityBefore, int qualityAfter); // a Graphics adjustment completed (ui.cpp's GraphicsAdjust, player path only); the guide's quality chapter judges the change by VALUE, so a preset change counts when it moves quality
void PawnNoteGraphicsRich(int source, bool richBefore, bool richAfter); // the same call site's sibling (Stage 3): the renderer value before/after, for the Rich change reaction
void PawnNoteFamilyAdjusted(); // a value-changing player adjustment completed on the current Settings/Graphics page (Stage 3's fiddle counting; ui.cpp calls it only after verifying a real change, so clamped no-ops never reach it)
void PawnNoteResolutionCommitted(); // a resolution change's confirmation transaction committed (main.cpp's commit points; Stage 3 counts it as the family adjustment it is)
void PawnNoteGuideChanged(int page, int row); // a verified value change on a family row, called from exactly the PawnNoteFamilyAdjusted call sites (plus the resolution-commit seam, via PawnNoteResolutionCommitted); Wave 2: pawn.cpp judges the change by ROW equality against the pending stop (page + row), never by target group - stop 7 (Scene detail) is the named exception, judged by value through PawnNoteGraphicsAdjusted
int PawnGuidePendingRow(); // Wave 2: the pending walk stop's row on its home page, or -1 when no stop is pending, the guide is not running, the show is suspended, or the stop's line has not been presented this run (the anchor marker rings exactly this one row)
int PawnGuidePendingRowPage(); // Wave 2: the pending walk stop's home page (UI_SETTINGS / UI_GRAPHICS), or 0 when no stop is pending
bool PawnGuidePendingLineActive(); // the pending stop's line is currently the active dialogue (the anchor marker's full-alpha condition)
int PawnGuideStop7Case(int qualityBefore); // Wave 2 (§9.4): the stop-7 disposition consult for ui.cpp's GraphicsAdjust, called AFTER the adjustment's mutation with the pre-adjustment value captured in qualityBefore passed in - the classification reads only that passed-in value, never the already-mutated setting: 0 = not applicable (stop 7 not pending, the accident already performed, or this adjustment does not move quality), 1 = forestall applies (Eligible, accident not yet performed, quality moves), 2 = the plain Already-Low case; the call also performs the legacy disposition initialization from qualityBefore where the record lacks one
bool PawnGuideForestallCommit(); // Wave 2 (§9.4): the forestall's single checked transaction (forestall disposition + cursor advance + covered bit + disposition cleared, one save); ui.cpp calls it INSTEAD of the plain save when PawnGuideStop7Case returned 1; false = the save failed and nothing committed (ui.cpp restores the whole pre-adjustment settings state)
void PawnNoteManualSwitch(int toTrack); // a manual track switch COMPLETED directly at its request site (ui.cpp's MusicStepTrack); deferred completions arrive through PawnNoteMusicPoll instead
void PawnNoteMusicPoll(const MusPollResult& r); // OnTimer hands each auto-play poll's outcome to the Pawn, between the poll and the tick, so a completion is processed the tick it lands
void PawnNoteMainSelectionChanged(); // the Main-menu selection just changed (ui.cpp's arrow-key, hover and click paths, at the change itself): the Quit dwell restarts - a change between two ticks must not be missed by the tick's sampling (Stage 3 fix round)
void PawnNoteFreshGame(); // a user-facing fresh-game action completed (Stage 3's recorder): New Game vs AI arms the recorder with a fresh snapshot, New Game 2P leaves it disarmed; called at the actions themselves, never inside StartGame/Restart
void PawnNoteGameFinished(); // a game just ended - the recorder's finish observer, called only where gameOver/gameResult have fully settled (DoMove's tail, draw acceptance, after OnTimer's clock checks)
void PawnNoteGameResigned(bool whiteResigned, int plies); // a resignation just settled (engine.cpp's Resign); the snapshot, not the live mode, judges whose resignation it was
void PawnNoteQueenCapture(int source, int capturedCode); // beside PawnNoteGameFinished at DoMove's tail: the mover and the captured piece code, for the recorder's queen fact
void PawnRecorderImportBegin(); // a PGN import transaction begins (engine.cpp's ParsePGN, after its own snapshot): recorder notes are suppressed and the armed state is saved for restore
void PawnRecorderImportEnd(bool success); // the import transaction ends: success leaves the recorder disarmed (a loaded game is never eligible); failure restores the saved state whole
bool PawnPresent(); // he is on screen (or mid-onboarding): consent path allows presence right now
bool PawnSpeaking(); // a line is being delivered (typewriter running)
float PawnDuckGain(); // the music duck envelope's current gain (1 = no duck); audio.cpp's volume funnel multiplies by it
const char* PawnLineText(const char* id); // the English table lookup; nullptr for an unknown id (a missing line never crashes)
int PawnLineCount(); // table size, for the suite's every-line-resolves check
const char* PawnLineIdAt(int i);
const char* PawnLineArAt(int i); // the Arabic table entry by index (Step 4: every line carries one)
// PawnRequestReset outcomes: which stage failed matters,
// because "nothing was changed" is true of only one of them.
enum {
    PAWN_RESET_DONE = 0,          // armed, consumed, saved and verified
    PAWN_RESET_ARM_FAILED = 1,    // the arm save failed: the reset never began and nothing changed
    PAWN_RESET_SAVE_FAILED = 2,   // applied in memory, but the cleared state could not be saved; the armed flag remains in the file for startup recovery
    PAWN_RESET_VERIFY_FAILED = 3, // applied and saved, but the saved file did not verify as the reset state (superseded: verification failure now recovers, see the two outcomes below)
    PAWN_RESET_VERIFY_REARMED = 4,    // verification failed, and the request was successfully re-armed and persisted: startup will retry the reset
    PAWN_RESET_VERIFY_UNCERTAIN = 5,  // verification failed, and re-arming could not be persisted either: whether any reset request survives is uncertain
};
int PawnRequestReset(); // the Settings action: checked arm, then the shared consumer runs immediately; returns a PAWN_RESET_* outcome
bool PawnResetConsume(); // the shared one-shot consumer (Settings action + startup): clears state + runtime, saves + verifies; idempotent
void PawnResetConsumeAtStartup(); // consume an armed flag in InitGraphics, beside the bench one-shot
string PawnSettingsRowLabel(int i); // Settings rows 6..10 (Language / Guider / Reset / tour / guide - the language row moved first in the expansion's Step 3)
const char* PawnSettingsRowDesc(int i); // the pawn rows' description text ("" for rows that have none)
bool PawnSettingsRowAdjustable(int i); // rows 6..10: the language row adjusts whenever no language switch is pending (Step 4 locks it while one pends); the Accepted Guider row adjusts; the tour and guide rows adjust only to flip Resume/End while in progress
void PawnSettingsRowAdjust(int i, int dir); // row 6: REQUEST a language switch (Step 4: the Pawn transition line runs and the commit lands when it completes - the row itself never flips the value); row 7: the consent-gated on/off (never reachable when Unasked/Declined); rows 9/10: flip the presented Resume/End choice
void PawnSettingsRowActivate(int i); // row 8: the momentary reset action (quick confirmation, then the reset); rows 9/10: Start / Resume / End tour|guide / Replay, each behind its checked save
// the Graphics guide's own row (Graphics row 18, v1.98.4 - the
// Separation brief's §4.2): the Settings guide row's mirror,
// Pawn-owned exactly as Settings rows 6-10 are. ui.cpp routes the
// row's label/description/arrows/activation here and never lets
// it reach the value path.
string PawnGraphicsRowLabel(); // the Graphics guide row's label arms (not set up / declined / off / the unanswered-offer arm / Start / Resume / End guide / Completed - Replay)
const char* PawnGraphicsRowDesc(); // the Graphics guide row's description text
bool PawnGraphicsRowAdjustable(); // the arrows flip Resume/End only while the Graphics guide is In progress (consent + enabled gated, as row 9)
void PawnGraphicsRowAdjust(int dir); // flip the presented Resume/End choice (a presentation choice only - nothing is saved)
void PawnGraphicsRowActivate(); // Start / Resume / End guide / Replay, each behind its checked save
bool PawnGuideLockedLeave(int page); // v1.98.5: true while the page's guide is explaining - its Back/Esc is refused and answered on the page (the cut-off lock)
string PawnShapeVisualShared(const string& logical); // the dialogue shaping pipeline (arabic_pipeline.h), exported for the UI's row draws (full-game Arabic, Step 1): logical-order text in, visual-order text out; the string table always stores logical order, shaped strings exist only as this function's return value
// the Pawn's layout: pure geometry in the codebase's layout
// idiom (draw, hit tests and the validator consume the same
// record). Coordinates are overlay pixels, y up from the bottom.
struct PawnLayout {
    float s = 1;
    float cellX0 = 0, cellY0 = 0, cellX1 = 0, cellY1 = 0; // the pawn's 3D viewport cell (bottom-right)
    float bubX0 = 0, bubY0 = 0, bubX1 = 0, bubY1 = 0;     // the speech bubble's maximum rect (bottom strip, left of the pawn)
    float bubTextW = 0;                                   // usable text width inside the bubble
    bool pawnStandsLeft = false; // Wave 2 (W-A): which side of the bubble the Pawn stands on - a FACT set by the layout constructors (true only in ComputePawnLayoutFamily), read by the bubble's anchor branch and its tail alike, so the two can never disagree
};
// the drawn ring record (Wave 2, §11): the band the most recent
// frame's ring draw actually ringed - written by the real draw code
// (ui.cpp's anchor marker, pawn.cpp's beat-0 ring), cleared at the
// head of every frame's pawn draw composition; tests read it, the
// game never branches on it
struct PawnRingShown {
    bool valid = false;
    int page = 0;  // the page the ring drew on (UI_MENU / UI_SETTINGS / UI_GRAPHICS)
    int row = -1;  // the ringed row on a family page; -1 on the Main page (the beat-0 band)
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0; // the ringed band's rect, overlay pixels
};
extern PawnRingShown g_RingShown;
void PawnRingRecordClear(); // valid = false; called at the head of DrawMenu / DrawSettings / DrawGraphics (ui.cpp) and for game frames at the head of PawnDrawPass (pawn.cpp)
PawnLayout ComputePawnLayout(int w, int h);
PawnLayout ComputePawnLayoutFamily(int w, int h, int kind); // the Settings/Graphics family pages (Phase 3): kind 0 = Settings, 1 = Graphics (ComputeSettingsLayout's convention); the placement is measured against the page's OWN content (Stage 2) - the strip above the title on both pages (§6.3, v1.97.0: TOP-only; the margin corner is retired)
PawnLayout ComputePawnLayoutGame(int w, int h); // the game-page layout: the menu geometry raised clear of the game HUD's bottom-centre status plate
int PawnWrapLine(const char* text, int w, int h, string out[4]); // the bubble's word wrap; returns the true line count (Batch 3A: may exceed 4 - the bubble grows, never truncates)
int PawnWrapLineLang(const char* text, int w, int h, int lang, int layout); // true wrapped line count: layout -1=Main, 0=Settings family, 1=Graphics family (Batch 3A fix round)
bool PawnFamilyLineFitsAt(const char* lineId, int homePage, int chipSet, int w, int h, int lang); // the real family fit gate at explicit size/language (tests); chipSet mirrors pawn.cpp PCHIPS_*
// test-facing seams (pawn_tests.cpp): the blip synth and the
// onboarding/flow state, exercised headlessly
int PawnSynthBlip(int mood, int variant, short* out, int cap); // samples written (0 = cap too small); mood: 0 flat, 1 smug, 2 wounded
int PawnFlowStep(); // the onboarding step (0 = none/done)
bool PawnChipsVisible(); // language, Yes/No or Now/Later chips are on screen
Move Mk(int from, int to, int promo = 0, bool ep = false, bool ck = false, bool cq = false);
string SquareName(int sq);
GameState InitialState();
string PositionKey(const GameState& s);
int FindKing(const GameState& s, bool white);
bool IsAttacked(const GameState& s, int sq, bool byWhite);
bool InCheck(const GameState& s, bool white);
void Apply(GameState& s, const Move& m);
void GenPseudo(const GameState& s, bool white, vector<Move>& out);
vector<Move> LegalMoves(const GameState& s, bool white);
bool InsufficientMaterial(const GameState& s);
string Notation(const GameState& s, const Move& m, const vector<Move>& legal);
void EvaluateEnd();
// moveSource tags who made the move for observers that care
// (the Guider's tutorial notes): the player through the live
// input path, or the system (the AI, scripted play) - the
// PAWN_SRC_* values are declared with the Guider's seam below;
// the default is the system side so search-adjacent and test
// callers never masquerade as the player
void DoMove(const Move& m, bool instant = false, int moveSource = 2);
void GameSnapshotSave();    // full game snapshot/restore for the self-test driver - the field set mirrors ParsePGN's, plus liveBackup
bool GameSnapshotRestore();
void Undo();
void Restart();
string GameResult();
string BuildPGN();
void SavePGN();
PgnLoadResult ParsePGN(const string& text);
PgnLoadResult LoadPGN();
string SerializeFEN(const GameState& s, int fullmove); // Batch 2B: canonical FEN (castling in KQkq order)
// Batch 2B (D1): the one captured-tray computation every consumer
// shares (tray draw, tray shadows, capture-flight destination).
// Baselines are the set-up position's piece counts (standard
// counts for a standard game), missing counts clamped at zero so
// promoted extras never go negative. excludeFlight drops the
// in-flight piece from its tray while it flies.
void TrayMissingCounts(bool excludeFlight, int missW[7], int missB[7], int& totalW, int& totalB);
int TraySlotIndex(int capturedCode, const int miss[7], int total); // the captured piece's slot in its tray layout
// Batch 2B test seams for the PGN file paths (D8): each forces
// one stage of LoadPGN/SavePGN to fail so fixtures can assert
// the abort/order contract (PublishedUnconfirmed is forced via
// gFileReplaceFailDirSyncForTest). All default
// false; nothing in the game sets them.
extern bool gPgnTestLoadReadError;
extern bool gPgnTestFailExistingRead;
extern bool gPgnTestFailBackupTemp;
extern bool gPgnTestFailBackupPublish;
extern bool gPgnTestFailNewTemp;
extern bool gPgnTestFailNewPublish;
extern string gPgnSaveOrderForTest; // 'B'/'N' appended as each publish is attempted, in order
int SquareFromName(const string& s, size_t off);
void ShowPly(int ply);
void EnterReview();
void ExitReview();
void ReviewStep(int d);
void Resign();
void OfferDraw();
void GameOverParts(string& title, string& sub);
const int* PSTFor(int t);
int EvalBoard(const GameState& s);
int EvalSide(const GameState& s);
int MoveScore(const GameState& s, const Move& m);
void OrderMoves(const GameState& s, vector<Move>& mv);
void SearchTick();
int Quiescence(GameState& s, int alpha, int beta, int ply); // the ply parameters are part of the real signatures in engine.cpp
int Search(GameState& s, int depth, int alpha, int beta, int ply);
bool TryBookMove(const GameState& pos, const string& hist, Move& out);
bool RootIteration(const GameState& root, int depth, int tolerance, Move& out, int& outScore);
// AI worker thread: the search runs off the main thread on a
// snapshot; the main thread starts it, services it and applies the move
void AIThinkStart();
bool AIThinkBusy();
bool AISearching(); // true while the AI worker holds searchMutex in its computation - the deterministic contention tests assert on it
bool HintSearching(); // true while the hint worker holds searchMutex in its search
// latch-based test synchronization - engine_tests.cpp arms and
// releases these; nothing in the game ever does.
void TestHookArmAIHold(); void TestHookArmHintHold();
bool TestHookAIHeld(); bool TestHookHintHeld(); bool TestHookHintWaiting();
void TestHookReleaseAI(); void TestHookReleaseHint(); void TestHookReleaseAll();
void TestClockSet(long long ms); void TestClockClear();
void AIThinkService();
bool AIPendingMove(Move& out, int& msOut);
void AIPendingConsume();
void AIInvalidate();
void AIThinkShutdown();
void ShowHint();
void HintService(); // applies a finished hint worker's result on the main thread - called from the frame tick beside AIThinkService
void HintInvalidate();
void ApplyCinematic();
void SetTransformations();
void Lathe(float pts[][2], int n);
void PieceColor(int code);
void SetPieceMaterial(int code);
void PawnShape();
void RookShape();
void KnightHead();
void KnightShape(bool white);
void BishopShape(bool white);
void QueenShape();
void KingShape();
float WoodHash(float x, float y);
// every surface texture is uploaded with a CPU-built mip chain
// generated in floating point, and the averaging rule depends on
// what the texture MEANS - colour is averaged in linear light,
// normals as vectors (renormalized, flat fallback), ARM/data as
// raw values. One loader serves all three kinds (the room material
// loader sends Kd, nor and arm through it), so the semantic is
// explicit at every call site.
enum TexSemantic { TEX_COLOUR, TEX_NORMAL, TEX_DATA };
void MakeWoodTexture(GLuint& tex, int S, float baseR, float baseG, float baseB, float darkR, float darkG, float darkB);
void MakeGrainArmTexture(GLuint& tex, float base, float amp, bool boardMap);
void MakeGrainNormalTexture(GLuint& tex, float strength);
void RoughSelfTest();                                                        // diagnostic (STAUNTON_ROUGH_TEST)
void TexturedCube();                                                         // unit cube with per-face normals + UVs
void MakeGrassTexture();
GLuint LoadBmpTexture(const char* path, TexSemantic sem = TEX_COLOUR);
// anisotropy state for the Graphics row - capability-checked
// (GL 4.6 core or ARB/EXT extension), requested vs effective split.
// Detection is LAZY (first texture-helper call): main creates surface
// textures on both sides of InitRichRenderer, so no single init site
// sees the whole set.
int AnisoEffective();
bool AnisoSupported();
void AnisoApplyAll();
bool MipSelfTest();    // STAUNTON_MIP_TEST diagnostic: the numeric chain tests
void MipRenderParityProbe(); // STAUNTON_MIP_TEST diagnostic: magnified-texture render hash (mips on vs STAUNTON_MIPS_OFF)
void AnisoAuditRun();  // STAUNTON_ANISO_AUDIT diagnostic: every registered texture's driver-side value
void InitRichRenderer();
bool RichActive();
bool RichReady();
void RichBegin(bool fogOn, float lampX, float lampY, float lampZ);
void RichEnd();
// the HDR post pipeline (rich.cpp). PostBeginWorld is called at
// the top of OnDisplay, before the clear: it binds the float world
// target and returns true, or binds nothing and returns false (setting
// off, Classic, solo mode, or resources unavailable - the direct Rich
// path then runs exactly as before). PostComposite runs after the
// coordinates draw: bloom, tone map, vignette, FXAA to the screen.
bool PostBeginWorld();
void PostComposite();
bool PostTargetActive(); // the world is rendering into the HDR target this frame (the coordinates draw converts its colours on this)
bool PostReady();        // the post resources initialised (the Graphics label's honest state)
// the HDR MSAA satellite state, for the Graphics row, the
// benchmark's columns and main.cpp's
// GL_MULTISAMPLE handling. Effective = the sample count actually in
// use (0 when the request could not be honoured); Fallback = an
// eligible request was honoured at a lower count or not at all;
// Active = MSAA is eligible and in use under the current renderer /
// post / solo state; FxaaActive likewise for the FXAA pass (the
// STAUNTON_FXAA=0 diagnostic kill included); MsaaBound = the world
// is rendering into the multisample target this frame;
// SkipPresentation consumes the one-frame presentation skip a failed
// resolve raises - DisplayAll must then skip its UI draw and swap.
int PostHdrMsaaEffective();
bool PostHdrMsaaFallback();
bool PostHdrMsaaActive();
bool PostFxaaActive();
bool PostMsaaBound();
bool PostSkipPresentation();
void ShaderFlat();
void ShaderLit();
void RichBindWhite();
void RichRimBegin(); // v1.99.0 (Contrast Brief v4 section 6): the Rich side of the piece rim - arms the shader rim uniforms for the visible piece draw only
void RichRimEnd();
bool ParseObjFast(const char* path, vector<ObjCorner>& out);
bool LoadObjCache(const char* path, vector<ObjCorner>& out);
void SaveObjCache(const char* path, const vector<ObjCorner>& corners);
bool LoadObjAsList(const char* path, GLuint list);
bool LoadObjList(const char* path, GLuint list); // parse/cache/compile an OBJ into a display list (render.cpp)
bool MarkersGetCapturedMatrices(GLdouble mv[16], GLdouble proj[16], GLint vp[4]);
void LoadRoomModels();
void DrawRoomModel(const RoomModel& m);
void LoadTierBase();
void LoadTierHi();
void LoadTierLo();
void EnsureTiersForSettings();
void LoadModels();
GLuint ActivePieceList(int t);
bool UsingNewSet(int t);
// -------------------- selection & highlights: the marker pass --------------------
// World-space marker pass (render.cpp). The pass runs inside
// OnDisplay's world render - after the board, the dressing, the
// pieces and the coordinates, before PostComposite - and draws every
// marker in the world on the board plane with the depth test on and
// depth write off, so the world's own depth buffer cuts every marker
// per-pixel against whatever stands in front of it.
extern bool gMarkersSuppress;             // diagnostics: STAUNTON_NO_MARKERS, and the A/B pair's second render
void MarkersCaptureWorld();               // capture this frame's base modelview/projection/viewport (called after SetTransformations)
void DrawMarkersPass();                   // the world-space pass (called in OnDisplay, before PostComposite)
double MarkersPassAvgUs();                // measured mean CPU cost of the pass (report/diagnostics)
void MarkersPhaseAvgs(double& genUs, double& drawUs, double& primsTested, double& primsEmitted); // cost-diagnosis split: generation+state vs the draw call, prims per frame
bool MarkersDumpPlan(const char* path);   // capture diagnostic: write the last pass's per-square marker plan + projected square centres (image coordinates); false = the plan was not published

void DrawShapeOnly(int code);
void DrawPieceWorld(int code, float wx, float wz, float scale, float yOff);
void DrawPieceAt(int code, int row, int col);
void SceneBox(float cx, float cy, float cz, float sx, float sy, float sz, float r, float g, float b);
void SceneBall(float x, float y, float z, float rad, float r, float g, float b);
void SceneRect(float x0, float z0, float x1, float z1, float y, float r, float g, float b);
void SceneFloor(float y, float half, float r, float g, float b);
void SceneWall(float cx, float cz, float rotDeg, float w, float h, float r, float g, float b);
void SceneWallAt(float cx, float cz, float rotDeg, float w, float h, float baseY, float r, float g, float b);
void ContactShadow(float x, float z, float y, float sx, float sz, float lx, float lz, float strength);
void PlaceRoomModel(const RoomModel& m, float x, float y, float z, float yawDeg, float sx, float sy, float sz);
void ShelfBookRows(float x, float y, float z, float yawDeg, unsigned seed);
void TexBox(float cx, float cy, float cz, float sx, float sy, float sz, float urep, float vrep);
void SceneFloorTex(float x0, float z0, float x1, float z1, float y, GLuint tex, float rep, float r, float g, float b);
void DrawSoloStage();
void DrawScene();
void ApplyBoardShadowMap();
void DrawFrame();
void DrawBoard();
void DrawCapturedTrays();
void CoordGlyph(char ch, float cx, float cz, bool forBlack, float ox, float oy);
void DrawCoordinates();
void ComputeLiveScene(LiveScene& L);
void BuildShadowMatrix(float m[16], float lx, float ly, float lz);
void CastOneShadow(const float m[16], int code, float wx, float wz, float scale, float yOff);
void DrawShadowCasters(const float m[16], bool includeTrays);
void DrawVisiblePieceSet(); // the one shared piece-placement sequence - called by OnDisplay for the visible pieces and by the Rich shadow-map casters, so placement can never drift between a piece and its shadow
extern const float PIECE_RIM_POS[4]; // v1.99.0 (Contrast Brief v4 section 6): the rim light's world position - behind-and-above the board relative to the camera's home side
void PieceRimBegin(); // arms the piece-only rim around the visible piece draw: GL_LIGHT2 (specular-only) for the fixed-function path, the uRim uniform for Rich
void PieceRimEnd();
bool PiecesCastIntoMap(); // Rich + Projected piece shadows + a working map - the pieces cast into the map and the stencil piece pass stands down
void DrawProjectedShadows();
void OnDisplay();
void Text(float x, float y, const string& s, void* font, float r, float g, float b);
int TextWidth(const string& s, void* font);
void TextCentered(float cx, float y, const string& s, void* font, float r, float g, float b);
string ClockText(float seconds);
void DrawHUD();
void DrawPromoPicker();
bool MenuRowIsSetting(int i);
string MenuRowLabel(int i);
bool MainMenuNewGameBand(float& x0, float& y0, float& x1, float& y1); // the Main page's New Game row band in ShellWash geometry - the Guider's start marker rings exactly this rect
void MenuAdjust(int dir);
void StartGame(bool vsAI);
void MenuActivate();
string PauseRowLabel(int i);
// Role-aware PeerGone HUD status text (1C): joiner gets the
// Reconnect instruction, host gets waiting + elapsed - in
// every status, Desync included (1C fix round). Exposed for
// the ui suite's EN/AR assertions.
string OnlinePeerGoneHudText(uint64_t nowMs);
void PauseActivate();
string SettingsRowLabel(int i);
void SettingsAdjust(int dir);
void SettingsBack();
string GraphicsRowLabel(int i);
void GraphicsBack();
void GraphicsAdjust(int dir);
void GraphicsActivate();
void SettingsActivate();
void BeginOverlay();
void EndOverlay();
void Veil(float a);
void RowBar(float cx, float baselineY);
void StrokeTextCentered(float cx, float y, const char* s, float scale, float r, float g, float b, float width);
// the text backend lives in ui_text.cpp - SDF atlas + shader where
// the context allows, baked bitmap atlases below that, GLUT as the
// floor. Init reports the selected backend; shutdown is idempotent
// and safe after partial init.
enum UITextBackend { UI_TEXT_GLUT = 0, UI_TEXT_BITMAP = 1, UI_TEXT_SDF = 2 };
UITextBackend UITextInit();
void UITextShutdown();
UITextBackend UITextActiveBackend();
void UITextDraw(float x, float baselineY, float sizePx, int weight, float r, float g, float b, float a, const char* text);
void UITextSetAlphaMul(float m); // scoped fade multiplier - UITextDraw multiplies the caller's alpha by it (never replaces it); callers push/restore around a surface pass
void UITextDrawCentered(float cx, float baselineY, float sizePx, int weight, float r, float g, float b, float a, const char* text);
float UITextWidth(const char* text, float sizePx, int weight);
float UiLayoutScaleFor(int w, int h); // Batch 3A: THE UI scale source (initially height-based; C7 changes only this formula)
float UiLayoutScale(); // UiLayoutScaleFor(winW, winH)
bool UiWindowBelowFloor(int w, int h); // Batch 3B-scale: supported floor 640x480; below it decorative text hides, containment holds
float UITextWidthAtSize(const char* text, float sizePx, int weight, int w, int h);
int NextChar(const char*& p); // decode one UTF-8 character and advance (ui_text.cpp); consumers measure and draw through this one iterator so they cannot drift
// ---------------- the UI string table (ui_text.cpp) ----------------
// Full-game Arabic, Step 1: every player-facing UI string lives in
// one {EN, AR} table in ui_text (the module ui.cpp and pawn.cpp
// already share), fetched by UiString. Payloads are the frozen
// Step 0 census (313 entries) - logical order, always; shaping and
// bidi happen in the draw stack, never in the table. The committed
// language is the Pawn's persisted selector (pawnlang) and nothing
// else: UiCommittedLang is the ONE accessor the whole game reads,
// and there is no second UI-language state. Entries marked
// "data" are in the table ahead of their wiring step (the brief's
// Step 2); the row labels and values are wired in Step 1.
// Census IDs from the Step 0 report are noted per group.
enum UiStrId {
    // Main menu rows (MENU-01..06)
    UIS_MENU_NEW_GAME = 0, UIS_MENU_LOAD_PGN, UIS_MENU_SETTINGS, UIS_MENU_GRAPHICS,
    UIS_MENU_CONTROLS, UIS_MENU_QUIT,
    // New Game page rows (NG-01..08)
    UIS_NG_PLAY_AI, UIS_NG_TWO_PLAYERS, UIS_NG_DIFFICULTY, UIS_NG_PLAY_AS,
    UIS_NG_TIME_CONTROL, UIS_NG_THEME, UIS_NG_SCENE, UIS_BACK,
    // shared plain values (NG-03/04, HUD names)
    UIS_VAL_EASY, UIS_VAL_MEDIUM, UIS_VAL_HARD, UIS_VAL_WHITE, UIS_VAL_BLACK,
    UIS_VAL_NO_CLOCK,
    // Pause rows (PAUSE-01..07; Settings/Graphics/Controls/Quit reuse the menu entries)
    UIS_PAUSE_RESUME, UIS_PAUSE_RESTART, UIS_PAUSE_MAIN_MENU,
    // Settings rows (SET-01..12)
    UIS_LBL_MUSIC_VOLUME, UIS_LBL_EFFECTS_VOLUME, UIS_LBL_CAMERA_SPEED,
    UIS_VAL_SLOW, UIS_VAL_NORMAL, UIS_VAL_FAST,
    UIS_LBL_BOARD_THEME, UIS_LBL_UI_ANIMATIONS,
    UIS_VAL_ON_F, UIS_VAL_OFF_F, UIS_VAL_ON_M, UIS_VAL_OFF_M,
    UIS_LBL_GUIDER, UIS_GUIDER_DECLINED, UIS_GUIDER_NOT_SETUP,
    UIS_LBL_RESET_GUIDER, UIS_RESET_CONFIRM,
    UIS_LBL_TOUR, UIS_VAL_NOT_SETUP, UIS_VAL_DECLINED_F, UIS_VAL_DECLINED_M,
    UIS_VAL_SWITCHED_OFF, UIS_VAL_TOUR_ANSWER_MAIN, UIS_VAL_START,
    UIS_VAL_TOUR_PAUSED_GUIDE, UIS_VAL_END_TOUR, UIS_VAL_TOUR_COMPLETED_REPLAY,
    UIS_LBL_GUIDE, UIS_VAL_GUIDE_ASK_HERE, UIS_VAL_END_GUIDE, UIS_VAL_GUIDE_COMPLETED_REPLAY,
    UIS_LBL_LANGUAGE_ROW, UIS_VAL_ENGLISH, UIS_VAL_ARABIC, UIS_VAL_NOT_CHOSEN,
    // Graphics rows (GFX-01..20)
    UIS_LBL_PRESET, UIS_VAL_RECOMMENDED, UIS_VAL_TIER_LOW, UIS_VAL_TIER_HIGH,
    UIS_VAL_TIER_VERY_HIGH, UIS_VAL_CUSTOM,
    UIS_LBL_PIECE_SHADOWS, UIS_VAL_BLOB, UIS_VAL_PROJECTED,
    UIS_LBL_SCENE_SHADOWS, UIS_LBL_SCENE_DETAIL,
    UIS_VAL_LOW_F, UIS_VAL_MEDIUM_F, UIS_VAL_HIGH_F,
    UIS_LBL_SHADOW_MAP, UIS_LBL_PIECE_ANIMATION, UIS_LBL_PERF_OVERLAY, UIS_LBL_FULLSCREEN,
    UIS_LBL_RESOLUTION, UIS_VAL_NATIVE, UIS_VAL_CHECKING, UIS_VAL_CONFIRMING,
    UIS_LBL_CINEMATIC_CAMERA, UIS_LBL_RENDERER, UIS_VAL_CLASSIC, UIS_VAL_RICH_BETA,
    UIS_VAL_RICH_UNAVAILABLE,
    UIS_LBL_TIGHT_CULLING, UIS_LBL_FRAME_RATE, UIS_VAL_UNLIMITED,
    UIS_LBL_POST_PROCESSING, UIS_VAL_ON_UNAVAILABLE_F,
    UIS_LBL_HDR_MSAA, UIS_FMT_MSAA_ACTIVE, UIS_SUFFIX_UNAVAILABLE_M, UIS_SUFFIX_INACTIVE,
    UIS_LBL_FXAA, UIS_VAL_ON_INACTIVE_M,
    UIS_LBL_ANISO, UIS_SUFFIX_UNAVAILABLE_F, UIS_FMT_ANISO_MAX,
    UIS_LBL_BOARD_DETAIL, UIS_VAL_GUIDE_ASK_SETTINGS,
    // ---- data entries (wired in the brief's Step 2) ----
    // page furniture and titles (§2.6/2.7/2.8)
    UIS_MENU_SUBTITLE, UIS_MENU_FOOTER_HINT, UIS_NG_TITLE, UIS_NG_SUBTITLE,
    UIS_PAUSE_TITLE, UIS_SETTINGS_TITLE, UIS_GRAPHICS_TITLE, UIS_CONTROLS_TITLE,
    UIS_PAGE_FOOTER_CHANGE, UIS_PAGE_FOOTER_BACK, UIS_CONTROLS_FOOTER,
    // Look cards (CARD-01..07)
    UIS_CARD_ACTIVE, UIS_CARD_NOT_AVAILABLE, UIS_CARD_CLASSIC_RUNNING,
    UIS_CARD_RICH_LINE1, UIS_CARD_RICH_LINE2, UIS_CARD_CLASSIC_LINE1, UIS_CARD_CLASSIC_LINE2,
    // music control (MUS-01..04)
    UIS_FMT_TRACK, UIS_FMT_MUTED, UIS_MUSIC_AUTO_ON, UIS_MUSIC_AUTO_OFF,
    // meters (MT-01/02, MT-LV, MT-NT)
    UIS_METER_VISUAL, UIS_METER_COST,
    UIS_MLV_NONE, UIS_MLV_MINIMAL, UIS_MLV_LOW, UIS_MLV_MEDIUM, UIS_MLV_HIGH, UIS_MLV_HEAVY,
    UIS_MNT_NONE, UIS_MNT_NEGLIGIBLE, UIS_MNT_DISPLAY, UIS_MNT_FOLLOWS_SCREEN, UIS_MNT_PIECE_MAP,
    UIS_MNT_NO_GPU_GAIN, UIS_MNT_LEAST_GPU, UIS_MNT_MORE_GPU, UIS_MNT_MOST_GPU,
    UIS_MNT_RICH_ONLY, UIS_MNT_RICH_POST_ONLY, UIS_MNT_CLASSIC_RICH, UIS_MNT_BOARD_ONLY,
    // Settings descriptions (D-SET-06/08/09/10)
    UIS_D_SET_GUIDER, UIS_D_SET_TOUR, UIS_D_SET_GUIDE, UIS_D_SET_LANGUAGE,
    // Graphics descriptions (D-GFX-00a..19)
    UIS_D_GFX_00A, UIS_D_GFX_00B, UIS_D_GFX_00C,
    UIS_D_GFX_01A, UIS_D_GFX_01B, UIS_D_GFX_01C, UIS_D_GFX_01D,
    UIS_D_GFX_02A, UIS_D_GFX_02B, UIS_D_GFX_02C,
    UIS_D_GFX_03A, UIS_D_GFX_03B, UIS_D_GFX_03C, UIS_D_GFX_03D, UIS_D_GFX_03E, UIS_D_GFX_03F,
    UIS_D_GFX_04A, UIS_D_GFX_04B, UIS_D_GFX_04C, UIS_D_GFX_04D,
    UIS_D_GFX_05A, UIS_D_GFX_05B,
    UIS_D_GFX_06A, UIS_D_GFX_06B,
    UIS_D_GFX_07A, UIS_D_GFX_07B,
    UIS_D_GFX_08A, UIS_D_GFX_08B, UIS_D_GFX_08C, UIS_D_GFX_08D,
    UIS_D_GFX_08E, UIS_D_GFX_08F, UIS_D_GFX_08G, UIS_D_GFX_08H,
    UIS_D_GFX_09A, UIS_D_GFX_09B,
    UIS_D_GFX_10A, UIS_D_GFX_10B, UIS_D_GFX_10C,
    UIS_D_GFX_11A, UIS_D_GFX_11B, UIS_D_GFX_11C,
    UIS_D_GFX_12A, UIS_D_GFX_12B, UIS_D_GFX_12C,
    UIS_D_GFX_13A, UIS_D_GFX_13B, UIS_D_GFX_13C, UIS_D_GFX_13D,
    UIS_D_GFX_14A, UIS_D_GFX_14B, UIS_D_GFX_14C, UIS_D_GFX_14D,
    UIS_D_GFX_14E, UIS_D_GFX_14F, UIS_D_GFX_14G, UIS_D_GFX_14H,
    UIS_D_GFX_15A, UIS_D_GFX_15B, UIS_D_GFX_15C, UIS_D_GFX_15D, UIS_D_GFX_15E,
    UIS_D_GFX_16A, UIS_D_GFX_16B, UIS_D_GFX_16C, UIS_D_GFX_16D,
    UIS_D_GFX_17A, UIS_D_GFX_17B, UIS_D_GFX_17C,
    UIS_D_GFX_18, UIS_D_GFX_19,
    // Controls actions (CTL-L1..L10, CTL-R1..R12; key names stay in code)
    UIS_CTL_L1, UIS_CTL_L2, UIS_CTL_L3, UIS_CTL_L4, UIS_CTL_L5,
    UIS_CTL_L6, UIS_CTL_L7, UIS_CTL_L8, UIS_CTL_L9, UIS_CTL_L10,
    UIS_CTL_R1, UIS_CTL_R2, UIS_CTL_R3, UIS_CTL_R4, UIS_CTL_R5, UIS_CTL_R6,
    UIS_CTL_R7, UIS_CTL_R8, UIS_CTL_R9, UIS_CTL_R10, UIS_CTL_R11, UIS_CTL_R12,
    // HUD (§2.10)
    UIS_HUD_YOU, UIS_HUD_WHITE, UIS_HUD_BLACK, UIS_HUD_COMPUTER, UIS_HUD_PROMO,
    UIS_FMT_HUD_EVAL, UIS_FMT_HUD_MATERIAL, UIS_FMT_HUD_CLOCK_THEME,
    UIS_HUD_TAB, UIS_HUD_TAB_COLLAPSE,
    // status lines (§2.11; ST-15/ST-16/ST-41 are count-formatted by the
    // Step 2 helper per the addendum and are deliberately NOT plain
    // table text; ST-03 carries one entry per side)
    UIS_ST_01, UIS_ST_02, UIS_ST_03_W, UIS_ST_03_B, UIS_ST_04, UIS_ST_05,
    UIS_ST_06, UIS_ST_07, UIS_ST_08, UIS_ST_09, UIS_ST_10, UIS_ST_11,
    UIS_ST_12, UIS_ST_13, UIS_ST_14, UIS_ST_17, UIS_ST_18, UIS_ST_19,
    UIS_ST_20, UIS_ST_21, UIS_ST_22, UIS_ST_23, UIS_ST_24, UIS_ST_25,
    UIS_ST_26, UIS_ST_27, UIS_ST_28, UIS_ST_29, UIS_ST_30, UIS_ST_31,
    UIS_ST_32, UIS_ST_33, UIS_ST_34, UIS_ST_35, UIS_ST_36, UIS_ST_37,
    UIS_ST_38, UIS_ST_39, UIS_ST_40,
    // Pawn status posts (§2.12 + the G2/G3 addendum, POST-01..42)
    UIS_POST_01, UIS_POST_02, UIS_POST_03, UIS_POST_04, UIS_POST_05, UIS_POST_06,
    UIS_POST_07, UIS_POST_08, UIS_POST_09, UIS_POST_10, UIS_POST_11, UIS_POST_12,
    UIS_POST_13, UIS_POST_14, UIS_POST_15, UIS_POST_16, UIS_POST_17, UIS_POST_18,
    UIS_POST_19, UIS_POST_20, UIS_POST_21, UIS_POST_22, UIS_POST_23, UIS_POST_24,
    UIS_POST_25, UIS_POST_26, UIS_POST_27, UIS_POST_28, UIS_POST_29, UIS_POST_30,
    UIS_POST_31, UIS_POST_32, UIS_POST_33, UIS_POST_34, UIS_POST_35, UIS_POST_36,
    UIS_POST_37, UIS_POST_38, UIS_POST_39, UIS_POST_40, UIS_POST_41, UIS_POST_42, UIS_POST_43, // Batch 2A generic settings save-failed
    // game-over panel (§2.13; GO-S9 is the status fallback, no entry)
    UIS_GO_T1, UIS_GO_T2, UIS_GO_T3, UIS_GO_T4,
    UIS_GO_S1, UIS_GO_S2, UIS_GO_S3, UIS_GO_S4, UIS_GO_S5, UIS_GO_S6, UIS_GO_S7, UIS_GO_S8,
    UIS_GO_HINT,
    // resolution overlay + status bodies (§2.14; RES-05 is count-formatted, no entry)
    UIS_RES_01, UIS_RES_02, UIS_RES_03, UIS_RES_04, UIS_RES_06, UIS_RES_07,
    UIS_RES_B01, UIS_RES_B02, UIS_RES_B03, UIS_RES_B04, UIS_RES_B05, UIS_RES_B06,
    UIS_RES_B07, UIS_RES_B08, UIS_RES_B09, UIS_RES_B10, UIS_RES_B11, UIS_RES_B12, UIS_RES_B13,
    UIS_RES_B14, // gap G5 (Step 2): "Could not save the confirmation - reverted."
    // chips (§2.15)
    UIS_CHIP_NOW, UIS_CHIP_LATER, UIS_CHIP_YES, UIS_CHIP_NO,
    UIS_CHIP_FINISH_TOUR, UIS_CHIP_GUIDE_HERE,
    // game-over agreed-draw reasons (Step 2, spec flag F4): the
    // census GO table has no entries for these - they existed only
    // as GameOverParts parse remainders. Payloads are the ST-25 /
    // ST-23 tails verbatim. Appended last so no existing id moves.
    UIS_GO_S_AGREED, UIS_GO_S_AGREED_AI,
    // Online pages (Phase B): appended last so no existing id moves.
    UIS_MENU_ONLINE,
    UIS_ON_TITLE, UIS_ON_SUBTITLE, UIS_ON_MODE, UIS_ON_HOST, UIS_ON_JOIN,
    UIS_ON_RANDOM, UIS_ON_PORT, UIS_ON_START_HOSTING, UIS_ON_CODE,
    UIS_ON_NAME, UIS_ON_CONNECT, UIS_ON_START_GAME, UIS_ON_REJECT,
    UIS_ON_CANCEL_HOSTING, UIS_ON_WAITING_PEER, UIS_ON_WAITING_START,
    UIS_ON_COPIED, UIS_ON_UPNP_FAIL, UIS_ON_CGNAT, UIS_ON_PEER_GONE,
    UIS_ON_RECONNECT, UIS_ON_LEAVE, UIS_ON_BAD_CODE, UIS_ON_CONNECT_FAILED,
    UIS_ON_DESYNC, UIS_ON_AUTH_FAILED, UIS_ON_HOST_ENDED, UIS_ON_CONNECTED,
    UIS_ON_OPPONENT,
    // Online chapter, Round 4 additions (manual public IP / LAN-
    // Public choice): appended after the Phase B block so no
    // existing id moves.
    UIS_ON_CONNECTION, UIS_ON_PUBLIC, UIS_ON_LAN, UIS_ON_PUBLIC_IP,
    UIS_ON_AUTOMATIC, UIS_ON_MANUAL_FWD, UIS_ON_ADDR_MISMATCH,
    UIS_ON_FWD_LOST, // appended last (1A round 3): in-game forwarding-lost warning
    UIS_ON_LOCKED, // Batch 1B: local changes locked during an online game
    // Batch 1C reconnect/recovery additions, appended last.
    UIS_ON_RECONNECTING, UIS_ON_SYNCING, UIS_ON_PEER_GONE_JOINER,
    UIS_ON_LEGACY, UIS_ON_RECONNECT_FIRST, UIS_ON_WAITING_ELAPSED,
    // Batch 1D terminal/Leave additions, appended last.
    UIS_ON_PEER_LEFT, UIS_ON_GAME_FINISHED, UIS_ON_LEAVE_CONFIRM,
    UIS_ON_FINISHED_LEAVE, UIS_GO_HINT_ONLINE, UIS_ON_REJECTED,
    // Batch 2B PGN refusals + generic load-failure post, appended last.
    UIS_PGN_REFUSED_SETUP, UIS_PGN_REFUSED_CONFLICT, UIS_PGN_REFUSED_MULTIPLE,
    UIS_PGN_REFUSED_VARIANT, UIS_PGN_REFUSED_TOO_LARGE, UIS_PGN_REFUSED_READ,
    UIS_POST_PGN_LOAD_FAILED,
    // Batch 3B-interaction C8 edit-rejection flashes, appended last.
    UIS_ON_EDIT_NAME_INVALID, UIS_ON_EDIT_PORT_INVALID,
    UIS_ON_EDIT_IP_INVALID, UIS_ON_EDIT_CODE_INVALID,
    UIS_ON_EDIT_TRIMMED, UIS_ON_EDIT_INVALID_CHARS,
    UIS_COUNT
};
int UiCommittedLang(); // the ONE committed language: 1 Arabic, 0 English (the Pawn's persisted selector, read through PawnStateRef - never a second state)
const char* UiString(UiStrId id); // the id's payload in the committed language, logical order
const char* UiStringIn(UiStrId id, int lang); // the id's payload in an explicit language (lang 1 = Arabic, anything else English) - validators and tests read through this
void DrawMenu();
void DrawControls();
void DrawSettings();
void DrawGraphics();
void DrawTests();
void DrawPause();
int SquareAtPixel(int x, int y);
void PickSquare(int x, int y);
void OnMouse(int button, int state_, int x, int y);
void OnPassiveMotion(int x, int y);
void OnMotion(int x, int y);
void OnKeyboard(unsigned char key, int, int);
void OnSpecial(int key, int, int);
void OnWindowStatus(int status);
void OnEntry(int state_);
void KickTimer();
void OnIdle();
void OnTimer(int);
void OnReshape(int w, int h);
void PerfFrameTick();
void DisplayAll();
void InitGraphics(int argc, char** argv);
int main(int argc, char** argv);

// ---------------- split fixups: helpers shared across modules ----------------
const char* ScanFloat(const char* p, float& out);
const char* ScanInt(const char* p, int& out);
extern PFNACTIVETEX pActiveTexture;
extern GLuint richWhiteTex;
extern GLuint richFlatNorTex;
extern GLuint richDefArmTex;
bool PlayWav(const char* file);
void BuildShadowMatrixY(float m[16], float lx, float ly, float lz, float planeY);
void DrawSceneShadows();
void RichSetSurface(float matte, float hasNor, float expo);
void RichSetMaterial(float rough, float envAmt);
// per-scene shadow configuration. Every shadow constant -
// frustums, the tight cascade, the blend band, the penumbra growth,
// the receiving slope gate - lives in one table in scenes.cpp, so
// tuning adjusts a system instead of hunting literals. Classic's
// legacy parameters are NOT in this table and never move.
struct ShadowMapConfig { float half, nearP, farP; bool snap; };
struct ShadowConfig {
    ShadowMapConfig wide, tight;   // the scene map; the Rich-only board cascade
    float blendStart, blendEnd;    // cascade blend band (world units from centre)
    float lightRadius;             // finite light (the lamp): world-units source radius - read by true PCSS
    float lightAngle;              // distant light (sun, moon): angular radius, radians - read by true PCSS
    float penScale;                // penumbra growth per unit of blocker gap
    float gateLo, gateHi;          // receiving slope-gate band on |N.y|
};
const ShadowConfig& CurrentShadowCfg();

// hand the frame's shadow maps to the Rich shader (wide + tight).
// The raw-depth twins and the snap corrections serve true PCSS;
// lightDist is the true light distance, so PCSS distances are
// measured from the actual light, not the doubled shadow camera.
void RichShadowUpdate(unsigned int tex, const float* mat, int size, float halfWorld, unsigned int tex2, const float* mat2, float halfWorld2, unsigned int rawTex, unsigned int rawTex2, float corrU, float corrV, float corrU2, float corrV2, float lightDist);
void ShadowResourceState(int* wideOk, int* tightOk, int* rawWideOk, int* rawTightOk, int* pcssActive); // the shadow resources' effective state for the benchmark's CSV - allocation verdicts, not requests (a failed twin costs PCSS only, a failed tight map costs the cascade only, and the CSV must be able to say so)
// per-pass GPU profiler (core in scenes.cpp; markers in the shadow
// passes there and around the visible-draw segments in OnDisplay)
enum { PT_WIDE_CMP = 0, PT_WIDE_RAW, PT_TIGHT_CMP, PT_TIGHT_RAW, PT_SCENE, PT_POST, PT_COMP, PT_COUNT }; // PT_COMP = PostComposite
void PerfTimerFrameBegin();
void PerfTimerBegin(int pass);
void PerfTimerEnd(int pass);
void PerfTimerFrameEnd();
