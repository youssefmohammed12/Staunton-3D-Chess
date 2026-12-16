// Staunton - audio_tests.cpp (v1.91: the music switcher's test target)
//
// The switch is transactional, and its failure paths are the
// point: a missing or malformed file must leave the playing
// track untouched, a driver call that fails mid-commit must
// restore the old track, and a release the driver refuses must
// block - never stack a second stream on an unreleased one.
// Those paths cannot be reached by playing the game, so this
// console program #includes audio.cpp and injects failures
// through the WinMM function-pointer table audio.cpp already
// loads (the table is the seam: swapping a pointer swaps the
// driver call, for real code above and below it).
//
// The WAV parser tests run on every platform. The injection
// tests are Windows-only, like playback itself; on Linux the
// logical switch (selection + persisted index) is checked.
//
// It is deliberately NOT a unit in Staunton.cbp. Build and run
// it by hand (audio.cpp comes in through the #include - do not
// also list it on the command line):
//
//   Linux:  g++ -O2 -std=c++17 -I. tests/audio_tests.cpp -o audio_tests -lGL -lglut && ./audio_tests
//   MinGW:  g++ -O2 -std=c++17 -I. tests/audio_tests.cpp -o audio_tests.exe -lfreeglut -lopengl32 && audio_tests.exe
//
// Exit code is the number of failed checks (0 = all pass).
#include "Staunton.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <filesystem>

// ---- test doubles for the dependencies that live in main.cpp
// in the game build (the engine_tests.cpp pattern)
Settings settings;
bool PlayWav(const char*) { return false; }
void glutPostRedisplay() {}
// v1.91 round 5: the stream-age guard reads GLUT's elapsed
// clock, so the suite drives a fake one. By default every read
// auto-advances 1200 ms - past the guard's window, so the
// pre-guard groups behave exactly as before; the guard group
// freezes the clock and moves time by hand.
static int g_fakeClockMs = 100000;
static bool g_clockAuto = true;
#ifdef _WIN32
int WINAPI glutGet(GLenum) { if (g_clockAuto) g_fakeClockMs += 1200; return g_fakeClockMs; } // WINAPI: the header declares it stdcall - a plain definition would leave the argument on the stack at every call
#else
int glutGet(GLenum) { if (g_clockAuto) g_fakeClockMs += 1200; return g_fakeClockMs; }
#endif
static int FakeNow() { return g_fakeClockMs; }
static void AdvanceClock(int ms) { g_fakeClockMs += ms; }
static int g_saveCalls = 0;
static bool g_saveOk = true;
bool SaveSettings() { g_saveCalls++; return g_saveOk; } // v1.91: MusicAutoPoll persists a rotation through this
bool PersistenceSaveFailed() { return !g_saveOk; } // 2A-fix: audio save path consults standing failure
float PawnDuckGain() { return 1.0f; } // the Pawn's duck gain, doubled at unity: MusicVolPacked multiplies by it, and this suite tests the unducked funnel
UiState ui = UI_MENU; // v1.91: the poll's failure feedback lands on the current screen's status line
// v1.98.4: the section-10 status seam, doubled at its surface -
// the suite reads the current status through PawnStatusView()
// exactly as the draw sites do (the lifecycle itself - stamps,
// generations, conditions - is the pawn suite's territory)
// Step 2: the seam carries (PawnPostId, payload) now; the stub
// stores the identity and renders the few English menu texts
// audio.cpp can post, so the assertions below read exactly as
// they did against the string seam
static PawnPostId g_MenuStatusId = POST_NONE;
static PawnPostPayload g_MenuStatusPayload;
void PawnStatusPost(PawnPostId id, const PawnPostPayload& payload) { g_MenuStatusId = id; g_MenuStatusPayload = payload; }
void PawnStatusDismiss() { g_MenuStatusId = POST_NONE; }
void PawnStatusDismissIfPost(PawnPostId id, const PawnPostPayload& payload) { if (g_MenuStatusId == id && g_MenuStatusPayload == payload) g_MenuStatusId = POST_NONE; }
const char* PawnStatusView() {
    switch (g_MenuStatusId) {
        case POST_CHOICE_SAVE_FAILED: return g_MenuStatusPayload.choice == PCHOICE_MUSIC ? "music choice could not be saved" : "choice could not be saved";
        case POST_TRACK_UNREADABLE: return "that track could not be read";
        case POST_MUSIC_OUTPUT_STUCK: return "music output is stuck - restart the game";
        case POST_MUSIC_SWITCH_RESTORED: return "switch failed - previous track restored";
        case POST_MUSIC_SWITCH_STOPPED: return "switch failed - music stopped";
        default: return "";
    }
}
// the game status, doubled at its surface: audio.cpp sets codes
// and clears its own by code comparison, exactly as the engine's
// real store behaves
GameStatus gameStatus;
GameEndState gameEnd;
void SetGameStatus(GameStatusId code) { gameStatus = GameStatus(); gameStatus.code = code; }

#include "audio.cpp"

static int g_checks = 0, g_failures = 0;
static void Check(bool ok, const char* name) {
    g_checks++;
    if (!ok) { g_failures++; printf("FAIL: %s\n", name); }
}

// ---------------- scratch files ----------------
static void WriteWav(const char* path, unsigned long rate, int seconds) {
    FILE* f = fopen(path, "wb");
    unsigned long n = rate * (unsigned long)seconds;
    unsigned long dataLen = n * 2;
    unsigned int riffSize = 36 + dataLen;
    fwrite("RIFF", 1, 4, f); fwrite(&riffSize, 4, 1, f); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); unsigned int fmtLen = 16; fwrite(&fmtLen, 4, 1, f);
    unsigned short tag = 1, ch = 1, align = 2, bits = 16;
    unsigned int byteRate = rate * 2;
    fwrite(&tag, 2, 1, f); fwrite(&ch, 2, 1, f); fwrite(&rate, 4, 1, f);
    fwrite(&byteRate, 4, 1, f); fwrite(&align, 2, 1, f); fwrite(&bits, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&dataLen, 4, 1, f);
    for (unsigned long i = 0; i < n; i++) { short v = 1; fwrite(&v, 2, 1, f); } // amplitude 1: a real buffer, effectively silent
    fclose(f);
}
static void WriteGarbage(const char* path) {
    FILE* f = fopen(path, "wb");
    fputs("this is not a WAV file at all, just text in its place", f);
    fclose(f);
}
static void MakeScratch() {
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove_all("audio_test_scratch", ec);
    fs::create_directories("audio_test_scratch/sounds");
    fs::current_path("audio_test_scratch");
    for (int i = 0; i < 5; i++) {
        char p[64];
        snprintf(p, sizeof(p), "sounds/music%s.wav", i == 0 ? "" : std::to_string(i + 1).c_str());
        // a distinct length per track (2,3,4,5,6 s): the failure
        // tests identify a retained stream by its buffer length,
        // because a closed handle's VALUE can be recycled by the
        // driver for the next open - lengths cannot collide
        WriteWav(p, 22050, i == 0 ? 2 : i + 2);
    }
}

#ifdef _WIN32
// ---------------- failure injection (the pointer table is the seam) ----------------
static WoOpenFn realOpen; static WoHdrFn realPrepare, realWrite, realUnprepare;
static WoSimpleFn realPause, realRestart, realReset, realClose;
static WoVolFn realSetVol;
static void SaveReal() {
    realOpen = g_WoOpen; realPrepare = g_WoPrepare; realWrite = g_WoWrite; realUnprepare = g_WoUnprepare;
    realPause = g_WoPause; realRestart = g_WoRestart; realReset = g_WoReset; realClose = g_WoClose;
    realSetVol = g_WoSetVol;
}
static void RestoreAll() {
    g_WoOpen = realOpen; g_WoPrepare = realPrepare; g_WoWrite = realWrite; g_WoUnprepare = realUnprepare;
    g_WoPause = realPause; g_WoRestart = realRestart; g_WoReset = realReset; g_WoClose = realClose;
    g_WoSetVol = realSetVol;
}
static int failOpen = 0, failPrepare = 0, failWrite = 0, failPause = 0, failRestart = 0, failSetVol = 0;
static int closeCalls = 0, closeFailFrom = -1; // fail waveOutClose (the release verdict) from the Nth call (0-based) onward; -1 = never
static char g_order[512]; static int g_orderLen = 0;
static void LogEv(char c) { if (g_orderLen < 500) { g_order[g_orderLen++] = c; g_order[g_orderLen] = 0; } }
static void ClearOrder() { g_orderLen = 0; g_order[0] = 0; }
static int OrderPos(char c) { const char* p = strchr(g_order, c); return p ? (int)(p - g_order) : -1; }

static unsigned int WINAPI StubOpen(void** h, unsigned int dev, const MusWfx* w, void* a, void* b, unsigned long fl) {
    LogEv('O');
    if (failOpen > 0) { failOpen--; return 1; }
    return realOpen(h, dev, w, a, b, fl);
}
static const void* g_prepareHdrSeen = nullptr; // the header address the driver was last handed (round 6 lifetime check)
static unsigned int WINAPI StubPrepare(void* h, MusHdr* hdr, unsigned int sz) { g_prepareHdrSeen = hdr;
    LogEv('H');
    if (failPrepare > 0) { failPrepare--; return 1; }
    return realPrepare(h, hdr, sz);
}
static unsigned int WINAPI StubWrite(void* h, MusHdr* hdr, unsigned int sz) {
    LogEv('W');
    if (failWrite > 0) { failWrite--; return 1; }
    return realWrite(h, hdr, sz);
}
static unsigned int WINAPI StubUnprepare(void* h, MusHdr* hdr, unsigned int sz) {
    LogEv('U');
    return realUnprepare(h, hdr, sz);
}
static unsigned int WINAPI StubPause(void* h) {
    LogEv('P');
    if (failPause > 0) { failPause--; return 1; }
    return realPause(h);
}
static unsigned int WINAPI StubRestart(void* h) {
    LogEv('R');
    if (failRestart > 0) { failRestart--; return 1; }
    return realRestart(h);
}
static unsigned int WINAPI StubReset(void* h) { LogEv('T'); return realReset(h); }
static unsigned int WINAPI StubClose(void* h) {
    LogEv('C');
    int call = closeCalls++;
    if (closeFailFrom >= 0 && call >= closeFailFrom) return 1;
    return realClose(h);
}
static unsigned int WINAPI StubSetVol(void* h, unsigned long v) {
    LogEv('V');
    if (failSetVol > 0) { failSetVol--; return 1; }
    return realSetVol ? realSetVol(h, v) : 0;
}
static void WrapAll() {
    g_WoOpen = StubOpen; g_WoPrepare = StubPrepare; g_WoWrite = StubWrite; g_WoUnprepare = StubUnprepare;
    g_WoPause = StubPause; g_WoRestart = StubRestart; g_WoReset = StubReset; g_WoClose = StubClose;
    g_WoSetVol = StubSetVol;
}
static void ResetFaults() { failOpen = failPrepare = failWrite = failPause = failRestart = failSetVol = 0; closeCalls = 0; closeFailFrom = -1; }
#endif

int main(int, char**) { // Staunton.h declares the game's main with this signature
    setvbuf(stdout, nullptr, _IONBF, 0); // unbuffered: if a check ever crashes the run, the group markers up to it survive
    MakeScratch();
    settings.musicVol = 0; // the test machine stays silent even at amplitude 1
    settings.musicTrack = 0;

    // ---------- Batch 4B: track-count identity ----------
    Check(MusicTrackCount() == MUSIC_TRACK_COUNT && MUSIC_TRACK_COUNT == 5,
          "4B: MusicTrackCount derives from the shared extent, value unchanged");
    Check(string(MusicTrackName(-3)) == MusicTrackName(0) &&
          string(MusicTrackName(99)) == MusicTrackName(MUSIC_TRACK_COUNT - 1),
          "4B: track-name clamp lands on first/last exactly as before");

    // ---------- parser tests (every platform) ----------
    printf("== parser tests (every platform)\n");
    {
        MusWfx wfx; char* data = nullptr; unsigned long len = 0;
        Check(ParseWavFile("sounds/music.wav", wfx, data, len), "parse: valid file accepted");
        Check(data && wfx.nSamplesPerSec == 22050 && wfx.nChannels == 1 && wfx.wBitsPerSample == 16 && len == 22050ul * 2 * 2,
              "parse: valid file fields");
        delete[] data; data = nullptr;
        Check(!ParseWavFile("sounds/nothere.wav", wfx, data, len) && data == nullptr, "parse: missing file rejected");
        WriteGarbage("sounds/garbage.wav");
        Check(!ParseWavFile("sounds/garbage.wav", wfx, data, len) && data == nullptr, "parse: garbage rejected");
        // a truncated file: valid header start, cut mid-data
        FILE* f = fopen("sounds/music2.wav", "rb");
        char buf[100]; size_t got = fread(buf, 1, 100, f); fclose(f);
        f = fopen("sounds/truncated.wav", "wb"); fwrite(buf, 1, got, f); fclose(f);
        bool tok = ParseWavFile("sounds/truncated.wav", wfx, data, len);
        Check(!tok || len <= 56, "parse: truncated file rejected or clamped to what exists");
        delete[] data;
    }

#ifndef _WIN32
    // ---------- logical switch (Linux: no playback layer) ----------
    printf("== logical switch (Linux: no playback layer)\n");
    settings.musicTrack = 0;
    MusicStart();
    Check(MusicActiveTrack() == 0, "logical: startup adopts the saved track");
    Check(MusicSwitchTrack(3) == MusSwitchResult::Switched, "logical: switch reports Switched");
    Check(MusicActiveTrack() == 3 && settings.musicTrack == 3, "logical: selection and persisted index move");
    Check(MusicSwitchTrack(99) == MusSwitchResult::Switched && MusicActiveTrack() == 4, "logical: index clamped");
    // ---------- the poll result (Stage 3's music seam) ----------
    printf("== the poll result (Linux: logical layer)\n");
    // The poll reports what it completed. The rotation branch is
    // platform-independent, so it is covered here; a deferred
    // MANUAL completion (manualTo) is Windows-only - the
    // stream-age guard never defers without a real stream - and
    // the pawn suite covers the note's handling of one through
    // the seam itself.
    settings.musicAuto = true; musicOn = true;
    MusicSwitchTrack(0); // a known track; the switch re-arms the interval
    MusPollResult armRes = MusicAutoPoll(1000000); // arm -> due 1180000
    Check(armRes.manualTo == -1 && armRes.rotatedTo == -1, "poll: an arming poll completes nothing");
    MusPollResult fireRes = MusicAutoPoll(1180000);
    Check(fireRes.rotatedTo == 1 && fireRes.manualTo == -1 && MusicActiveTrack() == 1, "poll: a rotation landing is reported as rotatedTo, never as a manual completion");
    settings.musicAuto = false;
#else
    // ---------- muted startup: pause lands before the first write ----------
    printf("== muted startup: pause lands before the first write\n");
    musicOn = false;
    MusicStart(); // populates the real pointer table through AudioInitFns
    Check(g_MusReady, "startup: muted start still loads the track");
    Check(MusicActiveTrack() == 0, "startup: saved track adopted");
    SaveReal();
    WrapAll();
    // restart the stream under observation: shut down, start muted again
    RestoreAll();
    AudioShutdown();
    WrapAll();
    ClearOrder();
    MusicStart();
    Check(g_MusReady, "startup: muted reload is ready");
    Check(OrderPos('P') >= 0 && OrderPos('W') > OrderPos('P'), "startup: muted load pauses before it writes");
    Check(OrderPos('R') < 0, "startup: muted load never restarts (no audible fragment)");
    Check(OrderPos('V') >= 0 && OrderPos('V') < OrderPos('W'), "startup: volume applied before the write");

    // ---------- muted startup with a NON-DEFAULT track saved (the brief's case) ----------
    printf("== muted startup with a NON-DEFAULT track saved (the brief's case)\n");
    RestoreAll();
    AudioShutdown();
    settings.musicTrack = 3;
    WrapAll();
    ClearOrder();
    MusicStart();
    Check(g_MusReady && MusicActiveTrack() == 3, "startup: muted start adopts the saved non-default track");
    Check(OrderPos('P') >= 0 && OrderPos('W') > OrderPos('P'), "startup: non-default muted load pauses before it writes");
    Check(OrderPos('R') < 0, "startup: non-default muted load never restarts");

    // ---------- baseline unmuted switch ----------
    printf("== baseline unmuted switch\n");
    musicOn = true;
    ClearOrder();
    Check(MusicSwitchTrack(1) == MusSwitchResult::Switched, "switch: baseline succeeds");
    Check(MusicActiveTrack() == 1 && settings.musicTrack == 1 && g_MusReady, "switch: index and persisted index move");
    Check(OrderPos('V') >= 0 && OrderPos('V') < OrderPos('W'), "switch: volume applied before the write");
    Check(OrderPos('P') < 0, "switch: unmuted load never pauses");

    // ---------- MusicToggle: a refused transport keeps the logical state ----------
    printf("== MusicToggle: a refused transport keeps the logical state\n");
    ResetFaults();
    failPause = 1;
    Check(!MusicToggle() && musicOn, "toggle: refused pause reports failure and stays ON");
    ResetFaults();
    Check(MusicToggle() && !musicOn, "toggle: accepted pause turns off");
    failRestart = 1;
    Check(!MusicToggle() && !musicOn, "toggle: refused restart reports failure and stays OFF");
    ResetFaults();
    Check(MusicToggle() && musicOn, "toggle: accepted restart turns on");

    // ---------- parse failures leave the playing track untouched ----------
    printf("== parse failures leave the playing track untouched\n");
    RestoreAll();
    rename("sounds/music4.wav", "sounds/music4.away");
    Check(MusicSwitchTrack(3) == MusSwitchResult::AbortedParse, "parse-fail: missing file aborts");
    Check(MusicActiveTrack() == 1 && g_MusReady, "parse-fail: old track still active and ready");
    rename("sounds/music4.away", "sounds/music4.wav");
    WriteGarbage("sounds/music5.wav");
    Check(MusicSwitchTrack(4) == MusSwitchResult::AbortedParse, "parse-fail: malformed file aborts");
    WriteWav("sounds/music5.wav", 22050, 6); // restored at its scratch length (see MakeScratch)
    WriteWav("sounds/music3.wav", 44100, 2); // a real WAV at the wrong spec
    Check(MusicSwitchTrack(2) == MusSwitchResult::AbortedParse, "parse-fail: wrong format aborts (spec validated)");
    Check(MusicActiveTrack() == 1 && g_MusReady, "parse-fail: still on the old track");
    WriteWav("sounds/music3.wav", 22050, 4);

    // ---------- commit failures restore the old track ----------
    printf("== commit failures restore the old track\n");
    WrapAll(); ResetFaults();
    failOpen = 1;
    Check(MusicSwitchTrack(2) == MusSwitchResult::FailedRestored, "commit-fail: open failure restores");
    Check(MusicActiveTrack() == 1 && g_MusReady, "commit-fail: old track playing again after open failure");
    failPrepare = 1;
    Check(MusicSwitchTrack(2) == MusSwitchResult::FailedRestored, "commit-fail: prepare failure restores");
    failWrite = 1;
    Check(MusicSwitchTrack(2) == MusSwitchResult::FailedRestored, "commit-fail: write failure restores");
    Check(MusicActiveTrack() == 1 && settings.musicTrack == 1, "commit-fail: persisted index never moved");
    failSetVol = 1;
    Check(MusicSwitchTrack(2) == MusSwitchResult::FailedRestored, "commit-fail: volume failure restores");
    Check(MusicActiveTrack() == 1 && g_MusReady, "commit-fail: old track playing again after volume failure");
    ResetFaults();

    // ---------- a refused release blocks, and the next switch retries it ----------
    printf("== a refused release blocks, and the next switch retries it\n");
    ResetFaults();
    closeFailFrom = 0; // every close (the release verdict) refuses
    Check(MusicSwitchTrack(2) == MusSwitchResult::AbortedBlocked, "blocked: refused release aborts the switch");
    Check(g_MusBlocked && g_Mus && g_Mus->handle != nullptr, "blocked: stream retained, state marked blocked");
    Check(MusicActiveTrack() == 1, "blocked: old index stays displayed");
    ResetFaults(); // the driver cooperates again
    Check(MusicSwitchTrack(2) == MusSwitchResult::Switched, "blocked: next switch retries the release and completes");
    Check(MusicActiveTrack() == 2 && !g_MusBlocked, "blocked: state clears after the retry");
    Check(g_Mus && &g_Mus->hdr == g_prepareHdrSeen, "lifetime: the header the driver was handed is the active stream's own (stable address)");

    // ---------- the combined case: write failure + replacement cleanup failure ----------
    printf("== the combined case: write failure + replacement cleanup failure\n");
    ResetFaults();
    unsigned long oldLen = g_Mus ? g_Mus->len : 0;
    failWrite = 1;      // the replacement's write fails...
    closeFailFrom = 1;  // ...the old stream's release (close call 0) succeeds, the replacement's cleanup (call 1+) refuses
    Check(MusicSwitchTrack(3) == MusSwitchResult::AbortedBlocked, "combined: write+cleanup failure blocks");
    Check(g_MusBlocked && g_Mus && g_Mus->handle != nullptr && g_Mus->len != oldLen && g_Mus->len == 5ul * 44100,
          "combined: the REPLACEMENT stream is the retained one");
    Check(MusicActiveTrack() == 2, "combined: old index stays displayed, no restore over the retained stream");
    ResetFaults();
    Check(MusicSwitchTrack(3) == MusSwitchResult::Switched, "combined: retry releases the retained stream and completes");
    Check(MusicActiveTrack() == 3 && !g_MusBlocked, "combined: state clears after the retry");

    // ---------- cleanup refusals on the EARLY commit paths (checked abandon) ----------
    printf("== cleanup refusals on the EARLY commit paths (checked abandon)\n");
    // pause failure whose cleanup close also refuses: the staged
    // stream must be retained as blocked, not dropped as "clean"
    ResetFaults();
    musicOn = false; // the pause step only runs on a muted commit
    oldLen = g_Mus ? g_Mus->len : 0;
    failPause = 1;
    closeFailFrom = 1; // the old stream's release (close call 0) succeeds; the abandon close (call 1) refuses
    Check(MusicSwitchTrack(4) == MusSwitchResult::AbortedBlocked, "abandon: pause-fail + close-fail blocks");
    Check(g_MusBlocked && g_Mus && g_Mus->handle != nullptr && g_Mus->len != oldLen && g_Mus->len == 6ul * 44100,
          "abandon: the staged stream is retained, its handle not lost");
    Check(MusicActiveTrack() == 3, "abandon: old index stays displayed");
    ResetFaults();
    Check(MusicSwitchTrack(4) == MusSwitchResult::Switched, "abandon: retry releases the retained stream and completes");
    Check(MusicActiveTrack() == 4 && !g_MusBlocked, "abandon: state clears after the retry");
    // prepare failure whose cleanup close also refuses: same contract
    ResetFaults();
    musicOn = true;
    oldLen = g_Mus ? g_Mus->len : 0;
    failPrepare = 1;
    closeFailFrom = 1;
    Check(MusicSwitchTrack(0) == MusSwitchResult::AbortedBlocked, "abandon: prepare-fail + close-fail blocks");
    Check(g_MusBlocked && g_Mus && g_Mus->handle != nullptr && g_Mus->len != oldLen && g_Mus->len == 2ul * 44100,
          "abandon: the prepare-failed stream is retained, its handle not lost");
    Check(MusicActiveTrack() == 4, "abandon: old index stays displayed after prepare failure");
    ResetFaults();
    Check(MusicSwitchTrack(0) == MusSwitchResult::Switched, "abandon: retry completes after prepare failure");
    Check(MusicActiveTrack() == 0 && !g_MusBlocked, "abandon: state clears after the prepare-failure retry");

    // ---------- muted switch: held silent, and a failed pause writes nothing ----------
    printf("== muted switch: held silent, and a failed pause writes nothing\n");
    ResetFaults();
    musicOn = false;
    ClearOrder();
    Check(MusicSwitchTrack(4) == MusSwitchResult::Switched, "muted switch: succeeds");
    Check(OrderPos('P') >= 0 && OrderPos('P') < OrderPos('W'), "muted switch: pause before write");
    Check(OrderPos('R') < 0, "muted switch: never restarts");
    failPause = 1;
    ClearOrder();
    MusSwitchResult pr = MusicSwitchTrack(0);
    // the failed load must submit nothing: the log's first write
    // belongs to the restore's own (paused) commit, so exactly
    // two opens - the failed commit's and the restore's - precede it
    const char* firstW = strchr(g_order, 'W');
    int opensBeforeW = 0;
    if (firstW) for (const char* p = g_order; p < firstW; p++) if (*p == 'O') opensBeforeW++;
    Check(firstW && opensBeforeW == 2, "muted switch: a failed pause submits NO buffer");
    Check(pr == MusSwitchResult::FailedRestored || pr == MusSwitchResult::FailedSilent,
          "muted switch: a failed pause is a failed load, not a switch");
    Check(MusicActiveTrack() == 4, "muted switch: index unmoved by the failed pause");

    // ---------- live volume: a refusal is reported ----------
    printf("== live volume: a refusal is reported\n");
    ResetFaults();
    musicOn = true;
    failSetVol = 1;
    Check(!MusicApplyVolume(), "volume: a refused live adjustment reports failure");
    ResetFaults();
    Check(MusicApplyVolume(), "volume: an accepted live adjustment reports success");

    // ---------- auto-play rotation (synthetic clock) ----------
    printf("== auto-play rotation (synthetic clock)\n");
    // The poll is fed explicit times, so the 3-minute interval is
    // exercised exactly: arm, wait, fire, persist - and the
    // muted / disabled states never fire.
    settings.musicAuto = true;
    g_saveCalls = 0;
    MusicAutoPoll(1000); // the last switch armed it; this poll sets the deadline
    Check(MusicActiveTrack() == 4 && g_saveCalls == 0, "auto: the first poll only arms");
    MusicAutoPoll(1000 + 179999);
    Check(MusicActiveTrack() == 4, "auto: nothing fires before the interval");
    MusicAutoPoll(1000 + 180000);
    Check(MusicActiveTrack() == 0 && g_saveCalls == 1, "auto: the interval fires a wraparound switch and persists it");
    MusicAutoPoll(1000 + 180000);
    Check(MusicActiveTrack() == 0 && g_saveCalls == 1, "auto: no double fire at the same instant");
    musicOn = false; // muting pauses the clock
    MusicAutoPoll(1000 + 400000);
    Check(MusicActiveTrack() == 0, "auto: muted polls never fire");
    musicOn = true;
    MusicAutoPoll(1000 + 400000);
    Check(MusicActiveTrack() == 0, "auto: unmuting re-arms instead of firing late");
    MusicAutoPoll(1000 + 400000 + 180000);
    Check(MusicActiveTrack() == 1 && g_saveCalls == 2, "auto: a full interval after unmuting fires");
    settings.musicAuto = false;
    MusicAutoPoll(1000 + 400000 + 360000);
    Check(MusicActiveTrack() == 1, "auto: disabled auto-play never fires");
    settings.musicAuto = true;

    // ---------- auto-play: a failed save is reported ----------
    printf("== auto-play: a failed save is reported\n");
    // The rotation stands; only its persistence failed, and the
    // report lands on the status line of the current screen.
    MusicAutoPoll(1000000); // arm -> due 1180000
    g_saveOk = false;
    MusicAutoPoll(1180000);
    Check(MusicActiveTrack() == 2, "auto/save: the rotation itself still happens");
    Check(string(PawnStatusView()) == "music choice could not be saved", "auto/save: the menu status line reports the failed save");
    ui = UI_GAME; PawnStatusDismiss();
    MusicAutoPoll(1360000); // the next interval's fire, seen from the game screen
    Check(MusicActiveTrack() == 3 && gameStatus.code == GS_MUSIC_SAVE_FAILED, "auto/save: the HUD line reports it in game");
    g_saveOk = true; ui = UI_MENU; gameStatus = GameStatus();

    // ---------- rearm through the real toggles ----------
    printf("== rearm through the real toggles\n");
    // Mute + unmute with NO poll in between: the unmute itself
    // re-arms, so the next poll starts a fresh interval instead
    // of firing on the old deadline. (Without the toggle-side
    // re-arm, the poll at 2300000 would fire immediately.)
    MusicSwitchTrack(0); // a manual switch re-arms; lands the setup on a known track
    Check(MusicActiveTrack() == 0, "auto/rearm: setup switch lands on track 0");
    MusicAutoPoll(2000000); // arm -> due 2180000
    Check(MusicToggle() && !musicOn, "auto/rearm: mute through the real toggle");
    Check(MusicToggle() && musicOn, "auto/rearm: unmute through the real toggle");
    MusicAutoPoll(2300000); // past the old deadline
    Check(MusicActiveTrack() == 0, "auto/rearm: no late fire after a toggle cycle");
    MusicAutoPoll(2300000 + 180000);
    Check(MusicActiveTrack() == 1, "auto/rearm: a full interval after the unmute fires");

    // ---------- the poll result (Stage 3's music seam) ----------
    printf("== the poll result\n");
    // The poll reports what it completed: a rotation landing is
    // reported as a rotation, an arming or not-yet-due poll as
    // nothing. A deferred MANUAL completion would be reported
    // as manualTo - the deferral path is Windows-only (the
    // stream-age guard never defers without a real stream), so
    // on this platform manualTo stays -1 throughout; the pawn
    // suite covers the note's handling of a manual completion
    // through the seam itself.
    MusicSwitchTrack(0); // a known track; the switch re-arms the interval
    MusPollResult armRes = MusicAutoPoll(4000000); // arm -> due 4180000
    Check(armRes.manualTo == -1 && armRes.rotatedTo == -1, "poll: an arming poll completes nothing");
    MusPollResult fireRes = MusicAutoPoll(4180000);
    Check(fireRes.rotatedTo == 1 && fireRes.manualTo == -1 && MusicActiveTrack() == 1, "poll: a rotation landing is reported as rotatedTo, never as a manual completion");
    MusPollResult idleRes = MusicAutoPoll(4180001); // re-armed by the fire; not yet due
    Check(idleRes.manualTo == -1 && idleRes.rotatedTo == -1, "poll: a not-yet-due poll completes nothing");
    settings.musicAuto = false;
    MusPollResult offRes = MusicAutoPoll(4360000);
    Check(offRes.manualTo == -1 && offRes.rotatedTo == -1, "poll: with auto-play off the poll completes nothing");
    settings.musicAuto = true;

    // ---------- auto-play: a later successful save clears the error ----------
    printf("== auto-play: a later successful save clears the error\n");
    // The failed-save message is not sticky: the next rotation
    // whose save succeeds removes exactly it (menu and HUD).
    // The setup switch re-arms, so the polls below alternate
    // arm/fire deterministically whatever state the last group
    // left the rotation in.
    MusicSwitchTrack(0);
    MusicAutoPoll(3000000); // arm -> due 3180000
    g_saveOk = false;
    MusicAutoPoll(3180000);
    Check(MusicActiveTrack() == 1 && string(PawnStatusView()) == "music choice could not be saved", "auto/clear: a failed save sets the message");
    MusicAutoPoll(3180000); // arm -> due 3360000
    g_saveOk = true;
    MusicAutoPoll(3360000);
    Check(MusicActiveTrack() == 2 && string(PawnStatusView()).empty(), "auto/clear: the next successful save clears it");
    ui = UI_GAME;
    MusicAutoPoll(3360000); // arm -> due 3540000
    g_saveOk = false;
    MusicAutoPoll(3540000);
    Check(MusicActiveTrack() == 3 && gameStatus.code == GS_MUSIC_SAVE_FAILED, "auto/clear: the in-game failure sets the HUD message");
    MusicAutoPoll(3540000); // arm -> due 3720000
    g_saveOk = true; ui = UI_MENU;
    MusicAutoPoll(3720000);
    Check(MusicActiveTrack() == 4 && gameStatus.code == GS_NONE, "auto/clear: a successful save clears the HUD message too");

    // ---------- the stream-age guard: early switches defer ----------
    printf("== the stream-age guard: early switches defer\n");
    ResetFaults();
    g_clockAuto = false; // time now moves only when the test moves it
    AdvanceClock(1000); // the playing stream is well past the guard window
    Sleep(600); // real settle before an executed switch (the driver ages in real time; see the shutdown note below)
    Check(MusicSwitchTrack(1) == MusSwitchResult::Switched, "guard: an old-enough stream switches at once");
    int t0 = FakeNow(); // track 1's commit moment
    Check(MusicSwitchTrack(2) == MusSwitchResult::Deferred, "guard: a switch in the commit's first instants defers");
    Check(MusicActiveTrack() == 1 && MusicPendingTrack() == 2, "guard: the active track stays, the target is recorded");
    MusicAutoPoll(t0 + 100);
    Check(MusicActiveTrack() == 1 && MusicPendingTrack() == 2, "guard: the poll leaves a too-young stream alone");
    int savesBefore = g_saveCalls;
    Sleep(600); // real settle: the poll is about to execute the deferred switch, which releases track 1's stream
    MusicAutoPoll(t0 + 1100);
    Check(MusicActiveTrack() == 2 && MusicPendingTrack() == -1, "guard: the poll executes the deferred switch once the stream is old enough");
    Check(g_saveCalls == savesBefore + 1, "guard: the deferred switch persists when it lands");
    // a deferred MANUAL switch that fails on execution is reported
    AdvanceClock(1000);
    Sleep(600); // real settle before an executed switch
    Check(MusicSwitchTrack(3) == MusSwitchResult::Switched, "guard: setup switch lands");
    int t1 = FakeNow(); // track 3's commit moment
    rename("sounds/music5.wav", "sounds/music5.away");
    Check(MusicSwitchTrack(4) == MusSwitchResult::Deferred, "guard: the failing switch defers first");
    AdvanceClock(1100);
    PawnStatusDismiss();
    MusicAutoPoll(t1 + 1100);
    Check(MusicActiveTrack() == 3 && string(PawnStatusView()) == "that track could not be read", "guard: a deferred switch's failure is reported on execution");
    rename("sounds/music5.away", "sounds/music5.wav");
    // the same deferred failure, but the player has entered a
    // game before the poll services it: the message must land
    // on the HUD line - the game never draws the menu status
    // (v1.91.1 regression test for the post-push review's P2)
    AdvanceClock(1000);
    Sleep(600); // real settle before an executed switch
    Check(MusicSwitchTrack(2) == MusSwitchResult::Switched, "guard: game-case setup switch lands");
    int t3 = FakeNow(); // track 2's commit moment
    rename("sounds/music5.wav", "sounds/music5.away");
    Check(MusicSwitchTrack(4) == MusSwitchResult::Deferred, "guard: the game-case failing switch defers first");
    ui = UI_GAME; // the player enters a game before the poll runs
    AdvanceClock(1100);
    PawnStatusDismiss(); gameStatus = GameStatus();
    MusicAutoPoll(t3 + 1100);
    Check(MusicActiveTrack() == 2 && gameStatus.code == GS_MUSIC_TRACK_UNREADABLE && string(PawnStatusView()).empty(), "guard: a deferred failure in game is reported on the HUD, not the menu line");
    ui = UI_MENU;
    rename("sounds/music5.away", "sounds/music5.wav");
    // the burst pattern from the isolation probe: switch, switch
    // again at once, shut down immediately. Reaching the checks
    // below at all is the assertion - the shutdown waits out the
    // stream's remaining youth instead of releasing it early.
    AdvanceClock(1000);
    Sleep(600); // real settle before an executed switch
    Check(MusicSwitchTrack(4) == MusSwitchResult::Switched, "guard: burst setup switch lands");
    int t2 = FakeNow(); // track 4's commit moment
    Check(MusicSwitchTrack(0) == MusSwitchResult::Deferred, "guard: the burst's second switch defers");
    Sleep(600); // real settle: the poll is about to execute the burst's deferred switch
    MusicAutoPoll(t2 + 1100);
    Check(MusicActiveTrack() == 0 && MusicPendingTrack() == -1, "guard: the burst's deferred switch lands through the poll");
    Sleep(600); // leave the closing shutdown an aged stream: burst-then-shutdown survival itself is the isolation probe's regression (fresh processes, the real clock), not this suite's - its fake clock cannot age the driver
    g_clockAuto = true;

    RestoreAll();
    AudioShutdown();
#endif

    printf("----\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures;
}
