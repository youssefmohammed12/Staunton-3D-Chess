// Staunton - engine_tests.cpp (v1.61, audit item: a permanent engine
// test target that needs no OpenGL window)
//
// The in-game suites (Tests screen) exercise the engine inside the
// running game; this file is the independent counterpart the audit
// asked for: a small console program that links ONLY engine.cpp and
// checks move generation, legality, draw rules, PGN import and undo
// behaviour - including the regressions behind the v1.61 fixes
// (compact PGN move numbers, undo before the AI has replied).
//
// It is deliberately NOT a unit in Staunton.cbp, so the game build is
// untouched by it. Build and run it by hand:
//
//   Linux:  g++ -O2 -std=c++17 -I. tests/engine_tests.cpp engine.cpp -o engine_tests -lGL -lGLU -lglut && ./engine_tests
//   MinGW:  g++ -O2 -std=c++17 -I. tests/engine_tests.cpp engine.cpp -o engine_tests.exe -lfreeglut -lopengl32 -lglu32
//
// No display or window is needed: the two GLUT calls engine.cpp makes
// are satisfied by inert test doubles defined in this file.
//
// Exit code is the number of failed checks (0 = all pass).
#include "Staunton.h"
#include <cstdio>
#include <cstring>
#include <thread>
#include <chrono>
#include <filesystem>
#ifdef _WIN32
#include <process.h>
#else
#include <unistd.h>
#endif

// ---- test doubles for the engine dependencies that live elsewhere
// in the game build (main.cpp / audio.cpp), plus the two GLUT entry
// points engine.cpp calls: with no window (and no display) the real
// freeglut treats a redisplay request as fatal, so the tests provide
// inert versions and stay truly windowless.
Settings settings;
void Snd(int) {}
void PawnNoteMove(int, bool, bool) {} // the Guider's tutorial notes (pawn.cpp) are inert here - the pawn suite covers them against the real pawn.cpp
void PawnNoteHintDisplayed() {}
void PawnNoteGameFinished() {} // Stage 3's recorder notes (pawn.cpp) are inert here for the same reason - the pawn suite covers them against the real pawn.cpp, through the real engine
void PawnNoteGameResigned(bool, int) {}
void PawnNoteQueenCapture(int, int) {}
void PawnRecorderImportBegin() {}
void PawnRecorderImportEnd(bool) {}
void glutPostRedisplay() {}
// Step 2: GameOverParts renders through the string table
// (ui_text.cpp); the display seam is doubled here the same way
// the pawn notes are - this suite asserts identities and state,
// and the ui suite covers the real renderer in both languages
const char* UiStringIn(UiStrId, int) { return ""; }
int UiCommittedLang() { return 0; }
string GameStatusDisplayIn(const GameStatus&, const GameEndState&, int) { return ""; }
static int g_testElapsedMs = 0; // GLUT_ELAPSED_TIME double for hintUntilMs/resignArmUntilMs; NowMs() uses TestClockSet/TestClockClear.
int glutGet(int) { return g_testElapsedMs; }

static int g_checks = 0, g_failures = 0;
static void Check(bool ok, const char* name) {
    g_checks++;
    if (!ok) { g_failures++; printf("FAIL: %s\n", name); }
    else printf("pass: %s\n", name);
}

// square from file (0-7) and rank (1-8); engine rows run rank8 -> rank1
static int SQ(int file, int rank) { return (8 - rank) * 8 + file; }

// build a position from 8 strings, rank 8 first; PNBRQK white, pnbrqk
// black, '.' empty
static GameState Pos(const char* rows[8], bool wt, int castling, int ep) {
    GameState s;
    memset(s.b, 0, sizeof(s.b));
    for (int r = 0; r < 8; r++)
        for (int f = 0; f < 8; f++) {
            char c = rows[r][f];
            int v = 0;
            switch (c) {
                case 'P': v = PAWN; break; case 'N': v = KNIGHT; break; case 'B': v = BISHOP; break;
                case 'R': v = ROOK; break; case 'Q': v = QUEEN; break; case 'K': v = KING; break;
                case 'p': v = -PAWN; break; case 'n': v = -KNIGHT; break; case 'b': v = -BISHOP; break;
                case 'r': v = -ROOK; break; case 'q': v = -QUEEN; break; case 'k': v = -KING; break;
            }
            s.b[r * 8 + f] = v;
        }
    s.wt = wt; s.castling = castling; s.ep = ep; s.half = 0; s.wc = s.bc = 0;
    return s;
}

static bool HasMove(const vector<Move>& mv, int from, int to) {
    for (size_t i = 0; i < mv.size(); i++) if (mv[i].from == from && mv[i].to == to) return true;
    return false;
}
static bool HasCastle(const vector<Move>& mv, bool kingSide) {
    for (size_t i = 0; i < mv.size(); i++)
        if ((kingSide && mv[i].isCastleK) || (!kingSide && mv[i].isCastleQ)) return true;
    return false;
}
static long long Perft(GameState& s, int depth) {
    vector<Move> mv = LegalMoves(s, s.wt);
    if (depth == 1) return (long long)mv.size();
    long long n = 0;
    for (size_t i = 0; i < mv.size(); i++) {
        GameState child = s;
        Apply(child, mv[i]);
        n += Perft(child, depth - 1);
    }
    return n;
}
// play a move in the live game by coordinates (instant: no animation)
static bool PlaySq(int from, int to, int promo = 0) {
    vector<Move> mv = LegalMoves(state, state.wt);
    for (size_t i = 0; i < mv.size(); i++)
        if (mv[i].from == from && mv[i].to == to && mv[i].promo == promo) { DoMove(mv[i], true); return true; }
    return false;
}

// Batch 5A (L12) fixture helpers: direct file access for arranging
// sentinels and reading published diagnostic bytes back.
static bool WriteFixtureBytes(const char* path, const vector<unsigned char>& bytes) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = bytes.empty() || fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    if (fclose(f) != 0) ok = false;
    return ok;
}
static bool ReadFixtureBytes(const char* path, vector<unsigned char>& bytes) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    bytes.clear();
    unsigned char buf[4096];
    size_t n = 0;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
    bool ok = ferror(f) == 0;
    if (fclose(f) != 0) ok = false;
    return ok;
}
static bool HasDiagnosticTmpResidue(const char* dir) {
    std::error_code ec;
    for (const auto& e : std::filesystem::recursive_directory_iterator(dir, ec)) {
        if (e.path().filename().string().find(".tmp") != string::npos) return true;
    }
    return false;
}
// Batch 5A fix round: the diagnostic temp candidate names, mirrored
// so the fixture can plant sentinels exactly where a collision
// would land (PID candidate first, then attempt-numbered ones).
static long long FixturePid() {
#ifdef _WIN32
    return (long long)_getpid();
#else
    return (long long)getpid();
#endif
}
static string DiagnosticCandidateForTest(const char* target, int attempt) {
    string s = string(target) + "." + to_string(FixturePid());
    if (attempt > 0) s += "." + to_string(attempt);
    return s + ".tmp";
}
static int CountTmpFiles(const char* dir) {
    std::error_code ec;
    int n = 0;
    for (const auto& e : std::filesystem::directory_iterator(dir, ec)) {
        if (e.path().filename().string().find(".tmp") != string::npos) n++;
    }
    return n;
}

int main(int, char**) {
    // ---------- Batch 4B: domain-count identity ----------
    {
        bool idsOk = TC_COUNT == 6 && THEME_COUNT == 4 && SCENE_COUNT == 4;
        for (int i = 0; i < TC_COUNT; i++) idsOk = idsOk && (int)TC_LIST[i].id == i;
        Check(idsOk, "4B: TC identities sit at their indices; domain counts unchanged");
        Check(TC_LIST[TC_NO_CLOCK].base == 0.0f && TC_LIST[TC_15_10].base == 900.0f &&
              TC_LIST[TC_10_0].base == 600.0f,
              "4B: named TC identities carry the same clocks as before");
    }
    // ---------- Batch 5A: diagnostic write safety (L12) ----------
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::remove_all("diagnostic_test_scratch", ec);
        fs::create_directories("diagnostic_test_scratch/sub", ec);
        Check(PathHasSuffixCI("capture.ppm", ".ppm") && PathHasSuffixCI("capture.PpM", ".ppm")
              && !PathHasSuffixCI("capture.ppm.tmp", ".ppm") && !PathHasSuffixCI("captureppm", ".ppm")
              && !PathHasSuffixCI("", ".ppm") && !PathHasSuffixCI(nullptr, ".ppm") && !PathHasSuffixCI("capture.ppm", nullptr),
              "5A L12: PPM suffix validation is case-insensitive and refuses missing or trailing suffixes");

        const vector<unsigned char> oldBytes = { 'o', 'l', 'd', 0, 1 };
        const vector<unsigned char> newBytes = { 'n', 'e', 'w', 0, 2, 3 };
        vector<unsigned char> got;
        Check(WriteFixtureBytes("diagnostic_test_scratch/sub/out.bin", oldBytes), "5A L12: fixture sentinel written");
        Check(DiagnosticWriteBytesAtomic("diagnostic_test_scratch/sub/out.bin", newBytes.data(), newBytes.size())
              && ReadFixtureBytes("diagnostic_test_scratch/sub/out.bin", got) && got == newBytes,
              "5A L12: atomic diagnostic write replaces the named target with the complete new bytes");
        Check(!HasDiagnosticTmpResidue("diagnostic_test_scratch"), "5A L12: successful atomic write leaves no temp residue");
        Check(DiagnosticWriteBytesAtomic("diagnostic_test_scratch/sub/empty.bin", nullptr, 0)
              && ReadFixtureBytes("diagnostic_test_scratch/sub/empty.bin", got) && got.empty(),
              "5A L12: zero-byte diagnostic write publishes an empty file");
        Check(!DiagnosticWriteBytesAtomic("", newBytes.data(), newBytes.size())
              && !DiagnosticWriteBytesAtomic(nullptr, newBytes.data(), newBytes.size())
              && !DiagnosticWriteBytesAtomic("diagnostic_test_scratch/sub/bad.bin", nullptr, 3),
              "5A L12: atomic diagnostic write refuses empty paths and missing data");
        Check(!DiagnosticWriteBytesAtomic("diagnostic_test_scratch/missing/out.bin", newBytes.data(), newBytes.size())
              && !fs::exists("diagnostic_test_scratch/missing/out.bin"),
              "5A L12: missing parent directory fails without creating a target");
        fs::create_directories("diagnostic_test_scratch/targetdir.ppm", ec);
        Check(!DiagnosticWriteBytesAtomic("diagnostic_test_scratch/targetdir.ppm", newBytes.data(), newBytes.size())
              && fs::is_directory("diagnostic_test_scratch/targetdir.ppm"),
              "5A L12: a directory target fails and survives the refused publish");
        Check(!HasDiagnosticTmpResidue("diagnostic_test_scratch"), "5A L12: failed atomic writes clean up their temp files");

        const unsigned char rgbBottomUp[12] = { 10, 11, 12, 13, 14, 15, 20, 21, 22, 23, 24, 25 };
        const vector<unsigned char> ppmExpected = { 'P', '6', '\n', '2', ' ', '2', '\n', '2', '5', '5', '\n',
                                                    20, 21, 22, 23, 24, 25, 10, 11, 12, 13, 14, 15 };
        Check(DiagnosticWritePPM("diagnostic_test_scratch/sub/frame.PPM", rgbBottomUp, 2, 2)
              && ReadFixtureBytes("diagnostic_test_scratch/sub/frame.PPM", got) && got == ppmExpected,
              "5A L12: PPM writer emits the exact header and flips GL bottom-up rows to PPM top-down order");
        Check(WriteFixtureBytes("diagnostic_test_scratch/sub/frame.txt", oldBytes)
              && !DiagnosticWritePPM("diagnostic_test_scratch/sub/frame.txt", rgbBottomUp, 2, 2)
              && ReadFixtureBytes("diagnostic_test_scratch/sub/frame.txt", got) && got == oldBytes,
              "5A L12: PPM writer refuses a non-.ppm path and leaves the existing file untouched");
        Check(!DiagnosticWritePPM("diagnostic_test_scratch/missing/frame.ppm", rgbBottomUp, 2, 2)
              && !DiagnosticWritePPM("diagnostic_test_scratch/sub/bad.ppm", nullptr, 2, 2)
              && !DiagnosticWritePPM("diagnostic_test_scratch/sub/bad.ppm", rgbBottomUp, 0, 2),
              "5A L12: PPM writer fails accurately for unwritable paths and invalid pixels");
        Check(!HasDiagnosticTmpResidue("diagnostic_test_scratch"), "5A L12: PPM failures leave no temp residue");

        // ---- fix round: exclusive temp creation. A pre-existing
        // file at a temp candidate name is never truncated, written
        // or removed; the writer moves to the next candidate, and
        // cleanup removes only the temp it created itself.
        fs::create_directories("diagnostic_test_scratch/collide", ec);
        const char* collideTarget = "diagnostic_test_scratch/collide/out.bin";
        const vector<unsigned char> sentinelBytes = { 's', 'e', 'n', 0, 9, 8 };
        string sentinel0 = DiagnosticCandidateForTest(collideTarget, 0);
        string sentinel1 = DiagnosticCandidateForTest(collideTarget, 1);
        Check(WriteFixtureBytes(collideTarget, oldBytes)
              && WriteFixtureBytes(sentinel0.c_str(), sentinelBytes)
              && WriteFixtureBytes(sentinel1.c_str(), sentinelBytes),
              "5A L12 fix: collision sentinels planted at the PID temp candidate names");
        Check(DiagnosticWriteBytesAtomic(collideTarget, newBytes.data(), newBytes.size())
              && ReadFixtureBytes(collideTarget, got) && got == newBytes,
              "5A L12 fix: temp-name collision moves to a fresh candidate and still publishes");
        Check(ReadFixtureBytes(sentinel0.c_str(), got) && got == sentinelBytes
              && ReadFixtureBytes(sentinel1.c_str(), got) && got == sentinelBytes,
              "5A L12 fix: pre-existing PID temp files are neither truncated nor deleted");
        Check(CountTmpFiles("diagnostic_test_scratch/collide") == 2,
              "5A L12 fix: successful collision write leaves no temp of its own behind");
        // failure cleanup removes only its own temp: a directory
        // target fails at publish, after its temp was created.
        const char* dirTarget = "diagnostic_test_scratch/collide/targetdir.ppm";
        fs::create_directories(dirTarget, ec);
        string dirSentinel = DiagnosticCandidateForTest(dirTarget, 0);
        string dirOwnTemp = DiagnosticCandidateForTest(dirTarget, 1);
        Check(WriteFixtureBytes(dirSentinel.c_str(), sentinelBytes)
              && !DiagnosticWriteBytesAtomic(dirTarget, newBytes.data(), newBytes.size())
              && fs::is_directory(dirTarget)
              && ReadFixtureBytes(dirSentinel.c_str(), got) && got == sentinelBytes
              && !fs::exists(dirOwnTemp),
              "5A L12 fix: failed publish removes only its own temp; the colliding sentinel and directory survive");
        fs::remove(sentinel0, ec); fs::remove(sentinel1, ec); fs::remove(dirSentinel, ec);
        Check(CountTmpFiles("diagnostic_test_scratch/collide") == 0,
              "5A L12 fix: no temp residue remains once the fixture sentinels are removed");
        // exhausted candidates refuse: every name belongs to
        // someone else, so nothing may be touched at all.
        const char* fullTarget = "diagnostic_test_scratch/collide/full.bin";
        bool planted = WriteFixtureBytes(fullTarget, oldBytes);
        for (int i = 0; i < 64; i++)
            planted = planted && WriteFixtureBytes(DiagnosticCandidateForTest(fullTarget, i).c_str(), sentinelBytes);
        Check(planted && !DiagnosticWriteBytesAtomic(fullTarget, newBytes.data(), newBytes.size())
              && ReadFixtureBytes(fullTarget, got) && got == oldBytes
              && CountTmpFiles("diagnostic_test_scratch/collide") == 64
              && ReadFixtureBytes(DiagnosticCandidateForTest(fullTarget, 0).c_str(), got) && got == sentinelBytes
              && ReadFixtureBytes(DiagnosticCandidateForTest(fullTarget, 63).c_str(), got) && got == sentinelBytes,
              "5A L12 fix: exhausted temp candidates refuse without touching the target or any sentinel");
        for (int i = 0; i < 64; i++) fs::remove(DiagnosticCandidateForTest(fullTarget, i), ec);
        // concurrent same-target writers: distinct temps, whole
        // publishes, last publish wins - never a torn target.
        const char* raceTarget = "diagnostic_test_scratch/collide/race.bin";
        vector<unsigned char> raceA(200000), raceB(150000);
        for (size_t i = 0; i < raceA.size(); i++) raceA[i] = (unsigned char)(i % 251);
        for (size_t i = 0; i < raceB.size(); i++) raceB[i] = (unsigned char)(255 - (i % 241));
        std::atomic<bool> go{false};
        bool raceOkA = false, raceOkB = false;
        std::thread raceThreadA([&]() {
            while (!go.load()) std::this_thread::yield();
            raceOkA = DiagnosticWriteBytesAtomic(raceTarget, raceA.data(), raceA.size());
        });
        std::thread raceThreadB([&]() {
            while (!go.load()) std::this_thread::yield();
            raceOkB = DiagnosticWriteBytesAtomic(raceTarget, raceB.data(), raceB.size());
        });
        go.store(true);
        raceThreadA.join(); raceThreadB.join();
        Check((raceOkA || raceOkB) && ReadFixtureBytes(raceTarget, got) && (got == raceA || got == raceB),
              "5A L12 fix: concurrent same-target writers publish whole files; last publish wins, never torn");
        Check(CountTmpFiles("diagnostic_test_scratch/collide") == 0,
              "5A L12 fix: concurrent writers leave no temp residue");
    }
    // ---------- move generation: perft ----------
    {
        GameState s = InitialState();
        Check(Perft(s, 1) == 20, "perft initial depth 1 = 20");
        Check(Perft(s, 2) == 400, "perft initial depth 2 = 400");
        Check(Perft(s, 3) == 8902, "perft initial depth 3 = 8902");
        const char* kiwipete[8] = {
            "r...k..r", "p.ppqpb.", "bn..pnp.", "...PN...",
            ".p..P...", "..N..Q.p", "PPPBBPPP", "R...K..R"
        };
        GameState k = Pos(kiwipete, true, 15, -1);
        Check(Perft(k, 1) == 48, "perft kiwipete depth 1 = 48");
        Check(Perft(k, 2) == 2039, "perft kiwipete depth 2 = 2039");
        Check(Perft(k, 3) == 97862, "perft kiwipete depth 3 = 97862");
    }
    // ---------- castling legality ----------
    {
        const char* base[8] = {
            "k....r..", "........", "........", "........",
            "........", "........", "........", "R...K..R"
        };
        GameState s = Pos(base, true, 3, -1); // black rook f8 covers f1
        vector<Move> mv = LegalMoves(s, true);
        Check(!HasCastle(mv, true), "castling through check (f1 covered) is illegal");
        Check(HasCastle(mv, false), "queenside castling remains legal in the same position");
        const char* inChk[8] = {
            "k...r...", "........", "........", "........",
            "........", "........", "........", "R...K..R"
        };
        GameState s2 = Pos(inChk, true, 3, -1); // black rook e8: white is in check
        vector<Move> mv2 = LegalMoves(s2, true);
        Check(!HasCastle(mv2, true) && !HasCastle(mv2, false), "no castling out of check");
    }
    // ---------- en passant ----------
    {
        const char* epPos[8] = {
            "....k...", "........", "........", "...pP...",
            "........", "........", "........", "....K..."
        };
        GameState s = Pos(epPos, true, 0, SQ(3, 6)); // black pawn just went d7-d5
        vector<Move> mv = LegalMoves(s, true);
        bool epFound = false;
        for (size_t i = 0; i < mv.size(); i++)
            if (mv[i].isEP && mv[i].from == SQ(4, 5) && mv[i].to == SQ(3, 6)) epFound = true;
        Check(epFound, "en passant capture is generated");
        const char* epPin[8] = {
            "....k...", "........", "........", "K..pP..r",
            "........", "........", "........", "........"
        };
        GameState sp = Pos(epPin, true, 0, SQ(3, 6)); // capturing opens rank 5 to the rook
        vector<Move> mvp = LegalMoves(sp, true);
        bool epLeaks = false;
        for (size_t i = 0; i < mvp.size(); i++) if (mvp[i].isEP) epLeaks = true;
        Check(!epLeaks, "en passant exposing the king (rank pin) is illegal");
    }
    // ---------- promotion ----------
    {
        const char* pr[8] = {
            ".r.....k", "P.......", "........", "........",
            "........", "........", "........", "....K..."
        };
        GameState s = Pos(pr, true, 0, -1);
        vector<Move> mv = LegalMoves(s, true);
        int quiet = 0, capture = 0;
        bool seen[7] = {false};
        for (size_t i = 0; i < mv.size(); i++) {
            if (mv[i].from != SQ(0, 7) || mv[i].promo == 0) continue;
            if (mv[i].to == SQ(0, 8)) { quiet++; seen[mv[i].promo] = true; }
            if (mv[i].to == SQ(1, 8)) capture++;
        }
        Check(quiet == 4 && capture == 4 && seen[QUEEN] && seen[ROOK] && seen[BISHOP] && seen[KNIGHT],
              "promotion generates all four pieces, quiet and capturing");
    }
    // ---------- pinned piece ----------
    {
        const char* pin[8] = {
            "k...r...", "........", "........", "........",
            "........", "........", "....N...", "....K..."
        };
        GameState s = Pos(pin, true, 0, -1);
        vector<Move> mv = LegalMoves(s, true);
        bool knightMoved = false;
        for (size_t i = 0; i < mv.size(); i++) if (mv[i].from == SQ(4, 2)) knightMoved = true;
        Check(!knightMoved, "a pinned knight has no moves");
    }
    // ---------- insufficient material ----------
    {
        const char* kk[8] = { "....k...", "........", "........", "........", "........", "........", "........", "....K..." };
        Check(InsufficientMaterial(Pos(kk, true, 0, -1)), "K vs K is insufficient material");
        const char* kb[8] = { "....k...", "........", "........", "........", "........", "........", "........", "..B.K..." };
        Check(InsufficientMaterial(Pos(kb, true, 0, -1)), "KB vs K is insufficient material");
        const char* kn[8] = { "....k...", "........", "........", "........", "........", "........", "........", ".N..K..." };
        Check(InsufficientMaterial(Pos(kn, true, 0, -1)), "KN vs K is insufficient material");
        const char* kbbSame[8] = { "....k...", "........", "........", "........", ".....b..", "........", "........", "..B.K..." };
        Check(InsufficientMaterial(Pos(kbbSame, true, 0, -1)), "KB vs KB on the same colour is insufficient material");
        const char* kbbDiff[8] = { "....k...", "........", "........", "........", "..b.....", "........", "........", "..B.K..." };
        Check(!InsufficientMaterial(Pos(kbbDiff, true, 0, -1)), "KB vs KB on opposite colours is NOT insufficient material");
        const char* knn[8] = { "....k...", "........", "........", "........", "........", "........", "........", ".N..K.N." };
        Check(!InsufficientMaterial(Pos(knn, true, 0, -1)), "KNN vs K is NOT insufficient material");
        const char* kr[8] = { "....k...", "........", "........", "........", "........", "........", "........", "R...K..." };
        Check(!InsufficientMaterial(Pos(kr, true, 0, -1)), "KR vs K is NOT insufficient material");
    }
    // ---------- game-level draw rules (EvaluateEnd) ----------
    {
        Restart();
        aiEnabled = false;
        state.half = 100;
        positionHistory.clear();
        EvaluateEnd();
        Check(gameOver && gameStatus.code == GS_DRAW_FIFTY, "fifty-move rule ends the game");
        Restart();
        string key = PositionKey(state);
        positionHistory.clear();
        positionHistory.push_back(key);
        positionHistory.push_back(key);
        positionHistory.push_back(key);
        EvaluateEnd();
        Check(gameOver && gameStatus.code == GS_DRAW_THREEFOLD, "threefold repetition ends the game");
    }
    // ---------- PGN import ----------
    {
        Restart();
        aiEnabled = false;
        Check(ParsePGN("1. e4 e5 2. Nf3 Nc6 3. Bb5 a6 1-0") == PgnLoadResult::Loaded, "PGN with spaced move numbers loads");
        Check(moveLog.size() == 6 && state.b[SQ(1, 5)] == BISHOP && gameOver,
              "spaced PGN reaches the expected position and honours the result token");
        Restart();
        Check(ParsePGN("1.e4 e5 2.Nf3 Nc6 3.Bb5 a6") == PgnLoadResult::Loaded, "PGN with compact move numbers loads (v1.61)");
        Check(moveLog.size() == 6 && state.b[SQ(1, 5)] == BISHOP && !gameOver,
              "compact PGN reaches the same position as the spaced form");
        Restart();
        Check(ParsePGN("1.e4 e5 2.Nf3 Nc6 3.Bc4 Bc5 4.O-O Nf6 5.d3 O-O") == PgnLoadResult::Loaded, "compact PGN with castling loads");
        Check(state.b[SQ(6, 1)] == KING && state.b[SQ(6, 8)] == -KING, "both kings castled in the compact game");
        Restart();
        Check(ParsePGN("1.e4 d6 2.e5 f5 3.exf6") == PgnLoadResult::Loaded, "compact PGN with en passant loads");
        Check(state.b[SQ(5, 6)] == PAWN, "the en passant pawn lands on f6");
        Restart();
        Check(ParsePGN("1.h4 a5 2.h5 a4 3.h6 a3 4.hxg7 axb2 5.gxh8=Q bxa1=Q") == PgnLoadResult::Loaded,
              "compact PGN with promotions and a 5... token loads");
        Check(state.b[SQ(7, 8)] == QUEEN && state.b[SQ(0, 1)] == -QUEEN, "both promotions landed");
        // malformed input must roll back and keep the live game
        Restart();
        Check(ParsePGN("1. e4") == PgnLoadResult::Loaded, "setup game for the rollback test loads");
        Check(ParsePGN("1. d4 d5 2. Blah") != PgnLoadResult::Loaded, "a PGN with an illegal token is rejected");
        Check(moveLog.size() == 1 && state.b[SQ(4, 4)] == PAWN, "the live game survives a rejected PGN");
    }
    // ---------- undo behaviour (v1.61 regression) ----------
    {
        // human-only: one ply at a time
        Restart();
        aiEnabled = false;
        PlaySq(SQ(4, 2), SQ(4, 4));
        PlaySq(SQ(4, 7), SQ(4, 5));
        Undo();
        Check(moveLog.size() == 1 && state.wt == false, "undo without AI takes back one ply");
        // vs AI, after the AI has replied: two plies (the reply + your move)
        Restart();
        aiEnabled = true; aiPlaysWhite = false;
        PlaySq(SQ(4, 2), SQ(4, 4));   // human e4
        PlaySq(SQ(4, 7), SQ(4, 5));   // AI e5
        Undo();
        Check(moveLog.size() == 0 && state.wt == true, "undo after the AI reply takes back two plies");
        // vs AI, before the AI has replied: only your own last move
        Restart();
        aiEnabled = true; aiPlaysWhite = false;
        PlaySq(SQ(4, 2), SQ(4, 4));   // human e4
        PlaySq(SQ(4, 7), SQ(4, 5));   // AI e5
        PlaySq(SQ(6, 1), SQ(5, 3));   // human Nf3 - AI has not replied yet
        Undo();
        Check(moveLog.size() == 2 && state.wt == true && state.b[SQ(6, 1)] == KNIGHT,
              "undo before the AI reply takes back only the human's move (v1.61)");
        aiEnabled = false;
    }
    // ---------- search (v1.61: draws + termination) ----------
    {
        const char* mate[8] = {
            "R.....k.", ".....ppp", "........", "........",
            "........", "........", "........", "....K..."
        };
        // rook already on a8 is the delivered mate; step back one ply:
        const char* pre[8] = {
            "......k.", ".....ppp", "........", "........",
            "........", "........", "........", "R...K..."
        };
        (void)mate;
        GameState root = Pos(pre, true, 0, -1);
        Move out; int score = 0;
        Check(RootIteration(root, 2, 0, out, score) && out.from == SQ(0, 1) && out.to == SQ(0, 8) && score > 90000,
              "search finds the mate in one");
        const char* kbk[8] = { "....k...", "........", "........", "........", "........", "........", "........", "..B.K..." };
        GameState dead = Pos(kbk, true, 0, -1);
        Move out2; int score2 = -1;
        Check(RootIteration(dead, 2, 0, out2, score2) && score2 == 0,
              "search scores dead material as a draw (v1.61)");
        const char* kiwipete[8] = {
            "r...k..r", "p.ppqpb.", "bn..pnp.", "...PN...",
            ".p..P...", "..N..Q.p", "PPPBBPPP", "R...K..R"
        };
        GameState k = Pos(kiwipete, true, 15, -1);
        Move out3; int score3 = 0;
        bool okSearch = RootIteration(k, 3, 0, out3, score3);
        vector<Move> legal = LegalMoves(k, true);
        Check(okSearch && HasMove(legal, out3.from, out3.to), "search terminates on a tactical position with a legal move");
    }
    // ---------- quiescence draws + terminal order (v1.61.1) ----------
    {
        // fifty-move rule inside quiescence: Qxa8 wins a clean rook, but
        // at half=100 the position is a draw before any capture is seen
        const char* rook[8] = {
            "r...k...", "........", "........", "........",
            "........", "........", "........", "Q...K..."
        };
        GameState live = Pos(rook, true, 0, -1);
        live.half = 99;
        Check(Quiescence(live, -200000, 200000, 0) > 100,
              "quiescence finds the winning capture below the fifty-move limit");
        GameState drawn = Pos(rook, true, 0, -1);
        drawn.half = 100;
        Check(Quiescence(drawn, -200000, 200000, 0) == 0,
              "quiescence scores the fifty-move position as a draw (v1.61.1)");
        // stalemate: black king a8, white queen b6 + king c6 - not in
        // check, no legal move; v1.61 returned the static eval (a queen up)
        const char* stale[8] = {
            "k.......", "........", ".QK.....", "........",
            "........", "........", "........", "........"
        };
        GameState sm = Pos(stale, false, 0, -1);
        Check(Quiescence(sm, -200000, 200000, 0) == 0,
              "quiescence scores stalemate as a draw (v1.61.1)");
        Check(Quiescence(sm, -200000, 200000, 1000) == 0,
              "stalemate still scores as a draw beyond the ply cap (v1.61.1)");
        // checkmate exactly at the cap: queen b7 covers a7/b8, protected
        // by the king on c6; v1.61 returned the static eval at the cap
        const char* mate[8] = {
            "k.......", ".Q......", "..K.....", "........",
            "........", "........", "........", "........"
        };
        GameState mt = Pos(mate, false, 0, -1);
        Check(Quiescence(mt, -200000, 200000, 49) == -100000 + 49,
              "checkmate still scores as mate beyond the ply cap (v1.61.1; v1.84: realistic ply 49 - QSEARCH_MAX_PLY is 48 - under the unified -MATE_SCORE + ply convention)");
        // mate delivered on the 100th half-move is a win, not a
        // fifty-move draw - terminal detection precedes the clock check
        GameState mt100 = Pos(mate, false, 0, -1);
        mt100.half = 100;
        Check(Quiescence(mt100, -200000, 200000, 0) == -100000,
              "checkmate at half=100 scores as mate, not a fifty-move draw (v1.61.2)");
    }
    // ---------- quiescence v1.84: tactical-only search + unified mate score ----------
    {
        // (final approval 1a) stalemate with the static eval ABOVE beta:
        // terminal detection precedes the stand-pat cutoff, so the
        // result is the draw, never beta. The stalemate position from
        // the v1.61.1 block: black to move is a queen down (eval about
        // -900 for the side to move), so beta = -2000 sits below it.
        const char* stale[8] = {
            "k.......", "........", ".QK.....", "........",
            "........", "........", "........", "........"
        };
        GameState sm = Pos(stale, false, 0, -1);
        Check(Quiescence(sm, -200000, -2000, 0) == 0,
              "v1.84: stalemate with stand-pat above beta still scores 0, not beta");
        // (final approval 1b) the complement: no legal tactical move
        // but a legal quiet move exists, stand-pat above beta - the
        // normal stand-pat cutoff must come back, not a false stalemate
        const char* quiet[8] = {
            "....k...", "........", "........", "........",
            "........", "........", "........", "R...K..."
        };
        GameState qp = Pos(quiet, true, 0, -1);
        Check(Quiescence(qp, -200000, 100, 0) == 100,
              "v1.84: quiet legal moves with stand-pat above beta return the stand-pat cutoff, not a false stalemate");
        // mate in one, delivered by a capture, found through quiescence:
        // Qxb7 is mate (protected by Kc6) - exactly MATE_SCORE - 1
        const char* mate1[8] = {
            "k.......", ".p......", ".QK.....", "........",
            "........", "........", "........", "........"
        };
        GameState m1 = Pos(mate1, true, 0, -1);
        Check(Quiescence(m1, -200000, 200000, 0) == 100000 - 1,
              "v1.84: mate in one through quiescence scores MATE_SCORE - 1");
        // mate in three plies: 1.Qa6+ Kb8 2.Qxb7#. The b7 pawn is
        // pinned against its king by Be4 (a8-b7-c6-d5-e4), so bxa6 is
        // illegal; Kb5 and Rh6 both cover a6; Kb8 is the only flight
        // (a7 is covered by the queen's file). No mate in one exists:
        // Qxb7 is not a queen move from d6, Bxb7+ is refuted by Kxb7
        // (nothing protects b7 until the queen lands there, when Be4
        // does), and every other root check lets the king out via b8.
        const char* mate3[8] = {
            "k.......", ".p......", "...Q...R", ".K......",
            "....B...", "........", "........", "........"
        };
        GameState m3 = Pos(mate3, true, 0, -1);
        Check(Search(m3, 2, -200000, 200000, 0) == 100000 - 3,
              "v1.84: mate in three scores MATE_SCORE - 3, below mate in one");
        // the same terminal position scores identically through either
        // search at the same root distance, and later is better for
        // the mated side (delaying a forced mate is preferred)
        const char* mate[8] = {
            "k.......", ".Q......", "..K.....", "........",
            "........", "........", "........", "........"
        };
        GameState mt = Pos(mate, false, 0, -1);
        Check(Quiescence(mt, -200000, 200000, 5) == -100000 + 5 &&
              Search(mt, 2, -200000, 200000, 5) == -100000 + 5,
              "v1.84: the same mate scores the same through Search and Quiescence at the same ply");
        Check(Quiescence(mt, -200000, 200000, 3) < Quiescence(mt, -200000, 200000, 5),
              "v1.84: being mated sooner scores worse than being mated later");
        // quiet promotion is tactical and must be searched: a7-a8=Q
        // wins a queen over the stand-pat pawn
        const char* promo[8] = {
            ".......k", "P.......", "..K.....", "........",
            "........", "........", "........", "........"
        };
        GameState pr = Pos(promo, true, 0, -1);
        Check(Quiescence(pr, -200000, 200000, 0) > 400,
              "v1.84: quiescence searches the quiet promotion");
        // en passant is tactical and must be searched: exd6 e.p. wins
        // the pawn outright (the black king is too far to recapture)
        const char* epp[8] = {
            "....k...", "........", "........", "...pP...",
            "........", "........", "........", "....K..."
        };
        GameState ep = Pos(epp, true, 0, SQ(3, 6));
        Check(Quiescence(ep, -200000, 200000, 0) > 50,
              "v1.84: quiescence searches the en passant capture");
        // a pinned capture is illegal and must be rejected: Re2 is
        // pinned by Re8 against Ke1, so Rxa2 (winning the queen) is
        // not available; remove the pinning rook and the same capture
        // becomes the best move - the scores must differ clearly
        const char* pin[8] = {
            "....r..k", ".....b..", "........", "........",
            "........", "........", "q...R...", "....K..."
        };
        const char* nopin[8] = {
            ".......k", ".....b..", "........", "........",
            "........", "........", "q...R...", "....K..."
        };
        GameState pn = Pos(pin, true, 0, -1), np = Pos(nopin, true, 0, -1);
        Check(Quiescence(np, -200000, 200000, 0) > Quiescence(pn, -200000, 200000, 0) + 300,
              "v1.84: quiescence rejects the pinned rook's illegal queen capture");
        // in check, EVERY legal evasion is searched, quiet ones
        // included: Ke1 is in check from Re8 and survives only through
        // quiet king moves or the Bf1-e2 block - a tactical-only
        // in-check search would call this mate
        const char* inchk[8] = {
            "....r..k", "........", "........", "........",
            "........", "........", "........", "....KB.."
        };
        GameState ic = Pos(inchk, true, 0, -1);
        Check(Quiescence(ic, -200000, 200000, 0) > -90000,
              "v1.84: quiescence searches quiet evasions when in check");
    }
    // ---------- mate-delay SELECTION (v1.84.2, v1.84 review finding 4) ----------
    {
        // The formula tests above score positions; this one makes the
        // engine CHOOSE. The net is the verified mate-in-3 position
        // plus a black rook on b8, Black to move. Every defence loses
        // by force, but at different distances: 1...Ka7 walks into
        // 2.Qa6 mate at ply 2 (b8 is blocked by Black's own rook and
        // a6 is defended by Kb5), while 1...Rc8 vacates b8 and delays
        // the same mate to ply 4 (2.Qa6+ Kb8 3.Qxb7). A search that
        // prefers the delayed mate returns -MATE_SCORE + 4 at the
        // root; one that takes the fast line returns -MATE_SCORE + 2.
        // (Position and values verified against the engine itself.)
        const char* root[8] = {
            "kr......", ".p......", "...Q...R", ".K......",
            "....B...", "........", "........", "........"
        };
        const char* fast[8] = { // after 1...Ka7: Qa6 is mate at ply 2
            ".r......", "kp......", "...Q...R", ".K......",
            "....B...", "........", "........", "........"
        };
        const char* delay[8] = { // after 1...Rc8: Qa6+ Kb8 Qxb7 mates at ply 4
            "k.r.....", ".p......", "...Q...R", ".K......",
            "....B...", "........", "........", "........"
        };
        GameState fastPos = Pos(fast, true, 0, -1), delayPos = Pos(delay, true, 0, -1), rootPos = Pos(root, false, 0, -1);
        Check(Search(fastPos, 1, -200000, 200000, 1) == 100000 - 2,
              "v1.84.2: the fast defence is mated at ply 2");
        Check(Search(delayPos, 2, -200000, 200000, 1) == 100000 - 4,
              "v1.84.2: vacating b8 delays the mate to ply 4");
        Check(Search(rootPos, 3, -200000, 200000, 0) == -100000 + 4,
              "v1.84.2: the engine SELECTS the delaying defence over the fast mate");
    }
    // ---------- hint worker contention (v1.84 E3; forced interleavings v1.84.3) ----------
    {
        // v1.84.3: the v1.84 tests assumed their interleavings and
        // the v1.84.2 tests observed them - but an observed state is
        // point-in-time, and the worker could finish between the
        // observation and the test's next action. These versions
        // FORCE every interleaving with the latch hooks: a latched
        // worker provably holds searchMutex at a known point, and a
        // queued worker provably cannot acquire it while the holder
        // is latched. Nothing here relies on a sleep landing well.
        const char* kiwipete[8] = {
            "r...k..r", "p.ppqpb.", "bn..pnp.", "...PN...",
            ".p..P...", "..N..Q.p", "PPPBBPPP", "R...K..R"
        };
        state = Pos(kiwipete, true, 15, -1);
        gameOver = false; promoPending = false; anim.active = false; reviewing = false; // earlier blocks may have ended a game - ShowHint's guards must pass for the test to mean anything
        aiEnabled = false; // hints are allowed; AIThinkStart is driven directly below
        aiLevel = 2;       // Hard: the AI's search is the mutex holder in (a)
        // (a) the queued hint, forced: the AI is LATCHED inside its
        // search -> the hint is established WAITING for the mutex ->
        // the position is invalidated while both are pinned -> the
        // AI is released and completes -> the queued hint takes the
        // mutex, sees the stale epoch and exits WITHOUT searching,
        // so no hint is ever displayed for the old position.
        TestHookArmAIHold();
        AIThinkStart();
        bool aiHeld = false;
        for (int i = 0; i < 500 && !aiHeld; i++) { if (TestHookAIHeld()) aiHeld = true; else std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        Check(aiHeld, "v1.84.3: the AI worker is latched inside its search, holding searchMutex");
        ShowHint();        // the worker spawns and blocks on searchMutex
        bool hintWaiting = false;
        for (int i = 0; i < 500 && !hintWaiting; i++) { if (TestHookHintWaiting()) hintWaiting = true; else std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        Check(hintWaiting, "v1.84.3: the hint worker is established waiting for searchMutex");
        vector<Move> mv = LegalMoves(state, state.wt);
        if (!mv.empty()) DoMove(mv[0], true); // invalidates BOTH epochs while the AI is still latched and the hint still queued
        TestHookReleaseAI();
        for (int i = 0; i < 400 && AIThinkBusy(); i++) { // up to ~8 s for the AI to finish
            AIThinkService();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        for (int i = 0; i < 25; i++) { // the queued hint takes the mutex, sees the stale epoch and exits - service throughout
            HintService();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        Check(hintSan.empty() && hintFrom == -1,
              "v1.84.3: a hint queued behind the AI and invalidated never displays");
        // (b) the active hint, forced: the hint worker is LATCHED
        // inside HintSearchRun -> the position is invalidated while
        // it is pinned -> it is released and its first search tick
        // sees the stale epoch and aborts. With no completed root
        // move it publishes nothing, and the service's epoch check
        // discards anything that remained. (The no-delay property
        // for the next AI search is structural - the tick checks
        // the thread-local epoch every 1024 nodes - and is covered
        // by the in-game protocol.)
        state = Pos(kiwipete, true, 15, -1);
        TestHookArmHintHold();
        ShowHint();
        bool hintHeld = false;
        for (int i = 0; i < 500 && !hintHeld; i++) { if (TestHookHintHeld()) hintHeld = true; else std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        Check(hintHeld, "v1.84.3: the hint worker is latched inside its search");
        vector<Move> mv2 = LegalMoves(state, state.wt);
        if (!mv2.empty()) DoMove(mv2[0], true); // the epoch bump lands while the hint is pinned
        TestHookReleaseHint();
        for (int i = 0; i < 100; i++) {
            HintService();
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        Check(hintSan.empty() && hintFrom == -1,
              "v1.84.3: a hint invalidated while latched in its search never displays");
        // (c) the positive path (v1.84.2): a hint requested for an
        // unchanged position is DELIVERED, and the delivered move is
        // legal in that position. The rejection tests above are only
        // meaningful if the normal path demonstrably works.
        state = Pos(kiwipete, true, 15, -1);
        hintSan.clear(); hintFrom = -1; hintTo = -1;
        ShowHint();
        for (int i = 0; i < 500 && hintFrom < 0; i++) {
            HintService();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        bool legal = false;
        for (const Move& m : LegalMoves(state, state.wt)) if (m.from == hintFrom && m.to == hintTo) legal = true;
        Check(hintFrom >= 0 && !hintSan.empty() && legal,
              "v1.84.2: a hint for an unchanged position is delivered and is a legal move");
        // (d) the no-completed-root-move regression (v1.84 review
        // finding 1), exercised through the DEADLINE itself: the
        // hint worker is latched just after its 600 ms deadline is
        // set, the test advances the controllable clock far past it
        // and releases the latch - the first root search aborts on
        // its first tick, no root move completes, and the
        // unevaluated first ordered move must NOT be published.
        state = Pos(kiwipete, true, 15, -1);
        hintSan.clear(); hintFrom = -1; hintTo = -1;
        TestClockSet(0); // deadline will be 600 ms on the test clock
        TestHookArmHintHold();
        ShowHint();
        bool heldD = false;
        for (int i = 0; i < 500 && !heldD; i++) { if (TestHookHintHeld()) heldD = true; else std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        Check(heldD, "v1.84.3: the hint worker is latched after its deadline is set (deadline regression)");
        TestClockSet(1000000); // far past the 600 ms hint budget - every search tick now sees the deadline expired
        TestHookReleaseHint();
        bool settledD = false;
        for (int i = 0; i < 200; i++) {
            HintService();
            if (!HintSearching() && i >= 10) { settledD = true; break; }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        TestClockClear();
        Check(settledD && hintSan.empty() && hintFrom == -1,
              "v1.84.3: a hint whose first root search dies on the deadline publishes nothing");
        // (e) the game-over delivery guard (v1.84 review finding 3):
        // the hint worker completes a REAL result for an unchanged
        // position - the epoch still matches, so without the guard
        // this publishes - and only THEN does the game end (resign /
        // agreed draw move no piece). HintService must discard it.
        state = Pos(kiwipete, true, 15, -1);
        hintSan.clear(); hintFrom = -1; hintTo = -1;
        ShowHint();
        bool seenSearching = false;
        for (int i = 0; i < 500 && !seenSearching; i++) { if (HintSearching()) seenSearching = true; else std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        bool searchSettled = false;
        for (int i = 0; i < 500 && !searchSettled; i++) { if (seenSearching && !HintSearching()) searchSettled = true; else std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        Check(searchSettled, "v1.84.3: the hint worker completed a real search before the game ends (game-over regression)");
        std::this_thread::sleep_for(std::chrono::milliseconds(100)); // the worker sets its done flag immediately after the search - let the result be fully pending
        gameOver = true; // the game ends BEFORE the result is serviced; no move, no epoch bump
        for (int i = 0; i < 50; i++) {
            HintService();
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        gameOver = false;
        Check(hintSan.empty() && hintFrom == -1,
              "v1.84.3: a finished hint is discarded when the game has ended before delivery");
        AIThinkShutdown(); // releases any latch, then joins both workers - nothing outlives the process
    }
    // Round 3 regressions: A2 (save from review) and A6 (empty/tag-only PGN + quoted ']' in tag)
    {
        Restart();
        Check(ParsePGN("1. e4 e5 2. Qh5 Nc6 3. Bc4 Nf6 4. Qxf7#") == PgnLoadResult::Loaded, "setup decisive game for review-save test");
        Check(gameOver && GameResult() == "1-0", "checkmate sets GameResult to 1-0");
        EnterReview();
        ShowPly(0);
        string pgnOut = BuildPGN();
        Check(pgnOut.find("[Result \"1-0\"]") != string::npos, "A2: BuildPGN preserves 1-0 while reviewing");
        ExitReview();

        Check(ParsePGN("[Event \"Empty Game\"]\n\n") != PgnLoadResult::Loaded, "A6: tag-only PGN with zero moves is rejected");
        Check(moveLog.size() == 7 && gameOver && GameResult() == "1-0", "A6: rejected tag-only PGN preserves the live game");

        Check(ParsePGN("[Event \"Open [Group A]\"]\n\n1. d4 d5 *") == PgnLoadResult::Loaded, "A6: PGN with ']' inside quoted tag value loads");
        Check(moveLog.size() == 2, "A6: quoted-bracket tag PGN applied both moves");
    }
    // Round 4 regressions: A1 (ExitReview preserves non-board endings), A2 (Undo AI-as-White + started), A3 (Resign guards), B1 (GameSnapshot preserves gameResult)
    {
        // A1: ExitReview preserves resigned ending & result
        Restart();
        Check(ParsePGN("1. e4 e5") == PgnLoadResult::Loaded, "R4 A1: setup game for resign-review test");
        Resign(); Resign();
        Check(gameOver && GameResult() == "0-1", "R4 A1: White resignation sets gameOver and 0-1");
        EnterReview(); ShowPly(0); ExitReview();
        Check(gameOver && GameResult() == "0-1" && gameStatus.code == GS_RESIGNED && gameEnd.kind == GameEndKind::Resignation,
              "R4 A1: ExitReview preserves resigned gameOver, 0-1 result, status identity, and gameEnd");

        // B1: GameSnapshotSave / Restore preserves gameResult
        GameSnapshotSave();
        Restart();
        Check(!gameOver && GameResult() == "*", "R4 B1: Restart clears gameResult to *");
        Check(GameSnapshotRestore() && gameOver && GameResult() == "0-1",
              "R4 B1: GameSnapshotRestore preserves gameOver and 0-1 gameResult");

        // A2: Undo AI-as-White opening move re-arms AI and clears started
        aiEnabled = true; aiPlaysWhite = true;
        Restart();
        Move e4{}; e4.from = 52; e4.to = 36;
        DoMove(e4, true);
        Check(started && !state.wt, "R4 A2: AI opening move sets started and switches to Black");
        Undo();
        Check(moveLog.empty() && !started && state.wt && aiPending,
              "R4 A2: Undo of AI opening move clears started and re-arms aiPending for White");
        aiEnabled = false; aiPlaysWhite = false; aiPending = false;

        // A3: Resign guards (AI turn, anim.active, side-to-move change invalidates arm)
        Restart();
        aiEnabled = true; aiPlaysWhite = true;
        Resign(); Resign();
        Check(!gameOver && !resignArmed, "R4 A3: Resign ignored on AI turn");
        aiEnabled = false; aiPlaysWhite = false;

        anim.active = true;
        Resign(); Resign();
        Check(!gameOver && !resignArmed, "R4 A3: Resign ignored while anim.active");
        anim.active = false;

        Resign(); // arms for White
        Check(resignArmed, "R4 A3: Resign arms for White");
        state.wt = false; // side changed before confirmation
        Resign();
        Check(!gameOver && resignArmed, "R4 A3: side-to-move change re-arms for Black instead of resigning");
        Resign();
        Check(gameOver && GameResult() == "1-0", "R4 A3: second press on Black's turn resigns Black (1-0)");
    }
    // Round 5 regression: B1 (Undo resets lastDrawDeclinePly)
    {
        Restart();
        Check(ParsePGN("1. e4 e5") == PgnLoadResult::Loaded, "R5 B1: setup short game for draw-decline undo test");
        lastDrawDeclinePly = (int)moveLog.size();
        Check(lastDrawDeclinePly != -1, "R5 B1: lastDrawDeclinePly armed at current ply");
        Undo();
        Check(lastDrawDeclinePly == -1, "R5 B1: Undo resets lastDrawDeclinePly");
    }
    // ---------- Batch 2B: PGN import honesty ----------
    {
        auto fenPgn = [](const char* fen, const char* moves) {
            return string("[SetUp \"1\"]\n[FEN \"") + fen + "\"]\n\n" + moves;
        };
        auto boardEq = [](const GameState& a, const GameState& b) {
            for (int i = 0; i < 64; i++) if (a.b[i] != b.b[i]) return false;
            return a.wt == b.wt && a.castling == b.castling && a.ep == b.ep && a.half == b.half;
        };
        aiEnabled = false; tcIndex = 0;
        // D1: Black-to-move FEN, numbering, round-trip, ply 0
        Restart();
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R b - - 0 23", "23... Kd7 24. Rh7+ Ke6")) == PgnLoadResult::Loaded,
              "2B D1: black-to-move FEN with 23... movetext loads");
        Check(gameSetup.fromFen && gameSetup.fullmove == 23 && !gameSetup.initial.wt && moveLog.size() == 3,
              "2B D1: setup record carries origin side/fullmove");
        {
            string out = BuildPGN();
            Check(out.find("[SetUp \"1\"]") != string::npos &&
                  out.find("[FEN \"4k3/8/8/8/8/8/8/4K2R b - - 0 23\"]") != string::npos &&
                  out.find("23... Kd7 24. Rh7+ Ke6") != string::npos,
                  "2B D1: export re-emits SetUp/FEN and 23... numbering");
            GameState before = state;
            Check(ParsePGN(out) == PgnLoadResult::Loaded && boardEq(state, before) && moveLog.size() == 3,
                  "2B D1: save->load round-trip reproduces the FEN game");
        }
        EnterReview(); ShowPly(0);
        Check(boardEq(state, gameSetup.initial), "2B D6: setup position is ply 0 in review");
        ExitReview();
        while (!moveLog.empty()) Undo();
        Check(boardEq(state, gameSetup.initial) && !started, "2B D6: undo floor is the setup position");
        Undo();
        Check(boardEq(state, gameSetup.initial), "2B D6: undo at ply 0 is a no-op");
        Restart();
        Check(!gameSetup.fromFen && BuildPGN().find("[SetUp") == string::npos,
              "2B D1: Restart clears the setup record, export clean");
        // D1/D2: castling + ep from FEN, fifty from halfmove 99
        Check(ParsePGN(fenPgn("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1", "1. O-O O-O-O")) == PgnLoadResult::Loaded &&
              state.b[SQ(6, 1)] == KING && state.b[SQ(2, 8)] == -KING,
              "2B D1: FEN castling rights castle both sides");
        Check(ParsePGN(fenPgn("4k3/8/8/3pP3/8/8/8/4K3 w - d6 0 1", "1. exd6")) == PgnLoadResult::Loaded &&
              state.b[SQ(3, 6)] == PAWN && state.b[SQ(3, 5)] == 0,
              "2B D1: FEN en-passant capture as first move");
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R w - - 99 40", "40. Rh2")) == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::FiftyMove,
              "2B D2: halfmove 99 + quiet move ends fifty-move");
        // finished set-ups load finished with the board reason
        Check(ParsePGN(string("[Result \"*\"]\n") +
                       fenPgn("rnb1kbnr/pppp1ppp/8/4p3/6Pq/5P2/PPPPP2P/RNBQKBNR w KQkq - 1 3", "*")) == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::Checkmate,
              "2B D1: checkmate FEN loads finished, Result * agrees");
        Check(ParsePGN(fenPgn("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", "*")) == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::Stalemate,
              "2B D1: stalemate FEN loads finished");
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K3 w - - 0 1", "*")) == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::InsufficientMaterial,
              "2B D1: insufficient-material FEN loads finished");
        // zero-move FEN: puzzle playable / decisive finished
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R w - - 0 1", "")) == PgnLoadResult::Loaded &&
              !gameOver && !started && moveLog.empty(),
              "2B D3: zero-move FEN puzzle loads playable, clocks unstarted");
        Check(ParsePGN(string("[Result \"1-0\"]\n") +
                       fenPgn("4k3/8/8/8/8/8/8/4K2R w - - 0 1", "1-0")) == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::ImportedResult,
              "2B D3: zero-move FEN + decisive result loads finished ImportedResult");
        // standard-FEN normalisation vs standard placement at move 23
        Check(ParsePGN(fenPgn("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", "1. e4")) == PgnLoadResult::Loaded &&
              !gameSetup.fromFen && BuildPGN().find("[SetUp") == string::npos,
              "2B D2: standard-start FEN normalises, export has no SetUp/FEN");
        Check(ParsePGN(fenPgn("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 23", "23. e4")) == PgnLoadResult::Loaded &&
              gameSetup.fromFen && BuildPGN().find("23. e4") != string::npos,
              "2B D2: standard placement at fullmove 23 stays a setup game");
        // fix round: zero-move source table - explicit standard
        // FEN is a FEN import even though it normalises
        Check(ParsePGN("[Event \"x\"]\n\n") == PgnLoadResult::NoMoves,
              "2B fix: standard PGN, no moves, no FEN -> NoMoves");
        Check(ParsePGN(fenPgn("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", "")) == PgnLoadResult::Loaded &&
              !gameOver && !gameSetup.fromFen && moveLog.empty() &&
              BuildPGN().find("[SetUp") == string::npos,
              "2B fix: standard-start FEN, no moves -> Loaded normalised standard game");
        Check(ParsePGN(string("[Result \"1-0\"]\n") +
                       fenPgn("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", "1-0")) == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::ImportedResult && !gameSetup.fromFen,
              "2B fix: standard-start FEN + decisive result, no moves -> Loaded ImportedResult");
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R w - - 0 1", "")) == PgnLoadResult::Loaded &&
              gameSetup.fromFen && !gameOver,
              "2B fix: non-standard FEN, no moves -> Loaded setup game");
        // fix round: currentLegal invariant after zero-move FEN seed
        {
            vector<Move> expect = LegalMoves(state, state.wt);
            bool same = expect.size() == currentLegal.size();
            for (size_t k = 0; same && k < expect.size(); k++) {
                bool found = false;
                for (size_t j = 0; j < currentLegal.size(); j++)
                    if (currentLegal[j].from == expect[k].from &&
                        currentLegal[j].to == expect[k].to &&
                        currentLegal[j].promo == expect[k].promo) found = true;
                if (!found) same = false;
            }
            Check(same && !currentLegal.empty(),
                  "2B fix: currentLegal matches imported zero-move FEN position");
            Check(PlaySq(SQ(7, 1), SQ(7, 2)) && moveLog.size() == 1 &&
                  currentLegal.size() == LegalMoves(state, state.wt).size(),
                  "2B fix: first move from zero-move FEN plays, cache follows");
        }
        // castling permutation, ep without adjacent pawn, counters preserved
        Check(ParsePGN(fenPgn("r3k2r/8/8/8/8/8/8/R3K2R w qK - 0 1", "")) == PgnLoadResult::Loaded &&
              BuildPGN().find(" w Kq - 0 1") != string::npos,
              "2B D2: castling permutation qK loads, exports canonical Kq");
        Check(ParsePGN(fenPgn("4k3/8/8/3p4/8/8/8/4K3 w - d6 0 1", "")) == PgnLoadResult::Loaded &&
              BuildPGN().find(" w - d6 0 1") != string::npos,
              "2B D2: ep square with no adjacent enemy pawn loads and is preserved");
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R w - - 37 4321", "")) == PgnLoadResult::Loaded &&
              BuildPGN().find(" w - - 37 4321") != string::npos,
              "2B D2: accepted counters re-export exactly (37/4321)");
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R w - - 137 4321", "")) == PgnLoadResult::Loaded &&
              gameOver && BuildPGN().find(" w - - 137 4321") != string::npos,
              "2B D2: halfmove 137 preserved, EvaluateEnd ends it");
        // invalid FEN battery: named refusal, live game kept
        Restart();
        Check(ParsePGN("1. e4 e5") == PgnLoadResult::Loaded, "2B: setup game for FEN refusal battery");
        {
            const char* badFen[] = {
                "4k3/8/8/8/8/8/4K3 w - - 0 1",          // 7 ranks
                "5k3/8/8/8/8/8/8/4K3 w - - 0 1",        // rank sums to 9
                "8/8/8/8/8/8/8/4K3 w - - 0 1",          // missing black king
                "4k3/8/8/8/8/8/8/3KK3 w - - 0 1",       // two white kings
                "P3k3/8/8/8/8/8/8/4K3 w - - 0 1",       // pawn on rank 8
                "8/8/8/8/8/8/4k3/4K3 w - - 0 1",        // adjacent kings
                "4k3/8/8/8/8/8/4R3/4K3 w - - 0 1",      // side not to move in check
                "4k3/8/8/8/8/8/8/4K3 w K - 0 1",        // castling right without rook
                "4k3/8/8/4P3/8/8/8/4K3 w - d6 0 1",     // ep square, no pawn behind
                "3pk3/3p4/8/3pP3/8/8/8/4K3 w - d6 0 1", // ep origin occupied
                "4k3/8/8/8/8/8/8/4K3 w - - x 1",        // halfmove non-numeric
                "4k3/8/8/8/8/8/8/4K3 w - - 0 0",        // fullmove 0
                "4k3/8/8/8/8/8/8/4K3 w - - 0 999999999",// fullmove overflow digits
                "4k3/8/8/8/8/8/8/4K3 w - - 1001 1",     // halfmove beyond limit
                "4k3/8/8/8/8/8/8/4K3 w - - 0 100001",   // fullmove beyond limit
                "r3k2r/8/8/8/8/8/8/R3K2R w KK - 0 1",    // duplicated castling letter
                "4k3/8/8/8/8/8/8/4K3 w - e6 0 1",       // ep square without pawn
                "4k3/8/8/8/8/8/8/4K3 x - - 0 1",        // bad side field
                "4k3/8/8/8/8/8/8/4K3 w - - 0",          // five fields
            };
            bool allRefused = true;
            for (size_t k = 0; k < sizeof(badFen) / sizeof(badFen[0]); k++)
                if (ParsePGN(fenPgn(badFen[k], "")) != PgnLoadResult::SetupInvalid) allRefused = false;
            Check(allRefused && moveLog.size() == 2 && state.b[SQ(4, 4)] == PAWN &&
                  gameStatus.code == GS_PGN_REFUSED &&
                  gameStatus.payload.pgnReason == PgnRefusalReason::SetupInvalid,
                  "2B D2: invalid FEN battery refused setup-invalid, live game kept");
        }
        Check(ParsePGN(fenPgn("r3k2r/8/8/8/8/8/8/R3K2R w HAha - 0 1", "")) == PgnLoadResult::Variant,
              "2B D2/D4: Chess960 castling letters refused as variant");
        Check(ParsePGN("[SetUp \"1\"]\n\n1. e4") == PgnLoadResult::SetupInvalid,
              "2B D2: SetUp without FEN refused");
        Check(ParsePGN("[FEN \"4k3/8/8/8/8/8/8/4K3 w - - 0 1\"]\n\n") == PgnLoadResult::SetupInvalid,
              "2B D2: FEN without SetUp refused");
        Check(ParsePGN("[SetUp \"0\"]\n[FEN \"4k3/8/8/8/8/8/8/4K3 w - - 0 1\"]\n\n") == PgnLoadResult::SetupInvalid,
              "2B D2: SetUp 0 with FEN refused");
        Check(ParsePGN("[SetUp \"1\"]\n[FEN \"4k3/8/8/8/8/8/8/4K2R w - - 0 1\"]\n"
                       "[FEN \"4k3/8/8/8/8/8/8/4K3 w - - 0 1\"]\n\n") == PgnLoadResult::SetupInvalid,
              "2B D2: conflicting duplicate FEN refused");
        Check(ParsePGN("[Result \"1-0\"]\n[Result \"1-0\"]\n\n1. e4 e5 1-0") == PgnLoadResult::Loaded,
              "2B D2: identical duplicate tags tolerated");
        Check(moveLog.size() == 2, "2B D2: refusals never replaced the kept game");
        // extra-queen / extra-rook tray capacity + flight slots (D1)
        {
            settings.anim = true;
            Check(ParsePGN(fenPgn("q2qk2q/8/8/8/8/8/8/R3K2R w - - 0 1", "")) == PgnLoadResult::Loaded,
                  "2B D1: three-black-queen FEN loads");
            int missW[7], missB[7], totW = 0, totB = 0;
            TrayMissingCounts(false, missW, missB, totW, totB);
            Check(missB[QUEEN] == 0 && totB == 0, "2B D1: no phantom tray capture at setup");
            {
                vector<Move> mv = LegalMoves(state, state.wt);
                bool done = false;
                for (size_t k = 0; k < mv.size(); k++)
                    if (mv[k].from == SQ(0, 1) && mv[k].to == SQ(0, 8)) { DoMove(mv[k], false); done = true; }
                Check(done, "2B D1: capture first extra queen (Rxa8)");
            }
            float tz1 = capFlight.tz;
            Check(capFlight.active && capFlight.code == -QUEEN, "2B D1: first extra queen flies");
            Check(PlaySq(SQ(4, 8), SQ(3, 7)), "2B D1: black king steps aside");
            // DoMove (non-instant) for the flight destination
            {
                vector<Move> mv = LegalMoves(state, state.wt);
                bool done = false;
                for (size_t k = 0; k < mv.size(); k++)
                    if (mv[k].from == SQ(7, 1) && mv[k].to == SQ(7, 8)) { DoMove(mv[k], false); done = true; }
                Check(done, "2B D1: capture second extra queen (Rxh8)");
            }
            TrayMissingCounts(false, missW, missB, totW, totB);
            Check(missB[QUEEN] == 2 && totB == 2 && capFlight.tz != tz1,
                  "2B D1: two captured extra queens, distinct tray slots, capacity uncapped");
            Check(ParsePGN(fenPgn("r2rk2r/8/8/8/8/8/8/R3K2R w - - 0 1", "1. Rxa8 Kd7 2. Rxh8")) == PgnLoadResult::Loaded,
                  "2B D1: extra-rook FEN game loads");
            TrayMissingCounts(false, missW, missB, totW, totB);
            Check(missB[ROOK] == 2 && totB == 2, "2B D1: two captured extra rooks held in tray");
            capFlight.active = false; anim.active = false;
        }
        // D3 result reconciliation
        Restart();
        Check(ParsePGN("[Result \"1-0\"]\n\n1. e4 e5") == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::ImportedResult &&
              gameEnd.imported == PgnLoadedEndingKind::WhiteWins,
              "2B D3: tag-only result ends the game ImportedResult");
        Check(ParsePGN("1. e4 e5 0-1") == PgnLoadResult::Loaded && gameOver &&
              gameEnd.imported == PgnLoadedEndingKind::BlackWins,
              "2B D3: token-only result ends the game");
        Check(ParsePGN("[Result \"1/2-1/2\"]\n\n1. e4 e5 1/2-1/2") == PgnLoadResult::Loaded && gameOver,
              "2B D3: tag and marker agreeing (draw) loads finished");
        Check(ParsePGN("[Result \"*\"]\n\n1. e4 e5 *") == PgnLoadResult::Loaded && !gameOver,
              "2B D3: both channels * loads playable");
        {
            const char* conflicts[] = {
                "[Result \"1-0\"]\n\n1. e4 e5 0-1",
                "[Result \"1-0\"]\n\n1. e4 e5 1/2-1/2",
                "[Result \"*\"]\n\n1. e4 e5 1-0",
                "[Result \"1-0\"]\n\n1. e4 e5 *",
                "[Result \"1-0\"]\n\n1. f3 e5 2. g4 Qh4#",        // tag vs mate
                "1. f3 e5 2. g4 Qh4# 1-0",                        // marker vs mate
                "[Result \"1/2-1/2\"]\n\n1. f3 e5 2. g4 Qh4# 1/2-1/2", // draw on mate board
            };
            bool allRefused = true;
            for (size_t k = 0; k < sizeof(conflicts) / sizeof(conflicts[0]); k++)
                if (ParsePGN(conflicts[k]) != PgnLoadResult::ConflictingResult) allRefused = false;
            Check(allRefused && !gameOver && moveLog.size() == 2,
                  "2B D3: every tag/marker/board conflict refuses, game kept");
        }
        Check(ParsePGN(string("[Result \"1-0\"]\n") +
                       fenPgn("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1", "1-0")) == PgnLoadResult::ConflictingResult,
              "2B D3: decisive result on stalemate board refuses");
        Check(ParsePGN("[Result \"0-1\"]\n\n1. f3 e5 2. g4 Qh4# 0-1") == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::Checkmate,
              "2B D3: result agreeing with mate loads with the board reason");
        Check(ParsePGN("[Result \"*\"]\n\n1. f3 e5 2. g4 Qh4#") == PgnLoadResult::Loaded &&
              gameOver && gameEnd.kind == GameEndKind::Checkmate,
              "2B D3: single-channel * tag never overrides a mate board");
        Check(ParsePGN("1. e4 e5 *") == PgnLoadResult::Loaded && !gameOver,
              "2B D3: single-channel * marker leaves unfinished board playable");
        Check(ParsePGN("1. f3 e5 2. g4 Qh4#") == PgnLoadResult::Loaded && gameOver,
              "2B D3: neither channel, board decides (mate)");
        Check(ParsePGN("1. e4 e5") == PgnLoadResult::Loaded && !gameOver,
              "2B D3: neither channel, board decides (unfinished)");
        Check(ParsePGN("[Result \"2-0\"]\n\n1. e4") == PgnLoadResult::Malformed &&
              ParsePGN("[Result \"\"]\n\n1. e4") == PgnLoadResult::Malformed,
              "2B D3: invalid Result values refused malformed");
        Check(ParsePGN("[Result \"1-0\"]\n\n") == PgnLoadResult::NoMoves &&
              ParsePGN("[Result \"*\"]\n\n") == PgnLoadResult::NoMoves,
              "2B D3: zero-move standard PGN refused even with decisive tag (A6)");
        // D4 structure / variant / escape
        Check(ParsePGN("1. e4 e5 1-0\n[Event \"Second\"]\n\n1. d4") == PgnLoadResult::MultipleGames,
              "2B D4: second game after marker refused");
        Check(ParsePGN("1. e4 e5\n[Event \"Second\"]\n\n1. d4") == PgnLoadResult::MultipleGames,
              "2B D4: tag section after movetext refused");
        Check(ParsePGN("1. e4 e5 1-0 {done} $1 ; tail\n") == PgnLoadResult::Loaded,
              "2B D4: trailing comments and NAGs tolerated");
        Check(ParsePGN("1. e4 e5 1-0 0-1") == PgnLoadResult::MultipleGames &&
              ParsePGN("1. e4 e5 1-0 Nf3") == PgnLoadResult::MultipleGames,
              "2B D4: second marker / move after termination refused");
        Check(ParsePGN("[Variant \"Chess960\"]\n\n1. e4") == PgnLoadResult::Variant &&
              ParsePGN("[Variant \"Atomic\"]\n\n1. e4") == PgnLoadResult::Variant &&
              ParsePGN("[Variant \"standard\"]\n\n1. e4") == PgnLoadResult::Loaded,
              "2B D4: variant refused by name, Standard (any case) loads");
        Check(ParsePGN("%escape line\n1. e4 e5") == PgnLoadResult::Loaded,
              "2B D4: % in first column is an escape line");
        Check(ParsePGN(" %escape\n1. e4") != PgnLoadResult::Loaded &&
              ParsePGN("1. e4 %x e5") == PgnLoadResult::FailedSan,
              "2B D4: indented/mid-line % is a failed token, never skipped");
        Check(ParsePGN("1. e4 {[%clk 0:09:59]} e5") == PgnLoadResult::Loaded,
              "2B D4: [%clk] comment command ignored");
        Check(ParsePGN("1. e4 (1. d4 d5) e5 ; sideline\n2. Nf3") == PgnLoadResult::Loaded && moveLog.size() == 3,
              "2B D4: variations/comments stripped, mainline imported");
        // D5 move numbers
        Check(ParsePGN("7. e4 e5") == PgnLoadResult::Malformed,
              "2B D5: wrong move number refused");
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R b - - 0 23", "23. Kd7")) == PgnLoadResult::Malformed,
              "2B D5: white dots for a black-first FEN refused");
        Check(ParsePGN(fenPgn("4k3/8/8/8/8/8/8/4K2R b - - 0 23", "23... Kd7 24... Rh7")) == PgnLoadResult::Malformed,
              "2B D5: black dots on the following white move refused");
        Check(ParsePGN("e4 e5 Nf3") == PgnLoadResult::Loaded,
              "2B D5: missing move numbers load");
        Check(ParsePGN("1 e4") == PgnLoadResult::Malformed &&
              ParsePGN("999999999999. e4") == PgnLoadResult::Malformed,
              "2B D5: bare number and overflow number refused");
        // D7 TimeControl
        {
            const char* supported[5] = {"600+0", "300+0", "180+2", "300+3", "900+10"};
            bool ok = true;
            for (int k = 0; k < 5; k++) {
                tcIndex = 2;
                string pgn = string("[TimeControl \"") + supported[k] + "\"]\n\n1. e4 e5";
                if (ParsePGN(pgn) != PgnLoadResult::Loaded || activeTc != k ||
                    tcIndex != 2 || !clocksOn) ok = false;
            }
            Check(ok, "2B D7: each supported TimeControl sets activeTc only, tcIndex untouched");
            const char* noClock[] = {"-", "?", "40/7200", "600", "10+0", "600+00", " 600+0", "*"};
            ok = true;
            for (size_t k = 0; k < sizeof(noClock) / sizeof(noClock[0]); k++) {
                tcIndex = 0;
                string pgn = string("[TimeControl \"") + noClock[k] + "\"]\n\n1. e4 e5";
                if (ParsePGN(pgn) != PgnLoadResult::Loaded || activeTc != 5 ||
                    clocksOn || tcIndex != 0) ok = false;
            }
            Check(ok, "2B D7: -/?/unsupported/display-form TimeControl loads no-clock");
            tcIndex = 0;
            Check(ParsePGN("1. e4 e5") == PgnLoadResult::Loaded && activeTc == 5 && !clocksOn && tcIndex == 0,
                  "2B D7: missing TimeControl loads no-clock, never the preset");
            Check(ParsePGN("[TimeControl \"600+0\"]\n\n1. e4 e5") == PgnLoadResult::Loaded &&
                  BuildPGN().find("[TimeControl \"600+0\"]") != string::npos,
                  "2B D7: export emits seconds-form TimeControl and round-trips");
            tcIndex = 0;
        }
        // D8 bounds (direct text)
        Check(ParsePGN(string(4u * 1024u * 1024u + 1, ' ')) == PgnLoadResult::TooLarge,
              "2B D8: text over 4 MiB refused too-large");
        {
            string many;
            for (int k = 0; k < 20001; k++) many += "e4 ";
            Check(ParsePGN(many) == PgnLoadResult::TooLarge,
                  "2B D8: ply cap refuses before replay");
        }
        {
            string numbers;
            for (int k = 0; k < 60001; k++) numbers += "1. ";
            Check(ParsePGN(numbers) == PgnLoadResult::TooLarge,
                  "2B fix: >60000 move-number tokens refuse TooLarge in pre-parse");
            string nags;
            for (int k = 0; k < 60001; k++) nags += "$1 ";
            Check(ParsePGN(nags) == PgnLoadResult::TooLarge,
                  "2B fix: >60000 NAG tokens refuse TooLarge in pre-parse");
        }
        Check(ParsePGN(string("1. e4 ") + string(65, 'x')) == PgnLoadResult::Malformed,
              "2B D8: single-token length cap refuses");
        {
            string nul = "1. e4";
            nul += '\0';
            nul += " e5";
            Check(ParsePGN(nul) == PgnLoadResult::Malformed, "2B D8: NUL byte refuses as binary");
        }
        Check(ParsePGN(string("\xEF\xBB\xBF") + "1. e4 e5\r\n2. Nf3\r\n") == PgnLoadResult::Loaded,
              "2B D8: BOM + CRLF loads");
        // D6 transient contract: hint / review / promo / animation / AI
        Restart(); aiEnabled = false;
        Check(ParsePGN("1. e4 e5") == PgnLoadResult::Loaded, "2B D6: setup game for transient contract");
        hintFrom = SQ(6, 1); hintTo = SQ(5, 3); hintSan = "Nf3"; hintUntilMs = 999999;
        Check(ParsePGN("1. d4 Blah") == PgnLoadResult::FailedSan &&
              hintFrom == SQ(6, 1) && hintTo == SQ(5, 3) && hintSan == "Nf3" && hintUntilMs == 999999,
              "2B L4: failed import restores hint arrow/SAN/deadline whole");
        Check(ParsePGN("[Variant \"Atomic\"]\n\n1. d4") == PgnLoadResult::Variant && hintUntilMs == 999999,
              "2B L4: pre-parse refusal leaves the hint untouched");
        EnterReview(); ReviewStep(-1); // review ply 0, the setup position
        {
            GameState backupBefore = liveBackup;
            Check(ParsePGN("1. d4 Blah") == PgnLoadResult::FailedSan &&
                  reviewing && reviewPly == 0 && boardEq(liveBackup, backupBefore),
                  "2B D6: failed import during review restores review exactly");
            Check(ParsePGN("1. d4 d5") == PgnLoadResult::Loaded && !reviewing && reviewPly == -1 &&
                  moveLog.size() == 2,
                  "2B D6: successful import during review replaces game, exits review");
        }
        promoPending = true; promoFrom = SQ(4, 7); promoTo = SQ(4, 8);
        Check(ParsePGN("1. c4 Blah") == PgnLoadResult::FailedSan &&
              promoPending && promoFrom == SQ(4, 7) && promoTo == SQ(4, 8),
              "2B D6: failed import restores pending promotion exactly");
        Check(ParsePGN("1. c4 c5") == PgnLoadResult::Loaded && !promoPending && promoFrom == -1,
              "2B D6: successful import clears pending promotion");
        anim.active = true; anim.t = 0.5f; anim.code = PAWN;
        capFlight.active = true; capFlight.code = -QUEEN; capFlight.tz = 0.26f;
        Check(ParsePGN("1. g3 Blah") == PgnLoadResult::FailedSan &&
              anim.active && anim.t == 0.5f && capFlight.active && capFlight.tz == 0.26f,
              "2B D6: failed import restores animation/flight exactly");
        Check(ParsePGN("1. g3 g6") == PgnLoadResult::Loaded && !anim.active && !capFlight.active,
              "2B D6: successful import clears transient animation state");
        aiEnabled = true; aiPlaysWhite = false; aiPending = true; aiWait = 0.3f;
        boardFromOnline = true;
        Check(ParsePGN("1. h3 Blah") == PgnLoadResult::FailedSan &&
              aiEnabled && aiPending && aiWait == 0.3f && boardFromOnline,
              "2B D6: failed import preserves AI flags and boardFromOnline");
        Check(ParsePGN("1. h3") == PgnLoadResult::Loaded &&
              aiEnabled && aiPending && !boardFromOnline,
              "2B D6: successful local import preserves AI, re-arms pending, clears boardFromOnline");
        aiEnabled = false; aiPending = false;
        // D8 file paths: bounded load + backup copy-and-publish
        {
            auto writeFile = [](const char* path, const string& bytes) {
                FILE* f = fopen(path, "wb");
                if (f) { fwrite(bytes.data(), 1, bytes.size(), f); fclose(f); }
            };
            auto readFile = [](const char* path) {
                FILE* f = fopen(path, "rb");
                if (!f) return string("\x01missing");
                string out; char b[4096]; size_t n;
                while ((n = fread(b, 1, sizeof(b), f)) > 0) out.append(b, n);
                fclose(f);
                return out;
            };
            remove("game.pgn"); remove("game.pgn.bak");
            Check(LoadPGN() == PgnLoadResult::NotFound &&
                  gameStatus.code == GS_PGN_NOT_FOUND,
                  "2B D8: absent game.pgn is NotFound");
            Restart();
            SavePGN();
            Check(gameStatus.code == GS_PGN_SAVED && readFile("game.pgn.bak") == "\x01missing" &&
                  gPgnSaveOrderForTest == "N",
                  "2B D8: first-ever save proceeds without backup");
            writeFile("game.pgn", "OLD-GAME-BYTES\n");
            SavePGN();
            Check(readFile("game.pgn.bak") == "OLD-GAME-BYTES\n" &&
                  readFile("game.pgn").find("[Event") != string::npos &&
                  gPgnSaveOrderForTest == "BN",
                  "2B D8: backup holds previous bytes, published before the new PGN");
            // abort stages leave the old file byte-identical
            bool* hooks[4] = {&gPgnTestFailExistingRead, &gPgnTestFailBackupTemp,
                              &gPgnTestFailBackupPublish, &gPgnTestFailNewTemp};
            bool abortsOk = true;
            for (int k = 0; k < 4; k++) {
                writeFile("game.pgn", "KEEP-ME\n");
                *hooks[k] = true;
                SavePGN();
                *hooks[k] = false;
                if (readFile("game.pgn") != "KEEP-ME\n" ||
                    gameStatus.code != GS_PGN_WRITE_FAILED) abortsOk = false;
            }
            Check(abortsOk, "2B D8: unreadable/temp/publish aborts leave old game.pgn untouched");
            writeFile("game.pgn", "KEEP-ME-2\n");
            gPgnTestFailNewPublish = true;
            SavePGN();
            gPgnTestFailNewPublish = false;
            Check(readFile("game.pgn") == "KEEP-ME-2\n" &&
                  readFile("game.pgn.bak") == "KEEP-ME-2\n",
                  "2B D8: failure after backup publish leaves old file, .bak holds its copy");
            gFileReplaceFailDirSyncForTest = true;
            SavePGN();
            gFileReplaceFailDirSyncForTest = false;
            Check(gameStatus.code == GS_PGN_SAVED,
                  "2B D8: dir-sync-unconfirmed publishes are saved, never an abort");
            // bounded load from disk
            writeFile("game.pgn", "1. e4 e5\n");
            gPgnTestLoadReadError = true;
            Check(LoadPGN() == PgnLoadResult::ReadError &&
                  gameStatus.payload.pgnReason == PgnRefusalReason::ReadFailed,
                  "2B D8: mid-read error reports read-failed, not malformed");
            gPgnTestLoadReadError = false;
            writeFile("game.pgn", string(4u * 1024u * 1024u + 1, ' '));
            Check(LoadPGN() == PgnLoadResult::TooLarge,
                  "2B D8: cap+1 file refuses too-large before replay");
            {
                string atCap = "1. e4 {";
                atCap += string(4u * 1024u * 1024u - atCap.size() - 1, ' ');
                atCap += "}";
                writeFile("game.pgn", atCap);
                Check(LoadPGN() == PgnLoadResult::Loaded && moveLog.size() == 1,
                      "2B D8: file exactly at the 4 MiB cap loads");
            }
            remove("game.pgn"); remove("game.pgn.bak");
            Restart(); aiEnabled = false; tcIndex = 0;
        }
    }
    printf("----\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures;
}
