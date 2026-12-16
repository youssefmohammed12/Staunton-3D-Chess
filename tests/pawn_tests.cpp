// Staunton - pawn_tests.cpp (Pawn the Guider, Phases 1-2)
// The Pawn's headless suite: consent lifecycle, onboarding flow
// and recovery, the toggle and reset (incl. both save-failure
// paths), duck envelope maths, blip synthesis, the line table,
// and the layout overlap validation against the real shell
// layout. Phase 2 adds the tour chapters: the defer flow and
// its crash-safety, the packed beat record, the beat sequence
// behind the note seam (incl. the AI/PGN exclusions), the music
// accident in both directions plus the device-refusal skip,
// the floating beats, wandering/resume, the strict in-game
// gate, and the completion transaction. It includes ui.cpp and
// pawn.cpp (the units under test, for their statics) and links
// the rest of the game with the game's own main renamed out of
// the way - the settings_tests / ui_tests shape. It is
// deliberately NOT a unit in Staunton.cbp.
//
//   Linux:  g++ -O2 -std=c++17 -Dmain=StauntonGameMain -c main.cpp -o st_main.o
//           g++ -O2 -std=c++17 -I. tests/pawn_tests.cpp ui_text.cpp engine.cpp audio.cpp
//               rich.cpp render.cpp scenes.cpp st_main.o -o pawn_tests
//               -lGL -lglut -lm && ./pawn_tests        (needs a display: Xvfb)
//   MinGW:  same shape, with -lfreeglut -lopengl32 -lglu32
//
// Exit code is the number of failed checks (0 = all pass).
#include "Staunton.h"
#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <filesystem>

#include "ui.cpp"   // the layout + settings-row unit (statics included)
#include "pawn.cpp" // the unit under test (statics included)

static int g_checks = 0, g_failures = 0;
static void Check(bool ok, const char* name) {
    g_checks++;
    if (!ok) { g_failures++; printf("FAIL: %s\n", name); }
}
static void CheckNear(float got, float want, float tol, const char* name) {
    g_checks++;
    if (fabsf(got - want) > tol) { g_failures++; printf("FAIL: %s (got %.3f, want %.3f)\n", name, got, want); }
}

namespace fs = std::filesystem;

static int g_ToggleCalls = 0; // the tour accident's toggle double counts its calls (defined with the doubles below)

// Full runtime + state reset between chapters (the file on disk
// is each chapter's own business).
static void ResetPawnWorld() {
    g_Pawn = PawnState();
    PawnRuntimeClear();
    PawnDialogueStop();
    g_DuckGain = 1.0f; g_DuckPushed = 1.0f; g_DuckPrevMs = -1; g_DeliveryEndMs = -1;
    g_DuckRetryMs = 0; g_BlipDuckStartMs = 0; g_BlipDuckUntilMs = -1;
    g_DuckApply = MusicApplyVolume; g_BlipSubmit = PlaySfxGenerated; // the seams back to the real submissions
    g_WasOnMain = false; g_Visit = 0; g_OffBackPending = false;
    g_ResetConfirmUntilMs = 0; g_BubShownValid = false; g_ChipCount = 0;
    g_LastLineEndMs = -100000; g_LastInputMs = 0; g_MainSinceMs = 0;
    // Phase 2 world state: no game running, music playing, the
    // accident's toggle seam back to the real MusicToggle
    gameOver = false; paused = false; reviewing = false;
    musicOn = true; g_TourToggleHook = nullptr; g_ToggleCalls = 0;
    g_StatusPostId = POST_NONE; g_StatusPayload = PawnPostPayload(); g_StatusPostMs = 0; // the §10 store's test-side reset (Step 2: the store carries an identity + payload, not a string)
    ui = UI_MENU; menuPage = MenuPage::Main;
    settings.uianim = true;
}

// A fresh PROCESS, for the two launch-lifetime latches
// (g_OffReactSeen / g_ResetReactSeen): a new launch's statics
// start zeroed, and NOTHING in-session clears them - a Guider
// Reset least of all (fix round 1, P1: PawnRuntimeClear used
// to clear them, which put them on the Reset path and re-armed
// them mid-launch). ResetPawnWorld therefore deliberately
// does NOT touch them; a chapter that means a relaunch zeroes
// them by hand here.
static void SimulateFreshLaunch() { g_OffReactSeen = false; g_ResetReactSeen = false; }

// A controllable double for the duck's live-volume application:
// counts its calls and accepts or refuses on the chapter's word.
static int g_ApplyCalls = 0;
static bool g_ApplyOk = true;
static bool TestDuckApply() { g_ApplyCalls++; return g_ApplyOk; }

// A counting blip submission: a re-delivered line would blip
// again, so the no-repeat chapter counts submissions.
static int g_BlipCount = 0;
static bool CountingBlipSubmit(const short*, unsigned long) { g_BlipCount++; return true; }

// The tour accident's toggle doubles, injected through pawn.cpp's
// g_TourToggleHook seam: a faithful one flips the music state
// exactly as MusicToggle does; a refusing one changes nothing,
// as a dead device leaves musicOn untouched.
static bool TestTourToggle() { g_ToggleCalls++; musicOn = !musicOn; return true; }
static bool RefusingTourToggle() { g_ToggleCalls++; return false; }

static void Tick(int nowMs) { PawnTick(nowMs); }
static void TickRange(int from, int to, int step) { for (int t = from; t <= to; t += step) PawnTick(t); }

// Clicks go through the real PawnClickAt, at the real drawn rects.
static void DrawOnce() { PawnDrawPass(); }
static bool ClickBubble() {
    DrawOnce();
    if (!g_BubShownValid) return false;
    // v1.97: the bubble is FITTED to its text (section 6.4), so its
    // centre can land on the chips row at the bottom - a centre
    // click would answer a chip instead of dismissing. Click the
    // top strip of the bubble, which is always text area.
    return PawnClickAt((g_BubShown[0] + g_BubShown[2]) / 2, g_BubShown[3] - 8.0f);
}
static bool ClickChip(int id) {
    DrawOnce();
    for (int i = 0; i < g_ChipCount; i++)
        if (g_Chips[i].id == id)
            return PawnClickAt((g_Chips[i].x0 + g_Chips[i].x1) / 2, (g_Chips[i].y0 + g_Chips[i].y1) / 2);
    return false;
}
static bool ClickPawn() {
    PawnLayout L = ComputePawnLayout(winW, winH);
    return PawnClickAt((L.cellX0 + L.cellX1) / 2, (L.cellY0 + L.cellY1) / 2);
}
static bool ClickPawnGame() {
    PawnLayout L = ComputePawnLayoutGame(winW, winH);
    return PawnClickAt((L.cellX0 + L.cellX1) / 2, (L.cellY0 + L.cellY1) / 2);
}
// A Phase 2 fixture: an accepted player who has answered the
// defer question, with the tour in progress at the given beat
// cursor (one-shot flags clear), persisted through the real save.
static void TourFixture(int cursor) {
    ResetPawnWorld();
    g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
    g_Pawn.tour = 1; g_Pawn.beat = cursor & PAWN_BEAT_CURSOR_MASK;
    SaveSettings();
}
// A Phase 3 guide fixture: an accepted player whose guide is
// In progress at the given chapter cursor (offer answered Now,
// joke flags clear), persisted through the real save.
static void GuideFixture(int cursor) {
    // v1.98.4: the fixture keeps the UNIFIED cursor vocabulary of
    // the chapters written against it, and translates: unified
    // 0-5 are the Settings guide's S0-S5, 6-10 the Graphics
    // guide's G0-G4, 11-13 the Settings guide's back stops in
    // their chapter order (11 Reset, 12 tour, 13 Guider), 14 the
    // Settings guide's language stop (Step 3B), 15 its past-end.
    // The expansion's Step 3 renumbered the back stops (Reset
    // S6->S8, tour S7->S9, Guider S8->S7, language S9->S6); the
    // unified vocabulary did NOT move, so the chapters keep
    // naming the same stops and only this translation changed.
    // The running guide is the one the cursor names; the other
    // guide stands Not started with the offer answered (the
    // record the fixture writes).
    static const int kBackStop[4] = { 8, 9, 7, 6 }; // unified 11..14 -> the local stop (Reset, tour, Guider, language)
    ResetPawnWorld();
    g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
    g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT);
    if (cursor >= 6 && cursor <= 10) PawnGuideGfxWrite(1, cursor - 6, true);
    else if (cursor >= 11 && cursor <= 14) PawnGuideWrite(1, kBackStop[cursor - 11], true);
    else if (cursor == 15) PawnGuideWrite(1, 10, true); // the past-end in either numbering
    else PawnGuideWrite(1, cursor, true);
    SaveSettings();
}

// The Graphics guide's own fixture (new chapters write against
// the separated vocabulary directly): the Graphics guide In
// progress at its local cursor, the Settings guide Not started
// with the offer answered.
static void GuideFixtureGfx(int cursor) {
    ResetPawnWorld();
    g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
    g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT);
    PawnGuideGfxWrite(1, cursor, true);
    SaveSettings();
}
// v1.98.5: the cut-off lock refuses the Settings row's Off
// flip while a guide explains, so the §8.5 capture chapters
// drive the silence the flip used to cause directly - enabled
// off, the flip's own payoff abandonment, the save, then
// PawnSilence at the last tick's clock: the flip's off-path
// minus the row. Their subject is the capture machinery, which
// the lock made unreachable from the row while a guide runs;
// the row's refusal itself is pinned by the LOCK chapters.
static void FlipOffDirect() {
    g_Pawn.enabled = 0;
    g_Pawn.beat &= ~(PAWN_BEAT_FLAG_PAYOFF | PAWN_BEAT_FLAG_PAYOFF_REMUTE | PAWN_BEAT_FLAG_PAYOFF_SEEN);
    SaveSettings();
    PawnSilence(g_LastTickMs);
}
// v1.98.5: the same for the guide rows' End, which the lock
// also removed while a run stands: the old transaction's
// effects (the Ended write, §7.1's Release for the guide's own
// owner, the presentation stop, the §8.5 clear, the
// owed-reaction exit) driven directly, for the chapters whose
// subject is what an ending DOES to the records around it.
// Endings that can still happen - natural completion - keep
// their own chapters; the rows' refusal is pinned by the LOCK
// chapters.
static void EndGuideDirectS() {
    PawnGuideWrite(3, PawnGuideCursor(), false);
    PawnGuideReleaseSuspension(PAWN_OWNER_SETTINGS);
    SaveSettings();
    PawnFamilyReactionStop();
    PawnGuideStopPresentationFor(kGuideS, g_GuideRtS);
    PawnGuideClearInterrupt(g_GuideRtS);
    g_GuideRtS.backOwed = false;
    g_GuideRtS.rowEndArmed = false;
}
static void EndGuideDirectG() {
    PawnGuideGfxWrite(3, PawnGuideGfxCursor(), false);
    PawnGuideReleaseSuspension(PAWN_OWNER_GRAPHICS);
    SaveSettings();
    PawnFamilyReactionStop();
    PawnGuideStopPresentationFor(kGuideG, g_GuideRtG);
    PawnGuideClearInterrupt(g_GuideRtG);
    g_GuideRtG.rowEndArmed = false;
}
// A status-view helper for the §10 chapters: the footer's text
// is derived now, never stored - assertions read the view.
static bool StatusIs(const char* t) { return strcmp(PawnStatusView(), t) == 0; }
// A Phase 3 Stage 3 fixture: an accepted, enabled player who
// has answered the defer question, with the guide's offer
// suppressed (answered, never to present) and the guide not
// started - the Stage 3 reactions' habitat is the guide's
// absence. The day-stamp override is cleared; chapters that
// test the stamp set it themselves.
static void Stage3Fixture() {
    ResetPawnWorld();
    g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
    g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT);
    g_PawnTodayOverride = 0;
    SaveSettings();
}
static const char* DlgId() { return g_Dlg.active && g_Dlg.line ? g_Dlg.line->id : ""; }
// two clicks: complete the line, then dismiss it
static void DismissViaClicks() { ClickBubble(); ClickBubble(); }
// dismiss the current flow line, then tick twice: the first tick
// processes the dismissal-advance, the second speaks the next
// step's line - the next step is left with its line up
static void DismissAndAdvance(int t) { DismissViaClicks(); Tick(t); Tick(t + 40); }
// A Step 4 fixture: an accepted, enabled player on the Main
// page (he is present there, the bubble draws and clicks land),
// the guide's offer suppressed and no guide or tour running -
// the language flip and its exit note alone are under test.
static void Step4Fixture(int lang) {
    ResetPawnWorld();
    g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = lang;
    g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT);
    winW = 700; winH = 700;
    ui = UI_MENU; menuPage = MenuPage::Main;
    SaveSettings();
}
// Step 3B: drive the language stop's beat from its ask (up, at
// S6 on the Settings page since the expansion's Step 3) to the
// return's dismissal - after which the stop stands completed
// and the walk carries on to S7. The dwell is
// honoured in simulated time: the sample is completed by click
// (the pause arms at the completion itself), and the clock runs
// past it before the dismissal.
static void DriveLanguageBeat(int t) {
    DismissAndAdvance(t); // the ask dismissed - the stop waits for its flip
    PawnSettingsRowAdjust(6, 1); // the flip: since the redesign it lands at the press and the sample is owed behind it
    // the sample presents a beat later; dismiss any unrelated
    // owed comment in some fixtures until the sample itself
    // stands (bounded, like the potato waits)
    for (int k = 0; k < 12 && strcmp(DlgId(), "walk_language_sample") != 0; k++) { if (g_Dlg.active) DismissViaClicks(); Tick(t += 200); }
    PawnCompleteLine(t); // complete the sample's typing, at the beat's own clock (the pause arms at the completion)
    Tick(t += 200); // a tick passes with the pause standing
    Tick(t += PAWN_LANG_DWELL_MS + 100); // the pause runs out: the beat carries on by itself (redesign D5) - he flips back and the return speaks
    for (int k = 0; k < 6 && strcmp(DlgId(), "walk_language_return") != 0 && g_GuideRtS.langStage == 2; k++) Tick(t += 200); // an owed return presents a beat later
    DismissAndAdvance(t += 200); // dismiss the return: the stop advances
}


static bool FileContains(const char* needle) {
    FILE* f = fopen("settings.txt", "r");
    if (!f) return false;
    char buf[8192];
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = 0;
    return strstr(buf, needle) != nullptr;
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    glutInit(&argc, argv);
    {
        std::error_code ec;
        fs::remove_all("pawn_test_scratch", ec);
        fs::create_directories("pawn_test_scratch/sounds");
        fs::create_directory_symlink("../fonts", "pawn_test_scratch/fonts", ec);
        if (ec) {
            // no symlink privilege (Windows): copy the two faces
            // instead - the suite must run under the game's real
            // text backend, not the GLUT fallback, or every
            // measured width in it is the wrong font's
            ec.clear();
            fs::create_directories("pawn_test_scratch/fonts");
            fs::copy_file("fonts/Manrope-Regular.ttf", "pawn_test_scratch/fonts/Manrope-Regular.ttf", ec);
            fs::copy_file("fonts/Manrope-SemiBold.ttf", "pawn_test_scratch/fonts/Manrope-SemiBold.ttf", ec);
        }
        fs::current_path("pawn_test_scratch");
    }
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB | GLUT_DEPTH);
    glutInitWindowSize(1280, 1024); // Wave 2 section W8: the framebuffer readback runs at this size
    glutCreateWindow("pawn_tests");
    winW = 700; winH = 700;
    gQuad = gluNewQuadric();
    UITextInit();
    ui = UI_MENU; menuPage = MenuPage::Main;

    // ---------- persistence: defaults, parse, round-trip ----------
    {
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        LoadSettings(); // no file at all: the pawn keys are absent
        Check(g_Pawn.consent == 0 && g_Pawn.enabled == 1 && g_Pawn.defer == 0 && g_Pawn.lang == -1
              && g_Pawn.tour == 0 && g_Pawn.beat == 0 && g_Pawn.resetArmed == 0,
              "persist: a missing file yields the brief's defaults (Unasked, lang unset)");
        // an old file with none of his keys: the loader starts
        // from the initial state (as at process start) and the
        // absent keys simply never overwrite it - the codebase's
        // rule for every setting
        FILE* f = fopen("settings.txt", "w");
        fputs("music=50\nsfx=30\n", f);
        fclose(f);
        g_Pawn = PawnState();
        LoadSettings();
        Check(settings.musicVol == 50 && g_Pawn.consent == 0 && g_Pawn.lang == -1,
              "persist: an old file without pawn keys loads Unasked defaults, other keys intact");
        // parse: recognition + clamps
        Check(PawnSettingsParse("pawnconsent=2") && g_Pawn.consent == 2, "parse: pawnconsent recognised");
        Check(PawnSettingsParse("pawnconsent=9") && g_Pawn.consent == 2, "parse: consent clamps to Declined");
        Check(PawnSettingsParse("pawnlang=7") && g_Pawn.lang == 1, "parse: lang clamps to the widened range (Step 3: {-1, 0, 1})");
        Check(PawnSettingsParse("pawnlang=1") && g_Pawn.lang == 1, "parse: lang 1 is Arabic");
        Check(PawnSettingsParse("pawnlang=-7") && g_Pawn.lang == -1, "parse: a below-range lang clamps to unset");
        Check(PawnSettingsParse("pawnlang=-1") && g_Pawn.lang == -1, "parse: lang -1 is representable (unset)");
        Check(!PawnSettingsParse("music=50"), "parse: a foreign key is not his");
        // round-trip through the real checked save
        g_Pawn = PawnState();
        g_Pawn.consent = 1; g_Pawn.enabled = 0; g_Pawn.lang = 0;
        Check(SaveSettings(), "persist: the checked save succeeds in the scratch dir");
        Check(FileContains("pawnconsent=1") && FileContains("pawnenabled=0") && FileContains("pawnlang=0")
              && FileContains("pawndefer=0") && FileContains("pawntour=0") && FileContains("pawnbeat=0")
              && FileContains("pawnreset=0") && FileContains("pawnguide=0") && FileContains("pawnstats=0"), "persist: all nine pawn keys are written");
        g_Pawn = PawnState();
        LoadSettings();
        Check(g_Pawn.consent == 1 && g_Pawn.enabled == 0 && g_Pawn.lang == 0, "persist: the round-trip restores the state");
    }

    // ---------- the line table ----------
    {
        bool allResolve = true, allAscii = true;
        for (int i = 0; i < PawnLineCount(); i++) {
            const char* t = PawnLineText(PawnLineIdAt(i));
            if (!t || !t[0]) allResolve = false;
            if (t) for (const unsigned char* p = (const unsigned char*)t; *p; p++) if (*p >= 128) allAscii = false;
        }
        Check(allResolve, "lines: every Phase 1 line ID resolves in the English table");
        Check(allAscii, "lines: every line is ASCII-safe");
        // Step 4: the Arabic table is complete - every line
        // carries a non-empty Arabic entry, so the English
        // fallback stays a safety net, never a shipped outcome
        bool allAr = true;
        for (int i = 0; i < PawnLineCount(); i++) {
            const char* a = PawnLineArAt(i);
            if (!a || !a[0]) allAr = false;
        }
        Check(allAr, "lines: every line carries an Arabic entry (Step 4 table complete)");
        Check(PawnLineText("no_such_line") == nullptr, "lines: a missing line resolves to nullptr, never a crash");
        ResetPawnWorld();
        Check(!PawnSpeak("no_such_line", PRIO_ONBOARD, 1000) && !g_Dlg.active, "lines: speaking a missing line is a no-op");
        // the bubble wrap fits every line, and the chip lines fit with their chips
        bool wrapOk = true, chipFit = true;
        for (int i = 0; i < PawnLineCount(); i++) {
            string out[4];
            int n = PawnWrapLine(PawnLineText(PawnLineIdAt(i)), 700, 700, out);
            if (n > 4) wrapOk = false;
            const char* id = PawnLineIdAt(i);
            if (strcmp(id, "greet_language") == 0 || strcmp(id, "optin_ask") == 0 || strcmp(id, "defer_ask") == 0) {
                // the draw's own invariant: however many lines the
                // active backend wraps to, the lowest text line
                // stays clear of the chip row inside the clamped
                // bubble (baselines at top-22s, pitch 16s, chips
                // occupying the bottom 32s)
                PawnLayout L = ComputePawnLayout(700, 700);
                float maxH = L.bubY1 - L.bubY0;
                float hgt = 10 + n * 16 + 32 + 8;
                if (hgt > maxH) hgt = maxH;
                if (n > 0 && hgt - 22 - (n - 1) * 16 - 3 < 32) chipFit = false;
            }
        }
        Check(wrapOk, "lines: every line wraps into the bubble's four lines at 700x700");
        // Batch 3A fix round (D6): EVERY line presents completely
        // in BOTH languages in Main AND both family layouts
        // (Settings kind 0, Graphics kind 1), at supported sizes
        // and narrow widths. Family eligibility is judged by the
        // REAL gate (PawnFamilyLineFitsAt): a line deferred at a
        // narrow width must become eligible at a supported size -
        // never defer-forever. Chip-bearing presentations included.
        {
            bool completeOk = true, familyOk = true, chipFamilyOk = true;
            int worstLines = 0; const char* worstId = ""; int worstLayout = -1, worstLang = 0;
            const int supSizes[4][2] = {{640,480},{700,700},{1280,720},{1536,864}}; // 3B-scale fix: declared floor included
            const int narrowSizes[2][2] = {{500,700},{400,700}};
            for (int layout = -1; layout <= 1; layout++)
            for (int si = 0; si < 4; si++) for (int lg = 0; lg < 2; lg++)
                for (int i = 0; i < PawnLineCount(); i++) {
                    const char* txt = lg == 1 ? PawnLineArAt(i) : PawnLineText(PawnLineIdAt(i));
                    int n = PawnWrapLineLang(txt, supSizes[si][0], supSizes[si][1], lg, layout);
                    if (n > worstLines) { worstLines = n; worstId = PawnLineIdAt(i); worstLayout = layout; worstLang = lg; }
                    float s = UiLayoutScaleFor(supSizes[si][0], supSizes[si][1]);
                    if (layout < 0) {
                        if (n < 1 || (18.0f + 16.0f * n) * s > supSizes[si][1] - 8) completeOk = false;
                    } else {
                        if (n < 1 || n > 4) familyOk = false;
                        int home = layout == 1 ? UI_GRAPHICS : UI_SETTINGS;
                        bool fitsHere = PawnFamilyLineFitsAt(PawnLineIdAt(i), home, 0, supSizes[si][0], supSizes[si][1], lg);
                        // at the 640x480 floor a deferral is allowed
                        // only if eligible at another supported size
                        if (!fitsHere && !PawnFamilyLineFitsAt(PawnLineIdAt(i), home, 0, 1280, 720, lg)) familyOk = false;
                        if (si > 0 && !fitsHere) familyOk = false;
                    }
                }
            // narrow widths: deferral is allowed, defer-forever is not
            for (int layout = 0; layout <= 1; layout++)
            for (int si = 0; si < 2; si++) for (int lg = 0; lg < 2; lg++)
                for (int i = 0; i < PawnLineCount(); i++) {
                    int home = layout == 1 ? UI_GRAPHICS : UI_SETTINGS;
                    bool narrowFits = PawnFamilyLineFitsAt(PawnLineIdAt(i), home, 0, narrowSizes[si][0], narrowSizes[si][1], lg);
                    bool supportedFits = PawnFamilyLineFitsAt(PawnLineIdAt(i), home, 0, 1280, 720, lg);
                    if (!supportedFits) familyOk = false; // eligible at supported size regardless of narrow outcome
                    (void)narrowFits;
                }
            // chip-bearing family presentations (offer + crossroads)
            // and Main chip lines, both languages, supported sizes
            const struct { const char* id; int home; int chips; } chipCases[] = {
                {"guide_offer", UI_SETTINGS, 5},       // PCHIPS_OFFER
                {"guide_offer", UI_GRAPHICS, 5},
                {"crossroads_tour", UI_SETTINGS, 4},   // PCHIPS_CROSSROADS
                {"crossroads_tour", UI_GRAPHICS, 4},
            };
            for (auto& cc : chipCases) for (int lg = 0; lg < 2; lg++) {
                // eligible at the wide supported sizes; a refusal at
                // 700x700 (Graphics EN offer/crossroads stack their
                // chips and defer there) must become eligible wider -
                // proof of no defer-forever for chip presentations.
                bool wide = PawnFamilyLineFitsAt(cc.id, cc.home, cc.chips, 1280, 720, lg)
                         && PawnFamilyLineFitsAt(cc.id, cc.home, cc.chips, 1536, 864, lg);
                bool square = PawnFamilyLineFitsAt(cc.id, cc.home, cc.chips, 700, 700, lg);
                if (!wide) { chipFamilyOk = false; printf("[batch3a] chip family unfit wide: %s home %d lang %d\n", cc.id, cc.home, lg); }
                if (!square && !wide) chipFamilyOk = false;
                if (!square) printf("[batch3a] chip family defers at 700x700, eligible wide: %s home %d lang %d\n", cc.id, cc.home, lg);
                bool floorFits = PawnFamilyLineFitsAt(cc.id, cc.home, cc.chips, 640, 480, lg);
                if (!floorFits && !wide) chipFamilyOk = false; // floor deferral must become eligible supported
                if (!floorFits) printf("[3b-scale] chip family defers at 640x480 floor, eligible wide: %s home %d lang %d\n", cc.id, cc.home, lg);
            }
            printf("[batch3a] worst pawn line wrap: %d lines (%s layout %d lang %d)\n", worstLines, worstId, worstLayout, worstLang);
            Check(completeOk, "3A: every pawn line presents completely Main both languages at supported sizes");
            Check(familyOk, "3A fix: every pawn line fits Settings+Graphics family gate both languages supported sizes, eligible after narrow deferral");
            Check(chipFamilyOk, "3A fix: chip-bearing family presentations eligible wide both pages/languages, no defer-forever");
        }
        Check(chipFit, "lines: the three chip lines fit the bubble WITH their chips at 700x700");
    }

    // ---------- Arabic chapter, Step 2: pipeline, fetch, snapshot, wrap ----------
    {
        // the shaping pipeline against the Step 0b trial's golden
        // cases (the same sentences the fallback was adopted on,
        // expected outputs fixed independently of this code)
        static const struct { const char* in; const char* out; } kGolden[] = {
            { "\xd8\xa3\xd9\x87\xd9\x84\xd8\xa7\xd9\x8b\x20\xd8\xa8\xd9\x83\x20\xd9\x81\xd9\x8a\x20\xd8\xb9\xd8\xa7\xd9\x84\xd9\x85\x20\xd8\xa7\xd9\x84\xd8\xb4\xd8\xb7\xd8\xb1\xd9\x86\xd8\xac", "\xef\xba\x9e\xef\xbb\xa7\xef\xba\xae\xef\xbb\x84\xef\xba\xb8\xef\xbb\x9f\xd8\xa7\x20\xef\xbb\xa2\xef\xbb\x9f\xef\xba\x8e\xef\xbb\x8b\x20\xef\xbb\xb2\xef\xbb\x93\x20\xef\xbb\x9a\xef\xba\x91\x20\xd9\x8b\xef\xbb\xbc\xef\xbb\xab\xd8\xa3" }, // pure Arabic
            { "\xd8\xa7\xd9\x86\xd9\x82\xd9\x84\x20\xd8\xa7\xd9\x84\xd8\xa8\xd9\x8a\xd8\xaf\xd9\x82\x20\xd8\xa5\xd9\x84\xd9\x89\x20\x65\x32", "\x65\x32\x20\xef\xbb\xb0\xef\xbb\x9f\xd8\xa5\x20\xd9\x82\xef\xba\xaa\xef\xbb\xb4\xef\xba\x92\xef\xbb\x9f\xd8\xa7\x20\xef\xbb\x9e\xef\xbb\x98\xef\xbb\xa7\xd8\xa7" }, // embedded coordinate lands at the visual left
            { "\xd9\x85\xd9\x84\xd8\xa2\xd9\x86", "\xd9\x86\xef\xbb\xb6\xef\xbb\xa3" }, // lam-alef madda composes to FEF6
            { "\xd8\xa7\xd9\x81\xd8\xaa\xd8\xad\x20\xd8\xa7\xd9\x84\xd9\x82\xd9\x88\xd8\xb3\x20\x28\xd8\xa7\xd9\x84\xd8\xa2\xd9\x86\x29\x20\xd9\x85\xd9\x86\x20\xd9\x81\xd8\xb6\xd9\x84\xd9\x83", "\xef\xbb\x9a\xef\xbb\xa0\xef\xbb\x80\xef\xbb\x93\x20\xef\xbb\xa6\xef\xbb\xa3\x20\x28\xd9\x86\xef\xbb\xb5\xd8\xa7\x29\x20\xd8\xb3\xef\xbb\xae\xef\xbb\x98\xef\xbb\x9f\xd8\xa7\x20\xef\xba\xa2\xef\xba\x98\xef\xbb\x93\xd8\xa7" }, // brackets mirror in the RTL run
            { "\xd8\xa7\xd9\x84\xd9\x86\xd8\xaa\xd9\x8a\xd8\xac\xd8\xa9\x20\x32\x2d\x31\x20\xd9\x84\xd8\xb5\xd8\xa7\xd9\x84\xd8\xad\xd9\x83", "\xef\xbb\x9a\xef\xba\xa4\xef\xbb\x9f\xef\xba\x8e\xef\xba\xbc\xef\xbb\x9f\x20\x31\x2d\x32\x20\xef\xba\x94\xef\xba\xa0\xef\xbb\xb4\xef\xba\x98\xef\xbb\xa8\xef\xbb\x9f\xd8\xa7" }, // digits keep their order inside the RTL line
            { "\xd8\xa3\xd9\x8e\xd9\x87\xd9\x92\xd9\x84\xd9\x8b\xd8\xa7\x20\xd8\xa8\xd9\x90\xd9\x83\xd9\x8e", "\xd9\x8e\xef\xbb\x9a\xd9\x90\xef\xba\x91\x20\xd9\x8b\xef\xbb\xbc\xd9\x92\xef\xbb\xab\xd9\x8e\xd8\xa3" }, // harakat ride their letters
        };
        bool golden = true;
        for (auto& g : kGolden) if (PawnShapeVisual(g.in) != string(g.out)) golden = false;
        Check(golden, "arabic: the shaping pipeline reproduces the Step 0b goldens (joining, bidi, mirroring, ligatures, digits, harakat)");
        Check(PawnShapeVisual("Hello there.") == "Hello there.", "arabic: a pure-LTR line is its own visual order");

        // the fetch: translated lines resolve to Arabic; a line
        // with no Arabic entry falls back to English - never
        // blank. Step 4 filled the whole table, so the fallback
        // is exercised on a synthetic entry, not a shipped line.
        const PawnLineDef* gf = PawnFindLine("greet_first");
        const PawnLineDef* oa = PawnFindLine("optin_ask");
        Check(gf && gf->ar && PawnLineTextFor(gf, 1) == gf->ar, "arabic: a translated line fetches its Arabic text at lang 1");
        Check(oa && oa->ar && PawnLineTextFor(oa, 1) == oa->ar, "arabic: Step 4 - a formerly untranslated line now fetches its Arabic at lang 1");
        static const PawnLineDef kNoAr = { "probe_no_ar", 0, "English probe.", nullptr };
        Check(PawnLineTextFor(&kNoAr, 1) == kNoAr.text, "arabic: a line with no Arabic entry falls back to English at lang 1, never blank");
        Check(PawnLineTextFor(gf, 0) == gf->text, "arabic: lang 0 always fetches English");

        // §6A: the active line keeps the language it STARTED in
        ResetPawnWorld();
        int savedLang = g_Pawn.lang;
        g_Pawn.lang = 1;
        Check(PawnSpeak("greet_first", PRIO_ONBOARD, 5000) && g_Dlg.lang == 1 && g_Dlg.text == gf->ar
              && g_Dlg.totalChars == PawnCountChars(gf->ar), "arabic: speaking at lang 1 snapshots the Arabic text and its char count");
        g_Pawn.lang = 0; // a mid-line switch (Step 3's selector) must not re-voice the active line
        Check(g_Dlg.text == gf->ar && g_Dlg.lang == 1, "arabic: the active line keeps its starting language to its end (§6A)");
        g_Pawn.lang = savedLang;
        ResetPawnWorld();

        // the Arabic wrap: lines stay logical, no word is lost or
        // split, and every line's SHAPED width fits the bubble
        {
            PawnLayout L = ComputePawnLayout(1280, 720);
            string out[4];
            int n = PawnWrapTextLang(gf->ar, L.bubTextW, 1280, 720, out, true);
            bool fits = n >= 1 && n <= 4, intact = true; // Batch 3A: Cairo in test run dir - may fit one line
            string joined;
            for (int i = 0; i < n && i < 4; i++) {
                if (UITextWidthAtSize(PawnShapeVisual(out[i]).c_str(), 14, 0, 1280, 720) > L.bubTextW + 0.01f) fits = false;
                joined += (i ? " " : "") + out[i];
            }
            if (joined != string(gf->ar)) intact = false;
            Check(fits, "arabic: greet_first's Arabic wraps into the bubble at 1280x720 with every shaped line inside the text width");
            Check(intact, "arabic: the wrap loses and splits nothing - the lines rejoin to the logical line exactly");
        }
    }

    // ---------- Arabic chapter, Step 3: the selector live ----------
    {
        // §6D: Arabic persists across a restart; the row reports it
        ResetPawnWorld();
        g_Pawn.lang = 1;
        SaveSettings();
        g_Pawn = PawnState();
        LoadSettings();
        Check(g_Pawn.lang == 1, "step3 §6D: pawnlang=1 survives a restart (Arabic resumes)");
        Check(PawnSettingsRowLabel(6) == "اللغة: العربية", "step3: the language row reads Arabic at lang 1 (full-game Step 1: the row composes in the committed language, census LANG-02)");
        // the English pick, end to end (the flow block now picks Arabic)
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        Tick(1000);
        DismissAndAdvance(1100);
        Check(PawnFlowStep() == FLOW_LANGUAGE && PawnChipsVisible(), "step3: at the language step, chips up");
        Check(ClickChip(0), "step3: the English chip is clickable");
        Check(g_Pawn.lang == 0 && PawnFlowStep() == FLOW_AFTER_PICK && FileContains("pawnlang=0"),
              "step3: English stores lang 0, advances, and persists");
        // a failed Arabic save rolls back exactly like the English one
        ResetPawnWorld();
        fs::remove("settings.txt", ec);
        Tick(1000);
        DismissAndAdvance(1100);
        fs::create_directory(SettingsTmpPath(), ec);
        Check(ClickChip(1), "step3: the Arabic chip takes its click even when the save will fail");
        Check(g_Pawn.lang == -1 && PawnFlowStep() == FLOW_LANGUAGE && PawnChipsVisible(),
              "step3: a failed Arabic save records nothing and does not advance");
        fs::remove_all(SettingsTmpPath(), ec);
        Check(ClickChip(1) && g_Pawn.lang == 1 && PawnFlowStep() == FLOW_AFTER_PICK,
              "step3: once saves work again, the Arabic chip answers normally");
        ResetPawnWorld();
    }
    {
        // the settings row: the switch, its persistence, and no
        // collateral - changing language resets no guide, tour,
        // mood or setting (§6D). Redesign (8 Dec): the row flips
        // the language ITSELF, at the press - the checked write
        // lands in the same instant and nothing pends on a line.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.tour = 1; g_Pawn.beat = 5;
        int guideRec = g_Pawn.guide, gfxRec = g_Pawn.guidegfx, coveredRec = g_Pawn.covered;
        ui = UI_SETTINGS;
        Check(PawnSettingsRowLabel(6) == "Language: English", "step3: the row reads English at lang 0");
        Check(PawnSettingsRowAdjustable(6), "step3: the language row is adjustable");
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 1 && FileContains("pawnlang=1"), "redesign: the press flips at once - the value and the file land together, no line involved");
        Check(!g_Dlg.active, "redesign: no announcement speaks on the Settings page - the note waits for the exit");
        Check(PawnSettingsRowAdjustable(6), "redesign: the row is never locked - a second press is as free as the first");
        Check(g_Pawn.tour == 1 && g_Pawn.beat == 5 && g_Pawn.guide == guideRec && g_Pawn.guidegfx == gfxRec && g_Pawn.covered == coveredRec
              && g_Pawn.consent == 1 && g_Pawn.enabled == 1 && g_Pawn.defer == 1,
              "step3 §6D: the language change touches nothing else - tour, beat, guides, consent, toggle all stand");
        PawnSettingsRowAdjust(6, -1);
        Check(g_Pawn.lang == 0 && PawnSettingsRowLabel(6) == "Language: English", "redesign: the row toggles back to English at the press");
        g_Pawn.lang = -1;
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 0, "redesign: from unset, the row's first press lands on English at once");
        ResetPawnWorld();
    }
    {
        // §6B, the Settings guide: switch mid-guide - the flip
        // lands at the press, the active line keeps its captured
        // language, the next line takes the new one, and the
        // guide (and its lock) is undisturbed
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // jokes pre-spent: the stop itself is under test
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && g_Dlg.lang == 0, "step3 §6B: the Settings guide's first stop speaks English");
        const char* activeText = g_Dlg.text;
        int coveredBefore = g_Pawn.covered;
        PawnSettingsRowAdjust(6, 1); // the switch, mid-line
        Check(g_Pawn.lang == 1 && g_Dlg.lang == 0 && g_Dlg.text == activeText,
              "redesign §6B: mid-guide, the flip lands at the press and the active line keeps its captured language (§6A)");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 0 && g_Pawn.covered == coveredBefore,
              "step3 §6B: the guide's state, cursor and coverage are untouched by the switch");
        settingsSel = 0; SettingsAdjust(1); TickRange(1200, 8000, 200); // the try completes stop 0; the walk carries on under the new language
        Check(PawnGuideCursor() == 1 && strcmp(DlgId(), "walk_effects") == 0 && g_Dlg.lang == 1,
              "step3 §6B: the next guide line speaks under the new language's snapshot");
        PawnSettingsRowAdjust(7, 1); // the cut-off lock still binds after a language switch
        Check(g_Pawn.enabled == 1, "step3 §6B: the guide-lock still refuses the off-switch after the language change");
        ResetPawnWorld();
    }
    {
        // §6B, the Graphics guide: the same contract on its own page
        GuideFixture(6); // the Graphics guide standing at G0
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0 && g_Dlg.lang == 0, "step3 §6B: the Graphics guide's first stop speaks English");
        const char* activeText = g_Dlg.text;
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 1 && g_Dlg.lang == 0 && g_Dlg.text == activeText,
              "redesign §6B: in the Graphics guide too, the flip lands at the press and the active line keeps its language");
        Check(PawnGuideGfxState() == 1 && PawnGuideGfxCursor() == 0, "step3 §6B: the Graphics guide's state and cursor are untouched");
        graphicsSel = 0; GraphicsAdjust(1); TickRange(1200, 10000, 200); // the try completes G0; the walk carries on
        Check(PawnGuideGfxCursor() == 1 && strcmp(DlgId(), "guide_quality") == 0 && g_Dlg.lang == 1, "step3 §6B: the Graphics guide's next line speaks under the new language");
        ResetPawnWorld();
    }

    // ---------- Step 3B: the language stop's beat ----------
    {
        // The full beat, in order: the ask (the variant naming
        // Arabic, the standing language English), the flip -
        // which lands AT the press (redesign, 8 Dec) - the
        // sample IN the new language behind its reading pause,
        // his own flip back, the return in the restored
        // language, and the stop's completion advancing the walk
        // (the closing mark rides the LAST stop since the
        // expansion's Step 3 - it no longer lands here).
        GuideFixture(14); // the language stop pending (S6)
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_ask_ar") == 0 && g_Dlg.lang == 0, "step3B beat: at English the ask names Arabic and speaks English");
        DismissAndAdvance(1200); // the ask dismissed - the stop waits
        Check(!g_Dlg.active && PawnGuideCursor() == 6 && g_GuideRtS.langStage == 0, "step3B beat: the ask's dismissal completes nothing - the stop waits for its flip");
        PawnSettingsRowAdjust(6, 1); // the flip - it lands NOW
        Check(g_Pawn.lang == 1 && g_GuideRtS.langFlipBanked && g_GuideRtS.langStage == 1, "redesign beat: the press flips at once - the beat banks it in the same instant, no announcement in between");
        Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && g_Dlg.lang == 1, "step3B beat: the flip earns the sample, spoken IN the new language (Arabic snapshot)");
        PawnCompleteLine(1600); // the completing click, at the guide's clock (the harness's GLUT clock is real time, so the click's timestamp is driven directly; the handler path itself is covered by the rapid-click tests below)
        Check(g_GuideRtS.langDwellUntilMs == 1600 + PAWN_LANG_DWELL_MS, "step3B beat: the reading pause arms at the sample's completion - five seconds, from the completing click, no tick needed");
        Tick(1800); // a tick observes the armed pause; it does not re-arm
        DismissViaClicks(); Tick(2000); // a dismissal attempt INSIDE the pause
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "step3B beat: the pause is click-proof - the sample stands undismissed while it runs");
        Tick(1800 + PAWN_LANG_DWELL_MS + 100); // the pause runs out
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_return") == 0 && g_Dlg.lang == 0 && g_Pawn.lang == 0, "step3B beat: when the pause ends the beat carries on by itself (redesign D5) - he flipped himself back (a checked write) and the return speaks the restored language; a click would have run the same dismissal sooner");
        DismissAndAdvance(1800 + PAWN_LANG_DWELL_MS + 300);
        Check(PawnGuideCursor() == 7 && (g_Pawn.covered & (1 << 6)) && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "step3B beat: the return's dismissal completes the stop - bit 6 covered, cursor 7, and NO closing mark (the mark rides the last stop since the expansion's Step 3)");
        Tick(1800 + PAWN_LANG_DWELL_MS + 500);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "step3B beat: the walk carries on - the Guider stop's line follows the completed language stop");
        PawnDialogueStop();
    }
    {
        // The beat with NO clicks after the flip (redesign D5):
        // the sample retires by itself when its reading dwell
        // ends, the flip-back and the return follow on their
        // own, and the return retires the same way - the stop
        // completes with the language standing home.
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissAndAdvance(1200); // the ask dismissed - from here, no clicks at all
        PawnSettingsRowAdjust(6, 1); // the flip lands at the press
        Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && !g_Dlg.complete, "redesign carry: setup - the sample is up and typing");
        TickRange(1800, 30000, 400); // time alone: the typing finishes, the dwell runs out, the carry retires the sample, the return presents and itself retires
        Check(PawnGuideCursor() == 7 && (g_Pawn.covered & (1 << 6)) && g_Pawn.lang == 0,
              "redesign carry: with no click after the flip, the stop still completes - the sample carried, he flipped himself back, the return carried, bit 6 covered");
        PawnDialogueStop();
    }
    {
        // The carry across an interruption (review recommendation):
        // the completed sample is captured by a switch-off BEFORE
        // its carry deadline and restored on his return - the
        // restored show must run a FRESH full span from its own
        // observation, not inherit the stamp of its first life,
        // and the return that follows it starts at zero too.
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissAndAdvance(1200); // the ask dismissed - from here, no clicks at all
        PawnSettingsRowAdjust(6, 1); // the flip lands at the press
        Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && !g_Dlg.complete, "redesign carry reshow: setup - the sample is up and typing");
        PawnCompleteLine(1700); // the completing click: the reading pause arms (to 6700)
        Tick(1800); // the first tick to observe it complete: the carry stamp is set (1800)
        Check(g_GuideRtS.langCarryStampMs == 1800, "redesign carry reshow: setup - the first life is stamped at its observation");
        FlipOffDirect(); // off - the capture takes the completed show before its deadline
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.delivery == GINT_DELIVERY_COMPLETED && g_GuideRtS.langCarryStampMs == 0,
              "redesign carry reshow: the capture banks the completed sample and takes the carry clock with the show - no stamp survives");
        PawnSettingsRowAdjust(7, 1); // back on
        Tick(2000); // the show restores, as a finished bubble
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && g_Dlg.complete, "redesign carry reshow: the sample returns finished, in place");
        Tick(2200); // the restored line's first observation: a FRESH stamp
        Check(g_GuideRtS.langCarryStampMs == 2200, "redesign carry reshow: the restored show is stamped at its own observation, not its first life's");
        Tick(6800); // the FIRST life's deadline (stamp 1800 + the dwell): long past
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "redesign carry reshow: the old deadline does not fire - the restored sample stands inside its fresh span");
        Tick(7300); // the fresh span runs out (2200 + 5000, past the dwell): the carry fires
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_return") == 0 && g_Pawn.lang == 0, "redesign carry reshow: the restored sample carries at its own deadline - flip-back landed, the return speaks");
        Check(g_GuideRtS.langCarryStampMs == 0, "redesign carry reshow: the return starts unstamped - it inherits nothing from the sample");
        TickRange(7500, 30000, 400); // the return types, completes, is observed and carries on its own span
        Check(PawnGuideCursor() == 7 && (g_Pawn.covered & (1 << 6)) && g_Pawn.lang == 0,
              "redesign carry reshow: the stop completes through the interruption - the return carried on its own fresh span, bit 6 covered");
        PawnDialogueStop();
    }
    {
        // Final-review precision: the deadline is anchored at
        // the COMPLETION timestamp, not the previous tick's.
        // The last tick is 1400; the completing click lands at
        // 1415 - the pause must run a full five seconds from
        // the click (to 6415), and the immediate second click
        // is refused. (The harness's GLUT clock is real time,
        // so the completing click is driven at its timestamp
        // directly; the second click goes through the real
        // handler.)
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissAndAdvance(1200); // the ask dismissed - the stop waits
        PawnSettingsRowAdjust(6, 1); // the flip lands at the press
        Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && !g_Dlg.complete, "step3B precision: setup - the sample is up and still typing");
        PawnCompleteLine(1415); // the completing click, 15 ms after the last tick
        Check(g_GuideRtS.langDwellUntilMs == 1415 + PAWN_LANG_DWELL_MS, "step3B precision: the deadline is the completion time plus five seconds - 6415, not the last tick's 6400");
        ClickBubble(); // the immediate second click, no tick in between
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "step3B precision: the second click is refused - the sample stands inside its pause");
        PawnDialogueStop();
    }
    {
        // The same rapid pair through the real click handler
        // end to end: the first click completes the typing and
        // arms the pause in the same instant (at the click's
        // own GLUT timestamp, whatever it is), the second
        // finds it standing, and a later tick does not move it.
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissAndAdvance(1200); // the ask dismissed - the stop waits
        PawnSettingsRowAdjust(6, 1); // the flip lands at the press
        Tick(1400);
        ClickBubble(); // completes the sample's typing, by click
        int armed = g_GuideRtS.langDwellUntilMs;
        Check(g_Dlg.complete && armed != 0, "step3B rapid click: the completing click armed the pause in the same instant - no tick observed it first");
        ClickBubble(); // the rapid second click, still no tick
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "step3B rapid click: the sample stands - the second click found the pause already armed");
        Tick(1600);
        Check(g_GuideRtS.langDwellUntilMs == armed && g_Dlg.active, "step3B rapid click: a later tick leaves the armed deadline untouched");
        PawnDialogueStop();
    }
    {
        // The mirror: at Arabic the ask names English, and the
        // sample and the return swap languages with it.
        GuideFixture(14);
        g_Pawn.lang = 1; SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_ask_en") == 0 && g_Dlg.lang == 1, "step3B mirror: at Arabic the ask names English and speaks Arabic");
        DismissAndAdvance(1200);
        PawnSettingsRowAdjust(6, 1); // Arabic -> English, at the press
        Check(g_Pawn.lang == 0, "redesign mirror: the flip lands at the press - English stands committed in the same instant");
        Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && g_Dlg.lang == 0, "step3B mirror: the sample speaks English, the flipped-to language");
        PawnCompleteLine(1600); Tick(1800);
        Tick(1800 + PAWN_LANG_DWELL_MS + 100); // the pause runs out: the carry runs the flip-back on its own
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_return") == 0 && g_Dlg.lang == 1 && g_Pawn.lang == 1, "step3B mirror: the return restores Arabic and speaks it");
        PawnDialogueStop();
    }
    {
        // Out of order, both shapes (the owner's fixture rule):
        // the flip lands while the ask is still up, and the flip
        // lands before the ask has ever presented. Under the
        // redesign both flips land AT the press and bank at
        // once; the ask still presents and is dismissed in its
        // own time, and only then does the sample play.
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_ask_ar") == 0, "step3B early flip: setup - the ask is up");
        PawnSettingsRowAdjust(6, 1); // the flip, ask still standing
        Check(g_Pawn.lang == 1 && g_GuideRtS.langFlipBanked && strcmp(DlgId(), "walk_language_ask_ar") == 0, "redesign early flip: the flip lands and banks at the press - the ask is not cut off, it finishes its own moment");
        DismissAndAdvance(1200);
        Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && g_Dlg.lang == 1, "step3B early flip: the ask's dismissal releases the banked flip's sample");
        PawnDialogueStop();
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnSettingsRowAdjust(6, 1); // the flip before ANY tick presented the ask
        Check(g_Pawn.lang == 1 && g_GuideRtS.langFlipBanked && g_GuideRtS.langOrig == 0 && !g_Dlg.active, "redesign pre-presentation flip: the flip lands and banks at once, the original captured from the flip's own starting value");
        Tick(1000);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_ask_ar") == 0, "step3B pre-presentation flip: the ask still presents first - the explanation is not skipped");
        DismissAndAdvance(1200);
        Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "step3B pre-presentation flip: the sample follows the ask's dismissal");
        PawnDialogueStop();
    }
    {
        // The player flips back themselves during the sample:
        // the return needs no write of its own, and still speaks.
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissAndAdvance(1200); // the ask dismissed
        PawnSettingsRowAdjust(6, 1); // to Arabic, at the press
        Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "step3B self-return: setup - the sample stands");
        PawnSettingsRowAdjust(6, 1); // back to English, themselves - at the press
        Check(g_Pawn.lang == 0 && g_GuideRtS.langHome && strcmp(DlgId(), "walk_language_sample") == 0, "redesign self-return: the player's own flip back lands at once - the language stands home, the sample undisturbed");
        PawnCompleteLine(1600); Tick(1800);
        Tick(1800 + PAWN_LANG_DWELL_MS + 100); // the pause runs out: the carry runs the (writeless) return on its own
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_return") == 0 && g_Dlg.lang == 0, "step3B self-return: the return speaks in the language already standing - no write of its own was needed");
        PawnDialogueStop();
    }
    {
        // Unset language: the stop treats it as English, and the
        // return writes the explicit English it started under.
        GuideFixture(14);
        g_Pawn.lang = -1; SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_ask_ar") == 0 && g_Dlg.lang == 0, "step3B unset: an unchosen language asks as English does - for Arabic");
        DismissAndAdvance(1200);
        PawnSettingsRowAdjust(6, 1); // the row's own rule: the first press from unset targets English - the language already effectively standing, so the beat is not yet answered
        Check(g_Pawn.lang == 0 && g_GuideRtS.langStage == 0 && !g_Dlg.active, "redesign unset: the first press only makes the implicit English explicit, at once - no sample, the stop still waits");
        PawnSettingsRowAdjust(6, 1); // the second press actually leaves English
        Tick(2000);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0 && g_Pawn.lang == 1, "step3B unset: the flip landed on Arabic and the sample plays");
        PawnCompleteLine(2000); Tick(2200);
        Tick(2200 + PAWN_LANG_DWELL_MS + 100); // the pause runs out: the carry runs the flip-back on its own
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_return") == 0 && g_Pawn.lang == 0, "step3B unset: the return writes the explicit English the beat started under");
        PawnDialogueStop();
    }
    {
        // The idle nudge: the ask dismissed, no flip, twenty
        // seconds - he speaks once; its dismissal is inert; the
        // flip still earns the sample afterwards.
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissAndAdvance(1200); // dismissed at ~1240
        Tick(1200 + PAWN_LANG_NUDGE_MS + 100);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_nudge_ar") == 0, "step3B nudge: twenty idle seconds earn the one nudge, naming Arabic");
        DismissAndAdvance(1200 + PAWN_LANG_NUDGE_MS + 300);
        Check(!g_Dlg.active && PawnGuideCursor() == 6 && g_GuideRtS.langStage == 0, "step3B nudge: its dismissal is inert - the stop still waits for its flip");
        PawnSettingsRowAdjust(6, 1);
        Tick(1200 + PAWN_LANG_NUDGE_MS + 500);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "step3B nudge: the flip after the nudge earns the sample directly - no announcement in between");
        PawnDialogueStop();
    }
    {
        // The return's flip-back behind a failed save: the sample
        // restores finished, the language stands flipped, and the
        // next dismissal retries the return whole. (The failure
        // is armed before the tick that crosses the dwell, so the
        // auto-carry and a click meet the same broken save.)
        GuideFixture(14);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissAndAdvance(1200);
        PawnSettingsRowAdjust(6, 1); // the flip lands at the press
        Tick(1600); // the sample presents behind the banked flip
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_sample") == 0, "step3B return savefail: setup - the sample stands");
        PawnCompleteLine(1600); Tick(1800);
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        Tick(1800 + PAWN_LANG_DWELL_MS + 100);
        DismissAndAdvance(1800 + PAWN_LANG_DWELL_MS + 300);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_language_sample") == 0 && g_Pawn.lang == 1, "step3B return savefail: a failed flip-back restores the sample finished - nothing advances on an unsaved language");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        DismissAndAdvance(1800 + PAWN_LANG_DWELL_MS + 500);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_language_return") == 0 && g_Pawn.lang == 0, "step3B return savefail: the retry flips back and the return speaks");
        PawnDialogueStop();
    }

    // ---------- the language flip redesign (8 Dec) ----------
    {
        // The owner's redesign, as suite checks: the flip lands
        // at the press in every stage state; the Pawn's note
        // plays when the player leaves Settings; a failed flip
        // explains at the same slot. The invariant throughout:
        // nothing pends - the only owed things are notes, and a
        // note never gates a setting.
        std::error_code ec;

        // the exit note, basic: flip on Settings, leave, and the
        // announcement speaks on Main in the NEW language
        Step4Fixture(0);
        ui = UI_SETTINGS; Tick(1000); // the visit opens (English)
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 1 && !g_Dlg.active, "redesign note: the flip lands on Settings and says nothing there");
        ui = UI_MENU; Tick(1400); // he leaves - the note is owed and the stage is free
        Check(g_Dlg.active && strcmp(DlgId(), "lang_switch") == 0 && g_Dlg.lang == 1, "redesign note: on leaving Settings the announcement speaks, in the language the visit ended in");
        DismissViaClicks(); Tick(1800);
        Check(!g_LangNote.noteOwed && !g_Dlg.active, "redesign note: spoken once, nothing remains owed");

        // a round trip inside one visit owes nothing
        Step4Fixture(0);
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1); PawnSettingsRowAdjust(6, 1); // to Arabic and back
        ui = UI_MENU; Tick(1400);
        Check(!g_LangNote.noteOwed && !g_Dlg.active, "redesign note: flip away and back inside one visit - the net change is nothing, and no note plays");

        // flips netting a change collapse to the one note
        Step4Fixture(0);
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1); PawnSettingsRowAdjust(6, 1); PawnSettingsRowAdjust(6, 1); // EN -> AR -> EN -> AR
        ui = UI_MENU; Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "lang_switch") == 0 && g_Dlg.lang == 1, "redesign note: three flips, one note, in the final language");
        DismissViaClicks();

        // the Step 5 deadlock scene, replayed against the new
        // structure: a completed orphan line stands on Main; the
        // flip is not its prisoner any more
        Step4Fixture(1); // Arabic committed
        Check(PawnSpeak("tut_done", PRIO_TOUR, 2000), "redesign orphan: setup - a line speaks on Main");
        PawnCompleteLine(2100); // it completes; its show record is spent (the orphan shape)
        ui = UI_SETTINGS; Tick(2200); // the visit opens - the orphan still stands
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 0 && PawnSettingsRowAdjustable(6), "redesign orphan: the flip lands AT the press with the orphan standing - the row cannot lock, there is nothing to pend");
        ui = UI_MENU; Tick(2600);
        Check(g_Dlg.active && strcmp(DlgId(), "tut_done") == 0, "redesign orphan: the note waits for the stage like any line - the orphan is the player's to dismiss, not the machine's to clear");
        DismissViaClicks(); Tick(3000); // he dismisses the orphan
        Check(g_Dlg.active && strcmp(DlgId(), "lang_switch") == 0 && g_Dlg.lang == 0, "redesign orphan: with the stage free, the note speaks - in English, the language the visit ended in");
        DismissViaClicks();

        // entering a game drops an unspoken note
        Step4Fixture(0);
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1);
        ui = UI_GAME; Tick(1400);
        Check(!g_LangNote.noteOwed && !g_Dlg.active, "redesign note: a game beginning drops the note - a settings announcement mid-game would be stale");
        ui = UI_MENU; Tick(1800);
        Check(!g_Dlg.active, "redesign note: nothing surfaces later either");

        // re-entering Settings supersedes an unspoken note
        Step4Fixture(0);
        Check(PawnSpeak("tut_done", PRIO_TOUR, 900), "redesign supersede: setup - a line holds the Main stage");
        ui = UI_SETTINGS; Tick(1000); // the visit opens behind it
        PawnSettingsRowAdjust(6, 1); // to Arabic
        ui = UI_MENU; Tick(1400); // leave: the note is owed, the stage is busy
        Check(g_LangNote.noteOwed && strcmp(DlgId(), "tut_done") == 0, "redesign supersede: the note stands owed behind the busy stage");
        ui = UI_SETTINGS; Tick(1800); // back into Settings before it ever spoke
        Check(!g_LangNote.noteOwed, "redesign supersede: the new visit supersedes the unspoken announcement");
        PawnDialogueStop();
        ui = UI_MENU; Tick(2200);
        Check(!g_Dlg.active, "redesign supersede: nothing from the superseded visit surfaces");

        // a failed flip: nothing moves, the status note posts at
        // once, and the spoken explanation waits for the exit
        Step4Fixture(0);
        ui = UI_SETTINGS; Tick(1000);
        fs::create_directory(SettingsTmpPath(), ec);
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 0 && !FileContains("pawnlang=1"), "redesign savefail: the failed flip moves nothing - the old language stands in the value and in the file");
        Check(g_StatusPostId == POST_CHOICE_SAVE_FAILED, "redesign savefail: the section-10 status note posts at once - the failure is visible on the page immediately");
        Check(g_LangNote.failOwed && !g_Dlg.active, "redesign savefail: the spoken explanation is owed to the exit slot - nothing speaks on the page");
        fs::remove_all(SettingsTmpPath(), ec);
        ui = UI_MENU; Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "lang_savefail") == 0 && g_Dlg.lang == 0, "redesign savefail: after the exit he explains the failure, in the language that stands");
        DismissViaClicks(); Tick(1800);
        Check(!g_LangNote.failOwed && !g_Dlg.active, "redesign savefail: explained once, nothing remains owed");

        // a failure outranks a later success's announcement
        Step4Fixture(0);
        ui = UI_SETTINGS; Tick(1000);
        fs::create_directory(SettingsTmpPath(), ec);
        PawnSettingsRowAdjust(6, 1); // fails
        fs::remove_all(SettingsTmpPath(), ec);
        PawnSettingsRowAdjust(6, 1); // lands: Arabic
        Check(g_Pawn.lang == 1 && g_LangNote.failOwed, "redesign savefail: the success lands, and the failure is still owed its explanation");
        ui = UI_MENU; Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "lang_savefail") == 0 && g_Dlg.lang == 1, "redesign savefail: the explanation speaks first - snapshotting the language now standing, as any line does");
        DismissViaClicks(); Tick(1800);
        Check(!g_Dlg.active && !g_LangNote.noteOwed, "redesign savefail: the announcement yields to the explanation - one note for the visit, the failure's");

        // with him off, the flip lands at once and silently -
        // and no note is owed on exit: there is no voice
        Step4Fixture(0);
        g_Pawn.enabled = 0; SaveSettings();
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 1 && !g_Dlg.active, "redesign off: with him off, the switch lands at once and silently");
        ui = UI_MENU; Tick(1400);
        Check(!g_Dlg.active && !g_LangNote.noteOwed, "redesign off: no note follows - he is not there to announce it");

        // Declined, the same
        Step4Fixture(0);
        g_Pawn.consent = 2; g_Pawn.enabled = 0; SaveSettings();
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 1 && !g_Dlg.active, "redesign declined: with him Declined, the switch lands at once and silently - no ceremony");
        ui = UI_MENU; Tick(1400);
        Check(!g_Dlg.active && !g_LangNote.noteOwed, "redesign declined: no note follows a Declined flip");

        // D4, the return-to-present cases (fix round): eligibility
        // is judged at the flip's own moment - a change made while
        // he is absent earns no note, and his return before the
        // exit cannot retroactively earn one for it

        // a failed flip while off, then he is enabled again
        // before the exit: no explanation is owed or spoken
        Step4Fixture(0);
        g_Pawn.enabled = 0; SaveSettings();
        ui = UI_SETTINGS; Tick(1000);
        fs::create_directory(SettingsTmpPath(), ec);
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 0 && !g_LangNote.failOwed, "redesign D4: a save failure while he is off owes no explanation - the debt is never booked");
        fs::remove_all(SettingsTmpPath(), ec);
        g_Pawn.enabled = 1; SaveSettings();
        ui = UI_MENU; Tick(1400);
        Check(!g_Dlg.active && !g_LangNote.failOwed && !g_LangNote.noteOwed, "redesign D4: his return before the exit does not revive the silent failure - no note speaks");

        // a successful flip while off, then enabled again before
        // the exit: the flip he never heard earns no announcement
        Step4Fixture(0);
        g_Pawn.enabled = 0; SaveSettings();
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 1 && !g_Dlg.active, "redesign D4: the off-state flip lands silently, as before");
        g_Pawn.enabled = 1; SaveSettings();
        ui = UI_MENU; Tick(1400);
        Check(!g_Dlg.active && !g_LangNote.noteOwed, "redesign D4: no announcement follows the off-state flip, even though he is back for the exit");

        // the control: a flip made while present keeps its
        // announcement through an off-and-on with no flip between
        // them - the toggles are not what eligibility sees
        Step4Fixture(0);
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1); // to Arabic, while he is present
        g_Pawn.enabled = 0; SaveSettings();
        g_Pawn.enabled = 1; SaveSettings();
        ui = UI_MENU; Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "lang_switch") == 0 && g_Dlg.lang == 1, "redesign D4 control: a flip he was present for still announces - presence at the flip is what counts");
        DismissViaClicks();

        // animations off: the flip is instant as ever, and the
        // exit note is born complete like any line
        Step4Fixture(0);
        settings.uianim = 0;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(6, 1);
        Check(g_Pawn.lang == 1, "redesign noanim: the flip lands at the press");
        ui = UI_MENU; Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "lang_switch") == 0 && g_Dlg.complete, "redesign noanim: the note speaks on exit, born complete with animations off");
        settings.uianim = 1;
        DismissViaClicks();

        // the no-work seam: a flip request for the standing
        // language is nothing at all - no write, no line, no note
        Step4Fixture(1);
        ui = UI_SETTINGS; Tick(1000);
        PawnLangFlip(1, 1100); // Arabic is already the language
        Check(g_Pawn.lang == 1 && !g_Dlg.active && !g_LangNote.failOwed, "redesign no-work: asking for the standing language earns nothing - the binary row cannot even ask");
        ui = UI_MENU; Tick(1400);
        Check(!g_Dlg.active && !g_LangNote.noteOwed, "redesign no-work: and no note follows it out");

        // the staged write itself: the serializer emits the
        // CANDIDATE while the committed value still stands
        Step4Fixture(0);
        {
            g_PawnLangStage = 1;
            FILE* f = fopen("step4_stage_probe.txt", "w");
            PawnSettingsWrite(f);
            fclose(f);
            g_PawnLangStage = -2;
            FILE* rf = fopen("step4_stage_probe.txt", "r");
            char buf[1024]; size_t n = rf ? fread(buf, 1, sizeof(buf) - 1, rf) : 0; if (rf) fclose(rf); buf[n] = 0;
            Check(strstr(buf, "pawnlang=1") != nullptr && g_Pawn.lang == 0,
                  "redesign staged: the staged write serializes the candidate language while the committed value stands untouched");
            fs::remove("step4_stage_probe.txt", ec);
        }

        // first launch stays immediate (D9 regression): the
        // chips flip at once, no note is owed, no switch line
        // speaks - the flow chapters pin the path itself; this
        // pins its innocence of the note machinery
        ResetPawnWorld();
        fs::remove("settings.txt", ec);
        Tick(1000);
        DismissAndAdvance(1100); // greet_first dismissed - the language step stands, chips up
        Check(PawnFlowStep() == FLOW_LANGUAGE && PawnChipsVisible(), "redesign first launch: setup - the language step stands");
        Check(ClickChip(1), "redesign first launch: the Arabic chip takes its click");
        Check(g_Pawn.lang == 1 && !g_LangNote.noteOwed && !g_LangNote.failOwed && strcmp(DlgId(), "lang_switch") != 0,
              "redesign first launch: the chip pick flips at once - no note owed, no switch line");
        ResetPawnWorld();
    }

    // ---------- onboarding: the decline lifecycle ----------
    {
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        Tick(1000);
        Check(PawnFlowStep() == FLOW_GREET && strcmp(DlgId(), "greet_first") == 0, "flow: the first Main visit opens with greet_first");
        Check(PawnPresent(), "flow: he is present while asking");
        DismissAndAdvance(1100);
        Check(PawnFlowStep() == FLOW_LANGUAGE && PawnChipsVisible() && strcmp(DlgId(), "greet_language") == 0,
              "flow: dismissal advances to the language step, chips up");
        DismissViaClicks(); Tick(1200);
        Check(PawnFlowStep() == FLOW_LANGUAGE && g_Pawn.lang == -1, "flow: dismissing the language line is not a pick");
        Check(ClickChip(1), "flow: the Arabic chip is clickable (Step 3: enabled, labelled \"Arabic\")");
        Check(g_Pawn.lang == 1 && PawnFlowStep() == FLOW_AFTER_PICK, "flow: Arabic stores lang 1 and advances");
        Check(FileContains("pawnlang=1"), "flow: the Arabic pick is persisted at the answer");
        Tick(1300); // greet_after_pick speaks - in English until Step 4 translates it (the fetch fallback), under an Arabic snapshot
        Check(strcmp(DlgId(), "greet_after_pick") == 0 && g_Dlg.lang == 1, "flow: the line after an Arabic pick carries the Arabic snapshot (its text is the English fallback until Step 4)");
        DismissAndAdvance(1400);
        Check(PawnFlowStep() == FLOW_NAME_JOKE && strcmp(DlgId(), "greet_name_joke") == 0, "flow: after_pick dismisses into the name joke");
        DismissAndAdvance(1500);
        Check(PawnFlowStep() == FLOW_OPTIN && strcmp(DlgId(), "optin_ask") == 0, "flow: the name joke dismisses into the opt-in ask");
        DismissViaClicks(); Tick(1600);
        Check(PawnFlowStep() == FLOW_OPTIN && g_Pawn.consent == 0, "flow: dismissing optin_ask is NOT an answer (still Unasked, chips live)");
        Check(PawnChipsVisible(), "flow: the Yes/No chips stay independently available");
        Check(ClickChip(3), "flow: the No chip is clickable");
        Tick(1700); // optin_no speaks
        Check(g_Pawn.consent == 2 && PawnFlowStep() == FLOW_NO && strcmp(DlgId(), "optin_no") == 0,
              "flow: No saves Declined and optin_no is the final line");
        Check(PawnPresent(), "flow: he stays until optin_no has been delivered");
        DismissViaClicks(); Tick(1800);
        Check(PawnFlowStep() == FLOW_NONE && !PawnPresent(), "flow: after optin_no he is gone - permanently");
        TickRange(2000, 60000, 1000);
        Check(!g_Dlg.active && PawnDuckGain() == 1.0f, "flow: a declined pawn never speaks or ducks again");
        PawnSettingsRowAdjust(7, 1); // an enable attempt after Declined
        Check(g_Pawn.consent == 2 && !PawnPresent() && !PawnSettingsRowAdjustable(7),
              "flow: an enable attempt after Declined changes nothing (toggle locked)");
    }

    // ---------- onboarding: accept, the defer question, toggle, off_back ----------
    {
        ResetPawnWorld();
        Check(PawnRequestReset() == PAWN_RESET_DONE, "reset: arm + consume succeeds on a healthy save");
        Check(g_Pawn.consent == 0 && g_Pawn.lang == -1 && g_Pawn.resetArmed == 0, "reset: state is back to initial, flag consumed");
        Tick(1000);
        Check(PawnFlowStep() == FLOW_GREET, "reset: onboarding resumes at the next safe Main-menu visit");
        DismissAndAdvance(1100);
        ClickChip(0); Tick(1200); // greet_after_pick speaks
        DismissAndAdvance(1300);
        DismissAndAdvance(1400);
        Check(PawnFlowStep() == FLOW_OPTIN, "accept: the flow reaches the opt-in");
        Check(ClickChip(2), "accept: the Yes chip is clickable");
        Tick(1500); // optin_yes speaks
        Check(g_Pawn.consent == 1 && PawnFlowStep() == FLOW_YES && strcmp(DlgId(), "optin_yes") == 0, "accept: Yes saves Accepted");
        Check(g_Pawn.tour == 0, "tour: acceptance does not mark the tour In Progress");
        DismissAndAdvance(1600);
        // Phase 2 semantics (the Phase 1 chapter asserted the
        // retired FLOW_TOUR placeholder here): the defer question
        // follows the welcome, with its Now/Later chips
        Check(PawnFlowStep() == FLOW_DEFER && strcmp(DlgId(), "defer_ask") == 0 && PawnChipsVisible(),
              "defer: the tour question follows the welcome, chips up");
        Check(g_Pawn.tour == 0 && g_Pawn.defer == 0, "defer: the question is up and unanswered (tour Not started, defer pending)");
        DismissViaClicks(); Tick(1650);
        Check(PawnFlowStep() == FLOW_DEFER && g_Pawn.defer == 0 && PawnChipsVisible(),
              "defer: dismissing the question is NOT an answer (still pending, chips live)");
        Check(ClickChip(5), "defer: the Later chip is clickable");
        Tick(1700); // defer_later speaks
        Check(g_Pawn.defer == 1 && PawnFlowStep() == FLOW_DEFER_LATER && strcmp(DlgId(), "defer_later") == 0,
              "defer: Later records the answer behind its save and defer_later follows");
        Check(FileContains("pawndefer=1") && g_Pawn.tour == 0, "defer: the answer is persisted; the tour itself has not started");
        DismissViaClicks(); Tick(1800);
        Check(PawnFlowStep() == FLOW_NONE && PawnPresent() && g_Pawn.tour == 0, "accept: normal presence after onboarding");
        g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT); // the guide's offer is a designed Settings presence of its own (Stage 2's chapters test it): this chapter is about the toggle, so the fixture resolves the offer as suppressed
        // toggle lifecycle
        PawnSettingsRowAdjust(7, 1);
        Check(g_Pawn.enabled == 0 && !PawnPresent(), "toggle: off is immediate total disappearance");
        TickRange(2000, 5000, 100);
        Check(!g_Dlg.active, "toggle: while off he never speaks");
        PawnSettingsRowAdjust(7, 1);
        Check(g_Pawn.enabled == 1 && PawnPresent(), "toggle: back on restores presence");
        ui = UI_SETTINGS; Tick(6000); // the re-enable happened in Settings: no line over that screen
        Check(!g_Dlg.active, "toggle: re-enabling never starts an interaction over Settings");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(6100);
        Check(strcmp(DlgId(), "off_back") == 0, "toggle: off_back is delivered at the next safe Main-menu visit");
    }

    // ---------- onboarding recovery: resume at the question ----------
    {
        ResetPawnWorld();
        // a previous session picked English, then closed before answering
        PawnSettingsParse("pawnlang=0");
        Check(g_Pawn.consent == 0 && g_Pawn.lang == 0, "recovery: the fixture state is Unasked with a saved language");
        Tick(1000);
        Check(PawnFlowStep() == FLOW_OPTIN && strcmp(DlgId(), "optin_ask") == 0,
              "recovery: onboarding resumes AT the question, never a replayed greeting");
    }

    // ---------- pokes ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; // Phase 2 fixture: an accepted player who has answered the tour question - with it pending, his question would (correctly) open before this chapter's own dialogue
        Tick(1000);
        g_LastPokeMs = -100000;
        Check(ClickPawn() && strcmp(DlgId(), "poke_1") == 0, "poke: the first click speaks poke_1");
        DismissViaClicks();
        g_LastPokeMs = -100000;
        Check(ClickPawn() && strcmp(DlgId(), "poke_2") == 0, "poke: the cycle advances to poke_2");
        DismissViaClicks();
        g_LastPokeMs = -100000;
        Check(ClickPawn() && strcmp(DlgId(), "poke_3") == 0, "poke: the cycle advances to poke_3");
        DismissViaClicks();
        g_LastPokeMs = -100000;
        Check(ClickPawn() && strcmp(DlgId(), "poke_1") == 0, "poke: the cycle wraps");
        // the two-click rule on the pawn himself
        Check(g_Dlg.active && !g_Dlg.complete, "poke: a fresh line starts uncompleted");
        ClickPawn();
        Check(g_Dlg.active && g_Dlg.complete, "two-click: the first click on him completes the line");
        ClickPawn();
        Check(!g_Dlg.active, "two-click: the second click dismisses it");
    }

    // ---------- the long-idle speech reaction ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; // Phase 2 fixture: an accepted player who has answered the tour question - with it pending, his question would (correctly) open before this chapter's own dialogue
        Tick(1000); // arrival: the idle clock starts here
        Tick(1000 + 46000);
        Check(strcmp(DlgId(), "menu_idle_long") == 0, "idle: menu_idle_long fires after the long idle");
        PawnCompleteLine(47000); PawnDismissLine(47000);
        Tick(47000 + 46000);
        Check(!g_Dlg.active, "idle: once per visit - it does not fire twice in one visit");
        ui = UI_GAME; Tick(94000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(94100); // a new visit
        Tick(94100 + 46000);
        Check(strcmp(DlgId(), "menu_idle_long_2") == 0, "idle v1.97: the second DELIVERED idle line rotates to menu_idle_long_2 (section 3.8 - rotation keys on deliveries, not observations)");
        PawnCompleteLine(140100); PawnDismissLine(140100);
        ui = UI_GAME; Tick(141000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(141100); // another new visit
        Tick(141100 + 46000);
        Check(strcmp(DlgId(), "menu_idle_long_3") == 0, "idle v1.97: the third delivered idle line rotates to menu_idle_long_3");
    }

    // ---------- animations off: instant text ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1;
        settings.uianim = false;
        Check(PawnSpeak("poke_1", PRIO_POKE, 5000) && g_Dlg.complete && g_Dlg.revealed == g_Dlg.totalChars,
              "uianim off: the text is instant (and delivery - the duck's window - is already over)");
        settings.uianim = true;
    }

    // ---------- duck envelope maths ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; // Phase 2 fixture: an accepted player who has answered the tour question - with it pending, his question would (correctly) open before this chapter's own dialogue
        int savedVol = settings.musicVol;
        settings.musicVol = 80;
        PawnNoteInput(10000);
        Check(PawnSpeak("greet_first", PRIO_ONBOARD, 10000), "duck: the long line starts");
        TickRange(10000, 10160, 10);
        CheckNear(PawnDuckGain(), PAWN_DUCK_DEPTH, 0.02f, "duck: the gain reaches the depth over the down-envelope");
        TickRange(10170, 11000, 10);
        CheckNear(PawnDuckGain(), PAWN_DUCK_DEPTH, 0.02f, "duck: the gain holds at depth while delivery runs");
        PawnCompleteLine(11000); // delivery ends; the bubble may linger - the duck must not
        TickRange(11010, 11240, 10);
        CheckNear(PawnDuckGain(), PAWN_DUCK_DEPTH, 0.02f, "duck: the hold window keeps the depth briefly");
        TickRange(11250, 11750, 10);
        CheckNear(PawnDuckGain(), 1.0f, 0.02f, "duck: the gain releases over the up-envelope after the hold");
        Check(settings.musicVol == 80, "duck: settings.musicVol is never written");
        // interrupt: leaving the Main menu releases smoothly and stops delivery
        PawnDismissLine(11750); // the first line still lingers, completed - under the stricter arbitration an equal-priority line may no longer replace it, so dismiss it first, as a player would
        Check(PawnSpeak("greet_first", PRIO_ONBOARD, 20000), "duck: a second line starts");
        TickRange(20000, 20200, 10);
        CheckNear(PawnDuckGain(), PAWN_DUCK_DEPTH, 0.02f, "duck: ducked again on the new line");
        ui = UI_GAME; Tick(20210);
        Check(!g_Dlg.active, "duck: leaving the Main menu stops the dialogue");
        TickRange(20220, 20750, 10);
        CheckNear(PawnDuckGain(), 1.0f, 0.02f, "duck: menu exit releases the duck smoothly");
        ui = UI_MENU; menuPage = MenuPage::Main;
        settings.musicVol = savedVol;
    }

    // ---------- disabled: total suppression ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 0;
        Check(!PawnPresent(), "disabled: not present");
        Check(!ClickPawn(), "disabled: his cell takes no clicks");
        TickRange(1000, 60000, 1000);
        Check(!g_Dlg.active && PawnDuckGain() == 1.0f, "disabled: no speech, no duck, ever");
    }

    // ---------- reset: failure paths + player settings untouched ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.lang = 0;
        settings.musicVol = 37; settings.sfxVol = 41; settings.musicTrack = 2;
        // (a) the arm save fails: a directory squats on the temp name
        std::error_code ec;
        fs::create_directory(SettingsTmpPath(), ec);
        Check(PawnRequestReset() == PAWN_RESET_ARM_FAILED, "reset fail: a failed arm save reports the ARM outcome");
        Check(g_Pawn.consent == 1 && g_Pawn.resetArmed == 0, "reset fail: a failed arm begins no reset (state intact, flag disarmed)");
        fs::remove_all(SettingsTmpPath(), ec);
        // (b) armed and persisted, then the clear save fails: the flag stays recoverable
        g_Pawn.resetArmed = 1;
        Check(SaveSettings() && FileContains("pawnreset=1"), "reset fail: the armed flag persists");
        fs::create_directory(SettingsTmpPath(), ec);
        Check(!PawnResetConsume(), "reset fail: a failed clear save reports failure");
        Check(g_Pawn.consent == 0 && g_Pawn.lang == -1, "reset fail: the in-memory reset still ran (idempotent)");
        Check(FileContains("pawnreset=1"), "reset fail: the file still holds the armed flag - startup can recover it");
        fs::remove_all(SettingsTmpPath(), ec);
        // the startup retry: a fresh load re-reads the file's
        // pre-reset state (the failed save never replaced it),
        // flag still armed - the startup consumer then lands it
        g_Pawn = PawnState();
        LoadSettings();
        Check(g_Pawn.resetArmed == 1 && g_Pawn.consent == 1, "reset fail: the reload restores the armed flag and the pre-reset state");
        PawnResetConsumeAtStartup();
        Check(g_Pawn.consent == 0 && g_Pawn.lang == -1 && g_Pawn.resetArmed == 0, "reset fail: the startup consumption lands the reset");
        Check(FileContains("pawnreset=0"), "reset fail: the cleared flag is verified in the file");
        Check(!PawnResetConsume(), "reset fail: consuming twice is a no-op (idempotent)");
        Check(settings.musicVol == 37 && settings.sfxVol == 41 && settings.musicTrack == 2,
              "reset: the player's own settings are never touched");
        // (c) the same-session hole: after a failed clear save the
        // request stays armed in memory, and an ordinary save made
        // later in the session must not erase it from the file
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.lang = 0; g_Pawn.resetArmed = 1;
        Check(SaveSettings() && FileContains("pawnreset=1"), "reset fail: (c) the armed fixture persists");
        fs::create_directory(SettingsTmpPath(), ec);
        Check(!PawnResetConsume(), "reset fail: (c) the clear save fails under obstruction");
        Check(g_Pawn.resetArmed == 1, "reset fail: (c) the request stays armed in memory after the failed clear");
        fs::remove_all(SettingsTmpPath(), ec);
        Check(SaveSettings() && FileContains("pawnreset=1"), "reset fail: (c) a later ordinary save does not erase the pending reset");
        Check(PawnResetConsume() && FileContains("pawnreset=0"), "reset fail: (c) the pending reset still lands once saves work again");
        // (d) an arm save that fails while a request is already armed
        // (e.g. left by a recovery) must preserve the armed state
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.resetArmed = 1;
        Check(SaveSettings() && FileContains("pawnreset=1"), "reset fail: (d) the pre-armed fixture persists");
        fs::create_directory(SettingsTmpPath(), ec);
        Check(PawnRequestReset() == PAWN_RESET_ARM_FAILED, "reset fail: (d) the failed arm reports the ARM outcome");
        Check(g_Pawn.resetArmed == 1 && g_Pawn.consent == 1, "reset fail: (d) the already-armed request survives the failed arm");
        fs::remove_all(SettingsTmpPath(), ec);
    }

    // ---------- blips: synthesis + the submission contract ----------
    {
        static short buf[4096];
        bool shapes = true, decays = true, directions = true;
        for (int mood = 0; mood < 3; mood++) {
            int n = PawnSynthBlip(mood, 0, buf, 4096);
            if (n <= 0 || n > 4096) shapes = false;
            int peak = 0;
            double rmsFirst = 0, rmsLast = 0;
            int crossFirst = 0, crossLast = 0;
            for (int i = 0; i < n; i++) {
                int a = buf[i] < 0 ? -buf[i] : buf[i];
                if (a > peak) peak = a;
                if (i < n / 4) rmsFirst += (double)buf[i] * buf[i];
                if (i >= 3 * n / 4) rmsLast += (double)buf[i] * buf[i];
                if (i > 0 && (buf[i - 1] < 0) != (buf[i] < 0)) {
                    if (i < n / 2) crossFirst++; else crossLast++;
                }
            }
            if (peak < 1000 || peak > 32767) shapes = false;
            if (!(rmsLast < rmsFirst)) decays = false; // the envelope decays
            if (mood == MOOD_SMUG && !(crossLast > crossFirst)) directions = false;   // smug sweeps up
            if (mood == MOOD_WOUNDED && !(crossLast < crossFirst)) directions = false; // wounded sweeps down
        }
        Check(shapes, "blip: every mood synthesises audible, in-range PCM");
        Check(decays, "blip: the envelope decays (attack/decay shape)");
        Check(directions, "blip: smug sweeps up, wounded sweeps down");
        Check(PawnSynthBlip(MOOD_FLAT, 0, buf, 16) == 0, "blip: a too-small buffer is refused, never overrun");
        // the submission path: off Windows waveOut does not
        // exist, so the contract there is silence + safety; on
        // Windows the result is the device's own business - what
        // matters is that it never falls back and never crashes
        int n = PawnSynthBlip(MOOD_FLAT, 0, buf, 4096);
#ifndef _WIN32
        Check(!PlaySfxGenerated(buf, (unsigned long)n), "blip: the generated submission fails silent off Windows (no fallback)");
#else
        (void)PlaySfxGenerated(buf, (unsigned long)n);
#endif
        for (int i = 0; i < 20; i++) PlaySfxGenerated(buf, (unsigned long)n); // pool-exhaustion pressure: no crash, no state corruption
        StopSfxGenerated();
        Check(true, "blip: repeated submission + stop are safe");
        int savedSfx = settings.sfxVol;
        settings.sfxVol = 0;
        Check(!PlaySfxGenerated(buf, (unsigned long)n), "blip: effects volume 0 is silence");
        settings.sfxVol = savedSfx;
    }

    // ---------- Settings rows ----------
    {
        Check(SETTINGS_ROWS == 12, "settings: the page has twelve rows (the language row joined in the Arabic chapter, Step 3)");
        Check(SettingsRowLabel(11) == "Back", "settings: Back stays last");
        ResetPawnWorld();
        Check(SettingsRowLabel(7) == "Guider - not set up yet" && !PawnSettingsRowAdjustable(7),
              "settings: Unasked - the Guider row is non-interactive");
        g_Pawn.consent = 2;
        Check(SettingsRowLabel(7) == "Guider - declined" && !PawnSettingsRowAdjustable(7),
              "settings: Declined - the Guider row is locked");
        g_Pawn.consent = 1; g_Pawn.enabled = 1;
        Check(SettingsRowLabel(7) == "Guider: On" && PawnSettingsRowAdjustable(7), "settings: Accepted - a normal On/Off row");
        Check(SettingsRowLabel(8) == "Reset the Guider" && !PawnSettingsRowAdjustable(8), "settings: Reset is a momentary action row");
        Check(SettingsRowLabel(9) == "Guider's tour: answer him at the Main menu" && !PawnSettingsRowAdjustable(9),
              "settings: with the defer question pending, the tour row points at the Main menu and is inert (no Settings bypass)");
        Check(strcmp(PawnSettingsRowDesc(7),
              "The Guider. When off, he disappears completely - no comments, no tutorial, no appearances - until you turn him back on. His progress and memory are kept.") == 0,
              "settings: the Guider description is the brief's text (em dashes as the game's ASCII ' - ')");
        string dl[2];
        Check(WrapDescLines(PawnSettingsRowDesc(7), 700, 700, 700, dl) <= 2, "settings: the description fits its two-line help area at 700x700");
        Check(WrapDescLines(PawnSettingsRowDesc(9), 700, 700, 700, dl) <= 2, "settings: the tour description fits its two-line help area at 700x700");
        // the reset's quick confirmation, through the row action
        ResetPawnWorld();
        g_Pawn.consent = 1;
        Tick(1000); // g_LastTickMs: the row action's clock
        PawnSettingsRowActivate(8);
        Check(g_Pawn.consent == 1 && strstr(PawnStatusView(), "activate again") != nullptr, "settings: the first activation only asks");
        PawnSettingsRowActivate(8);
        Check(g_Pawn.consent == 0 && g_Pawn.lang == -1, "settings: the second activation runs the reset");
        PawnStatusDismiss();
    }

    // ---------- checked saves: language / consent / toggle roll back ----------
    {
        ResetPawnWorld();
        std::error_code ec;
        Tick(1000);
        DismissAndAdvance(1100);
        Check(PawnFlowStep() == FLOW_LANGUAGE && PawnChipsVisible(), "savefail: at the language step, chips up");
        fs::create_directory(SettingsTmpPath(), ec); // the suite's save-failure seam: the temp name is squatted
        Check(ClickChip(0), "savefail: the English chip still takes its click");
        Check(g_Pawn.lang == -1 && PawnFlowStep() == FLOW_LANGUAGE && PawnChipsVisible(),
              "savefail: a failed language save records nothing and does not advance");
        fs::remove_all(SettingsTmpPath(), ec);
        Check(ClickChip(0) && g_Pawn.lang == 0 && PawnFlowStep() == FLOW_AFTER_PICK,
              "savefail: once saves work again, the same chip answers normally");
        Tick(1200); // greet_after_pick speaks
        DismissAndAdvance(1300);
        DismissAndAdvance(1400);
        Check(PawnFlowStep() == FLOW_OPTIN, "savefail: the flow reaches the opt-in");
        fs::create_directory(SettingsTmpPath(), ec);
        Check(ClickChip(3), "savefail: the No chip still takes its click");
        Check(g_Pawn.consent == 0 && PawnFlowStep() == FLOW_OPTIN && PawnChipsVisible(),
              "savefail: a failed decline save records neither decline nor acceptance");
        Check(ClickChip(2), "savefail: the Yes chip still takes its click");
        Check(g_Pawn.consent == 0 && PawnFlowStep() == FLOW_OPTIN,
              "savefail: a failed accept save records nothing either");
        fs::remove_all(SettingsTmpPath(), ec);
        Check(ClickChip(3) && g_Pawn.consent == 2 && PawnFlowStep() == FLOW_NO,
              "savefail: with saves restored, No declines for real");
        // the toggle: a failed save reverts the value and says so
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1;
        fs::create_directory(SettingsTmpPath(), ec);
        PawnSettingsRowAdjust(7, 1);
        Check(g_Pawn.enabled == 1 && StatusIs("the Guider choice could not be saved"),
              "savefail: a failed toggle save reverts the value and reports it on the status line");
        fs::remove_all(SettingsTmpPath(), ec);
        PawnSettingsRowAdjust(7, 1);
        Check(g_Pawn.enabled == 0 && !StatusIs("the Guider choice could not be saved"),
              "savefail: the next good toggle lands and clears the row's own note");
        PawnStatusDismiss();
    }

    // ---------- arbitration: strictly-greater priority only ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1;
        Check(PawnSpeak("poke_1", PRIO_POKE, 1000), "prio: a first line speaks");
        Check(!PawnSpeak("menu_idle_long", PRIO_IDLE, 1010), "prio: lower priority cannot interrupt a delivering line");
        Check(!PawnSpeak("poke_2", PRIO_POKE, 1020), "prio: equal priority cannot interrupt a delivering line");
        PawnCompleteLine(1030); // the line is now completed and lingering
        Check(!PawnSpeak("menu_idle_long", PRIO_IDLE, 1040), "prio: lower priority cannot replace a completed line");
        Check(!PawnSpeak("poke_2", PRIO_POKE, 1050), "prio: equal priority cannot replace a completed line");
        Check(PawnSpeak("off_back", PRIO_OFFBACK, 1060) && strcmp(DlgId(), "off_back") == 0,
              "prio: strictly higher priority replaces a completed line");
        Check(!PawnSpeak("poke_1", PRIO_POKE, 1070), "prio: the replacement itself outranks lower priorities while delivering");
        PawnDismissLine(1080);
    }

    // ---------- animations off: the opening blip carries a duck ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; // Phase 2 fixture: an accepted player who has answered the tour question - with it pending, his question would (correctly) open before this chapter's own dialogue
        settings.uianim = false;
        // a succeeding submission stands in for the device: off
        // Windows the real one is silence by contract, so the
        // suite supplies the success the duck rule keys on
        g_BlipSubmit = [](const short*, unsigned long) { return true; };
        Check(PawnSpeak("poke_1", PRIO_POKE, 5000) && g_Dlg.complete, "instant duck: the line completes instantly");
        TickRange(5000, 5200, 2);
        Check(PawnDuckGain() <= PAWN_DUCK_DEPTH + 0.02f, "instant duck: the opening blip's window ducks to the depth");
        TickRange(5210, 6000, 10);
        CheckNear(PawnDuckGain(), 1.0f, 0.02f, "instant duck: the gain releases after the blip window plus the hold");
        // a refused submission is silence, and silence ducks nothing
        PawnDismissLine(6000);
        g_BlipSubmit = [](const short*, unsigned long) { return false; };
        Check(PawnSpeak("poke_2", PRIO_POKE, 7000), "instant duck: a second instant line speaks");
        TickRange(7000, 7600, 10);
        Check(PawnDuckGain() == 1.0f, "instant duck: a failed blip submission ducks nothing");
        g_BlipSubmit = PlaySfxGenerated;
        settings.uianim = true;
    }

    // ---------- animations off: the blip duck at real tick cadences ----------
    {
        // One run per cadence: speak an instant line at t=5000,
        // then tick through the step sequence and record the
        // lowest gain seen. The envelope is a function of elapsed
        // time, so EVERY cadence - the real ~16-17 ms loop,
        // irregular frames, and the fine 2 ms cadence of the
        // chapter above - must reach the specified depth inside
        // (or at the end of) the blip's window. The round-1 test
        // used only 2 ms ticks, which masked the cadence bug.
        auto runCadence = [](const int* steps, int nSteps) {
            ResetPawnWorld();
            g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; // Phase 2 fixture: an accepted player who has answered the tour question - with it pending, his question would (correctly) open before this chapter's own dialogue
            settings.uianim = false;
            g_BlipSubmit = [](const short*, unsigned long) { return true; };
            PawnSpeak("poke_1", PRIO_POKE, 5000);
            float minGain = 1.0f;
            int t = 5000;
            PawnTick(t);
            for (int i = 0; i < nSteps; i++) {
                t += steps[i];
                PawnTick(t);
                if (PawnDuckGain() < minGain) minGain = PawnDuckGain();
            }
            g_BlipSubmit = PlaySfxGenerated;
            settings.uianim = true;
            return minGain;
        };
        const int cad16[] = { 16, 16, 16, 16, 16, 16 };
        float min16 = runCadence(cad16, 6);
        Check(min16 <= PAWN_DUCK_DEPTH + 0.01f, "instant duck cadence: 16 ms ticks reach the depth");
        const int cad17[] = { 17, 17, 17, 17, 17, 17 };
        float min17 = runCadence(cad17, 6);
        Check(min17 <= PAWN_DUCK_DEPTH + 0.01f, "instant duck cadence: 17 ms ticks reach the depth");
        const int cadIrreg[] = { 7, 23, 16, 31, 12, 40 };
        float minIrreg = runCadence(cadIrreg, 6);
        Check(minIrreg <= PAWN_DUCK_DEPTH + 0.01f, "instant duck cadence: irregular ticks (7/23/16/31) reach the depth");
        int cad2[60]; // 120 ms of ticks: the wounded opening blip's window is 85 ms, so the run must cross it
        for (int i = 0; i < 60; i++) cad2[i] = 2;
        float min2 = runCadence(cad2, 60);
        Check(min2 <= PAWN_DUCK_DEPTH + 0.01f, "instant duck cadence: 2 ms ticks (the fine cadence) reach the depth");
        printf("[pawn-duck-cadence] min gain by cadence: 16 ms %.3f, 17 ms %.3f, irregular %.3f, 2 ms %.3f (depth %.3f)\n",
               min16, min17, minIrreg, min2, PAWN_DUCK_DEPTH);
    }

    // ---------- duck bookkeeping: a refusal is not an application ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; // Phase 2 fixture: an accepted player who has answered the tour question - with it pending, his question would (correctly) open before this chapter's own dialogue
        g_ApplyCalls = 0; g_ApplyOk = false;
        g_DuckApply = TestDuckApply;
        Check(PawnSpeak("greet_first", PRIO_ONBOARD, 10000), "duckfail: the line starts");
        TickRange(10000, 10300, 10);
        Check(PawnDuckGain() < 1.0f, "duckfail: the envelope itself still runs");
        Check(g_DuckPushed == 1.0f, "duckfail: a refused application is NOT recorded as applied");
        Check(g_ApplyCalls > 0 && g_ApplyCalls <= 5, "duckfail: retries are bounded, not one per frame");
        g_ApplyOk = true;
        TickRange(10310, 10400, 10);
        Check(g_DuckPushed == PawnDuckGain() && g_DuckPushed < 1.0f, "duckfail: once the device accepts, the pushed gain catches up");
        g_DuckApply = MusicApplyVolume;
        PawnDismissLine(10400);
    }

    // ---------- reset: verification, distinct outcomes, follow-through ----------
    {
        ResetPawnWorld();
        std::error_code ec;
        // the readback verifier itself: every key must be FOUND at its reset value
        fs::remove("settings.txt", ec);
        Check(!PawnResetVerifySaved(), "reset verify: no file does not verify");
        FILE* f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\n", f); // pawnreset missing entirely
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a file MISSING pawnreset does not verify");
        f = fopen("settings.txt", "w");
        fputs("pawnfmt=3\npawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=0\npawnguidegfx=0\npawncoveredgfx=0\npawnlanghome=-1\npawnqualityowed=-1\nguideacc=0\n", f);
        fclose(f);
        Check(PawnResetVerifySaved(), "reset verify: the complete reset state verifies (all fourteen keys - separation section 8.2: pawnfmt first, the two Graphics keys, guideacc last; the marker stands at 3 since the expansion's Step 3)");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=0\n", f); // guideacc missing (Wave 2)
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a file MISSING guideacc does not verify - Reset covers the disposition too");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\nguideacc=0\n", f); // pawncovered missing (Wave 2 fix round, HOLD P2)
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a file MISSING pawncovered does not verify - Reset covers the covered record too");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=128\nguideacc=0\n", f); // pawncovered present but nonzero
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a NONZERO pawncovered does not verify");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=0\nguideacc=2\n", f); // guideacc present but nonzero
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a NONZERO guideacc does not verify");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\npawnreset=0\npawnstats=0\n", f); // pawnguide missing (Phase 3)
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a file MISSING pawnguide does not verify - Reset covers the new records");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=-1\npawntour=0\npawnbeat=0\npawnreset=0\n", f);
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a wrong value does not verify");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\n", f); // the file simply ends early
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a file that ends early does not verify");
        f = fopen("settings.txt", "w");
        fputs("pawnconsent=0\npawnenabled=1\npawndefer=0\npawnlang=-", f); // truncated mid-line, no newline
        fclose(f);
        Check(!PawnResetVerifySaved(), "reset verify: a file truncated mid-keys does not verify");
        fs::remove("settings.txt", ec);
        // the distinct outcomes: arm failure vs clear-save failure
        g_Pawn.consent = 1; g_Pawn.lang = 0;
        fs::create_directory(SettingsTmpPath(), ec);
        Check(PawnRequestReset() == PAWN_RESET_ARM_FAILED, "reset outcome: a failed arm reports the ARM outcome");
        Check(g_Pawn.consent == 1 && g_Pawn.resetArmed == 0, "reset outcome: after an arm failure, nothing changed");
        fs::remove_all(SettingsTmpPath(), ec);
        g_Pawn.resetArmed = 1;
        Check(SaveSettings(), "reset outcome: the armed flag saves");
        fs::create_directory(SettingsTmpPath(), ec);
        Check(PawnResetConsumeRun() == 1, "reset outcome: a failed clear save is its own outcome (save failure)");
        Check(g_Pawn.consent == 0 && g_Pawn.lang == -1, "reset outcome: the in-memory reset still ran");
        Check(FileContains("pawnreset=1"), "reset outcome: the armed flag remains in the file for startup recovery");
        fs::remove_all(SettingsTmpPath(), ec);
        // follow-through (round-3 semantics): a later ordinary save
        // retains the still-armed request - it neither completes the
        // reset nor erases it; the reset lands through the consume
        // path, and only then does the complete reset state verify
        Check(SaveSettings(), "reset follow-through: an ordinary save succeeds again");
        Check(FileContains("pawnreset=1"), "reset follow-through: the ordinary save retains the pending request");
        Check(PawnResetConsumeRun() == 0 && PawnResetVerifySaved(), "reset follow-through: the pending reset lands and the complete reset state verifies");
        // the readback after an ACTUAL Reset (Wave 2 fix round,
        // HOLD P2): the synthetic files above prove the verifier
        // judges a file correctly; this proves Reset WRITES the
        // two new keys at zero - nonzero covered/disposition
        // state goes in, the real consume path lands, and the
        // file Reset itself persisted is read back
        g_Pawn.covered = 9; g_Pawn.guideacc = 2; SaveSettings();
        Check(FileContains("pawncovered=9") && FileContains("guideacc=2"), "reset readback: setup - the file holds nonzero covered/disposition state before the reset");
        g_Pawn.resetArmed = 1; SaveSettings();
        Check(PawnResetConsumeRun() == 0, "reset readback: the armed reset lands through the real consume path");
        Check(FileContains("pawncovered=0") && FileContains("guideacc=0"), "reset readback: the file the Reset itself wrote holds pawncovered=0 and guideacc=0");
        Check(PawnResetVerifySaved(), "reset readback: the eleven-key verifier agrees with the file Reset wrote");
        // recovery after a verification failure, exercised
        // directly at the helper (ChatGPT round 2: no artificial
        // end-to-end corruption seam is required - what must be
        // proven is the recovery behaviour itself)
        g_Pawn = PawnState(); // as the consume run leaves him: reset state, flag consumed
        Check(PawnResetVerifyFailureRecovery() == 3 && g_Pawn.resetArmed == 1,
              "reset recovery: a verification failure re-arms the request and persists it");
        Check(FileContains("pawnreset=1"), "reset recovery: the re-armed flag is in the file - startup will retry");
        g_Pawn.resetArmed = 0;
        fs::create_directory(SettingsTmpPath(), ec);
        Check(PawnResetVerifyFailureRecovery() == 4 && g_Pawn.resetArmed == 1,
              "reset recovery: a failed re-arm save reports the uncertain outcome (the flag stays armed in memory)");
        fs::remove_all(SettingsTmpPath(), ec);
    }

    // ---------- GL state: selected invariants survive the pass ----------
    // Scope, stated precisely (ChatGPT round 2): these checks
    // verify the SELECTED GL state invariants the pass is
    // responsible for - viewport, scissor, texture enable +
    // binding, depth enable + func, lighting enable, blend
    // enable + func, current colour, matrix mode. They do not
    // compare every individual GL attribute, nor the projection
    // or modelview matrix contents.
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1;
        Check(PawnSpeak("poke_1", PRIO_POKE, 1000), "gl invariant: a line is up, so the bubble draws as well as the figure");
        // a deliberately unusual entry state
        GLuint texId = 0;
        glGenTextures(1, &texId);
        glBindTexture(GL_TEXTURE_2D, texId);
        glViewport(10, 20, 300, 200);
        glScissor(5, 6, 50, 60);
        glEnable(GL_SCISSOR_TEST);
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_DEPTH_TEST);
        glDepthFunc(GL_LEQUAL);
        glDisable(GL_LIGHTING);
        glEnable(GL_BLEND);
        glBlendFunc(GL_ONE, GL_ONE);
        glColor4f(0.2f, 0.3f, 0.4f, 0.5f);
        glMatrixMode(GL_PROJECTION);
        PawnDrawPass();
        GLint vp[4]; glGetIntegerv(GL_VIEWPORT, vp);
        Check(vp[0] == 10 && vp[1] == 20 && vp[2] == 300 && vp[3] == 200, "gl invariant: viewport restored");
        GLint sb[4]; glGetIntegerv(GL_SCISSOR_BOX, sb);
        Check(glIsEnabled(GL_SCISSOR_TEST) && sb[0] == 5 && sb[1] == 6 && sb[2] == 50 && sb[3] == 60, "gl invariant: scissor box + enable restored");
        GLint texb = 0; glGetIntegerv(GL_TEXTURE_BINDING_2D, &texb);
        Check(glIsEnabled(GL_TEXTURE_2D) && texb == (GLint)texId, "gl invariant: texture enable + binding restored");
        GLint df = 0; glGetIntegerv(GL_DEPTH_FUNC, &df);
        Check(glIsEnabled(GL_DEPTH_TEST) && df == GL_LEQUAL, "gl invariant: depth enable + func restored");
        Check(!glIsEnabled(GL_LIGHTING), "gl invariant: lighting enable restored (it was off)");
        GLint bs = 0, bd = 0; glGetIntegerv(GL_BLEND_SRC, &bs); glGetIntegerv(GL_BLEND_DST, &bd);
        Check(glIsEnabled(GL_BLEND) && bs == GL_ONE && bd == GL_ONE, "gl invariant: blend enable + func restored");
        GLfloat cc[4]; glGetFloatv(GL_CURRENT_COLOR, cc);
        Check(fabsf(cc[0] - 0.2f) < 0.01f && fabsf(cc[1] - 0.3f) < 0.01f && fabsf(cc[2] - 0.4f) < 0.01f && fabsf(cc[3] - 0.5f) < 0.01f,
              "gl invariant: current colour restored");
        GLint mm = 0; glGetIntegerv(GL_MATRIX_MODE, &mm);
        Check(mm == GL_PROJECTION, "gl invariant: matrix mode restored");
        // hand the context back in the menu's ordinary state
        glViewport(0, 0, winW, winH);
        glDisable(GL_SCISSOR_TEST);
        glBindTexture(GL_TEXTURE_2D, 0);
        glDeleteTextures(1, &texId);
        glDepthFunc(GL_LESS);
        glEnable(GL_LIGHTING);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(1, 1, 1, 1);
        glMatrixMode(GL_MODELVIEW);
        PawnDismissLine(1000);
    }

    // ---------- layout: his geometry vs every menu target ----------
    {
        auto overlap = [](float ax0, float ay0, float ax1, float ay1, float bx0, float by0, float bx1, float by1) {
            return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
        };
        const int sizes[3][2] = { {700, 700}, {1280, 720}, {1536, 864} };
        bool clear = true, mirrorOk = true;
        for (int si = 0; si < 3; si++) {
            int w = sizes[si][0], h = sizes[si][1];
            ShellLayout SL = ComputeShellLayout(w, h, 0);
            PawnLayout PL = ComputePawnLayout(w, h);
            float s = PL.s;
            // his two rects: the pawn cell and the bubble's maximum
            const float rects[2][4] = {
                { PL.cellX0, PL.cellY0, PL.cellX1, PL.cellY1 },
                { PL.bubX0, PL.bubY0, PL.bubX1, PL.bubY1 },
            };
            // every interactive target on the Main page
            float targets[12][4];
            int nt = 0;
            targets[nt][0] = SL.musX0 - 8 * s; targets[nt][1] = SL.musBot - 2 * s; targets[nt][2] = SL.musX1 + 8 * s; targets[nt][3] = SL.musTop + 4 * s; nt++; // the music switcher plate
            targets[nt][0] = SL.cardX[0]; targets[nt][1] = SL.cardBot; targets[nt][2] = SL.cardX[1] + 196 * s; targets[nt][3] = SL.cardTop; nt++; // the Look cards
            for (int stop = 1; stop < MAIN_STOPS; stop++) { // the menu rows' hit tiles (ShellStopAt's own geometry)
                targets[nt][0] = SL.px0 + 28 * s; targets[nt][1] = SL.rowBase[stop] + 6 * s - 18 * s;
                targets[nt][2] = SL.px1 - 28 * s; targets[nt][3] = SL.rowBase[stop] + 6 * s + 18 * s; nt++;
            }
            {   // the status/hint line and the version line (centred text, measured)
                const char* hint = "Arrows + Enter, or the mouse  -  M: music on/off";
                float hw = UITextWidth(hint, 12, 0);
                targets[nt][0] = w / 2.0f - hw / 2; targets[nt][1] = SL.hintBase; targets[nt][2] = w / 2.0f + hw / 2; targets[nt][3] = SL.hintBase + 12 * s; nt++;
                float vw2 = UITextWidth("Staunton " STAUNTON_VERSION, 12, 0);
                targets[nt][0] = w / 2.0f - vw2 / 2; targets[nt][1] = SL.verBase; targets[nt][2] = w / 2.0f + vw2 / 2; targets[nt][3] = SL.verBase + 12 * s; nt++;
            }
            for (int r = 0; r < 2; r++)
                for (int t = 0; t < nt; t++)
                    if (overlap(rects[r][0], rects[r][1], rects[r][2], rects[r][3], targets[t][0], targets[t][1], targets[t][2], targets[t][3])) {
                        clear = false;
                        printf("  overlap at %dx%d: pawn rect %d vs target %d [%.0f,%.0f]-[%.0f,%.0f]\n", w, h, r, t,
                               targets[t][0], targets[t][1], targets[t][2], targets[t][3]);
                    }
            // the bubble's left edge clears the switcher's real right edge
            if (!(PL.bubX0 > SL.musX1 + 8 * s)) mirrorOk = false;
            if (si == 0)
                printf("[pawn-layout] 700x700 measured: cell [%.0f,%.0f]-[%.0f,%.0f], bubble [%.0f,%.0f]-[%.0f,%.0f], music right edge %.0f, %d targets tested\n",
                       PL.cellX0, PL.cellY0, PL.cellX1, PL.cellY1, PL.bubX0, PL.bubY0, PL.bubX1, PL.bubY1, SL.musX1, nt);
        }
        Check(clear, "layout: the pawn footprint + bubble rectangle overlap NO interactive menu target (3 sizes)");
        Check(mirrorOk, "layout: the bubble clears the music switcher's real right edge at all sizes");
    }

    // ---------- feel: the figure stands beside the tail ----------
    {
        // The draw shifts the figure's viewport by
        // (PAWN_SIL_LEFT_S - PAWN_FIG_LEFT_S) inside the cell;
        // these are the placement relations that shift must
        // satisfy - the unshifted centre placement failed the
        // first by ~34 s-units at every size.
        const int sizes[3][2] = { {700, 700}, {1280, 720}, {1536, 864} };
        bool gapOk = true, insideOk = true, clearOk = true;
        for (int si = 0; si < 3; si++) {
            PawnLayout PL = ComputePawnLayout(sizes[si][0], sizes[si][1]);
            float s = PL.s;
            float tailTipX = PL.bubX1 + 12.0f * s;
            float figLeft = PL.cellX0 + PAWN_FIG_LEFT_S * s;
            float figRight = figLeft + (PAWN_SIL_RIGHT_S - PAWN_SIL_LEFT_S) * s;
            float gap = figLeft - tailTipX;
            if (gap < 2.0f * s || gap > 10.0f * s) gapOk = false; // immediately beside the tail, never on it
            if (figRight > PL.cellX1) insideOk = false;           // he stays inside his cell
            if (figLeft < PL.bubX1 + 14.0f * s) clearOk = false;  // and clear of the bubble plate
        }
        Check(gapOk, "feel: the figure's left edge stands 2-10 s-units right of the tail tip (3 sizes)");
        Check(insideOk, "feel: the shifted figure stays inside his cell (3 sizes)");
        Check(clearOk, "feel: the shifted figure stays clear of the bubble plate (3 sizes)");
    }

    // ---------- feel: chip labels centred in their pills ----------
    {
        const char* labels[6] = { "English", "Arabic", "Yes", "No", "Now", "Later" };
        const float ss[3] = { 1.0f, 1.2343f, 1.5429f };
        bool centred = true;
        for (int li = 0; li < 6; li++) {
            // the ink box PawnChipBaseline centres: the cap
            // height, plus the descender depth when the label
            // has a descender letter
            float capH = 0.5271f * 13.0f;
            bool desc = strpbrk(labels[li], "gjpqy") != nullptr;
            float descH = desc ? 0.1867f * 13.0f : 0.0f;
            for (int si = 0; si < 3; si++) {
                float s = ss[si];
                float cy0 = 8.0f * s;
                float base = PawnChipBaseline(cy0, s, labels[li]);
                float inkCentre = base + (capH - descH) * s * 0.5f;
                if (fabsf(inkCentre - (cy0 + 12.0f * s)) > 0.6f) centred = false;
            }
        }
        Check(centred, "feel: every chip label's ink box is centred in its pill (6 labels, 3 scales)");
        // the drawn chip rect is the measured label plus the two
        // equal pads - the horizontal centring invariant, read off
        // the real draw's own recorded rects
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        Tick(1000);
        DismissAndAdvance(1100); // at the language step, chips up
        DrawOnce();
        bool rectOk = g_ChipCount == 2;
        for (int i = 0; i < g_ChipCount && i < 2; i++) {
            float tw = UITextWidth(labels[i], 13, 0);
            if (fabsf((g_Chips[i].x1 - g_Chips[i].x0) - (tw + 22.0f)) > 0.75f) rectOk = false;
        }
        Check(rectOk, "feel: each drawn chip rect is its label's measured width plus the equal pads");
    }

    // ---------- no-repeat: a completed line is never re-delivered ----------
    {
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        g_BlipCount = 0;
        g_BlipSubmit = CountingBlipSubmit;
        Tick(1000); // greet_first starts
        Check(PawnFlowStep() == FLOW_GREET && strcmp(DlgId(), "greet_first") == 0, "norepeat: the greeting starts on the first visit");
        TickRange(1000, 6400, 40); // the typewriter runs to completion
        Check(g_Dlg.active && g_Dlg.complete, "norepeat: the greeting completes delivery");
        int blipsAtComplete = g_BlipCount;
        Check(blipsAtComplete > 0, "norepeat: the first delivery blipped (the counter is live)");
        // into Settings and straight back, with nothing new to say
        ui = UI_SETTINGS; Tick(7000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(7100);
        Check(g_Dlg.active && g_Dlg.complete && g_Dlg.revealed == g_Dlg.totalChars && strcmp(DlgId(), "greet_first") == 0,
              "norepeat: a completed line returns as a finished bubble, not a re-delivery");
        Check(g_BlipCount == blipsAtComplete, "norepeat: the return fires no new blips (no second delivery)");
        // and the restored line still dismisses and advances
        DismissAndAdvance(7200);
        Check(PawnFlowStep() == FLOW_LANGUAGE && strcmp(DlgId(), "greet_language") == 0, "norepeat: dismissal of the restored line advances the flow");
        g_BlipSubmit = PlaySfxGenerated;
    }

    // ---------- no-repeat: an interrupted line may still complete ----------
    {
        ResetPawnWorld();
        Tick(1000); // greet_first starts
        Tick(1000 + 5 * PAWN_TYPE_MS); // a few characters in
        Check(g_Dlg.active && !g_Dlg.complete && g_Dlg.revealed < g_Dlg.totalChars, "norepeat: the greeting is mid-delivery");
        ui = UI_SETTINGS; Tick(2000); // cut off mid-delivery
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(2100);
        Check(g_Dlg.active && !g_Dlg.complete && strcmp(DlgId(), "greet_first") == 0,
              "norepeat: a line cut mid-delivery is spoken again on return (interrupted, not completed)");
        TickRange(2100, 2100 + 240 * PAWN_TYPE_MS, 40);
        Check(g_Dlg.complete, "norepeat: the resumed line can complete");
    }

    // ---------- no-repeat: a dismissed choice question stays dismissed ----------
    {
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        Tick(1000); // greet_first starts
        TickRange(1000, 1000 + 240 * PAWN_TYPE_MS, 40);
        Check(g_Dlg.complete, "norepeat choice: the greeting completes");
        DismissAndAdvance(8300); // -> FLOW_LANGUAGE, greet_language up
        Check(PawnFlowStep() == FLOW_LANGUAGE && strcmp(DlgId(), "greet_language") == 0, "norepeat choice: the language question is up");
        TickRange(8400, 8400 + 240 * PAWN_TYPE_MS, 40);
        Check(g_Dlg.active && g_Dlg.complete, "norepeat choice: the language question completes delivery");
        // leave for Settings with the completed question undismissed, then return
        ui = UI_SETTINGS; Tick(16000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(16100);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "greet_language") == 0, "norepeat choice: the completed question returns as a finished bubble");
        Check(PawnChipsVisible(), "norepeat choice: the chips are live on the restored question");
        // dismiss the restored question: it must stay dismissed
        DismissViaClicks(); Tick(16200); Tick(16240);
        Check(!g_Dlg.active && PawnFlowStep() == FLOW_LANGUAGE, "norepeat choice: the dismissed language question stays dismissed (no resurrection)");
        Check(PawnChipsVisible(), "norepeat choice: the chips remain visible after the dismissal");
        // leave and return again: still no restoration
        ui = UI_SETTINGS; Tick(17000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(17100);
        Check(!g_Dlg.active && PawnChipsVisible(), "norepeat choice: leaving and returning does not restore the dismissed question");
        // and the chips still answer
        Check(ClickChip(0), "norepeat choice: the English chip still answers after all that");
        Check(g_Pawn.lang == 0 && PawnFlowStep() == FLOW_AFTER_PICK, "norepeat choice: the answer lands (English, flow advances)");
    }

    // ---------- no-repeat: the same for the opt-in question ----------
    {
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        Tick(1000);
        DismissAndAdvance(1100); // -> FLOW_LANGUAGE
        Check(ClickChip(0), "norepeat optin: English answers");
        Tick(1300); // greet_after_pick speaks
        DismissAndAdvance(1400); // -> FLOW_NAME_JOKE
        DismissAndAdvance(1500); // -> FLOW_OPTIN, optin_ask up
        Check(PawnFlowStep() == FLOW_OPTIN && strcmp(DlgId(), "optin_ask") == 0, "norepeat optin: the opt-in question is up");
        TickRange(1600, 1600 + 240 * PAWN_TYPE_MS, 40);
        Check(g_Dlg.active && g_Dlg.complete, "norepeat optin: the opt-in question completes delivery");
        ui = UI_SETTINGS; Tick(9000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(9100);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "optin_ask") == 0, "norepeat optin: the completed question returns as a finished bubble");
        Check(PawnChipsVisible(), "norepeat optin: the chips are live on the restored question");
        DismissViaClicks(); Tick(9200); Tick(9240);
        Check(!g_Dlg.active && PawnFlowStep() == FLOW_OPTIN, "norepeat optin: the dismissed opt-in question stays dismissed (no resurrection)");
        Check(PawnChipsVisible(), "norepeat optin: the chips remain visible after the dismissal");
        ui = UI_SETTINGS; Tick(10000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(10100);
        Check(!g_Dlg.active && PawnChipsVisible(), "norepeat optin: leaving and returning does not restore the dismissed question");
        Check(ClickChip(2), "norepeat optin: the Yes chip still answers after all that");
        Tick(10200);
        Check(g_Pawn.consent == 1 && PawnFlowStep() == FLOW_YES, "norepeat optin: the answer lands (Accepted, flow advances)");
    }

    // ---------- no-repeat: pokes rotate, never back-to-back ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; // Phase 2 fixture: an accepted player who has answered the tour question - with it pending, his question would (correctly) open before this chapter's own dialogue
        Tick(1000);
        const char* seen[7];
        bool spoke = true;
        for (int k = 0; k < 7; k++) {
            g_LastPokeMs = -100000; // the cooldown is not what this chapter tests
            if (!ClickPawn()) spoke = false;
            seen[k] = g_Dlg.line ? g_Dlg.line->id : "";
            DismissViaClicks();
        }
        bool noBackToBack = true, allThree = false;
        for (int k = 1; k < 7; k++) if (strcmp(seen[k], seen[k - 1]) == 0) noBackToBack = false;
        allThree = strcmp(seen[0], "poke_1") == 0 && strcmp(seen[1], "poke_2") == 0 && strcmp(seen[2], "poke_3") == 0;
        Check(spoke, "poke rotation: every click on the pawn speaks");
        Check(noBackToBack, "poke rotation: never the same poke line twice in a row (7 pokes)");
        Check(allThree, "poke rotation: the full poke set rotates");
    }

    // ================= Phase 2: the tour =================

    // ---------- defer: Now is crash-safe, beat 0 follows ----------
    {
        ResetPawnWorld();
        std::error_code ec; fs::remove("settings.txt", ec);
        Tick(1000);
        DismissAndAdvance(1100); // -> language
        Check(ClickChip(0), "tour now: English answers");
        Tick(1200);
        DismissAndAdvance(1300); // -> name joke
        DismissAndAdvance(1400); // -> opt-in
        Check(ClickChip(2), "tour now: Yes answers");
        Tick(1500);
        DismissAndAdvance(1600); // -> the defer question
        Check(PawnFlowStep() == FLOW_DEFER && PawnChipsVisible(), "tour now: the defer question is up");
        Check(ClickChip(4), "tour now: the Now chip is clickable");
        // the crash-safety contract: the FULL start record is
        // already on disk before defer_now is even spoken - a
        // close at any moment from here resumes at beat 0
        Check(g_Pawn.defer == 1 && g_Pawn.tour == 1 && PawnBeatCursor() == 0,
              "tour now: Now records defer answered + tour In progress + beat record at its start");
        Check(FileContains("pawndefer=1") && FileContains("pawntour=1") && FileContains("pawnbeat=0"),
              "tour now: the complete start record is persisted before the narration");
        Tick(1700); // defer_now speaks
        Check(PawnFlowStep() == FLOW_DEFER_NOW && strcmp(DlgId(), "defer_now") == 0, "tour now: defer_now follows the answer");
        Tick(1750);
        Check(strcmp(DlgId(), "defer_now") == 0 && PawnBeatCursor() == 0,
              "tour now: beat 0 is NOT offered until defer_now is dismissed");
        DismissViaClicks(); Tick(1800); Tick(1840);
        Check(PawnFlowStep() == FLOW_NONE && strcmp(DlgId(), "tut_start_game") == 0,
              "tour now: once defer_now is dismissed, the first beat is offered at the Main menu");
        DismissViaClicks(); Tick(1900);
        Check(PawnBeatCursor() == 0, "tour now: dismissing the beat's line does not complete the beat - the event does");
        PawnNoteGameStarted();
        Check(PawnBeatCursor() == 1 && FileContains("pawnbeat=1"), "tour now: starting a game completes beat 0, persisted");
    }

    // ---------- defer: asked at the next safe visit; off waits ----------
    {
        ResetPawnWorld();
        // a player who accepted under Phase 1: consent saved, the
        // question never asked (defer still pending)
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.lang = 0; g_Pawn.defer = 0;
        Tick(1000);
        Check(PawnFlowStep() == FLOW_DEFER && strcmp(DlgId(), "defer_ask") == 0,
              "defer entry: an already-accepted player is asked at the next safe Main visit");
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 0; g_Pawn.lang = 0; g_Pawn.defer = 0;
        Tick(1000);
        Check(PawnFlowStep() == FLOW_NONE && !g_Dlg.active, "defer entry: while he is switched off, the question waits");
    }

    // ---------- defer: a failed save rolls the whole answer back ----------
    {
        ResetPawnWorld();
        std::error_code ec;
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.lang = 0;
        PawnFlowSetStep(FLOW_DEFER);
        Tick(1000);
        Check(strcmp(DlgId(), "defer_ask") == 0 && PawnChipsVisible(), "defer fail: the question is up");
        fs::create_directory(SettingsTmpPath(), ec);
        Check(ClickChip(4), "defer fail: the Now chip still takes its click");
        Check(g_Pawn.defer == 0 && g_Pawn.tour == 0 && PawnBeatCursor() == 0 && PawnFlowStep() == FLOW_DEFER && PawnChipsVisible(),
              "defer fail: a failed Now save rolls back defer, tour AND beat - the question stays up");
        fs::remove_all(SettingsTmpPath(), ec);
        Check(ClickChip(5) && g_Pawn.defer == 1 && PawnFlowStep() == FLOW_DEFER_LATER,
              "defer fail: once saves work again, Later answers normally");
    }

    // ---------- Settings Start: no bypass around the question ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 0; g_Pawn.tour = 0;
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 0 && strstr(PawnStatusView(), "Main menu") != nullptr,
              "tour start: with the question unanswered, Start is unavailable - the row points at the Main menu");
        g_Pawn.consent = 2; g_Pawn.defer = 1;
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 0, "tour start: Declined keeps the row inert");
        g_Pawn.consent = 1; g_Pawn.defer = 1;
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 1 && PawnBeatCursor() == 0 && FileContains("pawntour=1"),
              "tour start: Start begins the tour at beat 0, persisted");
        Check(SettingsRowLabel(9) == "Guider's tour: Start" && PawnSettingsRowAdjustable(9),
              "tour start: an armed-but-unbegun tour still reads Start (owner's catch: Resume from the first second was a lie), and its arrows arm");
        g_Pawn.beat = 1; // the first beat is done: now there is something to resume
        Check(SettingsRowLabel(9) == "Guider's tour: Resume", "tour start: from beat 1 on, Resume is the honest word");
        g_Pawn.beat = 0;
        // the armed End action outranks the state word at BOTH
        // beats: the label names what Activate will do
        PawnSettingsRowAdjust(9, 1);
        Check(SettingsRowLabel(9) == "Guider's tour: End tour", "tour start: at beat 0 with End armed, the label says End tour - not Start");
        PawnSettingsRowAdjust(9, 1);
        Check(SettingsRowLabel(9) == "Guider's tour: Start", "tour start: disarmed again, beat 0 reads Start");
        g_Pawn.beat = 1;
        PawnSettingsRowAdjust(9, 1);
        Check(SettingsRowLabel(9) == "Guider's tour: End tour", "tour start: at beat 1 with End armed, the label says End tour");
        PawnSettingsRowAdjust(9, 1);
        Check(SettingsRowLabel(9) == "Guider's tour: Resume", "tour start: disarmed at beat 1, Resume returns");
        g_Pawn.beat = 0;
        PawnStatusDismiss();
    }

    // ---------- the packed beat record ----------
    {
        ResetPawnWorld();
        Check(PawnSettingsParse("pawnbeat=0") && PawnBeatCursor() == 0 && !PawnBeatFlag(PAWN_BEAT_FLAG_PROMO)
              && !PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && !PawnBeatFlag(PAWN_BEAT_FLAG_RESUME),
              "beat pack: a Phase 1 pawnbeat=0 decodes as cursor 0, no flags");
        g_Pawn.beat = PAWN_BEAT_FLAG_RESUME | PAWN_BEAT_FLAG_CHECK | PAWN_BEAT_FLAG_PROMO | 4;
        Check(PawnBeatCursor() == 4 && PawnBeatFlag(PAWN_BEAT_FLAG_PROMO) && PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && PawnBeatFlag(PAWN_BEAT_FLAG_RESUME),
              "beat pack: cursor and all three one-shot flags decode independently");
        Check(SaveSettings() && FileContains("pawnbeat=1796"), "beat pack: the packed value persists verbatim (1024+512+256+4)");
        g_Pawn.beat = 0;
        LoadSettings();
        Check(PawnBeatCursor() == 4 && PawnBeatFlag(PAWN_BEAT_FLAG_RESUME), "beat pack: the round-trip restores cursor and flags");
        g_Pawn.beat = PAWN_BEAT_FLAG_DONE | 5;
        Check(PawnBeatCursor() == 5 && PawnBeatFlag(PAWN_BEAT_FLAG_DONE) && !PawnBeatFlag(PAWN_BEAT_FLAG_PROMO),
              "beat pack: the tut_done flag (bit 11) decodes independently of the cursor and the other flags");
        Check(SaveSettings() && FileContains("pawnbeat=2053"), "beat pack: the tut_done flag persists verbatim (2048+5)");
    }

    // ---------- the strict in-game gate: all seven conditions ----------
    {
        TourFixture(1);
        ui = UI_GAME;
        Check(PawnTourGate(), "gate: consent + enabled + tour + game page + unpaused + live + not reviewing = he is there");
        paused = true; Check(!PawnTourGate(), "gate: paused closes it"); paused = false;
        gameOver = true; Check(!PawnTourGate(), "gate: game over closes it"); gameOver = false;
        reviewing = true; Check(!PawnTourGate(), "gate: reviewing closes it"); reviewing = false;
        g_Pawn.tour = 2; Check(!PawnTourGate(), "gate: a completed tour closes it"); g_Pawn.tour = 1;
        g_Pawn.enabled = 0; Check(!PawnTourGate(), "gate: switched off closes it"); g_Pawn.enabled = 1;
        g_Pawn.consent = 2; Check(!PawnTourGate(), "gate: Declined closes it"); g_Pawn.consent = 1;
        ui = UI_MENU; Check(!PawnTourGate(), "gate: the menus are not the game page");
    }

    // ---------- the beat walk, seam by seam ----------
    {
        TourFixture(0);
        ui = UI_GAME;
        Tick(1000);
        Check(PawnBeatCursor() == 0 && !g_Dlg.active,
              "beat 0: in a game with no StartGame note, nothing completes it and its menu line is not offered (the loaded-game exclusion)");
        PawnNoteGameStarted();
        Check(PawnBeatCursor() == 1, "beat 0: the StartGame note completes it");
        Tick(1100);
        Check(strcmp(DlgId(), "tut_first_move") == 0, "beat 1: its line is offered in the tour game");
        PawnNoteMove(PAWN_SRC_SYSTEM, false, false);
        Check(PawnBeatCursor() == 1, "beat 1: an AI (system) move never completes it");
        PawnNoteMove(PAWN_SRC_PLAYER, false, false);
        Check(PawnBeatCursor() == 2 && FileContains("pawnbeat=2"), "beat 1: the player's first live move completes it, persisted");
        DismissViaClicks(); // the completed beat's line dismisses normally - only an OWED instruction refuses dismissal (the nudge chapters below)
        // beat 2: the accident (music playing -> he mutes it)
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(1200);
        Check(g_ToggleCalls == 1 && !musicOn && strcmp(DlgId(), "tut_mute_accident") == 0,
              "beat 2: the offer performs the accident first (his toggle, Tutorial) and the line describes the muted state");
        ui = UI_MENU; // no tick: the note alone is under test
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        Check(PawnBeatCursor() == 2, "beat 2: a MENU toggle never completes it");
        ui = UI_GAME;
        PawnNoteMusicToggled(PAWN_SRC_TUTORIAL);
        Check(PawnBeatCursor() == 2, "beat 2: a non-player toggle never completes it");
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        Check(PawnBeatCursor() == 3, "beat 2: the player's in-game toggle back completes it");
        DismissViaClicks(); // the accident line is still up - the completion line delivers once it is dismissed
        Tick(1300);
        Check(strcmp(DlgId(), "tut_unmute") == 0, "beat 2: the completion line follows (he muted, so unmuting is the fix)");
        DismissViaClicks();
        // beat 3: the scene key
        Tick(1400);
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "beat 3: its line is offered");
        ui = UI_MENU;
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 3, "beat 3: a scene note outside the game page does not count (review-mode B never reaches the note)");
        ui = UI_GAME;
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 4, "beat 3: the in-game scene change completes it");
        DismissViaClicks();
        // his comment on the new room comes before the next lesson
        Tick(1500);
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "beat 3: his comment on the new room follows the keypress (the every-key ruling)");
        DismissViaClicks();
        // beat 4: only a DISPLAYED hint completes it
        Tick(1550);
        Check(strcmp(DlgId(), "tut_hint") == 0, "beat 4: its line is offered");
        TickRange(1600, 3000, 100);
        Check(PawnBeatCursor() == 4, "beat 4: time and keypresses alone never complete it - only the displayed-hint note does");
        gameOver = true;
        PawnNoteHintDisplayed();
        Check(PawnBeatCursor() == 4, "beat 4: a hint note on a finished game does not complete it");
        gameOver = false;
        PawnNoteHintDisplayed();
        Check(PawnBeatCursor() == 5 && g_Pawn.beat == 773 && FileContains("pawnbeat=773") && FileContains("pawntour=1"),
              "completion: the hint note runs steps 1-2 as one saved transaction (cursor 5, floating beats retired, tour still In progress)");
        DismissViaClicks(); // the hint instruction, its beat complete, dismisses normally
        Tick(3100);
        Check(strcmp(DlgId(), "tut_hint_done") == 0, "completion: his comment on the hint is spoken before the farewell (the every-key ruling)");
        DismissViaClicks();
        Tick(3150);
        Check(strcmp(DlgId(), "tut_done") == 0 && FileContains("pawntour=1"),
              "completion: tut_done is delivered (step 3) and the tour is STILL not Completed before its dismissal");
        DismissViaClicks(); Tick(3200);
        Check(g_Pawn.tour == 2 && FileContains("pawntour=2") && !PawnTourGate(),
              "completion: dismissing tut_done records Completed (step 4) and his in-game presence ends");
        Check((g_Pawn.beat & (1 << 15)) != 0 && PawnTourNaturalEver(),
              "completion: the same transaction sets the natural_ever history bit (Phase 3)");
    }

    // ---------- the DoMove seam: check is read off the right king ----------
    {
        // a bare board through the REAL DoMove: White Ke1 Qd1,
        // Black Ke8, White to move. The seam's check fact must
        // describe the OPPONENT's king after the move - testing
        // the mover's own king would leave tut_check un-fireable
        bool prevAnim = settings.anim; int prevSfx = settings.sfxVol;
        auto bareBoard = [&]() {
            memset(state.b, 0, sizeof(state.b));
            state.b[4] = -KING; state.b[59] = QUEEN; state.b[60] = KING; // e8, d1, e1 (index = rank-from-8 * 8 + file)
            state.wt = true; state.castling = 0; state.ep = -1; state.half = 0; state.wc = state.bc = 0;
            gameOver = false; aiEnabled = false; clocksOn = false; settings.anim = false; settings.sfxVol = 0;
        };
        bareBoard();
        Move checkMove{}, quietMove{};
        bool haveCheck = false, haveQuiet = false;
        for (const Move& m : LegalMoves(state, true)) {
            GameState s2 = state; Apply(s2, m);
            if (InCheck(s2, false)) { checkMove = m; haveCheck = true; }
            else if (!haveQuiet) { quietMove = m; haveQuiet = true; }
        }
        Check(haveCheck && haveQuiet, "domove seam: the fixture position offers both a checking and a quiet legal move");
        TourFixture(3); ui = UI_GAME; PawnNoteGameStarted(); bareBoard();
        DoMove(checkMove, false, PAWN_SRC_PLAYER);
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && (g_TourOwedMask & PAWN_BEAT_FLAG_CHECK) && g_TourOneShotCount == 1 && g_TourOneShotQueue[0] && strcmp(g_TourOneShotQueue[0], "tut_check") == 0,
              "domove seam v1.97: a real checking move through DoMove QUEUES tut_check in the one-shot FIFO (owed mask set, persisted heard-bit still unset - section 4.2)");
        Tick(1000);
        Check(strcmp(DlgId(), "tut_check") == 0 && PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && g_TourOneShotCount == 0 && !(g_TourOwedMask & PAWN_BEAT_FLAG_CHECK), "domove seam v1.97: the check line presents in the tour game and its heard-bit sets AT PRESENTATION");
        DismissViaClicks();
        TourFixture(3); ui = UI_GAME; PawnNoteGameStarted(); bareBoard();
        DoMove(quietMove, false, PAWN_SRC_PLAYER);
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && g_TourOneShotCount == 0 && g_TourOwedMask == 0,
              "domove seam: a quiet move through DoMove fires nothing");
        TourFixture(3); ui = UI_GAME; PawnNoteGameStarted(); bareBoard();
        DoMove(checkMove, false, PAWN_SRC_SYSTEM);
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && g_TourOneShotCount == 0 && g_TourOwedMask == 0,
              "domove seam: the same checking move as an AI (system) move never fires the player's line");
        settings.anim = prevAnim; settings.sfxVol = prevSfx;
    }

    // ---------- the accident, inverted; and the device refusal ----------
    {
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = false; g_ToggleCalls = 0; // the player had muted it themselves
        Tick(1000);
        Check(g_ToggleCalls == 1 && musicOn && strcmp(DlgId(), "tut_mute_accident_on") == 0,
              "accident on: already muted, so he UNMUTES it - and the inverted line says so");
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        Check(PawnBeatCursor() == 3, "accident on: the player's toggle back (muting it again) completes the beat");
        DismissViaClicks();
        Tick(1100);
        Check(strcmp(DlgId(), "tut_remute") == 0, "accident on: the remute completion line follows");
        // the refusal: a dead device skips the beat entirely
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = RefusingTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(1000);
        Check(g_ToggleCalls == 1 && musicOn && PawnBeatCursor() == 3 && !g_Dlg.active && FileContains("pawnbeat=3"),
              "accident refusal: the toggle is refused, the beat is skipped silently, the tour advances");
    }

    // ---------- Batch 5A L13: silence abandons the accident, never the player's music state ----------
    {
        // Direction 1: he mutes playing music; silence leaves it muted.
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(1000);
        Check(g_ToggleCalls == 1 && !musicOn && g_AccidentOut && g_AccidentMuted && strcmp(DlgId(), "tut_mute_accident") == 0,
              "5A L13: setup - the accident mutes the music and stands outstanding");
        ui = UI_SETTINGS;
        PawnSettingsRowAdjust(7, 1); // switch him off: PawnSilence abandons the accident
        Check(g_Pawn.enabled == 0 && !musicOn && g_ToggleCalls == 1 && !g_AccidentOut && PawnBeatCursor() == 2 && PawnTourPayoffOwed() == nullptr,
              "5A L13: silence abandons the outstanding accident without toggling the player's muted music back on");
        Tick(1050);
        Check(!musicOn && g_ToggleCalls == 1 && !g_Dlg.active,
              "5A L13: while switched off, no delayed toggle or accident line appears");
        PawnSettingsRowAdjust(7, 1); // switch him back on
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1100);
        Check(g_Pawn.enabled == 1 && g_ToggleCalls == 2 && musicOn && g_AccidentOut && !g_AccidentMuted && strcmp(DlgId(), "tut_mute_accident_on") == 0,
              "5A L13: on return he performs a FRESH accident against the then-current muted state (unmuting it)");
        PawnNoteMusicToggled(PAWN_SRC_PLAYER); // the player toggles back: the ordinary payoff path
        Check(PawnBeatCursor() == 3, "5A L13: the fresh accident completes through the unchanged payoff path");
        DismissViaClicks();
        Tick(1200);
        Check(strcmp(DlgId(), "tut_remute") == 0,
              "5A L13: the fresh accident's remute payoff line follows unchanged");

        // Direction 2: he unmutes muted music; silence leaves it playing.
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = false; g_ToggleCalls = 0;
        Tick(2000);
        Check(g_ToggleCalls == 1 && musicOn && g_AccidentOut && !g_AccidentMuted && strcmp(DlgId(), "tut_mute_accident_on") == 0,
              "5A L13 inverted: setup - the accident unmutes the music and stands outstanding");
        ui = UI_SETTINGS;
        PawnSettingsRowAdjust(7, 1);
        Check(g_Pawn.enabled == 0 && musicOn && g_ToggleCalls == 1 && !g_AccidentOut && PawnBeatCursor() == 2,
              "5A L13 inverted: silence leaves the player's playing music playing");
        PawnSettingsRowAdjust(7, 1);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(2100);
        Check(g_ToggleCalls == 2 && !musicOn && g_AccidentOut && g_AccidentMuted && strcmp(DlgId(), "tut_mute_accident") == 0,
              "5A L13 inverted: on return a fresh accident mutes it again");
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        DismissViaClicks();
        Tick(2200);
        Check(PawnBeatCursor() == 3 && strcmp(DlgId(), "tut_unmute") == 0,
              "5A L13 inverted: the unmute payoff path is unchanged");
    }

    // ---------- Batch 5A L12: GGX generation writes only its named path ----------
    {
        std::error_code ec;
        fs::remove_all("ggx_test_scratch", ec);
        fs::create_directories("ggx_test_scratch/textures", ec);
        auto writeBytes = [](const char* path, const vector<unsigned char>& bytes) {
            FILE* f = fopen(path, "wb");
            if (!f) return false;
            bool ok = bytes.empty() || fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
            if (fclose(f) != 0) ok = false;
            return ok;
        };
        auto readBytes = [](const char* path, vector<unsigned char>& bytes) {
            FILE* f = fopen(path, "rb");
            if (!f) return false;
            bytes.clear();
            unsigned char buf[4096];
            size_t n = 0;
            while ((n = fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
            bool ok = ferror(f) == 0;
            if (fclose(f) != 0) ok = false;
            return ok;
        };
        auto hasTmpResidue = []() {
            std::error_code iec;
            for (const auto& e : fs::recursive_directory_iterator("ggx_test_scratch", iec))
                if (e.path().filename().string().find(".tmp") != string::npos) return true;
            return false;
        };
        const vector<unsigned char> shippedSentinel = { 's', 'h', 'i', 'p', 'p', 'e', 'd' };
        const vector<unsigned char> targetSentinel = { 'o', 'l', 'd' };
        vector<unsigned char> got;
        Check(writeBytes("ggx_test_scratch/textures/env_prefiltered.bmp", shippedSentinel)
              && writeBytes("ggx_test_scratch/custom.bmp", targetSentinel),
              "5A L12 GGX: shipped-asset and target sentinels written");
        vector<vector<unsigned char> > out(2);
        out[0].assign((size_t)128 * 64 * 3, 17);
        out[1].assign((size_t)64 * 32 * 3, 29);
        vector<unsigned char> irr((size_t)128 * 64 * 3, 41);
        Check(!RichWriteEnvAsset("", out, irr, 128, 64, 2, 12345)
              && readBytes("ggx_test_scratch/textures/env_prefiltered.bmp", got) && got == shippedSentinel,
              "5A L12 GGX: an empty output path refuses and never falls back to the shipped asset");
        vector<vector<unsigned char> > shortOut(1);
        shortOut[0] = out[0];
        Check(!RichWriteEnvAsset("ggx_test_scratch/custom.bmp", shortOut, irr, 128, 64, 2, 12345)
              && readBytes("ggx_test_scratch/custom.bmp", got) && got == targetSentinel,
              "5A L12 GGX: invalid generation data refuses before touching the existing target");
        Check(RichWriteEnvAsset("ggx_test_scratch/custom.bmp", out, irr, 128, 64, 2, 12345)
              && readBytes("ggx_test_scratch/custom.bmp", got) && got.size() == 54 + (size_t)384 * 161 && got[0] == 'B' && got[1] == 'M',
              "5A L12 GGX: a named path receives the complete generated BMP");
        Check(readBytes("ggx_test_scratch/textures/env_prefiltered.bmp", got) && got == shippedSentinel,
              "5A L12 GGX: writing elsewhere leaves the shipped asset byte-identical");
        Check(!RichWriteEnvAsset("ggx_test_scratch/missing/custom.bmp", out, irr, 128, 64, 2, 12345)
              && !fs::exists("ggx_test_scratch/missing/custom.bmp"),
              "5A L12 GGX: an unwritable named path fails without creating a target");
        fs::create_directories("ggx_test_scratch/dir.bmp", ec);
        Check(!RichWriteEnvAsset("ggx_test_scratch/dir.bmp", out, irr, 128, 64, 2, 12345)
              && fs::is_directory("ggx_test_scratch/dir.bmp"),
              "5A L12 GGX: a directory target fails and survives");
        Check(!hasTmpResidue(), "5A L12 GGX: success and failure both leave no temp residue");
    }

    // ---------- the floating beats ----------
    {
        TourFixture(3);
        ui = UI_GAME;
        PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_SYSTEM, true, true);
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_PROMO) && !PawnBeatFlag(PAWN_BEAT_FLAG_CHECK),
              "floating: AI moves never fire them (flags stay clear)");
        Tick(1000); // tut_scene_key offers
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "floating: the core line is up");
        PawnNoteMove(PAWN_SRC_PLAYER, false, true); // check given WHILE the core line delivers
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && (g_TourOwedMask & PAWN_BEAT_FLAG_CHECK) && g_TourOneShotCount == 1 && strcmp(g_TourOneShotQueue[0], "tut_check") == 0, "floating v1.97: a check during a core line is QUEUED, not consumed - owed mask set, heard-bit unset until presentation (section 4.2)");
        PawnNoteSceneChanged(); // finish the core beat its instruction asked for (an owed instruction cannot be clicked away)
        DismissViaClicks(); // the completed instruction dismisses
        Tick(1100);
        Check(strcmp(DlgId(), "tut_check") == 0 && PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && g_TourOneShotCount == 0, "floating v1.97: the QUEUE HEAD presents before the room comment (section 4.2.3 order) - and only at presentation does its heard-bit set");
        DismissViaClicks();
        Tick(1200);
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "floating v1.97: the room comment follows the queued one-shot");
        DismissViaClicks();
        Tick(1250);
        Check(strcmp(DlgId(), "tut_hint") == 0, "floating v1.97: after the room comment, the next lesson follows");
        // a promotion on a free stage: a tour game whose core
        // has not started (a loaded game) offers nothing in-game,
        // so the stage is his alone
        TourFixture(0);
        ui = UI_GAME;
        PawnNoteMove(PAWN_SRC_PLAYER, true, false);
        Tick(2100);
        Check(strcmp(DlgId(), "tut_promotion") == 0, "floating: a promotion on a free stage fires its line");
        DismissViaClicks();
        PawnNoteMove(PAWN_SRC_PLAYER, true, false);
        Tick(2200);
        Check(!g_Dlg.active, "floating: each fires once ever - the second promotion is silent");
        // retirement at core completion
        TourFixture(4);
        ui = UI_GAME;
        PawnNoteHintDisplayed();
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_PROMO) && PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && g_TourOneShotCount == 0 && g_TourOwedMask == 0,
              "floating: completing the core retires both - later events cannot fire them");
    }

    // ---------- the accident's payoff: protected, in its own slot ----------
    {
        // (a) a floating line already holds the one-shot slot
        // when the player toggles back: the payoff is recorded
        // anyway, and presents FIRST
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true;
        Tick(1000); // the accident is performed, its line is up
        // free the stage without completing the beat: poke him -
        // the nudge speaks, and between its dismissal and the
        // accident line's return the stage is empty
        ClickPawnGame(); // complete the reveal
        ClickPawnGame(); // the poke: the nudge is owed
        Tick(1100);
        Check(strcmp(DlgId(), "tut_nudge_unmute") == 0, "payoff: setup - the poke earns the nudge first");
        DismissViaClicks(); // the nudge dismisses; the stage is free until the next tick
        PawnNoteMove(PAWN_SRC_PLAYER, true, false); // a promotion lands in that window: it queues as a one-shot
        Check(g_TourOneShotCount == 1 && g_TourOneShotQueue[0] && strcmp(g_TourOneShotQueue[0], "tut_promotion") == 0 && !PawnBeatFlag(PAWN_BEAT_FLAG_PROMO),
              "payoff: setup v1.97 - the promotion is queued in the one-shot FIFO, its heard-bit unset");
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        Check(PawnBeatCursor() == 3 && g_TourPayoffLine && strcmp(g_TourPayoffLine, "tut_unmute") == 0,
              "payoff: the beat completes and its payoff is recorded in its own slot, not dropped behind the floating line");
        Tick(1200);
        Check(strcmp(DlgId(), "tut_promotion") == 0 && PawnBeatFlag(PAWN_BEAT_FLAG_PROMO), "payoff v1.97: the QUEUE HEAD presents before the payoff (section 4.2.3 order: one-shot queue, then payoff, then tut_done)");
        DismissViaClicks(); Tick(1300);
        Check(strcmp(DlgId(), "tut_unmute") == 0, "payoff v1.97: the payoff follows the queued one-shot");
        DismissViaClicks();
        // (b) the player leaves the game before the payoff is
        // presented: a floating line would die at the departure;
        // the payoff is owed and survives it
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true;
        Tick(2000); // the accident line is up
        PawnNoteMusicToggled(PAWN_SRC_PLAYER); // the player toggles back while the line is still on screen
        Check(PawnBeatCursor() == 3 && g_TourPayoffLine != nullptr, "payoff: owed while its predecessor is still on screen");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(2100); // the departure
        Check(g_TourPayoffLine != nullptr, "payoff: the departure does NOT drop it");
        PawnNoteGameStarted();
        ui = UI_GAME; Tick(2200);
        Check(strcmp(DlgId(), "tut_resume") == 0, "payoff: the return is acknowledged first (the resume debt)");
        DismissViaClicks(); Tick(2300);
        Check(strcmp(DlgId(), "tut_unmute") == 0, "payoff: then the owed payoff presents in the new tour game");
        DismissViaClicks();
    }

    // ---------- the payoff across a restart: owed, seen, settled ----------
    {
        // the completion transaction rolls back whole on a failed save
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true;
        Tick(1000);
        std::error_code ec;
        fs::create_directory(SettingsTmpPath(), ec);
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        Check(PawnBeatCursor() == 2 && g_AccidentOut && g_TourPayoffLine == nullptr,
              "payoff persist: a failed completion save rolls the whole record back - the accident stays outstanding");
        fs::remove_all(SettingsTmpPath(), ec);
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        Check(PawnBeatCursor() == 3 && FileContains("pawnbeat=4099"),
              "payoff persist: the next in-game toggle retries and lands the transaction (cursor 3 + the owed flag, one save)");
        // the process dies here, before the payoff is presented:
        // a fresh runtime must reconstitute it from the file alone
        ResetPawnWorld();
        LoadSettings();
        Check(g_TourPayoffLine == nullptr && PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF) && PawnTourPayoffOwed() && strcmp(PawnTourPayoffOwed(), "tut_unmute") == 0,
              "payoff persist: the record alone reconstitutes the owed payoff, direction included");
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1100);
        Check(strcmp(DlgId(), "tut_unmute") == 0 && !g_Dlg.complete,
              "payoff persist: the owed payoff is delivered fresh in the next session's tour game");
        Check(FileContains("pawnbeat=20483"),
              "payoff persist: its presentation marker was saved before the delivery (4099 + 16384)");
        // the process dies DURING the payoff
        ResetPawnWorld();
        LoadSettings();
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1200);
        Check(strcmp(DlgId(), "tut_unmute") == 0 && g_Dlg.complete && g_Dlg.revealed == g_Dlg.totalChars,
              "payoff persist: an interrupted payoff returns as a finished bubble, never a second delivery");
        DismissViaClicks(); Tick(1300);
        Check(FileContains("pawnbeat=3") && !PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF),
              "payoff persist: its dismissal settles the record - cursor 3, nothing owed");
    }

    // ---------- switching off settles the payoff debt, on disk ----------
    {
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true;
        Tick(1000);
        PawnNoteMusicToggled(PAWN_SRC_PLAYER); // a payoff is now owed, and persisted
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF) && FileContains("pawnbeat=4099"),
              "off persist: setup - a payoff is owed and on disk");
        ui = UI_SETTINGS;
        PawnSettingsRowAdjust(7, 1); // switch him off
        Check(g_Pawn.enabled == 0 && !PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF) && FileContains("pawnbeat=3"),
              "off persist: the off transaction itself clears the payoff bits in the saved record");
        ResetPawnWorld(); // a fresh process reads the file
        LoadSettings();
        Check(g_Pawn.enabled == 0 && PawnTourPayoffOwed() == nullptr,
              "off persist: the reloaded record owes nothing");
        ui = UI_SETTINGS;
        PawnSettingsRowAdjust(7, 1); // switch him back on
        Check(g_Pawn.enabled == 1, "off persist: he re-enables cleanly");
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1100);
        Check(strcmp(DlgId(), "tut_scene_key") == 0,
              "off persist: the abandoned payoff does not return - the tour simply offers its pending beat");
    }

    // ---------- the refusal, with a failing save behind it ----------
    {
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = RefusingTourToggle; musicOn = true;
        std::error_code ec;
        fs::create_directory(SettingsTmpPath(), ec); // every save now fails
        Tick(1000);
        Check(PawnBeatCursor() == 3 && !FileContains("pawnbeat=3"),
              "refusal+savefail: the skip advances in memory even though its save failed (no player event could retry the beat)");
        fs::remove_all(SettingsTmpPath(), ec);
        PawnNoteSceneChanged(); // the next state-changing note saves the record as it stands
        Check(FileContains("pawnbeat=4"), "refusal+savefail: the next successful save persists the record, skipped-to cursor included");
    }

    // ---------- poking an owed instruction: the nudge, never a dismissal ----------
    {
        // (owner's playtest ruling, 2 Dec) a beat line whose
        // action is still owed cannot be clicked away: the
        // poke completes a typing line, then earns the nudge -
        // he comments, repeats the key, and the instruction
        // returns when the nudge is dismissed
        TourFixture(3);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000);
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "nudge: beat 3's instruction is up");
        ClickPawnGame(); // still typing: the click completes the reveal, the line stays
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "tut_scene_key") == 0,
              "nudge: a click on a typing instruction completes it, never dismisses it");
        ClickPawnGame(); // the poke itself
        Check(!g_Dlg.active, "nudge: the poke takes the instruction down - for the nudge, not for good");
        Tick(1300);
        Check(strcmp(DlgId(), "tut_nudge_scene") == 0, "nudge: he comments and repeats the key (B)");
        DismissViaClicks();
        Tick(1400);
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "nudge: dismissing the nudge brings the instruction back");
        // acting while the nudge is up still lands: poke again,
        // then press the key behind his comment
        ClickPawnGame(); // the re-offered line is typing again: the click completes it
        ClickPawnGame(); // the poke: the nudge returns
        Tick(1700);
        Check(strcmp(DlgId(), "tut_nudge_scene") == 0, "nudge: a second poke earns the nudge again");
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 4, "nudge: the keypress lands even while he is mid-comment");
        Tick(1800); // no click: the fulfilled nudge retires itself and the tour carries on
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "nudge: after the nudge, his room comment - not the old instruction - is what follows");
        DismissViaClicks();
        Tick(1900);
        Check(strcmp(DlgId(), "tut_hint") == 0, "nudge: and then the tour carries on to the next key");
    }

    // ---------- the move beat nudges too ----------
    {
        TourFixture(1);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000);
        Check(strcmp(DlgId(), "tut_first_move") == 0, "nudge: beat 1's instruction is up");
        ClickPawnGame();
        ClickPawnGame();
        Tick(1300);
        Check(strcmp(DlgId(), "tut_nudge_move") == 0, "nudge: poking him at the move beat repeats the assignment, not a key");
        DismissViaClicks();
        Tick(1400);
        Check(strcmp(DlgId(), "tut_first_move") == 0, "nudge: the move instruction returns after its nudge");
    }

    // ---------- the nudge follows the accident's direction ----------
    {
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(1000); // the accident: he mutes, his line is up
        Check(strcmp(DlgId(), "tut_mute_accident") == 0, "nudge: the accident line is up (he muted)");
        ClickPawnGame(); // complete the reveal
        ClickPawnGame(); // the poke
        Tick(1300);
        Check(strcmp(DlgId(), "tut_nudge_unmute") == 0, "nudge: he muted it, so the nudge repeats M as the way back to music");
        DismissViaClicks();
        Tick(1400);
        Check(strcmp(DlgId(), "tut_mute_accident") == 0, "nudge: the accident line itself returns after the nudge");
        Check(g_ToggleCalls == 1, "nudge: the re-offer never re-performs the accident");
        // the inverted accident nudges the other way
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        musicOn = false;
        Tick(2000);
        Check(strcmp(DlgId(), "tut_mute_accident_on") == 0, "nudge: the inverted accident line is up (he unmuted)");
        ClickPawnGame();
        ClickPawnGame();
        Tick(2300);
        Check(strcmp(DlgId(), "tut_nudge_mute") == 0, "nudge: he unmuted it, so the nudge repeats M as the way back to quiet");
    }

    // ---------- completion-slot collisions: comments that overlap in one session ----------
    {
        // (review regressions, v1.93.1) the payoff slot holds
        // ONE pending comment; a comment on stage has already
        // consumed it. Dismissing the staged line must never
        // erase a comment that arrived while it was showing,
        // and the persisted music payoff outranks the slot
        // (a) H lands while the scene comment is showing
        TourFixture(3);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000); // tut_scene_key
        PawnNoteSceneChanged(); // beat 3 completes; the comment is owed
        DismissViaClicks(); // the completed instruction dismisses
        Tick(1100);
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "collide: the scene comment is on stage");
        PawnNoteHintDisplayed(); // H lands behind his comment: beat 4 completes, the hint comment is owed
        Check(PawnBeatCursor() == 5 && g_TourPayoffLine && strcmp(g_TourPayoffLine, "tut_hint_done") == 0,
              "collide: the hint comment waits in the slot while the scene comment shows");
        DismissViaClicks(); // dismiss the SCENE comment
        Tick(1200);
        Check(strcmp(DlgId(), "tut_hint_done") == 0, "collide: dismissing the older comment does not erase the newer one");
        DismissViaClicks();
        Tick(1300);
        Check(strcmp(DlgId(), "tut_done") == 0, "collide: the farewell follows both comments, in order");
        DismissViaClicks(); Tick(1400);
        Check(g_Pawn.tour == 2, "collide: the tour completes after the full sequence");
        // (b) B lands while the music payoff is showing
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(2000); // the accident
        PawnNoteMusicToggled(PAWN_SRC_PLAYER); // the payoff is owed
        DismissViaClicks(); // the completed accident line dismisses
        Tick(2100);
        Check(strcmp(DlgId(), "tut_unmute") == 0, "collide: the music payoff is on stage");
        PawnNoteSceneChanged(); // B lands behind it: beat 3 completes, the scene comment is owed
        Check(PawnBeatCursor() == 4 && g_TourPayoffLine && strcmp(g_TourPayoffLine, "tut_scene_done") == 0,
              "collide: the scene comment waits in the slot while the payoff shows");
        DismissViaClicks(); // dismiss the music payoff - its record settles on the next tick
        Tick(2200);
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF) && strcmp(DlgId(), "tut_scene_done") == 0,
              "collide: settling the payoff leaves the waiting scene comment untouched - it presents next");
        DismissViaClicks();
        Tick(2300);
        Check(strcmp(DlgId(), "tut_hint") == 0, "collide: and the tour carries on");
        // (c) a restart owes the music payoff with an empty
        // runtime slot; B lands before the service presents it
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(3000);
        PawnNoteMusicToggled(PAWN_SRC_PLAYER); // pawnbeat=4099 on disk
        Check(FileContains("pawnbeat=4099"), "collide: setup - the owed payoff is persisted");
        ResetPawnWorld();
        LoadSettings(); // the fresh runtime: the record owes, the slot is empty
        ui = UI_GAME;
        PawnNoteGameStarted();
        PawnNoteSceneChanged(); // B in the first frame: the scene comment parks in the slot
        Check(PawnBeatCursor() == 4 && g_TourPayoffLine && strcmp(g_TourPayoffLine, "tut_scene_done") == 0,
              "collide: the scene comment is parked, the record still owes the music payoff");
        Tick(3100);
        Check(strcmp(DlgId(), "tut_unmute") == 0 && FileContains("pawnbeat=20484"),
              "collide: the persisted payoff wins - presented as itself, its marker saved over the advanced cursor (4100 + 16384, not shadowed by the slot)");
        DismissViaClicks();
        Tick(3200);
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "collide: the parked scene comment follows it");
        // (d) H completes while a music payoff shows AND a
        // scene comment is pending: first-owed, first-shown -
        // the hint comment yields rather than overwriting
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(4000);
        PawnNoteMusicToggled(PAWN_SRC_PLAYER);
        DismissViaClicks();
        Tick(4100);
        Check(strcmp(DlgId(), "tut_unmute") == 0, "collide: the music payoff is on stage again");
        PawnNoteSceneChanged(); // the scene comment takes the slot
        PawnNoteHintDisplayed(); // H completes the core behind both
        Check(PawnBeatCursor() == 5 && g_TourPayoffLine && strcmp(g_TourPayoffLine, "tut_scene_done") == 0,
              "collide: the pending scene comment is NOT overwritten by the hint comment (first-owed, first-shown)");
        DismissViaClicks(); // the payoff settles
        Tick(4200);
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "collide: the scene comment still gets its moment");
        DismissViaClicks();
        Tick(4300);
        Check(strcmp(DlgId(), "tut_done") == 0, "collide: then the farewell - the yielded hint comment is gone by policy, not by accident");
    }

    // ---------- the scene beat's gate: a finished game cannot advance it ----------
    {
        TourFixture(3);
        ui = UI_GAME;
        gameOver = true;
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 3, "gate B: a scene change on the game-over screen never completes the beat");
        gameOver = false; paused = true;
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 3, "gate B: nor while paused");
        paused = false; reviewing = true;
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 3, "gate B: nor while reviewing");
        reviewing = false;
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 4, "gate B: the live game's scene change still completes it");
    }

    // ---------- slot ownership: line ids compare by value, never by address ----------
    {
        // (review regression, v1.93.1 round 2) two equal ids in
        // different buffers must be the same line to the
        // ownership checks - string-literal pooling is the
        // compiler's choice, not a guarantee, so the mirror is
        // deliberately carried in a buffer no pooling can share
        static char mirrorBuf[16];
        TourFixture(2);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(1000); // the accident
        PawnNoteMusicToggled(PAWN_SRC_PLAYER); // the payoff is owed (record + slot mirror)
        DismissViaClicks();
        strcpy(mirrorBuf, "tut_unmute");
        g_TourPayoffLine = mirrorBuf; // the same id, from a foreign buffer
        Tick(1100);
        Check(strcmp(DlgId(), "tut_unmute") == 0, "value ids: the owed payoff presents");
        Check(g_TourPayoffLine == nullptr, "value ids: presenting the record retires its mirror even from a foreign buffer");
        DismissViaClicks();
        Tick(1200);
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "value ids: the settled payoff never replays as a session comment - the tour carries on");
        // and the completion transaction recognises a
        // foreign-buffer mirror the same way
        TourFixture(4);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_Pawn.beat |= PAWN_BEAT_FLAG_PAYOFF; // a music payoff somehow still owed at the last beat; its runtime mirror is the foreign buffer
        strcpy(mirrorBuf, "tut_unmute");
        g_TourPayoffLine = mirrorBuf;
        PawnNoteHintDisplayed();
        Check(g_TourPayoffLine && strcmp(g_TourPayoffLine, "tut_hint_done") == 0,
              "value ids: the completion retires a foreign-buffer mirror and takes the slot for the hint comment");
    }

    // ---------- the hint beat nudges too ----------
    {
        // (the review's one non-blocking gap: beats 1-3 and
        // both accident directions had nudge chapters; beat 4
        // was the untested fifth)
        TourFixture(4);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000);
        Check(strcmp(DlgId(), "tut_hint") == 0, "nudge: beat 4's instruction is up");
        ClickPawnGame(); // complete the reveal
        ClickPawnGame(); // the poke
        Tick(1100);
        Check(strcmp(DlgId(), "tut_nudge_hint") == 0, "nudge: poking him at the hint beat repeats the key (H)");
        PawnNoteHintDisplayed(); // the hint lands while he is mid-comment
        Check(PawnBeatCursor() == 5, "nudge: the displayed hint completes the core behind the nudge");
        Tick(1200); // no click: the fulfilled nudge retires itself and the tour carries on
        Check(strcmp(DlgId(), "tut_hint_done") == 0, "nudge: what follows is his hint comment - the old instruction does not return");
        DismissViaClicks();
        Tick(1300);
        Check(strcmp(DlgId(), "tut_done") == 0, "nudge: then the farewell");
    }

    // ---------- carry-on: a fulfilled instruction retires itself ----------
    {
        // (owner's ruling, 2 Dec) the whole tour walks on
        // keypresses alone - once the button he asked for is
        // pressed, no click on him is needed to move on
        TourFixture(1);
        ui = UI_GAME;
        PawnNoteGameStarted();
        g_TourToggleHook = TestTourToggle; musicOn = true; g_ToggleCalls = 0;
        Tick(1000);
        Check(strcmp(DlgId(), "tut_first_move") == 0, "carry-on: the move instruction is up");
        Check(!g_Dlg.complete, "carry-on: it is still typing when the move lands (the fast-action contract: acting is the acknowledgement)");
        PawnNoteMove(PAWN_SRC_PLAYER, false, false); // the move lands - no click follows
        Tick(1100);
        Check(strcmp(DlgId(), "tut_mute_accident") == 0, "carry-on: the move instruction retired itself and the accident speaks");
        PawnNoteMusicToggled(PAWN_SRC_PLAYER); // M is pressed - no click follows
        Tick(1200);
        Check(strcmp(DlgId(), "tut_unmute") == 0, "carry-on: the accident line retired itself and his comment speaks");
        DismissViaClicks(); // a comment still dismisses by click - it waits for no action
        Tick(1300);
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "carry-on: the next instruction follows the comment's dismissal");
        PawnNoteSceneChanged(); // B is pressed - no click follows
        Tick(1400);
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "carry-on: the scene instruction retired itself and his room comment speaks");
        DismissViaClicks();
        Tick(1500);
        Check(strcmp(DlgId(), "tut_hint") == 0, "carry-on: the hint instruction follows");
        PawnNoteHintDisplayed(); // H is pressed - no click follows
        Tick(1600);
        Check(strcmp(DlgId(), "tut_hint_done") == 0, "carry-on: the hint instruction retired itself and his comment speaks");
        DismissViaClicks();
        Tick(1700);
        Check(strcmp(DlgId(), "tut_done") == 0, "carry-on: and the farewell closes the walk");
    }

    // ---------- the stale nudge: a poke outrun by its own keypress ----------
    {
        // (ChatGPT's v1.93.2 review) the poke and the keypress
        // land inside one service gap: the nudge must never be
        // presented for a beat that is no longer owed
        TourFixture(3);
        ui = UI_GAME;
        Tick(3600);
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "stale nudge: the scene instruction is up");
        ClickPawnGame(); // completes the reveal
        Check(g_Dlg.active && g_Dlg.complete, "stale nudge: the instruction stands revealed");
        ClickPawnGame(); // the poke: the instruction comes down, a nudge is owed...
        Check(!g_Dlg.active, "stale nudge: the poke took the instruction down");
        PawnNoteSceneChanged(); // ...but B lands BEFORE the service processes the dismissal
        Check(PawnBeatCursor() == 4, "stale nudge: the keypress still completes the beat");
        Tick(6100);
        Check(strcmp(DlgId(), "tut_scene_done") == 0, "stale nudge: no nudge for a fulfilled beat - his room comment speaks instead");
        Check(g_TourShow != TSHOW_NUDGE, "stale nudge: the nudge was discarded, never presented");
    }

    // ---------- beat-0 detours: ignored, he comments - per destination ----------
    {
        // (owner's addition, 2 Dec) he asks for a new game; the
        // player goes somewhere else instead. Each destination
        // earns its own comment on the return to Main, once per
        // tour run - and the New Game row wears his marker the
        // whole time (draw-side; its band is asserted in ui_tests)
        TourFixture(0);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(1000);
        Check(strcmp(DlgId(), "tut_start_game") == 0, "detour: the start line is up");
        ui = UI_SETTINGS; // the player rearranges the furniture instead
        Tick(1100);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(1200);
        Check(strcmp(DlgId(), "tut_detour_settings") == 0, "detour: Settings earns its own comment on the return");
        DismissViaClicks();
        Tick(1300);
        Check(strcmp(DlgId(), "tut_start_game") == 0, "detour: after the comment, he asks again");
        ui = UI_SETTINGS; // a second trip to the same place
        Tick(1400);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(1500);
        Check(strcmp(DlgId(), "tut_start_game") == 0, "detour: the same destination never comments twice in a run");
        ui = UI_GRAPHICS;
        Tick(1600);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(1700);
        Check(strcmp(DlgId(), "tut_detour_graphics") == 0, "detour: Graphics earns a different comment");
        DismissViaClicks();
        Tick(1800);
        ui = UI_CONTROLS;
        Tick(1900);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(2000);
        Check(strcmp(DlgId(), "tut_detour_controls") == 0, "detour: and Controls gets his job joke");
        DismissViaClicks();
        Tick(2100);
        // past beat 0 the machinery is silent: the same trip at
        // beat 1 earns nothing
        g_Pawn.beat = 1;
        ui = UI_SETTINGS;
        Tick(2200);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(2300);
        Check(strcmp(DlgId(), "tut_detour_settings") != 0 && g_TourDetourLine == nullptr, "detour: at beat 1 a Settings trip is just a Settings trip");
    }

    // ---------- the queued detour: a busy stage cannot spend it ----------
    {
        // (ChatGPT's v1.93.3 review) the note's stated guarantee:
        // a detour queued while the player flashes through Main
        // undelivered stays queued for the next arrival
        TourFixture(0);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(3000);
        Check(strcmp(DlgId(), "tut_start_game") == 0, "queued detour: the start line is up");
        ui = UI_SETTINGS;
        Tick(3100); // the detour queues - behind the crossroads question the Settings entry itself now triggers (section 5.3)
        Check(strcmp(DlgId(), "crossroads_tour") == 0 && g_TourDetourLine != nullptr, "queued detour v1.97: the crossroads question owns the Settings stage; the detour comment queues behind it, unspoken");
        DismissViaClicks(); Tick(3150); // dismissing the question is decline-for-visit: the stage frees, the detour stays queued for Main
        ui = UI_MENU; menuPage = MenuPage::Main;
        PawnSpeak("tut_promotion", PRIO_TOUR, 3200); // a protected line holds the stage as he returns
        Tick(3250);
        Check(strcmp(DlgId(), "tut_promotion") == 0 && g_TourDetourLine != nullptr, "queued detour: a busy stage leaves the comment queued, unspoken");
        ui = UI_SETTINGS;
        Tick(3300); // he leaves again, the comment still undelivered
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(3400);
        Check(strcmp(DlgId(), "tut_detour_settings") == 0, "queued detour: on the next free arrival it is delivered");
        DismissViaClicks();
        Tick(3500);
        Check(strcmp(DlgId(), "tut_start_game") == 0, "queued detour: and only then does he ask again - delivered once, in order");
    }

    // ---------- wandering off, and the resume ----------
    {
        TourFixture(1);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000);
        Check(strcmp(DlgId(), "tut_first_move") == 0, "wander: the tour is running in the game");
        ui = UI_SETTINGS; Tick(1100); // a pause trip to Settings and back is NOT wandering
        ui = UI_GAME; Tick(1200);
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_RESUME), "wander: the pause-Settings round trip records no departure");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1300); // arriving at Main ends the game context
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_RESUME) && strcmp(DlgId(), "tut_wandered_off") == 0,
              "wander: the Main arrival speaks tut_wandered_off once and records the resume debt");
        DismissViaClicks(); Tick(1400);
        Check(!g_Dlg.active, "wander: the wandered line does not repeat in the same visit");
        PawnNoteGameStarted();
        ui = UI_GAME; Tick(1500);
        Check(strcmp(DlgId(), "tut_resume") == 0 && !PawnBeatFlag(PAWN_BEAT_FLAG_RESUME),
              "wander: the next tour game opens with tut_resume and the debt is paid");
    }

    // ---------- game over cuts presence at once ----------
    {
        TourFixture(1);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000);
        Check(strcmp(DlgId(), "tut_first_move") == 0, "gameover: a beat line is up in the live game");
        gameOver = true; Tick(1100);
        Check(!g_Dlg.active && !PawnTourGate(), "gameover: the line dies with the game and the gate closes the same tick");
        DrawOnce();
        Check(!g_BubShownValid && !ClickPawnGame(), "gameover: nothing of his is drawn or clickable on the finished game");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1200);
        Check(strcmp(DlgId(), "tut_game_finished") == 0, "gameover v1.97: reaching the menus after a FINISHED game is a departure with tut_game_finished, not the wandered line (section 3.6)");
    }

    // ---------- tut_done: the persisted presentation marker + static restoration ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.tour = 1; g_Pawn.beat = 773; // core complete, floating retired, tut_done not yet presented
        SaveSettings();
        std::error_code ec0;
        fs::create_directory(SettingsTmpPath(), ec0); // every save now fails
        Tick(1000); Tick(1100);
        Check(!g_Dlg.active && !PawnBeatFlag(PAWN_BEAT_FLAG_DONE),
              "done checked: with the marker's save obstructed, tut_done is NOT delivered and the flag rolls back - the service retries instead");
        fs::remove_all(SettingsTmpPath(), ec0);
        Tick(1200);
        Check(strcmp(DlgId(), "tut_done") == 0 && !g_Dlg.complete,
              "done persist: the first presentation is a real delivery (the typewriter runs), not a restoration");
        Check(FileContains("pawnbeat=2821"),
              "done persist: the presentation is recorded in the packed record (773 + the DONE flag) behind its save, before the line is dismissed");
        // the process dies during the delivery. A fresh process
        // starts here: every runtime flag is rebuilt from the
        // file alone - nothing is set by hand
        ResetPawnWorld();
        LoadSettings();
        Check(g_Pawn.tour == 1 && PawnBeatCursor() == 5 && PawnBeatFlag(PAWN_BEAT_FLAG_DONE) && !g_TutDonePresented,
              "done persist: the fresh runtime has presented nothing, but the record remembers the presentation");
        Tick(1300);
        Check(strcmp(DlgId(), "tut_done") == 0 && g_Dlg.complete && g_Dlg.revealed == g_Dlg.totalChars,
              "done restore: an interrupted tut_done returns as a finished bubble, never a second delivery");
        std::error_code ec;
        fs::create_directory(SettingsTmpPath(), ec);
        DismissViaClicks(); Tick(1400);
        Check(g_Pawn.tour == 1 && strcmp(DlgId(), "tut_done") == 0,
              "done restore: a failed final save leaves the tour In progress and re-presents tut_done for its retry");
        fs::remove_all(SettingsTmpPath(), ec);
        DismissViaClicks(); Tick(1500);
        Check(g_Pawn.tour == 2 && FileContains("pawntour=2"), "done restore: the retried dismissal records Completed");
    }

    // ---------- the Settings tour row: Resume / End / Replay ----------
    {
        TourFixture(2);
        ui = UI_SETTINGS; settingsReturn = 1; // opened over a paused game
        PawnSettingsRowActivate(9); // Resume presented by default
        Check(ui == UI_GAME && g_Pawn.tour == 1, "row resume: Resume returns to the game it was opened over, tour untouched");
        ui = UI_SETTINGS;
        PawnSettingsRowAdjust(9, 1);
        Check(SettingsRowLabel(9) == "Guider's tour: End tour", "row end: the arrows flip the presented action to End tour");
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 3 && StatusIs("the tour has ended") && SettingsRowLabel(9) == "Guider's tour: Start"
              && !PawnSettingsRowAdjustable(9),
              "row end: End tour ends quietly (no tut_done), effective at once - and the state is Ended (3), never Completed: the row offers a fresh Start");
        PawnSettingsRowActivate(9); // Start again, from Ended
        Check(g_Pawn.tour == 1 && g_Pawn.beat == 0 && FileContains("pawntour=1") && SettingsRowLabel(9) == "Guider's tour: Start",
              "row restart: Start after an End restarts the tour at beat 0 behind its save, consent/defer preserved");
        // Start behind a failed save
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.tour = 0;
        std::error_code ec;
        fs::create_directory(SettingsTmpPath(), ec);
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 0 && StatusIs("the tour choice could not be saved"),
              "row start fail: a failed Start save changes nothing and says so");
        fs::remove_all(SettingsTmpPath(), ec);
        g_Pawn.enabled = 0;
        Check(SettingsRowLabel(9) == "Guider's tour: he is switched off", "row off: while he is off, the row says so");
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 0, "row off: and stays inert");
        PawnStatusDismiss();
    }

    // ---------- Phase 3 stage 1: records, migration, the state split ----------
    {
        ResetPawnWorld();
        Check(PawnSettingsParse("pawnguide=12345") && g_Pawn.guide == 12345, "records: pawnguide parses and lands");
        Check(PawnSettingsParse("pawnstats=20261202") && g_Pawn.stats == 20261202, "records: pawnstats parses and lands");
        Check(PawnSettingsParse("pawnguide=-4") && g_Pawn.guide == 0, "records: a negative guide clamps to the initial value");
        Check(PawnSettingsParse("pawntour=9") && g_Pawn.tour == 3, "records: the tour clamp is four-valued now");
        // legacy migration (post-parse, per ChatGPT's caution)
        g_Pawn = PawnState(); g_Pawn.tour = 2; g_Pawn.beat = 5;
        PawnSettingsLoaded();
        Check(g_Pawn.tour == 3, "migration: a legacy pawntour=2 without bit 15 loads as Ended");
        g_Pawn.tour = 2; g_Pawn.beat = 5 | (1 << 15);
        PawnSettingsLoaded();
        Check(g_Pawn.tour == 2, "migration: pawntour=2 WITH bit 15 stays naturally Completed");
        g_Pawn.tour = 1; PawnSettingsLoaded();
        Check(g_Pawn.tour == 1, "migration: an in-progress tour is untouched");
        PawnStatusDismiss();
    }

    // ---------- Phase 3 stage 1: the review's exact sequence - complete, Replay, End ----------
    {
        TourFixture(2);
        g_Pawn.tour = 2; g_Pawn.beat = 5 | (1 << 11) | (1 << 15); // the state the completion transaction leaves: Completed, history standing
        ui = UI_SETTINGS;
        Check(SettingsRowLabel(9) == "Guider's tour: Completed - Replay", "state split: a naturally completed tour offers Replay");
        PawnSettingsRowActivate(9); // Replay
        Check(g_Pawn.tour == 1 && PawnBeatCursor() == 0 && PawnTourNaturalEver(), "state split: Replay restarts the run and the history bit survives it");
        PawnSettingsRowAdjust(9, 1); // arm End
        PawnSettingsRowActivate(9); // End the replay
        Check(g_Pawn.tour == 3 && SettingsRowLabel(9) == "Guider's tour: Start", "state split: End after a Replay lands on Ended - the row offers Start, not Replay");
        Check(PawnTourNaturalEver(), "state split: and the history bit STILL stands - the joke gate keeps its eligibility");
        PawnStatusDismiss();
    }

    // ---------- Phase 3 stage 1: the guide row and mutual exclusion ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        ui = UI_SETTINGS;
        Check(SettingsRowLabel(10) == "Guider's guide: he will ask you here", "guide row: while his question is unanswered, the row says so");
        PawnSettingsRowActivate(10);
        Check(PawnGuideState() == 0 && StatusIs("he has a question for you first - it appears on this page"), "guide row: no bypass around the offer");
        g_Pawn.guide = 2 << PAWN_GUIDE_OFFER_SHIFT; // the offer answered Later: guide Not started, offer resolved
        Check(SettingsRowLabel(10) == "Guider's guide: Start", "guide row: an answered offer unlocks Start");
        { string dl[2]; Check(WrapDescLines(PawnSettingsRowDesc(10), 700, 700, 700, dl) <= 2, "guide row: its description fits the two-line help area at the reference size"); }
        PawnSettingsRowActivate(10); // Start
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 0 && FileContains("pawnguide="), "guide row: Start begins the guide at chapter 0 behind its save");
        Check(SettingsRowLabel(10) == "Guider's guide: Start", "guide row: at chapter 0 the honest word is Start (the tour row's lesson)");
        // exclusion: the tour cannot start while the guide runs
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 0 && strcmp(DlgId(), "guide_locked_tour") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "exclusion: the tour's Start is refused while the guide is in progress - at the transition, not just the row (v1.98.5: the refusal is spoken now, the lock's own line, not a status)");
        DismissViaClicks(); Tick(1000); // the answer's dismissal processes before the next press is judged
        // the guide's own End, armed by its arrows
        PawnSettingsRowAdjust(10, 1);
        Check(SettingsRowLabel(10) == "Guider's guide: End guide", "guide row: the armed End names itself");
        PawnSettingsRowActivate(10);
        Check(PawnGuideState() == 1 && strcmp(DlgId(), "guide_locked_end") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "guide row: v1.98.5 - the armed End is answered, not run: the lock keeps him explaining (no press of this row reaches Ended while a run stands)");
        DismissViaClicks();
        EndGuideDirectS(); // the run ends (driven directly) for the exclusion half below
        Check(PawnGuideState() == 3 && SettingsRowLabel(10) == "Guider's guide: Start", "guide row: an Ended record offers a fresh Start, as ever");
        // and the reverse exclusion: with the tour running, the guide cannot start
        PawnSettingsRowActivate(9); // tour Start (guide is Ended now, so this is allowed)
        Check(g_Pawn.tour == 1, "exclusion: the tour starts once the guide has ended");
        PawnSettingsRowActivate(10);
        Check(PawnGuideState() == 3 && StatusIs("his tour is in progress - finish it or end it first"), "exclusion: the guide's Start is refused while the tour is in progress");
        PawnStatusDismiss();
    }

    // ---------- Phase 3 fix round: silence cleanup + Resume exclusion ----------
    {
        // P2: silence clears the guide row's armed End, exactly
        // as PawnRuntimeClear does - the guide's PROGRESS is not
        // presentation and must survive; the armed End must not
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT); PawnGuideWrite(1, 2, false); // guide In progress, at chapter 2
        PawnSettingsRowAdjust(10, 1); // arm End on the guide row
        Check(SettingsRowLabel(10) == "Guider's guide: End guide", "silence cleanup: End arms on the guide row");
        FlipOffDirect(); // v1.98.5: the lock refuses the row flip mid-guide - the silence is driven directly
        Check(!g_Pawn.enabled, "silence cleanup: the toggle switched him off");
        PawnSettingsRowAdjust(7, 1); // back on, in the same family visit
        Check(g_Pawn.enabled && PawnGuideState() == 1 && PawnGuideCursor() == 2, "silence cleanup: the guide's progress survives the off/on round trip");
        Check(SettingsRowLabel(10) == "Guider's guide: Resume", "silence cleanup: the armed End presentation does not survive silence");

        // Resume exclusion: Start and Replay already refused a
        // running guide; a restored pair of In-progress records
        // must not let the tour row's Resume walk past it either
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.tour = 1; g_Pawn.beat = 1; // tour In progress, past beat 0
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT); PawnGuideWrite(1, 0, false); // the guide In progress too
        ui = UI_SETTINGS; settingsReturn = 0; // Back would land on the Main menu
        PawnStatusDismiss();
        PawnSettingsRowActivate(9); // unarmed: the Resume branch
        Check(ui == UI_SETTINGS && StatusIs("the tour is paused - it resumes when no guide is in progress"), "exclusion: the tour's Resume is refused while the guide is in progress - the page does not change; the footer shows the DERIVED row-15 condition (ii), not the refusal post: SUSPENDED clear + owner NONE + a guide running beside an In-Progress tour is the residual wait, and section 10 gives a standing condition priority over any transient");
        PawnGuideWrite(3, 0, false); // the guide ends
        PawnStatusDismiss();
        PawnSettingsRowActivate(9);
        Check(ui == UI_MENU, "exclusion: Resume still returns once no guide runs");
        PawnStatusDismiss();
    }

    // ---------- Phase 3 stage 1: family presentation ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT) | 1; // offer answered, guide In progress
        ui = UI_SETTINGS;
        Check(PawnFamilyPresent(), "family: he is present on Settings while the guide runs");
        PawnSpeak("poke_1", PRIO_TOUR, 1000);
        DrawOnce();
        Check(g_BubShownValid, "family: the draw pass renders his bubble on Settings");
        float cx = (g_BubShown[0] + g_BubShown[2]) / 2, cy = (g_BubShown[1] + g_BubShown[3]) / 2;
        Check(PawnClickAt(cx, cy), "family: a click on his bubble is his, not a row's");
        Tick(1100);
        DismissViaClicks();
        Check(!g_Dlg.active, "family: clicks dismiss the line on Settings");
        ui = UI_GRAPHICS;
        Check(PawnFamilyPresent(), "family: and present on Graphics - one family");
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT) | 0; // guide Not started, no offer up
        ui = UI_SETTINGS;
        Check(!PawnFamilyPresent(), "family: no guide, no offer - he is not on the family pages");
        // geometry (Stage 2, ChatGPT's P1 gate): his cell and
        // his bubble's MAX rect are measured against the REAL
        // ComputeSettingsLayout of each page - every row's hit
        // band, the title ink, the description ink at its worst
        // (the Guider rows' two lines), the centred footer/status
        // ink, and (Graphics) the inspector card. The Stage 1
        // shell-plate assertions are gone: the shell plate was
        // never the constraint that mattered.
        Check(ComputeSettingsLayout(800, 700, 1).mode == 0, "family geometry: 800x700 sits on the narrow side of the Graphics two-column breakpoint");
        Check(ComputeSettingsLayout(1024, 768, 1).mode == 1, "family geometry: 1024x768 is two-column Graphics");
        auto rectHit = [](float ax0, float ay0, float ax1, float ay1, float bx0, float by0, float bx1, float by1) {
            return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
        };
        const int fsizes[5][2] = { {1600, 900}, {1280, 720}, {1024, 768}, {700, 700}, {800, 700} };
        for (int sz = 0; sz < 5; sz++) {
            int w = fsizes[sz][0], h = fsizes[sz][1];
            for (int kind = 0; kind <= 1; kind++) {
                SettingsLayout PL = ComputeSettingsLayout(w, h, kind);
                PawnLayout FL = ComputePawnLayoutFamily(w, h, kind);
                float s = FL.s;
                Check(FL.bubX1 > FL.bubX0 && FL.cellX1 > FL.cellX0 && FL.bubTextW > 0, "family geometry: a viable placement at every established size, both pages");
                const float pawnRects[2][4] = {
                    { FL.cellX0, FL.cellY0, FL.cellX1, FL.cellY1 },
                    { FL.bubX0, FL.bubY0, FL.bubX1, FL.bubY1 },
                };
                bool clear = true;
                for (int pr = 0; pr < 2 && clear; pr++) {
                    for (int r = 0; r < PL.rows; r++)
                        if (rectHit(pawnRects[pr][0], pawnRects[pr][1], pawnRects[pr][2], pawnRects[pr][3],
                                    PL.rowHitX0[r], PL.rowBandBot[r], PL.rowHitX1[r], PL.rowBandTop[r])) clear = false;
                    // the title ink (full width, conservative): cap height ~16s over its baseline
                    if (rectHit(pawnRects[pr][0], pawnRects[pr][1], pawnRects[pr][2], pawnRects[pr][3],
                                0, PL.titleBase, (float)w, PL.titleBase + 16.0f * s)) clear = false;
                    // the description ink at its worst: left-aligned inside the plate, two lines under descBase, running to the plate's right edge
                    { float plateL = w / 2.0f - (kind == 1 && PL.mode == 1 ? 422.0f : 334.0f) * s;
                      float plateR = w / 2.0f + (kind == 1 && PL.mode == 1 ? 422.0f : 334.0f) * s;
                      if (rectHit(pawnRects[pr][0], pawnRects[pr][1], pawnRects[pr][2], pawnRects[pr][3],
                                  plateL + 20.0f * s, PL.descBase - 34.0f * s, plateR, PL.descBase + 5.0f * s)) clear = false; }
                    // the footer/status ink: centred text, modelled generously at +/-340s around the centre
                    if (rectHit(pawnRects[pr][0], pawnRects[pr][1], pawnRects[pr][2], pawnRects[pr][3],
                                w / 2.0f - 340.0f * s, PL.foot2Base - 4.0f * s, w / 2.0f + 340.0f * s, PL.foot1Base + 14.0f * s)) clear = false;
                    // the Graphics inspector card: the plate's full width, 40s..146s
                    if (kind == 1) {
                        float plateW2 = PL.mode == 1 ? 422.0f * s : 334.0f * s;
                        if (rectHit(pawnRects[pr][0], pawnRects[pr][1], pawnRects[pr][2], pawnRects[pr][3],
                                    w / 2.0f - plateW2, 40.0f * s, w / 2.0f + plateW2, 146.0f * s)) clear = false;
                    }
                }
                Check(clear, "family geometry: cell + bubble clear of every row hit band, title, descriptions, footer and the inspector card (real layouts)");
                // the mode map the design promises: margin only
                // where the page's plate leaves a real margin
                // (Settings at wide sizes), the top strip elsewhere
                bool marginMode = FL.cellY0 < 10.0f * s && FL.cellY1 < h / 2.0f;
                Check(!marginMode && FL.cellY1 > h / 2.0f, "family geometry v1.97: TOP placement on BOTH pages at every size - MARGIN is retired (section 6.3)");
                // every guide line wraps inside the bubble this
                // page actually gives him (4 lines fit the
                // Settings spans; the Graphics top span holds 3)
                bool wrapOk = true;
                static const char* const guideIds[24] = { "guide_offer", "guide_later", "walk_music", "walk_effects", "walk_camera", "walk_scene",
                    "walk_scene_again", "walk_theme", "guide_uianim", "guide_preset", "guide_quality", "guide_potato_chapter", "guide_looks",
                    "walk_shadows_piece", "walk_shadows_scene", "walk_reset", "walk_tour_row", "guide_offswitch", "walk_guider_ask",
                    "walk_guider_back", "guide_done", "joke_bubble", "joke_budget", "joke_complaints" };
                for (int li = 0; li < 24; li++) {
                    string out[4];
                    int n = PawnWrapText(PawnLineText(guideIds[li]), FL.bubTextW, w, h, out);
                    if (n > (kind == 1 ? 3 : 4)) wrapOk = false;
                }
                Check(wrapOk, "family geometry: every guide line wraps within the page's own bubble span");
            }
        }
        // the collapse fallback: at widths where even the top
        // bubble would fold up (and the pages' own plates have
        // long overflowed the window), there is no placement
        { // 3B-scale: width-aware scale keeps geometry contained at 160 wide, but below-floor contract defers presentation
          Check(UiWindowBelowFloor(160, 700) && !PawnFamilyLineFitsAt("walk_music", UI_SETTINGS, PCHIPS_NONE, 160, 700, 0), "family geometry 3B-scale: below-floor width defers presentation, never delivers unreadable");
          Check(PawnFamilyLayoutViable(700, 700, 0) && PawnFamilyLayoutViable(700, 700, 1), "family geometry: the reference size is viable on both pages"); }
        // click-swallowing, functionally: with the guide live at
        // the reference size, a click at a row's hit-band centre
        // is NOT his on either page (ui.cpp consults him first,
        // so this is the defect class itself)
        {
            ResetPawnWorld();
            g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
            g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT) | 1;
            winW = 700; winH = 700;
            ui = UI_SETTINGS;
            PawnSpeak("walk_music", PRIO_TOUR, 1000);
            DrawOnce();
            SettingsLayout PL = ComputeSettingsLayout(700, 700, 0);
            Check(!PawnClickAt((PL.rowHitX0[0] + PL.rowHitX1[0]) / 2, (PL.rowBandBot[0] + PL.rowBandTop[0]) / 2), "family clicks: a Settings row centre is not swallowed by him");
            Check(ClickBubble(), "family clicks: his bubble centre is still his");
            ui = UI_GRAPHICS;
            DrawOnce();
            SettingsLayout PG = ComputeSettingsLayout(700, 700, 1);
            Check(!PawnClickAt((PG.rowHitX0[0] + PG.rowHitX1[0]) / 2, (PG.rowBandBot[0] + PG.rowBandTop[0]) / 2), "family clicks: a Graphics row centre is not swallowed by him");
            PawnDialogueStop();
        }
        winW = 1600; winH = 900;
        PawnStatusDismiss();
    }

    // ---------- in-game clicks: his regions, and only his ----------
    {
        TourFixture(1);
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000);
        Check(strcmp(DlgId(), "tut_first_move") == 0 && !g_Dlg.complete, "game click: a beat line is delivering");
        Check(ClickPawnGame() && g_Dlg.complete, "game click: clicking HIM completes the line (the two-click rule works in game)");
        Check(ClickPawnGame() && !g_Dlg.active, "game click: the second click takes an owed instruction down (for its nudge - the v1.93.1 ruling; the dismissal reading predates it)");
        Check(!PawnClickAt(10, winH - 10), "game click: a click far from his corner falls through to the board");
        paused = true;
        Check(!ClickPawnGame(), "game click: while paused his regions are dead (the gate is closed)");
        paused = false;
    }

    // ---------- game layout: raised clear of the real HUD ----------
    {
        auto overlap = [](float ax0, float ay0, float ax1, float ay1, float bx0, float by0, float bx1, float by1) {
            return ax0 < bx1 && bx0 < ax1 && ay0 < by1 && by0 < ay1;
        };
        const int sizes[4][2] = { {700, 700}, {1280, 720}, {1536, 864}, {1920, 1080} };
        bool raiseOk = true, clear = true;
        for (int si = 0; si < 4; si++) {
            int w = sizes[si][0], h = sizes[si][1];
            PawnLayout G = ComputePawnLayoutGame(w, h);
            PawnLayout M = ComputePawnLayout(w, h);
            float s = G.s;
            if (fabsf((G.cellY0 - M.cellY0) - PAWN_GAME_RAISE_S * s) > 0.01f || fabsf((G.bubY0 - M.bubY0) - PAWN_GAME_RAISE_S * s) > 0.01f
                || fabsf(G.cellX0 - M.cellX0) > 0.01f || fabsf(G.bubX1 - M.bubX1) > 0.01f) raiseOk = false;
            const float rects[2][4] = {
                { G.cellX0, G.cellY0, G.cellX1, G.cellY1 },
                { G.bubX0, G.bubY0, G.bubX1, G.bubY1 },
            };
            // the HUD at its worst: a long status on the plate, a
            // long clock pair, the side plate fully expanded with
            // eval/material/theme lines and eleven move rows, and
            // the promotion backdrop
            float targets[5][4];
            int nt = 0;
            HUDContent hc;
            hc.nameW = "White"; hc.nameB = "Black"; hc.clockW = "10:00"; hc.clockB = "9:58";
            hc.status = "Hint: Qxh7+ sacrifices the queen for a long and winding combination";
            hc.evalLine = "Eval +1.23 (depth 4)"; hc.matLine = "Material: +P"; hc.clockThemeLine = "Clock: 10+5 - Theme: Classic";
            for (int r = 0; r < 11; r++) hc.moveRows.push_back("12. Nf3 Nc6");
            hc.expanded = true;
            HUDLayout HL = ComputeHUDLayout(w, h, hc, 0);
            targets[nt][0] = w / 2.0f - HL.statusW / 2; targets[nt][1] = HL.statusBot; targets[nt][2] = w / 2.0f + HL.statusW / 2; targets[nt][3] = HL.statusBot + 32 * s; nt++; // the status plate
            targets[nt][0] = HL.wX0; targets[nt][1] = HL.plateTop - HL.plateH; targets[nt][2] = HL.wX0 + HL.wW; targets[nt][3] = HL.plateTop; nt++; // the white clock plate
            targets[nt][0] = HL.bX0; targets[nt][1] = HL.plateTop - HL.plateH; targets[nt][2] = HL.bX0 + HL.bW; targets[nt][3] = HL.plateTop; nt++; // the black clock plate
            targets[nt][0] = HL.sideX0; targets[nt][1] = HL.sideBot; targets[nt][2] = HL.sideX1; targets[nt][3] = HL.sideTop; nt++; // the side plate, fully expanded
            PromoLayout P = ComputePromoLayout(w, h);
            targets[nt][0] = (float)P.backX0; targets[nt][1] = (float)P.backY0; targets[nt][2] = (float)P.backX1; targets[nt][3] = (float)P.backY1; nt++; // the promotion backdrop
            for (int r = 0; r < 2; r++)
                for (int t = 0; t < nt; t++)
                    if (overlap(rects[r][0], rects[r][1], rects[r][2], rects[r][3], targets[t][0], targets[t][1], targets[t][2], targets[t][3])) {
                        clear = false;
                        printf("  game-layout overlap at %dx%d: pawn rect %d vs HUD target %d [%.0f,%.0f]-[%.0f,%.0f]\n", w, h, r, t,
                               targets[t][0], targets[t][1], targets[t][2], targets[t][3]);
                    }
        }
        Check(raiseOk, "game layout: exactly the menu geometry raised by the fixed offset (4 sizes)");
        Check(clear, "game layout: his cell + bubble overlap NO HUD element at worst-case contents (4 sizes)");
    }

    // ---------- Phase 3 stage 2: the target translation ----------
    {
        Check(PawnTargetForRow(UI_SETTINGS, 0) == PGT_SETTINGS_MUSIC && PawnTargetForRow(UI_SETTINGS, 1) == PGT_SETTINGS_MUSIC, "targets: the volume rows are the sound chapter's");
        Check(PawnTargetForRow(UI_SETTINGS, 2) == PGT_SETTINGS_CAMERA && PawnTargetForRow(UI_SETTINGS, 3) == PGT_SETTINGS_CAMERA && PawnTargetForRow(UI_SETTINGS, 4) == PGT_SETTINGS_CAMERA, "targets: camera speed, scene and board theme form one group");
        Check(PawnTargetForRow(UI_SETTINGS, 5) == PGT_SETTINGS_UIANIM && PawnTargetForRow(UI_SETTINGS, 7) == PGT_GUIDE_OFFSWITCH, "targets: UI animations, and his own switch");
        Check(PawnTargetForRow(UI_SETTINGS, 8) == PGT_NONE && PawnTargetForRow(UI_SETTINGS, 9) == PGT_NONE, "targets Wave 2: the Reset row and his tour row map PGT_NONE in the primary map - the his-rows chapter is retired and the walk reads (page, row) directly (section 5.3.1)");
        Check(PawnTargetForRow(UI_SETTINGS, 10) == PGT_NONE && PawnTargetForRow(UI_SETTINGS, 11) == PGT_NONE, "targets: his guide row and Back trigger nothing");
        Check(PawnTargetForRow(UI_GRAPHICS, 0) == PGT_GRAPHICS_PRESET && PawnTargetForRow(UI_GRAPHICS, 3) == PGT_GRAPHICS_QUALITY && PawnTargetForRow(UI_GRAPHICS, 10) == PGT_GRAPHICS_RENDERER, "targets: preset, quality, renderer");
        Check(PawnTargetForRow(UI_GRAPHICS, 1) == PGT_GRAPHICS_SHADOWS && PawnTargetForRow(UI_GRAPHICS, 2) == PGT_GRAPHICS_SHADOWS, "targets: BOTH shadow rows keep their shared semantic target (the Stage 3-era map - Wave 2 leaves it standing for the reactions that read it)");
        Check(PawnTargetForRow(UI_GRAPHICS, 7) == PGT_NONE && PawnTargetForRow(UI_GRAPHICS, 8) == PGT_NONE, "targets Wave 2: fullscreen and resolution map PGT_NONE - the screen chapter is cut (section 6.2)");
    }

    // ---------- Phase 3 stage 2: the guide offer ----------
    {
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Check(PawnFamilyPresent(), "offer: he is present on Settings while the offer is due");
        Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0 && PawnChipsVisible(), "offer: the question presents on Settings with its Now/Later chips");
        // leaving the family suspends it; the other page does not take it over
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1200);
        Check(!g_Dlg.active && g_GuideRtS.suspended, "offer: leaving the family suspends the question (its line dies with the page)");
        ui = UI_GRAPHICS; Tick(1400);
        Check(!g_Dlg.active, "offer: the question does not present on Graphics");
        ui = UI_SETTINGS; Tick(1600);
        Check(strcmp(DlgId(), "guide_offer") == 0, "offer: back on Settings the question resumes");
        // Now: ONE transaction, then the guide is running
        Check(ClickChip(6), "offer: the Now chip is clickable");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 0 && PawnGuideOffer() == 1, "offer: Now starts the guide at stop 0");
        Check(FileContains("pawnguide=65"), "offer: the start record is persisted whole (state 1, cursor 0, offer Now)");
        Tick(1800);
        Check(strcmp(DlgId(), "joke_bubble") == 0, "offer: the opening joke is the guide's first breath");
        DismissAndAdvance(2000);
        Check(strcmp(DlgId(), "walk_music") == 0 && PawnGuideCursor() == 0, "offer: after the joke, the first stop presents on the guide's own initiative - no focus is waited for (v1.98.1)");
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(2200);
        Check(strcmp(DlgId(), "walk_music") == 0 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_BUDGET), "offer Wave 2: stop 0's line stands - joke_budget rides stop 6's completion, not stop 0 (section 5.5.3; occasion re-keyed v1.98.2)");
        DismissAndAdvance(2600);
        Check(PawnGuideCursor() == 0, "offer Wave 2: dismissing a TRY stop's line alone does NOT advance the cursor (section 5.2.2 - stops complete on the try)");
        settingsSel = 0; SettingsAdjust(1); Tick(2800); // a change on chapter 0's target (a volume row) after presentation
        Check(PawnGuideCursor() == 1, "offer Wave 2: a change on stop 0's own row (Settings row 0) after presentation advances the cursor");
        Check(FileContains("pawnguide=4165"), "offer Wave 2: the advance persists only the flags set at presentation (state 1, cursor 1, offer Now, joke_bubble only - budget unset)");
    }

    // ---------- Phase 3 stage 2: offer Later, suppression, save failures ----------
    {
        // Later: answered, acknowledged, not started
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(ClickChip(7), "later: the Later chip is clickable");
        Check(PawnGuideOffer() == 2 && PawnGuideState() == 0, "later: the answer is recorded and the guide has not started");
        Tick(1200);
        Check(strcmp(DlgId(), "guide_later") == 0, "later: his acknowledgement presents");
        DismissAndAdvance(1400);
        Check(!g_Dlg.active && PawnGuideState() == 0, "later: after the acknowledgement he waits for the row");
        // suppression: a plain dismissal is an answer too
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0, "suppression: the question is up");
        DismissViaClicks(); Tick(1200); Tick(1240);
        Check(PawnGuideOffer() == 3 && !g_Dlg.active, "suppression: dismissal records suppression, checked");
        Check(FileContains("pawnguide=192"), "suppression: the suppressed answer is what the file holds");
        Tick(1400);
        Check(!g_Dlg.active, "suppression: the question does not come back this run");
        // suppression behind a failed save: the question re-presents fresh
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        ui = UI_SETTINGS;
        Tick(1000);
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        DismissViaClicks(); Tick(1200); Tick(1240);
        Check(PawnGuideOffer() == 0 && strcmp(DlgId(), "guide_offer") == 0, "suppression fail: a failed save re-presents the question fresh - the answer is not guessed");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        DismissViaClicks(); Tick(1400); Tick(1440);
        Check(PawnGuideOffer() == 3, "suppression fail: the retry records it");
        // Now behind a failed save: the whole record rolls back, the question stays
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        ui = UI_SETTINGS;
        Tick(1000);
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        Check(ClickChip(6), "now fail: the Now chip is clickable");
        Check(PawnGuideState() == 0 && PawnGuideOffer() == 0 && strcmp(DlgId(), "guide_offer") == 0, "now fail: a failed start save rolls the record back and the question stays up");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        Check(ClickChip(6), "now fail: the retry is clickable");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 0, "now fail: the retry starts the guide");
        PawnGuideStopPresentation();
        // shadow fail (fix round, review P2-2): the offer is
        // dismissed on Settings, the player hops to Graphics
        // before the dismissal is processed, and the suppression
        // save fails there. The shadow pass must not speak the
        // Settings offer from Graphics: the record rolls back,
        // nothing is presented, and the question re-presents
        // fresh - and answerable - back on Settings.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0, "shadow fail: setup - the question is up on Settings");
        DismissViaClicks(); // the dismissal is taken here, on Settings...
        ui = UI_GRAPHICS;   // ...but the player is gone before it is processed
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        Tick(1200); Tick(1240);
        Check(PawnGuideOffer() == 0, "shadow fail: the failed save records nothing - the answer is not guessed");
        Check(!g_Dlg.active && strcmp(DlgId(), "guide_offer") != 0, "shadow fail: no Settings offer is started on Graphics");
        Check(!g_GuideRtS.offerUp, "shadow fail: the question is down - it stands unanswered, not presented");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        ui = UI_SETTINGS;
        Tick(1400); Tick(1440);
        Check(strcmp(DlgId(), "guide_offer") == 0 && PawnFamilyPresent(), "shadow fail: back on Settings, the question presents fresh");
        Check(ClickChip(7), "shadow fail: and it is answerable there");
        Check(PawnGuideOffer() == 2, "shadow fail: the Later answer records normally");
        winW = 700; winH = 700;
        // the offer waits while the tour runs
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.tour = 1; g_Pawn.beat = 0;
        ui = UI_SETTINGS;
        Tick(1000); Tick(1040);
        Check(!g_Dlg.active && !PawnFamilyPresent(), "offer: while the tour runs, no offer and no family presence for it");
    }

    // ---------- Phase 3 stage 2: the service-level exclusion guard ----------
    {
        // a restored pair of In-progress records: neither
        // service may present while the other guide runs
        GuideFixture(2);
        g_Pawn.tour = 1; g_Pawn.beat = 0; // the tour In progress too - the pair the transitions refuse, restored
        winW = 700; winH = 700;
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(1000); Tick(1040); Tick(1080);
        Check(!g_Dlg.active, "guard: on Main, the tour presents nothing while the guide runs");
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 2); // stop 2's own row - the guide would speak if it could
        Tick(1200); Tick(1240);
        Check(strcmp(DlgId(), "walk_camera") == 0, "guard (separation section 7.3(b) re-pin): on the family pages the guide's service RUNS while the tour runs - the one-way exclusion: the baseline head guard is gone, an In-Progress guide is never silenced by the tour's state (the PARK(f) deadlock correction); only the tour's own presentations and the transitions refuse the pair");
        Check(!PawnFamilyPresent(), "guard: and he is not PRESENT on Settings either - PRESENCE keeps its own tour gate (the brief names no presence change; section 11's fence leaves the presence contract exactly as baseline, even though the service now runs)");
        ui = UI_GRAPHICS;
        Check(!PawnFamilyPresent(), "guard: nor on Graphics - a restored conflicting pair yields no family presence at all");
        ui = UI_SETTINGS;
        // end the guide (the row's transition is always available): the tour resumes
        PawnGuideWrite(3, 2, false);
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(1400); Tick(1440);
        Check(strcmp(DlgId(), "tut_detour_settings") == 0, "guard: with the guide ended, the tour speaks again (the beat-0 detour owed from the Settings trip comes first)");
        DismissAndAdvance(1500);
        Check(strcmp(DlgId(), "tut_start_game") == 0, "guard: and its first beat offers behind the detour");
        PawnDialogueStop();
    }

    // ---------- Wave 2 W3: the walk, end to end (the section-7 backbone) ----------
    {
        // Ten stops, in order, each completing exactly as its
        // kind says: TRY stops on a change to their own row after
        // presentation (a change to any other row completes
        // nothing - the group defect cannot return), COMMENT stops
        // on dismissal, S6 through its language beat, S7 through
        // the ask, and the last stop's dismissal landing the
        // closing mark. The covered record fills stop by stop.
        // (The unified build's fourteen-stop walk split here: the
        // Graphics stops are the other guide's, walked in the
        // next block.)
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE; // the opening joke pre-spent so it never interleaves
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 3); Tick(1200);
        Check(strcmp(DlgId(), "walk_music") == 0, "W3 walk: the pending stop has presented on its own initiative - focus sitting on a different row neither summons it nor blocks it (v1.98.1: the walk leads)");
        // stop 0 - walk_music (Settings row 0)
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1400);
        Check(strcmp(DlgId(), "walk_music") == 0, "W3 walk: stop 0 presents walk_music at Settings row 0");
        settingsSel = 1; SettingsAdjust(1); Tick(1600);
        Check(PawnGuideCursor() == 0, "W3 walk: a change on Settings row 1 (the old sound GROUP's other row) does NOT complete stop 0 - completion is row-exact (section 5.2.2)");
        settingsSel = 0; SettingsAdjust(1); TickRange(1800, 9000, 200);
        Check(PawnGuideCursor() == 1 && (g_Pawn.covered & 0x1) && strcmp(DlgId(), "walk_effects") == 0, "W3 walk: a change on stop 0's own row completes it - cursor 1, covered bit 0 set, the line retired by the carry-on and stop 1's line already up, presented by the walk itself (v1.98.1)");
        Check(FileContains("pawncovered=1"), "W3 walk: the covered record persists bit 0");
        // stop 1 - walk_effects (Settings row 1)
        PawnNoteSettingsFocus(UI_SETTINGS, 1); Tick(9200);
        Check(strcmp(DlgId(), "walk_effects") == 0, "W3 walk: stop 1 presents walk_effects");
        settingsSel = 1; SettingsAdjust(1); TickRange(9400, 16000, 200);
        Check(PawnGuideCursor() == 2, "W3 walk: stop 1 completes on its own row");
        // stop 2 - walk_camera (Settings row 2)
        PawnNoteSettingsFocus(UI_SETTINGS, 2); Tick(16200);
        Check(strcmp(DlgId(), "walk_camera") == 0, "W3 walk: stop 2 presents walk_camera");
        settingsSel = 2; SettingsAdjust(1); TickRange(16400, 23000, 200);
        Check(PawnGuideCursor() == 3, "W3 walk: stop 2 completes on its own row");
        // stop 3 - walk_scene (Settings row 3); covered bit 3 is clear, so the plain variant speaks
        PawnNoteSettingsFocus(UI_SETTINGS, 3); Tick(23200);
        Check(strcmp(DlgId(), "walk_scene") == 0, "W3 walk: stop 3 presents walk_scene while the tour has never covered the scene beat");
        settingsSel = 3; SettingsAdjust(1); TickRange(23400, 30000, 200);
        Check(PawnGuideCursor() == 4 && (g_Pawn.covered & (1 << 3)), "W3 walk: stop 3 completes on its own row and sets covered bit 3 (the shared record, section 7.1)");
        // stop 4 - walk_theme (Settings row 4)
        PawnNoteSettingsFocus(UI_SETTINGS, 4); Tick(30200);
        Check(strcmp(DlgId(), "walk_theme") == 0, "W3 walk: stop 4 presents walk_theme");
        settingsSel = 4; SettingsAdjust(1); TickRange(30400, 37000, 200);
        Check(PawnGuideCursor() == 5, "W3 walk: stop 4 completes on its own row");
        // stop 5 - guide_uianim (Settings row 5); completing it writes the stop-7 disposition
        settings.quality = 2;
        PawnNoteSettingsFocus(UI_SETTINGS, 5); Tick(37200);
        Check(strcmp(DlgId(), "guide_uianim") == 0, "W3 walk: stop 5 presents guide_uianim (its v1.97 line, kept)");
        settingsSel = 5; SettingsAdjust(1); // UI Anim OFF - the try itself (it also freezes the typewriter: the delivery machinery is what the row controls)
        settingsSel = 5; SettingsAdjust(1); // and back ON - a second change on the same row; the latch from the first stands
        TickRange(37400, 44000, 200);
        Check(PawnGuideCursor() == 6 && g_Pawn.guideacc == 0, "W3 walk: stop 5 completes on its own row - and no disposition is written by anything on this page (guideacc is the Graphics guide's, written by the advance that lands on G1, section 9.4)");
        // stop S6 - the language stop (Settings row 6): Step 3B's
        // beat at its new home (the expansion's Step 3 moved it
        // here from the walk's end; v1.98.4's note stands - the
        // walk no longer hops to Graphics, the Settings guide
        // finishes on its own page).
        PawnNoteSettingsFocus(UI_SETTINGS, 6); Tick(44200);
        Check(strcmp(DlgId(), "walk_language_ask_ar") == 0, "W3 walk: stop S6 presents the language ask (Step 3B's beat)");
        DriveLanguageBeat(44400);
        Check(PawnGuideCursor() == 7 && (g_Pawn.covered & (1 << 6)) && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W3 walk: the beat's return completes the language stop - bit 6 set, cursor 7, the mark NOT landed (it rides the last stop's dismissal now)");
        // stop S7 - guide_offswitch (Settings row 7), then the ask
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(51200);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "W3 walk: stop S7 presents guide_offswitch (its v1.97 line, kept)");
        DismissViaClicks(); Tick(51400);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0 && PawnGuideCursor() == 7 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && !(g_Pawn.covered & (1 << 7)), "W6 walk: dismissing the offswitch line presents the ask - the walk is NOT complete and bit 7 is NOT set (section 8.2)");
        DismissViaClicks(); Tick(51600);
        Check(PawnGuideCursor() == 8 && (g_Pawn.covered & (1 << 7)) && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6 walk: dismissing the ask ADVANCES to the Reset stop - bit 7 set, cursor 8, the mark NOT yet landed (it rides the last stop's dismissal now)");
        // stop S8 - walk_reset (Settings row 8): a COMMENT stop
        PawnNoteSettingsFocus(UI_SETTINGS, 8); Tick(51800);
        Check(strcmp(DlgId(), "walk_reset") == 0, "W3 walk: stop S8 presents walk_reset (v1.98.2: the invitation text - the try-press stop, section 5.5.2)");
        DismissViaClicks(); Tick(52000);
        Check(PawnGuideCursor() == 9, "W3 walk: dismissing the COMMENT stop's line completes it - the forgiving fallback: nothing was pressed (v1.98.2: the try-press is the other road, pinned at TRYPRESS)");
        // stop S9 - walk_tour_row (Settings row 9): the last stop -
        // its dismissal's advance folds the closing mark, and
        // guide_done follows at the seam
        PawnNoteSettingsFocus(UI_SETTINGS, 9); Tick(52200);
        Check(strcmp(DlgId(), "walk_tour_row") == 0, "W3 walk: stop S9 presents walk_tour_row");
        DismissViaClicks(); Tick(52400);
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && PawnGuideCursor() == 10 && (g_Pawn.covered & (1 << 9)), "W3 walk: dismissing the last stop's line lands the mark - guide_done speaks, cursor 10, bit 9 set, FLAG_DONE standing");
        DismissViaClicks(); Tick(52600);
        Check(strcmp(DlgId(), "joke_complaints") == 0, "W3 walk: the closing joke follows guide_done (the v1.97 closing shape, kept)");
        DismissViaClicks(); Tick(52800);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "W3 walk: the recommendation follows the closing joke - the Graphics guide is unvisited, so section 9 owes it as the closing sequence's last beat");
        DismissViaClicks(); Tick(53000);
        Check(PawnGuideState() == 2 && PawnGuideCursor() == 10 && (g_Pawn.guide & PAWN_GUIDE_FLAG_NATURAL) && g_Pawn.covered == 0x3FF && FileContains("pawncovered=1023"), "W3 walk: the Settings walk ends in natural completion - state 2, cursor 10, NATURAL standing, every Settings stop covered (0x3FF)");
        Check(PawnGuideGfxState() == 0 && g_Pawn.coveredgfx == 0, "W3 walk: the whole Settings walk wrote NOTHING of the Graphics guide (invariant I1)");
    }

    // ---------- v1.98.4: the Graphics walk, end to end ----------
    {
        // The second guide's own backbone: five stops on the
        // Graphics page, each completing exactly as its kind says,
        // the accident fused at G1, and the close on its own page -
        // guide_done_gfx, then the completion (the Graphics
        // closing carries no complaints slot: the joke is the
        // Settings closing's, section 6.2). The Settings guide
        // stands completed from an earlier run in this fixture's
        // past (its NATURAL set by hand), so no recommendation is
        // owed at this close - recommendations pin at REC.
        GuideFixtureGfx(0);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // the budget joke pre-spent so it never interleaves (its own chapter is JOKE-RESTART)
        g_Pawn.guide |= PAWN_GUIDE_FLAG_NATURAL; PawnGuideWrite(2, 9, false); // the Settings guide visited and completed: unvisited is false, so the close below is recommendation-free
        SaveSettings();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        // stop G0 - guide_preset (Graphics row 0)
        settings.autopreset = 0; ApplyPreset(2); // a known tier: quality 2
        PawnNoteSettingsFocus(UI_GRAPHICS, 0); Tick(1200);
        Check(strcmp(DlgId(), "guide_preset") == 0, "W3 walk (Graphics): stop G0 presents guide_preset at Graphics row 0");
        graphicsSel = 5; GraphicsAdjust(1); Tick(1400); // Anim: a real Graphics change on a row that is not the stop's (and not one of the nine preset fields, so the tier standing survives for the completion below)
        Check(PawnGuideGfxCursor() == 0, "W3 walk (Graphics): a change on Graphics row 5 does NOT complete the preset stop - row-exact (section 5.2.2)");
        graphicsSel = 0; GraphicsAdjust(1); TickRange(1600, 9000, 200);
        Check(PawnGuideGfxCursor() == 1 && g_Pawn.guideacc == 1 && FileContains("guideacc=1"), "W3 walk (Graphics): a preset change completes stop G0; the advance onto G1 persists the disposition from the quality standing at that moment (Eligible, guideacc=1, section 9.4)");
        // stop G1 - guide_quality (Graphics row 3): the accident, fused
        Tick(9200);
        Check(settings.quality == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && PawnGuideGfxCursor() == 1, "W3 walk (Graphics): stop G1 presented itself inside the same tick range and performed the accident - no focus was offered or needed (v1.98.1: presentation is the accident's occasion)");
        TickRange(9400, 19000, 200);
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0 && PawnGuideGfxCursor() == 1, "W7 fused: the chapter potato follows the completed accident line BY ITSELF - no click, no change (section 9.2)");
        graphicsSel = 3; GraphicsAdjust(1); Tick(19200); // the player does what the potato asked: changes the quality back
        Check(PawnGuideGfxCursor() == 2 && g_Pawn.guideacc == 0 && (g_Pawn.coveredgfx & (1 << 1)) && FileContains("guideacc=0"), "W3 walk (Graphics): the asked-for change retires the completed potato by itself and completes stop G1 - cursor 2, coveredgfx bit 1 set, the disposition consumed (guideacc back to 0) (v1.98.5: the potato is a request under the carry-on law; the dismissal road is pinned at W7(a))");
        // stop G2 - guide_looks (Graphics row 10)
        PawnNoteSettingsFocus(UI_GRAPHICS, 10); Tick(19600);
        Check(strcmp(DlgId(), "guide_looks") == 0, "W3 walk (Graphics): stop G2 presents guide_looks");
        graphicsSel = 10; GraphicsAdjust(1); TickRange(19800, 27000, 200);
        Check(PawnGuideGfxCursor() == 3, "W3 walk (Graphics): stop G2 completes on its own row");
        // stop G3 - walk_shadows_piece (Graphics row 1)
        PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(27200);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0, "W3 walk (Graphics): stop G3 presents walk_shadows_piece - the shadows chapter is split, one stop per row (section 6.1)");
        graphicsSel = 2; GraphicsAdjust(1); Tick(27400);
        Check(PawnGuideGfxCursor() == 3, "W3 walk (Graphics): a change on the Scene shadows row does NOT complete the Piece shadows stop - the two rows are separate stops now");
        graphicsSel = 1; GraphicsAdjust(1); TickRange(27600, 35000, 200);
        Check(PawnGuideGfxCursor() == 4, "W3 walk (Graphics): stop G3 completes on its own row");
        // stop G4 - walk_shadows_scene (Graphics row 2): the last stop - its advance is the closing mark
        PawnNoteSettingsFocus(UI_GRAPHICS, 2); Tick(35200);
        Check(strcmp(DlgId(), "walk_shadows_scene") == 0, "W3 walk (Graphics): stop G4 presents walk_shadows_scene");
        graphicsSel = 2; GraphicsAdjust(1); TickRange(35400, 43000, 200);
        Check(PawnGuideGfxCursor() == 5 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_DONE) && strcmp(DlgId(), "guide_done_gfx") == 0, "W3 walk (Graphics): stop G4 completes on its own row - the advance sets the DONE mark and guide_done_gfx is delivered fresh at the completing seam");
        DismissViaClicks(); Tick(43200);
        Check(PawnGuideGfxState() == 2 && PawnGuideGfxCursor() == 5 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_NATURAL) && g_Pawn.coveredgfx == 0x1F && FileContains("pawncoveredgfx=31"), "W3 walk (Graphics): the Graphics walk ends in natural completion - state 2, cursor 5, NATURAL standing, every Graphics stop covered (0x1F)");
    }

    // ---------- Phase 3 stage 2: suspension - reshow vs re-speak ----------
    {
        GuideFixture(1);
        winW = 700; winH = 700;
        g_BlipCount = 0; g_BlipSubmit = CountingBlipSubmit;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_effects") == 0, "suspend: the stop speaks");
        TickRange(1000, 9000, 200);
        Check(g_Dlg.complete, "suspend: the line finishes delivering");
        int blipsAtComplete = g_BlipCount;
        Check(blipsAtComplete > 0, "suspend: the delivery blipped (the counter is live)");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(9200);
        Check(!g_Dlg.active, "suspend: leaving the family stops the line");
        ui = UI_SETTINGS; Tick(9400);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_effects") == 0, "suspend: a completed line returns as a finished bubble");
        Check(g_BlipCount == blipsAtComplete, "suspend: the return fires no new blips (no second delivery)");
        DismissAndAdvance(9600);
        Check(PawnGuideCursor() == 1, "suspend Wave 2: the restored TRY bubble's dismissal alone does not advance (section 5.2.2)");
        settingsSel = 1; SettingsAdjust(1); Tick(9800); // a change on stop 1's own row after presentation
        Check(PawnGuideCursor() == 2, "suspend Wave 2: a change on stop 1's own row after presentation advances it");
        // mid-delivery: re-spoken, not restored
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete, "suspend: a fresh stop line is mid-delivery");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1100);
        ui = UI_SETTINGS; Tick(1200);
        Check(g_Dlg.active && !g_Dlg.complete && strcmp(DlgId(), "walk_music") == 0, "suspend: a line cut mid-delivery is re-spoken on return");
        PawnDialogueStop();
    }

    // ---------- Wave 2 W7: the accident, fused and decoupled (section 9.2) ----------
    {
        // (a)/(b)/(g): the accident performs at its presentation; the
        // chapter potato FOLLOWS the completed accident line by
        // itself (no click, no change), waiting out an absence;
        // restoring quality by hand completes nothing; the
        // potato's dismissal is the completion.
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1; // Eligible, as the advance onto G1 wrote it
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        Check(settings.quality == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && strcmp(DlgId(), "guide_quality") == 0, "W7(a): the accident performs at G1's presentation - quality dropped, ACCIDENT and OWED standing, the instruction line up");
        int ft = 1200; while (ft <= 10000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Check(g_Dlg.complete && strcmp(DlgId(), "guide_quality") == 0, "W7(b): the accident line stands finished before the fusion is judged (the service reads completion on the NEXT tick - the finished line still stands here)");
        ui = UI_SETTINGS; Tick(ft); ft += 200; // away from the line's home page, still in the family
        Check(!g_Dlg.active && g_GuideRtG.suspended && PawnGuideGfxCursor() == 1, "W7(g): away from its home page the finished line suspends and the fusion waits - the potato has not followed yet");
        ui = UI_GRAPHICS; Tick(ft); ft += 200;
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "guide_quality") == 0, "W7(g): back home the finished line restores first, still itself");
        Tick(ft); ft += 200;
        Check(strcmp(DlgId(), "guide_quality") == 0 && PawnGuideGfxCursor() == 1, "W7(b) v1.98.5: the restored instruction does NOT hand over at once - the reading hold stands between the pair now (the owner's re-play: the first line was replaced unread)");
        for (int k = 0; k < 20 && strcmp(DlgId(), "guide_potato_chapter") != 0; k++) { Tick(ft); ft += 200; }
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0 && PawnGuideGfxCursor() == 1, "W7(b): the potato then follows BY ITSELF once the hold has run - no click, no settings change (the chapter pair is one story, told at reading speed)");
        graphicsSel = 3; GraphicsAdjust(1); Tick(ft); ft += 200; // quality restored by hand, 0 -> 1
        Check(settings.quality == 1 && PawnGuideGfxCursor() == 1, "W7 (v1.98.5): the asked-for change lands while the potato still types - banked, not yet spent: the stop waits for the line to finish delivering (its self-retirement is the POTATO-ACT chapter's pin)");
        DismissViaClicks(); Tick(ft);
        Check(PawnGuideGfxCursor() == 2 && g_Pawn.guideacc == 0 && (g_Pawn.coveredgfx & (1 << 1)) && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED), "W7(a): dismissing the potato completes G1 - cursor 2 (Graphics), covered bit 7 set, disposition consumed, nothing owed");
    }

    // ---------- Wave 2 W7(d): the Already-Low case - no accident, a plain stop ----------
    {
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 0; g_Pawn.guideacc = 2; // Already Low, as the advance wrote it
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        Check(strcmp(DlgId(), "guide_quality") == 0 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED), "W7(d): with the disposition Already Low the line speaks and NO accident is performed - nothing to take, nothing owed");
        graphicsSel = 3; GraphicsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideGfxCursor() == 2 && strcmp(DlgId(), "guide_looks") == 0, "W7(d): a change on the row after presentation completes the stop plainly, by the ordinary TRY rule - and G2's line is already up (v1.98.1)");
    }

    // ---------- Wave 2 W7(e)/(f): the forestall - the player's own change pre-empts the accident ----------
    {
        // (e) through the Quality row itself. v1.98.1 re-drive:
        // the forestall's window is PRE-presentation, and with
        // the focus gate gone a fitting tick presents G1 (and
        // performs the accident) before any change can land - so
        // the change is driven at a below-floor-unfit width, the
        // forestall's remaining real-play window, found
        // mechanically as in the accident-unfit block.
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        int unfitW = 0;
        for (int w = 690; w >= 100 && !unfitW; w -= 5) { winW = w; if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_quality", PCHIPS_NONE)) unfitW = w; }
        Check(unfitW > 0, "W7(e): setup - a below-floor-unfit width exists for guide_quality");
        winW = unfitW; Tick(1000); // the stop cannot present at this width: the change below lands pre-presentation
        graphicsSel = 3; GraphicsAdjust(-1); // the player lowers quality 2 -> 1 before the stop has presented
        Check(settings.quality == 1 && FileContains("quality=1"), "W7(e): the player's own quality value stands and persists");
        Check(PawnGuideGfxCursor() == 2 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && (g_Pawn.coveredgfx & (1 << 1)) && g_Pawn.guideacc == 0, "W7(e): the forestall commits in the same save - ACCIDENT standing (history), OWED clear (nothing is owed), covered bit 7 set, cursor 2 (Graphics), disposition consumed");
        Check(FileContains("pawnguidegfx=8457") && FileContains("pawncoveredgfx=2"), "W7(e): the committed record persists exactly (Graphics record: state 1, cursor 2, ACCIDENT, budget joke spent = 8457; coveredgfx = 2 - separation: the accident record lives in pawnguidegfx now)");
        winW = 700; Tick(1200);
        Check(strcmp(DlgId(), "guide_looks") == 0, "W7(e): the walk stands at G2 - its line presents on the guide's own initiative once the layout fits, and G1 is behind the walk (v1.98.1)");
        PawnDialogueStop();
        // (f) through the Preset row - a preset change that moves quality forestalls identically
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        g_Pawn.guideacc = 1;
        settings.autopreset = 0; ApplyPreset(0); // Low: quality 0 standing
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        graphicsSel = 0; GraphicsAdjust(1); // tier 0 -> 1: quality moves 0 -> 1
        Check(settings.quality == 1 && PawnGuideGfxCursor() == 2 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED), "W7(f): a preset change that moves quality forestalls the accident in the same unified save");
        PawnDialogueStop();
    }

    // ---------- Wave 2 W7(h): the forestall's crash window - a failed unified save changes nothing ----------
    {
        settings.quality = 2;
        GuideFixture(7); // the fixture's save persists quality=2
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        g_Pawn.guideacc = 1; SaveSettings(); // and the Eligible disposition with it
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        int unfitW = 0; // v1.98.1 re-drive, as in W7(e): the forestall needs the change to land pre-presentation - a below-floor-unfit width is its window
        for (int w = 690; w >= 100 && !unfitW; w -= 5) { winW = w; if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_quality", PCHIPS_NONE)) unfitW = w; }
        Check(unfitW > 0, "W7(h): setup - a below-floor-unfit width exists for guide_quality");
        winW = unfitW; Tick(1000);
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); } // the suite's save-failure seam
        graphicsSel = 3; GraphicsAdjust(-1); // the forestall's unified save fails
        Check(settings.quality == 2 && PawnGuideGfxCursor() == 1 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && !(g_Pawn.coveredgfx & (1 << 1)) && g_Pawn.guideacc == 1, "W7(h): the failed save leaves memory exactly as it was - old quality, cursor 1 (Graphics), no ACCIDENT, no covered bit, disposition still Eligible");
        Check(FileContains("quality=2"), "W7(h): the file still holds the old quality - the change never landed anywhere");
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings(); // a restart inside the crash window
        Check(g_Pawn.guideacc == 1 && PawnGuideGfxCursor() == 1 && settings.quality == 2, "W7(h): after a reload the stop replays from the top - disposition Eligible, cursor 1 (Graphics), quality 2 (the accident simply happens later, or forestalls then)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        ui = UI_GRAPHICS; Tick(1200);
        graphicsSel = 3; GraphicsAdjust(-1);
        Check(settings.quality == 1 && PawnGuideGfxCursor() == 2 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT), "W7(h): with saves healed the same change forestalls cleanly");
        PawnDialogueStop();
        // the same failure WITHOUT a reload (fix round, HOLD P1):
        // the reload above is exactly what hid the latch leak - a
        // failed forestall also set g_GuideRtG.accidentTried, a runtime
        // flag no rollback restored, so in the SAME process the
        // Eligible accident could never perform again. Here the
        // player simply visits the Quality row next, in-process.
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1; SaveSettings(); // Eligible, persisted
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        int unfitW2 = 0; // the same unfit window for the no-reload half
        for (int w = 690; w >= 100 && !unfitW2; w -= 5) { winW = w; if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_quality", PCHIPS_NONE)) unfitW2 = w; }
        Check(unfitW2 > 0, "W7(h): setup - the unfit width exists for the no-reload half too");
        winW = unfitW2; Tick(1000);
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        graphicsSel = 3; GraphicsAdjust(-1); // the forestall's unified save fails again
        Check(!g_GuideRtG.accidentTried && settings.quality == 2 && PawnGuideGfxCursor() == 1 && g_Pawn.guideacc == 1, "W7(h): the failed forestall does NOT spend the accident latch - the runtime flag rolls back with the rest of the transaction");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        winW = 700; Tick(1200); // the visit that follows, no reload anywhere - at a fitting size the stop presents itself
        Check(settings.quality == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && strcmp(DlgId(), "guide_quality") == 0, "W7(h): in the same process the Eligible accident still performs once the layout fits - the failed forestall suppressed nothing");
        PawnDialogueStop();
    }

    // ---------- Wave 2 W7(l): the preset-row failure restores the whole settings, field by field ----------
    {
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 2 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage (fix round 1's exemption claim for W7(l) was wrong: the fixture's joke flags are clear and its ticks run the derivation)
        g_Pawn.guideacc = 1;
        settings.autopreset = 0; ApplyPreset(2); // a known tier standing (quality 2)
        settings.rectier = 1; settings.aniso = 4; settings.mapsize = 2048;
        MapSizeOverrideRestore(true, 1024); // the override state standing: live 2048, file value 1024
        const int snap[9] = { settings.shadows, settings.sceneshadow, settings.quality, settings.perf, settings.rich, settings.post, settings.hdrmsaa, settings.fxaa, settings.aniso };
        const int snapAuto = settings.autopreset, snapTier = settings.rectier;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        int unfitW = 0; // v1.98.1 re-drive, as in W7(e): the preset change must land pre-presentation to reach the forestall at all
        for (int w = 690; w >= 100 && !unfitW; w -= 5) { winW = w; if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_quality", PCHIPS_NONE)) unfitW = w; }
        Check(unfitW > 0, "W7(l): setup - a below-floor-unfit width exists for guide_quality");
        winW = unfitW; Tick(1000);
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        graphicsSel = 0; GraphicsAdjust(1); // the preset change moves quality; the forestall's save fails; everything rolls back
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        Check(settings.shadows == snap[0] && settings.sceneshadow == snap[1] && settings.quality == snap[2] && settings.perf == snap[3] && settings.rich == snap[4] && settings.post == snap[5] && settings.hdrmsaa == snap[6] && settings.fxaa == snap[7] && settings.aniso == snap[8], "W7(l): all nine preset fields are restored to their pre-adjustment values");
        Check(settings.autopreset == snapAuto && settings.rectier == snapTier, "W7(l): the derived state (autopreset, rectier) is restored too");
        Check(MapSizeOverrideActive() && MapSizeOverrideFileValue() == 1024 && settings.mapsize == 2048, "W7(l): the map-size override state is restored - still active, file value 1024, live value 2048");
        Check(PawnGuideGfxCursor() == 1 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && g_Pawn.guideacc == 1, "W7(l): the guide record is untouched by the failed change");
        winW = 700;
        MapSizeOverrideRestore(false, 0); settings.mapsize = 1024; // the block's own cleanup
        PawnDialogueStop();
    }

    // ---------- Wave 2 W7(i)/(j): the first observer, and restarts ----------
    {
        // (i1) a persisted disposition is consumed, never re-snapshotted
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 2; SaveSettings(); // Already Low on disk, quality since raised by hand outside the walk
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings();
        Check(g_Pawn.guideacc == 2 && PawnGuideGfxCursor() == 1, "W7(i): the reloaded record keeps its persisted disposition (2) - the standing quality (2) does not rewrite it");
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        Check(strcmp(DlgId(), "guide_quality") == 0 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT), "W7(j): after the restart the stop presents plainly - no accident, because the disposition said Already Low before the restart too");
        graphicsSel = 3; GraphicsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideGfxCursor() == 2, "W7(j): the change after the restart completes the stop plainly");
        // (i2) no disposition anywhere (0): the first observer initializes it from the quality BEFORE the change.
        // v1.98.1 re-drive: at a fitting size the presentation would observe G1 first (and, in the
        // mirror, perform the accident), so both halves run at a below-floor-unfit width, where the
        // ADJUSTMENT is still the first observer the pin names.
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 2 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage (fix round 1's exemption claim for W7(i2) was wrong, both halves)
        settings.quality = 0; // guideacc is 0 - nobody has observed G1 yet
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        int unfitW = 0;
        for (int w = 690; w >= 100 && !unfitW; w -= 5) { winW = w; if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_quality", PCHIPS_NONE)) unfitW = w; }
        Check(unfitW > 0, "W7(i): setup - a below-floor-unfit width exists for guide_quality");
        winW = unfitW; Tick(1000);
        graphicsSel = 3; GraphicsAdjust(1); // quality 0 -> 1, the line never presented
        Check(g_Pawn.guideacc == 2 && PawnGuideGfxCursor() == 1 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT), "W7(i): the first adjustment initializes the disposition from qualityBefore (0 -> Already Low) and does NOT forestall - the stop is still pending");
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 2 re-pin: as the first half above - the mirror's fixture record carries the spent joke too, so the derivation cannot fire here either
        settings.quality = 2;
        winW = unfitW; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        graphicsSel = 3; GraphicsAdjust(-1); // quality 2 -> 1
        Check(PawnGuideGfxCursor() == 2 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT), "W7(i): the mirror - qualityBefore 2 initializes Eligible, and the same change forestalls");
        winW = 700;
        PawnDialogueStop();
        // (j2) a restart with the accident standing: no second accident, the pair resumes
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        Check(settings.quality == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED), "W7(j): the accident performs before the restart");
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings(); // the restart
        Check((g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && g_Pawn.guideacc == 1 && settings.quality == 0, "W7(j): the accident state survives the restart exactly - flags, disposition, dropped quality");
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1200);
        Check(strcmp(DlgId(), "guide_quality") == 0 && settings.quality == 0, "W7(j): the line re-presents and NO second accident performs (quality is not touched again)");
        TickRange(1400, 10000, 200);
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0, "W7(j): the fused potato still follows the re-presented line");
        DismissViaClicks(); Tick(10200);
        Check(PawnGuideGfxCursor() == 2, "W7(j): the potato's dismissal completes the stop after the restart, as before it");
    }

    // ---------- Wave 2: the carry-on LAW at a walk stop (section 5.2.2) ----------
    {
        // The v1.97 accident exception is gone with the accident's
        // special place in the walk: a change made under ANY stop's
        // typing line completes the stop and retires the line by
        // itself - the general law, no exceptions left.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete, "carry-on: stop 0's line is mid-delivery");
        settingsSel = 0; SettingsAdjust(1); // the try, made under the typing line - no click follows
        TickRange(1200, 12000, 200);
        Check(PawnGuideCursor() == 1 && strcmp(DlgId(), "walk_effects") == 0, "carry-on: the change under the typing line completes the stop and the line retires BY ITSELF - and the next stop's line is already up (v1.98.1) - the law holds at the walk's stops exactly as at the tour's beats");
    }

    // ---------- v1.98.1 WALK-FOCUS: the walk leads - presentation never waits for focus ----------
    {
        // (a) a TRY stop presents with NO focus note after the
        // walk starts: the recorded focus sits at its reset
        // value, which does not name the stop's row.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // both jokes pre-spent, as in W3 - the stop itself is under test
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Check(g_GuideFocusRow != 0, "WALK-FOCUS(a): setup - the recorded focus does not name stop 0's row, and no focus note is sent in this block");
        Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && g_GuideRtS.stopPresented[0], "WALK-FOCUS(a): stop 0 presents with NO focus note after the walk started - its line is active and its presented latch stands");
        Check(PawnGuidePendingRow() == 0 && PawnGuidePendingRowPage() == UI_SETTINGS, "WALK-FOCUS(a): the marker export names (Settings, row 0) while focus sits elsewhere");
        PawnDialogueStop();
    }
    {
        // (b) a zero-focus multi-stop chain across the
        // Settings -> Graphics hop: present -> change on the
        // stop's own row -> carry-on -> the next stop presents
        // by itself.
        GuideFixture(4);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent: stop 6's own line is the one under test (the joke has pin (d))
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_theme") == 0, "WALK-FOCUS(b): stop 4 presents with zero focus notes");
        settingsSel = 4; SettingsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideCursor() == 5 && strcmp(DlgId(), "guide_uianim") == 0, "WALK-FOCUS(b): the change carries the walk on - stop 5's line is up, still zero focus");
        settingsSel = 5; SettingsAdjust(1); settingsSel = 5; SettingsAdjust(1); // the W3 double-toggle: off (the try) and back on, so the delivery can finish
        TickRange(9200, 17000, 200);
        Check(PawnGuideCursor() == 6, "WALK-FOCUS(b): stop 5 completes on its own row - the Settings walk stands at its language stop (separation: the Graphics act is a separate guide now, not a hop)");
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent on the Graphics record too, for the same reason
        settings.autopreset = 0; ApplyPreset(2); // a known tier standing, as in W3
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate(); Tick(17200); // the Graphics guide starts from its own row
        Check(strcmp(DlgId(), "guide_preset") == 0 && PawnGuideState() == 1, "WALK-FOCUS(b): the Graphics guide presents its first stop on its own page with zero focus notes - and the Settings guide still stands mid-run beside it (invariant I1)");
        graphicsSel = 0; GraphicsAdjust(1); TickRange(17400, 25000, 200);
        Check(PawnGuideGfxCursor() == 1, "WALK-FOCUS(b): G0 completes on its own row - each guide's chain carries itself on its own page");
        PawnDialogueStop();
    }
    {
        // (c) the whole walk with zero focus notes: if any stop
        // still waited for the player's mouse, the chain stalls
        // at it and the checks fail where it stopped.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // both jokes pre-spent: the chain itself is under test (the budget joke has pin (d))
        winW = 700; winH = 700;
        int t = 1000;
        auto step = [&]() { Tick(t); t += 200; };
        auto range = [&](int span) { TickRange(t, t + span, 200); t += span + 200; };
        ui = UI_SETTINGS; step();
        Check(strcmp(DlgId(), "walk_music") == 0, "WALK-FOCUS(c): stop 0 presents with zero focus notes");
        settingsSel = 0; SettingsAdjust(1); range(7000);
        Check(PawnGuideCursor() == 1 && strcmp(DlgId(), "walk_effects") == 0, "WALK-FOCUS(c): stop 1 is up - the chain carried itself");
        settingsSel = 1; SettingsAdjust(1); range(7000);
        Check(PawnGuideCursor() == 2 && strcmp(DlgId(), "walk_camera") == 0, "WALK-FOCUS(c): stop 2 is up");
        settingsSel = 2; SettingsAdjust(1); range(7000);
        Check(PawnGuideCursor() == 3 && strcmp(DlgId(), "walk_scene") == 0, "WALK-FOCUS(c): stop 3 is up");
        settingsSel = 3; SettingsAdjust(1); range(7000);
        Check(PawnGuideCursor() == 4 && strcmp(DlgId(), "walk_theme") == 0, "WALK-FOCUS(c): stop 4 is up");
        settingsSel = 4; SettingsAdjust(1); range(7000);
        Check(PawnGuideCursor() == 5 && strcmp(DlgId(), "guide_uianim") == 0, "WALK-FOCUS(c): stop 5 is up");
        settingsSel = 5; SettingsAdjust(1); settingsSel = 5; SettingsAdjust(1); range(7000); // off (the try) and back on, as in W3
        Check(PawnGuideCursor() == 6, "WALK-FOCUS(c): stop 5 completes - the Settings walk stands at its language stop (separation: no hop - the Graphics act is another guide, started below from its own row)");
        // The Graphics act, in the SAME world: the Settings guide
        // stands mid-run at S6 while the Graphics guide runs its
        // whole chain - invariant I1 in the chain's own terms.
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // pre-spent on the Graphics record too: the chain itself is under test
        settings.autopreset = 0; ApplyPreset(2); // a known tier standing: quality 2, as in W3
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate(); step();
        Check(strcmp(DlgId(), "guide_preset") == 0, "WALK-FOCUS(c): G0 presents on its own page, still zero focus");
        graphicsSel = 0; GraphicsAdjust(1); range(7000); step();
        Check(PawnGuideGfxCursor() == 1 && settings.quality == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED), "WALK-FOCUS(c): G1 presented itself and the accident performed inside the chain");
        range(10000);
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0 && PawnGuideGfxCursor() == 1, "WALK-FOCUS(c): the fused potato follows by itself");
        DismissViaClicks(); step();
        Check(PawnGuideGfxCursor() == 2, "WALK-FOCUS(c): the potato's dismissal completes G1");
        step();
        Check(strcmp(DlgId(), "guide_looks") == 0, "WALK-FOCUS(c): G2 is up");
        graphicsSel = 10; GraphicsAdjust(1); range(7000);
        Check(PawnGuideGfxCursor() == 3 && strcmp(DlgId(), "walk_shadows_piece") == 0, "WALK-FOCUS(c): G3 is up");
        graphicsSel = 1; GraphicsAdjust(1); range(7000);
        Check(PawnGuideGfxCursor() == 4 && strcmp(DlgId(), "walk_shadows_scene") == 0, "WALK-FOCUS(c): G4 is up");
        graphicsSel = 2; GraphicsAdjust(1); range(7000);
        Check(PawnGuideGfxCursor() == 5 && strcmp(DlgId(), "guide_done_gfx") == 0, "WALK-FOCUS(c): G4 completes - the Graphics closing line speaks on its own page (no recommendation: the Settings guide is mid-run, not unvisited)");
        DismissViaClicks(); step();
        Check(PawnGuideGfxState() == 2, "WALK-FOCUS(c): the closing line's dismissal completes the Graphics guide");
        // And the Settings chain resumes exactly where it stood:
        ui = UI_SETTINGS; step(); step();
        Check(strcmp(DlgId(), "walk_language_ask_ar") == 0, "WALK-FOCUS(c): back on Settings, S6 (the language stop) presents - the Settings chain never noticed the other guide's whole run");
        DriveLanguageBeat(t);
        t = g_LastTickMs + 200; // the beat drove its own copy of the clock; resync the chapter's
        Check(PawnGuideCursor() == 7 && strcmp(DlgId(), "guide_offswitch") == 0, "WALK-FOCUS(c) Step 3B: the beat completes the language stop - the chain REACHES S7, the Guider stop, with zero focus notes in the entire walk");
        DismissViaClicks(); step(); step();
        Check(strcmp(DlgId(), "walk_guider_ask") == 0 && PawnGuideCursor() == 7, "WALK-FOCUS(c): the ask follows the offswitch line - the beat's second line presents too");
        DismissViaClicks(); step(); step();
        Check(PawnGuideCursor() == 8 && strcmp(DlgId(), "walk_reset") == 0, "WALK-FOCUS(c): dismissing the ask advances the chain to S8 - the Reset stop presents with zero focus too");
        DismissViaClicks(); step(); step();
        Check(PawnGuideCursor() == 9 && strcmp(DlgId(), "walk_tour_row") == 0, "WALK-FOCUS(c): S9 is up - the walk's last stop");
        DismissViaClicks(); step(); step();
        Check(strcmp(DlgId(), "guide_done") == 0 && PawnGuideCursor() == 10 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "WALK-FOCUS(c): the last stop's dismissal lands the mark - the Settings walk closes itself");
        PawnDialogueStop();
    }
    {
        // (d) the budget joke's occasion, re-pinned at v1.98.2:
        // stop 6's COMPLETION, not its presentation - the
        // instruction leads, the change lands, and the aside
        // follows behind it, ahead of stop 7.
        GuideFixture(6); // the budget flag unset - the joke is the occasion under test
        winW = 700; winH = 700;
        settings.autopreset = 0; ApplyPreset(2); // a known tier standing, as in (b)
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0 && g_GuideRtG.stopPresented[0] && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "WALK-FOCUS(d): G0 presents guide_preset FIRST - no joke before it, its flag unset on the Graphics record, the stop's presented latch armed");
        graphicsSel = 0; GraphicsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideGfxCursor() == 1 && strcmp(DlgId(), "joke_budget") == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "WALK-FOCUS(d): the change completes G0 - and joke_budget presents behind it, its flag set at presentation on the Graphics record, G1 not yet up");
        DismissViaClicks(); Tick(9200); Tick(9400);
        Check(strcmp(DlgId(), "guide_quality") == 0 && PawnGuideGfxCursor() == 1, "WALK-FOCUS(d): the joke's dismissal hands the stage to G1");
        PawnDialogueStop();
    }
    {
        // (e) row equality intact: a change on a non-pending row
        // completes nothing, exactly as before the gate fell.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && g_GuideRtS.stopPresented[0], "WALK-FOCUS(e): setup - stop 0 presented itself");
        settingsSel = 1; SettingsAdjust(1); TickRange(1200, 6000, 200);
        Check(PawnGuideCursor() == 0 && !(g_Pawn.covered & 0x1) && !g_GuideRtS.stopLatched[0], "WALK-FOCUS(e): a change on a NON-pending row completes nothing - row equality intact with zero focus");
        PawnDialogueStop();
    }

    // ---------- v1.98.2 SNAP: a line in flight when animations flip off snaps complete ----------
    {
        // the primitive: a line mid-delivery + the flip ->
        // complete at the next tick, with no click on him
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete, "SNAP(a): setup - stop 0's line is mid-delivery (animations on)");
        settings.uianim = false; // the flip itself (the real adjust path is pin (b)'s)
        Tick(1200);
        Check(g_Dlg.complete && g_Dlg.revealed == g_Dlg.totalChars, "SNAP(a): with animations off, the in-flight line snaps complete at the next tick - no click, no freeze");
        settings.uianim = true;
        PawnDialogueStop();
    }
    {
        // the stop-5 drive: the walk's own casualty. Stop 5
        // presented; ONE toggle off through the real adjust
        // path; the walk advances to stop 6 unaided. (WALK-
        // FOCUS (b)/(c) drive this stop with the old double
        // toggle - off, then back on so the frozen delivery
        // could finish; the single toggle is the pin now.)
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && g_GuideRtS.stopPresented[5], "SNAP(b): setup - stop 5 is up");
        settingsSel = 5; SettingsAdjust(1); // animations off - the stop's own request
        Check(!settings.uianim && g_GuideRtS.stopLatched[5], "SNAP(b): the toggle lands and latches the stop");
        Tick(1200); Tick(1400);
        Check(PawnGuideCursor() == 6, "SNAP(b): the walk advances to stop 6 with NO click on Pawn - the frozen carry-on is alive");
        settings.uianim = true;
        PawnDialogueStop();
    }

    // ---------- v1.98.3 PEND: the latch arms at pending, not at presentation ----------
    {
        // (a) the owner's exact stall: stop 5 pending, and BOTH
        // flips (off, then back on) land before its line has
        // presented. Under the Wave 2 rule both were discarded
        // and the walk waited forever; now the latch stands on
        // the pending stop, the line still presents and delivers
        // in full, and the carry-on fires unaided. The marker
        // keeps its presentation arming throughout (pin (v),
        // asserted in this window and again at PEND(c)).
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in SNAP(b): the stop itself is under test
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 5; SettingsAdjust(1); // off - before any tick, before the line
        settingsSel = 5; SettingsAdjust(1); // back on - the round trip the owner made
        Check(settings.uianim && !g_GuideRtS.stopPresented[5] && g_GuideRtS.stopLatched[5], "PEND(a): both flips landed before the line presented - the latch stands on the pending stop");
        Check(PawnGuidePendingRow() == -1, "PEND(a): the marker is still absent in that window - it arms at presentation, not at pending");
        Tick(1000);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && g_GuideRtS.stopPresented[5] && PawnGuidePendingRow() == 5, "PEND(a): the line still presents in full - and the marker appears with the presentation, not before");
        int ft = 1200; while (ft <= 16000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); Tick(ft + 200);
        Check(PawnGuideCursor() == 6, "PEND(a): the line delivered in full and the walk carried on UNAIDED - the pre-presentation flips counted");
        PawnDialogueStop();
    }
    {
        // (b) the same pre-presentation flip at a Settings SLIDER
        // stop (stop 1, Effects volume)
        GuideFixture(1);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent: the stop itself is under test
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 1; SettingsAdjust(1); // the try, before the line
        Check(!g_GuideRtS.stopPresented[1] && g_GuideRtS.stopLatched[1], "PEND(b): the slider flip before presentation latches the pending stop");
        Tick(1000);
        Check(strcmp(DlgId(), "walk_effects") == 0 && g_GuideRtS.stopPresented[1], "PEND(b): stop 1's line still presents in full");
        int ft = 1200; while (ft <= 16000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); Tick(ft + 200);
        Check(PawnGuideCursor() == 2, "PEND(b): delivered in full, the walk carried on unaided");
        PawnDialogueStop();
    }
    {
        // (c) the same at a Graphics stop (stop 9, Piece shadows) -
        // and the marker's window asserted on the second page too
        GuideFixture(9); // separation: unified stop 9 is Graphics G3
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin idiom: spent (on the Graphics record now), else the finding-5 derivation owes the budget joke into this block's stage ahead of the stop
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        graphicsSel = 1; GraphicsAdjust(1); // the try, before the line
        Check(!g_GuideRtG.stopPresented[3] && g_GuideRtG.stopLatched[3] && PawnGuidePendingRow() == -1, "PEND(c): the Graphics flip before presentation latches the pending stop - and the marker is still absent");
        Tick(1000);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0 && g_GuideRtG.stopPresented[3] && PawnGuidePendingRow() == 1 && PawnGuidePendingRowPage() == UI_GRAPHICS, "PEND(c): G3 line presents in full, the marker with it");
        int ft = 1200; while (ft <= 16000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); Tick(ft + 200);
        Check(PawnGuideGfxCursor() == 4, "PEND(c): delivered in full, the walk carried on unaided");
        PawnDialogueStop();
    }
    {
        // (d) the flip lands while a JOKE holds the stage between
        // pending and presentation (the opening joke at stop 0)
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // the budget joke is not this block's business; the BUBBLE joke is the stage-holder and stays unspent
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "joke_bubble") == 0 && !g_GuideRtS.stopPresented[0], "PEND(d): setup - the opening joke holds the stage; stop 0 is pending, unpresented");
        settingsSel = 0; SettingsAdjust(1); // the flip lands during the joke
        Check(g_GuideRtS.stopLatched[0], "PEND(d): the flip during the joke latches the pending stop");
        DismissViaClicks(); Tick(1200); Tick(1400);
        Check(strcmp(DlgId(), "walk_music") == 0 && g_GuideRtS.stopPresented[0], "PEND(d): the joke dismissed, stop 0's line presents in full");
        int ft = 1600; while (ft <= 18000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); Tick(ft + 200);
        Check(PawnGuideCursor() == 1, "PEND(d): delivered in full, the walk carried on - the during-joke flip counted");
        PawnDialogueStop();
    }
    {
        // (e) the boundary: a flip on the NEXT stop's row while
        // the current stop pends banks nothing - for either stop
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 1; SettingsAdjust(1); // stop 1's row, while stop 0 pends, before any line
        Check(!g_GuideRtS.stopLatched[0] && !g_GuideRtS.stopLatched[1] && PawnGuideCursor() == 0, "PEND(e): a flip on the next stop's row counts for nothing - no banking across stops");
        Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0, "PEND(e): stop 0's line presents");
        settingsSel = 0; SettingsAdjust(1); // stop 0's own try, after presentation
        int ft = 1200; while (ft <= 16000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); Tick(ft + 200);
        Check(PawnGuideCursor() == 1 && strcmp(DlgId(), "walk_effects") == 0 && !g_GuideRtS.stopLatched[1], "PEND(e): stop 1 presents still owing its OWN change - the early flip was not banked for it");
        PawnDialogueStop();
    }
    {
        // (f) stop 7's plain case under the same rule: the
        // disposition already reads Already Low (written when the
        // stop became pending); a quality change lands BEFORE the
        // line presents - driven at a below-floor-unfit width, the
        // W7(e) window - and latches; the line then presents,
        // delivers in full, and the stop completes on the banked
        // change. (W7(i)'s first half is the neighbouring case:
        // no disposition yet - that change INITIALIZES it, and
        // this same latch now stands behind it; the forestall
        // cases (Eligible) are untouched, as W7(e)/(f) pin.)
        GuideFixture(7); // separation: unified stop 7 is Graphics G1
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // the sibling idiom (fix rounds 1-2): else the derivation owes the budget joke into this block's stage
        settings.quality = 0; g_Pawn.guideacc = 2; // Already Low, as the advance onto stop 7 wrote it
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        int unfitW = 0;
        for (int w = 690; w >= 100 && !unfitW; w -= 5) { winW = w; if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_quality", PCHIPS_NONE)) unfitW = w; }
        Check(unfitW > 0, "PEND(f): setup - a below-floor-unfit width exists for guide_quality");
        winW = unfitW; Tick(1000); // the stop cannot present at this width: the change below lands pre-presentation
        graphicsSel = 3; GraphicsAdjust(1); // quality 0 -> 1, before the line
        Check(settings.quality == 1 && !g_GuideRtG.stopPresented[1] && g_GuideRtG.stopLatched[1] && PawnGuideGfxCursor() == 1, "PEND(f): the pre-presentation quality change latches G1 plain case - the stop is still pending, its line unshown");
        winW = 700; Tick(1200);
        Check(strcmp(DlgId(), "guide_quality") == 0 && g_GuideRtG.stopPresented[1] && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT), "PEND(f): the line presents in full at a fitting width - no accident (the disposition was Already Low)");
        int ft = 1400; while (ft <= 18000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); Tick(ft + 200);
        Check(PawnGuideGfxCursor() == 2, "PEND(f): delivered in full, the stop completes on the banked change");
        PawnDialogueStop();
    }
    {
        // (g) fix round 1 — ChatGPT's P1 on v1.98.3, the owner's
        // rule verbatim ("hold it for its typing time, click
        // skips sooner"): stop 5 pending with animations ON, and
        // ONE flip OFF lands before the line presents. The latch
        // banks — and the line is then BORN COMPLETE, because
        // animations are off at its presentation. PEND(a) never
        // saw this shape (its round trip left animations ON, so
        // its line typed). Without the hold, the carry-on would
        // retire this line on the next tick, unread; with it,
        // the line stands for its full typing duration first.
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in PEND(a): the stop itself is under test
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 5; SettingsAdjust(1); // off - the banked change, before any tick, before the line
        Check(!settings.uianim && !g_GuideRtS.stopPresented[5] && g_GuideRtS.stopLatched[5], "PEND(g): the OFF flip lands pre-presentation - the latch stands on the pending stop");
        Tick(1000);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && g_GuideRtS.stopPresented[5] && g_Dlg.complete && g_GuideRtS.stopHoldLeftMs[5] == g_Dlg.totalChars * PAWN_TYPE_MS, "PEND(g): the line presents BORN COMPLETE with the hold standing - the P1's exact shape (fix round 2 re-pin: the hold is a remaining budget now; at presentation it stands in full)");
        int holdEnd = g_Dlg.startMs + g_Dlg.totalChars * PAWN_TYPE_MS;
        Tick(1200); Tick(2000); Tick(holdEnd - 200);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && PawnGuideCursor() == 5, "PEND(g): inside the hold window the instruction STANDS - the carry-on may not retire it unread");
        Tick(holdEnd + 200); Tick(holdEnd + 400);
        Check(PawnGuideCursor() == 6, "PEND(g): the typing duration spent, the carry-on fires unaided");
        settings.uianim = true;
        PawnDialogueStop();
    }
    {
        // (h) the held line, dismissed by a CLICK inside the
        // hold window: the click reaches the ordinary dismissal,
        // which advances behind the standing latch - the hold
        // gates only the automatic carry-on, never the player.
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in PEND(a)
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 5; SettingsAdjust(1); // off, pre-presentation
        Tick(1000);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && g_GuideRtS.stopHoldLeftMs[5] > 0, "PEND(h): setup - the held line is up");
        int holdEnd = g_Dlg.startMs + g_Dlg.totalChars * PAWN_TYPE_MS;
        ClickBubble(); // the line stands complete: one click dismisses it
        Tick(1200); Tick(1400);
        Check(PawnGuideCursor() == 6 && 1400 < holdEnd, "PEND(h): the click skipped the hold - the walk advanced well inside the window");
        settings.uianim = true;
        PawnDialogueStop();
    }
    {
        // (i) the animated mirror of (g): the latch pre-stands
        // (PEND(a)'s off->on round trip) but the line is born
        // TYPING - no hold is recorded, and the carry-on fires
        // at natural completion with no added wait.
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in PEND(a)
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 5; SettingsAdjust(1); // off
        settingsSel = 5; SettingsAdjust(1); // back on - animations stand at presentation
        Check(settings.uianim && g_GuideRtS.stopLatched[5] && !g_GuideRtS.stopPresented[5], "PEND(i): setup - the latch pre-stands, animations on");
        Tick(1000);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && !g_Dlg.complete && g_GuideRtS.stopHoldLeftMs[5] == 0, "PEND(i): the line is born typing - no hold is recorded");
        int startMs = g_Dlg.startMs, durMs = g_Dlg.totalChars * PAWN_TYPE_MS;
        int ft = 1200; while (ft <= 16000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); Tick(ft + 200);
        Check(PawnGuideCursor() == 6 && ft + 200 < startMs + 2 * durMs, "PEND(i): natural completion carries on at once - no second typing duration is added");
        PawnDialogueStop();
    }
    {
        // (j) the scope boundary: animations OFF throughout, the
        // line presents born complete with NO latch yet, and the
        // player's flip lands AFTER presentation - his own pace:
        // the carry-on is immediate, no hold. (The hold exists
        // only for a latch that stood before the line.)
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in PEND(a)
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settings.uianim = false; // off before the stop presents (the field set directly, as in SNAP(a))
        Tick(1000);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && g_Dlg.complete && !g_GuideRtS.stopLatched[5] && g_GuideRtS.stopHoldLeftMs[5] == 0, "PEND(j): setup - born complete, no latch yet, no hold");
        int holdEnd = g_Dlg.startMs + g_Dlg.totalChars * PAWN_TYPE_MS;
        settingsSel = 5; SettingsAdjust(1); // the flip lands now - after presentation (and turns animations back on)
        Check(g_GuideRtS.stopLatched[5], "PEND(j): the post-presentation flip latches");
        Tick(1200); Tick(1400);
        Check(PawnGuideCursor() == 6 && 1400 < holdEnd, "PEND(j): the carry-on is immediate - the player's own pace is never held");
        PawnDialogueStop();
    }
    {
        // (k) fix round 2 — ChatGPT's P1 on fix round 1: round
        // 1's hold was a boolean, cleared at every suspension,
        // capture and reshow on the assumption a restored line
        // was already read. An interruption landing BEFORE the
        // interval elapsed broke it: the line restored finished,
        // the hold was gone, the carry-on retired it on the
        // next tick — one rendered frame of reading time. The
        // hold is a remaining presented-time budget now: this
        // block presents the (g) shape, leaves the family 400 ms
        // into the interval, spends a long absence away (wall
        // clock does not count), returns — and the restored line
        // stands for exactly what is left before it carries on.
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in PEND(g)
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 5; SettingsAdjust(1); // off - the banked change, before the line
        Tick(1000);
        int durMs = g_Dlg.totalChars * PAWN_TYPE_MS;
        Check(strcmp(DlgId(), "guide_uianim") == 0 && g_GuideRtS.stopHoldLeftMs[5] == durMs, "PEND(k): setup - the held line is up, the full typing budget stands");
        Tick(1300);
        Check(strcmp(DlgId(), "guide_uianim") == 0 && PawnGuideCursor() == 5, "PEND(k): 300 ms in, the line stands inside its hold");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1400); // leaving the family suspends the show - and banks the stretch [1000, 1400]
        Check(!g_Dlg.active && g_GuideRtS.suspended && g_GuideRtS.stopHoldLeftMs[5] == durMs - 400, "PEND(k): the exit BANKED the presented stretch - the budget keeps the remainder");
        Tick(5000); // a long absence, still away
        Check(g_GuideRtS.stopHoldLeftMs[5] == durMs - 400, "PEND(k): wall-clock time away spends nothing - the budget is untouched");
        ui = UI_SETTINGS; Tick(5400); // the return: the finished line restores
        Check(g_Dlg.active && strcmp(DlgId(), "guide_uianim") == 0 && PawnGuideCursor() == 5, "PEND(k): restored on return, the instruction stands again");
        int restoredDeadline = 5400 + (durMs - 400);
        Tick(restoredDeadline - 200);
        Check(g_Dlg.active && strcmp(DlgId(), "guide_uianim") == 0 && PawnGuideCursor() == 5, "PEND(k): inside the REMAINING interval the restored line still stands - the interruption bought it no early grave");
        Tick(restoredDeadline + 200); Tick(restoredDeadline + 400);
        Check(PawnGuideCursor() == 6, "PEND(k): the accumulated presented time reached the typing duration - the carry-on fires unaided");
        settings.uianim = true;
        PawnDialogueStop();
    }
    {
        // (k2) the same shape through the switch-off capture:
        // the flip banks the stretch into the record, the return
        // restores the line with its remaining interval — and a
        // CLICK during the restored hold still skips it outright
        // (the owner's rule's second half, on a restored line).
        GuideFixture(5);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in PEND(g)
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        settingsSel = 5; SettingsAdjust(1); // off, pre-presentation
        Tick(1000);
        int durMs = g_Dlg.totalChars * PAWN_TYPE_MS;
        Check(strcmp(DlgId(), "guide_uianim") == 0 && g_GuideRtS.stopHoldLeftMs[5] == durMs, "PEND(k2): setup - the held line is up, the full typing budget stands");
        Tick(1200); // 200 ms presented
        FlipOffDirect(); // v1.98.5: driven directly (the lock refuses the row flip mid-guide) - the capture banks the stretch at the last tick's clock
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.delivery == GINT_DELIVERY_COMPLETED && g_GuideRtS.stopHoldLeftMs[5] == durMs - 200, "PEND(k2): the switch-off capture BANKED the presented stretch - the budget kept the remainder");
        PawnSettingsRowAdjust(7, 1); // back on
        Tick(1600); // the return order restores the finished line
        Check(g_Dlg.active && strcmp(DlgId(), "guide_uianim") == 0 && PawnGuideCursor() == 5 && g_GuideRtS.stopHoldLeftMs[5] == durMs - 200, "PEND(k2): restored with its remaining interval intact - no fresh duration, none lost");
        ClickBubble(); // the player skips the restored hold himself
        Tick(1800); Tick(2000);
        Check(PawnGuideCursor() == 6 && 2000 < 1600 + (durMs - 200), "PEND(k2): the click skipped the restored hold - the walk advanced well inside the remaining window");
        settings.uianim = true;
        PawnDialogueStop();
    }

    // ---------- v1.98.2 ARM: the reset confirm window dies with its lapse and its page ----------
    {
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowActivate(8); // arm
        Check(g_ResetConfirmUntilMs > 0 && StatusIs("reset the Guider? activate again to confirm"), "ARM(a): setup - the first press arms and posts the confirm note");
        Tick(1000 + PAWN_RESET_CONFIRM_MS + 400); // past the window, still on Settings
        Check(g_ResetConfirmUntilMs == 0 && PawnStatusView()[0] == 0, "ARM(a): the window lapses unconsumed - the arm cancels and its own note clears with it");
        PawnSettingsRowActivate(8); // a later press re-arms instead of confirming
        Check(g_Pawn.consent == 1 && g_ResetConfirmUntilMs > 0 && StatusIs("reset the Guider? activate again to confirm"), "ARM(a): the press after the lapse re-arms - no reset ran");
        ui = UI_GRAPHICS; Tick(6600); // the hop, inside the fresh window
        Check(g_ResetConfirmUntilMs == 0 && PawnStatusView()[0] == 0, "ARM(b): hopping to Graphics cancels the arm and clears the note - the shared footer carries nothing to the wrong page");
        ui = UI_SETTINGS; Tick(6800);
        PawnSettingsRowActivate(8);
        Check(g_Pawn.consent == 1 && g_ResetConfirmUntilMs > 0, "ARM(b): back on Settings, the press re-arms (the hop ate the first arm) - still no reset");
        PawnSettingsRowActivate(8); // inside the fresh window: the real confirm
        Check(g_Pawn.consent == 0, "ARM(c): a second press inside a live window still confirms and resets (the pre-existing settings pin's path, re-verified under the new discipline)");
        PawnStatusDismiss();
    }

    // ---------- Step 2 fix round F6: a LIVE derived condition survives dismissal-by-name, and a derived identity cannot be posted ----------
    {
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowActivate(8); // arm - the condition genuinely stands this time
        Check(g_ResetConfirmUntilMs > 0 && StatusIs("reset the Guider? activate again to confirm"), "F6(fix): setup - the reset-arm condition is live");
        PawnStatusDismissIfPost(POST_COND_RESET_ARM); // naming the derived identity reaches the transient store only
        Check(g_ResetConfirmUntilMs > 0 && StatusIs("reset the Guider? activate again to confirm"), "F6(fix): the live condition survives DismissIfPost(POST_COND_RESET_ARM)");
        PawnStatusPost(POST_COND_RESET_ARM); // and the derived identity cannot be planted as a transient either
        Tick(1000 + PAWN_RESET_CONFIRM_MS + 400); // the window lapses on its own schedule
        Check(g_ResetConfirmUntilMs == 0 && PawnStatusView()[0] == 0, "F6(fix): after the lapse nothing resurfaces - the attempted post stored nothing");
        PawnStatusPost(POST_COND_TOUR_PAUSED);
        Check(PawnStatusView()[0] == 0, "F6(fix): POST_COND_TOUR_PAUSED cannot be posted either");
        PawnStatusDismiss();
    }

    // ---------- v1.98.2 TRYPRESS: S8's guided press ----------
    {
        GuideFixture(11);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_reset") == 0 && g_GuideRtS.stopPresented[8], "TRYPRESS(a): setup - S8 is up, its line presented");
        PawnState before = g_Pawn;
        PawnSettingsRowActivate(8); // the guided press, while his line is still up
        Check(g_Pawn.consent == before.consent && g_Pawn.enabled == before.enabled && g_Pawn.defer == before.defer
              && g_Pawn.lang == before.lang && g_Pawn.tour == before.tour && g_Pawn.beat == before.beat
              && g_Pawn.resetArmed == before.resetArmed && g_Pawn.guide == before.guide && g_Pawn.stats == before.stats
              && g_Pawn.covered == before.covered && g_Pawn.guideacc == before.guideacc,
              "TRYPRESS(a): the guided press leaves the whole record field-for-field identical - no reset, no arm");
        Check(g_ResetConfirmUntilMs == 0 && PawnStatusView()[0] == 0, "TRYPRESS(a): no confirm window opens and no status is written");
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && g_GuideRtS.show == GSHOW_RESET_TRIED, "TRYPRESS(a): the tried line takes the stage from walk_reset");
        PawnSettingsRowActivate(8); // a second press while his answer stands
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && g_ResetConfirmUntilMs == 0 && PawnGuideCursor() == 8, "TRYPRESS(a): a second press while the tried line stands is not a new experiment - no arm, no advance");
        DismissViaClicks(); Tick(1200); Tick(1400);
        Check(PawnGuideCursor() == 9, "TRYPRESS(a): the tried line's dismissal completes S8");
        PawnDialogueStop();
    }
    {
        // the forgiving fallback stands: dismissing walk_reset
        // without pressing completes the stop as it always did
        GuideFixture(11);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_reset") == 0, "TRYPRESS(b): setup - S8 is up");
        DismissViaClicks(); Tick(1200); Tick(1400);
        Check(PawnGuideCursor() == 9 && g_ResetConfirmUntilMs == 0, "TRYPRESS(b): a plain dismissal completes S8 unchanged - the try-press is an offer, not a demand");
        PawnDialogueStop();
    }
    {
        // v1.98.5: the not-yet-presented gap belongs to the
        // LOCK now, not the row: a press at S8 before its line
        // has presented is intercepted like any other mid-guide
        // press - it never arms, and at an unfit size its answer
        // is owed until the layout can carry it
        GuideFixture(11);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 160; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(!g_GuideRtS.stopPresented[8] && !g_Dlg.active, "TRYPRESS(c): setup - at a collapsed size S8 has not presented");
        PawnSettingsRowActivate(8);
        Check(g_ResetConfirmUntilMs == 0 && PawnStatusView()[0] == 0 && g_GuideRtS.lockedOwed, "TRYPRESS(c): a press before presentation is intercepted by the lock - no arm, no status, the tried answer is owed");
        winW = 700; winH = 700; Tick(1200);
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "TRYPRESS(c): at a fitting size the owed answer presents first, ahead of S8's own line");
        DismissAndAdvance(1400);
        Check(strcmp(DlgId(), "walk_reset") == 0 && g_GuideRtS.stopPresented[8], "TRYPRESS(c): its dismissal hands the stage back - S8 presents its own line at last");
        PawnDialogueStop();
    }
    {
        // v1.98.5: with only the OTHER page's guide running, the
        // Reset refuses by status - a reset would wipe a guide
        // mid-explanation across the pages (the Settings guide
        // running at another stop is the LOCK chapters' pin)
        GuideFixture(10);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowActivate(8);
        Check(g_ResetConfirmUntilMs == 0 && g_Pawn.consent == 1 && StatusIs("his Graphics guide is in progress - finish it first"), "TRYPRESS(d): with only the Graphics guide running, the press refuses by status and never arms");
        PawnStatusDismiss(); g_ResetConfirmUntilMs = 0;
        PawnDialogueStop();
    }

    // ---------- fix round 1 (P1) SESS: a Guider Reset does not re-arm the launch-lifetime reactions ----------
    {
        Stage3Fixture(); SimulateFreshLaunch();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(g_FamReact.active && strcmp(DlgId(), "react_offswitch") == 0, "SESS(a): setup - the off reaction fires on a fresh launch");
        DismissViaClicks(); Tick(1100);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 8);
        Check(g_FamReact.active && strcmp(DlgId(), "react_reset") == 0, "SESS(a): setup - the reset reaction fires on the same launch");
        DismissViaClicks(); Tick(1200);
        // a REAL Guider Reset through the ordinary path: the
        // row's two-press confirmation -> PawnRequestReset ->
        // the consume run, which reaches PawnRuntimeClear
        PawnSettingsRowActivate(8);
        Check(g_ResetConfirmUntilMs > 0, "SESS(b): setup - the first press arms the real confirmation");
        PawnSettingsRowActivate(8);
        Check(g_Pawn.consent == 0 && PawnGuideState() == 0, "SESS(b): the second press runs the real Reset - the record is back at its initial value");
        Check(g_OffReactSeen && g_ResetReactSeen, "SESS(b): both latches SURVIVE the Reset - PawnRuntimeClear no longer clears them (the P1's whole point)");
        // set up again, as a player does after a reset, and
        // hover both rows: neither reaction may fire again on
        // this launch - only a relaunch re-arms them (the focus
        // chapter's fresh-runtime pin)
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT); // the Stage 3 habitat: offer answered, guide not started
        SaveSettings();
        ui = UI_SETTINGS; Tick(2000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(!g_FamReact.active && strcmp(DlgId(), "react_offswitch") != 0, "SESS(c): after a Reset, the off row's hover is silent - the launch's one shot stays spent");
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 8);
        Check(!g_FamReact.active && strcmp(DlgId(), "react_reset") != 0, "SESS(c): after a Reset, the Reset row's hover is silent too");
        PawnStatusDismiss();
    }

    // ---------- fix round 1 (P1) TRYPRESS-OFF: no interception while the Guider is off ----------
    {
        // S8 presented; the player switches the Guider OFF
        // (the persisted record stays In Progress and the
        // presented flag survives the silence - the trap the P1
        // names) - the Reset row must be the row again
        GuideFixture(11);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_reset") == 0 && g_GuideRtS.stopPresented[8], "TRYPRESS-OFF(a): setup - S8 is up");
        FlipOffDirect(); // switch him off (v1.98.5: driven directly - the lock refuses the row flip mid-guide; the off state this block tests is the silence's own)
        Check(!g_Pawn.enabled && PawnGuideState() == 1 && g_GuideRtS.stopPresented[8], "TRYPRESS-OFF(a): he is off - and the record still reads In Progress with the stop's presented flag standing");
        PawnSettingsRowActivate(8); // the press the interception used to swallow
        Check(g_ResetConfirmUntilMs > 0 && StatusIs("reset the Guider? activate again to confirm"), "TRYPRESS-OFF(b): while he is off, the press ARMS for real - the ordinary confirmation flow, not the experiment");
        Check(g_GuideRtS.show != GSHOW_RESET_TRIED && strcmp(DlgId(), "walk_reset_tried") != 0, "TRYPRESS-OFF(b): the tried line never presents");
        PawnSettingsRowActivate(8); // inside the window: the real confirm
        Check(g_Pawn.consent == 0 && PawnGuideState() == 0, "TRYPRESS-OFF(c): the second press confirms and the real Reset runs");
        PawnStatusDismiss();
    }

    // ---------- fix round 1 (P2) TRYPRESS-INT: the full interruption record ----------
    {
        // the guided press clears the record's RESTORE
        // component naming S8, not only the live slot and
        // the show component. Construction (the W6(o) recipe at
        // S8): the stop's dismissal arms a pending
        // restoration (failed advance, refused reshow); a
        // switch-off adopts it into the record; back on, the
        // press lands while the component still stands there.
        GuideFixture(11);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_reset") == 0 && g_GuideRtS.stopPresented[8], "TRYPRESS-INT(a): setup - S8 is up");
        // the refused reshow: walk_reset fits at every VIABLE
        // Settings size, so the refusal comes from below the
        // span floor - the T9 pending-mark recipe (winW=200,
        // where the dismissal still processes and the finished
        // bubble's reshow is refused)
        Check(PawnFamilyPresentationFits(UI_SETTINGS, "walk_reset", PCHIPS_NONE), "TRYPRESS-INT(a): setup - walk_reset fits at the presentation size (700)");
        winW = 639; winH = 700;
        Check(!PawnFamilyPresentationFits(UI_SETTINGS, "walk_reset", PCHIPS_NONE), "TRYPRESS-INT(a): setup - at 200 wide walk_reset's reshow is refused (span below the floor)");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        DismissViaClicks(); Tick(1200); Tick(1300);
        Check(g_GuideRtS.pendingRestore && g_GuideRtS.pendingStop == 8, "TRYPRESS-INT(a): setup - the dismissal's restoration pends for S8 (failed advance, refused reshow)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        FlipOffDirect(); // off: the record adopts the restoration
        Check(g_GuideRtS.interrupt.hasRestore && g_GuideRtS.interrupt.restoreKind == GSHOW_CHAPTER && g_GuideRtS.interrupt.restoreStop == 8 && !g_GuideRtS.pendingRestore, "TRYPRESS-INT(a): the flip adopted S8's restoration into the record's restore component");
        PawnSettingsRowAdjust(7, 1); // back on - no tick: the component still stands in the record
        g_GuideRtS.interrupt.hasLater = true; PawnGuideInterruptSyncActive(g_GuideRtS); // an unrelated component, held alongside: not this stop's to clear
        winW = 700; winH = 700;
        PawnSettingsRowActivate(8); // the guided press
        Check(!g_GuideRtS.interrupt.hasRestore && g_GuideRtS.interrupt.hasLater, "TRYPRESS-INT(b): the press clears the restore component naming S8 - and leaves the unrelated acknowledgement component standing");
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && g_GuideRtS.show == GSHOW_RESET_TRIED, "TRYPRESS-INT(b): the tried line takes the stage");
        Tick(1400); Tick(1600);
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && !g_GuideRtS.pendingRestore, "TRYPRESS-INT(b): no resurrection - the cleared restoration does not re-arm behind the answer (service step 1 has nothing to hand back)");
        DismissViaClicks(); Tick(1800); Tick(2000);
        Check(PawnGuideCursor() == 9, "TRYPRESS-INT(b): the tried line's dismissal completes S8 as usual");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }
    {
        // the tried line held in the record counts as the
        // answer standing: a switch-off captures it like any
        // show; back on, a press landing before the return
        // order serves it is consumed silently - the press
        // itself presents nothing, and the held component
        // resumes through its own step, untouched.
        GuideFixture(11);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_reset") == 0, "TRYPRESS-INT(c): setup - S8 is up");
        PawnSettingsRowActivate(8); // the guided press
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && g_GuideRtS.show == GSHOW_RESET_TRIED, "TRYPRESS-INT(c): setup - the tried line stands");
        FlipOffDirect(); // off: the capture takes the show
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.showKind == GSHOW_RESET_TRIED && !g_Pawn.enabled, "TRYPRESS-INT(c): the flip captured the tried line into the record's show component");
        PawnSettingsRowAdjust(7, 1); // back on - no tick: the component still stands
        PawnSettingsRowActivate(8); // the press
        Check(!g_Dlg.active && g_ResetConfirmUntilMs == 0 && g_Pawn.consent == 1 && g_GuideRtS.interrupt.hasShow, "TRYPRESS-INT(c): the press is consumed silently - it presents nothing, arms nothing, resets nothing, and the held answer stands");
        Tick(1200);
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && !g_GuideRtS.interrupt.hasShow, "TRYPRESS-INT(c): on return the held tried line resumes through step 3, exactly once");
        DismissViaClicks(); Tick(1400); Tick(1600);
        Check(PawnGuideCursor() == 9, "TRYPRESS-INT(c): its dismissal completes S8");
        PawnDialogueStop();
    }

    // ---------- fix round 1 (P2) TRYPRESS-ARM: a standing real arm dies at the interception ----------
    {
        // v1.98.5 re-drive: the gap press that used to arm
        // mid-guide is the lock's now (TRYPRESS(c) pins that
        // side), so the standing arm is set BEFORE the run
        // starts and the guide begins inside its window. The
        // block's subject is unchanged: a standing real arm
        // dies at the interception - it never confirms
        // underneath it.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowActivate(8); // the real press: no guide runs yet
        Check(g_ResetConfirmUntilMs > 0 && StatusIs("reset the Guider? activate again to confirm"), "TRYPRESS-ARM(a): the pre-guide press arms for real");
        PawnGuideWrite(1, 8, true); SaveSettings(); // the guide starts at S8, inside the window
        Tick(1200); // the stop presents; the 4 s window still stands
        Check(strcmp(DlgId(), "walk_reset") == 0 && g_GuideRtS.stopPresented[8] && g_ResetConfirmUntilMs > 0, "TRYPRESS-ARM(a): S8 presents with the real arm still standing underneath");
        PawnSettingsRowActivate(8); // the guided press
        Check(g_ResetConfirmUntilMs == 0 && PawnStatusView()[0] == 0, "TRYPRESS-ARM(b): the guided press CANCELS the standing arm and clears its note - no live confirmation is left behind");
        Check(strcmp(DlgId(), "walk_reset_tried") == 0 && g_Pawn.consent == 1, "TRYPRESS-ARM(b): the tried line stands and no reset ran");
        DismissViaClicks(); Tick(1400); Tick(1600);
        Check(PawnGuideCursor() == 9, "TRYPRESS-ARM(b): the stop completes as usual");
        PawnSettingsRowActivate(8); // a later press, the guide still running
        Check(g_ResetConfirmUntilMs == 0 && strcmp(DlgId(), "walk_reset_tried") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "TRYPRESS-ARM(c): under the lock the next press is intercepted too - the cancelled window confirms nothing and no new arm opens while he explains");
        DismissViaClicks(); Tick(1800); Tick(2000);
        EndGuideDirectS(); // the run is over (driven directly - the row's End is locked too)
        PawnSettingsRowActivate(8);
        Check(g_ResetConfirmUntilMs > 0 && g_Pawn.consent == 1 && StatusIs("reset the Guider? activate again to confirm"), "TRYPRESS-ARM(c): with the guide over, the next press re-arms from scratch");
        PawnStatusDismiss(); g_ResetConfirmUntilMs = 0;
        PawnDialogueStop();
    }

    // ---------- fix round 1 (P2) JOKE-RESTART: the budget-joke obligation survives a restart ----------
    {
        // complete G0 through the real path (the advance
        // commits; the joke presents and sets its flag in
        // memory - but no save lands behind that set, so the
        // FILE still holds the flag unset: the exact record a
        // close in the interval leaves). Reload in the suite's
        // restart shape and the derivation must owe the joke
        // again, ahead of G1.
        GuideFixture(6); // the budget flag unset
        winW = 700; winH = 700;
        settings.autopreset = 0; ApplyPreset(2); // a known tier standing, as in WALK-FOCUS (d)
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "JOKE-RESTART(a): setup - G0 is up, its joke flag unset");
        graphicsSel = 0; GraphicsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideGfxCursor() == 1 && strcmp(DlgId(), "joke_budget") == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "JOKE-RESTART(a): setup - G0 completed and the joke presented (the no-restart path)");
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings(); // the restart, from the written record
        Check(PawnGuideGfxState() == 1 && PawnGuideGfxCursor() == 1 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET) && !g_GuideRtG.budgetJokeOwed, "JOKE-RESTART(b): after the restart the record stands at G1 with the joke flag unset and the runtime obligation gone - the loss the P2 names");
        ui = UI_GRAPHICS; Tick(10000);
        Check(g_GuideRtG.budgetJokeOwed || strcmp(DlgId(), "joke_budget") == 0, "JOKE-RESTART(c): the service DERIVES the obligation from the record - the joke is owed again");
        Check(strcmp(DlgId(), "joke_budget") == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "JOKE-RESTART(c): the joke presents ahead of G1 and its flag stands set - not re-owed twice");
        DismissViaClicks(); Tick(10200); Tick(10400);
        Check(strcmp(DlgId(), "guide_quality") == 0 && PawnGuideGfxCursor() == 1, "JOKE-RESTART(d): the joke's dismissal hands the stage to G1, as in the no-restart path");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- Phase 3 stage 2 fix round: the collapsed layout (P1) ----------
    {
        // a due offer at a collapsed size: no dialogue, no
        // chips, no blips - no presence and no guide activity
        // at all - and the question presents the moment a
        // viable size returns
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 160; winH = 700;
        ui = UI_SETTINGS;
        g_BlipCount = 0; g_BlipSubmit = CountingBlipSubmit;
        Tick(1000); Tick(1400); Tick(2000);
        Check(!g_Dlg.active && !PawnChipsVisible() && g_BlipCount == 0, "collapse: a due offer at 160x700 speaks nothing, shows no chips, fires no blips");
        Check(!PawnFamilyPresent() && PawnGuideOffer() == 0, "collapse: no presence, and nothing is recorded on his behalf");
        winW = 700;
        Tick(2400);
        Check(strcmp(DlgId(), "guide_offer") == 0, "collapse: the question presents once the size is viable again");
        PawnDialogueStop();
        g_BlipSubmit = PlaySfxGenerated;
        // chapter 4 at its target focus with the layout
        // collapsed: the accident must not perform - a setting
        // is never saved by a Pawn who is not on screen to
        // explain it
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1; // Eligible, as the advance onto G1 would have written it
        winW = 160; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000); Tick(1400);
        Check(settings.quality == 2 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && !g_Dlg.active, "collapse: G1 at its focus performs no accident and speaks no line at 160x700");
        winW = 700;
        Tick(1800);
        Check(settings.quality == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && strcmp(DlgId(), "guide_quality") == 0, "collapse: restored to a viable size, the accident performs and G1 speaks");
        PawnDialogueStop();
        // a line cut by the collapse mid-delivery: the show
        // suspends and stops - no invisible delivery - and
        // restoring the size re-speaks it (the no-repeat rule,
        // applied to the collapse as to a departure)
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // the jokes are other chapters' business
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete, "collapse: a fresh stop line is mid-delivery");
        g_BlipCount = 0; g_BlipSubmit = CountingBlipSubmit;
        winW = 160;
        Tick(1200); TickRange(1600, 6000, 400);
        Check(!g_Dlg.active && g_GuideRtS.suspended && g_BlipCount == 0, "collapse: shrinking mid-line suspends and stops the show - no invisible delivery, no blips");
        winW = 700;
        Tick(6400);
        Check(g_Dlg.active && !g_Dlg.complete && strcmp(DlgId(), "walk_music") == 0, "collapse: restoring the size re-speaks the cut line");
        g_BlipSubmit = PlaySfxGenerated;
        DismissAndAdvance(6600);
        Check(PawnGuideCursor() == 0 && !g_Dlg.active, "collapse Wave 2: the re-spoken TRY line's dismissal alone does not advance (section 5.2.2)");
        settingsSel = 0; SettingsAdjust(1); Tick(6800);
        Check(PawnGuideCursor() == 1, "collapse Wave 2: a change on its own row after the re-presentation advances it");
        winW = 700; winH = 700;
    }

    // ---------- v1.97 diff-review fix round: chapter 4 at a below-floor-unfit size ----------
    {
        // the layout is VIABLE (he is present, the service runs)
        // but guide_quality does not FIT it: the chapter must not
        // partially start - no accident, no flags, no line -
        // until the layout fits (diff review P2: the accident
        // previously ran ahead of the chapter's fit check)
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1;
        winH = 700;
        ui = UI_GRAPHICS;
        int unfitW = 0; // found mechanically: the widest Graphics width that is still viable while guide_quality does not fit it
        for (int w = 690; w >= 100 && !unfitW; w -= 5) { winW = w; if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_quality", PCHIPS_NONE)) unfitW = w; }
        Check(unfitW > 0, "accident unfit: setup - a below-floor-unfit width exists for guide_quality on Graphics");
        winW = unfitW;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000); Tick(1400);
        Check(settings.quality == 2 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && !g_GuideRtG.accidentTried && !g_Dlg.active,
              "accident unfit: a below-floor-unfit layout performs NO accident - quality and accident flags untouched, the stop has not started");
        winW = 700;
        Tick(1800);
        Check(settings.quality == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED) && strcmp(DlgId(), "guide_quality") == 0,
              "accident unfit: at a fitting size the accident performs and G1 speaks");
        PawnDialogueStop();
        settings.quality = 1;
        winW = 700; winH = 700;
    }

    // ---------- Phase 3 stage 2 fix round: the show's home page (P2) ----------
    {
        // a chapter show carried to the wrong family page by a
        // hop no tick observed in between: home is enforced on
        // the tick that finds it there - it suspends and waits
        GuideFixture(1);
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_effects") == 0, "wrong page: stop 1 is up on Settings");
        ui = UI_GRAPHICS; // the hop itself: NO tick runs anywhere in between
        Tick(1200);
        Check(!g_Dlg.active && g_GuideRtS.suspended, "wrong page: the tick on Graphics suspends the Settings stop instead of leaving it standing there");
        Tick(1400);
        Check(!g_Dlg.active, "wrong page: it stays down while its home page is away");
        ui = UI_SETTINGS; Tick(1600);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_effects") == 0, "wrong page: back on Settings it resumes");
        PawnDialogueStop();
        // the offer, same hop: suspended - and present nowhere
        // while it waits, its presence being Settings-only
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0 && PawnFamilyPresent(), "wrong page: the offer is up and present on Settings");
        ui = UI_GRAPHICS; // again, no tick in between
        Tick(1200);
        Check(!g_Dlg.active && g_GuideRtS.suspended && !PawnFamilyPresent(), "wrong page: on Graphics the offer suspends and grants no presence");
        ui = UI_SETTINGS; Tick(1400);
        Check(strcmp(DlgId(), "guide_offer") == 0 && PawnFamilyPresent(), "wrong page: back on Settings the question resumes, presence with it");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- Phase 3 stage 2 fix round 2: the pre-tick home boundary (P2) ----------
    {
        // the round-1 tests above tick first and watch the
        // service suspend the stranded show. These never tick
        // in the gap: the hop happens, and the DRAW and CLICK
        // surfaces are exercised while the show still stands
        // unsuspended - the boundary itself must refuse. The
        // figure's presence is not gated: he stands on both
        // pages while the guide runs.
        //
        // the offer: up on Settings, its bubble and chips drawn
        // there; hop to Graphics; the stale chip and bubble
        // rects must not answer, and a fresh draw on Graphics
        // must show neither
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0 && PawnFamilyPresent(), "pre-tick: the offer is up and present on Settings");
        DrawOnce();
        Check(g_BubShownValid && g_ChipCount == 2, "pre-tick: on Settings the offer's bubble and both chips are drawn");
        float chip6x = 0, chip6y = 0, bubCx = 0, bubCy = 0;
        for (int i = 0; i < g_ChipCount; i++)
            if (g_Chips[i].id == 6) { chip6x = (g_Chips[i].x0 + g_Chips[i].x1) / 2; chip6y = (g_Chips[i].y0 + g_Chips[i].y1) / 2; }
        bubCx = (g_BubShown[0] + g_BubShown[2]) / 2; bubCy = (g_BubShown[1] + g_BubShown[3]) / 2;
        ClickBubble(); // complete the line on its home page, so a stray dismissal in the gap is observable
        Check(g_Dlg.active && g_Dlg.complete, "pre-tick: the offer line stands completed on Settings");
        ui = UI_GRAPHICS; // the hop itself: NO tick, NO draw anywhere in between
        Check(PawnFamilyPresent(), "pre-tick: the figure's presence stands on Graphics - only the show is gated");
        PawnClickAt(chip6x, chip6y); // the stale Now chip, exactly where Settings drew it
        Check(PawnGuideState() == 0 && g_GuideRtS.show == GSHOW_OFFER && g_GuideRtS.offerUp, "pre-tick: the stale Now chip answers nothing on Graphics - the offer is still unanswered");
        PawnClickAt(bubCx, bubCy); // the stale bubble rect
        Check(g_Dlg.active && strcmp(DlgId(), "guide_offer") == 0, "pre-tick: the stale bubble rect does not dismiss the offer on Graphics");
        DrawOnce();
        Check(!g_BubShownValid && g_ChipCount == 0, "pre-tick: a draw on Graphics shows no bubble and no chips for the Settings offer");
        Check(!ClickChip(6) && !ClickChip(7) && !ClickBubble(), "pre-tick: neither chip nor bubble takes a click on the wrong page");
        Check(PawnGuideState() == 0 && g_Dlg.active, "pre-tick: after every refused surface the offer still stands unanswered");
        Tick(1200);
        Check(!g_Dlg.active && g_GuideRtS.suspended && !PawnFamilyPresent(), "pre-tick: the tick then suspends the offer as before");
        ui = UI_SETTINGS; Tick(1400);
        Check(strcmp(DlgId(), "guide_offer") == 0 && PawnFamilyPresent(), "pre-tick: back on Settings the question resumes as before");
        PawnDialogueStop();
        // a chapter line, same hop: mid-delivery on Settings,
        // and on Graphics - before any tick - its bubble is
        // neither drawn nor clickable, and a click at the rect
        // Settings drew cannot even complete it
        GuideFixture(1);
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_effects") == 0 && !g_Dlg.complete, "pre-tick: stop 1 is mid-delivery on Settings");
        DrawOnce();
        Check(g_BubShownValid, "pre-tick: on Settings the stop's bubble is drawn");
        bubCx = (g_BubShown[0] + g_BubShown[2]) / 2; bubCy = (g_BubShown[1] + g_BubShown[3]) / 2;
        ui = UI_GRAPHICS; // again, no tick and no draw in between
        PawnClickAt(bubCx, bubCy); // the stale bubble rect
        Check(g_Dlg.active && !g_Dlg.complete && strcmp(DlgId(), "walk_effects") == 0, "pre-tick: the stale bubble rect cannot complete or dismiss the stop on Graphics");
        DrawOnce();
        Check(!g_BubShownValid && g_ChipCount == 0, "pre-tick: a draw on Graphics shows no bubble for the Settings stop");
        Check(!ClickBubble(), "pre-tick: the stop's bubble takes no click on the wrong page");
        Tick(1200);
        Check(!g_Dlg.active && g_GuideRtS.suspended, "pre-tick: the tick then suspends the stranded stop as before");
        ui = UI_SETTINGS; Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_effects") == 0, "pre-tick: back on Settings the stop resumes as before");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- Wave 2: a dismissed show's processing is home-bound (the v1.97 P2, at stop 13) ----------
    {
        // The boundary guards a show while its line is UP. These
        // guard what its dismissal TRIGGERS: at stop 13 the
        // offswitch line's dismissal is what speaks the ask - a
        // durable sequence that belongs on Settings. The dismissal
        // stays pending - not lost, not consumed - and the return
        // home processes it with no second dismissal asked.
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "pending dismissal: stop 13's line is up on Settings");
        DismissViaClicks(); // dismissed on its home page; no tick has processed it yet
        Check(!g_Dlg.active && g_GuideRtS.show == GSHOW_CHAPTER, "pending dismissal: the dismissed stop awaits processing");
        ui = UI_GRAPHICS; // the hop itself: NO tick runs anywhere in between
        Tick(1200);
        Check(!(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && !g_Dlg.active, "pending dismissal: the tick on Graphics speaks no ask and writes no mark");
        Check(g_GuideRtS.show == GSHOW_CHAPTER && PawnGuideCursor() == 7, "pending dismissal: the show stays pending on the wrong page - the dismissal is not consumed (the Graphics tick's shadow pass runs only the offer's dismissal processing, section 3.2 - the ask waits for its own page)");
        Tick(1400);
        Check(!(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && !g_Dlg.active, "pending dismissal: further ticks on Graphics still process nothing");
        ui = UI_SETTINGS; Tick(1600);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0 && PawnGuideCursor() == 7 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "pending dismissal: back on Settings the same dismissal is processed - the ask is spoken, the walk still unmarked");
        DismissAndAdvance(1800);
        Check(strcmp(DlgId(), "walk_reset") == 0 && PawnGuideCursor() == 8 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "pending dismissal Step 3B: the ask's dismissal advances to the Reset stop - the mark has moved to the last stop's dismissal");
        DismissAndAdvance(2000);
        Check(strcmp(DlgId(), "walk_tour_row") == 0 && PawnGuideCursor() == 9 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "pending dismissal: the tour stop follows - the walk's last, still unmarked");
        DismissAndAdvance(2200);
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "pending dismissal Step 3B: the last stop's dismissal lands the mark and guide_done follows");
        DismissAndAdvance(8200);
        Check(strcmp(DlgId(), "joke_complaints") == 0, "pending dismissal: the closing sequence continues normally");
        DismissAndAdvance(8400);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "pending dismissal: the recommendation follows the closing joke (separation section 9 - the Graphics guide is unvisited in this fixture)");
        DismissAndAdvance(8600);
        Check(PawnGuideState() == 2 && (g_Pawn.guide & PAWN_GUIDE_FLAG_NATURAL), "pending dismissal: the guide completes, naturally");
        // the complaints transition, same shape: guide_done
        // dismissed on Settings, hop, tick on Graphics - the
        // one-shot must not be consumed and the joke must not
        // start away from its home; on return it proceeds
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        DismissAndAdvance(1200); // the offswitch line processed at home: the ask stands
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "complaints pending: the ask is up on Settings");
        DismissAndAdvance(1400); // the ask processed at home: the Reset stop's line stands
        Check(strcmp(DlgId(), "walk_reset") == 0 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "complaints pending Step 3B: the ask advances to the Reset stop - no mark yet");
        DismissAndAdvance(1600); // the Reset line: S8 completes
        DismissAndAdvance(1800); // the tour line: the mark lands at its dismissal
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "complaints pending: guide_done is up on Settings");
        DismissViaClicks(); // dismissed at home, unprocessed
        Check(!g_Dlg.active && g_GuideRtS.show == GSHOW_DONE, "complaints pending: the dismissed done line awaits processing");
        ui = UI_GRAPHICS; // again, no tick in between
        Tick(7800);
        Check(!(g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS) && !g_Dlg.active && PawnGuideState() == 1, "complaints pending: the tick on Graphics consumes no one-shot, starts no joke, completes nothing");
        Check(g_GuideRtS.show == GSHOW_DONE, "complaints pending: the done show stays pending on the wrong page");
        ui = UI_SETTINGS; Tick(8000);
        Check((g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS) && strcmp(DlgId(), "joke_complaints") == 0, "complaints pending: back on Settings the dismissal is processed and the joke starts at home");
        DismissAndAdvance(8200);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "complaints pending: the recommendation follows the closing joke (separation section 9)");
        DismissAndAdvance(8400);
        Check(PawnGuideState() == 2, "complaints pending: the guide completes");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- Phase 3 stage 2: silence, End, and failed advances ----------
    {
        // switching him off mid-guide stops his line (jokes
        // included) and keeps his progress
        GuideFixture(0);
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(strcmp(DlgId(), "joke_bubble") == 0, "silence: the opening joke is up");
        FlipOffDirect(); // v1.98.5: driven directly - the lock refuses the row flip mid-guide
        Check(!g_Dlg.active && PawnGuideState() == 1 && PawnGuideCursor() == 0, "silence: off stops the joke line and keeps the guide's progress");
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.showId && strcmp(g_GuideRtS.interrupt.showId, "joke_bubble") == 0, "W6(i): the switch-off CAPTURED the interrupted line into the interruption record (section 8.5) - capture is the first thing silence does");
        PawnSettingsRowAdjust(7, 1); // back on
        Tick(1200);
        Check(g_Dlg.active && strcmp(DlgId(), "joke_bubble") == 0 && !g_Dlg.complete && PawnGuideCursor() == 0, "W6(i): on return the captured joke is restored - re-spoken from the start, cut mid-delivery as it was; flipping his switch is still never a guide event (the cursor is unmoved)");
        DismissViaClicks(); Tick(1400);
        Check(strcmp(DlgId(), "walk_music") == 0 && PawnGuideCursor() == 0, "W6(i): dismissing the restored joke leaves the walk exactly where it was - stop 0's line follows on the guide's own initiative (v1.98.1)");
        // v1.98.5: End pressed while the joke stands is a
        // locked press - the joke is interrupted, the End
        // vector's own line answers, and the joke returns
        // behind it; nothing ends (the old pin - End stopping
        // the joke line on its way to Ended - died with the
        // End transaction the lock removed)
        GuideFixture(0);
        ui = UI_SETTINGS;
        Tick(1000);
        Check(strcmp(DlgId(), "joke_bubble") == 0, "end: the opening joke is up again in a fresh run");
        PawnSettingsRowAdjust(10, 1); // arm End
        PawnSettingsRowActivate(10);
        Check(PawnGuideState() == 1 && strcmp(DlgId(), "guide_locked_end") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "end: the locked press answers over the joke - the guide runs on, nothing ended");
        Tick(1200); // the service sees the answer standing (a dismissal is processed only for a seen show)
        DismissViaClicks(); Tick(1400); Tick(1600);
        Check(strcmp(DlgId(), "joke_bubble") == 0 && PawnGuideState() == 1, "end: behind the answer the interrupted joke is restored, and the walk is where it was");
        PawnDialogueStop();
        // §T4 (v1.97): a chapter advance behind a failed save - the
        // change lands on the pending covered chapter's target, the
        // advance's checked save fails: the latch stands, the line
        // does NOT reappear, and the cursor eventually advances
        // through the retry path without repeating the change
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0, "advance fail: stop 0 is up");
        DismissViaClicks(); Tick(1200);
        Check(PawnGuideCursor() == 0 && !g_Dlg.active, "advance fail Wave 2: dismissal alone leaves the TRY stop pending, waiting for its change");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        settingsSel = 0; SettingsAdjust(1); // the change lands; every save behind it fails
        Tick(1400); Tick(1440);
        Check(g_GuideRtS.stopLatched[0] && PawnGuideCursor() == 0 && !g_Dlg.active, "advance fail Wave 2: the latch stands behind the failed save, the cursor has not moved, and the fulfilled stop's line does NOT reappear");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        Tick(1600); Tick(1640);
        Check(PawnGuideCursor() == 1, "advance fail Wave 2: with saves healthy the retry advances the cursor - the player never repeats the change");
        // the mark behind a failed save: guide_done is never delivered unmarked
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the jokes are spent in this record's past (the sibling idiom) - else the finding-5 derivation owes the budget joke into this block's stage
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "mark fail: S7 line is up");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        DismissViaClicks(); Tick(1200); Tick(1240);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_guider_ask") == 0 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "mark fail: the ask still follows the offswitch line (speaking needs no save) - the mark itself is what waits");
        DismissViaClicks(); Tick(1400); Tick(1440);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_guider_ask") == 0 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && PawnGuideCursor() == 7, "mark fail Step 3B: a failed advance save restores the ASK finished instead of advancing unmarked (the mark itself moved to the last stop; the ask's own advance keeps the same discipline)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        DismissAndAdvance(1600);
        Check(strcmp(DlgId(), "walk_reset") == 0 && PawnGuideCursor() == 8 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "mark fail Step 3B: the retry lands the advance - the Reset stop's line follows, the mark still ahead");
        DismissAndAdvance(1800); // the Reset line: S8 completes
        DismissAndAdvance(2000); // the tour line: the mark lands at its dismissal
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "mark fail: the last stop's dismissal lands the mark and delivers guide_done behind it");
        DismissAndAdvance(8000); // the closing joke
        DismissAndAdvance(8200); // separation section 9: the recommendation (the Graphics guide is unvisited in this fixture)
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "mark fail: the recommendation follows the closing joke (separation section 9)");
        DismissAndAdvance(8400);
        Check(PawnGuideState() == 2, "mark fail: the sequence still completes");
    }

    // ---------- Phase 3 stage 2: the initial focus ----------
    {
        // the brief's case 1: the player accepts the offer with
        // row 0 already selected (the page entry reported it) -
        // chapter 0 is eligible with no further input
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // the jokes are other chapters' business
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); // the page opens on row 0
        Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0, "initial focus: the offer presents");
        Check(ClickChip(6), "initial focus: Now is clickable");
        Tick(1200);
        Check(strcmp(DlgId(), "walk_music") == 0, "initial focus: stop 0 speaks at once - the standing selection was already its focus");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ================= Phase 3, Stage 3 =================
    // ---------- Stage 3: the new lines ----------
    {
        Check(PawnLineCount() == 106, "W1 lines Step 4: the table holds exactly 106 lines (103 + Step 4's three transition lines: the switch, the no-work line, the save-failure explanation)");
        Check(strcmp(PawnLineText("menu_music_switch"), "We have five songs. You've heard all of them. Twice. I counted.") == 0, "stage3 lines: menu_music_switch is the library's text, verbatim");
        Check(strcmp(PawnLineText("dev_bugs_chapters"), "Somewhere there is a list of my bugs. It has chapters.") == 0, "stage3 lines: dev_bugs_chapters is the library's text, verbatim");
        Check(strcmp(PawnLineText("react_reset"), "That one makes me forget everything. The tour, the jokes, you. Especially you. No hard feelings. I will not remember having them.") == 0, "stage3 lines: react_reset is the library's text, verbatim");
        Check(strcmp(PawnLineText("end_resign_fast"), "Bold. I usually get captured against my will, but sure, your way works too.") == 0, "T1 lines: end_resign_fast is the library's RESTORED text, verbatim (section 3.1)");
        Check(strcmp(PawnLineText("menu_settings_fiddle"), "Stop changing the settings too much, you will crash the game.") == 0, "stage3 lines: menu_settings_fiddle is the library's text, verbatim");
        Check(PawnLineText("guide_potato") && PawnLineText("guide_potato_chapter") && strcmp(PawnLineText("guide_potato"), PawnLineText("guide_potato_chapter")) != 0, "T1 lines: the two potato keys carry DIFFERENT texts (section 3.4)");
        Check(strcmp(PawnLineText("react_reset"), PawnLineText("walk_reset")) != 0, "W1 lines: react_reset differs from walk_reset - the A6 photocopy cannot return");
    }

    // ---------- Stage 3: the day-stamp ordinals ----------
    {
        Check(PawnStampOrdinal(20261231) + 1 == PawnStampOrdinal(20270101), "stamp: the ordinal crosses the year boundary by one day");
        Check(PawnStampOrdinal(20240228) + 1 == PawnStampOrdinal(20240229), "stamp: 2024 is a leap year - Feb 29 exists");
        Check(PawnStampOrdinal(20240228) + 2 == PawnStampOrdinal(20240301), "stamp: the leap gap Feb 28 -> Mar 1 is two days");
        Check(PawnStampOrdinal(20230228) + 1 == PawnStampOrdinal(20230301), "stamp: the non-leap gap Feb 28 -> Mar 1 is one day");
        Check(PawnStampOrdinal(20261210) - PawnStampOrdinal(20261207) == 3, "stamp: a three-day absence is a gap of three, by ordinal, never by packed-integer subtraction");
    }

    // ---------- Stage 3: menu_return and the stamp step ----------
    {
        Stage3Fixture();
        g_PawnTodayOverride = 20261210;
        g_Pawn.stats = 20261207; SaveSettings();
        Tick(1000); // the arrival: gap 3 from the previous stamp
        Check(strcmp(DlgId(), "menu_return") == 0, "return: a gap of three days presents menu_return on arrival");
        Check(g_Pawn.stats == 20261210 && FileContains("pawnstats=20261210"), "return: the stamp advanced to today in the same step, through the checked save");
        // a one-day gap does not fire
        Stage3Fixture();
        g_PawnTodayOverride = 20261210; g_Pawn.stats = 20261209; SaveSettings();
        Tick(1000);
        Check(!g_Dlg.active && g_Pawn.stats == 20261210, "return: a gap of one day is silent, and the stamp still advances");
        // a gap of exactly two fires (the boundary)
        Stage3Fixture();
        g_PawnTodayOverride = 20261210; g_Pawn.stats = 20261208; SaveSettings();
        Tick(1000);
        Check(strcmp(DlgId(), "menu_return") == 0, "return: a gap of exactly two days fires");
        // the first-ever stamp: nothing to return from
        Stage3Fixture();
        g_PawnTodayOverride = 20261210;
        Tick(1000);
        Check(!g_Dlg.active && g_Pawn.stats == 20261210, "return: the first-ever stamp is written with no return line");
        // a failed stamp write: the latched line is still
        // processed for THIS arrival, the stamp rolls back, and
        // the same gap is re-evaluated on the next arrival
        Stage3Fixture();
        g_PawnTodayOverride = 20261210; g_Pawn.stats = 20261207; SaveSettings();
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); } // the suite's save-failure seam
        Tick(1000);
        Check(strcmp(DlgId(), "menu_return") == 0, "return: the latched line is processed for the current arrival despite the failed stamp write (read-before-write)");
        Check(g_Pawn.stats == 20261207, "return: the failed write rolls the runtime stamp back - the old stamp stands");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        PawnCompleteLine(1000); PawnDismissLine(1000);
        ui = UI_GAME; Tick(2000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(47000); // the next arrival, past the ambient cooldown
        Check(strcmp(DlgId(), "menu_return") == 0 && g_Pawn.stats == 20261210, "return: the same gap is re-evaluated on the next arrival - it was not treated as already-seen");
        // a backwards clock: no gap, no update
        Stage3Fixture();
        g_PawnTodayOverride = 20261205; g_Pawn.stats = 20261210; SaveSettings();
        Tick(1000);
        Check(!g_Dlg.active && g_Pawn.stats == 20261210, "return: a backwards clock yields no gap and no stamp update (the stamp never moves backwards)");
        // a disabled arrival: the stamp advances as bookkeeping,
        // the return is never observed - and the gap is spent
        Stage3Fixture();
        g_PawnTodayOverride = 20261210; g_Pawn.stats = 20261207; SaveSettings();
        g_Pawn.enabled = 0;
        Tick(1000);
        Check(!g_Dlg.active && g_Pawn.stats == 20261210, "return: a disabled arrival advances the stamp silently and observes nothing");
        g_Pawn.enabled = 1;
        ui = UI_GAME; Tick(2000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(47000);
        Check(!g_Dlg.active, "return: the absence was spent as bookkeeping - re-enabling does not replay it");
        // an Unasked arrival: the stamp does not advance at all
        ResetPawnWorld();
        g_PawnTodayOverride = 20261210; g_Pawn.stats = 20261207;
        Tick(1000);
        Check(g_Pawn.stats == 20261207, "return: under Unasked consent the stamp never advances (decision D7)");
        g_PawnTodayOverride = 0;
    }

    // ---------- Stage 3: the bug-chapters joke ----------
    {
        // the positive case, and its persistence
        Stage3Fixture();
        g_Pawn.beat |= PAWN_BEAT_FLAG_NATURAL; g_Pawn.guide |= PAWN_GUIDE_FLAG_NATURAL; g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_NATURAL; // separation D9: natural-completion history is the CONJUNCTION of both records - the fixture stands both halves
        Tick(1000);
        Check(strcmp(DlgId(), "dev_bugs_chapters") == 0, "joke: with both natural-completion histories standing, the joke fires on arrival");
        Check((g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) != 0, "joke: BUGS_SPENT is set in the runtime mirror at the same moment");
        SaveSettings();
        g_Pawn = PawnState(); LoadSettings();
        Check((g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) != 0, "joke: the consumed flag persists through the next checked save (a crash in between loses the joke, never duplicates the histories)");
        PawnCompleteLine(1000); PawnDismissLine(1000);
        ui = UI_GAME; Tick(2000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(47000);
        Check(strcmp(DlgId(), "dev_bugs_chapters") != 0, "joke: once ever - the second arrival is silent");
        // §T2 (v1.97): a protected stage does NOT spend it any more -
        // the flag sets only when the line is actually presented
        TourFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_NATURAL; g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_NATURAL; g_Pawn.beat |= PAWN_BEAT_FLAG_NATURAL; // separation D9: natural-completion history is the CONJUNCTION of both records - the fixture stands both halves
        Tick(1000); // the tour's first line owns the arrival's stage
        Check(strcmp(DlgId(), "tut_start_game") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) == 0,
              "joke v1.97 (T2): a protected stage leaves dev_bugs_chapters UNSPENT - the flag is unset after the blocked visit");
        DismissViaClicks();
        g_Pawn.tour = 3; SaveSettings(); // the tour ends: its beat-0 re-offer would otherwise own every arrival's stage (the joke's eligibility is the two histories, which stand)
        ui = UI_GAME; Tick(2000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(47000); // the next arrival, past the ambient cooldown
        Check(strcmp(DlgId(), "dev_bugs_chapters") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) != 0,
              "joke v1.97 (T2): on the next arrival it delivers, and only then does the flag set");
        // a disabled arrival does not spend its eligibility
        Stage3Fixture();
        g_Pawn.beat |= PAWN_BEAT_FLAG_NATURAL; g_Pawn.guide |= PAWN_GUIDE_FLAG_NATURAL; g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_NATURAL; // separation D9: natural-completion history is the CONJUNCTION of both records - the fixture stands both halves
        g_Pawn.enabled = 0;
        Tick(1000);
        Check((g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) == 0, "joke: a disabled arrival leaves the stable eligibility unconsumed");
        g_Pawn.enabled = 1;
        ui = UI_GAME; Tick(2000);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(47000);
        Check(strcmp(DlgId(), "dev_bugs_chapters") == 0, "joke: after re-enabling, the next arrival fires it normally");
    }

    // ---------- Stage 3: the ambient budget machinery ----------
    {
        // one global cooldown across keys: the Quit dwell and
        // the idle threshold land on the SAME tick - the dwell
        // is processed first and delivers; the idle event is
        // consumed behind it without moving the timestamp, and
        // a later event on a new visit still fires on schedule
        Stage3Fixture();
        Tick(1000); // arrival (the idle clock starts here)
        mainMenuSel = MAIN_QUIT_STOP; // the Quit row
        Tick(40000); // the dwell begins
        Tick(46000); // dwell 6 s AND idle 45 s, one tick
        Check(strcmp(DlgId(), "menu_quit_hover") == 0 && g_AmbientLastMs == 46000, "ambient: the Quit dwell (6 s, decision D4) fires menu_quit_hover and advances the global timestamp");
        Check(g_MainAmbientVisit[AMBK_IDLE] == g_Visit, "ambient: the idle event on the same tick was observed and consumed behind it - without moving the timestamp");
        PawnCompleteLine(46000); PawnDismissLine(46000);
        mainMenuSel = 0;
        Tick(92000); // the cooldown has long passed - but the visit's idle budget is spent
        Check(!g_Dlg.active, "ambient: a blocked event is spent, not deferred - it does not fire later in the same visit");
        ui = UI_GAME; Tick(92100);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(92200); // a new visit
        Tick(92200 + 45000);
        Check(strcmp(DlgId(), "menu_idle_long") == 0, "ambient: on a new visit, a different reaction still fires on schedule");
        mainMenuSel = 0;
        // a busy stage consumes the idle event the same way
        TourFixture(0);
        Tick(1000); // arrival; the tour's first line owns the stage
        Check(strcmp(DlgId(), "tut_start_game") == 0, "ambient: setup - the tour's line is up");
        Tick(47000); // the idle threshold passes under the tour's line
        Check(g_MainAmbientVisit[AMBK_IDLE] == g_Visit && strcmp(DlgId(), "menu_idle_long") != 0,
              "ambient: the idle event is observed and consumed even while a tour line is up (it does not wait for a free stage)");
        DismissViaClicks();
        Tick(94000);
        Check(strcmp(DlgId(), "menu_idle_long") != 0, "ambient: the busy-stage-consumed event does not fire later in the visit");
    }

    // ---------- Stage 3: the deterministic order ----------
    {
        // an arrival qualifying for return + joke + a loop
        // rotation at once: the return delivers, the joke and
        // the loop are consumed behind it, and the timestamp is
        // the arrival's own
        Stage3Fixture();
        g_PawnTodayOverride = 20261210; g_Pawn.stats = 20261207; SaveSettings();
        g_Pawn.beat |= PAWN_BEAT_FLAG_NATURAL; g_Pawn.guide |= PAWN_GUIDE_FLAG_NATURAL; g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_NATURAL; // separation D9: natural-completion history is the CONJUNCTION of both records - the fixture stands both halves
        MusPollResult pr; pr.rotatedTo = MusicActiveTrack(); // the seeded track: heard by construction
        PawnNoteMusicPoll(pr); // the rotation is observed on Main, before the arrival tick processes anything
        Check(g_PendLoop, "order: setup - the loop rotation is observed and pending");
        Tick(5000); // the arrival
        Check(strcmp(DlgId(), "menu_return") == 0, "order: at a qualifying arrival the return is processed first and delivers");
        Check((g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) == 0 && g_AmbientLastMs == 5000,
              "order v1.97 (T2): the joke is BLOCKED behind the return but NOT spent - its flag stays unset (the loop keeps its consumed discipline)");
        PawnCompleteLine(5000); PawnDismissLine(5000);
        Tick(51000);
        Check(strcmp(DlgId(), "menu_music_loop") != 0 && strcmp(DlgId(), "dev_bugs_chapters") != 0,
              "order v1.97: within the same visit neither is delivered - the loop was consumed, the joke waits for the next arrival");
        PawnCompleteLine(51000); PawnDismissLine(51000); // an idle line may hold the stage by now - clear it
        ui = UI_GAME; Tick(51100);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(97000); // the next arrival, past the ambient cooldown the idle delivery moved
        Check(strcmp(DlgId(), "dev_bugs_chapters") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) != 0,
              "order v1.97 (T2): the next arrival delivers the joke and sets its flag");
        g_PawnTodayOverride = 0;
        // the same order on an ORDINARY tick (the approval's
        // binding note): Quit and idle qualifying together -
        // the Quit dwell is processed first
        Stage3Fixture();
        Tick(1000); // arrival
        g_LastInputMs = 7000; // the idle threshold lands exactly at t=52000
        mainMenuSel = MAIN_QUIT_STOP;
        Tick(46000); // the dwell begins; the idle age here is 39 s - not yet
        Check(!g_Dlg.active, "order: setup - neither event has qualified yet");
        Tick(52000); // dwell 6 s AND idle 45 s, on the same ordinary tick
        Check(strcmp(DlgId(), "menu_quit_hover") == 0 && g_MainAmbientVisit[AMBK_IDLE] == g_Visit && g_AmbientLastMs == 52000,
              "order: on an ordinary tick the Quit dwell is processed before the idle - the idle is consumed behind it");
        mainMenuSel = 0;
    }

    // ---------- Stage 3: the game-end recorder ----------
    {
        // arm against the AI, human White; a win records, the
        // arrival presents it, and the result owns its visit
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        Check(g_RecArmed && g_RecHumanWhite, "recorder: New Game vs AI arms it with the human's colour snapshotted");
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished();
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_win") == 0, "recorder: a human win records end_win into the slot");
        gameOver = false;
        Tick(5000); // the arrival arbitrates the slot
        Check(strcmp(DlgId(), "end_win") == 0 && !g_ResultSlotPending, "recorder: the next Main arrival presents the recorded line and consumes the slot");
        Check(g_ResultVetoVisit == g_Visit, "recorder: the presented result owns its visit");
        PawnCompleteLine(5000); PawnDismissLine(5000);
        mainMenuSel = MAIN_QUIT_STOP; Tick(5100); // the dwell begins
        Tick(11100); // the dwell completes inside the result's own visit
        Check(!g_Dlg.active && g_AmbientLastMs == 11100, "recorder: an ambient event in the result's visit is cooldown-processed (the timestamp advances) but never delivered (the veto)");
        mainMenuSel = 0;
        // the latch: one game, one record
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished();
        gameResult = "1/2-1/2"; PawnNoteGameFinished();
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_win") == 0, "recorder: the latch - a second finish note in the same game changes nothing");
        gameOver = false;
        // latest wins, and the slot survives fresh-game actions
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame(); // a new game starts while end_win is undelivered
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_win") == 0, "recorder: a fresh-game action never touches the pending slot");
        gameResult = "0-1"; gameOver = true; PawnNoteGameFinished();
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_lose") == 0, "recorder: a newer record replaces an undelivered older one (latest wins)");
        gameOver = false;
        Tick(20000);
        Check(strcmp(DlgId(), "end_lose") == 0, "recorder: the arrival delivers the newer line only");
        // two-player leaves the recorder disarmed
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        aiEnabled = false; PawnNoteFreshGame();
        Check(!g_RecArmed, "recorder: New Game 2P leaves it disarmed (disarm-first, in both modes)");
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished();
        Check(!g_ResultSlotPending, "recorder: a two-player finish records nothing");
        gameOver = false;
        aiEnabled = false;
    }

    // ---------- Stage 3: the recorder's classification ----------
    {
        Stage3Fixture();
        // the queen fact: the AI capturing the human's queen, by
        // value, judged against the snapshot - and it outranks
        // even a win
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame(); // human White
        PawnNoteQueenCapture(PAWN_SRC_PLAYER, -QUEEN);
        Check(!g_RecQueenLost, "recorder: the PLAYER capturing a queen is not the fact");
        PawnNoteQueenCapture(PAWN_SRC_SYSTEM, -ROOK);
        Check(!g_RecQueenLost, "recorder: the AI capturing a rook is not the fact");
        PawnNoteQueenCapture(PAWN_SRC_SYSTEM, QUEEN);
        Check(g_RecQueenLost, "recorder: the AI capturing the human's queen is the fact");
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished();
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_queen_lost") == 0, "recorder: the queen fact outranks the result - even a win records end_queen_lost");
        gameOver = false;
        aiEnabled = true; aiPlaysWhite = true; PawnNoteFreshGame(); // human Black
        PawnNoteQueenCapture(PAWN_SRC_SYSTEM, -QUEEN);
        Check(g_RecQueenLost, "recorder: with the human Black, the captured queen is the negative code");
        // the fast-resignation boundary, through the note
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "0-1"; gameOver = true;
        PawnNoteGameResigned(true, 19);
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_resign_fast") == 0, "recorder: the human resigning at 19 plies is a fast resignation");
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        PawnNoteGameResigned(true, 20);
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_lose") == 0, "recorder: at 20 plies it is a plain loss (the boundary is strict)");
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "1-0";
        PawnNoteGameResigned(false, 5);
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_win") == 0, "recorder: the snapshotted AI side resigning is a human win, never a fast resignation");
        gameOver = false;
        // the same case through the REAL Resign(): the AI is
        // toggled OFF mid-game, so the live-mode refusal no
        // longer applies, and the former AI side resigns
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame(); // the snapshot: human White
        aiEnabled = false; // the A-toggle, after the snapshot was taken
        state = InitialState(); moveLog.clear(); moveLog.push_back("e4"); moveLog.push_back("e5"); moveLog.push_back("Nf3");
        state.wt = false; // Black - the former AI side - to move
        gameOver = false; reviewing = false; promoPending = false; anim.active = false; resignArmed = false;
        Resign(); // arms
        Check(!gameOver, "recorder: the first Resign press arms, as ever");
        Resign(); // confirms
        Check(gameOver && gameResult == "1-0", "recorder: the former AI side's resignation settles as a human win");
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_win") == 0, "recorder: classification read the SNAPSHOT, not the live mode - a win, not a fast resignation");
        gameOver = false; aiEnabled = false;
        // a draw through the REAL OfferDraw (the AI accepts at
        // the initial evaluation)
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        state = InitialState(); moveLog.clear(); lastDrawDeclinePly = -1;
        state.wt = true; gameOver = false; reviewing = false; promoPending = false; anim.active = false;
        OfferDraw();
        Check(gameOver && gameResult == "1/2-1/2" && g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_draw") == 0,
              "recorder: an accepted draw offer records end_draw at the acceptance itself");
        gameOver = false; aiEnabled = false;
        // checkmate through the REAL DoMove sequence (Fool's mate)
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        state = InitialState(); moveLog.clear(); undoStack.clear(); positionHistory.clear(); coordHistory.clear();
        gameOver = false; settings.anim = false;
        auto playMove = [&](int from, int to, int src) {
            for (const Move& m : LegalMoves(state, state.wt)) if (m.from == from && m.to == to) { DoMove(m, false, src); return true; }
            return false;
        };
        Check(playMove(53, 45, PAWN_SRC_PLAYER), "recorder: setup - f3 is legal"); // f2-f3
        Check(playMove(12, 28, PAWN_SRC_SYSTEM), "recorder: setup - e5 is legal"); // e7-e5
        Check(playMove(54, 38, PAWN_SRC_PLAYER), "recorder: setup - g4 is legal"); // g2-g4
        Check(playMove(3, 39, PAWN_SRC_SYSTEM), "recorder: setup - Qh4 is legal"); // d8-h4, mate
        Check(gameOver && gameResult == "0-1", "recorder: the mate settles through the real DoMove");
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_lose") == 0, "recorder: the DoMove tail's finish note recorded it - no manual note was involved");
        gameOver = false; aiEnabled = false; settings.anim = true;
    }

    // ---------- Stage 3: the recorder's slot lifecycle ----------
    {
        // a disabled arrival spends the slot
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished(); gameOver = false;
        g_Pawn.enabled = 0;
        Tick(5000);
        Check(!g_ResultSlotPending && !g_Dlg.active, "recorder: an arrival while he is off spends the slot, undelivered");
        g_Pawn.enabled = 1;
        Tick(6000);
        Check(!g_Dlg.active, "recorder: the spent slot does not reappear when he returns");
        // a protected arrival spends it too (the tour owns the stage)
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "0-1"; gameOver = true; PawnNoteGameFinished(); gameOver = false;
        g_Pawn.tour = 1; g_Pawn.beat = 0; // the tour in progress at its first beat
        Tick(5000);
        Check(!g_ResultSlotPending && strcmp(DlgId(), "tut_start_game") == 0, "recorder: a protected arrival (the tour's line up) spends the slot - the protected dialogue is never displaced");
        aiEnabled = false;
        // the PGN transaction, through the REAL ParsePGN: a
        // terminal import records nothing and disarms; a failed
        // import restores the recorder whole
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished(); gameOver = false; // the slot holds end_win
        Check(ParsePGN("1. f3 e5 2. g4 Qh4# 0-1") == PgnLoadResult::Loaded, "recorder: setup - the mating PGN imports");
        Check(!g_RecArmed && g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_win") == 0,
              "recorder: a successful import disarms (a loaded game is never eligible), records nothing itself, and leaves the slot untouched");
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        PawnNoteQueenCapture(PAWN_SRC_SYSTEM, QUEEN); // a fact the failed import must restore
        Check(ParsePGN("1. e4 e5 2. Ke3") != PgnLoadResult::Loaded, "recorder: setup - an illegal move fails the import");
        Check(g_RecArmed && g_RecQueenLost, "recorder: a failed import restores the recorder whole - armed state and queen fact alike");
        // Batch 2B: a pre-parse refusal (variant/FEN) never opens
        // the recorder transaction; a successful FEN import disarms
        Check(ParsePGN("[Variant \"Atomic\"]\n\n1. e4") == PgnLoadResult::Variant &&
              g_RecArmed && g_RecQueenLost,
              "2B recorder: pre-parse refusal leaves the recorder untouched");
        Check(ParsePGN("[SetUp \"1\"]\n[FEN \"4k3/8/8/8/8/8/8/4K2R w - - 0 1\"]\n\n") == PgnLoadResult::Loaded &&
              !g_RecArmed,
              "2B recorder: successful FEN import disarms like any loaded game");
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        PawnNoteQueenCapture(PAWN_SRC_SYSTEM, QUEEN);
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished();
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_queen_lost") == 0, "recorder: the restored recorder goes on to record the restored game");
        gameOver = false; aiEnabled = false;
        // flag-fall, through the REAL OnTimer: both clocks at
        // zero in one tick record the final settled result, once
        Stage3Fixture();
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        started = true; clocksOn = true; ui = UI_GAME; paused = false; reviewing = false; promoPending = false; gameOver = false;
        state.wc = -1.0f; state.bc = -1.0f; state.wt = true;
        OnTimer(g_timerGen);
        Check(gameOver && gameResult == "1-0", "recorder: both flag checks ran - the second check's result is the settled one");
        Check(g_ResultSlotPending && strcmp(g_ResultSlotLine, "end_win") == 0, "recorder: the clock-path note, after both checks, recorded that final result once");
        started = false; clocksOn = false; gameOver = false; aiEnabled = false; ui = UI_MENU; menuPage = MenuPage::Main;
    }

    // ---------- Stage 3: the recorder's caller audit ----------
    {
        Stage3Fixture();
        // the New Game page's own actions arm and disarm
        menuPage = MenuPage::NewGame; newGameSel = 0;
        MenuActivate(); // New Game vs AI
        Check(ui == UI_GAME && g_RecArmed, "recorder audit: New Game vs AI (the menu action) arms the recorder");
        ui = UI_MENU; menuPage = MenuPage::NewGame; newGameSel = 1;
        MenuActivate(); // New Game 2P
        Check(!g_RecArmed, "recorder audit: New Game 2P (the menu action) leaves it disarmed");
        // StartGame itself carries no note: the test driver
        // starts through it, so a direct call must not arm
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        StartGame(false);
        Check(g_RecArmed && g_RecHumanWhite, "recorder audit: StartGame alone does not touch the recorder (the driver exclusion, by construction)");
        // the pause menu's Restart re-snapshots the current mode
        aiEnabled = true; aiPlaysWhite = true; paused = true; pauseSel = 4;
        PauseActivate();
        Check(g_RecArmed && !g_RecHumanWhite, "recorder audit: pause Restart arms with a fresh snapshot of the kept mode");
        // the in-game keys: R restarts (and notes), N after a
        // game, K's restarting branch only
        ui = UI_GAME; aiEnabled = false;
        OnKeyboard('r', 0, 0);
        Check(!g_RecArmed, "recorder audit: R in a two-player game leaves it disarmed");
        aiEnabled = true; aiPlaysWhite = false;
        OnKeyboard('r', 0, 0);
        Check(g_RecArmed && g_RecHumanWhite, "recorder audit: R against the AI re-arms with the current snapshot");
        gameOver = true;
        OnKeyboard('n', 0, 0);
        Check(g_RecArmed && !gameOver, "recorder audit: N after a finished game restarts and re-arms");
        started = false; aiEnabled = false;
        OnKeyboard('k', 0, 0);
        Check(!g_RecArmed, "recorder audit: K's restarting branch notes too - two-player stays disarmed");
        ui = UI_MENU; menuPage = MenuPage::Main; aiEnabled = false; started = false; gameOver = false;
    }

    // ---------- Stage 3: the music observations ----------
    {
        // direct switches count at completion; the fifth is
        // observed and delivered on Main; the threshold is
        // one-shot per Guider session
        Stage3Fixture();
        Tick(1000); // arrival
        MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1);
        Check(g_MusSwitchCount == 4 && !g_Dlg.active, "music: four completed switches are counted, none remarked on");
        MusicStepTrack(1); // the fifth completes
        Check(g_MusSwitchCount == 5 && g_PendSwitch, "music: the fifth completion is observed (the threshold event pends)");
        Tick(2000);
        Check(strcmp(DlgId(), "menu_music_switch") == 0, "music: the fifth switch speaks menu_music_switch on Main");
        PawnCompleteLine(2000); PawnDismissLine(2000);
        MusicStepTrack(1); MusicStepTrack(1);
        Tick(3000);
        Check(strcmp(DlgId(), "menu_music_switch") != 0, "music: the threshold is one-shot - switches six and seven are silent");
        // a deferred completion (credited through the poll's
        // note) that lands off Main is processed, never presented
        Stage3Fixture();
        Tick(1000);
        MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1);
        MusPollResult pr; pr.manualTo = (MusicActiveTrack() + 1) % MusicTrackCount();
        PawnNoteMusicPoll(pr); // the fifth switch completes HERE, deferred (the Windows path's shape; the note is the seam)
        Check(g_MusSwitchCount == 5 && g_PendSwitch, "music: a deferred completion is credited exactly like a direct one");
        ui = UI_GAME; Tick(3000); // the first tick after completion is off Main
        Check(!g_Dlg.active && g_AmbientLastMs == 3000, "music: off Main, the event is processed (the cooldown step runs) but never presented");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(3100);
        Check(strcmp(DlgId(), "menu_music_switch") != 0, "music: the off-Main event is not replayed on arrival");
        // the fifth switch completing while he is off passes
        // unobserved and unqueued - and the one-shot is spent
        Stage3Fixture();
        Tick(1000);
        MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1);
        g_Pawn.enabled = 0;
        MusicStepTrack(1);
        Check(g_MusSwitchCount == 5 && g_MusSwitchSpent && !g_PendSwitch, "music: bookkeeping advances while he is off (the counter tracks), but the moment passes unobserved");
        g_Pawn.enabled = 1;
        MusicStepTrack(1);
        Tick(2000);
        Check(strcmp(DlgId(), "menu_music_switch") != 0, "music: re-enabling does not replay the spent threshold");
        // the loop reaction: a rotation to an already-heard
        // track, observed only on Main
        Stage3Fixture();
        Tick(1000); // the heard-set was seeded at the reset with the active track
        int t0 = MusicActiveTrack();
        MusPollResult rot; rot.rotatedTo = t0;
        PawnNoteMusicPoll(rot);
        Check(g_PendLoop, "music: a rotation to the seeded (already-heard) track is observed on Main");
        Tick(1500);
        Check(strcmp(DlgId(), "menu_music_loop") == 0, "music: the loop rotation speaks menu_music_loop");
        PawnCompleteLine(1500); PawnDismissLine(1500);
        // an unheard destination is bookkeeping only - until it
        // has been heard, when a later rotation to it counts
        ui = UI_GAME; Tick(1600);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(47000); // a new visit, past the first loop line's ambient cooldown
        int t1 = (t0 + 2) % MusicTrackCount();
        MusPollResult rot2; rot2.rotatedTo = t1;
        PawnNoteMusicPoll(rot2);
        Check(!g_PendLoop && g_Heard[t1], "music: a rotation to an unheard track is not observed - but the heard-set learns it (bookkeeping on every page)");
        PawnNoteMusicPoll(rot2);
        Tick(47500);
        Check(strcmp(DlgId(), "menu_music_loop") == 0, "music: the same destination, now heard, is observed - the first rotation spent no budget");
        PawnCompleteLine(47500); PawnDismissLine(47500);
        // a rotation landing off Main is never presented and
        // never replayed - its bookkeeping still lands
        Stage3Fixture();
        Tick(1000);
        int tc = MusicActiveTrack();
        ui = UI_GAME;
        MusPollResult rot3; rot3.rotatedTo = tc;
        PawnNoteMusicPoll(rot3);
        Check(!g_PendLoop, "music: a rotation landing off Main is not observed");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(2000);
        Check(strcmp(DlgId(), "menu_music_loop") != 0, "music: nor is it replayed on arrival");
        // inside one poll outcome, the manual completion is
        // credited before the rotation is observed (the order
        // shows at processing: the switch delivers, the loop is
        // consumed behind it)
        Stage3Fixture();
        Tick(1000);
        MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1);
        MusPollResult both; both.manualTo = (MusicActiveTrack() + 1) % MusicTrackCount(); both.rotatedTo = MusicActiveTrack();
        PawnNoteMusicPoll(both);
        Check(g_PendSwitch && g_PendLoop, "music: one poll outcome can carry both - the manual completion credited first, the rotation observed after");
        Tick(2000);
        Check(strcmp(DlgId(), "menu_music_switch") == 0, "music: at processing the switch is delivered before the loop (which the advanced timestamp then blocks)");
        PawnCompleteLine(2000); PawnDismissLine(2000);
        // Reset reseeds the heard-set with the then-active track
        Stage3Fixture();
        Tick(1000);
        int before = MusicActiveTrack();
        MusicStepTrack(1); // the set now holds both tracks
        PawnRuntimeClear();
        Check(g_Heard[MusicActiveTrack()] && !g_Heard[before], "music: Reset clears the heard-set and reseeds it with the then-active track");
    }

    // ---------- Stage 3: the family reactions ----------
    {
        // the potato: quality set to its minimum, outside the
        // guide, once per session - presenting through the
        // transient family path
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000); // the family visit begins
        settings.quality = 2; graphicsSel = 3;
        GraphicsAdjust(-1); // 2 -> 1: not the minimum
        Check(!g_FamReact.active && !g_Dlg.active, "family: quality above the minimum is not the potato");
        GraphicsAdjust(-1); // 1 -> 0: the minimum
        Check(g_FamReact.active && g_FamReact.homePage == UI_GRAPHICS && strcmp(DlgId(), "guide_potato") == 0,
              "family: setting quality to its minimum presents the potato (the guide's own line, through the reaction's state)");
        Check(PawnFamilyPresent(), "family: a presenting reaction is presence on its home page (section 9.6 rule 3)");
        DismissViaClicks(); Tick(1100);
        Check(!g_FamReact.active, "family: once the reaction's line is dismissed, its presenting state is over");
        settings.quality = 2;
        GraphicsAdjust(-1); GraphicsAdjust(-1); // to the minimum again
        Check(!g_FamReact.active && strcmp(DlgId(), "guide_potato") != 0, "family: the potato is once per session");
        // during the guide, the same act belongs to chapter 4 -
        // the reaction never presents. Separation section 6.3:
        // the potato reaction's gate reads the GRAPHICS guide
        // (the guide that owns its ground) - driven in both
        // directions, each in a clean session (the latch reset
        // directly, as the suite does for production statics):
        GuideFixture(4); // the SETTINGS guide runs alone
        g_PotatoSeen = false;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        settings.quality = 2; graphicsSel = 3;
        GraphicsAdjust(-1); GraphicsAdjust(-1);
        Check(g_FamReact.active && strcmp(DlgId(), "guide_potato") == 0, "family (separation section 6.3): while only the SETTINGS guide runs, the potato reaction STILL presents - its gate reads the Graphics guide, not the Settings one");
        DismissViaClicks(); Tick(1200);
        GuideFixtureGfx(0); // the GRAPHICS guide runs
        g_PotatoSeen = false;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1400);
        settings.quality = 2; graphicsSel = 3;
        GraphicsAdjust(-1); GraphicsAdjust(-1);
        Check(!g_FamReact.active, "family: while the GRAPHICS guide runs, the potato reaction does not present (chapter 4 owns the ground - section 6.3's gate)");
        // the Rich reaction requires Rich actually active, not
        // merely requested: in this suite Rich never initialises
        // (richOK is rich.cpp's own static, set only by the full
        // asset init the suite deliberately never runs), so the
        // toggle is a request the reaction must refuse - and
        // refuse WITHOUT spending its session budget. (The
        // active-Rich positive path is verified by construction
        // - the note gates on the renderer's own RichActive() -
        // and by the owner's playthrough; see the build log.)
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        settings.rich = false; graphicsSel = 10;
        GraphicsAdjust(1); // toggle Rich on (requested)
        Check(settings.rich && !g_FamReact.active && !g_RichSeen, "family: Rich requested but not active fires nothing and spends nothing (decision D5)");
        GraphicsAdjust(1); GraphicsAdjust(1); // off, on again
        Check(!g_FamReact.active && !g_RichSeen, "family: repeated requests while Rich cannot take still spend nothing");
        ui = UI_MENU; menuPage = MenuPage::Main;
    }

    // ---------- Stage 3: the focus reactions ----------
    {
        Stage3Fixture(); SimulateFreshLaunch(); // fix round 1 re-pin: a fresh launch - the SESS chapter now runs earlier in the file and leaves both session latches spent; this chapter's head pins the reactions fireable
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5);
        Tick(1100);
        PawnNoteSettingsFocus(UI_SETTINGS, 7); // the off switch's row
        Check(g_FamReact.active && g_FamReact.homePage == UI_SETTINGS && strcmp(DlgId(), "react_offswitch") == 0,
              "focus v1.97: focusing the off row presents the off-switch reaction under its OWN line (react_offswitch, section 3.2)");
        DismissViaClicks(); Tick(1200);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(!g_FamReact.active, "focus v1.98.2: the off reaction is once per SESSION - a second focus in the visit is silent");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(2000);
        ui = UI_SETTINGS; Tick(2100); // a new family visit
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(!g_FamReact.active, "focus v1.98.2: leaving the family and returning does NOT re-arm it - the session latch stands (the owner's rule: only one time, and that is it)");
        // a fresh runtime re-arms it: the relaunch is
        // simulated by zeroing the latches by hand
        // (SimulateFreshLaunch) - a new launch's statics start
        // zeroed, and PawnRuntimeClear no longer clears them:
        // it is on the Guider Reset path, and a Reset must not
        // re-arm them (fix round 1, P1 - the SESS chapter pins
        // exactly that). The latch is never persisted: no
        // settings key carries it.
        Stage3Fixture(); SimulateFreshLaunch();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(3000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(g_FamReact.active && strcmp(DlgId(), "react_offswitch") == 0, "focus v1.98.2: a fresh runtime fires it again - once per launch, not once ever");
        DismissViaClicks(); Tick(3200);
        // while he is off, a focus is neither observed nor
        // spent (the sub-scenario starts from a fresh launch's
        // unspent latch, zeroed by hand as above - the firing
        // just before left it spent, and the check below must
        // prove THIS focus does not spend it)
        Stage3Fixture(); SimulateFreshLaunch();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        g_Pawn.enabled = 0;
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(!g_FamReact.active && !g_OffReactSeen, "focus v1.98.2: a focus while he is off is neither observed nor session-latch-consumed (section 11 iii)");
        g_Pawn.enabled = 1;
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(g_FamReact.active && strcmp(DlgId(), "react_offswitch") == 0, "focus: focusing the row again after re-enabling fires normally");
        DismissViaClicks(); Tick(1200);
        // the Reset row: a dual membership - the guide's primary
        // target is untouched, the sibling carries the reaction
        Check(PawnTargetForRow(UI_SETTINGS, 8) == PGT_NONE && PawnTarget2ForRow(UI_SETTINGS, 8) == PGT_GUIDE_RESET,
              "focus Wave 2: the Reset row's membership - PGT_NONE primary (the his-rows chapter is retired; the walk reads the row directly), PGT_GUIDE_RESET alongside (Stage 3's, unmoved)");
        Check(PawnTarget2ForRow(UI_SETTINGS, 7) == PGT_NONE && PawnTarget2ForRow(UI_GRAPHICS, 7) == PGT_NONE,
              "focus: no other row carries a second target");
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 8);
        Check(g_FamReact.active && strcmp(DlgId(), "react_reset") == 0, "focus: focusing the Reset row presents react_reset");
        DismissViaClicks(); Tick(1300);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1400);
        ui = UI_SETTINGS; Tick(1500); // a new family visit
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 8);
        Check(!g_FamReact.active, "focus v1.98.2: react_reset is a session one-shot too - a new family visit does not re-fire it");
        // the chapter is unbroken by the dual membership: with
        // the guide at chapter 8, the same focus speaks the
        // chapter, not the reaction
        GuideFixture(11);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 8); Tick(1200);
        Check(strcmp(DlgId(), "walk_reset") == 0 && !g_FamReact.active, "focus Wave 2: with the walk at stop 11, focusing the Reset row speaks the stop's line - the reaction stays out of the walk's way");
        PawnDialogueStop();
        // the collapsed layout spends the budget without
        // delivery, and resizing does not resurrect the row
        // (a fresh launch again, so the latch this focus
        // spends is provably this focus's own)
        Stage3Fixture(); SimulateFreshLaunch();
        winW = 160; winH = 700; // the collapsed family size (Stage 2's chapters establish it)
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(!g_Dlg.active && !g_FamReact.active && g_OffReactSeen,
              "focus v1.98.2: at a collapsed size the focus is still observed and the session latch spent, undelivered (ChatGPT's Stage 3 ruling)");
        winW = 700;
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(!g_FamReact.active, "focus: resizing afterwards does not resurrect the spent reaction on the still-focused row");
        winW = 700; winH = 700;
    }

    // ---------- Stage 3: the family reaction's page discipline ----------
    {
        Stage3Fixture(); SimulateFreshLaunch(); // a fresh launch: the focus chapter left the off latch spent, and this chapter needs the reaction fireable
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7); // the off reaction, on Settings
        Check(g_FamReact.active, "hop: setup - the reaction is presenting on Settings");
        DrawOnce();
        Check(g_BubShownValid, "hop: setup - its bubble is drawn at home");
        float bx = (g_BubShown[0] + g_BubShown[2]) / 2, by = (g_BubShown[1] + g_BubShown[3]) / 2;
        ui = UI_GRAPHICS; // the hop, with NO tick in between
        DrawOnce();
        Check(!g_BubShownValid, "hop: off its home page the reaction draws no bubble (the draw clears the shown state)");
        Check(!PawnClickAt(bx, by), "hop: the stale bubble geometry answers no click on the wrong page");
        Tick(2000); // the tick finds it away from home
        Check(!g_FamReact.active && !g_Dlg.active, "hop: the tick stops and discards it - never suspended, never resumed");
        ui = UI_SETTINGS; Tick(2100);
        Check(!g_Dlg.active, "hop v1.98.2: returning home does not resurrect it (its session latch stays spent)");
    }

    // ---------- Stage 3: the fiddle pair ----------
    {
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000); // the family visit begins
        settingsSel = 0; settings.musicVol = 50;
        SettingsAdjust(1); SettingsAdjust(1); SettingsAdjust(1); SettingsAdjust(1);
        Check(g_FiddleCount == 4 && !g_FamReact.active, "fiddle: four value changes in a visit are counted, unremarked");
        SettingsAdjust(1); // the fifth
        Check(g_FamReact.active && strcmp(DlgId(), "menu_settings_fiddle") == 0 && g_FamReact.homePage == UI_SETTINGS,
              "fiddle: the fifth value-changing adjustment presents menu_settings_fiddle on the page of observation");
        DismissViaClicks(); Tick(1100);
        // a clamped no-op never counts; a Guider row never counts
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        settingsSel = 0; settings.musicVol = 50;
        SettingsAdjust(1); SettingsAdjust(1); SettingsAdjust(1); SettingsAdjust(1); // four real changes
        settings.musicVol = 100;
        SettingsAdjust(1); // clamped at the top: no change, no count
        Check(g_FiddleCount == 4, "fiddle: a clamped no-op adjustment never counts (decision D1)");
        settingsSel = 8; // the Guider's tour row: arrows never reach the value path
        SettingsAdjust(1); SettingsAdjust(1); SettingsAdjust(1);
        Check(g_FiddleCount == 4, "fiddle: Guider-row adjustments never count");
        settingsSel = 1; settings.sfxVol = 50; SettingsAdjust(1); // the fifth real change (Effects volume)
        Check(g_FamReact.active && strcmp(DlgId(), "menu_settings_fiddle") == 0, "fiddle: the count resumes where it left off - the fifth real change fires");
        DismissViaClicks(); Tick(1100);
        // a preset step counts ONCE, though it moves many fields
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        ApplyPreset(0); // the Low bundle, as the starting point
        graphicsSel = 0;
        int beforeCount = g_FiddleCount;
        GraphicsAdjust(1); // Low -> Medium: several fields move
        Check(g_FiddleCount == beforeCount + 1, "fiddle: a preset change counts once, however many fields it moves (decision D1)");
        // a resolution change counts at its COMMIT: the ladder
        // step applies and commits in the windowed path; a
        // no-move step (dir 0 onto the same rung) commits nothing
        graphicsSel = 8; settings.fullscreen = 0; settings.resw = 1280; settings.resh = 720;
        GraphicsAdjust(1); // 1280x720 -> 1366x768, applied + saved by ResApplyChoice
        Check(g_FiddleCount == beforeCount + 2 && settings.resw == 1366, "fiddle: a committed resolution change counts (at the commit, through main.cpp's note)");
        GraphicsAdjust(0); // the same rung again: no change, no commit, no count
        Check(g_FiddleCount == beforeCount + 2, "fiddle: a resolution step that changes nothing counts nothing");
        // the counter is the FAMILY visit's, not the page's:
        // changes continue across a Settings<->Graphics hop
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        settingsSel = 0; settings.musicVol = 50;
        SettingsAdjust(1); SettingsAdjust(1); SettingsAdjust(1); // three on Settings
        ui = UI_GRAPHICS; Tick(1100); // the hop: the same visit
        graphicsSel = 1; // Piece shadows
        GraphicsAdjust(1); GraphicsAdjust(1); // two more: the fifth lands on Graphics
        Check(g_FamReact.active && g_FamReact.homePage == UI_GRAPHICS && strcmp(DlgId(), "menu_settings_fiddle") == 0,
              "fiddle: the count is per family visit - a page hop neither resets it nor moves the reaction's home from the page of observation");
        DismissViaClicks(); Tick(1200);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(2000);
        ui = UI_SETTINGS; Tick(2100); // a new family visit
        settingsSel = 0;
        SettingsAdjust(1); SettingsAdjust(1); SettingsAdjust(1);
        Check(g_FiddleCount == 3 && !g_FamReact.active, "fiddle: leaving the family ends the visit - the counter restarts");
    }

    // ---------- Stage 3: the again chain (decision D2) ----------
    {
        Stage3Fixture();
        winW = 700; winH = 700;
        auto fiveChanges = [&]() { settingsSel = 0; for (int i = 0; i < 5; i++) SettingsAdjust(1); };
        ui = UI_SETTINGS; Tick(1000);
        settings.musicVol = 10;
        fiveChanges(); // visit 1 reaches the threshold
        Check(strcmp(DlgId(), "menu_settings_fiddle") == 0, "again: the first qualifying visit hears the fiddle line");
        DismissViaClicks(); Tick(1100);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(2000);
        ui = UI_SETTINGS; Tick(47000); // visit 2 (past the ambient cooldown)
        settings.musicVol = 10;
        fiveChanges();
        Check(strcmp(DlgId(), "menu_settings_again") == 0, "again: a second consecutive qualifying visit hears menu_settings_again instead");
        DismissViaClicks(); Tick(47100);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(48000);
        ui = UI_SETTINGS; Tick(49000); // visit 3: below the threshold - the chain breaks
        settingsSel = 0; SettingsAdjust(1); SettingsAdjust(1);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(50000);
        ui = UI_SETTINGS; Tick(94000); // visit 4
        settings.musicVol = 10;
        fiveChanges();
        Check(strcmp(DlgId(), "menu_settings_fiddle") == 0, "again: a below-threshold visit breaks the chain - the fiddle line returns");
        DismissViaClicks(); Tick(94100);
        // a first visit whose delivery was cooldown-blocked
        // still qualifies the chain (reaching, not delivery)
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        g_AmbientLastMs = 1000; // a recent ambient line: this visit's delivery will be blocked
        settingsSel = 0; settings.musicVol = 10;
        fiveChanges();
        Check(!g_FamReact.active && g_FiddleThisQualified, "again: a cooldown-blocked first visit still REACHED the threshold (the chain reads reaching, decision D2)");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(2000);
        ui = UI_SETTINGS; Tick(47000); // visit 2, the cooldown long past
        settings.musicVol = 10;
        fiveChanges();
        Check(strcmp(DlgId(), "menu_settings_again") == 0, "again: the blocked first visit still arms the again for the second");
        DismissViaClicks(); Tick(47100);
    }

    // ---------- Stage 3: Reset completeness ----------
    {
        Stage3Fixture();
        // dirty every piece of Stage 3 runtime: a pending slot,
        // an armed recorder, switch counts, a spent session latch
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "1-0"; gameOver = true; PawnNoteGameFinished(); gameOver = false;
        Tick(1000); // the arrival presents the result (and stamps the day)
        PawnCompleteLine(1000); PawnDismissLine(1000);
        MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1);
        aiEnabled = true; aiPlaysWhite = false; PawnNoteFreshGame();
        gameResult = "0-1"; gameOver = true; PawnNoteGameFinished(); gameOver = false; // a second slot, pending
        Check(g_ResultSlotPending && g_MusSwitchCount == 3 && g_Pawn.stats != 0, "reset: setup - the Stage 3 runtime is dirty");
        g_Pawn.resetArmed = 1;
        Check(PawnResetConsume(), "reset: the consumer runs");
        Check(g_Pawn.stats == 0 && !g_ResultSlotPending && !g_RecArmed && g_MusSwitchCount == 0,
              "reset: the day stamp, the result slot, the recorder and the session counters all clear (section 9 constraint 2)");
        Check(FileContains("pawnguide=0") && FileContains("pawnstats=0"), "reset: the saved record is the complete reset state");
        // and the machinery is genuinely initial, not just zeroed
        // flags: the idle budget is fresh, the switch threshold
        // is re-armed. (The accepted state is restored by direct
        // writes BEFORE the first post-reset tick, so no
        // onboarding flow ever starts in between.)
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0; g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT);
        SaveSettings();
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(7000); // the arrival
        Tick(7000 + 46000);
        Check(strcmp(DlgId(), "menu_idle_long") == 0, "reset: the visit budgets are initial - the idle reaction can fire again");
        PawnCompleteLine(53000); PawnDismissLine(53000);
        MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1); MusicStepTrack(1);
        Check(g_MusSwitchCount == 4, "reset: the switch counter restarted from zero");
        MusicStepTrack(1);
        Tick(98000); // past the idle line's ambient cooldown
        Check(strcmp(DlgId(), "menu_music_switch") == 0, "reset: the fifth-switch threshold is re-armed in the new Guider session");
        aiEnabled = false;
    }

    // ---------- Stage 3 fix round: the loop budget's visit (P1) ----------
    {
        // a rotation observed on the FIRST poll after an
        // arrival belongs to the incoming visit: the poll runs
        // before the tick that increments the visit, and
        // charging the budget to the previous visit let a
        // second qualifying rotation pass the once-per-visit
        // check again inside the same visit
        Stage3Fixture();
        Tick(1000); // visit 1 established
        ui = UI_GAME; Tick(2000); // away
        ui = UI_MENU; menuPage = MenuPage::Main; // back - no tick yet: the arrival is still pending
        MusPollResult rot; rot.rotatedTo = MusicActiveTrack(); // the seeded track: heard by construction
        PawnNoteMusicPoll(rot); // the first callback after the arrival
        Check(g_PendLoop, "loop visit: the pre-tick rotation is observed");
        Tick(3000); // the arrival tick: the new visit begins and processes it
        Check(strcmp(DlgId(), "menu_music_loop") == 0, "loop visit: the rotation delivers in the visit it arrived in");
        PawnCompleteLine(3000); PawnDismissLine(3000);
        MusPollResult rot2; rot2.rotatedTo = MusicActiveTrack();
        PawnNoteMusicPoll(rot2); // a second qualifying rotation, still the same visit
        Check(!g_PendLoop, "loop visit: the same visit cannot be charged twice - the second rotation is not observed");
        Tick(49000); // past the ambient cooldown, still the same visit
        Check(strcmp(DlgId(), "menu_music_loop") != 0, "loop visit: and it does not fire later in the visit either");
    }

    // ---------- Stage 3 fix round: End guide vs a presenting reaction (P2) ----------
    {
        // v1.98.5 re-scope: the P2's hazard lived in the End
        // transaction's teardown order (a reused-ID reaction
        // caught by the generic stop), and the lock removed
        // that transaction outright. The surviving claim is the
        // lock's own: a cut-off press landing while a family
        // reaction presents (the foreign pairing the write
        // below builds) does not disturb the reaction - its
        // answer is owed behind it and presents when the stage
        // frees, and nothing is ended or torn down.
        Stage3Fixture(); SimulateFreshLaunch(); // a fresh launch: earlier chapters spent the off latch, and this one needs the reaction fireable
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7); // the off reaction, reusing the guide_offswitch line
        Check(g_FamReact.active && strcmp(DlgId(), "react_offswitch") == 0, "end react: setup - the reaction is presenting the reused line");
        PawnGuideWrite(1, 0, false); SaveSettings(); // the guide is now In progress; its End is the action under test
        g_GuideRtS.rowEndArmed = true;
        PawnSettingsRowActivate(10); // End guide - the locked press
        Check(PawnGuideState() == 1 && g_FamReact.active && strcmp(DlgId(), "react_offswitch") == 0 && g_GuideRtS.lockedOwed, "end react: the press is consumed and its answer owed - the reaction presents on, untouched, and no teardown runs");
        DismissViaClicks(); Tick(1200); Tick(1400); // the reaction ends; the owed answer presents
        Check(strcmp(DlgId(), "guide_locked_end") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "end react: the owed locked answer presents behind the reaction");
        DismissViaClicks(); Tick(1600);
        Check(PawnGuideState() == 1, "end react: and the guide is still running - nothing was ended");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.5: the cut-off lock - the Off flip and the Back key ----------
    {
        // the Off flip while the Settings guide explains: the
        // flip does not land - he stays on, the guide runs on,
        // and the lock's own line answers over the interrupted
        // joke, which returns behind the answer
        GuideFixture(0);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "joke_bubble") == 0, "LOCK-OFF: setup - the opening joke is up");
        PawnSettingsRowAdjust(7, 1); // the Off flip, attempted mid-guide
        Check(g_Pawn.enabled == 1 && PawnGuideState() == 1 && strcmp(DlgId(), "guide_locked_off") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "LOCK-OFF: the flip is refused - he stays on, the guide runs on, and the lock's off line answers");
        Tick(1200); // the service sees the answer standing
        DismissViaClicks(); Tick(1400); Tick(1600);
        Check(strcmp(DlgId(), "joke_bubble") == 0 && PawnGuideState() == 1, "LOCK-OFF: behind the answer the interrupted joke is restored");
        PawnDialogueStop();
        // the Off flip while only the Graphics guide explains:
        // the refusal is a status on this page (the answering
        // stage is Graphics'), and he still stays on
        GuideFixtureGfx(0);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowAdjust(7, 1);
        Check(g_Pawn.enabled == 1 && PawnGuideGfxState() == 1 && StatusIs("his Graphics guide is in progress - finish it first") && !g_Dlg.active, "LOCK-OFF (foreign): only the Graphics guide running - the flip is refused by status and he stays on");
        PawnStatusDismiss();
        // Back on the Settings page while its guide explains:
        // the page does not change and the lock's back line
        // answers; with no guide running the same key leaves
        GuideFixture(0);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        SettingsBack();
        Check(ui == UI_SETTINGS && strcmp(DlgId(), "guide_locked_back") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "LOCK-BACK (Settings): Back is refused while the guide explains - the page stays and the lock's back line answers");
        PawnDialogueStop();
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        ui = UI_SETTINGS; Tick(1000);
        SettingsBack();
        Check(ui == UI_MENU, "LOCK-BACK (Settings): with no guide running, Back leaves as it always did - the lock binds a running guide only");
        // Back on the Graphics page while its guide explains
        GuideFixtureGfx(0);
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        GraphicsBack();
        Check(ui == UI_GRAPHICS && strcmp(DlgId(), "guide_locked_back") == 0 && g_GuideRtG.show == GSHOW_LOCKED, "LOCK-BACK (Graphics): Back is refused while the Graphics guide explains - the page stays and the lock's back line answers");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- v1.98.5 fix round: the lock banks the interrupted show's hold (P2-1) ----------
    {
        // the fused pair at G1, interrupted mid-hold by a lock
        // press: the presented stretch is banked at the preempt,
        // the answer's (long) display consumes none of the
        // budget, and the restored line still owes exactly the
        // banked remainder before the potato may follow
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // the W6(j) idiom: the budget joke is spent in this record's past
        settings.quality = 2; g_Pawn.guideacc = 1;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        int ft = 1200; while (ft <= 10000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Tick(ft); ft += 200; // the service observes the completion and arms the fused hold
        Check(g_GuideRtG.stopHoldLeftMs[1] > 0 && g_GuideRtG.stopHoldTicking[1], "LOCK-HOLD: setup - the fused hold stands armed on guide_quality's completion");
        int holdTotal = g_GuideRtG.stopHoldLeftMs[1];
        int armStamp = g_GuideRtG.stopHoldStampMs[1];
        Tick(armStamp + holdTotal / 3); // a third of the reading time passes in the line's presence
        Check(strcmp(DlgId(), "guide_quality") == 0, "LOCK-HOLD: the potato has not followed yet - the hold is still running");
        GraphicsBack(); // the lock takes the line down
        int banked = holdTotal - (g_LastTickMs - armStamp);
        Check(strcmp(DlgId(), "guide_locked_back") == 0 && g_GuideRtG.show == GSHOW_LOCKED, "LOCK-HOLD: the lock's answer is up");
        Check(!g_GuideRtG.stopHoldTicking[1] && g_GuideRtG.stopHoldLeftMs[1] == banked, "LOCK-HOLD (P2-1): the preempt BANKED the hold - the presented stretch is folded in and the hold's clock is stopped");
        Tick(g_LastTickMs + banked + 2000); // the answer stands far longer than the remaining hold
        Check(!g_GuideRtG.stopHoldTicking[1] && g_GuideRtG.stopHoldLeftMs[1] == banked, "LOCK-HOLD (P2-1): the answer's display consumed NONE of the hold - the budget is presented-time only");
        int at = g_LastTickMs;
        DismissViaClicks(); Tick(at + 200); Tick(at + 400); // the answer's dismissal arms the hand-back; the restoration serves it
        Check(strcmp(DlgId(), "guide_quality") == 0 && g_GuideRtG.stopHoldTicking[1] && g_GuideRtG.stopHoldLeftMs[1] == banked, "LOCK-HOLD (P2-1): the restored line resumes with exactly the banked remainder");
        int rt = g_LastTickMs;
        Tick(rt + banked - 200);
        Check(strcmp(DlgId(), "guide_quality") == 0, "LOCK-HOLD (P2-1): the remainder has not run out in the restored line's presence - the potato still waits");
        int pt = rt + banked + 200;
        for (int k = 0; k < 20 && strcmp(DlgId(), "guide_potato_chapter") != 0; k++) { Tick(pt); pt += 200; }
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0, "LOCK-HOLD (P2-1): once the banked remainder has run in its presence, the potato follows - the pair's reading time survived the lock intact");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- v1.98.5 fix round 3: the POTATO banking branch, interrupted mid-hold (P2-1 coverage) ----------
    {
        // LOCK-HOLD exercised the CHAPTER branch of the preempt's
        // banking; the potato banks through its own branch (stop 1
        // whatever showStop says). A ticking potato hold exists
        // only for a born-complete LATCHED potato (animations off:
        // the line presents complete, already asked-and-answered,
        // and is owed its typing time as a hold) - so this chapter
        // builds exactly that state through the real walk, then
        // interrupts it with the page's Back.
        GuideFixtureGfx(0);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // the budget joke pre-spent so it never interleaves (as at W3)
        SaveSettings();
        winW = 700; winH = 700;
        bool prevAnim = settings.uianim; settings.uianim = false; // UI animations off: instant text (the typewriter's switch)
        ui = UI_GRAPHICS; Tick(1000);
        settings.autopreset = 0; ApplyPreset(2); // a known tier: quality 2 (as at W3)
        PawnNoteSettingsFocus(UI_GRAPHICS, 0); Tick(1200);
        graphicsSel = 0; GraphicsAdjust(1); Tick(1400); // completes G0; the advance onto G1 persists the disposition (guideacc=1)
        Check(PawnGuideGfxCursor() == 1 && g_Pawn.guideacc == 1, "LOCK-HOLD-POTATO: setup - G0 completed, the disposition stands");
        Tick(1600); // G1 presents guide_quality, born complete; the accident fires at presentation
        Check(strcmp(DlgId(), "guide_quality") == 0 && g_Dlg.complete && settings.quality == 0, "LOCK-HOLD-POTATO: setup - the accident line stands born complete, quality dropped");
        graphicsSel = 3; GraphicsAdjust(1); Tick(1800); // the asked-for change, while the instruction stands: the note latches stop 1
        Check(g_GuideRtG.stopLatched[1], "LOCK-HOLD-POTATO: setup - the change latched the potato's stop before the potato presented");
        int ppt = 2000; // the fused hold runs out in the instruction's presence; the potato follows
        for (int k = 0; k < 40 && strcmp(DlgId(), "guide_potato_chapter") != 0; k++) { Tick(ppt); ppt += 200; }
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0 && g_Dlg.complete, "LOCK-HOLD-POTATO: the potato stands, born complete");
        Check(g_GuideRtG.stopHoldTicking[1] && g_GuideRtG.stopHoldLeftMs[1] > 0, "LOCK-HOLD-POTATO: the born-complete latched potato carries a TICKING hold - the state this chapter interrupts");
        int pfull = g_GuideRtG.stopHoldLeftMs[1];
        int pStamp = g_GuideRtG.stopHoldStampMs[1]; // a ticking hold's left folds only at a bank - the presented stretch runs against the stamp (the LOCK-HOLD arithmetic)
        int pt0 = g_LastTickMs;
        Tick(pt0 + pfull / 3); // a third of the hold runs in the potato's presence
        int pLeft = pfull - (g_LastTickMs - pStamp); // the remainder the bank must fold to
        Check(g_GuideRtG.stopHoldTicking[1] && pLeft > 0 && pLeft < pfull, "LOCK-HOLD-POTATO: the hold is mid-flight at the press");
        GraphicsBack(); // the locked press - Back on the guide's own page
        Check(strcmp(DlgId(), "guide_locked_back") == 0 && g_GuideRtG.show == GSHOW_LOCKED, "LOCK-HOLD-POTATO: the lock's answer is up");
        Check(!g_GuideRtG.stopHoldTicking[1] && g_GuideRtG.stopHoldLeftMs[1] == pLeft, "LOCK-HOLD-POTATO (P2-1): the POTATO banking branch banked the hold - the clock stopped with the remainder intact");
        Tick(g_LastTickMs + pLeft + 2000); // the answer stands far longer than the remaining hold
        Check(!g_GuideRtG.stopHoldTicking[1] && g_GuideRtG.stopHoldLeftMs[1] == pLeft, "LOCK-HOLD-POTATO (P2-1): the answer's display consumed none of the potato's hold");
        int pat = g_LastTickMs;
        DismissViaClicks(); Tick(pat + 200); Tick(pat + 400); // the answer's dismissal arms the hand-back; the restoration serves it
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0 && g_GuideRtG.show == GSHOW_POTATO, "LOCK-HOLD-POTATO: the hand-back restores the potato itself");
        int prt = g_LastTickMs;
        Tick(prt + pLeft - 200);
        Check(PawnGuideGfxCursor() == 1 && strcmp(DlgId(), "guide_potato_chapter") == 0, "LOCK-HOLD-POTATO: the banked remainder has not run out - the potato still stands, G1 not yet complete");
        int pet = prt + pLeft + 200;
        for (int k = 0; k < 20 && PawnGuideGfxCursor() != 2; k++) { Tick(pet); pet += 200; }
        Check(PawnGuideGfxCursor() == 2 && g_Pawn.guideacc == 0, "LOCK-HOLD-POTATO (P2-1): once the remainder runs in its presence, the latched potato retires BY ITSELF and completes G1 - the potato's reading time survived the lock intact");
        settings.uianim = prevAnim;
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- v1.98.5 fix rounds 1+3: the lock never stops a foreign stage tenant, and the guide's show survives it as a restoration (P2-2) ----------
    {
        // the pairing the presenters' stage-busy gates make
        // unreachable in honest play, constructed directly (the
        // STA foreign-record idiom): a family reaction owns the
        // active dialogue while the guide runtime ALSO holds a
        // show identity of its own. Round 1 pinned the dialogue's
        // survival with a JOKE show - whose dismissal processing
        // is a no-op, so it could not prove the guide's show
        // survives. Round 3 (the reviewer's continuation): the
        // displaced show is a CHAPTER at a COMMENT stop, whose
        // dismissal processing ADVANCES the stop - if the show
        // were left live, the tenant's departure would consume
        // it unseen. The fix preserves it as a restoration:
        // captured, banked, cleared - and it returns whole after
        // the owed answer.
        Stage3Fixture(); SimulateFreshLaunch(); // the end-react setup: a fresh launch, the reaction fireable
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(g_FamReact.active && strcmp(DlgId(), "react_offswitch") == 0, "LOCK-FOREIGN: setup - the reaction owns the stage");
        PawnGuideWrite(1, 9, false); SaveSettings(); // the guide is In progress behind it, at stop 9
        g_GuideRtS.show = GSHOW_CHAPTER; g_GuideRtS.showId = "walk_tour_row"; g_GuideRtS.showStop = 9; g_GuideRtS.showSeen = true; // the guide's own chapter show, displaced (constructed - a CHAPTER, whose dismissal processing is meaningful: it would advance the stop)
        g_GuideRtS.rowEndArmed = true;
        PawnSettingsRowActivate(10); // End - the locked press
        Check(g_FamReact.active && strcmp(DlgId(), "react_offswitch") == 0, "LOCK-FOREIGN (P2-2): the foreign line is NOT stopped - it presents on, untouched");
        Check(g_GuideRtS.lockedOwed && g_GuideRtS.show == GSHOW_NONE && g_GuideRtS.lockedRestoreKind == GSHOW_CHAPTER && g_GuideRtS.lockedRestoreStop == 9, "LOCK-FOREIGN (P2-2 cont.): the guide's show is preserved as a RESTORATION - captured and cleared, not left live to be mistaken for a dismissal when the tenant leaves");
        DismissViaClicks(); Tick(1200); Tick(1400); // the reaction ends; the stage frees
        Check(strcmp(DlgId(), "guide_locked_end") == 0 && g_GuideRtS.show == GSHOW_LOCKED, "LOCK-FOREIGN (P2-2 cont.): the owed answer presents once the stage is free");
        Check(PawnGuideCursor() == 9, "LOCK-FOREIGN (P2-2 cont.): the guide cursor did NOT advance while the answer was owed - the displaced chapter was not consumed as a dismissal");
        int fat = g_LastTickMs;
        DismissViaClicks(); Tick(fat + 200); Tick(fat + 400); // the answer's dismissal arms the hand-back; the restoration serves it
        Check(strcmp(DlgId(), "walk_tour_row") == 0 && g_GuideRtS.show == GSHOW_CHAPTER && PawnGuideCursor() == 9, "LOCK-FOREIGN (P2-2 cont.): the original chapter is restored whole after the answer - still stop 9, still unconsumed");
        int fbt = g_LastTickMs;
        DismissViaClicks(); Tick(fbt + 200);
        Check(PawnGuideCursor() == 10, "LOCK-FOREIGN (P2-2 cont.): and the restored chapter's own dismissal advances it normally - the show survived intact");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- v1.98.5 fix round 3: the shared line ID cannot impersonate a guide show (P2-2, ownership) ----------
    {
        // guide_potato is the one remaining shared ID: the
        // Graphics page's potato REACTION speaks it, and reactions
        // are identified by STATE, never by line ID (the family
        // section's doctrine). Census first: no stop in either
        // guide carries it (G1's chapter lines are guide_quality
        // and guide_potato_chapter), so no live guide show can
        // hold it today - and the lock's stage test refuses a
        // reaction's tenancy on state regardless, so even a
        // constructed collision is treated as foreign.
        bool censusClean = true;
        for (int i = 0; i < kGuideS.stopCount; i++) if (strcmp(kGuideS.stops[i].lineId, "guide_potato") == 0) censusClean = false;
        for (int i = 0; i < kGuideG.stopCount; i++) if (strcmp(kGuideG.stops[i].lineId, "guide_potato") == 0) censusClean = false;
        Check(censusClean, "LOCK-FOREIGN-ID: census - no stop in either guide carries the reaction's shared ID (guide_potato)");
        GuideFixtureGfx(1); // the Graphics guide In progress at G1
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        PawnDialogueStop(); // whatever the fixture's tick presented is stopped - the stage is given to the reaction by hand below
        g_GuideRtG.show = GSHOW_CHAPTER; g_GuideRtG.showId = "guide_potato"; g_GuideRtG.showStop = 1; g_GuideRtG.showSeen = true; // the constructed collision: a Graphics chapter show carrying the reaction's own ID (constructed)
        Check(PawnSpeak("guide_potato", PRIO_TOUR, 1200), "LOCK-FOREIGN-ID: setup - the reaction's line presents");
        g_FamReact.active = true; g_FamReact.lineId = g_Dlg.line ? g_Dlg.line->id : nullptr; g_FamReact.homePage = UI_GRAPHICS; // the reaction state, as its presenter leaves it
        GraphicsBack(); // the locked press on the Graphics page
        Check(g_FamReact.active && strcmp(DlgId(), "guide_potato") == 0, "LOCK-FOREIGN-ID (P2-2): despite the matching ID, the reaction is a FOREIGN tenant by state - its dialogue is not stopped or mistaken for the guide's show");
        Check(g_GuideRtG.lockedOwed && g_GuideRtG.show == GSHOW_NONE && g_GuideRtG.lockedRestoreKind == GSHOW_CHAPTER && g_GuideRtG.lockedRestoreStop == 1, "LOCK-FOREIGN-ID (P2-2): the displaced show is preserved as a restoration and the answer is owed, exactly as with any foreign tenant");
        PawnFamilyReactionStop(); PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- v1.98.5 fix round: the tour refusal explains itself when the lock declines (P2-3) ----------
    {
        // the Settings guide In Progress with the Pawn OFF: the
        // lock declines (it binds a speaking guide, not a
        // silenced record), and the refusal seam still answers -
        // by status, in the no-ending wording, with no lock
        // line. The tour ROW itself is inert while he is off
        // (its arm's consent/toggle gate), so the seam is called
        // directly here - the totality-defence idiom: the pin is
        // on the seam's own discipline for any caller.
        GuideFixture(0);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        FlipOffDirect(); // off, with the guide's record still In Progress
        Check(!g_Pawn.enabled && PawnGuideState() == 1, "LOCK-OFF-TOUR: setup - off, the guide still In Progress");
        Check(PawnTourGuideRefusal(), "LOCK-OFF-TOUR (P2-3): the seam refuses the tour transition");
        Check(StatusIs("his Settings guide is in progress - finish it first") && !g_Dlg.active && !g_GuideRtS.lockedOwed, "LOCK-OFF-TOUR (P2-3): the refusal is the status, in the no-ending wording - no lock line appears and none is owed");
        PawnSettingsRowActivate(9); // the row itself, while off
        Check(g_Pawn.tour == 0, "LOCK-OFF-TOUR: the tour row is inert while he is off (its own gate) - the seam's status above is the fallback discipline, not the row's behaviour");
        PawnStatusDismiss();
        winW = 700; winH = 700;
    }

    // ---------- Stage 3 fix round: a resolution commit behind a failed save (P2) ----------
    {
        // the non-Windows fullscreen path: a changed
        // resolution whose save FAILS committed nothing, so
        // the fiddle count must not move (the windowed path
        // and the confirmation transaction already gate on
        // their saves; this branch did not)
        Stage3Fixture();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000); // the family visit begins
        fullscreenOn = true; settings.fullscreen = 1; settings.resw = 1280; settings.resh = 720;
        int before = g_FiddleCount;
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); } // the suite's save-failure seam: the temp name is squatted
        ResApplyChoice(1366, 768); // the dimensions change, the save fails
        Check(g_FiddleCount == before, "res save: a changed resolution behind a FAILED save counts no family adjustment");
        Check(settings.resw == 1280 && settings.resh == 720, "res save: a FAILED save also rolls the preference back - the attempted values do not stay live in memory for a later, unrelated save to persist (rollback fix)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        ResApplyChoice(1600, 900); // the dimensions change, the save lands
        Check(g_FiddleCount == before + 1, "res save: the same change behind a successful save counts exactly one");
        Check(settings.resw == 1600 && settings.resh == 900, "res save: a successful save leaves the new values standing");
        fullscreenOn = false; settings.fullscreen = 0;
    }

    // ---------- Stage 3 fix round: the Quit dwell resets at the change (P2) ----------
    {
        // the dwell is reset by the selection-change paths,
        // not by the tick's sampling: a move away from Quit
        // and back BETWEEN two ticks restarts it, where the
        // sampled reset saw Quit at both ticks and kept the
        // stale timestamp alive
        Stage3Fixture();
        ui = UI_MENU; menuPage = MenuPage::Main;
        Tick(1000); // the arrival
        mainMenuSel = MAIN_QUIT_STOP; // Quit
        Tick(2000); // the dwell begins
        Check(g_QuitSinceMs == 2000, "quit dwell: setup - the dwell is running");
        lastTickMs = glutGet(GLUT_ELAPSED_TIME); // keep KickTimer from firing a stray real-time tick inside the key handler
        OnSpecial(GLUT_KEY_UP, 0, 0); // away from Quit, between ticks
        lastTickMs = glutGet(GLUT_ELAPSED_TIME);
        OnSpecial(GLUT_KEY_DOWN, 0, 0); // and back, still between ticks
        Check(mainMenuSel == MAIN_QUIT_STOP && g_QuitSinceMs == -1, "quit dwell: the change itself reset the dwell, before any tick sampled it");
        Tick(8000); // the OLD dwell would have completed here (2000 + 6000)
        Check(strcmp(DlgId(), "menu_quit_hover") != 0 && g_QuitSinceMs == 8000, "quit dwell: no fire from the stale timestamp - the dwell restarted at this tick");
        Tick(14000); // the restarted dwell completes
        Check(strcmp(DlgId(), "menu_quit_hover") == 0, "quit dwell: the restarted dwell still fires, 6 s after the restart");
        mainMenuSel = 0;
    }


    // ================= v1.97.0 polish round: §T1-§T11 =================
    // ---------- §T1: line-table integrity (G1) ----------
    {
        // every key exactly once (the table is scanned through its
        // own exports: a duplicate key would shadow in PawnFindLine,
        // so uniqueness is asserted on the raw id list)
        bool unique = true;
        for (int i = 0; i < PawnLineCount(); i++)
            for (int j = i + 1; j < PawnLineCount(); j++)
                if (strcmp(PawnLineIdAt(i), PawnLineIdAt(j)) == 0) unique = false;
        Check(unique && PawnLineCount() == 106, "W1 Step 4: 106 keys, each exactly once (103 + Step 4's three transition lines)");
        // the twelve new keys, byte-for-byte per brief section 3
        Check(strcmp(PawnLineText("react_offswitch"), "You are looking at my off switch. I can see you looking. I am not nervous. Pawns do not sweat.") == 0, "T1: react_offswitch text (3.2)");
        Check(strcmp(PawnLineText("guide_potato_chapter"), "That was me. I did that. I am a potato now. Your turn - change it to anything. Even back. Especially back.") == 0, "T1: guide_potato_chapter text (3.4)");
        Check(strcmp(PawnLineText("tut_resume"), "Ah, there you are. New game, same tour - right where we left it. I waited. I am magnificent at waiting.") == 0, "T1: tut_resume replaced text (3.5)");
        Check(strcmp(PawnLineText("tut_resume_days"), "Days, that took. I counted them. The tour is exactly where you left it. So am I. That is the job.") == 0, "T1: tut_resume_days text (3.5)");
        Check(strcmp(PawnLineText("tut_game_finished"), "Game over - and the tour is not. We were in the middle of something. It will keep. So will I.") == 0, "T1: tut_game_finished text (3.6)");
        Check(strcmp(PawnLineText("end_win_2"), "Another one. I keep a list of my contributions. It is a short list. It says 'morale'.") == 0, "T1: end_win_2 text (3.7)");
        Check(strcmp(PawnLineText("end_lose_2"), "Again? The knights send their regards. I made that up. Blame them anyway.") == 0, "T1: end_lose_2 text (3.7)");
        Check(strcmp(PawnLineText("menu_idle_long_2"), "Still here. Still a pawn. The profession has not changed.") == 0, "T1: menu_idle_long_2 text (3.8)");
        Check(strcmp(PawnLineText("menu_idle_long_3"), "I have been practising standing still. I am ready for the championships.") == 0, "T1: menu_idle_long_3 text (3.8)");
        Check(strcmp(PawnLineText("crossroads_tour"), "A scheduling problem. The tour is still running, and this page is guide country. Finish the tour first - or park it, and I guide you here?") == 0, "T1: crossroads_tour text (5.3)");
        Check(strcmp(PawnLineText("crossroads_stay"), "Good. Tour first. I respect a priority. Even one that is not me.") == 0, "T1: crossroads_stay text (5.3)");
        Check(PawnLineText("crossroads_to_guide") == nullptr, "T1 v1.98.4: crossroads_to_guide is RETIRED - no path speaks it under the per-page crossroads (its Graphics successors are pinned below)");
        Check(strcmp(PawnLineText("crossroads_to_guide_gfx"), "Parked. The tour waits where it stands. This page has a guide of its own, and it starts here - first stop is the big lever. Stay put.") == 0, "T1 v1.98.4: crossroads_to_guide_gfx text (brief 7.2, DRAFT)");
        Check(strcmp(PawnLineText("crossroads_to_guide_gfx_offer"), "Parked. The tour waits where it stands. But no guiding yet - I have a question waiting for you on the Settings page. Answer it 'now' and my Settings tour begins; answer 'later' and this page's tour is yours to start, from its own row, right here.") == 0, "T1 v1.98.4: crossroads_to_guide_gfx_offer text (brief 7.2, DRAFT)");
        Check(strcmp(PawnLineText("guide_done_gfx"), "And that is every pixel worth a guided tour. The rest you can poke on your own time. You drive, I comment. Same arrangement, glossier room.") == 0, "T1 v1.98.4: guide_done_gfx text (brief 9, DRAFT)");
        Check(strcmp(PawnLineText("guide_recommend_gfx"), "That is this page done. The Graphics page has a tour of its own, if you ever fancy it - the big lever, the shadows, my two wardrobes. It starts from its own row over there. No rush. I will be here, being patient, professionally.") == 0, "T1 v1.98.4: guide_recommend_gfx text (brief 9, DRAFT)");
        Check(strcmp(PawnLineText("guide_recommend_settings"), "That is the graphics done. The Settings page has a tour of its own - the sounds, the room, and a few rows of mine I would rather not describe without blushing. It starts from my row over there. Whenever you like.") == 0, "T1 v1.98.4: guide_recommend_settings text (brief 9, DRAFT)");
        Check(strcmp(PawnLineText("tut_ended"), "Oh - ending it there? Fine. The tour lives in Settings, if you ever want it back. I will be here. Standing. It is a whole thing.") == 0, "T1: tut_ended text (3.9)");
        Check(strcmp(PawnLineText("walk_music"), "Music volume. Five songs share this slider. Up, down, gone entirely - give it a nudge and hear what changes.") == 0, "W1: walk_music text (5.5.2)");
        Check(strcmp(PawnLineText("walk_effects"), "Effects volume. Every click and thud - and every blip I make. My whole voice is on this slider. No pressure.") == 0, "W1: walk_effects text (5.5.2)");
        Check(strcmp(PawnLineText("walk_camera"), "Camera speed. How fast the view swings when you look around. Slow is a stroll. Fast is a merry-go-round. Try both.") == 0, "W1: walk_camera text (5.5.2)");
        Check(strcmp(PawnLineText("walk_scene"), "The room we stand in. There are four, and I live in all of them. This chooses which one. Change it - the walls are used to it.") == 0, "W1: walk_scene text (5.5.2)");
        Check(strcmp(PawnLineText("walk_scene_again"), "This one you have already tried - you changed my room once, under orders, and survived. It still works. Again, if you like.") == 0, "W1: walk_scene_again text (5.5.2)");
        Check(strcmp(PawnLineText("walk_theme"), "What the board wears. Different colours, different mood. The pieces never notice. I always notice. Try one on.") == 0, "W1: walk_theme text (5.5.2)");
        Check(strcmp(PawnLineText("walk_shadows_piece"), "Piece shadows - mine and every piece's. Projected is honest. Blob is a puddle with confidence. Off is denial. Try them.") == 0, "W1: walk_shadows_piece text (5.5.2)");
        Check(strcmp(PawnLineText("walk_shadows_scene"), "Scene shadows. The room's own shadows - pillars, corners, atmosphere. On costs a little speed. Off costs a little soul.") == 0, "W1: walk_shadows_scene text (5.5.2)");
        Check(strcmp(PawnLineText("walk_reset"), "The reset row. Two presses and I forget everything - the tour, this walk, you. No need to press it - press me instead, and we carry on.") == 0, "W1 v1.98.5: walk_reset text - the dare is gone at the owner's ruling; the first of the no-need beats (DRAFT - the owner's veto at re-play stands)");
        Check(strcmp(PawnLineText("walk_reset_tried"), "Ha - nothing. That is the rule now: nothing that closes me works while I am mid-explanation. I finish first. Press me, and we carry on.") == 0, "W1 v1.98.5: walk_reset_tried text - rewritten for the cut-off lock (it is now every mid-guide Reset press's answer, not only S6's)");
        Check(strcmp(PawnLineText("walk_tour_row"), "My other tour - the game one. First game, first move, the keys that matter. This row starts it, resumes it, ends it. You do not need to press this one either - we are doing the settings one. Stay with me.") == 0, "W1 v1.98.5: walk_tour_row text - the second no-need beat");
        Check(strcmp(PawnLineText("guide_offswitch"), "And this... is the button that closes me. This one you do not need to press either. I am showing it to you because I trust you. That was not a guilt trip. It was a little bit a guilt trip.") == 0, "W1 v1.98.5: guide_offswitch text - the third no-need beat joins its v1.97 line");
        Check(strcmp(PawnLineText("guide_locked_off"), "Not while I am talking. That switch closes me, and I have not finished. It works again the moment I am done - press me, and we carry on.") == 0, "W1 v1.98.5: guide_locked_off text (DRAFT)");
        Check(strcmp(PawnLineText("guide_locked_tour"), "Not yet. The tour waits until I finish - and I am not long. Press me, and we carry on.") == 0, "W1 v1.98.5: guide_locked_tour text (DRAFT)");
        Check(strcmp(PawnLineText("guide_locked_end"), "You cannot end me mid-sentence. I finish, and then the row is yours again. Press me, and we carry on.") == 0, "W1 v1.98.5: guide_locked_end text (DRAFT)");
        Check(strcmp(PawnLineText("guide_locked_back"), "Leaving cuts me off mid-sentence. I finish first - it is not far now. Press me, and we carry on.") == 0, "W1 v1.98.5: guide_locked_back text (DRAFT)");
        Check(strcmp(PawnLineText("walk_guider_ask"), "So here is my one request of the whole walk: do not press it. I have asked for nothing else. I am asking for this.") == 0, "W1: walk_guider_ask text (5.5.2)");
        Check(strcmp(PawnLineText("walk_guider_back"), "You pressed it. Everything went quiet, and then you brought me back. I am choosing to remember the second part.") == 0, "W1: walk_guider_back text (5.5.2)");
        Check(strcmp(PawnLineText("guide_done"), "And that is every setting worth a guided tour. The rest you can poke on your own time. You drive, I comment. It has always been the arrangement. Now it is official.") == 0, "W1: guide_done revised text (5.5.1)");
        Check(PawnLineText("guide_sound") == nullptr && PawnLineText("guide_camera_scene") == nullptr && PawnLineText("guide_shadows") == nullptr
              && PawnLineText("guide_screen") == nullptr && PawnLineText("guide_his_rows") == nullptr,
              "W1: the five retired IDs do not resolve - guide_sound, guide_camera_scene, guide_shadows, guide_screen, guide_his_rows are gone from the table");
        // the three protected verbatim lines, unchanged
        Check(strcmp(PawnLineText("menu_idle_long"), "Take your time. I'm a pawn. Standing still is my entire profession.") == 0, "T1: protected verbatim - menu_idle_long");
        Check(strcmp(PawnLineText("menu_music_switch"), "We have five songs. You've heard all of them. Twice. I counted.") == 0, "T1: protected verbatim - menu_music_switch");
        Check(strcmp(PawnLineText("end_resign_fast"), "Bold. I usually get captured against my will, but sure, your way works too.") == 0, "T1: protected verbatim - end_resign_fast (as restored, 3.1)");
        Check(strcmp(PawnLineText("react_reset"), PawnLineText("walk_reset")) != 0, "W1: react_reset != walk_reset (the A6 photocopy cannot return)");
        Check(strcmp(PawnLineText("guide_potato"), PawnLineText("guide_potato_chapter")) != 0, "T1: the two potato keys differ");
    }

    // ---------- §T3: one-shot queueing (G2/A4) ----------
    {
        // event order: promotion + check owed together present in event order
        TourFixture(0);
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, true, true); // promotion, then check, in one move
        Check(g_TourOneShotCount == 2 && strcmp(g_TourOneShotQueue[0], "tut_promotion") == 0 && strcmp(g_TourOneShotQueue[1], "tut_check") == 0
              && !PawnBeatFlag(PAWN_BEAT_FLAG_PROMO) && !PawnBeatFlag(PAWN_BEAT_FLAG_CHECK),
              "T3: promotion + check owed together queue in event order, heard-bits unset");
        Tick(1000);
        Check(strcmp(DlgId(), "tut_promotion") == 0 && PawnBeatFlag(PAWN_BEAT_FLAG_PROMO) && !PawnBeatFlag(PAWN_BEAT_FLAG_CHECK), "T3: the head presents first and sets only its own bit");
        DismissViaClicks(); Tick(1100);
        Check(strcmp(DlgId(), "tut_check") == 0 && PawnBeatFlag(PAWN_BEAT_FLAG_CHECK), "T3: the second one-shot follows in order");
        DismissViaClicks();
        // departure clearing, both halves
        TourFixture(0);
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, true, false);
        Check(g_TourOneShotCount == 1 && (g_TourOwedMask & PAWN_BEAT_FLAG_PROMO), "T3: setup - a one-shot is owed");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1000); // the departure
        Check(g_TourOneShotCount == 0 && g_TourOwedMask == 0 && !PawnBeatFlag(PAWN_BEAT_FLAG_PROMO),
              "T3: departure clears the FIFO AND the owed mask, and the persisted bit was never set");
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, true, false); Tick(1100);
        Check(strcmp(DlgId(), "tut_promotion") == 0, "T3: a later tour game can earn the departed one-shot again");
        DismissViaClicks();
        // THE persistence regression sequence (exact): queue -> unrelated
        // successful SaveSettings -> depart -> reload from the written
        // record -> the persisted bit is unset and re-earnable
        TourFixture(0);
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, true, false);
        Check(g_TourOneShotCount == 1, "T3 persist: setup - the promotion is queued");
        Check(SaveSettings(), "T3 persist: an unrelated successful SaveSettings lands");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_PROMO) && FileContains("pawnbeat=2"), "T3 persist: the written record carries the advanced cursor (2 - beats 0/1 completed by the game start and the move) and NO promo bit (256) - the queued flag never reached g_Pawn.beat");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1000); // depart
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings(); // simulate a restart from the written record
        Check(g_Pawn.tour == 1 && !PawnBeatFlag(PAWN_BEAT_FLAG_PROMO), "T3 persist: after the reload the PROMO bit is unset");
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, true, false); Tick(1100);
        Check(strcmp(DlgId(), "tut_promotion") == 0, "T3 persist: the event can be earned again in a new tour game");
        DismissViaClicks();
        // OFF/ON while queued: the queue and owed mask survive silence
        TourFixture(0);
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, true, false);
        PawnSettingsRowAdjust(7, -1); // switch him off
        Check(g_TourOneShotCount == 1 && (g_TourOwedMask & PAWN_BEAT_FLAG_PROMO), "T3: switch-off PRESERVES the queue and the owed mask (4.2.6)");
        Tick(1000);
        Check(!g_Dlg.active, "T3: nothing presents while he is disabled");
        PawnSettingsRowAdjust(7, 1); // back on
        ui = UI_GAME; Tick(1100);
        Check(strcmp(DlgId(), "tut_promotion") == 0, "T3: switch-on presents the queued head into the free stage");
        DismissViaClicks();
        // core completion with an owed one-shot: it presents before tut_done
        TourFixture(4);
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, false, true); // check owed while the last core beat pends
        PawnNoteHintDisplayed(); // the core completes (cursor 5)
        Tick(1000);
        Check(strcmp(DlgId(), "tut_check") == 0, "T3: core completion with an owed one-shot presents it BEFORE tut_done (4.2.5)");
        DismissViaClicks(); Tick(1100);
        Check(strcmp(DlgId(), "tut_hint_done") == 0, "T3: the hint beat's own completion line follows the retired one-shot");
        DismissViaClicks(); Tick(1200); Tick(1400);
        Check(strcmp(DlgId(), "tut_done") == 0, "T3: tut_done follows the retired one-shot");
        DismissViaClicks();
    }

    // ---------- Wave 2 W4 (state half): the marker exports - (page, row), presented-latched (section 5.3.1) ----------
    {
        GuideFixture(6);
        Check(PawnGuidePendingRow() == -1, "W4 exports: stop 6 pending but NOT yet presented - the export is -1 (the marker follows the presented latch, section 5.3.1)");
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // the budget joke (v1.98.2: stop 6's completion carries it) - spent here so the stop's own line is the one that presents
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 0); Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0 && PawnGuidePendingRow() == 0 && PawnGuidePendingRowPage() == UI_GRAPHICS && PawnGuidePendingLineActive(), "W4 exports: stop 6 presented - the export reads (Graphics, row 0), its line the active dialogue (full-alpha condition)");
        GuideFixture(9);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(1000);
        Check(PawnGuidePendingRow() == 1 && PawnGuidePendingRowPage() == UI_GRAPHICS, "W4 exports: stop 9 reads (Graphics, row 1) - ONE row, where the group marker ringed two");
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // the opening joke is another stop's business
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(PawnGuidePendingRow() == 0 && PawnGuidePendingRowPage() == UI_SETTINGS && PawnGuidePendingLineActive(), "W4 exports: stop 0 pending and presented, its line the active dialogue");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1200); // the show suspends
        Check(PawnGuidePendingRow() == -1 && !PawnGuidePendingLineActive(), "W4 exports: suspended - the export is -1 and no line is active");
        ui = UI_SETTINGS; Tick(1400);
        Check(PawnGuidePendingRow() == 0, "W4 exports: restored at home, the row returns");
        PawnDialogueStop();
        ResetPawnWorld();
        Check(PawnGuidePendingRow() == -1, "W4 exports: no guide running - the export is -1");
        // the beat-0 ring's band export (its three-pass geometry -
        // outsets 3s/4.2s/5.4s, radius 8s - is drawn from the band
        // this export resolves; the passes themselves are a
        // draw-side constant in pawn.cpp/ui.cpp, source-verified)
        ui = UI_MENU; menuPage = MenuPage::Main;
        float bx0, by0, bx1, by1;
        Check(MainMenuNewGameBand(bx0, by0, bx1, by1) && bx1 > bx0 && by1 > by0, "T5: the beat-0 ring's band resolves on Main");
        winW = 700; winH = 700;
    }

    // ---------- §T4 tail (v1.98.3 RE-PIN): a change BEFORE
    // presentation now latches - the latch arms at PENDING ----------
    {
        // This block pinned the Wave 2 rule (§5.1 B1: the latch
        // requires presented; a pre-presentation change "completes
        // and skips nothing"). The owner's v1.98.2 re-play reversed
        // the rule: he flipped stop 5's setting before its line
        // appeared, the change was discarded, and the walk stalled
        // with no signal. The latch now arms at pending - the
        // change is BANKED, and read-first is kept by the carry-on's
        // completeness gate instead of by the discard: the line
        // still presents in full, and only its dismissal (behind a
        // complete delivery) spends the banked change.
        GuideFixture(0);
        ui = UI_SETTINGS;
        PawnNoteGuideChanged(UI_SETTINGS, 0); // a change with no line up
        Check(g_GuideRtS.stopLatched[0], "T4 (v1.98.3): a change before the stop's line was presented DOES latch - the latch arms at pending, the change is banked");
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "joke_bubble") == 0, "T4: stop 0's joke still rides first, ahead of the stop's presentation");
        DismissAndAdvance(1100);
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1300);
        Check(strcmp(DlgId(), "walk_music") == 0, "T4: the stop still presents normally afterwards - the banked change skipped no line");
        DismissViaClicks(); Tick(1500);
        Check(PawnGuideCursor() == 1, "T4 (v1.98.3): and the banked change IS counted at the line's dismissal - the stop completes on the change he made before it");
    }

    // ---------- §T10: joke relocation (G5) ----------
    {
        GuideFixture(6); // stop 6 pending, budget flag unset (Wave 2: the joke rides the Graphics walk's first stop)
        winW = 700; winH = 700;
        settings.autopreset = 0; ApplyPreset(2); // a known tier standing, as in WALK-FOCUS (b)/(d)
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 0); Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "T10 v1.98.2: guide_preset presents FIRST - joke_budget no longer rides G0's presentation (the cold open did not land, the owner's re-play)");
        graphicsSel = 0; GraphicsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideGfxCursor() == 1 && strcmp(DlgId(), "joke_budget") == 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "T10 v1.98.2: the joke rides the stop's COMPLETION - behind the change, on Graphics, its flag set at presentation on the Graphics record");
        DismissViaClicks(); Tick(9200); Tick(9400);
        Check(strcmp(DlgId(), "guide_quality") == 0, "T10 v1.98.2: the joke's dismissal is processed on its home page (Graphics) and G1 follows there - the home discipline T10 was built for, on the new occasion");
        DismissViaClicks();
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE; // the opening joke only - budget is the flag under test
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET), "T10: at stop 0 the joke does NOT present and its flag stays unset (the Graphics record's flag - the derivation reads Graphics cursor, and the Settings walk has not started that guide)");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- §T7: description band (G4/item 1) ----------
    {
        for (int sz = 0; sz < 2; sz++) {
            int w = sz == 0 ? 700 : 1920, h = sz == 0 ? 700 : 1080;
            SettingsLayout L = ComputeSettingsLayout(w, h, 0);
            float s = UiLayoutScaleFor(w, h);
            CheckNear(L.descBase, L.rowBandBot[SETTINGS_ROWS - 1] - 2.0f * s, 0.6f, "T7: descBase derives from the Back band (Back band bottom - 2s) at both sizes");
            Check(L.descBase < L.rowBandBot[SETTINGS_ROWS - 1] && L.descBase - 32.0f * s > L.foot1Base, "T7: the reserved band (descBase down 32s: two lines + margins) hangs below the Back band and clears the footer - the plate contains it (the draw extends plateBot to descBase - 32s)");
            SettingsLayout G = ComputeSettingsLayout(w, h, 1);
            CheckNear(G.descBase, 114.0f * s, 0.6f, "T7: Graphics (kind 1) keeps the shared descBase - section 6.1 touches kind 0 only");
        }
    }

    // ---------- §T8: row composition (G4/item 2) ----------
    {
        // every producible state string of rows 8/9 splits into
        // label + state at the ": " seam
        auto splitOk = [](const string& full, const char* label) {
            string a, b; SplitRowLabel(full, a, b);
            return a == label && !b.empty() && full == a + ": " + b;
        };
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        Check(splitOk(SettingsRowLabel(9), "Guider's tour") && splitOk(SettingsRowLabel(10), "Guider's guide"), "T8: unstarted rows split label + state");
        g_Pawn.tour = 1; g_Pawn.beat = 0;
        Check(splitOk(SettingsRowLabel(9), "Guider's tour"), "T8: tour Start splits");
        g_Pawn.beat = 2;
        Check(splitOk(SettingsRowLabel(9), "Guider's tour"), "T8: tour Resume splits");
        g_TourRowEndArmed = true;
        Check(splitOk(SettingsRowLabel(9), "Guider's tour"), "T8: tour End tour splits");
        g_TourRowEndArmed = false;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED;
        Check(SettingsRowLabel(9) == "Guider's tour: Paused for the guide" && splitOk(SettingsRowLabel(9), "Guider's tour"), "T8: the suspended arm splits (and reads exactly as section 5.3.2.5 names it)");
        g_Pawn.beat &= ~PAWN_BEAT_FLAG_SUSPENDED;
        g_Pawn.tour = 2;
        Check(splitOk(SettingsRowLabel(9), "Guider's tour"), "T8: tour Completed - Replay splits (its state carries the dash, the seam is the colon)");
        PawnGuideWrite(1, 4, false);
        Check(splitOk(SettingsRowLabel(10), "Guider's guide"), "T8: guide Resume splits");
        g_GuideRtS.rowEndArmed = true;
        Check(splitOk(SettingsRowLabel(10), "Guider's guide"), "T8: guide End guide splits");
        g_GuideRtS.rowEndArmed = false;
        PawnGuideWrite(2, 14, false);
        Check(splitOk(SettingsRowLabel(10), "Guider's guide"), "T8: guide Completed - Replay splits");
        // the state lands in the value column's span: the split
        // value, drawn at the layout's value x, ends inside the plate
        {
            SettingsLayout L = ComputeSettingsLayout(700, 700, 0);
            string a, b; SplitRowLabel(SettingsRowLabel(9), a, b);
            float vw = UITextWidthAtSize(b.c_str(), 14, 0, 700, 700);
            Check(L.rowValueCx[8] - vw / 2 >= L.rowLabelX[8] && L.rowValueCx[8] + vw / 2 <= L.rowHitX1[8] + 24.0f * L.s + 0.6f, "T8: the state text, centred on the layout's value anchor, lands in the value column's span");
        }
        // non-adjustable recomposition: Back and Reset byte-identical
Check(SettingsRowLabel(11) == "Back", "T8: Back renders byte-identically");
        Check(splitOk(SettingsRowLabel(6), "Language"), "T8: the language row splits label + state like its family");
        Check(PawnSettingsRowLabel(8) == "Reset the Guider", "T8: Reset renders byte-identically");
        winW = 700; winH = 700;
    }


    // ---------- §T6: the crossroads (G3/B3) ----------
    {
        // entry presents the question on Settings, with presence,
        // drawing and chips asserted - and Controls has no presence
        TourFixture(1);
        winW = 700; winH = 700;
        ui = UI_CONTROLS; Tick(500);
        Check(!PawnFamilyPresent(), "T6: Controls has NO family presence (asserted, as today)");
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0 && PawnFamilyPresent() && PawnChipsVisible(), "T6: family entry with the tour running presents the question on Settings - presence holds through the crossroads exception");
        DrawOnce();
        Check(g_BubShownValid && g_ChipCount == 2 && g_Chips[0].id == 8 && g_Chips[1].id == 9, "T6: the draw emits the bubble and BOTH crossroads chips (ids 8/9 standing in g_Chips)");
        // dismissal = decline-for-visit; re-offered next visit, never suppressed
        DismissViaClicks(); Tick(1100);
        Check(!g_Dlg.active && !PawnFamilyPresent(), "T6: after the question is dismissed, presence is gone for the rest of the visit - the exception does not leak");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1200);
        ui = UI_SETTINGS; Tick(1300);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T6: the question re-offers on the next visit (decline is for the visit only)");
        // chip 8: finish-first - the stay acknowledgement, then presence ends
        Check(ClickChip(8), "T6: chip 8 (Finish the tour first) is clickable at its drawn rect");
        Tick(1400);
        Check(strcmp(DlgId(), "crossroads_stay") == 0 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && g_Pawn.tour == 1, "T6: chip 8 answers stay - the tour runs on, unsuspended");
        DismissViaClicks(); Tick(1500);
        Check(!PawnFamilyPresent(), "T6: after the stay acknowledgement is dismissed, presence is false again for the visit");
        // Graphics: presence, drawing and chips asserted there too
        // (at 1920x1080: the question wraps to one line there - at
        // 700x700 its two wrapped lines + chips exceed Graphics'
        // 77s span and the fit gate would defer it, per section 6.4.6)
        TourFixture(1);
        g_WasInFamily = false;
        winW = 1920; winH = 1080;
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0 && PawnFamilyPresent(), "T6: the question presents on Graphics too, presence holding");
        DrawOnce();
        Check(g_BubShownValid && g_ChipCount == 2 && g_Chips[0].id == 8 && g_Chips[1].id == 9, "T6: on Graphics the bubble and both chips stand in the draw");
        Check(ClickChip(8), "T6: on Graphics, chip 8 dispatches the finish-first answer");
        Tick(1100);
        Check(strcmp(DlgId(), "crossroads_stay") == 0, "T6: the stay acknowledgement presents on its home page (Graphics)");
        DismissViaClicks(); Tick(1200);
        Check(!PawnFamilyPresent(), "T6: after the Graphics stay acknowledgement, presence ends for the visit");
        winW = 700; winH = 700; g_WasInFamily = false;
    }
    {
        // "Guide me here" with the offer RESOLVED: SUSPENDED + guide
        // start in one transaction; while suspended the tour is parked
        TourFixture(1);
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings(); // offer answered Now, guide not started
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T6 suspend: the question is up");
        Check(ClickChip(9), "T6 suspend: chip 9 (Guide me here) is clickable");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideState() == 1, "T6 suspend: one answer sets SUSPENDED and starts the guide");
        Check(FileContains("pawnbeat=25"), "T6 suspend: the transaction persisted all three (beat cursor 1 + SUSPENDED bit 3 + parking owner SETTINGS at bits 4-5 - separation section 7.1: the crossroads answer Binds in the same write)");
        Check(SettingsRowLabel(9) == "Guider's tour: Paused for the guide" && !PawnSettingsRowAdjustable(9), "T6 suspend: row 8 reads Paused for the guide and is not adjustable");
        PawnStatusDismiss();
        PawnSettingsRowActivate(9);
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first") && g_Pawn.tour == 1 && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "T6 suspend: activating row 8 posts NOTHING (separation section 10) - the footer shows the DERIVED condition (i-S, matrix row 1) because SUSPENDED + owner SETTINGS + the Settings guide In Progress say so, and the activation changes nothing");
        Check(!PawnTourStateOn(), "T6 suspend: the EFFECTIVE tour predicate is off while suspended (notes inert, beat-0 ring off, tour service parked)");
        int beatBefore = g_Pawn.beat;
        PawnNoteMove(PAWN_SRC_PLAYER, true, true);
        Check(g_Pawn.beat == beatBefore && g_TourOneShotCount == 0, "T6 suspend: tour notes are inert while suspended - no one-shot queues, no beat moves");
        // guide completion clears SUSPENDED in its transaction
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "T6 suspend: the guide completion transaction lands");
        Check(PawnGuideState() == 2 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "T6 suspend: completion clears SUSPENDED in the same transaction");
        // an ending clears it too (v1.98.5: driven directly -
        // the row's End is locked while the guide runs; the
        // Release the old transaction carried is the ending's
        // own, and it lands identically)
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnGuideWrite(1, 0, false); SaveSettings();
        EndGuideDirectS();
        Check(PawnGuideState() == 3 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "T6 suspend: the ending clears SUSPENDED with the same Release");
        winW = 700; winH = 700;
    }
    {
        // STATUS (separation section 10 re-pin): the tour-paused
        // text is no longer a posted note with a lifetime - it is
        // a DERIVED condition, recomputed from state on every
        // read. The v1.98.3 policing this chapter pinned is gone:
        // nothing is posted by the suspended arm, nothing needs
        // clearing, and the text vanishes the moment its
        // condition stops standing - the immortal-red-text defect
        // class is closed by construction.
        TourFixture(1);
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings(); // offer answered Now, guide not started
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "STATUS: setup - the crossroads question is up (the T6 suspend shape)");
        Check(ClickChip(9), "STATUS: setup - Guide me here is answered");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideState() == 1 && PawnBeatOwner() == PAWN_OWNER_SETTINGS, "STATUS: setup - suspended, guide running, owner SETTINGS (the answer Bound it)");
        PawnStatusDismiss(); // the transient store is empty and stays irrelevant here
        PawnSettingsRowActivate(9); // the suspended arm: posts nothing under section 10
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STATUS: the footer shows condition (i-S, matrix row 1) - derived, never posted");
        Tick(1200);
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STATUS: while SUSPENDED stands the condition shows - there is no policing left to leave it or clear it");
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "STATUS: the guide completion transaction lands");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnStatusView()[0] == 0, "STATUS: completion clears the CONDITION in its own transaction - the footer is empty IMMEDIATELY, no tick, no policing (the root fix, pinned)");
        Tick(1400);
        Check(PawnStatusView()[0] == 0, "STATUS: and it stays empty");
        // the End path is the lock's now (v1.98.5): under a
        // fresh suspension the condition shows again; pressing
        // the armed End is answered by the lock's line and
        // resolves NOTHING - condition, suspension and run all
        // stand, and no transient is posted. The pair resolves
        // only at the finish, as the completion half above pins.
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnGuideWrite(1, 0, false); PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings(); // the honest-play shape: the running guide owns the parking
        PawnStatusDismiss();
        PawnSettingsRowActivate(9);
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STATUS: the condition shows again under the fresh suspension");
        g_GuideRtS.rowEndArmed = true;
        PawnSettingsRowActivate(10); // End guide - the locked press
        Check(PawnGuideState() == 1 && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && strcmp(DlgId(), "guide_locked_end") == 0, "STATUS: the locked End resolves nothing - the condition stands, the suspension stands, and his answer is on the stage instead of a transient");
        DismissViaClicks();
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "STATUS: the completion transaction lands");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnStatusView()[0] == 0, "STATUS: and completion clears the condition as before - the pair resolves at the finish, not before");
        winW = 700; winH = 700;
    }
    {
        // save failure at the crossroads choice: both records
        // unchanged, the question stays up
        TourFixture(1);
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings();
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T6 savefail: the question is up");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        Check(ClickChip(9), "T6 savefail: chip 9 is clicked");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideState() == 0 && strcmp(DlgId(), "crossroads_tour") == 0,
              "T6 savefail: a failed save at the choice changes NEITHER record and the question stays up");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        // save failure at a resolution seam: the rollback is whole
        Check(ClickChip(9), "T6 savefail: with saves healthy the answer lands");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideState() == 1, "T6 savefail: setup - suspended, guide running");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        Check(!PawnGuideComplete(kGuideS, g_GuideRtS), "T6 savefail: the completion transaction reports its failure");
        Check(PawnGuideState() == 1 && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "T6 savefail: the resolution rollback is WHOLE - guide state and SUSPENDED both unchanged");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        Check(PawnGuideComplete(kGuideS, g_GuideRtS) && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "T6 savefail: with saves healthy the resolution lands and clears SUSPENDED");
        winW = 700; winH = 700;
    }
    {
        // the stale End-tour arm, RESOLVED-offer variant
        TourFixture(1);
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings();
        g_TourRowEndArmed = true; // armed, then the player leaves the family - the arm stands
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(ClickChip(9), "T6 stale arm: Guide me here is answered");
        Check(!g_TourRowEndArmed, "T6 stale arm: the suspension transaction clears the stale End-tour arm");
        EndGuideDirectS(); // resolve the guide by ending it (v1.98.5: driven directly - the row's End is locked while it runs)
        Check(SettingsRowLabel(9) == "Guider's tour: Resume", "T6 stale arm: after resolution row 8 presents its ordinary Resume arm, not End tour");
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 1, "T6 stale arm: activating it RESUMES the tour rather than ending it - Enter cannot end the tour off the stale arm");
        // the stale arm, UNRESOLVED-offer variant: the clearing
        // belongs to the suspension, not the guide start
        TourFixture(1);
        g_TourRowEndArmed = true;
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T6 stale arm (unresolved): the question is up, the offer unresolved");
        Check(ClickChip(9), "T6 stale arm (unresolved): Guide me here is answered");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideState() == 0 && !g_TourRowEndArmed,
              "T6 stale arm (unresolved): SUSPENDED stands, the guide has NOT started - and the arm is already clear");
        Tick(1100); Tick(1200);
        Check(strcmp(DlgId(), "guide_offer") == 0, "T6 stale arm (unresolved): the offer itself presents next, under its own rules");
        Check(ClickChip(6), "T6 stale arm (unresolved): Now is answered");
        Tick(1300);
        EndGuideDirectS(); // resolve the guide (v1.98.5: driven directly - the row's End is locked while it runs)
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && SettingsRowLabel(9) == "Guider's tour: Resume", "T6 stale arm (unresolved): after the guide resolves, row 8 is the ordinary Resume arm");
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 1, "T6 stale arm (unresolved): activating it resumes the tour");
        // failed-save variant on the unresolved path: the arm stands
        TourFixture(1);
        g_TourRowEndArmed = true;
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        Check(ClickChip(9), "T6 stale arm (unresolved, savefail): Guide me here is clicked");
        Check(g_TourRowEndArmed && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideState() == 0 && strcmp(DlgId(), "crossroads_tour") == 0,
              "T6 stale arm (unresolved, savefail): the arm STANDS and both records are unchanged");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        winW = 700; winH = 700;
    }
    {
        // suspension from inside a tour game: the in-game context
        // survives the guide's detour whole
        TourFixture(0);
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings();
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_GAME; PawnNoteGameStarted();
        PawnNoteMove(PAWN_SRC_PLAYER, true, false); // a one-shot owed in the preserved game
        Check(g_TourInGame && g_TourOneShotCount == 1, "T6 in-game suspension: setup - a tour game is live with a one-shot owed");
        paused = true;
        ui = UI_SETTINGS; Tick(1000); // enter Settings from the paused game
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T6 in-game suspension: the question asks on entry");
        Check(ClickChip(9), "T6 in-game suspension: Guide me here is answered");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideState() == 1, "T6 in-game suspension: suspended, guide running");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1100); // visit Main while the tour remains suspended
        Check(g_TourInGame && g_TourOneShotCount == 1 && !PawnBeatFlag(PAWN_BEAT_FLAG_RESUME) && !g_TourWanderedOwed,
              "T6 in-game suspension: the in-game context is INTACT (game + owed one-shot), no RESUME debt was created and no wandered-off is owed - the early departure guard held");
        EndGuideDirectS(); // resolve the guide (v1.98.5: driven directly - the row's End is locked while it runs)
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "T6 in-game suspension: resolution clears SUSPENDED");
        paused = false;
        ui = UI_GAME; Tick(1200); Tick(1300);
        Check(strcmp(DlgId(), "tut_promotion") == 0, "T6 in-game suspension: back in the preserved game, its owed one-shot presents");
        DismissViaClicks();
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1400); // its departure now behaves normally
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_RESUME), "T6 in-game suspension: after resolution, a real departure records the RESUME debt as usual");
        winW = 700; winH = 700;
    }
    {
        // Graphics, unresolved offer: presence holds for
        // crossroads_to_guide before any guide-side ground exists
        TourFixture(1);
        g_WasInFamily = false;
        winW = 1920; winH = 1080;
        ui = UI_GRAPHICS; Tick(1000);
        Check(ClickChip(9), "T6 to-guide: Guide me here is answered on Graphics");
        Tick(1100); Tick(1200);
        Check(strcmp(DlgId(), "crossroads_to_guide_gfx_offer") == 0 && PawnFamilyPresent() && PawnGuideState() == 0,
              "T6 to-guide: on Graphics the acknowledgement presents and presence HOLDS for it, the guide not started and its offer unresolved");
        DismissViaClicks(); Tick(1300);
        Check(!PawnFamilyPresent(), "T6 to-guide: after its dismissal the exception does not leak - presence ends");
        winW = 700; winH = 700; g_WasInFamily = false;
    }

    // ---------- §T9: bubble fit and anchor (G4/items 3, 9, 10) ----------
    {
        // TOP at 1920x1080 Settings + the tail-tip geometry, from
        // the figure constants
        PawnLayout FL = ComputePawnLayoutFamily(1920, 1080, 0);
        float s = FL.s;
        CheckNear(FL.cellY1, 1080.0f - 6.0f * s, 0.6f, "T9: the family layout at 1920x1080 Settings is TOP geometry - the cell top sits 6s under the window top (MARGIN is gone)");
        CheckNear(FL.bubY1, FL.cellY1, 0.6f, "T9: the TOP bubble shares the strip top edge");
        float figRight = FL.cellX0 + (FL.cellX1 - FL.cellX0) * (PAWN_FIG_RIGHT_S / 104.0f);
        float tailTip = FL.bubX0 - 12.0f * s; // the draw's tail tip stands 12s left of the bubble's left edge
        CheckNear(tailTip - figRight, 6.0f * s, 1.0f * s, "T9: the tail tip lands ~6s (+-1s) short of the silhouette's right edge, computed from the figure constants");
        // the fitted potato width at 1920x1080: a small fraction of
        // the old ~1710px span, and no line's fit ever exceeds the span
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1;
        winW = 1920; winH = 1080;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        DismissAndAdvance(1200); // the instruction dismisses; the fused potato follows
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0, "T9 potato: setup - the chapter potato is up at 1920x1080");
        DrawOnce();
        PawnLayout GL = ComputePawnLayoutFamily(1920, 1080, 1);
        float span = GL.bubX1 - GL.bubX0;
        Check(g_BubShownValid && (g_BubShown[2] - g_BubShown[0]) < span * 0.6f, "T9 potato: the FITTED bubble width is a small fraction of the layout span (the unfitted span at this size is ~1770px)");
        bool fitNeverExceeds = true;
        for (int i = 0; i < PawnLineCount(); i++) {
            string out[4];
            int n = PawnWrapText(PawnLineText(PawnLineIdAt(i)), GL.bubTextW, 1920, 1080, out);
            float fitW = 0;
            for (int li = 0; li < n && li < 4; li++) { float lw = UITextWidthAtSize(out[li].c_str(), 14, 0, 1920, 1080); if (lw > fitW) fitW = lw; }
            if (fitW + 24.0f * GL.s > span) fitNeverExceeds = false;
        }
        Check(fitNeverExceeds, "T9: no line in the table fits wider than the layout span at 1920x1080");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }
    {
        // crossroads chips candidate wins the fit; span in
        // [72s,140s) chipless defers; chips that do not fit stack
        PawnLayout L700 = ComputePawnLayoutFamily(700, 700, 0);
        winW = 700; winH = 700; PawnChipFit CF = PawnChipFitFor(PCHIPS_CROSSROADS, L700.bubX1 - L700.bubX0, L700.s);
        Check(!CF.stacked && CF.floor >= 140.0f * L700.s - 0.6f, "T9 chips: setup - at 700x700 the crossroads chips are unstacked and the applicable floor IS the chips candidate (total + 24s, section 6.4.5)");
        TourFixture(1);
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DrawOnce();
        Check(g_BubShownValid && (g_BubShown[2] - g_BubShown[0]) >= CF.totalW + 24.0f - 0.6f, "T9 chips: with the crossroads up, the fitted width is at least chips width + padding - the chips candidate wins (6.4.1)");
        PawnDialogueStop(); PawnCrossroadsStopPresentation();
        winW = 700;
        // span in [72s, 140s), chipless: no bubble, defers, widening presents
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 200; winH = 700; // family span 95s: viable layout, below the 140s floor
        Check(PawnFamilyLayoutViable(200, 700, 0), "T9 floor: setup - the 200px layout is viable (span in [72s,140s))");
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000); Tick(1100);
        Check(!g_Dlg.active && !g_GuideRtS.stopPresented[0] && PawnGuideCursor() == 0, "T9 floor: a chipless line in the [72s,140s) span band is NOT drawn - it defers with its state intact");
        winW = 700;
        Tick(1200);
        Check(strcmp(DlgId(), "walk_music") == 0, "T9 floor: widening the window presents the deferred line");
        PawnDialogueStop();
        // 3B-scale: width-aware scale means the family bubble span
        // (full window width) always fits chips unstacked at
        // supported sizes; stacking decision pinned synthetically.
        winW = 700; winH = 700;
        PawnLayout LS = ComputePawnLayoutFamily(700, 700, 0);
        PawnChipFit wide = PawnChipFitFor(PCHIPS_CROSSROADS, LS.bubX1 - LS.bubX0, LS.s);
        PawnChipFit narrow = PawnChipFitFor(PCHIPS_CROSSROADS, wide.widestW + 24.0f * LS.s, LS.s);
        Check(!wide.stacked && narrow.stacked && narrow.rows == 2, "T9 stacked 3B-scale: stacking decision exists synthetically; supported family span is unstacked");
        TourFixture(1); g_WasInFamily = false;
        winW = 400; winH = 700; ui = UI_SETTINGS; Tick(1000);
        Check(!g_Dlg.active && g_XRoadPending, "T9 stacked 3B-scale: below-floor question defers, owed not spoken");
        winW = 1920; Tick(1200);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T9 stacked 3B-scale: widened to supported size, question presents");
        DrawOnce();
        Check(g_ChipCount == 2 && fabsf(g_Chips[0].y0 - g_Chips[1].y0) < 1.0f
              && g_Chips[0].x0 >= g_BubShown[0] && g_Chips[1].x1 <= g_BubShown[2] && g_Chips[0].y0 >= g_BubShown[1] && g_Chips[0].y1 <= g_BubShown[3],
              "T9 stacked 3B-scale: unstacked chips inside drawn bubble");
        PawnDialogueStop(); PawnCrossroadsStopPresentation();
        winW = 700; winH = 700; g_WasInFamily = false;
    }
    {
        // vertical deferral is not consumption; a family reaction
        // at a below-floor-unfit size is discarded, budget spent
        // a four-line wrap on Graphics (82s > 77s) via the predicate
        // at a width where the floor passes but the height cannot
        // 3B-scale fix: this is a BELOW-FLOOR deferral test, not
        // a vertical-fit one - width-aware scale abolished the
        // supported-size vertical-unfit band (wrap count is
        // scale-invariant), so no genuine vertical case exists.
        winW = 639; winH = 700;
        Check(UiWindowBelowFloor(639,700) && !PawnFamilyPresentationFits(UI_GRAPHICS, "walk_shadows_piece", PCHIPS_NONE),
              "T9 below-floor deferral: chipless line refused below supported floor (deferral, not consumption)");
        winW = 700;
        Check(PawnFamilyPresentationFits(UI_GRAPHICS, "walk_shadows_piece", PCHIPS_NONE),
              "T9 below-floor deferral: same line eligible at supported size, never defer-forever");
        winW = 700; winH = 700;
        // the reaction at a below-floor-unfit size (horizontal)
        // (a fresh launch, so the latch spent below is provably
        // this focus's own consumption, not an earlier chapter's)
        Stage3Fixture(); SimulateFreshLaunch();
        winW = 200; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnNoteSettingsFocus(UI_SETTINGS, 5); PawnNoteSettingsFocus(UI_SETTINGS, 7);
        Check(!g_FamReact.active && !g_Dlg.active && g_OffReactSeen,
              "T9 reaction unfit v1.98.2: the off-switch reaction at a [72s,140s) span is NOT spoken - and its session latch is CONSUMED (no re-offer on later ticks)");
        Tick(1100); Tick(1200);
        Check(!g_FamReact.active && !g_Dlg.active, "T9 reaction unfit: later ticks do not resurrect the discarded reaction");
        winW = 700; winH = 700;
        // guide restoration at an unfit size stays suspended
        GuideFixture(9);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0, "T9 restoration: setup - G3 is up on Graphics");
        TickRange(1000, 9000, 200);
        Check(g_Dlg.complete, "T9 restoration: the line finishes delivering");
        ui = UI_SETTINGS; Tick(9200); // hop inside the family: the finished show suspends
        Check(!g_Dlg.active && g_GuideRtG.suspended, "T9 restoration: the hop suspends the finished show");
        int unfitW9 = 0; // found mechanically: a Graphics width whose span passes the floor while walk_shadows_piece does not fit it
        for (int w = 639; w >= 300 && !unfitW9; w -= 4) { winW = w; PawnLayout Lw = ComputePawnLayoutFamily(w, 700, 1); if (!PawnFamilyPresentationFits(UI_GRAPHICS, "walk_shadows_piece", PCHIPS_NONE)) unfitW9 = w; }
        Check(unfitW9 > 0, "T9 restoration: setup - an below-floor-unfit Graphics width exists for G3's line");
        winW = unfitW9;
        ui = UI_GRAPHICS; Tick(9400); Tick(9500);
        Check(!g_Dlg.active && g_GuideRtG.suspended, "T9 restoration: at a below-floor size the restoration is REFUSED - no bubble stands, the show stays suspended, its state intact");
        winW = 700;
        Tick(9600);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_shadows_piece") == 0, "T9 restoration: resized to a fitting size, the finished bubble restores and its dismissal processes normally");
        DismissViaClicks(); Tick(9800);
        settingsSel = 0; // (no-op anchor for the next block)
        winW = 700; winH = 700;
    }
    {
        // 3B-scale fix: finished-bubble dismissal below floor,
        // both paths (width<640 and height<480). The finished
        // bubble stays drawn/clickable; dismissal processes and
        // arms pending restoration instead of trapping the show.
        const int belowSizes[2][2] = {{639,700},{700,479}};
        for (int bi = 0; bi < 2; bi++) {
            GuideFixture(9);
            g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET;
            winW = 700; winH = 700; ui = UI_GRAPHICS;
            PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(1000);
            TickRange(1000, 9000, 200);
            Check(g_Dlg.complete && strcmp(DlgId(), "walk_shadows_piece") == 0,
                  "3B-scale dismissal: setup finished bubble at supported size");
            winW = belowSizes[bi][0]; winH = belowSizes[bi][1];
            Tick(9200);
            DrawOnce();
            Check(g_Dlg.active && g_BubShownValid,
                  "3B-scale dismissal: finished bubble still drawn below floor (width and height paths)");
            bool clicked = ClickBubble();
            Tick(9400); Tick(9600);
            Check(clicked && !g_Dlg.active,
                  "3B-scale dismissal: click below floor dismisses finished bubble, not trapped");
            winW = 700; winH = 700; Tick(9800);
        }
    }
    {
        // §6.4.8: a refused dismissal restoration stays pending -
        // and (§6.4.8 v7) the pending restoration reserves the stage
        GuideFixture(9);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0, "T9 pending: setup - G3 is up");
        PawnNoteGuideChanged(UI_GRAPHICS, 2); // a Scene shadows change (row 2) - the NEXT stop's row, not this one's
        Check(!g_GuideRtG.stopLatched[3], "W3 row-exact: a change on row 2 does NOT latch G3 - the v1.97 group latch is gone (section 5.2.2)");
        PawnNoteGuideChanged(UI_GRAPHICS, 1); // a Piece shadows change (row 1) - G3's own row
        Check(g_GuideRtG.stopLatched[3], "T9 pending: the latch stands from a change on the stop's own row");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); } // the advance's save will fail
        int unfitWP = 0; // found mechanically, as in the restoration block - and react_rich must fit there (the v7 refusal pins below are driven at this width)
        for (int w = 639; w >= 300 && !unfitWP; w -= 4) { winW = w; PawnLayout Lw = ComputePawnLayoutFamily(w, 700, 1); if (!PawnFamilyPresentationFits(UI_GRAPHICS, "walk_shadows_piece", PCHIPS_NONE) ) unfitWP = w; }
        Check(unfitWP > 0, "T9 pending: setup - an below-floor-unfit Graphics width exists for G3's line where react_rich still fits");
        winW = unfitWP; // the finished bubble no longer fits Graphics there
        DismissViaClicks(); Tick(1200); Tick(1300);
        Check(g_GuideRtG.pendingRestore && !g_Dlg.active && PawnGuideGfxCursor() == 3,
              "T9 pending (6.4.8): the refused dismissal arms the pending restoration - no bubble stands, the cursor has NOT advanced, the show is not lost");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        Tick(1400); Tick(1500);
        Check(!g_Dlg.active && PawnGuideGfxCursor() == 3, "T9 pending (6.4.8): the stop is NOT re-presented fresh while the restoration pends (no typewriter re-delivery)");
        // the stage is reserved: a reaction whose own line WOULD
        // fit this layout is refused - on EITHER page. (The pin is
        // driven at the PRESENTER, PawnFamilyReactionPresent: it is
        // the unit the brief's teeth name - "a build without the
        // presenter refusal speaks react_rich into the stage the
        // predicate reads as free". The observation notes all stand
        // down while the guide runs, so no note can reach it here;
        // budget consumption lives in the notes and is pinned by
        // the reaction-unfit chapter above.)
        Check(!PawnFamilyPresentationFits(UI_GRAPHICS, "react_rich", PCHIPS_NONE), "T9 pending (6.4.8 v7): setup - below floor react_rich also defers (3B-scale: stage reservation + floor both refuse)");
        PawnFamilyReactionPresent("react_rich", UI_GRAPHICS, 1500);
        Check(!g_FamReact.active && !g_Dlg.active, "T9 pending (6.4.8 v7): while the restoration pends, the fitting reaction is REFUSED at the presenter - unspoken, the stage stays reserved");
        PawnFamilyReactionPresent("react_reset", UI_SETTINGS, 1500);
        Check(!g_FamReact.active && !g_Dlg.active, "T9 pending (6.4.8 v7): the refusal is page-blind - a Settings-home reaction is refused the same way");
        ui = UI_GRAPHICS;
        winW = 700; // a fitting layout returns
        Tick(1600);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_shadows_piece") == 0,
              "T9 pending (6.4.8 v7): on resize the FINISHED bubble restores BEFORE any other family presentation (full text, no typewriter)");
        DismissViaClicks(); Tick(1800);
        Check(PawnGuideGfxCursor() == 4, "T9 pending (6.4.8): the restored bubble's dismissal RETRIES the failed transaction - the stop advances");
        winW = 700; winH = 700;
    }
    {
        // §6.4.8, the pending shape at stop 13: the ask's advance
        // save fails at an unfit size -> pending; resize ->
        // finished bubble; dismissal retries (the mark's own
        // advance at the last stop runs the same transaction)
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "T9 pending mark: setup - stop 13's line is up");
        DismissAndAdvance(1200);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "T9 pending mark: setup - the ask is up (its advance is attempted at ITS dismissal)");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        winW = 639; // below floor: finished bubble reshow refused
        DismissViaClicks(); Tick(1400); Tick(1500);
        Check(g_GuideRtS.pendingRestore && !g_Dlg.active && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE),
              "T9 pending mark (6.4.8): the refused advance reshow pends - no bubble, no advance, the show is not lost");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        winW = 700;
        Tick(1600);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_guider_ask") == 0, "T9 pending mark (6.4.8): resized, the finished ASK bubble restores");
        DismissAndAdvance(1800);
        Check(strcmp(DlgId(), "walk_reset") == 0 && PawnGuideCursor() == 8 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "T9 pending mark Step 3B: its dismissal retries the advance transaction - the Reset stop follows, still unmarked");
        DismissAndAdvance(2000); // the Reset line: S8 completes
        DismissAndAdvance(2200); // the tour line: the mark lands at its dismissal
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "T9 pending mark (6.4.8): the last stop's dismissal lands the mark - guide_done follows, marked");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    {
        // fix round (diff review P2): a suspended crossroads show
        // resumes only through the fit gate - a resize during the
        // suspension can make its presentation unfit at home
        TourFixture(1);
        g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings(); // offer resolved, guide not started (the T11 fixture shape)
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T9 xroad resume: setup - the question is up on Settings");
        ui = UI_GRAPHICS; Tick(1200); // the hop suspends it
        Check(!g_Dlg.active && g_XRoadSuspended, "T9 xroad resume: the hop to Graphics suspends the question");
        winW = 200; // home again, but the question no longer fits there
        Check(!PawnFamilyPresentationFits(UI_SETTINGS, "crossroads_tour", PCHIPS_CROSSROADS), "T9 xroad resume: setup - at 200 wide the question (with its chips) does not fit Settings");
        ui = UI_SETTINGS; Tick(1400); Tick(1600);
        Check(!g_Dlg.active && g_XRoadSuspended, "T9 xroad resume: at an unfit size the resume is REFUSED - no bubble stands, the show stays suspended");
        winW = 700; Tick(1800);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T9 xroad resume: at a fitting size the question resumes");
        PawnDialogueStop(); PawnCrossroadsStopPresentation();
        winW = 700; winH = 700;
    }
    {
        // §6.4.8 fix round (diff review P2): the pending
        // restoration's reservation binds the OTHER family
        // services - the crossroads service runs AHEAD of the
        // guide service where the retry lives, and the dismissal
        // seam has already cleared the guide's show, so the stage
        // reads free. The review's case: an acknowledgement owed
        // on Graphics while a restoration pends on Settings.
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "T9 pending svc: setup - stop 13's line is up");
        DismissAndAdvance(1100);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "T9 pending svc: setup - the ask is up");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        winW = 639; // below floor: finished bubble reshow refused
        DismissViaClicks(); Tick(1300); Tick(1400);
        Check(g_GuideRtS.pendingRestore && !g_Dlg.active && g_GuideRtS.show == GSHOW_NONE,
              "T9 pending svc: setup - the mark's dismissal restoration pends on Settings, and the guide's show is cleared (the stage reads free)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        g_XRoadHome = UI_GRAPHICS; g_XRoadToGuideOwed = true; // an acknowledgement owed on the OTHER page
        winW = 700; // a layout where the acknowledgement itself fits
        ui = UI_GRAPHICS; Tick(1500); Tick(1600);
        Check(!g_Dlg.active && g_XRoadToGuideOwed,
              "T9 pending svc: the owed crossroads acknowledgement is REFUSED while the restoration pends - unspoken, still owed (the crossroads service runs first, so only the reservation stops it)");
        g_TutEndedOwed = true;
        ui = UI_SETTINGS; Tick(1700);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_guider_ask") == 0 && g_TutEndedOwed && g_XRoadToGuideOwed,
              "T9 pending svc: back on Settings the restoration restores BEFORE any other family presentation - tut_ended refused in service order, the acknowledgement still owed");
        DismissAndAdvance(1800);
        Check(strcmp(DlgId(), "walk_reset") == 0 && g_XRoadToGuideOwed, "T9 pending svc Step 3B: the restored bubble's dismissal retries the advance - the Reset stop follows, the acknowledgement never jumped the queue");
        DismissAndAdvance(2000); // the Reset line: S8 completes
        DismissAndAdvance(2200); // the tour line: the mark lands at its dismissal
        Check(strcmp(DlgId(), "guide_done") == 0 && g_XRoadToGuideOwed, "T9 pending svc: the last stop's dismissal lands the mark - guide_done follows, the acknowledgement never jumped the queue");
        PawnDialogueStop(); PawnCrossroadsStopPresentation();
        winW = 700; winH = 700;
    }
    {
        // §6.4.8 fix round, same-page shape: the restoration and
        // the owed acknowledgement share a home page - the
        // restoration still restores first, the acknowledgement
        // presents only once the stage is truly free
        GuideFixture(9);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        // v1.98.4 restructure: the restoration armed here is the
        // Graphics guide's DONE line (its dismissal completes the
        // guide, leaving the stage truly free for the
        // acknowledgement - a chapter line's dismissal would
        // advance into the next stop's presentation instead, and
        // the Settings guide is pre-completed so no
        // recommendation beat follows the completion either)
        PawnGuideGfxWrite(1, 5, false); g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_DONE; // the closing shape: past the end, the mark standing
        PawnGuideWrite(2, 9, false); g_Pawn.covered = 0x1FF; // the Settings guide visited and completed: unvisited is false
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnGuideArmPendingRestore(g_GuideRtG, GSHOW_DONE, "guide_done_gfx", 5); // v1.98.4: the restoration pends in the GRAPHICS guide (the acknowledgement's home-page guide - §6.4.8's reservation reads it there)
        g_XRoadHome = UI_GRAPHICS; g_XRoadToGuideOwed = true; g_XRoadToGuideId = "crossroads_to_guide_gfx"; // the stored line, set by hand with the rest of the owed state (the answer that owes it was the resolved Graphics one)
        Tick(1000);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "guide_done_gfx") == 0 && g_XRoadToGuideOwed,
              "T9 pending svc (same page): the pending restoration restores FIRST - the owed acknowledgement waits, unspoken");
        DismissViaClicks(); Tick(1200); Tick(1300);
        Check(strcmp(DlgId(), "crossroads_to_guide_gfx") == 0,
              "T9 pending svc (same page): with the restoration's dismissal processed, the owed acknowledgement presents (the stored line id - the answer that owed it was the resolved Graphics one)");
        DismissViaClicks(); PawnCrossroadsStopPresentation();
        winW = 700; winH = 700;
    }

    {
        // fix round (diff review P2): joke_complaints is consumed
        // only when it FITS - at an unfit size its flag stays
        // clear, the completion does not run, and the dismissal
        // of guide_done stays pending until a fitting layout
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the jokes are spent in this record's past (the sibling idiom) - else the finding-5 derivation owes the budget joke into this block's stage
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "T9 done-joke unfit: setup - stop 13's line is up");
        DismissAndAdvance(1200);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "T9 done-joke unfit: setup - the ask is up");
        DismissAndAdvance(1400);
        Check(strcmp(DlgId(), "walk_reset") == 0, "T9 done-joke unfit Step 3B: setup - the Reset stop follows the ask");
        DismissAndAdvance(1600); // the Reset line: S8 completes
        DismissAndAdvance(1800); // the tour line: the mark lands at its dismissal
        Check(strcmp(DlgId(), "guide_done") == 0, "T9 done-joke unfit: setup - guide_done is up");
        winW = 639; // below floor
        Check(PawnFamilyLayoutViable(639, 700, 0) && !PawnFamilyPresentationFits(UI_SETTINGS, "joke_complaints", PCHIPS_NONE),
              "T9 done-joke unfit: setup - 639x700 Settings is viable but joke_complaints does not fit it (below floor)");
        DismissViaClicks(); Tick(8000); Tick(8200);
        Check(!(g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS) && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && PawnGuideState() == 1 && !g_Dlg.active,
              "T9 done-joke unfit: at an unfit size the joke is NOT consumed - its flag stays clear, the completion does not run, FLAG_DONE stands and the guide still stands In progress");
        winW = 700; Tick(8400);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "guide_done") == 0,
              "T9 done-joke unfit: at a fitting size guide_done is restored finished (the cascade's retry), its dismissal to retry the joke");
        DismissAndAdvance(8600);
        Check(strcmp(DlgId(), "joke_complaints") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS),
              "T9 done-joke unfit: the restored bubble's dismissal presents the joke, its flag set at presentation");
        DismissAndAdvance(8800);
        winW = 700; winH = 700;
    }

    // ---------- §T11: tut_ended presents (G1/B7 + section 5.4) ----------
    {
        // the presence-gap path: no guide presentation active, the
        // guide offer already resolved
        TourFixture(1);
        g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings(); // offer suppressed (resolved), guide not started
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "T11: setup - the crossroads asks first on this entry");
        DismissViaClicks(); Tick(1100); // decline-for-visit: the stage is free, no guide presentation active
        g_TourRowEndArmed = true;
        PawnSettingsRowActivate(9); // End tour from its row
        Check(g_Pawn.tour == 3 && g_TutEndedOwed, "T11: ending the tour from its row owes tut_ended");
        Tick(1200);
        Check(strcmp(DlgId(), "tut_ended") == 0, "T11: tut_ended actually APPEARS on Settings (the presence-gap path of 5.4.1)");
        DismissViaClicks();
        // a busy stage delays it only within the visit
        TourFixture(1);
        g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings();
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000); // the crossroads question owns the stage
        g_TourRowEndArmed = true;
        PawnSettingsRowActivate(9);
        Tick(1100);
        Check(g_TutEndedOwed && strcmp(DlgId(), "crossroads_tour") == 0, "T11: a busy stage delays tut_ended - the question still owns the stage");
        DismissViaClicks(); Tick(1200); Tick(1300);
        Check(strcmp(DlgId(), "tut_ended") == 0, "T11: when the stage frees, tut_ended presents in the SAME visit");
        DismissViaClicks();
        // leaving the family unpresented drops it for good
        TourFixture(1);
        g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings();
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        g_TourRowEndArmed = true;
        PawnSettingsRowActivate(9);
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1100); // family exit, unpresented
        Check(!g_TutEndedOwed, "T11: leaving the family unpresented drops tut_ended");
        ui = UI_SETTINGS; Tick(1200);
        Check(strcmp(DlgId(), "tut_ended") != 0, "T11: it never appears on a later visit");
        PawnDialogueStop(); PawnCrossroadsStopPresentation();
        // switch-off while owed clears it
        TourFixture(1);
        g_Pawn.guide = (3 << PAWN_GUIDE_OFFER_SHIFT); SaveSettings();
        g_WasInFamily = false;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissViaClicks(); Tick(1050);
        g_TourRowEndArmed = true;
        PawnSettingsRowActivate(9);
        Check(g_TutEndedOwed, "T11: setup - tut_ended is owed");
        PawnSettingsRowAdjust(7, -1); // switch him off: silence clears the owed line
        Check(!g_TutEndedOwed, "T11: switch-off while owed clears tut_ended");
        PawnSettingsRowAdjust(7, 1);
        Tick(1100);
        Check(strcmp(DlgId(), "tut_ended") != 0, "T11: and it does not present after he returns");
        winW = 700; winH = 700;
    }


    // ---------- Wave 2 W1: every retained line is byte-identical to v1.97.0 ----------
    {
        // The 75 lines Wave 2 kept: their texts are the v1.97.0
        // texts, byte for byte (extracted mechanically from the
        // v1.97.0 tree - the ONLY edited retained line in the
        // round is guide_done, pinned separately in section T1).
        static const struct { const char* id; const char* text; } kRetained[76] = {
        { "crossroads_stay", "Good. Tour first. I respect a priority. Even one that is not me." },
        { "crossroads_to_guide_gfx", "Parked. The tour waits where it stands. This page has a guide of its own, and it starts here - first stop is the big lever. Stay put." },
        { "crossroads_to_guide_gfx_offer", "Parked. The tour waits where it stands. But no guiding yet - I have a question waiting for you on the Settings page. Answer it 'now' and my Settings tour begins; answer 'later' and this page's tour is yours to start, from its own row, right here." },
        { "crossroads_tour", "A scheduling problem. The tour is still running, and this page is guide country. Finish the tour first - or park it, and I guide you here?" },
        { "defer_ask", "I can show you around right now, or whenever you feel like it. The tour waits. I am very good at waiting." },
        { "defer_later", "No rush. When you want the tour, it lives in Settings. I will be here. Standing. Professionally." },
        { "defer_now", "Excellent. Follow me. Metaphorically. I will be in the corner, pointing at things." },
        { "dev_bugs_chapters", "Somewhere there is a list of my bugs. It has chapters." },
        { "end_draw", "A draw. Nobody won. Philosophically, that's the most chess outcome possible." },
        { "end_lose", "You lost. Shake it off. Even the king falls sometimes. Usually because nobody protected him. Not naming names." },
        { "end_lose_2", "Again? The knights send their regards. I made that up. Blame them anyway." },
        { "end_queen_lost", "You lost the queen. She was the strongest piece we had and you let her go. I am saying nothing. I am saying it very loudly." },
        { "end_resign_fast", "Bold. I usually get captured against my will, but sure, your way works too." },
        { "end_win", "You won. I take partial credit. I was here the whole time, being supportive. Silently. From the menu." },
        { "end_win_2", "Another one. I keep a list of my contributions. It is a short list. It says 'morale'." },
        { "greet_after_pick", "There we go. Now I can talk. You have no idea how long I've been standing here in silence. It has been at least four seconds." },
        { "greet_first", "Oh good, you're awake. I'm Pawn the Guider. Yes, that's my real title. No, I did not choose it." },
        { "greet_language", "One problem: I don't know which language you speak yet. Pick one, and I'll finally be able to introduce myself properly." },
        { "greet_name_joke", "Pawn the Guider. It sounds important, doesn't it? I move one square at a time. The title is doing a lot of heavy lifting." },
        { "guide_later", "Fine. It starts from my row down there, whenever you want it. I will practise my pointing." },
        { "guide_looks", "Two wardrobes. Classic is my work suit. Rich is the same suit, but the light loves it more." },
        { "guide_offer", "You found my page. Everything here changes how the game looks and sounds - including me. Want me to walk you through it?" },
        { "guide_potato", "Bold. I now have the detail of a potato." },
        { "guide_potato_chapter", "That was me. I did that. I am a potato now. Your turn - change it to anything. Even back. Especially back." },
        { "guide_preset", "The big lever. One choice sets all nine graphics options below it at once. For people who want pretty without the homework." },
        { "guide_quality", "This decides how pretty I am. Lowest: I am a rumour of a pawn. Highest: you can count my regrets." },
        { "guide_uianim", "This one makes the menus glide and bounce a little. Turn it off and everything snaps. Efficient. Joyless. Like a knight's sense of humour." },
        { "joke_bubble", "He spent three hours moving my speech bubble. Three. Hours. I could have learned to fly." },
        { "joke_budget", "I was supposed to have a real voice. Then the developer saw the budget. The budget was zero. So: blips." },
        { "joke_complaints", "The developer made the chess engine smarter than me on purpose. I filed a complaint. He is also the complaints department." },
        { "menu_idle_long", "Take your time. I'm a pawn. Standing still is my entire profession." },
        { "menu_idle_long_2", "Still here. Still a pawn. The profession has not changed." },
        { "menu_idle_long_3", "I have been practising standing still. I am ready for the championships." },
        { "menu_music_loop", "Ah, this one again. My favourite. All five of them are my favourite. I can't choose. I am a pawn, not a critic." },
        { "menu_music_switch", "We have five songs. You've heard all of them. Twice. I counted." },
        { "menu_quit_hover", "Leaving already? Fine. I'll guard the board. Nothing can get past me. Except, historically, everything." },
        { "menu_return", "You're back! I kept your seat warm. By standing on it. It is a very small seat." },
        { "menu_settings_again", "You again. The settings were fine. They were fine last time too." },
        { "menu_settings_fiddle", "Stop changing the settings too much, you will crash the game." },
        { "off_back", "I'm back! Did you miss me? Don't answer that. I already know." },
        { "optin_ask", "So - want me to show you around? I promise I'll be funny. Mostly." },
        { "optin_no", "Fair enough. I'll be over here. Standing still. It's my entire profession, remember?" },
        { "optin_yes", "Excellent choice. Best decision you've made all day, and the day only just started." },
        { "poke_1", "Hey. Careful. I am fragile. I am also the guide. Show some respect." },
        { "poke_2", "Again? I am not a button. I am a personality." },
        { "poke_3", "Okay, that's three. I am telling the king about this." },
        { "react_offswitch", "You are looking at my off switch. I can see you looking. I am not nervous. Pawns do not sweat." },
        { "react_reset", "That one makes me forget everything. The tour, the jokes, you. Especially you. No hard feelings. I will not remember having them." },
        { "react_rich", "Oh, we are fancy now. Hold on, let me stand straighter." },
        { "tut_check", "Check! That means the king is in danger. Not my king, obviously. I would never let that happen. I was... elsewhere." },
        { "tut_detour_controls", "The controls page? That is literally my job. I explain the buttons. It is the whole job." },
        { "tut_detour_graphics", "Graphics? Polishing the room before your first game. Bold priorities. I approve, sadly." },
        { "tut_detour_settings", "Settings first? Fine, rearrange the furniture. The tour waits. It is patient. One of us is." },
        { "tut_done", "And that's the tour. From now on, I stay quiet during your games - a professional, see? - but I'll be in the menus if you miss me. You will." },
        { "tut_ended", "Oh - ending it there? Fine. The tour lives in Settings, if you ever want it back. I will be here. Standing. It is a whole thing." },
        { "tut_first_move", "Your move. Pick a piece, pick a square. If it's a bad move, I will pretend I didn't see it. I am very loyal like that." },
        { "tut_game_finished", "Game over - and the tour is not. We were in the middle of something. It will keep. So will I." },
        { "tut_hint", "Stuck? Press H and I'll whisper a suggestion. Well - the game will. I will take the credit." },
        { "tut_hint_done", "See? The game just said its best idea out loud. I knew it too. I was being polite." },
        { "tut_mute_accident", "Oops. I pressed something and the music stopped. That was... M, by the way. M for mute. Press it again. Please. The silence is unsettling." },
        { "tut_mute_accident_on", "Who turned that on? ...It was me. I pressed M. In my defence, the silence was showing off. Press M again and mute it back. Quickly, before I start enjoying it." },
        { "tut_nudge_hint", "H. The letter H. The game thinks for you, once, for free. Press it." },
        { "tut_nudge_move", "No no, I am not the button for that. Move a piece. Any legal move. That is the whole assignment." },
        { "tut_nudge_mute", "M. The letter M. It brings the quiet back. Press it before I start enjoying this song." },
        { "tut_nudge_scene", "B. The letter B. New room, remember? Press it and watch the walls change." },
        { "tut_nudge_unmute", "M. The letter M. It brings the music back. I am pointing at it. I have no fingers, but imagine." },
        { "tut_promotion", "Your pawn reached the end! That's me, by the way. That's my whole dream. You can turn it into a queen. I would. Queens get to move anywhere. Show-offs." },
        { "tut_remute", "And... quiet. Perfect. You fixed my mistake, I take the credit. That is management." },
        { "tut_resume", "Ah, there you are. New game, same tour - right where we left it. I waited. I am magnificent at waiting." },
        { "tut_resume_days", "Days, that took. I counted them. The tour is exactly where you left it. So am I. That is the job." },
        { "tut_scene_done", "A new room! Fresh walls, same pawn. I redecorate by standing still while the world changes. Efficient." },
        { "tut_scene_key", "Press B and the whole room changes. I have lived in four rooms and I still get lost in all of them." },
        { "tut_start_game", "Step one: start a game. Press the big obvious button. I would do it myself, but I have no arms. Pawn problems." },
        { "tut_unmute", "Music's back. See? You fixed my mistake faster than I made it. You're hired as my assistant." },
        { "tut_wandered_off", "Oh, wandering off? Fine. I'll just wait here. I am excellent at waiting. It is, again, my whole job." },
        };
        bool allSame = true;
        for (int i = 0; i < 75; i++) {
            const char* t = PawnLineText(kRetained[i].id);
            if (!t || strcmp(t, kRetained[i].text) != 0) allSame = false;
        }
        Check(allSame, "W1: all 75 retained lines carry their v1.97.0 texts byte-for-byte - the round edited no line it did not name (guide_offswitch left the retained set in v1.98.5: the lock round named it, and its new text is pinned with the W1 texts)");
    }

    // ---------- Wave 2 W2 [DRAWN]: the bubble's drawn position and its tail (section 4) ----------
    {
        // The anchor is the DRAWN rect (g_BubShown), read against
        // the layout the draw itself used: on the family pages the
        // bubble stands LEFT of the plate (its left edge IS the
        // layout's bubX0 - fitting only ever shortens it rightward)
        // and the tail's tip stands 12s LEFT of the bubble, toward
        // the Pawn. The v1.97.0 defect pinned every family bubble
        // to the screen's right edge (drawn x0 1207.9 / 1099.2 at
        // 1920x1080 where the layouts say 125.0 / 109.9).
        GuideFixture(0); // joke flags clear: joke_bubble rides stop 0's approach
        winW = 1920; winH = 1080;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "joke_bubble") == 0, "W2: setup - joke_bubble is up on Settings at 1920x1080");
        DrawOnce();
        PawnLayout LS = ComputePawnLayoutFamily(1920, 1080, 0);
        Check(g_BubShownValid && fabsf(g_BubShown[0] - LS.bubX0) < 0.6f && g_BubShown[0] < 200.0f, "W2 [DRAWN]: the Settings bubble's drawn left edge is the layout's bubX0 (125.0-class at 1920x1080 - not the right-edge pin's 1207.9)");
        Check(g_BubTail.valid && fabsf(g_BubTail.tipX - (g_BubShown[0] - 12.0f * LS.s)) < 0.6f && g_BubTail.tipY > g_BubShown[1] && g_BubTail.tipY < g_BubShown[3], "W2 [DRAWN]: the tail's tip stands 12s LEFT of the drawn bubble on the family pages, at the bubble's own height - it points at the Pawn, who stands left");
        GuideFixture(6);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, so the stop's own line is the drawn one
        winW = 1920; winH = 1080;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 0); Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0, "W2: setup - guide_preset is up on Graphics");
        DrawOnce();
        PawnLayout LG = ComputePawnLayoutFamily(1920, 1080, 1);
        Check(g_BubShownValid && fabsf(g_BubShown[0] - LG.bubX0) < 0.6f && g_BubShown[0] < 200.0f, "W2 [DRAWN]: the Graphics bubble's drawn left edge is its layout's bubX0 (109.9-class - not 1099.2)");
        Check(g_BubTail.valid && g_BubTail.tipX < g_BubShown[0], "W2 [DRAWN]: the Graphics tail also points left, at the Pawn");
        // the same law at a narrow size and at a 4K-class size
        GuideFixture(0);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DrawOnce();
        PawnLayout LN = ComputePawnLayoutFamily(700, 700, 0);
        Check(g_BubShownValid && fabsf(g_BubShown[0] - LN.bubX0) < 0.6f, "W2 [DRAWN]: at 700x700 the drawn left edge is the layout's bubX0 too");
        GuideFixture(0);
        winW = 3840; winH = 2160;
        ui = UI_SETTINGS; Tick(1000);
        DrawOnce();
        PawnLayout L4 = ComputePawnLayoutFamily(3840, 2160, 0);
        Check(g_BubShownValid && fabsf(g_BubShown[0] - L4.bubX0) < 0.6f && g_BubTail.valid && g_BubTail.tipX < g_BubShown[0], "W2 [DRAWN]: at 3840x2160 the anchor and the tail hold");
        // a frame with no bubble leaves no stale tail behind
        PawnDialogueStop();
        DrawOnce();
        Check(!g_BubShownValid && !g_BubTail.valid, "W2 [DRAWN]: a bubble-less frame clears the tail record - no stale tip can be read or clicked");
        // the Main/game side: the Pawn stands RIGHT there, so the
        // bubble anchors by its right edge and the tail points right
        TourFixture(3);
        winW = 1920; winH = 1080;
        ui = UI_GAME;
        PawnNoteGameStarted();
        Tick(1000);
        Check(strcmp(DlgId(), "tut_scene_key") == 0, "W2: setup - the tour's in-game line is up (the strict gate is the game bubble's price of admission)");
        DrawOnce();
        PawnLayout GM = ComputePawnLayoutGame(1920, 1080);
        Check(g_BubShownValid && fabsf(g_BubShown[2] - GM.bubX1) < 0.6f, "W2 [DRAWN]: in the game the bubble's drawn RIGHT edge is the layout's bubX1 (fitting shortens it leftward) - the anchor side follows the Pawn");
        Check(g_BubTail.valid && fabsf(g_BubTail.tipX - (g_BubShown[2] + 12.0f * GM.s)) < 0.6f, "W2 [DRAWN]: in the game the tail's tip stands 12s RIGHT of the bubble - the mirror of the family side, from the same stands-left fact read the other way");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W4 [DRAWN]: the marker's drawn record (section 5.3.2) ----------
    {
        // The record is written by DrawSettings' marker draw
        // itself: the row it ringed, on the page it ringed it on,
        // at the band the draw used. While a joke speaks at the
        // walk's start the record stays EMPTY - no stop has
        // presented, so no row may wear the ring.
        GuideFixture(0); // jokes unset: joke_bubble speaks first
        winW = 1920; winH = 1080;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "joke_bubble") == 0, "W4 [DRAWN]: setup - the opening joke is up");
        DrawSettings();
        Check(!g_RingShown.valid, "W4 [DRAWN]: while joke_bubble speaks at the walk's start, NO marker is drawn - the record is empty");
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 1920; winH = 1080;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0, "W4 [DRAWN]: setup - stop 0's line is up");
        DrawSettings();
        SettingsLayout SL = ComputeSettingsLayout(1920, 1080, 0);
        Check(g_RingShown.valid && g_RingShown.page == UI_SETTINGS && g_RingShown.row == 0, "W4 [DRAWN]: the marker record names Settings row 0 - ONE row (the group marker ringed two)");
        Check(fabsf(g_RingShown.x0 - SL.rowHitX0[0]) < 0.6f && fabsf(g_RingShown.x1 - SL.rowHitX1[0]) < 0.6f
              && fabsf(g_RingShown.y0 - SL.rowBandBot[0]) < 0.6f && fabsf(g_RingShown.y1 - SL.rowBandTop[0]) < 0.6f,
              "W4 [DRAWN]: the recorded rect is the ringed band itself - the row's hit rect and band, exactly what the three outset passes stroke around");
        // the record follows the walk (v1.98.1): stop 0 completes,
        // stop 1 presents on the guide's own initiative inside the
        // same tick range, and the next frame's record names ROW 1
        // with row 1's own band - the completed stop's geometry
        // does not survive into it
        settingsSel = 0; SettingsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideCursor() == 1 && strcmp(DlgId(), "walk_effects") == 0, "W4 [DRAWN]: setup - stop 0 completed and stop 1's line is up, presented by the walk itself");
        DrawSettings();
        Check(g_RingShown.valid && g_RingShown.page == UI_SETTINGS && g_RingShown.row == 1, "W4 [DRAWN]: the marker record now names Settings row 1 - no stale ring geometry survives from the completed stop");
        Check(fabsf(g_RingShown.x0 - SL.rowHitX0[1]) < 0.6f && fabsf(g_RingShown.x1 - SL.rowHitX1[1]) < 0.6f
              && fabsf(g_RingShown.y0 - SL.rowBandBot[1]) < 0.6f && fabsf(g_RingShown.y1 - SL.rowBandTop[1]) < 0.6f,
              "W4 [DRAWN]: the recorded rect is row 1's own band, exactly");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W5: the covered record (section 7) ----------
    {
        // the tour writes bit 3 in the scene beat's OWN transaction:
        // cursor and bit move together or not at all
        TourFixture(3);
        g_Pawn.covered = 0; SaveSettings();
        ui = UI_GAME; gameOver = false; paused = false; reviewing = false;
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 4 && (g_Pawn.covered & (1 << 3)) && FileContains("pawncovered=8"), "W5: the scene beat's completion writes covered bit 3 in the same checked save as the beat advance");
        TourFixture(3);
        g_Pawn.covered = 0; SaveSettings();
        ui = UI_GAME; gameOver = false; paused = false; reviewing = false;
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 3 && !(g_Pawn.covered & (1 << 3)), "W5: a failed save rolls BOTH back - the beat stays pending and the bit stays clear (they are one fact)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        PawnNoteSceneChanged();
        Check(PawnBeatCursor() == 4 && (g_Pawn.covered & (1 << 3)), "W5: with saves healed the same change completes both");
        // a free, unguided scene change writes nothing
        ResetPawnWorld();
        g_Pawn.covered = 0;
        PawnNoteSceneChanged();
        Check(g_Pawn.covered == 0, "W5: with no tour running, a scene change never writes the covered record");
        // the walk reads the bit as the scene stop's variant, and
        // the variant completes exactly as the plain line does
        GuideFixture(3);
        g_Pawn.covered |= (1 << 3);
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 3); Tick(1000);
        Check(strcmp(DlgId(), "walk_scene_again") == 0, "W5: with bit 3 standing, stop 3 presents walk_scene_again");
        settingsSel = 3; SettingsAdjust(1); TickRange(1200, 9000, 200);
        Check(PawnGuideCursor() == 4, "W5: the variant completes on the same row change, identically");
        GuideFixture(3); // bit clear in a fresh fixture
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 3); Tick(1000);
        Check(strcmp(DlgId(), "walk_scene") == 0, "W5: with bit 3 clear, stop 3 presents walk_scene");
        PawnDialogueStop();
    }

    // ---------- Wave 2 W7(c): the click-proof wait (section 9.1.2) ----------
    {
        // The accident line stands finished; the potato does not
        // fit the current size. Clicks on the bubble are CONSUMED
        // - they neither dismiss the line nor complete the stop -
        // until a fitting size lets the fusion fire by itself.
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        Check(strcmp(DlgId(), "guide_quality") == 0, "W7(c): setup - the accident performed and its line is up");
        int ft = 1200; while (ft <= 10000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        Check(g_Dlg.complete, "W7(c): setup - the accident line stands finished");
        int unfitWC = 0, unfitHC = 700; // a viable Graphics size where the potato does not fit
        for (int h : { 700, 900, 1080, 600 }) { for (int w = 160; w <= 900 && !unfitWC; w += 4) { winW = w; winH = h; if (PawnFamilyLayoutViable(w, h, 1) && !PawnFamilyPresentationFits(UI_GRAPHICS, "guide_potato_chapter", PCHIPS_NONE)) { unfitWC = w; unfitHC = h; } } if (unfitWC) break; }
        Check(unfitWC > 0, "W7(c): setup - a viable-but-potato-unfit Graphics size exists");
        winW = unfitWC; winH = unfitHC; Tick(ft); ft += 200;
        Check(g_Dlg.active && strcmp(DlgId(), "guide_quality") == 0 && PawnGuideGfxCursor() == 1, "W7(c): at the unfit size the finished line stands and the fusion waits");
        ClickBubble(); Tick(ft); ft += 200;
        Check(g_Dlg.active && strcmp(DlgId(), "guide_quality") == 0 && PawnGuideGfxCursor() == 1, "W7(c): a click at the unfit size is CONSUMED - the line is not dismissed, the stop not completed (section 9.1.2)");
        ClickBubble(); Tick(ft); ft += 200;
        Check(g_Dlg.active && PawnGuideGfxCursor() == 1, "W7(c): a second click changes nothing either - the wait is click-proof");
        winW = 700; winH = 700; Tick(ft); ft += 200;
        Check(strcmp(DlgId(), "guide_quality") == 0, "W7(c) v1.98.5: resized, the pair still waits out what is left of the reading hold - the instruction stands a little longer");
        while (ft <= 14000 && strcmp(DlgId(), "guide_potato_chapter") != 0) { Tick(ft); ft += 200; }
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0, "W7(c): once the hold has run at a fitting size, the potato presents BY ITSELF - no click was ever needed");
        DismissViaClicks(); Tick(ft);
        Check(PawnGuideGfxCursor() == 2, "W7(c): and its dismissal completes the stop as usual");
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W6: the Guider beat and the interruption record (sections 8, 8.5) ----------
    {
        // (a) a flip mid-delivery captures the show; the return
        // re-speaks it from the start
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete, "W6(a): setup - stop 0's line is mid-delivery");
        FlipOffDirect(); // off
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.showId && strcmp(g_GuideRtS.interrupt.showId, "walk_music") == 0 && g_GuideRtS.interrupt.delivery == GINT_DELIVERY_MID, "W6(a): the flip captured the show with its mid-delivery verdict (section 8.5)");
        PawnSettingsRowAdjust(7, 1); // back on
        Tick(1200);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete && !g_GuideRtS.interrupt.hasShow, "W6(a): on return the captured line is re-spoken from the start and the show component is consumed");
        DismissViaClicks(); Tick(1400);
        // (b) flipping is never a guide event: the record is byte-identical across a flip with nothing up
        GuideFixture(3);
        int guideBefore = g_Pawn.guide;
        FlipOffDirect(); PawnSettingsRowAdjust(7, 1);
        Tick(1600);
        Check(g_Pawn.guide == guideBefore && PawnGuideCursor() == 3 && strcmp(DlgId(), "off_back") == 0, "W6(b): a flip with nothing interrupted changes no guide state at all - the packed record is byte-identical, and the only line the return brings is the ordinary off_back (the baseline return machinery, not a guide event)");
        PawnDialogueStop();
        // (t) a dismissal captured unprocessed is handed back, not re-spoken
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        Check(strcmp(DlgId(), "walk_music") == 0, "W6(t): setup - stop 0's line is up");
        DismissViaClicks(); // dismissed; no tick has processed it
        FlipOffDirect(); // off - capture reads the standing show: dismissed
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.delivery == GINT_DELIVERY_DISMISSED, "W6(t): the capture reads the dismissed verdict off the standing show");
        PawnSettingsRowAdjust(7, 1);
        Tick(1200);
        Check(!g_Dlg.active && PawnGuideCursor() == 0, "W6(t): on return the SAME dismissal is handed back and processed - the line is not re-spoken, the stop still waits for its try");
        settingsSel = 0; SettingsAdjust(1); TickRange(1400, 9000, 200);
        Check(PawnGuideCursor() == 1, "W6(t): the walk then proceeds exactly as if the flip never happened");
        // (k) two flips: the record re-captures each time
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        FlipOffDirect(); PawnSettingsRowAdjust(7, 1);
        Tick(1200);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete, "W6(k): the first return re-speaks the line");
        FlipOffDirect(); // off again, still mid-delivery
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.delivery == GINT_DELIVERY_MID, "W6(k): the second flip re-captures the re-spoken line");
        PawnSettingsRowAdjust(7, 1);
        Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_music") == 0 && !g_Dlg.complete, "W6(k): the second return re-speaks it again - the record is a living capture, not a one-shot");
        PawnDialogueStop();
    }
    {
        // (c) the flip DURING the ask: the ask is captured, and
        // because it had presented, the reaction is owed - on the
        // ask's dismissal the reaction speaks BEFORE the next
        // stop's line
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        DismissAndAdvance(1200);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "W6(c): setup - the ask is up");
        FlipOffDirect(); // off, during the ask
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.showKind == GSHOW_ASK, "W6(c): the ask itself is what the flip captured");
        PawnSettingsRowAdjust(7, 1);
        Tick(1400);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_guider_ask") == 0, "W6(c): on return the ask is restored - the question is re-asked, not answered by the flip");
        DismissViaClicks(); Tick(1600);
        Check(strcmp(DlgId(), "walk_guider_back") == 0 && PawnGuideCursor() == 8 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(c) Step 3B: the ask's dismissal advances to the Reset stop - and the owed reaction speaks BEFORE it (he was switched off after being asked not to be; that is owed a line; the closing seam it rides at the walk's end moved with the mark)");
        DismissViaClicks(); Tick(1800);
        Check(strcmp(DlgId(), "walk_reset") == 0, "W6(c) Step 3B: the Reset stop's line follows the reaction");
        DismissViaClicks(); Tick(2000);
        Check(strcmp(DlgId(), "walk_tour_row") == 0 && PawnGuideCursor() == 9, "W6(c): the tour stop follows - the walk's last");
        DismissViaClicks(); Tick(2200);
        Check(strcmp(DlgId(), "guide_done") == 0 && PawnGuideCursor() == 10 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(c): the last stop's dismissal lands the mark - guide_done follows");
        DismissViaClicks(); Tick(8400);
        Check(strcmp(DlgId(), "joke_complaints") == 0, "W6(c): and the closing joke follows guide_done, as ever");
        DismissViaClicks(); Tick(2200);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "W6 record exits (separation section 9): the closing joke's dismissal runs into the recommendation - the Graphics guide is unvisited in this fixture, so it is owed as the closing sequence's last beat before completion");
        DismissViaClicks(); Tick(2400);
        Check(PawnGuideState() == 2 && !g_GuideRtS.interrupt.hasShow, "W6 record exits: natural completion clears the interruption record (section 8.5's named exit clear, in PawnGuideComplete)");
        // (l) the flip during the REACTION: it is captured and
        // restored like any show, and guide_done still follows it
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        DismissAndAdvance(1200); // the ask
        FlipOffDirect(); PawnSettingsRowAdjust(7, 1); // flipped during the ask: the reaction is owed
        Tick(1400);
        DismissViaClicks(); Tick(1600); // the ask's dismissal: the advance + the owed reaction
        Check(strcmp(DlgId(), "walk_guider_back") == 0, "W6(l): setup - the reaction is up");
        FlipOffDirect(); // off, during the reaction
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.showId && strcmp(g_GuideRtS.interrupt.showId, "walk_guider_back") == 0, "W6(l): the reaction is captured like any other show");
        PawnSettingsRowAdjust(7, 1);
        Tick(1800);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_guider_back") == 0, "W6(l): on return the reaction is restored");
        DismissViaClicks(); Tick(2000);
        Check(strcmp(DlgId(), "walk_guider_back") == 0, "W6(l): the flip during the reaction was itself a fresh switch-off after the ask - it re-armed the reaction, which presents again (section 8.3: each cycle is a fresh disobedience)");
        DismissViaClicks(); Tick(2200);
        Check(strcmp(DlgId(), "walk_reset") == 0, "W6(l) Step 3B: the Reset stop's line follows the re-armed reaction - two stops still stand between the walk and its close");
        DismissViaClicks(); Tick(2400);
        Check(strcmp(DlgId(), "walk_tour_row") == 0, "W6(l): the tour stop follows - the walk's last");
        DismissViaClicks(); Tick(2600);
        Check(strcmp(DlgId(), "guide_done") == 0, "W6(l): guide_done follows once the re-armed reaction is dismissed and the last stops have run");
        PawnDialogueStop();
    }
    {
        // (e) a flip during guide_done captures it; the joke is
        // NOT consumed by the interruption
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        DismissAndAdvance(1200); // ask
        DismissAndAdvance(1400); // the Reset stop's line
        Check(strcmp(DlgId(), "walk_reset") == 0 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(e) Step 3B: setup - the Reset stop follows the ask (the mark rides the last stop's dismissal now)");
        DismissAndAdvance(1600); // the Reset line: S8 completes
        DismissAndAdvance(1800); // the tour line: the mark lands at its dismissal
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(e): setup - guide_done is up behind its mark");
        FlipOffDirect();
        Check(!(g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS), "W6(e): the flip does not consume the closing joke");
        PawnSettingsRowAdjust(7, 1);
        Tick(7800);
        Check(g_Dlg.active && strcmp(DlgId(), "guide_done") == 0, "W6(e): on return guide_done is restored");
        DismissViaClicks(); Tick(8000);
        Check(strcmp(DlgId(), "walk_guider_back") == 0, "W6(e): the flip during guide_done ARMED the reaction (the ask had presented this run, section 8.3) - it inserts ahead of the closing joke, exactly as at the mark");
        DismissViaClicks(); Tick(8200);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "guide_done") == 0, "W6(e): guide_done is restored finished behind the reaction, its dismissal to retry the joke");
        DismissViaClicks(); Tick(8400);
        Check(strcmp(DlgId(), "joke_complaints") == 0, "W6(f): setup - the closing joke follows at last");
        // (f) a flip during the closing joke: captured, restored,
        // and its dismissal still completes the guide (the fresh
        // arming that flip earned dies unpresented at completion)
        FlipOffDirect();
        PawnSettingsRowAdjust(7, 1);
        Tick(8600);
        Check(g_Dlg.active && strcmp(DlgId(), "joke_complaints") == 0, "W6(f): on return the joke is restored");
        DismissViaClicks(); Tick(8800);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "W6(f) (separation section 9): the restored joke's dismissal runs into the recommendation before completion (the Graphics guide is unvisited in this fixture)");
        DismissViaClicks(); Tick(9000);
        Check(PawnGuideState() == 2 && (g_Pawn.guide & PAWN_GUIDE_FLAG_NATURAL), "W6(f): the restored joke's dismissal completes the guide, naturally");
        // (j) a flip during the potato: captured and restored;
        // its dismissal still completes stop 7
        GuideFixture(7);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        settings.quality = 2; g_Pawn.guideacc = 1;
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 3); Tick(1000);
        int ft = 1200; while (ft <= 10000 && !g_Dlg.complete) { Tick(ft); ft += 200; }
        for (int k = 0; k < 20 && strcmp(DlgId(), "guide_potato_chapter") != 0; k++) { Tick(ft); ft += 200; } // v1.98.5: the fusing wait is the reading hold now - the potato follows when it has run, not on the next tick
        Check(strcmp(DlgId(), "guide_potato_chapter") == 0, "W6(j): setup - the potato is up");
        FlipOffDirect();
        Check(g_GuideRtG.interrupt.hasShow && g_GuideRtG.interrupt.showId && strcmp(g_GuideRtG.interrupt.showId, "guide_potato_chapter") == 0, "W6(j): the potato is captured");
        PawnSettingsRowAdjust(7, 1);
        ui = UI_GRAPHICS; Tick(ft); ft += 200;
        Check(g_Dlg.active && strcmp(DlgId(), "guide_potato_chapter") == 0, "W6(j): on return (at its home page) the potato is restored");
        DismissViaClicks(); Tick(ft);
        Check(PawnGuideGfxCursor() == 2, "W6(j): its dismissal completes G1 as if the flip never happened");
        winW = 700; winH = 700;
    }
    {
        // (o) a pending restoration standing at the flip is
        // ADOPTED by the record and re-armed on return - the
        // per-component merge: components the new capture does
        // not mention are retained, never dropped
        GuideFixture(9);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0, "W6(o): setup - stop 9's line is up");
        PawnNoteGuideChanged(UI_GRAPHICS, 1); // latched
        int unfitWO = 0;
        for (int w = 639; w >= 300 && !unfitWO; w -= 4) { winW = w; PawnLayout Lw = ComputePawnLayoutFamily(w, 700, 1); if (!PawnFamilyPresentationFits(UI_GRAPHICS, "walk_shadows_piece", PCHIPS_NONE)) unfitWO = w; }
        Check(unfitWO > 0, "W6(o): setup - the unfit width exists");
        winW = unfitWO;
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        DismissViaClicks(); Tick(1200); Tick(1300);
        Check(g_GuideRtG.pendingRestore, "W6(o): setup - the dismissal's restoration pends (failed advance, refused reshow)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        ui = UI_SETTINGS; // the flip lives on Settings
        FlipOffDirect();
        Check(g_GuideRtG.interrupt.hasRestore && g_GuideRtG.interrupt.restoreId && strcmp(g_GuideRtG.interrupt.restoreId, "walk_shadows_piece") == 0, "W6(o): the flip ADOPTED the pending restoration into the record's restore component");
        PawnSettingsRowAdjust(7, 1);
        Tick(1400);
        Check(g_GuideRtG.pendingRestore && !g_GuideRtG.interrupt.hasRestore, "W6(o): on return the restore component is handed back to the live pending restoration and consumed from the record");
        ui = UI_GRAPHICS; winW = 700;
        Tick(1600);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_shadows_piece") == 0, "W6(o): at a fitting size on its home page the finished bubble restores");
        DismissViaClicks(); Tick(1800);
        Check(PawnGuideGfxCursor() == 4, "W6(o): its dismissal retries the advance - the walk proceeds");
        // (p) a SUSPENDED show at the flip: the capture reads the
        // suspended verdict; the return hands it back suspended
        GuideFixture(9);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0, "W6(p): setup - stop 9's line is up on Graphics");
        ui = UI_SETTINGS; Tick(1200);
        Check(!g_Dlg.active && g_GuideRtG.suspended, "W6(p): setup - the hop suspended the show");
        FlipOffDirect();
        Check(g_GuideRtG.interrupt.hasShow && g_GuideRtG.interrupt.delivery == GINT_DELIVERY_SUSPENDED, "W6(p): the capture reads the suspended verdict");
        PawnSettingsRowAdjust(7, 1);
        Tick(1400);
        Check(!g_Dlg.active && g_GuideRtG.interrupt.hasShow, "W6(p): on return (still away from home) the component STANDS in the record - the hand-back itself waits for the home page, and nothing is re-spoken on the wrong page");
        ui = UI_GRAPHICS; Tick(1600);
        Check(!g_Dlg.active && g_GuideRtG.suspended && !g_GuideRtG.interrupt.hasShow, "W6(p): at home the show is handed back into the live suspension, exactly as the flip found it");
        Tick(1800);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_shadows_piece") == 0, "W6(p): the next tick restores it");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }
    {
        // (record exits) an ending clears the record - a line
        // interrupted and then ended is never restored.
        // (Unlettered, like the Reset half below: the brief's
        // W6(q) is the joke stage's restart pin, driven in its
        // own block after the W6(u) block - fix round 2.)
        // v1.98.5: the ending is driven directly (EndGuideDirectS)
        // - the row's End is locked while a run stands, and this
        // block's subject is what an ending does to the record.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 0); Tick(1000);
        FlipOffDirect(); // off, mid-line: the record stands
        Check(g_GuideRtS.interrupt.hasShow, "W6 record exits: setup - the record stands (for the ending)");
        PawnSettingsRowAdjust(7, 1); // back on - no tick: the restore has not run
        EndGuideDirectS(); // the ending, with the old End transaction's effects
        Check(PawnGuideState() == 3 && !g_GuideRtS.interrupt.hasShow && !g_GuideRtS.interrupt.hasRestore && !g_GuideRtS.interrupt.hasLater, "W6 record exits: the ending clears the whole interruption record");
        Tick(1200);
        Check(!g_Dlg.active, "W6 record exits: nothing is restored after the ending");
        // Reset clears the record the same way - re-driven in
        // W6(r)'s world in v1.98.5: a record standing in an
        // IN-PROGRESS guide can no longer be reached by the
        // Reset row at all (the lock intercepts its presses
        // mid-guide - that is the lock's whole point), so the
        // pin stands the record on the not-started guide, where
        // the row is itself (unlettered: the brief's W6(r) is
        // the guide-later-only lifetime pin, driven in its own
        // block below - fix round)
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(ClickChip(7), "W6 record exits: setup - the Later chip answers the offer (the W6(r) recipe)");
        FlipOffDirect(); // the capture adopts the owed acknowledgement
        Check(g_GuideRtS.interrupt.hasLater, "W6 record exits: setup - the record stands");
        PawnSettingsRowAdjust(7, 1); // back on
        PawnSettingsRowActivate(8); // ask
        PawnSettingsRowActivate(8); // confirm: the reset runs
        Check(g_Pawn.consent == 0 && !g_GuideRtS.interrupt.active && PawnGuideState() == 0, "W6 record exits: Reset clears the interruption record with everything else");
        Tick(1400);
        Check(!g_Dlg.active, "W6 record exits: nothing is restored after Reset");
    }

    // ---------- Wave 2 W6(r): the interruption record's lifetime, guide-later-only (v6, item 21; section 8.5) ----------
    {
        // The record captures ONLY the owed acknowledgement.
        // There is no show to serve, so nothing clears at step 3 -
        // the record stands through it and clears only after
        // step 4 restores g_GuideRtS.laterOwed; guide_later then
        // presents exactly once. The return is driven at a size
        // where guide_later does not fit, so the transfer (step 4)
        // and the presentation come apart and each is observed on
        // its own.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0, "W6(r): setup - the offer is up");
        Check(ClickChip(7), "W6(r): setup - the Later chip is clickable"); // answered Later: the acknowledgement is owed, no tick has served it
        Check(g_GuideRtS.laterOwed && PawnGuideState() == 0, "W6(r): setup - guide_later is owed and the guide has not started");
        FlipOffDirect(); // off - the capture adopts the owed acknowledgement
        Check(g_GuideRtS.interrupt.active && g_GuideRtS.interrupt.hasLater && !g_GuideRtS.interrupt.hasShow && !g_GuideRtS.interrupt.hasRestore, "W6(r): the record holds ONLY the acknowledgement component");
        Check(!g_GuideRtS.laterOwed, "W6(r): the live flag is cleared by the silence - the record carries the debt now");
        int unfitWR = 0, unfitHR = 700; // a viable Settings size where guide_later does not fit
        for (int h : { 700, 900, 600, 1080 }) { for (int w = 160; w <= 900 && !unfitWR; w += 4) { winW = w; winH = h; if (PawnFamilyLayoutViable(w, h, 0) && !PawnFamilyPresentationFits(UI_SETTINGS, "guide_later", PCHIPS_NONE)) { unfitWR = w; unfitHR = h; } } if (unfitWR) break; }
        Check(unfitWR > 0, "W6(r): setup - a below-floor-unfit Settings size exists for guide_later");
        winW = unfitWR; winH = unfitHR;
        PawnSettingsRowAdjust(7, 1); // back on
        Tick(1200); // the return's service runs: step 3 has no show to serve; step 4 transfers
        Check(!g_GuideRtS.interrupt.active && !g_GuideRtS.interrupt.hasLater && g_GuideRtS.laterOwed, "W6(r): after the return the record has CLEARED - and only because step 4 handed the acknowledgement back to g_GuideRtS.laterOwed (the unfit presentation cannot spend it)");
        Check(strcmp(DlgId(), "guide_later") != 0, "W6(r): at the unfit size the acknowledgement itself does not present - it waits in the flag");
        winW = 700; winH = 700;
        Tick(1400);
        if (strcmp(DlgId(), "off_back") == 0) DismissAndAdvance(1600); // the baseline return greeting may hold the stage first; it is not the acknowledgement
        Check(strcmp(DlgId(), "guide_later") == 0, "W6(r): at a fitting size guide_later presents - the transferred debt is served");
        DismissViaClicks(); Tick(1800); Tick(2000);
        Check(!g_Dlg.active && !g_GuideRtS.laterOwed, "W6(r): guide_later presented exactly once - dismissed, it does not come back");
        // and after a return in which every adopted component
        // handed off, a second switch-off captures a FRESH record:
        // no component of the first is served a second time
        FlipOffDirect(); PawnSettingsRowAdjust(7, 1);
        Tick(2200);
        Check(!g_GuideRtS.interrupt.active && strcmp(DlgId(), "guide_later") != 0, "W6(r): a second cycle captures no stale component - the acknowledgement is not served twice");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W6(s): the partial handoff (v7, item 23; section 8.5) ----------
    {
        // The per-component lifecycle, driven end to end on the
        // real return path: a restoration is captured, step 1
        // transfers it (consumed from the record, never re-armed
        // by a later retry); the served restoration is then
        // interrupted by a second, independent cycle whose show
        // component is fit-refused at its return - the record
        // stands holding only the show; a third cycle leaves the
        // held component standing verbatim; when the show becomes
        // fit it is served exactly once.
        GuideFixture(9);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // fix round 1 re-pin: the budget joke is spent in this record's past (the sibling idiom) - else the finding-5 derivation owes it into this block's stage
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        PawnNoteSettingsFocus(UI_GRAPHICS, 1); Tick(1000);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0, "W6(s): setup - stop 9's line is up");
        PawnNoteGuideChanged(UI_GRAPHICS, 1); // latched
        int unfitWS = 0;
        for (int w = 639; w >= 300 && !unfitWS; w -= 4) { winW = w; PawnLayout Lw = ComputePawnLayoutFamily(w, 700, 1); if (!PawnFamilyPresentationFits(UI_GRAPHICS, "walk_shadows_piece", PCHIPS_NONE)) unfitWS = w; }
        Check(unfitWS > 0, "W6(s): setup - the unfit width exists");
        winW = unfitWS;
        { std::error_code ec; fs::create_directory(SettingsTmpPath(), ec); }
        DismissViaClicks(); Tick(1200); Tick(1300);
        Check(g_GuideRtG.pendingRestore, "W6(s): setup - the dismissal's restoration pends (failed advance, refused reshow)");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(), ec); }
        ui = UI_SETTINGS; // the flip lives on Settings
        FlipOffDirect();
        Check(g_GuideRtG.interrupt.hasRestore && !g_GuideRtG.interrupt.hasShow, "W6(s): the flip adopted the pending restoration");
        PawnSettingsRowAdjust(7, 1);
        Tick(1400); // step 1 runs, on the wrong page for the restoration itself
        Check(!g_GuideRtG.interrupt.hasRestore && !g_GuideRtG.interrupt.active && g_GuideRtG.pendingRestore, "W6(s): step 1 re-arms the restoration into its section 6.4.8 position and consumes it from the record - the debt lives in the live slot again");
        ui = UI_GRAPHICS; winW = 700;
        Tick(1600);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_shadows_piece") == 0 && !g_GuideRtG.pendingRestore, "W6(s): the transferred restoration is served on its home page - the finished line stands again");
        FlipOffDirect(); // off, during the served show: this cycle's own interruption, handled independently
        Check(g_GuideRtG.interrupt.hasShow && g_GuideRtG.interrupt.showId && strcmp(g_GuideRtG.interrupt.showId, "walk_shadows_piece") == 0 && g_GuideRtG.interrupt.delivery == GINT_DELIVERY_COMPLETED && !g_GuideRtG.interrupt.hasRestore, "W6(s): the second cycle captures the served show fresh - a show component only, no phantom restoration");
        winW = unfitWS;
        PawnSettingsRowAdjust(7, 1);
        Tick(1800); // the show's handoff is attempted at the unfit width
        Check(g_GuideRtG.interrupt.hasShow && !g_GuideRtG.pendingRestore && !g_Dlg.active, "W6(s): the show's handoff is fit-refused - the record stands holding ONLY the show, and step 1 does not re-arm the already-transferred restoration");
        FlipOffDirect(); PawnSettingsRowAdjust(7, 1); // a third cycle, with nothing of its own to interrupt
        Tick(2000);
        Check(g_GuideRtG.interrupt.hasShow && g_GuideRtG.interrupt.showId && strcmp(g_GuideRtG.interrupt.showId, "walk_shadows_piece") == 0 && g_GuideRtG.interrupt.delivery == GINT_DELIVERY_COMPLETED, "W6(s): the independent cycle leaves the held show component standing verbatim - not re-captured, not lost");
        winW = 700;
        Tick(2200);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_shadows_piece") == 0 && !g_GuideRtG.interrupt.hasShow && !g_GuideRtG.interrupt.active, "W6(s): when the show becomes fit it is served - the record empties");
        DismissViaClicks(); Tick(2400);
        Check(PawnGuideGfxCursor() == 4, "W6(s): its dismissal retries the advance - the walk proceeds");
        Tick(2600);
        Check(strcmp(DlgId(), "walk_shadows_scene") == 0 && !g_GuideRtG.interrupt.active, "W6(s): the show was served exactly once - what stands now is stop 10's own line, presented by the walk itself (v1.98.1), not a second serving");
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W6(u): the held show defers the reaction (v8, item 26; section 8.5 step 2) ----------
    {
        // A record holds an unserved show component; the
        // reaction is owed and FITS at the return's layout -
        // step 2 must not run while the component stands: the
        // reaction does NOT present, and its owed state stands
        // untouched. The held show is then served, exactly once,
        // undisplaced; at the next free stage after its dismissal
        // the reaction presents, exactly once, ahead of the next
        // fresh stop line (guide_done).
        //
        // Construction note (fix round): the brief's prose
        // separates the two by FIT (held show unfit, reaction
        // fit), but this build's fit geometry cannot produce
        // that separation - the PCHIPS_NONE span floor binds
        // walk_guider_ask and walk_guider_back identically, and
        // an exhaustive probe of the viable Settings envelope
        // (w 100..1000 step 2, h 400..1200 step 40) finds no
        // size where the reaction fits and the ask (or
        // guide_done, or joke_complaints) does not. The held
        // show here is therefore unserved by its SUSPENDED
        // delivery state instead: at the return tick the record
        // still holds it when step 2 would run, and the
        // reaction - fittable at 700x700 (asserted directly in
        // the pin, fix round 2), stage free - is exactly as
        // presentable as the brief's case demands.
        // A build that lets step 2 fire while a show component
        // stands, or that spends the owed state in the deferral,
        // fails this pin the same way.
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        DismissAndAdvance(1200);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "W6(u): setup - the ask is up");
        ui = UI_GRAPHICS; Tick(1400); // the hop suspends the ask
        Check(!g_Dlg.active && g_GuideRtS.suspended, "W6(u): setup - the ask stands suspended");
        FlipOffDirect(); // off, with the ask suspended: the capture takes it AND arms the reaction
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.showKind == GSHOW_ASK && g_GuideRtS.interrupt.delivery == GINT_DELIVERY_SUSPENDED && g_GuideRtS.backOwed, "W6(u): setup - the record holds the suspended ask and the reaction is owed");
        ui = UI_SETTINGS;
        PawnSettingsRowAdjust(7, 1); // back on, at 700x700 - a layout where the reaction itself fits
        Check(PawnFamilyPresentationFits(UI_SETTINGS, "walk_guider_back", PCHIPS_NONE), "W6(u): premise self-check (fix round 2) - at the return size the reaction itself FITS, so its non-presentation on the return tick is the held-show deferral, never a fit refusal");
        Tick(1600); // the return tick: step 2 is reached with the show component still standing in the record
        Check(!g_Dlg.active && g_GuideRtS.backOwed && !g_GuideRtS.interrupt.hasShow, "W6(u): the reaction does NOT present while a show component stands - step 2 never ran; the record handed the ask back to its suspension and the owed state is preserved untouched");
        Tick(1800);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_guider_ask") == 0 && g_GuideRtS.backOwed, "W6(u): the held show is served first, undisplaced - the reaction still owed behind it");
        DismissViaClicks(); Tick(2000);
        Check(strcmp(DlgId(), "walk_guider_back") == 0 && PawnGuideCursor() == 8 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(u) Step 3B: at the next free stage after the held show's dismissal the reaction presents - ahead of the Reset stop, the next fresh line (the mark it used to precede rides the last stop now)");
        DismissViaClicks(); Tick(2200);
        Check(strcmp(DlgId(), "walk_reset") == 0, "W6(u) Step 3B: the Reset stop's line follows the reaction");
        DismissViaClicks(); Tick(2400);
        Check(strcmp(DlgId(), "walk_tour_row") == 0 && PawnGuideCursor() == 9, "W6(u): the tour stop follows - the walk's last");
        DismissViaClicks(); Tick(2600);
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(u): the last stop's dismissal lands the mark - guide_done follows");
        DismissViaClicks(); Tick(8400);
        Check(strcmp(DlgId(), "joke_complaints") == 0, "W6(u): and the closing joke follows guide_done");
        DismissViaClicks(); Tick(8600);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "W6(u): the recommendation follows the closing joke (separation section 9 - the Graphics guide is unvisited in this fixture)");
        DismissViaClicks(); Tick(8800);
        Check(PawnGuideState() == 2 && !g_GuideRtS.backOwed && !g_GuideRtS.interrupt.active, "W6(u): the guide completes - the reaction presented exactly once and is spent");
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W6(q): the joke stage's restart surfaces (v5, P2-E; section 5.2.5 stages 4a/4b) ----------
    {
        // The closing sequence's two restart surfaces differ by
        // ONE persisted bit. Both halves drive the walk to the
        // closing joke through the real seams, then restart -
        // runtime cleared, the game's own LoadSettings - BEFORE
        // the joke's dismissal:
        //   (q-i)  a checked save lands while the joke stands,
        //          so the file carries JOKE_COMPLAINTS: the
        //          restored surface is guide_done finished, the
        //          joke is NOT re-presented, and dismissing the
        //          restored guide_done completes the guide
        //          (branch 3a).
        //   (q-ii) no save lands, so the file still holds the
        //          mark's record (FLAG_DONE standing, the joke
        //          flag clear): the restored surface is
        //          guide_done finished, and ITS dismissal
        //          presents the joke (branch 3b), whose
        //          dismissal completes the guide.
        // (q-i) flag persisted
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "W6(q-i): setup - S7 line is up");
        DismissAndAdvance(1200);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "W6(q-i): setup - the ask follows the offswitch line");
        DismissViaClicks(); Tick(1400);
        Check(strcmp(DlgId(), "walk_reset") == 0 && PawnGuideCursor() == 8 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(q-i) Step 3B: setup - the ask's dismissal advances to the Reset stop");
        DismissViaClicks(); Tick(1600);
        Check(strcmp(DlgId(), "walk_tour_row") == 0 && PawnGuideCursor() == 9, "W6(q-i): setup - the tour stop follows");
        DismissViaClicks(); Tick(1800);
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && PawnGuideCursor() == 10, "W6(q-i): setup - the last stop's dismissal lands the mark and guide_done speaks");
        DismissViaClicks(); Tick(7800);
        Check(strcmp(DlgId(), "joke_complaints") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS), "W6(q-i): setup - dismissing guide_done presents the closing joke; its flag stands in memory");
        Check(SaveSettings(), "W6(q-i): setup - a checked save lands while the joke stands, persisting its flag");
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings(); // the restart, before the joke's dismissal
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 10 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && (g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS), "W6(q-i): the reloaded record is the closing record - cursor 10, DONE and JOKE_COMPLAINTS both standing");
        ui = UI_SETTINGS; winW = 700; winH = 700;
        Tick(8000); Tick(8040);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "guide_done") == 0, "W6(q-i): the restored surface is guide_done FINISHED - the joke itself is not restored");
        DismissViaClicks(); Tick(8200); Tick(8240);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "W6(q-i): the recommendation follows - the Graphics guide is unvisited in this fixture (separation section 9)");
        DismissViaClicks(); Tick(8400); Tick(8440);
        Check(PawnGuideState() == 2 && !g_Dlg.active, "W6(q-i): dismissing the restored guide_done completes the guide - the joke is NOT re-presented (branch 3a)");
        // (q-ii) flag not persisted
        GuideFixture(13);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_BUDGET;
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnNoteSettingsFocus(UI_SETTINGS, 7); Tick(1000);
        Check(strcmp(DlgId(), "guide_offswitch") == 0, "W6(q-ii): setup - S7 line is up");
        DismissAndAdvance(1200);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "W6(q-ii): setup - the ask follows the offswitch line");
        DismissViaClicks(); Tick(1400);
        Check(strcmp(DlgId(), "walk_reset") == 0 && PawnGuideCursor() == 8 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE), "W6(q-ii) Step 3B: setup - the ask's dismissal advances to the Reset stop");
        DismissViaClicks(); Tick(1600);
        Check(strcmp(DlgId(), "walk_tour_row") == 0 && PawnGuideCursor() == 9, "W6(q-ii): setup - the tour stop follows");
        DismissViaClicks(); Tick(1800);
        Check(strcmp(DlgId(), "guide_done") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && PawnGuideCursor() == 10, "W6(q-ii): setup - the last stop's dismissal lands the mark and guide_done speaks");
        DismissViaClicks(); Tick(7800);
        Check(strcmp(DlgId(), "joke_complaints") == 0 && (g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS), "W6(q-ii): setup - dismissing guide_done presents the closing joke; its flag stands in memory only");
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings(); // the restart, before the joke's dismissal - no save landed, so the file still holds the mark's record
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 10 && (g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && !(g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS), "W6(q-ii): the reloaded record carries DONE but NOT the joke flag - the joke's presentation was never persisted");
        ui = UI_SETTINGS; winW = 700; winH = 700;
        Tick(8000); Tick(8040);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "guide_done") == 0, "W6(q-ii): the restored surface is guide_done FINISHED");
        DismissViaClicks(); Tick(8200);
        Check(strcmp(DlgId(), "joke_complaints") == 0, "W6(q-ii): dismissing the restored guide_done PRESENTS the joke (branch 3b)");
        DismissViaClicks(); Tick(8400); Tick(8440);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "W6(q-ii): the recommendation follows the joke (separation section 9)");
        DismissViaClicks(); Tick(8600); Tick(8640);
        Check(PawnGuideState() == 2 && !g_Dlg.active, "W6(q-ii): the joke's dismissal completes the guide");
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W8 [DRAWN]: the beat-0 ring reaches the framebuffer (section 11) ----------
    {
        // The ring's three passes are read off the REAL
        // framebuffer (glReadPixels on the back buffer after the
        // pawn pass), classified with the diagnosis probe's gold
        // classifier (3x3 max; R>=150, G>=105, B>=40, R-G>=30,
        // G-B>=25). v1.97.0 and every version before it scored
        // ZERO gold on every path - the block drew in the 3D
        // projection its neighbours had left behind. The overlay
        // wrap is what this section exists to prove.
        static unsigned char fb[1280 * 1024 * 4];
        auto goldInBand = [&]() -> int {
            float bx0, by0, bx1, by1;
            if (!MainMenuNewGameBand(bx0, by0, bx1, by1)) return -1;
            float s = winH / 700.0f;
            int x0 = (int)(bx0 - 7.0f * s), x1 = (int)(bx1 + 7.0f * s);
            int y0 = (int)(by0 - 7.0f * s), y1 = (int)(by1 + 7.0f * s);
            if (x0 < 0) x0 = 0; if (y0 < 0) y0 = 0;
            if (x1 > winW - 1) x1 = winW - 1; if (y1 > winH - 1) y1 = winH - 1;
            int found = 0;
            for (int y = y0; y <= y1; y++) {
                for (int x = x0; x <= x1; x++) {
                    int mR = 0, mG = 0, mB = 0;
                    for (int dy = -1; dy <= 1; dy++) for (int dx = -1; dx <= 1; dx++) {
                        int px = x + dx, py = y + dy;
                        if (px < 0 || py < 0 || px >= winW || py >= winH) continue;
                        const unsigned char* p = &fb[(py * winW + px) * 4];
                        if (p[0] > mR) mR = p[0]; if (p[1] > mG) mG = p[1]; if (p[2] > mB) mB = p[2];
                    }
                    if (mR >= 150 && mG >= 105 && mB >= 40 && mR - mG >= 30 && mG - mB >= 25) found++;
                }
            }
            return found;
        };
        auto drawAndRead = [&]() {
            glViewport(0, 0, winW, winH); // the frame's own discipline: the 3D pass sets the full viewport every frame in the real game
            glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
            DrawMenu(); // the page draw: clears the ring record at its head, as every frame does
            DrawOnce(); // the pawn pass: the ring is his, drawn here
            glReadPixels(0, 0, winW, winH, GL_RGBA, GL_UNSIGNED_BYTE, fb);
        };
        winW = 1280; winH = 1024;
        ui = UI_MENU; menuPage = MenuPage::Main;
        // (a) the tour running at beat 0 (the first-run shape)
        TourFixture(0);
        ui = UI_MENU; menuPage = MenuPage::Main; winW = 1280; winH = 1024;
        drawAndRead();
        Check(goldInBand() > 0, "W8 [DRAWN]: gold stands on the New Game band's perimeter - the ring RENDERS (the pre-Wave-2 score on this path was zero)");
        Check(g_RingShown.valid && g_RingShown.row == -1 && g_RingShown.page == UI_MENU, "W8 [DRAWN]: the ring's record names the Main page and the band (row -1)");
        // (b) the same record after a restart (the file reloaded)
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings();
        ui = UI_MENU; menuPage = MenuPage::Main; winW = 1280; winH = 1024;
        drawAndRead();
        Check(goldInBand() > 0, "W8 [DRAWN]: after a restart the ring still renders - the resume path is not special");
        // (c) post-reset: the reset runs, a fresh tour begins at beat 0
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowActivate(8); PawnSettingsRowActivate(8); // the reset
        Check(g_Pawn.consent == 0, "W8: setup - the reset ran");
        TourFixture(0); // the new run: consent given, the tour begun, beat 0 owed
        ui = UI_MENU; menuPage = MenuPage::Main; winW = 1280; winH = 1024;
        drawAndRead();
        Check(goldInBand() > 0, "W8 [DRAWN]: after a reset and a fresh start the ring renders again");
        // (d) absence: beat 0 done (cursor 1) - and the tour ended
        TourFixture(1);
        ui = UI_MENU; menuPage = MenuPage::Main; winW = 1280; winH = 1024;
        drawAndRead();
        Check(goldInBand() == 0 && !g_RingShown.valid, "W8 [DRAWN]: at beat 1 there is NO gold on the band and no record - the ring is beat 0's alone");
        TourFixture(0);
        g_Pawn.tour = 3; SaveSettings(); // Ended
        ui = UI_MENU; menuPage = MenuPage::Main; winW = 1280; winH = 1024;
        drawAndRead();
        Check(goldInBand() == 0, "W8 [DRAWN]: with the tour ended there is no gold either");
        winW = 700; winH = 700;
    }

    // ---------- Wave 2 W9: the section-9.5 migration (fixtures are the brief's packed values) ----------
    {
        auto writeAndLoad = [&](const char* contents) {
            FILE* f = fopen("settings.txt", "w");
            fputs(contents, f);
            fclose(f);
            g_Pawn = PawnState(); PawnRuntimeClear();
            LoadSettings();
        };
        // (a) 45969: In progress, cursor 4, offer Later, ACCIDENT
        // and OWED standing - an old build's accident in flight.
        // No new keys: Case B restarts the walk at stop 0; the
        // offer, the jokes and the bugs flag are preserved.
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=45969\npawnstats=0\n");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 0 && !(g_Pawn.guide & (PAWN_GUIDE_FLAG_ACCIDENT | PAWN_GUIDE_FLAG_OWED | PAWN_GUIDE_FLAG_DONE)), "W9(a): the accident-state record restarts at stop 0 with ACCIDENT, OWED and DONE all cleared");
        Check(g_Pawn.guide == 36993 && g_Pawn.guidegfx == 8192, "W9(a): the preserved fields survive exactly - composed through BOTH migrations now (separation section 8.4): the Settings record keeps state 1, cursor 0, offer Later, JOKE_BUBBLE and BUGS_SPENT (36993); JOKE_BUDGET moves to the Graphics record (8192), its own home");
        Check(g_Pawn.covered == 0 && g_Pawn.guideacc == 0, "W9(a): both new fields start at 0");
        int guideAfterA = g_Pawn.guide;
        SaveSettings(); // persist the migrated record (the file gains both new keys)
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings();
        Check(g_Pawn.guide == guideAfterA && PawnGuideCursor() == 0, "W9(e): the migration is idempotent - a second load of the migrated record changes nothing");
        // (b) 1061: In progress, cursor 9, FLAG_DONE standing - a
        // closing state the old build wrote. Not a natural
        // completion: Case B restarts it too.
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=1061\npawnstats=0\n");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 0 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_DONE) && g_Pawn.guide == 1, "W9(b): the old closing state (1061) is restarted, not completed - cursor 0, DONE cleared");
        // (c) 51306: Completed with NATURAL standing - a genuine
        // natural completion. Case A: cursor 14, the record
        // otherwise preserved.
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=51306\npawnstats=0\n");
        Check(PawnGuideCursor() == 10 && g_Pawn.guide == 51306 && PawnGuideGfxCursor() == 5 && g_Pawn.guidegfx == 2070, "W9(c): the natural completion (51306) migrates through Case A to the separated completion (section 8.4 M1 + D7): BOTH guides Completed (cursors 10 and 5 - the Settings past-end moved with S9), NATURAL standing on BOTH records, the Settings record keeping offer Now, JOKE_COMPLAINTS and BUGS_SPENT (51306), the Graphics record state 2 + NATURAL (2070)");
        // (f) 3878: the overlap - state 2 and NATURAL standing
        // WITH ACCIDENT, OWED and DONE also standing. Case A is
        // judged first and wins.
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=3878\npawnstats=0\n");
        Check(PawnGuideCursor() == 10 && !(g_Pawn.guide & (PAWN_GUIDE_FLAG_ACCIDENT | PAWN_GUIDE_FLAG_OWED | PAWN_GUIDE_FLAG_DONE)) && g_Pawn.guide == 2090 && g_Pawn.guidegfx == 2070, "W9(f): the overlap record (3878) takes Case A, then separation M1: both guides Completed, the accident flags cleared, NATURAL preserved on both records (Settings 2090, Graphics 2070)");
        // (d) a file holding BOTH new keys is never migrated,
        // whatever its record says
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=45969\npawnstats=0\npawncovered=5\nguideacc=1\n");
        Check(g_Pawn.guide == 37009 && PawnGuideCursor() == 4 && g_Pawn.covered == 5 && g_Pawn.guideacc == 1 && g_Pawn.guidegfx == 8960, "W9(d): with both Wave-2 keys present the Wave-2 detector does not fire - but pawnfmt is absent, so the SEPARATION migration translates the record (section 8.1): Settings resumes at cursor 4 keeping offer, JOKE_BUBBLE, BUGS_SPENT and covered 5 (37009); ACCIDENT, OWED and JOKE_BUDGET move to the Graphics record (8960); guideacc survives (cursor 4 is not past 7 - D6)");
        // (g) pawncovered present, guideacc absent: the trigger is
        // EITHER key missing - the migration runs and the foreign
        // covered value is discarded
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=21\npawnstats=0\npawncovered=16383\n");
        Check(PawnGuideCursor() == 0 && g_Pawn.covered == 0 && g_Pawn.guideacc == 0, "W9(g): a pawncovered-only file migrates (stop 5 restarts at 0) and its covered value is discarded to 0");
        // (h) guideacc present, pawncovered absent: the migration
        // runs on the missing key and the disposition ends at 0
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=45969\npawnstats=0\nguideacc=2\n");
        Check(PawnGuideCursor() == 0 && g_Pawn.guideacc == 0 && g_Pawn.covered == 0, "W9(h): a guideacc-only file migrates too - the foreign disposition does not survive (ends 0)");
        // (i) Case C: no guide record at all - both fields simply
        // start at 0, and the next save writes both keys
        writeAndLoad("pawnconsent=1\npawnenabled=1\npawndefer=0\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=500\n");
        Check(g_Pawn.covered == 0 && g_Pawn.guideacc == 0, "W9(i): the lone foreign covered value (500) normalizes to 0");
        SaveSettings();
        Check(FileContains("pawncovered=0") && FileContains("guideacc=0"), "W9(i): the next save writes both new keys at 0");
    }


    // A file-load helper for the v1.98.4 fixture classes (the
    // W9 chapter's writeAndLoad is scoped to its own block).
    auto WriteAndLoadFile = [&](const char* contents) {
        FILE* f = fopen("settings.txt", "w");
        fputs(contents, f);
        fclose(f);
        g_Pawn = PawnState(); PawnRuntimeClear();
        LoadSettings();
    };

    // ---------- v1.98.4 §12: SEP - the separation invariants ----------
    {
        // SEP(a): starting the Graphics guide writes nothing of
        // the Settings guide - record, covered, runtime.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT); // offer answered Later, guide Not started
        winW = 700; winH = 700;
        int recS = g_Pawn.guide, covS = g_Pawn.covered;
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideGfxState() == 1, "SEP(a): the Graphics guide starts from its own row");
        Check(g_Pawn.guide == recS && g_Pawn.covered == covS && g_GuideRtS.show == GSHOW_NONE && !g_GuideRtS.suspended && !g_GuideRtS.pendingRestore && !g_GuideRtS.interrupt.active,
              "SEP(a): the Settings record, covered and runtime are untouched by the Graphics Start");
        // SEP(b): the mirror.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        winW = 700; winH = 700;
        ui = UI_SETTINGS; PawnSettingsRowActivate(10);
        Check(PawnGuideState() == 1, "SEP(b): the Settings guide starts from its own row");
        Check(g_Pawn.guidegfx == 0 && g_Pawn.coveredgfx == 0 && g_GuideRtG.show == GSHOW_NONE && !g_GuideRtG.suspended && !g_GuideRtG.pendingRestore && !g_GuideRtG.interrupt.active,
              "SEP(b): the Graphics record, covered and runtime are untouched by the Settings Start");
        // SEP(c): completing the Settings guide leaves the
        // Graphics guide's record/cursor/covered unchanged.
        GuideFixture(2);
        PawnGuideGfxWrite(1, 3, false); g_Pawn.coveredgfx = 0x0D; SaveSettings();
        int recG = g_Pawn.guidegfx, covG = g_Pawn.coveredgfx;
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "SEP(c): the Settings completion transaction lands");
        Check(g_Pawn.guidegfx == recG && g_Pawn.coveredgfx == covG && PawnGuideGfxCursor() == 3,
              "SEP(c): the Graphics record, cursor and covered are unchanged by the Settings completion");
        // SEP(d): the mirror.
        GuideFixtureGfx(1);
        PawnGuideWrite(1, 4, false); g_Pawn.covered = 0x155; SaveSettings();
        int recS2 = g_Pawn.guide, covS2 = g_Pawn.covered;
        Check(PawnGuideComplete(kGuideG, g_GuideRtG), "SEP(d): the Graphics completion transaction lands");
        Check(g_Pawn.guide == recS2 && g_Pawn.covered == covS2 && PawnGuideCursor() == 4,
              "SEP(d): the Settings record, cursor and covered are unchanged by the Graphics completion");
        // SEP(e): both In Progress - ticks on one page move only
        // that page's guide; the other's state is bit-identical.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate(); // the Graphics guide starts beside the running Settings guide (I2)
        Check(PawnGuideState() == 1 && PawnGuideGfxState() == 1, "SEP(e): setup - both guides stand In Progress at once");
        recG = g_Pawn.guidegfx; covG = g_Pawn.coveredgfx;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_camera") == 0, "SEP(e): a Settings tick presents the Settings guide's current stop");
        Check(g_Pawn.guidegfx == recG && g_Pawn.coveredgfx == covG && g_GuideRtG.show == GSHOW_NONE,
              "SEP(e): the Graphics record and runtime are bit-identical across the Settings ticks");
        recS = g_Pawn.guide; covS = g_Pawn.covered;
        ui = UI_GRAPHICS; Tick(1200);
        Check(strcmp(DlgId(), "guide_preset") == 0, "SEP(e): a Graphics tick presents the Graphics guide's first stop");
        Check(g_Pawn.guide == recS && g_Pawn.covered == covS && g_GuideRtS.suspended,
              "SEP(e): the Settings record is bit-identical across the Graphics ticks - the only runtime change is the coordinator's own suspension of its show at the hop, not a Graphics write");
        // SEP(f): ending one guide leaves the other untouched;
        // SUSPENDED clears iff the ended guide was the parking
        // one (owner SETTINGS here, Graphics ends). v1.98.5:
        // the ending is driven directly - the Graphics row's
        // End is locked while its guide runs.
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        recS = g_Pawn.guide;
        EndGuideDirectG();
        Check(PawnGuideGfxState() == 3 && g_Pawn.guide == recS && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_SETTINGS,
              "SEP(f): the Graphics ending leaves the Settings record untouched and the SETTINGS-owned suspension standing");
        // SEP(g): Reset with both guides mid-run - both records
        // initial, the fourteen-key verification passes.
        // v1.98.5: the reset is driven at its transaction - the
        // row's two presses can no longer reach it while a
        // guide explains (the lock intercepts them; the LOCK
        // chapters pin that), and this block's subject is what
        // the reset itself writes.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideState() == 1 && PawnGuideGfxState() == 1, "SEP(g): setup - both guides mid-run");
        Check(PawnRequestReset() == PAWN_RESET_DONE, "SEP(g): the reset transaction runs");
        Check(PawnGuideState() == 0 && PawnGuideCursor() == 0 && PawnGuideGfxState() == 0 && PawnGuideGfxCursor() == 0 && g_Pawn.covered == 0 && g_Pawn.coveredgfx == 0,
              "SEP(g): the Reset returns both guides' records and covered records to initial");
        Check(PawnResetVerifySaved(), "SEP(g): the fourteen-key reset verification passes on the saved file");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.4 §12: PARK - the parking owner (§7.1) ----------
    {
        // PARK(a): both In Progress under a SETTINGS park; the
        // non-parking guide completes first - SUSPENDED and the
        // owner stand; the parking guide completes - both clear.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        Check(PawnGuideComplete(kGuideG, g_GuideRtG), "PARK(a): the non-parking (Graphics) completion lands");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_SETTINGS,
              "PARK(a): the non-parking completion releases nothing - SUSPENDED and the owner stand");
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "PARK(a): the parking (Settings) completion lands");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE,
              "PARK(a): the parking guide's completion clears SUSPENDED and resets the owner to NONE");
        // PARK(b): the same with the parking guide ENDING instead.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        Check(PawnGuideComplete(kGuideG, g_GuideRtG), "PARK(b): the non-parking completion lands");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_SETTINGS, "PARK(b): the suspension still stands after the non-parking completion");
        EndGuideDirectS(); // v1.98.5: driven directly - the row's End is locked while the guide runs
        Check(PawnGuideState() == 3 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE,
              "PARK(b): the parking guide's ending releases the suspension identically");
        // PARK(d): save/reload mid-suspension - the owner
        // survives the round trip byte-exact.
        GuideFixture(2);
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_GRAPHICS); SaveSettings();
        int beatSaved = g_Pawn.beat;
        {
            FILE* f = fopen("settings.txt", "r"); string all; char buf[512]; size_t n; while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, n); fclose(f);
            WriteAndLoadFile(all.c_str());
        }
        Check(g_Pawn.beat == beatSaved && PawnBeatOwner() == PAWN_OWNER_GRAPHICS && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED),
              "PARK(d): the owner survives the save/reload round trip byte-exact");
        // PARK(e): the NONE fallback - a CONSTRUCTED record
        // (SUSPENDED standing, owner bits zero) clears on the
        // first completion of either guide.
        GuideFixtureGfx(1);
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_NONE); SaveSettings();
        Check(PawnGuideComplete(kGuideG, g_GuideRtG), "PARK(e): the completion lands under a NONE-owned suspension");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE,
              "PARK(e): the fallback releases - an unbound suspension names no parking guide, so the first completion clears it");
        winW = 700; winH = 700;
    }
    {
        // PARK(c): the unresolved-offer route, driven honestly -
        // the crossroads parks PENDING; Later; the Graphics row
        // Start binds GRAPHICS; Graphics' End clears.
        TourFixture(1); // the tour running, the offer UNANSWERED
        winW = 1920; winH = 1080; // the question + chips do not fit Graphics at 700x700 (the T6 chapter documents the fit gate's deferral there)
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(500);
        ui = UI_GRAPHICS; Tick(1000); Tick(1200); // family ENTRY with the tour running (the edge fires on the entry tick; the service presents on the next)
        Check(strcmp(DlgId(), "crossroads_tour") == 0, "PARK(c): setup - the crossroads question is up on Graphics");
        Check(ClickChip(9), "PARK(c): setup - Guide me here is answered");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_PENDING && PawnGuideGfxState() == 0,
              "PARK(c): the unresolved answer parks PENDING and starts nothing");
        DismissViaClicks(); // the _offer acknowledgement
        Tick(1500); // its dismissal is processed at home (the crossroads' own rule) before the hop - in real play the next frame does this
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1600); // the offer presents on its own page
        Check(strcmp(DlgId(), "guide_offer") == 0, "PARK(c): the offer presents on Settings");
        DrawOnce(); ClickBubble(); // complete the line - the chips stand once it finishes typing
        Check(ClickChip(7), "PARK(c): Later is answered");
        Check(PawnBeatOwner() == PAWN_OWNER_PENDING && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED),
              "PARK(c): resolving the offer neither binds nor releases the PENDING park");
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideGfxState() == 1 && PawnBeatOwner() == PAWN_OWNER_GRAPHICS,
              "PARK(c): the Graphics row Start Binds the pending suspension to GRAPHICS");
        EndGuideDirectG(); // v1.98.5: driven directly - the row's End is locked while the guide runs
        Check(PawnGuideGfxState() == 3 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE,
              "PARK(c): Graphics' ending clears the suspension it owned");
        winW = 700; winH = 700;
    }
    {
        // PARK(f): the parking guide completes FIRST while the
        // other guide is mid-run - SUSPENDED clears, and the
        // surviving guide keeps presenting on its own page and
        // completes naturally; the tour presents nothing until
        // BOTH guides have stopped being In Progress (§7.3).
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        g_Pawn.tour = 1; // the tour record stands mid-run behind the suspension
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "PARK(f): the parking guide completes first");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE, "PARK(f): its completion clears the suspension");
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0, "PARK(f): the surviving Graphics guide keeps presenting on its own page - the tour presents nothing while a guide is In Progress");
        Check(PawnGuideComplete(kGuideG, g_GuideRtG), "PARK(f): the surviving guide completes in its turn");
        // PARK(g): the same with the parking guide ENDING first.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        EndGuideDirectS(); // v1.98.5: driven directly - the row's End is locked while the guide runs
        Check(PawnGuideState() == 3 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE,
              "PARK(g): the parking guide's ending clears the suspension first");
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0, "PARK(g): the surviving Graphics guide keeps presenting on its own page");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.4 §12: STAGE - the §3.3 coordinator ----------
    {
        // STAGE(a): a live Settings show + a hop to Graphics -
        // the coordinator suspends it, its hold banked, and the
        // Graphics service is free to present.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "walk_camera") == 0, "STAGE(a): setup - the Settings show is live");
        ui = UI_GRAPHICS; Tick(1200);
        Check(g_GuideRtS.suspended && strcmp(DlgId(), "guide_preset") == 0,
              "STAGE(a): the hop suspends the Settings show and the Graphics service presents its own guide - the stage is never double-booked");
        // STAGE(b): the mirror.
        GuideFixtureGfx(0);
        ui = UI_SETTINGS; PawnSettingsRowActivate(10);
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0, "STAGE(b): setup - the Graphics show is live");
        ui = UI_SETTINGS; Tick(1200);
        Check(g_GuideRtG.suspended && strcmp(DlgId(), "joke_bubble") == 0,
              "STAGE(b): the hop suspends the Graphics show, and the Settings service presents its own guide - opening, as a row-started guide does, with its first-breath joke");
        DismissViaClicks(); Tick(1400);
        Check(strcmp(DlgId(), "walk_music") == 0, "STAGE(b): and its first stop follows");
        // STAGE(c): a line interrupted mid-delivery by FAMILY
        // EXIT - the exit is the suspension operation: on return
        // it resumes re-spoken from its suspension state, and
        // the section-8.5 interruption record stands EMPTY.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE; // the opening joke spent in this record's past (the sibling idiom) - the line in play is the stop's own
        ui = UI_SETTINGS; Tick(1000);
        Check(g_Dlg.active && !g_Dlg.complete, "STAGE(c): setup - the line is mid-delivery");
        ui = UI_GAME; Tick(1100); // family exit, mid-delivery
        Check(!g_Dlg.active && g_GuideRtS.suspended && !g_GuideRtS.interrupt.active && !g_GuideRtS.interrupt.hasShow,
              "STAGE(c): the family exit suspends the show and writes NO section-8.5 capture - the record stands empty");
        ui = UI_SETTINGS; Tick(1300); Tick(1500);
        Check(g_Dlg.active && !g_Dlg.complete && strcmp(DlgId(), "walk_music") == 0,
              "STAGE(c): on return the line resumes re-spoken from its suspension state, not restored finished");
        // STAGE(d): a completed line with remaining hold - the
        // hold banks at the hop and the remainder is served on
        // return (PEND(k)'s discipline).
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE; // spent, as above
        ui = UI_SETTINGS; Tick(1000);
        ClickBubble(); // complete the line; its hold is running
        Check(g_Dlg.active && g_Dlg.complete, "STAGE(d): setup - the line stands completed, its hold running");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1100); // the hop banks the hold
        Check(!g_Dlg.active && g_GuideRtS.suspended, "STAGE(d): the hop banks the completed line's remaining hold");
        ui = UI_SETTINGS; Tick(1200); Tick(1400);
        Check(g_Dlg.active && g_Dlg.complete && strcmp(DlgId(), "walk_music") == 0,
              "STAGE(d): on return the line stands completed again - the banked remainder is what is served");
        winW = 700; winH = 700;
    }
    {
        // STAGE(e): a stored (section-8.5) show waiting on the
        // OTHER guide does not present on this page and does not
        // double-book the stage; returning to ITS page resumes it.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE; // spent, as above
        ui = UI_SETTINGS; Tick(1000);
        FlipOffDirect(); // switch off with the show up: the capture takes it
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtS.interrupt.showId && strcmp(g_GuideRtS.interrupt.showId, "walk_music") == 0,
              "STAGE(e): setup - the Settings guide holds a stored show");
        PawnSettingsRowAdjust(7, 1); // back on, still on Settings - the return processing is the service's, below
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate(); Tick(1200);
        Check(strcmp(DlgId(), "guide_preset") == 0 && g_GuideRtS.interrupt.hasShow,
              "STAGE(e): on Graphics the Graphics guide presents normally - the Settings stored show neither presents nor blocks, and stands untouched");
        FlipOffDirect(); // store the Graphics show too (a SUSPENDED live show would remain a stage term; a stored one is not, per section 3.3's StageFree)
        PawnSettingsRowAdjust(7, 1);
        ui = UI_SETTINGS; Tick(1400); Tick(1600); Tick(1800);
        Check(strcmp(DlgId(), "walk_music") == 0 && g_GuideRtG.interrupt.hasShow, "STAGE(e): back on its own page, the stored show is served - and the Graphics stored show stands untouched behind it");
        // STAGE(f): switch-off captures land in the OWNING
        // guide's section-8.5 record only.
        GuideFixtureGfx(0);
        ui = UI_GRAPHICS; Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0, "STAGE(f): setup - the Graphics show is live");
        FlipOffDirect(); // the switch lives on Settings' rows but silences the family (PawnSilence)
        Check(g_GuideRtG.interrupt.hasShow && g_GuideRtG.interrupt.showId && strcmp(g_GuideRtG.interrupt.showId, "guide_preset") == 0 && !g_GuideRtS.interrupt.active,
              "STAGE(f): the switch-off capture lands in the Graphics guide's record - the Settings runtime is untouched");
        PawnSettingsRowAdjust(7, 1);
        // STAGE(g): BOTH guides hold stored shows at once - on
        // either page that page's guide serves normally, and a
        // stored show is never a crossroads StageFree term.
        GuideFixture(0);
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE; // spent, as above
        ui = UI_SETTINGS; Tick(1000);
        FlipOffDirect(); // capture the Settings show
        PawnSettingsRowAdjust(7, 1);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate(); Tick(1200);
        FlipOffDirect(); // capture the Graphics show (its line is up)
        Check(g_GuideRtS.interrupt.hasShow && g_GuideRtG.interrupt.hasShow, "STAGE(g): setup - both guides hold stored shows at once");
        PawnSettingsRowAdjust(7, 1);
        Check(PawnCrossroadsStageFree(), "STAGE(g): on Graphics, neither stored show is a StageFree term (section 3.3's re-specification)");
        ui = UI_SETTINGS;
        Check(PawnCrossroadsStageFree(), "STAGE(g): on Settings, the same - stored shows never reserve the crossroads stage");
        Tick(1400); Tick(1600); Tick(1800);
        Check(strcmp(DlgId(), "walk_music") == 0 && g_GuideRtG.interrupt.hasShow,
              "STAGE(g): the Settings service serves its own stored show while the Graphics record stands untouched");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.4 §12: MIG(m)-(s) + the §8.1 schema cases ----------
    {
        // MIG(m): SUSPENDED standing, unified state 0, offer 0 -
        // the owner migrates to PENDING and the helper draws (iii-a).
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=0\npawnstats=0\n");
        ui = UI_SETTINGS;
        Check(PawnBeatOwner() == PAWN_OWNER_PENDING && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "MIG(m): the owner migrates to PENDING");
        Check(StatusIs("the tour is paused - it waits on the Guider's question on the Settings page"), "MIG(m): the helper draws (iii-a)");
        // MIG(n): offer 2 - PENDING, (iii-b).
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=128\npawnstats=0\n");
        Check(PawnBeatOwner() == PAWN_OWNER_PENDING, "MIG(n): offer 2 migrates to PENDING");
        Check(StatusIs("the tour is paused - it waits on you to start a guide from its own row"), "MIG(n): the helper draws (iii-b)");
        // MIG(o): offer 3 - PENDING, (iii-b).
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=192\npawnstats=0\n");
        Check(PawnBeatOwner() == PAWN_OWNER_PENDING && StatusIs("the tour is paused - it waits on you to start a guide from its own row"), "MIG(o): offer 3 migrates to PENDING and draws (iii-b)");
        // MIG(p): from MIG(m)'s record, answer Now - Bind fires.
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=0\npawnstats=0\n");
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0, "MIG(p): setup - the migrated record's offer presents");
        Check(ClickChip(6), "MIG(p): Now is answered");
        Check(PawnGuideState() == 1 && PawnBeatOwner() == PAWN_OWNER_SETTINGS, "MIG(p): Bind fires - owner SETTINGS, the Settings guide In Progress");
        // MIG(q): from MIG(n)'s record, two loads - each row's
        // Start Binds PENDING to its own guide.
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=128\npawnstats=0\n");
        ui = UI_SETTINGS; PawnSettingsRowActivate(10);
        Check(PawnGuideState() == 1 && PawnBeatOwner() == PAWN_OWNER_SETTINGS, "MIG(q): the Settings row Start Binds PENDING -> SETTINGS");
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=128\npawnstats=0\n");
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideGfxState() == 1 && PawnBeatOwner() == PAWN_OWNER_GRAPHICS, "MIG(q): the Graphics row Start Binds PENDING -> GRAPHICS");
        // MIG(r): from a migrated PENDING record, start one
        // guide (Bind), then start the OTHER - the owner is
        // unchanged, still the first guide's.
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=128\npawnstats=0\n");
        ui = UI_SETTINGS; PawnSettingsRowActivate(10);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideGfxState() == 1 && PawnBeatOwner() == PAWN_OWNER_SETTINGS, "MIG(r): the second guide's start does not re-bind - the owner is still the first guide's");
        // MIG(s): the foreign NONE shapes - each asserted
        // foreign in its name: no honest path produces them;
        // the migration writes NONE and the fallback governs.
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=64\npawnstats=0\n");
        Check(PawnBeatOwner() == PAWN_OWNER_NONE, "MIG(s) FOREIGN: state 0 + offer 1 + SUSPENDED migrates to owner NONE");
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=2\npawnstats=0\n");
        Check(PawnBeatOwner() == PAWN_OWNER_NONE, "MIG(s) FOREIGN: state 2 + SUSPENDED migrates to owner NONE");
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=8\npawnreset=0\npawnguide=3\npawnstats=0\n");
        Check(PawnBeatOwner() == PAWN_OWNER_NONE, "MIG(s) FOREIGN: state 3 + SUSPENDED migrates to owner NONE");
        // Schema: a both-new-keys file - no SEPARATION-era
        // migration runs; the separated records load as they
        // stand. (The expansion's Step 3 permutation DOES run on
        // a pawnfmt=2 file - it is the one translation a marker-2
        // file still owes; the full Step 3 chapter below pins it.
        // Here the covered mask is the tell: 341 is bits
        // 0,2,4,6,8 in the OLD stop order, and they land as bits
        // 0,2,4,7,8 - 405. The cursor (3, a player stop) and
        // every other field stand verbatim.)
        WriteAndLoadFile("pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=13\npawnstats=0\npawncovered=341\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 3 && PawnGuideGfxState() == 1 && PawnGuideGfxCursor() == 2 && g_Pawn.covered == 405 && g_Pawn.coveredgfx == 21 && g_Pawn.guideacc == 1,
              "MIG schema: a both-new-keys (pawnfmt=2) file loads separated - no separation migration runs, and the Step 3 permutation translates its covered bits (341 -> 405)");
        // Schema: a marker-less file with ONE stray new key
        // loads down the legacy path; the stray key is ignored.
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=33\npawnstats=0\npawncovered=448\nguideacc=0\npawnguidegfx=999\n");
        Check(PawnGuideGfxState() == 1 && PawnGuideGfxCursor() == 2 && g_Pawn.guidegfx == 9 && g_Pawn.coveredgfx == 7,
              "MIG schema: the stray pawnguidegfx=999 is ignored - the Graphics record is the separation migration's output, not the stray value");
        // Schema case (c): a separated file with guideacc 0
        // loads separated - guideacc 0 is a value, not a
        // missing key; no migration touches it.
        WriteAndLoadFile("pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=0\npawnguidegfx=0\npawncoveredgfx=0\nguideacc=0\n");
        SaveSettings();
        Check(g_Pawn.guideacc == 0 && FileContains("guideacc=0"), "MIG schema (c): the separated file's guideacc 0 stands as loaded");
        // Schema case (d): a separated file round-trips - a
        // load + save reproduces the input, with exactly the
        // Step 3 migration's two marks of passage: the schema
        // marker stands at 3 and the covered bits stand
        // translated (341 -> 405). Every other key is
        // byte-exact, in the writer's order.
        const char* canon = "pawnfmt=3\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=13\npawnstats=0\npawncovered=405\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n";
        WriteAndLoadFile("pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=13\npawnstats=0\npawncovered=341\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n");
        SaveSettings();
        {
            FILE* f = fopen("settings.txt", "r"); string all; char buf[512]; size_t n; while ((n = fread(buf, 1, sizeof buf, f)) > 0) all.append(buf, n); fclose(f);
            // the saved file carries the engine's keys too; the
            // byte-exact claim is over the fourteen pawn keys,
            // in the writer's order
            const char* keys[14] = { "pawnfmt=", "pawnconsent=", "pawnenabled=", "pawndefer=", "pawnlang=", "pawntour=", "pawnbeat=", "pawnreset=", "pawnguide=", "pawnstats=", "pawncovered=", "pawnguidegfx=", "pawncoveredgfx=", "guideacc=" };
            string pawnLines; size_t pos = 0;
            while (pos < all.size()) { size_t eol = all.find('\n', pos); string line = all.substr(pos, eol == string::npos ? string::npos : eol - pos + 1); for (int k = 0; k < 14; k++) if (line.rfind(keys[k], 0) == 0) pawnLines += line; if (eol == string::npos) break; pos = eol + 1; }
            Check(pawnLines == canon, "MIG schema (d): the separated file's fourteen pawn keys round-trip byte-exact apart from the Step 3 migration's own two marks (pawnfmt 2 -> 3, pawncovered 341 -> 405)");
        }
        winW = 700; winH = 700;
    }

    // ---------- Full-game Arabic expansion, Step 3: the stop-order permutation (brief D8) ----------
    {
        // The permutation, pinned exhaustively: old 6->8, 7->9,
        // 8->7, 9->6; stops 0-5 unmoved. The expected mask is
        // computed HERE, from the brief's mapping restated in the
        // test - never by calling the code under test.
        auto permute = [](int mask) {
            static const int kMap[10] = { 0, 1, 2, 3, 4, 5, 8, 9, 7, 6 };
            int out = 0;
            for (int i = 0; i < 10; i++) if (mask & (1 << i)) out |= (1 << kMap[i]);
            return out;
        };
        char buf[512];
        // (a) every one of the 1,024 ten-bit covered masks
        // migrates to its permuted mask on a pawnfmt=2 load.
        bool masksOk = true; int firstBad = -1;
        for (int m = 0; m < 1024; m++) {
            snprintf(buf, sizeof buf, "pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=%d\npawnguidegfx=0\npawncoveredgfx=0\nguideacc=0\n", m);
            WriteAndLoadFile(buf);
            if (g_Pawn.covered != permute(m)) { masksOk = false; firstBad = m; break; }
        }
        Check(masksOk, "STEP3-MIG(a): all 1,024 ten-bit covered masks migrate to the correct new mask (old 6->8, 7->9, 8->7, 9->6)");
        if (!masksOk) printf("  [step3-mig] first bad mask: %d -> %d, expected %d\n", firstBad, g_Pawn.covered, permute(firstBad));
        // (b) the cursor permutes with the bits: a mid-walk
        // record resumes at the same stop it stopped at. Every
        // stop 0-9, In progress; the past-end stands unmoved.
        bool cursorsOk = true;
        for (int c = 0; c <= 10; c++) {
            snprintf(buf, sizeof buf, "pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=%d\npawnstats=0\npawncovered=0\npawnguidegfx=0\npawncoveredgfx=0\nguideacc=0\n", 1 | (c << PAWN_GUIDE_CURSOR_SHIFT));
            WriteAndLoadFile(buf);
            static const int kMap[10] = { 0, 1, 2, 3, 4, 5, 8, 9, 7, 6 };
            int want = c < 10 ? kMap[c] : 10;
            if (PawnGuideCursor() != want || PawnGuideState() != 1) cursorsOk = false;
        }
        Check(cursorsOk, "STEP3-MIG(b): the Settings cursor permutes with the covered bits (0-9 mapped, the past-end 10 unmoved), state untouched");
        // (c) exactly once: the migrated record saves as
        // pawnfmt=3, and a reload of THAT file changes nothing -
        // a second migration would move the bits again (405's
        // bits 7,8 would trade places a second time).
        WriteAndLoadFile("pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=13\npawnstats=0\npawncovered=341\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n");
        Check(g_Pawn.covered == 405 && PawnGuideCursor() == 3, "STEP3-MIG(c): the fmt=2 record migrates on load (covered 405, cursor 3)");
        SaveSettings();
        Check(FileContains("pawnfmt=3") && FileContains("pawncovered=405"), "STEP3-MIG(c): the next save writes the migrated record at pawnfmt=3");
        g_Pawn = PawnState(); PawnRuntimeClear(); LoadSettings();
        Check(g_Pawn.covered == 405 && PawnGuideCursor() == 3 && PawnGuideGfxCursor() == 2 && g_Pawn.coveredgfx == 21, "STEP3-MIG(c): a second load changes nothing - the migration ran exactly once");
        // (d) a pawnfmt=3 file loads verbatim: no permutation.
        WriteAndLoadFile("pawnfmt=3\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=13\npawnstats=0\npawncovered=341\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n");
        Check(g_Pawn.covered == 341 && PawnGuideCursor() == 3, "STEP3-MIG(d): a pawnfmt=3 file loads verbatim - its bits already speak the new order");
        // (e) a future marker (>= 3) also loads verbatim.
        WriteAndLoadFile("pawnfmt=99\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=13\npawnstats=0\npawncovered=341\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n");
        Check(g_Pawn.covered == 341 && PawnGuideCursor() == 3, "STEP3-MIG(e): a marker beyond 3 loads verbatim - only exactly-2 files permute");
        // (f) the missing-marker route: a legacy (unified) file
        // reaches the new order too - the separation migration's
        // output is permuted on the same load. Unified cursor 11
        // is the old Reset stop; unified covered bit 11 is its
        // bit; unified bit 6 is the Graphics guide's G0.
        WriteAndLoadFile("pawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=45\npawnstats=0\npawncovered=2112\nguideacc=0\npawnguidegfx=999\n");
        Check(PawnGuideCursor() == 8 && g_Pawn.covered == 256 && g_Pawn.coveredgfx == 1 && PawnGuideGfxState() == 0,
              "STEP3-MIG(f): a marker-less legacy file's reconstructed record is permuted too (unified Reset stop -> S8, its bit -> bit 8; the Graphics side is the separation's own output, unmoved)");
        // (g) malformed markers: an unparseable pawnfmt is no
        // marker at all - the file takes the legacy path (its
        // separated-shape keys are read as a unified record,
        // exactly as a stray-key file is); an empty value the
        // same. Neither crashes nor permutes twice.
        WriteAndLoadFile("pawnfmt=abc\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=13\npawnstats=0\npawncovered=341\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 3 && g_Pawn.covered == 21 && g_Pawn.coveredgfx == 5,
              "STEP3-MIG(g): pawnfmt=abc is no marker - the legacy path reads the record as unified (Settings bits 0,2,4; Graphics bits 0,2), and the permutation finds only player stops to move");
        WriteAndLoadFile("pawnfmt=\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=1\npawntour=0\npawnbeat=0\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=0\npawnguidegfx=0\npawncoveredgfx=0\nguideacc=0\n");
        Check(g_Pawn.lang == 1 && g_Pawn.covered == 0, "STEP3-MIG(g): an empty pawnfmt value is no marker either - the file loads, the language stands");
        // (h) unrelated settings and the persisted language
        // survive a fmt=2 migration untouched - only the two
        // stop-index fields move. covered 682 is bits 1,3,5,7,9:
        // 7->9 and 9->6 give bits 1,3,5,6,9 = 618.
        WriteAndLoadFile("pawnfmt=2\npawnconsent=1\npawnenabled=0\npawndefer=1\npawnlang=1\npawntour=1\npawnbeat=13\npawnreset=0\npawnguide=13\npawnstats=11\npawncovered=682\npawnguidegfx=9\npawncoveredgfx=21\nguideacc=1\n");
        Check(g_Pawn.covered == 618 && g_Pawn.lang == 1 && g_Pawn.consent == 1 && g_Pawn.enabled == 0 && g_Pawn.defer == 1 && g_Pawn.tour == 1 && g_Pawn.beat == 13 && g_Pawn.stats == 11 && g_Pawn.guideacc == 1 && g_Pawn.guidegfx == 9 && g_Pawn.coveredgfx == 21,
              "STEP3-MIG(h): migration moves only the covered bits and the cursor - language, consent, toggle, tour, beat, stats, disposition and the whole Graphics side stand exactly as loaded");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.4 §12: OFF - the offer routes (§5) ----------
    {
        // OFF(a): the Graphics-first route end to end - offer
        // unanswered -> Later -> the Graphics row starts the
        // Graphics guide; across the Start, the Settings guide's
        // guide-owned fields and runtime are UNCHANGED (the only
        // write in the whole route is the Later answer's
        // resolution of the shared offer field, bits 6-7).
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0, "OFF(a): setup - the offer is up on Settings");
        Check(ClickChip(7), "OFF(a): Later is answered");
        Check(PawnGuideOffer() == 2 && PawnGuideState() == 0, "OFF(a): Later resolves the offer and starts nothing");
        ui = UI_GRAPHICS;
        int recOwned = g_Pawn.guide & ~(3 << PAWN_GUIDE_OFFER_SHIFT); // the guide-owned bits of the Settings record
        int covS = g_Pawn.covered;
        int showS = g_GuideRtS.show; bool suspS = g_GuideRtS.suspended;
        graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideGfxState() == 1, "OFF(a): the Graphics row starts the Graphics guide");
        Check((g_Pawn.guide & ~(3 << PAWN_GUIDE_OFFER_SHIFT)) == recOwned && g_Pawn.covered == covS && g_GuideRtS.show == showS && g_GuideRtS.suspended == suspS,
              "OFF(a): across the Graphics Start, the Settings guide's state, cursor, flags, covered and runtime are unchanged");
        // OFF(b): Now starts the Settings guide in the answer's
        // own transaction.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(ClickChip(6), "OFF(b): Now is answered");
        Check(PawnGuideState() == 1 && PawnGuideCursor() == 0, "OFF(b): the Settings guide stands In Progress at stop 0 in the answer's own transaction - no tick intervenes");
        winW = 700; winH = 700;
    }
    {
        // OFF(c): the Graphics crossroads with the offer
        // UNANSWERED (section 7.2 route (b)): "guide here"
        // parks PENDING, starts nothing, speaks the _offer
        // acknowledgement; then (i) Now on Settings starts the
        // Settings guide and binds SETTINGS; (ii) in a fresh
        // world, Later + the Graphics row Start binds GRAPHICS.
        TourFixture(1);
        winW = 1920; winH = 1080; // the question + chips do not fit Graphics at 700x700 (the T6 chapter documents the fit gate's deferral there)
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(500);
        ui = UI_GRAPHICS; Tick(1000); Tick(1200); // family ENTRY with the tour running
        Check(ClickChip(9), "OFF(c): setup - Guide me here is answered on Graphics");
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_PENDING && PawnGuideState() == 0 && PawnGuideGfxState() == 0,
              "OFF(c): the unresolved answer parks PENDING and starts nothing");
        Tick(1400);
        Check(strcmp(DlgId(), "crossroads_to_guide_gfx_offer") == 0, "OFF(c): the _offer acknowledgement speaks");
        DismissViaClicks();
        Tick(1500); // the dismissal processed at home before the hop
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1600);
        Check(strcmp(DlgId(), "guide_offer") == 0, "OFF(c)(i): the offer presents on Settings");
        DrawOnce(); ClickBubble();
        Check(ClickChip(6), "OFF(c)(i): Now is answered");
        Check(PawnGuideState() == 1 && PawnBeatOwner() == PAWN_OWNER_SETTINGS, "OFF(c)(i): Now starts the Settings guide and binds SETTINGS");
        // (ii)
        TourFixture(1);
        winW = 1920; winH = 1080;
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(500);
        ui = UI_GRAPHICS; Tick(1000); Tick(1200); // family ENTRY with the tour running
        Check(ClickChip(9), "OFF(c)(ii): setup - Guide me here is answered on Graphics");
        Tick(1400); DismissViaClicks();
        Tick(1500); // the dismissal processed at home before the hop
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1600);
        DrawOnce(); ClickBubble();
        Check(ClickChip(7), "OFF(c)(ii): Later is answered on Settings");
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideGfxState() == 1 && PawnBeatOwner() == PAWN_OWNER_GRAPHICS, "OFF(c)(ii): Later + the Graphics row Start starts the Graphics guide and binds GRAPHICS");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.4 §12: REC - the recommendations (§9) ----------
    {
        // REC(a): finish the Settings guide with the Graphics
        // guide unvisited - the recommendation is spoken in the
        // closing sequence and its dismissal lands the completion.
        GuideFixture(13); // S7 - a two-line stop (guide_offswitch, then the ask)
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        DismissViaClicks(); Tick(1200);
        Check(strcmp(DlgId(), "walk_guider_ask") == 0, "REC(a): setup - the offswitch stop's second line");
        DismissViaClicks(); Tick(1400);
        Check(strcmp(DlgId(), "walk_reset") == 0, "REC(a) Step 3B: the Reset and tour stops stand between the ask and the closing sequence");
        DismissViaClicks(); Tick(1600); // the Reset line: S8 completes
        DismissViaClicks(); Tick(1800); // the tour line: the mark lands at its dismissal
        Check(strcmp(DlgId(), "guide_done") == 0, "REC(a): the done line speaks first in the closing sequence");
        DismissViaClicks(); Tick(7800);
        Check(strcmp(DlgId(), "joke_complaints") == 0, "REC(a): the closing joke follows the done line");
        DismissViaClicks(); Tick(8000);
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0 && PawnGuideState() == 1,
              "REC(a): the recommendation is the closing sequence's LAST beat, and the completion has NOT landed while it stands");
        DismissViaClicks(); Tick(8200);
        Check(PawnGuideState() == 2, "REC(a): the recommendation's dismissal lands the completion");
        // REC(b): the Graphics guide already visited - not
        // spoken; the completion lands directly. Two visited
        // shapes: In Progress, and state 0 with covered standing.
        GuideFixture(13);
        PawnGuideGfxWrite(1, 0, false); SaveSettings();
        ui = UI_SETTINGS; Tick(1000);
        DismissViaClicks(); Tick(1200); // the ask
        DismissViaClicks(); Tick(1400); // the Reset stop's line
        DismissViaClicks(); Tick(1600); // the tour stop's line
        DismissViaClicks(); Tick(1800); // its dismissal lands the mark - guide_done behind it
        DismissViaClicks(); Tick(7800); // the closing joke
        Check(strcmp(DlgId(), "joke_complaints") == 0, "REC(b): setup - the closing joke stands");
        DismissViaClicks(); Tick(8000);
        Check(PawnGuideState() == 2 && strcmp(DlgId(), "guide_recommend_gfx") != 0,
              "REC(b): with the Graphics guide In Progress (visited), no recommendation - the completion lands directly");
        GuideFixture(13);
        g_Pawn.coveredgfx = 1; SaveSettings(); // state 0, covered standing - visited by the migration's shape (section 9, D4)
        ui = UI_SETTINGS; Tick(1000);
        DismissViaClicks(); Tick(1200);
        DismissViaClicks(); Tick(1400);
        DismissViaClicks(); Tick(1600);
        DismissViaClicks(); Tick(1800);
        DismissViaClicks(); Tick(7800);
        DismissViaClicks(); Tick(8000);
        Check(PawnGuideState() == 2 && strcmp(DlgId(), "guide_recommend_gfx") != 0,
              "REC(b): with Graphics covered standing (visited), no recommendation either");
        // REC(c)/(d): the mirrors at the Graphics close.
        GuideFixtureGfx(4); // G4
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // the budget joke spent in this record's past (the sibling idiom) - else it preempts G4's line, being owed since G0
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        graphicsSel = 2; GraphicsAdjust(1); // G4's own change (a TRY stop advances on it)
        DismissViaClicks(); Tick(1200); Tick(1400);
        Check(strcmp(DlgId(), "guide_done_gfx") == 0, "REC(c): the Graphics done line speaks first");
        DismissViaClicks(); Tick(1600);
        Check(strcmp(DlgId(), "guide_recommend_settings") == 0 && PawnGuideGfxState() == 1,
              "REC(c): the Settings recommendation follows the Graphics close, the completion not yet landed");
        DismissViaClicks(); Tick(1800);
        Check(PawnGuideGfxState() == 2, "REC(c): its dismissal lands the Graphics completion");
        GuideFixtureGfx(4);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as above
        PawnGuideWrite(2, 9, false); SaveSettings(); // the Settings guide Completed - visited
        ui = UI_GRAPHICS; Tick(1000);
        graphicsSel = 2; GraphicsAdjust(1); // G4's own change
        DrawOnce(); DismissViaClicks(); Tick(1200); Tick(1400);
        Check(strcmp(DlgId(), "guide_done_gfx") == 0, "REC(d): setup - the Graphics done line stands");
        DismissViaClicks(); Tick(1600);
        Check(PawnGuideGfxState() == 2 && strcmp(DlgId(), "guide_recommend_settings") != 0,
              "REC(d): with the Settings guide visited, the Graphics close lands directly, no recommendation");
        // REC(e): the recommendation writes nothing to the
        // other guide - record and covered byte-identical
        // before and after (a non-trivial unvisited shape:
        // state 0, covered 0, a joke flag standing).
        GuideFixture(13);
        g_Pawn.guidegfx = PAWN_GUIDE_FLAG_JOKE_BUDGET; SaveSettings();
        int recG = g_Pawn.guidegfx, covG = g_Pawn.coveredgfx;
        ui = UI_SETTINGS; Tick(1000);
        DismissViaClicks(); Tick(1200); // the ask
        DismissViaClicks(); Tick(1400); // the Reset stop's line
        DismissViaClicks(); Tick(1600); // the tour stop's line
        DismissViaClicks(); Tick(1800); // its dismissal lands the mark - guide_done behind it
        DismissViaClicks(); Tick(7800); // the closing joke
        DismissViaClicks(); Tick(8000); // the joke dismissed - the recommendation is the last beat
        Check(strcmp(DlgId(), "guide_recommend_gfx") == 0, "REC(e): setup - the recommendation stands");
        DismissViaClicks(); Tick(8200);
        Check(PawnGuideState() == 2 && g_Pawn.guidegfx == recG && g_Pawn.coveredgfx == covG,
              "REC(e): the other guide's record and covered are byte-identical after the recommendation and the completion it gated");
        winW = 700; winH = 700;
    }
    {
        // REC(f) (fix round, review P2-1): at a layout where the
        // done line fits but the recommendation does not (400x700
        // - measured: the recommendation fits only from 460
        // wide), the done line is delivered fresh ONCE. Its
        // dismissal, with the recommendation still owed and
        // unfit, restores it FINISHED instead of re-typing it;
        // once the layout fits, the recommendation presents and
        // its dismissal completes the guide.
        GuideFixtureGfx(4); // G4
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent, as in REC(c)
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000); // G4 presents at a supported size
        winW = 639; // 3B-scale below floor: done+recommendation both defer (the old done-fits/recommend-unfit band is gone under width-aware scale)
        graphicsSel = 2; GraphicsAdjust(1); // G4's own change (a TRY stop advances on it)
        DismissViaClicks(); Tick(1200); Tick(1400);
        Check(!g_Dlg.active, "REC(f): below floor the done line defers - nothing presents unreadable");
        Check(PawnGuideGfxState() == 1, "REC(f): the guide stands In Progress - done+recommendation remain owed");
        winW = 700; winH = 700; Tick(1600); Tick(1800);
        Check(strcmp(DlgId(), "guide_done_gfx") == 0, "REC(f): at a supported size the owed done line presents");
        DismissViaClicks(); Tick(2000); Tick(2200);
        Check(strcmp(DlgId(), "guide_recommend_settings") == 0, "REC(f): its dismissal presents the owed recommendation");
        DismissViaClicks(); Tick(2400);
        Check(PawnGuideGfxState() == 2, "REC(f): its dismissal lands the completion");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.4 §12: STA - the status mechanism (§10) ----------
    {
        // The transient lifecycle, through the seam every site
        // uses: posted, visible before 6000 ms, gone after,
        // gone on page change - including a Main <-> New Game
        // sub-page change - and not resurrected by a return.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnStatusPost(POST_MUSIC_NO_RESPONSE);
        Check(StatusIs("music output did not respond"), "STA: a posted transient stands");
        Tick(1000 + 5999);
        Check(StatusIs("music output did not respond"), "STA: still visible before 6000 ms");
        Tick(1000 + 6001);
        Check(StatusIs(""), "STA: gone after 6000 ms - the lifetime is the stamp's, not a page's policing");
        PawnStatusPost(POST_MUSIC_NO_RESPONSE);
        ui = UI_GRAPHICS; Tick(7100);
        Check(StatusIs(""), "STA: gone on a page change");
        ui = UI_SETTINGS; Tick(7200);
        Check(StatusIs(""), "STA: a return inside its clock does NOT resurrect it (the generation moved on)");
        PawnStatusPost(POST_MUSIC_NO_RESPONSE);
        Check(StatusIs("music output did not respond"), "STA: a fresh post after the return stands");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(7300);
        PawnStatusPost(POST_MUSIC_NO_RESPONSE);
        Check(StatusIs("music output did not respond"), "STA: a post on the Main sub-page stands");
        menuPage = MenuPage::NewGame; Tick(7400);
        Check(StatusIs(""), "STA: gone on a Main -> New Game sub-page change (the generation keys on the sub-page too)");
        menuPage = MenuPage::Main;
        // The dismiss cases (section 10.1c), at the seam the
        // sites call: an unconditional dismiss takes a standing
        // transient at once, same page, clock unexpired; a
        // dismiss-if-own leaves another site's note standing.
        ui = UI_SETTINGS; Tick(7500);
        PawnStatusPost(POST_TRACK_UNREADABLE);
        PawnStatusDismissIfPost(POST_MUSIC_OUTPUT_STUCK);
        Check(StatusIs("that track could not be read"), "STA dismiss: dismiss-if-own (a different identity) leaves another site's note standing");
        PawnStatusDismissIfPost(POST_TRACK_UNREADABLE);
        Check(StatusIs(""), "STA dismiss: dismiss-if-own takes its own note");
        PawnStatusPost(POST_TRACK_UNREADABLE);
        PawnStatusDismiss();
        Check(StatusIs(""), "STA dismiss: an unconditional dismiss takes the note at once, clock unexpired");
        winW = 700; winH = 700;
    }
    {
        // Step 2 (D2): the chip labels come from the string table
        // in the requested language - English byte-identical to
        // the pre-Step-2 literals, Arabic shaped for the draw.
        const char* labels[2]; int chipIds[2]; bool en[2];
        Check(PawnChipDefsFor(PCHIPS_LANGUAGE, 0, labels, chipIds, en) == 2 && string(labels[0]) == "English" && string(labels[1]) == "Arabic", "chips: language set in English");
        Check(PawnChipDefsFor(PCHIPS_DEFER, 0, labels, chipIds, en) == 2 && string(labels[0]) == "Now" && string(labels[1]) == "Later", "chips: defer set in English");
        Check(PawnChipDefsFor(PCHIPS_OFFER, 0, labels, chipIds, en) == 2 && string(labels[0]) == "Now" && string(labels[1]) == "Later", "chips: offer set in English");
        Check(PawnChipDefsFor(PCHIPS_OPTIN, 0, labels, chipIds, en) == 2 && string(labels[0]) == "Yes" && string(labels[1]) == "No", "chips: opt-in set in English (D2 flips Yes/No)");
        Check(PawnChipDefsFor(PCHIPS_CROSSROADS, 0, labels, chipIds, en) == 2 && string(labels[0]) == "Finish the tour first" && string(labels[1]) == "Guide me here", "chips: crossroads set in English");
        Check(PawnChipDefsFor(PCHIPS_OPTIN, 1, labels, chipIds, en) == 2 && string(labels[0]) == PawnShapeVisual("نعم") && string(labels[1]) == PawnShapeVisual("لا"), "chips: opt-in set in Arabic, shaped");
        Check(PawnChipDefsFor(PCHIPS_LANGUAGE, 1, labels, chipIds, en) == 2 && string(labels[0]) == PawnShapeVisual("الإنجليزية") && string(labels[1]) == PawnShapeVisual("العربية"), "chips: language set in Arabic, shaped");
        Check(PawnChipDefsFor(PCHIPS_CROSSROADS, 1, labels, chipIds, en) == 2 && string(labels[0]) == PawnShapeVisual("أنهِ الجولة أولًا") && string(labels[1]) == PawnShapeVisual("أرشدني هنا"), "chips: crossroads set in Arabic, shaped");
        Check(PawnChipDefsFor(PCHIPS_DEFER, 1, labels, chipIds, en) == 2 && string(labels[0]) == PawnShapeVisual("الآن") && string(labels[1]) == PawnShapeVisual("لاحقًا"), "chips: defer set in Arabic, shaped");
    }
    {
        // Priority: the reset arm's derived text outranks the
        // parked condition; a transient posted under a standing
        // condition surfaces only after the condition ends, if
        // its clock has life left.
        // v1.98.5 re-drive: the arm can no longer be set by a
        // press beside a running guide (the lock intercepts
        // it), so the arm is set first, on the answered record,
        // and the parked-guide state is constructed inside its
        // window - the priority claim itself is unchanged.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT); // the offer answered, no guide yet
        SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowActivate(8); // the reset arm - a state write only under section 10
        Check(g_ResetConfirmUntilMs > 0, "STA priority: setup - the arm stands (set before the guide, inside its window)");
        PawnGuideWrite(1, 2, true);
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        Check(StatusIs("reset the Guider? activate again to confirm"), "STA priority: the arm's derived text outranks the parked condition");
        Tick(1000 + 4500); // the arm's window lapses (4000 ms) - the tick's state lapse clears it
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STA priority: once the arm lapses, the condition shows again");
        PawnStatusPost(POST_MUSIC_SWITCH_STOPPED);
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STA priority: a transient posted under a standing condition does not displace it");
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "STA priority: the parking guide completes - the condition ends");
        Check(StatusIs("switch failed - music stopped"), "STA priority: the transient surfaces after the condition ends, its clock still alive");
        Tick(1000 + 4500 + 6100);
        Check(StatusIs(""), "STA priority: and it dies on its own clock");
        winW = 700; winH = 700;
    }
    {
        // STA-OWN-S(a)/(b): the owner cases, Settings edition,
        // both closing orders.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STA-OWN-S(a): both running, owner SETTINGS - (i-S) draws, naming Settings");
        ui = UI_GRAPHICS; EndGuideDirectG(); // end the non-parking guide first (v1.98.5: driven directly - its row's End is locked while it runs)
        ui = UI_SETTINGS; Tick(1200);
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_SETTINGS && StatusIs("the tour is parked for the Settings guide - finish that guide first"),
              "STA-OWN-S(a): after the non-parking ending, SUSPENDED and the owner stand and (i-S) still draws");
        ui = UI_SETTINGS; EndGuideDirectS(); // end the parking guide
        PawnStatusDismiss(); // the Start transients are not the claim - the CONDITION's death is
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnStatusView()[0] == 0,
              "STA-OWN-S(a): the parking ending clears the condition outright - the footer is simply empty, the condition is gone");
        // (b): the parking guide ends FIRST.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STA-OWN-S(b): (i-S) draws");
        EndGuideDirectS(); // end the parking guide first (v1.98.5: driven directly)
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE && StatusIs("the tour is paused - it resumes when no guide is in progress"),
              "STA-OWN-S(b): the parking ending releases - owner NONE, Graphics still running - and the residual (ii) draws and holds");
        ui = UI_GRAPHICS; EndGuideDirectG();
        ui = UI_SETTINGS; Tick(1600);
        PawnStatusDismiss(); // as in (a): the claim is the condition's death, not the transient store
        Check(PawnStatusView()[0] == 0, "STA-OWN-S(b): the last ending leaves the footer empty - the condition is gone and no transient replaces it");
        // STA-OWN-G(a)/(b): the mirror pair under owner GRAPHICS.
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_GRAPHICS); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; Tick(1000);
        Check(StatusIs("the tour is parked for the Graphics guide - finish that guide first"), "STA-OWN-G(a): both running, owner GRAPHICS - (i-G) draws, naming Graphics");
        ui = UI_SETTINGS; EndGuideDirectS(); // end the non-parking guide first (v1.98.5: driven directly)
        ui = UI_GRAPHICS; Tick(1200);
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_GRAPHICS && StatusIs("the tour is parked for the Graphics guide - finish that guide first"),
              "STA-OWN-G(a): after the non-parking ending, the park stands and (i-G) still draws");
        ui = UI_GRAPHICS; EndGuideDirectG();
        PawnStatusDismiss(); // as in the Settings edition: the claim is the condition's death
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnStatusView()[0] == 0, "STA-OWN-G(a): the parking ending clears the condition outright - the footer is simply empty");
        GuideFixture(2);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_GRAPHICS); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; EndGuideDirectG(); // end the parking guide first (v1.98.5: driven directly)
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE && StatusIs("the tour is paused - it resumes when no guide is in progress"),
              "STA-OWN-G(b): the parking ending releases - the residual (ii) draws while the Settings guide runs on");
        winW = 700; winH = 700;
    }
    {
        // The PENDING-after-Later case (section 10.1b (iii-b))
        // and the NONE-fallback case ((iv)).
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_PENDING); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(StatusIs("the tour is paused - it waits on the Guider's question on the Settings page"), "STA PENDING: the unanswered park draws (iii-a)");
        Check(strcmp(DlgId(), "guide_offer") == 0 && ClickChip(7), "STA PENDING: Later is answered through the offer itself");
        Check(PawnBeatOwner() == PAWN_OWNER_PENDING && StatusIs("the tour is paused - it waits on you to start a guide from its own row"),
              "STA PENDING-after-Later: the text changes to (iii-b) while the owner REMAINS PENDING and no guide runs");
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnBeatOwner() == PAWN_OWNER_GRAPHICS && StatusIs("the tour is parked for the Graphics guide - finish that guide first"),
              "STA PENDING-after-Later: the Graphics row Start binds GRAPHICS and (i-G) takes over");
        // The NONE fallback's drawn text.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_NONE); SaveSettings();
        ui = UI_SETTINGS;
        Check(StatusIs("the tour is paused - it resumes once a guide has been started and finished"),
              "STA NONE: a constructed NONE-owned suspension with no guide running draws the generic (iv)");
        winW = 700; winH = 700;
    }
    {
        // STA-NONE-S: the defensive sequence (section 12) -
        // (1) construct NONE + SUSPENDED + no guide In Progress,
        // offer UNANSWERED; (2) resolve via Later - the owner
        // stays NONE, SUSPENDED stands; (3) start the SETTINGS
        // guide from its row - it starts normally, the owner
        // REMAINS NONE, (ii) draws, not (iv); (4) complete it -
        // the fallback releases.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_NONE); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        Check(strcmp(DlgId(), "guide_offer") == 0 && ClickChip(7), "STA-NONE-S: step 2 - the offer resolves through the normal Later route");
        Check(PawnBeatOwner() == PAWN_OWNER_NONE && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED),
              "STA-NONE-S: the resolution leaves the owner NONE and SUSPENDED standing - resolving the offer neither binds nor releases a NONE-owned suspension");
        PawnSettingsRowActivate(10);
        Check(PawnGuideState() == 1 && PawnBeatOwner() == PAWN_OWNER_NONE && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && StatusIs("the tour is paused - it resumes when no guide is in progress"),
              "STA-NONE-S: step 3 - the guide starts normally under the fallback state, and the helper selects the residual (ii), not (iv)");
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "STA-NONE-S: step 4 - the completion lands");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE, "STA-NONE-S: the fallback releases at the completion");
        // STA-NONE-S-End: step (4) closed by ENDING instead.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_NONE); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        PawnSettingsRowActivate(10);
        EndGuideDirectS(); // v1.98.5: driven directly - the row's End is locked while the guide runs
        Check(PawnGuideState() == 3 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE,
              "STA-NONE-S-End: the ending releases the NONE-owned suspension identically");
        // STA-NONE-G: the mirror, completed.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_NONE); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnGuideGfxState() == 1 && PawnBeatOwner() == PAWN_OWNER_NONE && StatusIs("the tour is paused - it resumes when no guide is in progress"),
              "STA-NONE-G: the Graphics guide starts normally under the fallback state - (ii) drawn");
        Check(PawnGuideComplete(kGuideG, g_GuideRtG) && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "STA-NONE-G: its completion releases the fallback suspension");
        // STA-NONE-G-End: the mirror, ended.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_NONE); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        EndGuideDirectG(); // v1.98.5: driven directly - the row's End is locked while the guide runs
        Check(PawnGuideGfxState() == 3 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE,
              "STA-NONE-G-End: the Graphics ending releases identically");
        // The both-started variant: from the fallback state,
        // start BOTH guides - owner still NONE, (ii) drawn; the
        // FIRST to close releases, the other running on.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_NONE); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; PawnSettingsRowActivate(10);
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate();
        Check(PawnBeatOwner() == PAWN_OWNER_NONE && StatusIs("the tour is paused - it resumes when no guide is in progress"),
              "STA-NONE both-started: owner still NONE with both guides running - (ii) drawn");
        Check(PawnGuideComplete(kGuideS, g_GuideRtS), "STA-NONE both-started: the first completion lands");
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnGuideGfxState() == 1 && StatusIs("the tour is paused - it resumes when no guide is in progress"),
              "STA-NONE both-started: the FIRST closing releases the suspension; the other guide runs on under row 15's (ii) until it too stops");
        winW = 700; winH = 700;
    }
    {
        // The foreign-fallback rows and the foreign
        // transitions (section 10.1b, v11) - DEFENSIVE,
        // constructed records; the selected text asserted at
        // every step.
        // Foreign rows: a SETTINGS-owned suspension with only
        // the Graphics guide running draws (iv-S), never (i-S),
        // (ii) or (iv); with no guide running it draws (iv-S),
        // never (i-S). The Graphics mirrors draw (iv-G).
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        PawnGuideGfxWrite(1, 0, false);
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        ui = UI_SETTINGS;
        Check(StatusIs("the tour is parked for the Settings guide - start that guide and finish it"), "STA foreign row 3: SETTINGS-owned, only Graphics running - (iv-S) draws");
        PawnGuideGfxWrite(3, 0, false);
        Check(StatusIs("the tour is parked for the Settings guide - start that guide and finish it"), "STA foreign row 4: SETTINGS-owned, no guide running - (iv-S) still draws, never (i-S)");
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        PawnGuideWrite(1, 0, false);
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_GRAPHICS); SaveSettings();
        Check(StatusIs("the tour is parked for the Graphics guide - start that guide and finish it"), "STA foreign row 7: GRAPHICS-owned, only Settings running - (iv-G) draws");
        PawnGuideWrite(3, 0, false);
        Check(StatusIs("the tour is parked for the Graphics guide - start that guide and finish it"), "STA foreign row 8: GRAPHICS-owned, no guide running - (iv-G) still draws");
        // A PENDING record with the offer at 1 and no guide
        // running draws (iii-b), not (iii-a); with a guide
        // running it draws (iv-P), not (ii) or (iv).
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (1 << PAWN_GUIDE_OFFER_SHIFT); // offer 1 (Now) - resolved
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_PENDING); SaveSettings();
        Check(StatusIs("the tour is paused - it waits on you to start a guide from its own row"), "STA foreign row 11: PENDING + offer 1 + no guide running - (iii-b), not (iii-a)");
        PawnGuideWrite(1, 0, false);
        Check(StatusIs("the tour is paused - the running guide has not taken it over; when it stops, start a guide from its own row - if his question is still unanswered, answer it first"),
              "STA foreign row 12: PENDING + a guide running - (iv-P), not (ii) or (iv)");
        winW = 700; winH = 700;
    }
    {
        // STA-F3->4: construct row 3 -> (iv-S); close the
        // Graphics guide -> row 4, (iv-S) holds; start the
        // Settings guide -> rows 1/2, (i-S); close it -> Release.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        PawnGuideGfxWrite(1, 0, false);
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_SETTINGS); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS;
        Check(StatusIs("the tour is parked for the Settings guide - start that guide and finish it"), "STA-F3->4: row 3 - (iv-S) draws");
        EndGuideDirectG(); // close the Graphics guide (v1.98.5: driven directly - its row's End is locked while it runs)
        ui = UI_SETTINGS;
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_SETTINGS && StatusIs("the tour is parked for the Settings guide - start that guide and finish it"),
              "STA-F3->4: row 4 - SUSPENDED and the owner stand, (iv-S) holds across the transition");
        PawnSettingsRowActivate(10); // start the Settings guide
        Check(StatusIs("the tour is parked for the Settings guide - finish that guide first"), "STA-F3->4: rows 1/2 - (i-S) draws once its guide runs");
        EndGuideDirectS(); // close it (v1.98.5: driven directly)
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE, "STA-F3->4: the closing Releases - the condition clears");
        // STA-F7->8: the mirror under owner GRAPHICS.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        g_Pawn.tour = 1;
        PawnGuideWrite(1, 0, false);
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_GRAPHICS); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        Check(StatusIs("the tour is parked for the Graphics guide - start that guide and finish it"), "STA-F7->8: row 7 - (iv-G) draws");
        EndGuideDirectS(); // close the Settings guide (v1.98.5: driven directly)
        ui = UI_GRAPHICS;
        Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_GRAPHICS && StatusIs("the tour is parked for the Graphics guide - start that guide and finish it"),
              "STA-F7->8: row 8 - (iv-G) holds across the transition");
        graphicsSel = 18; GraphicsActivate(); // start the Graphics guide
        Check(StatusIs("the tour is parked for the Graphics guide - finish that guide first"), "STA-F7->8: rows 5/6 - (i-G) draws once its guide runs");
        EndGuideDirectG(); // close it (v1.98.5: driven directly)
        Check(!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_NONE, "STA-F7->8: the closing Releases");
        // STA-F12: row 12 at each offer class - (iv-P) while a
        // guide runs; closing it falls to rows 9/10/11 by offer.
        for (int offerClass = 0; offerClass < 3; offerClass++) {
            ResetPawnWorld();
            g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
            int offerVal = offerClass == 0 ? 0 : (offerClass == 1 ? 2 : 1);
            g_Pawn.guide = (offerVal << PAWN_GUIDE_OFFER_SHIFT) | 1; // a guide In Progress (Settings)
            g_Pawn.tour = 1;
            g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_PENDING); SaveSettings();
            ui = UI_SETTINGS;
            Check(StatusIs("the tour is paused - the running guide has not taken it over; when it stops, start a guide from its own row - if his question is still unanswered, answer it first"),
                  offerClass == 0 ? "STA-F12: row 12 at offer 0 - (iv-P) draws" : (offerClass == 1 ? "STA-F12: row 12 at offer 2 - (iv-P) draws" : "STA-F12: row 12 at offer 1 - (iv-P) draws"));
            Check(PawnGuideComplete(kGuideS, g_GuideRtS), "STA-F12: the running guide closes (the completion transaction - the row's own End is offer-gated, and at offer 0 this constructed state is foreign by construction)");
            Check(PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_PENDING, "STA-F12: the park survives the foreign guide's closing (a PENDING park releases only at a Bind)");
            Check(StatusIs(offerClass == 0 ? "the tour is paused - it waits on the Guider's question on the Settings page" : "the tour is paused - it waits on you to start a guide from its own row"),
                  offerClass == 0 ? "STA-F12: closed at offer 0 - row 9, (iii-a) draws" : (offerClass == 1 ? "STA-F12: closed at offer 2 - row 10, (iii-b) draws" : "STA-F12: closed at offer 1 - row 11, (iii-b) draws"));
        }
        // STA-F12+ (fix round, review P2-3): STA-F12's offer-0
        // foreign state, run through the actual service flow -
        // once the guide closes, the (iii-a) status's promised
        // question must actually appear on Settings, and both
        // answers must behave (the Bind, and the row start).
        for (int answer = 0; answer < 2; answer++) {
            ResetPawnWorld();
            g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
            g_Pawn.guide = 1; // offer 0 with a guide In Progress (Settings) - STA-F12's foreign construction
            g_Pawn.tour = 1;
            g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_PENDING); SaveSettings();
            winW = 700; winH = 700;
            ui = UI_SETTINGS;
            Check(PawnGuideComplete(kGuideS, g_GuideRtS), answer == 0 ? "STA-F12+ (Now): the foreign guide closes" : "STA-F12+ (Later): the foreign guide closes");
            Tick(2000); Tick(2040);
            Check(strcmp(DlgId(), "guide_offer") == 0, answer == 0 ? "STA-F12+ (Now): the owed question appears on Settings once the guide has closed" : "STA-F12+ (Later): the owed question appears on Settings once the guide has closed");
            if (answer == 0) {
                Check(ClickChip(6), "STA-F12+ (Now): the question is answerable");
                Check(PawnGuideState() == 1 && PawnGuideOffer() == 1, "STA-F12+ (Now): the guide starts at the answer");
                Check(PawnBeatOwner() == PAWN_OWNER_SETTINGS, "STA-F12+ (Now): the start Binds - the Settings guide takes over the PENDING park");
                PawnGuideStopPresentation();
            } else {
                Check(ClickChip(7), "STA-F12+ (Later): the question is answerable");
                Check(PawnGuideOffer() == 2 && PawnGuideState() == 2, "STA-F12+ (Later): the answer records; the closed guide stays closed");
                Tick(2200);
                Check(strcmp(DlgId(), "guide_later") == 0, "STA-F12+ (Later): his acknowledgement follows");
                DismissAndAdvance(2400);
                PawnSettingsRowActivate(10); // the guide row, unblocked now the offer is resolved
                Check(PawnGuideState() == 1 && PawnBeatOwner() == PAWN_OWNER_SETTINGS, "STA-F12+ (Later): the guide row starts the guide, and the start Binds");
                PawnGuideStopPresentation();
            }
        }
        // STA-F12+ (Ended): the same foreign trap with the guide
        // ENDED (state 3) instead of Completed - the fix's gate
        // is the single "not In Progress" predicate, and this
        // run proves the Ended arm of it end to end.
        {
            ResetPawnWorld();
            g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
            g_Pawn.guide = 1; // offer 0 with a guide In Progress (Settings)
            g_Pawn.tour = 1;
            g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_PENDING); SaveSettings();
            PawnGuideWrite(3, 0, false); SaveSettings(); // the guide stands Ended, its question never answered (foreign by construction - the row's own End is offer-gated)
            Check(PawnGuideState() == 3 && PawnGuideOffer() == 0, "STA-F12+ (Ended): setup - an Ended guide with the offer unanswered");
            winW = 700; winH = 700;
            ui = UI_SETTINGS;
            Tick(2000); Tick(2040);
            Check(strcmp(DlgId(), "guide_offer") == 0, "STA-F12+ (Ended): the owed question appears on Settings with the guide Ended too");
            Check(ClickChip(6), "STA-F12+ (Ended): the question is answerable");
            Check(PawnGuideState() == 1 && PawnGuideOffer() == 1, "STA-F12+ (Ended): the guide starts at the answer");
            Check(PawnBeatOwner() == PAWN_OWNER_SETTINGS, "STA-F12+ (Ended): the start Binds - the Settings guide takes over the PENDING park");
            PawnGuideStopPresentation();
        }
        // The refusal cases (section 7.3): only the Graphics
        // guide In Progress - the tour row's Start posts the
        // Graphics wording (v1.98.5: "finish it first" - the
        // wording no longer promises an ending); the Settings
        // guide running - the refusal is SPOKEN, the lock's
        // tour line, and nothing posts at all.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT);
        PawnGuideGfxWrite(1, 0, false); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_SETTINGS; Tick(1000);
        PawnSettingsRowActivate(9); // the tour row's Start, refused
        Check(StatusIs("his Graphics guide is in progress - finish it first"), "STA refusal wording: only the Graphics guide running - the Graphics wording posts");
        PawnGuideWrite(1, 0, false); SaveSettings();
        PawnStatusDismiss(); // the Graphics wording's transient is not part of the second case
        PawnSettingsRowActivate(9);
        Check(g_Pawn.tour == 0 && strcmp(DlgId(), "guide_locked_tour") == 0 && PawnStatusView()[0] == 0, "STA refusal wording: both guides running - the refusal is spoken (the lock's tour line), and no wording posts");
        PawnDialogueStop();
        winW = 700; winH = 700;
    }
    {
        // Carry item (a): from a one-guide-running row-12 state,
        // starting the OTHER guide immediately Binds - the
        // running guide need not stop; and row 12 stays
        // selected after one of two running guides closes.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT) | 1; // the Settings guide In Progress
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_PENDING); SaveSettings();
        winW = 700; winH = 700;
        ui = UI_GRAPHICS; graphicsSel = 18; GraphicsActivate(); // start the other guide from the row-12 state
        Check(PawnGuideGfxState() == 1 && PawnGuideState() == 1 && PawnBeatOwner() == PAWN_OWNER_GRAPHICS,
              "carry (a): the other guide starts immediately from row 12 - Bind happens (PENDING -> GRAPHICS) and the running Settings guide does not stop");
        // Row 12 stays selected: a fresh row-12 world with BOTH
        // guides running - close one, (iv-P) still draws.
        ResetPawnWorld();
        g_Pawn.consent = 1; g_Pawn.enabled = 1; g_Pawn.defer = 1; g_Pawn.lang = 0;
        g_Pawn.guide = (2 << PAWN_GUIDE_OFFER_SHIFT) | 1;
        PawnGuideGfxWrite(1, 0, false);
        g_Pawn.tour = 1;
        g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED; PawnBeatSetOwner(PAWN_OWNER_PENDING); SaveSettings();
        ui = UI_SETTINGS;
        Check(StatusIs("the tour is paused - the running guide has not taken it over; when it stops, start a guide from its own row - if his question is still unanswered, answer it first"),
              "carry (a): row 12 with both guides running - (iv-P) draws (also carry (b)'s both-running output)");
        EndGuideDirectG(); // close one of the two (v1.98.5: driven directly - its row's End is locked while it runs)
        ui = UI_SETTINGS;
        Check(PawnBeatOwner() == PAWN_OWNER_PENDING && StatusIs("the tour is paused - the running guide has not taken it over; when it stops, start a guide from its own row - if his question is still unanswered, answer it first"),
              "carry (a): row 12 stays selected after one of the two running guides closes - (iv-P) still draws");
        // Carry (b): rows 11/12's foreign-PENDING outputs,
        // exactly as specified - PENDING + SUSPENDED +
        // Settings-IP draws (iv-P) (asserted above for both-IP;
        // here for Settings-IP alone, the row-12 shape itself).
        Check(PawnGuideState() == 1 && PawnGuideGfxState() == 3, "carry (b): the surviving shape is PENDING + SUSPENDED + Settings-IP - the (iv-P) above is its specified output");
        // Carry (c): totality defence - a separated record with
        // stale owner bits and SUSPENDED clear: the load
        // normalises the owner to NONE, and the helper stays
        // total on the loaded record.
        WriteAndLoadFile("pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=32\npawnreset=0\npawnguide=0\npawnstats=0\npawncovered=0\npawnguidegfx=0\npawncoveredgfx=0\nguideacc=0\n");
        Check(PawnBeatOwner() == PAWN_OWNER_NONE && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED), "carry (c): stale owner bits (GRAPHICS) with SUSPENDED clear are normalised to NONE on load");
        ui = UI_SETTINGS; Tick(9000); // a fresh generation on the loaded record (any earlier block's transient is another visit's)
        Check(StatusIs(""), "carry (c): the helper is total on the normalised record - no suspension, no guide, no text");
        WriteAndLoadFile("pawnfmt=2\npawnconsent=1\npawnenabled=1\npawndefer=1\npawnlang=0\npawntour=1\npawnbeat=16\npawnreset=0\npawnguide=1\npawnstats=0\npawncovered=0\npawnguidegfx=0\npawncoveredgfx=0\nguideacc=0\n");
        Check(PawnBeatOwner() == PAWN_OWNER_NONE && StatusIs("the tour is paused - it resumes when no guide is in progress"),
              "carry (c): stale SETTINGS bits with SUSPENDED clear and the Settings guide running - the residual (ii) is the helper's total answer");
        winW = 700; winH = 700;
    }
    {
        // Carry (d): the (iv-P) fit measurement - the footer
        // never wraps, so the 162-char condition must fit the
        // status line's single row at the smallest supported
        // window. Measured with the game's own font metrics
        // (UITextWidth at the draw's size 12), against the
        // footer's available width at each window size; the
        // smallest fitting window width is printed for the
        // build report.
        const char* ivp = "the tour is paused - the running guide has not taken it over; when it stops, start a guide from its own row - if his question is still unanswered, answer it first";
        Check((int)strlen(ivp) == 162, "carry (d): the (iv-P) text is 162 chars, as the brief counts it");
        float wAt12 = UITextWidth(ivp, 12, 0); // px at scale 1; the draw renders it at size 12 x the layout scale (s = h/700, ComputeSettingsLayout's own derivation), centred, single line
        int smallestFit700 = 0, smallestFitSquare = 0;
        for (int w = 200; w <= 2000 && (!smallestFit700 || !smallestFitSquare); w += 5) {
            if (!smallestFit700 && wAt12 * ComputeSettingsLayout(w, 700, 0).s <= w) smallestFit700 = w;
            if (!smallestFitSquare && wAt12 * ComputeSettingsLayout(w, w, 0).s <= w) smallestFitSquare = w;
        }
        printf("carry (d): (iv-P) measures %.1f px at size 12 (scale 1); smallest fitting window: %d px wide at 700 px high; %d px square\n", wAt12, smallestFit700, smallestFitSquare);
        Check(smallestFit700 > 0 && smallestFit700 <= 700, "carry (d): (iv-P) fits the single-line footer at or below the suite's 700 px window (at the standard 700 px height)");
        winW = 700; winH = 700;
    }

    // ---------- v1.98.4 §12: PEND-G - the pending latch, Graphics ----------
    {
        // PEND-G(a): a preset flip banked before G0's line
        // presents carries on after full delivery.
        GuideFixtureGfx(0);
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        graphicsSel = 0; GraphicsAdjust(1); // the preset flip - G0's own row, before its line presents
        Tick(1000);
        Check(strcmp(DlgId(), "guide_preset") == 0 && g_GuideRtG.stopLatched[0], "PEND-G(a): setup - G0 presents with the banked flip latched");
        ClickBubble(); // full delivery
        DismissViaClicks(); Tick(1200);
        Check(PawnGuideGfxCursor() == 1 && strcmp(DlgId(), "joke_budget") == 0, "PEND-G(a): the banked flip carries the advance after full delivery - no fresh change was needed (the owed budget joke stands first, as section 6.2 orders it)");
        DismissViaClicks(); Tick(1400);
        Check(strcmp(DlgId(), "guide_quality") == 0, "PEND-G(a): and G1's own line follows the joke");
        // PEND-G(g): a born-complete hold on a Graphics stop
        // (animations off, pre-latched at G3) holds for its
        // typing time and banks across a page exit, as PEND(k)
        // proved on Settings.
        GuideFixtureGfx(3);
        g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // spent in this record's past, as in PEND(k)'s fixture idiom
        winW = 700; winH = 700;
        ui = UI_GRAPHICS;
        graphicsSel = 1; GraphicsAdjust(1); // the piece-shadows change, before the line
        settings.uianim = false; // animations off - the line is born complete
        Tick(1000);
        int durMs = g_Dlg.totalChars * PAWN_TYPE_MS;
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0 && g_GuideRtG.stopHoldLeftMs[3] == durMs, "PEND-G(g): setup - the held line is up, the full typing budget stands");
        Tick(1300);
        Check(strcmp(DlgId(), "walk_shadows_piece") == 0 && PawnGuideGfxCursor() == 3, "PEND-G(g): 300 ms in, the line stands inside its hold");
        ui = UI_MENU; menuPage = MenuPage::Main; Tick(1400);
        Check(!g_Dlg.active && g_GuideRtG.suspended && g_GuideRtG.stopHoldLeftMs[3] == durMs - 400, "PEND-G(g): the exit BANKED the presented stretch - the budget keeps the remainder");
        Tick(5000);
        Check(g_GuideRtG.stopHoldLeftMs[3] == durMs - 400, "PEND-G(g): wall-clock time away spends nothing");
        ui = UI_GRAPHICS; Tick(5400);
        Check(g_Dlg.active && strcmp(DlgId(), "walk_shadows_piece") == 0 && PawnGuideGfxCursor() == 3, "PEND-G(g): restored on return, the instruction stands again");
        int restoredDeadline = 5400 + (durMs - 400);
        Tick(restoredDeadline - 200);
        Check(g_Dlg.active && PawnGuideGfxCursor() == 3, "PEND-G(g): inside the REMAINING interval the restored line still stands");
        Tick(restoredDeadline + 200); Tick(restoredDeadline + 400);
        Check(PawnGuideGfxCursor() == 4, "PEND-G(g): the accumulated presented time reached the typing duration - the carry-on fires unaided");
        settings.uianim = true;
        PawnDialogueStop();
        winW = 700; winH = 700;
    }



    // ---------- Batch 2A M9/M10 transactions ----------
    {
        GuideFixture(14); // Settings language stop S6, home English
        PawnLangFlip(1, 1000);
        Check(g_Pawn.lang==1 && g_Pawn.langHome==0 && FileContains("pawnlanghome=0"), "2A M9 sample flip persists home in same save");
        ResetPawnWorld(); LoadSettings(); // simulated quit/relaunch mid-sample
        Check(g_Pawn.lang==1 && g_Pawn.langHome==0, "2A M9 quit mid-sample reload keeps home");
        PawnLangFlip(0, 2000);
        Check(g_Pawn.lang==0 && g_Pawn.langHome==-1, "2A M9 flip home clears transaction");
        GuideFixtureGfx(1); settings.quality=2; g_Pawn.guideacc=1;
        PawnGuidePerformAccident();
        Check(settings.quality==0 && g_Pawn.qualityOwed==2 && FileContains("pawnqualityowed=2"), "2A M10 accident persists owed quality");
        { std::error_code ec; fs::create_directory(SettingsTmpPath(),ec); }
        Check(!PawnGuideAdvanceStop(kGuideG,g_GuideRtG) && settings.quality==0 && g_Pawn.qualityOwed==2, "2A D3 restoration save failure rolls back owed+quality");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(),ec); }
        Check(PawnGuideAdvanceStop(kGuideG,g_GuideRtG) && settings.quality==2 && g_Pawn.qualityOwed==-1, "2A D3 dismissal/resume restores owed quality");
        GuideFixtureGfx(1); settings.quality=0; g_Pawn.qualityOwed=2; g_Pawn.guidegfx|=PAWN_GUIDE_FLAG_ACCIDENT|PAWN_GUIDE_FLAG_OWED; g_Pawn.guideacc=0;
        ui=UI_GRAPHICS; graphicsSel=3; GraphicsAdjust(1);
        Check(settings.quality==1 && g_Pawn.qualityOwed==-1, "2A D3 explicit quality choice supersedes owed");
        // Fix D3: explicit choice + plain save failure: live quality
        // and cleared debt stand; G1 must not revive owed overwrite.
        GuideFixtureGfx(1); settings.quality=0; g_Pawn.qualityOwed=2; g_Pawn.guidegfx|=PAWN_GUIDE_FLAG_ACCIDENT|PAWN_GUIDE_FLAG_OWED; g_Pawn.guideacc=0;
        { std::error_code ec; fs::create_directory(SettingsTmpPath(),ec); }
        ui=UI_GRAPHICS; graphicsSel=3; GraphicsAdjust(1); // explicit 0->1, save fails
        Check(settings.quality==1 && g_Pawn.qualityOwed==-1, "2A-fix D3 failed explicit quality save keeps selection + cleared debt");
        { std::error_code ec; fs::remove_all(SettingsTmpPath(),ec); }
        PawnGuideAdvanceStop(kGuideG,g_GuideRtG);
        Check(settings.quality==1, "2A-fix D3 G1 completion does not overwrite live explicit quality");
    }

    printf("----\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures;
}
