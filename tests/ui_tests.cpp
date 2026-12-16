// Staunton v1.91 - shell hit-test checks.
//
// The review's caption-band finding is about classification
// logic inside ui.cpp (MusicControlAt is static there), so this
// target includes ui.cpp and links the rest of the game - the
// same shape as settings_tests.cpp, which links the whole game
// for the persistence entry points. Only layout + hit-test
// code runs: no window is created, nothing is drawn.
//
// The distinction under test: the music control's arrow zones
// live only in the track-name row's band. A click on the
// CAPTION row at the left arrow's X is the auto-play toggle
// zone (3), never the previous-track arrow (0).

#include "Staunton.h"
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <functional>

#define STAUNTON_VALIDATE_PHASE4 1
#include "ui.cpp" // the unit under test (statics included)

static int g_checks = 0, g_failures = 0;
static void Check(bool ok, const char* what) {
    g_checks++;
    if (!ok) { g_failures++; printf("FAIL: %s\n", what); }
}

// The smallest file the music parser accepts (PCM, 22050 Hz,
// mono, 16-bit) - the dispatch checks below start real playback
// on Windows, so the scratch CWD needs a sounds/ folder with
// all five tracks present, like the game's own folder.
static void WriteSilentWav(const char* path) {
    const int samples = 5512; // 0.25 s
    FILE* f = fopen(path, "wb");
    if (!f) return;
    auto u32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); };
    auto u16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); };
    fwrite("RIFF", 1, 4, f); u32(36 + samples * 2); fwrite("WAVE", 1, 4, f);
    fwrite("fmt ", 1, 4, f); u32(16); u16(1); u16(1); u32(22050); u32(44100); u16(2); u16(16);
    fwrite("data", 1, 4, f); u32((uint32_t)samples * 2);
    for (int i = 0; i < samples; i++) u16(0);
    fclose(f);
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0); // unbuffered: if a check ever crashes the run, the prints up to it survive
    // small text is measured through the GLUT bitmap fallback,
    // which aborts without glutInit (the game inits it at boot)
    glutInit(&argc, argv);
    // The phase-4 uianim audit (ValidateUianimPersistence) round-trips
    // the real loader on a pawn-less test file inside its temp dir.
    // That load's post-parse normalization must never reach the live
    // Pawn state: the record below is exactly the shape the legacy
    // migration rewrites (a Settings guide in progress at its last
    // stop, its covered record standing, a Graphics record standing),
    // and every field must come through the audit untouched. This
    // block must stay the suite's ONLY call to the audit - it runs
    // once per process by design.
    {
        PawnStateRef() = PawnState();
        PawnState& P = PawnStateRef();
        P.consent = 1; P.enabled = 1; P.defer = 1; P.lang = 0;
        P.tour = 3; P.beat = 2053; P.guide = 101; // the Settings guide: state 1, cursor 9, the offer answered
        P.stats = 20261206; P.covered = 731; P.guideacc = 2;
        P.guidegfx = 13; P.coveredgfx = 21; // the Graphics guide: state 1, cursor 3
        PawnState before = P;
        ValidateUianimPersistence();
        const PawnState& A = PawnStateRef();
        Check(A.consent == before.consent && A.enabled == before.enabled && A.defer == before.defer && A.lang == before.lang
           && A.tour == before.tour && A.beat == before.beat && A.resetArmed == before.resetArmed && A.guide == before.guide
           && A.stats == before.stats && A.covered == before.covered && A.guideacc == before.guideacc
           && A.guidegfx == before.guidegfx && A.coveredgfx == before.coveredgfx,
           "phase4 audit: the uianim persistence check leaves the Pawn state exactly as it found it");
        PawnStateRef() = PawnState();
    }
    ShellLayout L = ComputeShellLayout(700, 700, 0);
    float splitY = L.musNameBase - 10 * L.s;      // the band boundary the hit test uses
    float capMidY = (L.musBot + splitY) / 2;      // the middle of the caption row
    float nameY = L.musNameBase;                  // the track name's baseline

    Check(MusicControlAt(L, L.musLeftCx, capMidY) == 3, "hit: caption row at the left arrow's X is the auto toggle, not the arrow");
    Check(MusicControlAt(L, L.musRightCx, capMidY) == 3, "hit: caption row at the right arrow's X is the auto toggle, not the arrow");
    Check(MusicControlAt(L, L.musLeftCx, nameY) == 0, "hit: name row at the left arrow's X is the previous-track arrow");
    Check(MusicControlAt(L, L.musRightCx, nameY) == 1, "hit: name row at the right arrow's X is the next-track arrow");
    Check(MusicControlAt(L, (L.musNameL + L.musNameR) / 2, nameY) == 2, "hit: the track name itself advances");
    Check(MusicControlAt(L, L.musX0 - 5, nameY) == -1, "hit: left of the control is outside");
    Check(MusicControlAt(L, L.musLeftCx, L.musTop + 5) == -1, "hit: above the control is outside");
    Check(MusicControlAt(L, L.musLeftCx, L.musBot - 5) == -1, "hit: below the control is outside");

    // --- the caption ACTION through the real handlers ---
    // Classification alone does not prove the wiring: these
    // drive OnMouse / OnKeyboard themselves. A window makes
    // every GLUT call in the handlers well-formed, and a
    // scratch CWD gives the run a sounds/ folder (real loads
    // on Windows) and a harmless place for the real
    // SaveSettings to write.
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::remove_all("ui_test_scratch", ec);
        fs::create_directories("ui_test_scratch/sounds");
        fs::current_path("ui_test_scratch");
        WriteSilentWav("sounds/music.wav");
        WriteSilentWav("sounds/music2.wav");
        WriteSilentWav("sounds/music3.wav");
        WriteSilentWav("sounds/music4.wav");
        WriteSilentWav("sounds/music5.wav");
    }
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB);
    glutCreateWindow("ui_tests");
    ui = UI_MENU; menuPage = MenuPage::Main;
    winW = 700; winH = 700;
    settings.musicAuto = true; settings.musicTrack = 0; musicOn = true;
    MusicStart();
#ifdef _WIN32
    Sleep(1250); // past the stream-age guard's window (1000 ms) with margin: the synthetic clock below compresses minutes into milliseconds, and the rotation at the end must find the started stream old enough to release
#endif
    int before = MusicActiveTrack();
    int capX = (int)(L.musLeftCx + 0.5f);
    int capY = 700 - (int)(capMidY + 0.5f); // OnMouse takes top-down y
    OnMouse(GLUT_LEFT_BUTTON, GLUT_DOWN, capX, capY);
    OnMouse(GLUT_LEFT_BUTTON, GLUT_UP, capX, capY);
    Check(!settings.musicAuto && MusicActiveTrack() == before, "dispatch: a caption click toggles auto-play and does not step the track");
    mainMenuSel = MAIN_MUSIC_STOP;
    OnKeyboard('a', 0, 0);
    Check(settings.musicAuto && MusicActiveTrack() == before, "dispatch: A with the music stop focused toggles auto-play");
    mainMenuSel = 0;
    OnKeyboard('a', 0, 0);
    Check(settings.musicAuto, "dispatch: A with another stop focused does nothing");
    menuPage = MenuPage::NewGame; mainMenuSel = MAIN_MUSIC_STOP;
    OnKeyboard('a', 0, 0);
    Check(settings.musicAuto, "dispatch: A on the New Game page does nothing");
    menuPage = MenuPage::Main;
    // The toggle re-arms the rotation, through the real poll:
    // off and on again with no poll in between, then a poll
    // past the old deadline must not fire.
    MusicAutoPoll(5000); // arm -> due 185000
    MusicAutoToggle();   // off (re-arms itself)
    MusicAutoToggle();   // on again (re-arms itself)
    MusicAutoPoll(200000);
    Check(MusicActiveTrack() == before, "dispatch: toggling auto-play re-arms - no late fire past the old deadline");
    MusicAutoPoll(200000 + 180000);
    Check(MusicActiveTrack() == before + 1, "dispatch: a full interval after the toggle fires");
    // The Guider's start marker rings the real New Game band:
    // it resolves on the Main page and nowhere else.
    {
        ui = UI_MENU; menuPage = MenuPage::Main;
        float bx0, by0, bx1, by1;
        Check(MainMenuNewGameBand(bx0, by0, bx1, by1) && bx1 > bx0 && by1 > by0, "marker band: the New Game band resolves on the Main page");
        menuPage = MenuPage::NewGame;
        Check(!MainMenuNewGameBand(bx0, by0, bx1, by1), "marker band: no band on the New Game page itself");
        menuPage = MenuPage::Main;
    }

    // ---- full-game Arabic, Step 1: the UI string table ----
    {
        // every ID returns a non-empty payload in both languages
        int emptyEn = 0, emptyAr = 0;
        for (int id = 0; id < UIS_COUNT; id++) {
            if (!UiStringIn((UiStrId)id, 0)[0]) emptyEn++;
            if (!UiStringIn((UiStrId)id, 1)[0]) emptyAr++;
        }
        Check(emptyEn == 0, "uistr: every ID has a non-empty English payload");
        Check(emptyAr == 0, "uistr: every ID has a non-empty Arabic payload");
        Check(string(UiStringIn(UIS_COUNT, 0)) == "" && string(UiStringIn((UiStrId)-1, 1)) == "", "uistr: out-of-range IDs return empty");

        // ---- Batch 4C (L18): display-enum enumeration ----
        // Every enumerator of every display enum must produce
        // text in BOTH languages, except the named NONE/Clear
        // values whose empty output is the contract. The count
        // sentinels make a future enumerator join the sweep
        // automatically; one added without a display case
        // returns "" here and fails the suite.
        {
            int bad = 0;
            for (int id = 0; id < GS_COUNT; id++) {
                GameStatus g; g.code = (GameStatusId)id;
                g.payload.count = 3; g.payload.ply = 3; g.payload.total = 10;
                g.payload.san = "e4"; g.payload.filename = "game.pgn";
                for (int lang = 0; lang < 2; lang++) {
                    bool empty = GameStatusDisplayIn(g, GameEndState(), lang).empty();
                    if (empty != (id == GS_NONE)) bad++;
                }
            }
            Check(bad == 0, "L18: every GameStatusId displays in EN+AR except GS_NONE");
            bad = 0;
            for (int id = 0; id < RS_COUNT; id++) {
                ResStatus rs; rs.code = (ResStatusId)id;
                rs.w = 1920; rs.h = 1080; rs.cw = 1366; rs.ch = 768;
                for (int lang = 0; lang < 2; lang++) {
                    bool empty = ResStatusDisplayIn(rs, lang).empty();
                    if (empty != (id == RS_NONE)) bad++;
                }
            }
            Check(bad == 0, "L18: every ResStatusId displays in EN+AR except RS_NONE");
            bad = 0;
            for (int id = 0; id < POST_COUNT; id++) {
                PawnPostPayload pp; pp.page = 1; pp.cell = 4;
                for (int lang = 0; lang < 2; lang++) {
                    bool empty = PawnPostDisplayIn((PawnPostId)id, pp, lang).empty();
                    if (empty != (id == POST_NONE)) bad++;
                }
            }
            Check(bad == 0, "L18: every PawnPostId displays in EN+AR except POST_NONE");
            bad = 0;
            for (int c = 0; c < PCHOICE_COUNT; c++) {
                PawnPostPayload pp; pp.choice = (PawnChoiceId)c;
                for (int lang = 0; lang < 2; lang++)
                    if (PawnPostDisplayIn(POST_CHOICE_SAVE_FAILED, pp, lang).empty()) bad++;
            }
            Check(bad == 0, "L18: every PawnChoiceId displays in EN+AR");
            // OnlineStatus / OnRow read the committed language;
            // sweep both by flipping the one selector, then restore.
            int savedLang = PawnStateRef().lang;
            OnlineStatus savedStatus = gOnline.status;
            string savedPeer = gOnline.peerName, savedCode = gOnline.connectCode;
            gOnline.peerName = "Peer"; gOnline.connectCode = "1.2.3.4:51820#x";
            bad = 0;
            for (int lang = 0; lang < 2; lang++) {
                PawnStateRef().lang = lang;
                for (int s = 0; s < (int)OnlineStatus::Count; s++) {
                    gOnline.status = (OnlineStatus)s;
                    bool empty = OnlineStatusText().empty();
                    if (empty != ((OnlineStatus)s == OnlineStatus::Clear)) bad++;
                }
                gOnline.status = OnlineStatus::Connected; // ON_STATUS label source
                for (int r = 0; r < ON_COUNT; r++)
                    if (OnlineRowLabelFor((OnRow)r).empty()) bad++;
            }
            Check(bad == 0, "L18: every OnlineStatus (except Clear) and every OnRow labels in EN+AR");
            // OnlinePhase is a state enum, not display: every
            // phase x role x mode yields a non-empty row list
            // within capacity with an actionable row.
            {
                OnlineRole savedRole = gOnline.role;
                OnlinePhase savedPhase = gOnline.phase;
                int savedMode = onlineMode;
                bad = 0;
                for (int mode = 0; mode < 2; mode++) {
                    onlineMode = mode;
                    for (int role = 0; role < 3; role++) {
                        gOnline.role = (OnlineRole)role;
                        for (int ph = 0; ph < (int)OnlinePhase::Count; ph++) {
                            gOnline.phase = (OnlinePhase)ph;
                            std::vector<OnRow> rows = OnlineRows();
                            if (rows.empty() || (int)rows.size() > ONLINE_MAX_ROWS) bad++;
                            bool anyActionable = false;
                            for (OnRow r : rows) if (OnlineRowActionable(r)) anyActionable = true;
                            if (!anyActionable) bad++;
                        }
                    }
                }
                Check(bad == 0, "L18: every OnlinePhase x role x mode row list is non-empty, in capacity, actionable");
                gOnline.role = savedRole; gOnline.phase = savedPhase; onlineMode = savedMode;
            }
            gOnline.status = savedStatus; gOnline.peerName = savedPeer; gOnline.connectCode = savedCode;
            PawnStateRef().lang = savedLang;
            // hostile casts past the end stay safe and empty
            Check(GameStatusDisplayIn(GameStatus{(GameStatusId)(GS_COUNT + 5), GameStatusPayload()}, GameEndState(), 0).empty()
               && ResStatusDisplayIn(ResStatus{(ResStatusId)(RS_COUNT + 5), 0, 0, 0, 0}, 1).empty()
               && PawnPostDisplayIn((PawnPostId)(POST_COUNT + 5), PawnPostPayload(), 0).empty(),
               "L18: out-of-range display casts return empty, no crash");
        }

        // every Arabic payload shapes through the one pipeline
        // without error, and differs from English except the
        // deliberate proper-name / notation keeps
        const UiStrId keeps[] = {UIS_VAL_CLASSIC, UIS_LBL_HDR_MSAA, UIS_LBL_FXAA, UIS_MNT_CLASSIC_RICH, UIS_HUD_TAB};
        auto isKeep = [&](UiStrId id) { for (UiStrId k : keeps) if (k == id) return true; return false; };
        int shapeBad = 0, sameBad = 0;
        for (int id = 0; id < UIS_COUNT; id++) {
            string ar = UiStringIn((UiStrId)id, 1);
            string shaped = PawnShapeVisualShared(ar);
            if (shaped.empty()) shapeBad++;
            bool same = shaped == string(UiStringIn((UiStrId)id, 0));
            if (same != isKeep((UiStrId)id)) sameBad++;
        }
        Check(shapeBad == 0, "uistr: every Arabic payload shapes without error");
        Check(sameBad == 0, "uistr: Arabic differs from English except the deliberate keeps");

        // the accessor reads the one committed language (the
        // Pawn's persisted selector - no second language state)
        PawnStateRef() = PawnState();
        Check(UiCommittedLang() == 0 && string(UiString(UIS_MENU_NEW_GAME)) == "New Game", "uistr: unset language commits to English");
        PawnStateRef().lang = 0;
        Check(UiCommittedLang() == 0 && string(UiString(UIS_MENU_NEW_GAME)) == "New Game", "uistr: lang 0 fetches English");
        PawnStateRef().lang = 1;
        Check(UiCommittedLang() == 1 && string(UiString(UIS_MENU_NEW_GAME)) == "لعبة جديدة", "uistr: lang 1 fetches Arabic");
        Check(RowVisual("لعبة جديدة") != "لعبة جديدة", "uistr: rows shape under Arabic");
        PawnStateRef().lang = 0;
        Check(RowVisual("لعبة جديدة") == "لعبة جديدة", "uistr: rows pass through untouched under English");

        // composed rows: English byte-identical to the literals
        // the refactor replaced; Arabic composed from the frozen
        // fragments
        settings.uianim = true; settings.shadows = 1;
        Check(SettingsRowLabel(5) == "UI animations: On", "uistr: Settings row 5 composes in English");
        Check(SettingsRowLabel(11) == "Back", "uistr: Settings Back in English");
        menuPage = MenuPage::Main;
        Check(MenuRowLabel(1) == "New Game" && MenuRowLabel(2) == "Online" && MenuRowLabel(MAIN_QUIT_STOP) == "Quit", "uistr: Main rows in English");
        menuPage = MenuPage::NewGame;
        aiLevel = 2; playAsBlack = true;
        Check(MenuRowLabel(2) == "Difficulty: Hard", "uistr: New Game difficulty in English");
        Check(MenuRowLabel(3) == "Play as: Black", "uistr: New Game colour in English");
        Check(PauseRowLabel(0) == "Resume" && PauseRowLabel(4) == "Restart game", "uistr: pause rows in English");
        Check(GraphicsRowLabel(1) == "Piece shadows: Blob", "uistr: Graphics shadows in English");
        PawnStateRef().lang = 1;
        Check(SettingsRowLabel(5) == "حركات الواجهة: مفعّلة", "uistr: Settings row 5 composes in Arabic");
        menuPage = MenuPage::Main;
        Check(MenuRowLabel(1) == "لعبة جديدة", "uistr: Main rows in Arabic");
        menuPage = MenuPage::NewGame;
        Check(MenuRowLabel(2) == "الصعوبة: صعب", "uistr: New Game difficulty in Arabic");
        Check(MenuRowLabel(3) == "اللعب بـ: الأسود", "uistr: New Game colour in Arabic");
        Check(PauseRowLabel(4) == "إعادة اللعبة", "uistr: pause rows in Arabic");
        Check(GraphicsRowLabel(1) == "ظلال القطع: بقعة", "uistr: Graphics shadows in Arabic");
        Check(PawnSettingsRowLabel(6) == "اللغة: العربية", "uistr: the language row composes in Arabic at lang 1");
        PawnStateRef() = PawnState();

        // frozen payload spot-checks across the data blocks
        Check(string(UiStringIn(UIS_MENU_SUBTITLE, 1)) == "لعبة شطرنج", "uistr: subtitle payload");
        Check(string(UiStringIn(UIS_CARD_RICH_LINE1, 1)) == "ضوء مُصيَّر وظلال ناعمة،", "uistr: Rich card payload");
        Check(string(UiStringIn(UIS_FMT_TRACK, 0)) == "TRACK %d/%d" && string(UiStringIn(UIS_FMT_TRACK, 1)) == "المقطع %d/%d", "uistr: track caption payload");
        Check(string(UiStringIn(UIS_D_SET_LANGUAGE, 1)) == "لغة اللعبة كلها: القوائم والأزرار والمرشد. عند تغييرها يقول المرشد جملة أولًا، ثم يتبدّل كل شيء بمجرد أن ينتهي.", "uistr: D-SET language payload (new census text)");
        Check(string(UiStringIn(UIS_HUD_YOU, 1)) == "أنت", "uistr: HUD payload");
        Check(string(UiStringIn(UIS_ST_03_W, 1)) == "دور الأبيض - كش!", "uistr: status payload");
        Check(string(UiStringIn(UIS_CTL_R7, 1)) == "استسلم (اضغط مرتين)", "uistr: controls payload");
        Check(string(UiStringIn(UIS_CHIP_LATER, 1)) == "لاحقًا", "uistr: chip payload");
        Check(string(UiStringIn(UIS_METER_VISUAL, 1)) == "التأثير البصري", "uistr: meter payload");
        Check(string(UiStringIn(UIS_POST_38, 1)) == "الجولة متوقفة - الدليل الجاري لم يتولَّها؛ عندما يتوقف ابدأ دليلًا من صفه الخاص - وإن كان سؤاله ما زال بلا إجابة فأجب أولًا", "uistr: POST-38 payload");
        Check(string(UiStringIn(UIS_RES_B07, 1)) == "تعذّر حفظ الدقة - تم التراجع.", "uistr: resolution payload");
        Check(string(UiStringIn(UIS_GO_S5, 1)) == "نتيجة نهائية مستوردة من PGN", "uistr: game-over payload");
        Check(string(UiStringIn(UIS_VAL_NO_CLOCK, 1)) == "بدون ساعة", "uistr: no-clock payload");
        Check(string(UiStringIn(UIS_MENU_FOOTER_HINT, 1)) == "الأسهم + Enter، أو الفأرة - M: تشغيل/إيقاف الموسيقى", "uistr: footer hint payload");
    }

    // ---- full-game Arabic, Step 1 fix round: the localized
    // compositions are std::string-built (a fixed buffer limits
    // UTF-8 bytes, not glyph width). Assert the FULL composed
    // text in both languages for every state the byte audit
    // covered - untruncated, and English unchanged. ----
    {
        int keepResw = settings.resw, keepResh = settings.resh;
        int keepMsaa = settings.hdrmsaa, keepAniso = settings.aniso;

        // resolution, no transaction open: the plain states,
        // asserted on the actual returned row string
        settings.resw = 0; settings.resh = 0;
        PawnStateRef().lang = 0;
        Check(GraphicsRowLabel(8) == "Resolution: Native", "uifix: resolution Native row in English");
        settings.resw = 1920; settings.resh = 1080;
        Check(GraphicsRowLabel(8) == "Resolution: 1920x1080", "uifix: resolution numeric row in English");
        PawnStateRef().lang = 1;
        Check(GraphicsRowLabel(8) == "الدقة: 1920x1080", "uifix: resolution numeric row in Arabic");
        settings.resw = 0; settings.resh = 0;
        Check(GraphicsRowLabel(8) == "الدقة: الأصلية", "uifix: resolution Native row in Arabic");

        // resolution transaction states: a confirmation cannot
        // open headless (the transaction state is main.cpp's and
        // opens only on a real display change), so assert the
        // exact value composition GraphicsRowLabel(8) returns
        // while one is open, prefixed exactly as the row prefixes
        // it - Native + checking / confirming, numeric + both
        auto resRow = [](int pw, int ph, int phase) {
            return string(UiString(UIS_LBL_RESOLUTION)) + ": " + ResConfirmValueText(pw, ph, phase);
        };
        PawnStateRef().lang = 0;
        Check(resRow(0, 0, 1) == "Resolution: Native (checking...)", "uifix: res Native+checking in English");
        Check(resRow(0, 0, 2) == "Resolution: Native (confirming...)", "uifix: res Native+confirming in English");
        Check(resRow(1920, 1080, 1) == "Resolution: 1920x1080 (checking...)", "uifix: res numeric+checking in English");
        Check(resRow(1920, 1080, 2) == "Resolution: 1920x1080 (confirming...)", "uifix: res numeric+confirming in English");
        PawnStateRef().lang = 1;
        Check(resRow(0, 0, 1) == "الدقة: الأصلية (جارٍ التحقق...)", "uifix: res Native+checking in Arabic, untruncated");
        Check(resRow(0, 0, 2) == "الدقة: الأصلية (جارٍ التأكيد...)", "uifix: res Native+confirming in Arabic, untruncated");
        Check(resRow(1920, 1080, 1) == "الدقة: 1920x1080 (جارٍ التحقق...)", "uifix: res numeric+checking in Arabic, untruncated");
        Check(resRow(1920, 1080, 2) == "الدقة: 1920x1080 (جارٍ التأكيد...)", "uifix: res numeric+confirming in Arabic, untruncated");

        // HDR MSAA: the active-count composition (the exact
        // helper row 14 appends) in full, both languages; and
        // the row-level inactive state - the only qualifier
        // state reachable without a live post pipeline
        PawnStateRef().lang = 0;
        Check(UiFormatInt(UIS_FMT_MSAA_ACTIVE, 2) == "(2x active)", "uifix: MSAA active qualifier in English");
        PawnStateRef().lang = 1;
        Check(UiFormatInt(UIS_FMT_MSAA_ACTIVE, 2) == "(المفعّل 2x)", "uifix: MSAA active qualifier in Arabic, untruncated");
        settings.hdrmsaa = 4;
        Check(GraphicsRowLabel(14) == "HDR MSAA: 4x (غير نشط)", "uifix: MSAA inactive row in Arabic");
        PawnStateRef().lang = 0;
        Check(GraphicsRowLabel(14) == "HDR MSAA: 4x (inactive)", "uifix: MSAA inactive row in English");
        // the unavailable state needs a live post pipeline
        // (fallback latches only inside PostInit), so pin its
        // full text through the row's exact pieces instead
        PawnStateRef().lang = 1;
        Check(string(UiString(UIS_LBL_HDR_MSAA)) + ": 4x " + UiString(UIS_SUFFIX_UNAVAILABLE_M) == "HDR MSAA: 4x (غير متاح)", "uifix: MSAA unavailable row text in Arabic, untruncated");
        PawnStateRef().lang = 0;
        Check(string(UiString(UIS_LBL_HDR_MSAA)) + ": 4x " + UiString(UIS_SUFFIX_UNAVAILABLE_M) == "HDR MSAA: 4x (unavailable)", "uifix: MSAA unavailable row text in English");

        // Aniso: the reduced-maximum composition (the exact
        // helper row 16 appends) in full, both languages; the
        // row itself is asserted in whichever state this
        // machine's GL capability latches (support and the
        // effective cap are read once per process, so the
        // unsupported and reduced-maximum rows cannot both be
        // driven in one run) - and the reduced-maximum row's
        // full text is ALSO pinned literally through the row's
        // exact pieces, so every state's text is covered
        Check(UiFormatInt(UIS_FMT_ANISO_MAX, 4) == "(max 4x)", "uifix: aniso max qualifier in English");
        PawnStateRef().lang = 1;
        Check(UiFormatInt(UIS_FMT_ANISO_MAX, 4) == "(الحد الأقصى 4x)", "uifix: aniso max qualifier in Arabic, untruncated");
        Check(string(UiString(UIS_LBL_ANISO)) + ": 16x " + UiFormatInt(UIS_FMT_ANISO_MAX, 4) == "التصفية متباينة الخواص: 16x (الحد الأقصى 4x)", "uifix: aniso reduced-max row text in Arabic, untruncated");
        PawnStateRef().lang = 0;
        Check(string(UiString(UIS_LBL_ANISO)) + ": 16x " + UiFormatInt(UIS_FMT_ANISO_MAX, 4) == "Aniso filtering: 16x (max 4x)", "uifix: aniso reduced-max row text in English");
        settings.aniso = 16;
        PawnStateRef().lang = 1;
        string anisoRowAr = GraphicsRowLabel(16);
        PawnStateRef().lang = 0;
        string anisoRowEn = GraphicsRowLabel(16);
        if (!AnisoSupported()) {
            Check(anisoRowEn == "Aniso filtering: 16x (unavailable)", "uifix: aniso unsupported row in English");
            Check(anisoRowAr == "التصفية متباينة الخواص: 16x (غير متاحة)", "uifix: aniso unsupported row in Arabic, untruncated");
        } else if (AnisoEffective() < 16) {
            Check(anisoRowEn == string("Aniso filtering: 16x ") + UiFormatInt(UIS_FMT_ANISO_MAX, AnisoEffective()), "uifix: aniso reduced-max row in English");
            Check(anisoRowAr == string("التصفية متباينة الخواص: 16x ") + UiFormatInt(UIS_FMT_ANISO_MAX, AnisoEffective()), "uifix: aniso reduced-max row in Arabic, untruncated");
        } else {
            Check(anisoRowEn == "Aniso filtering: 16x", "uifix: aniso full row in English");
            Check(anisoRowAr == "التصفية متباينة الخواص: 16x", "uifix: aniso full row in Arabic");
        }

        settings.resw = keepResw; settings.resh = keepResh;
        settings.hdrmsaa = keepMsaa; settings.aniso = keepAniso;
        PawnStateRef() = PawnState();
    }

    // ---------- Step 2: status identities, count forms, gameEnd ----------
    {
        auto eq = [](const string& got, const string& want, const char* what) {
            if (got != want) printf("  step2 mismatch (%s):\n    got  [%s]\n    want [%s]\n", what, got.c_str(), want.c_str());
            Check(got == want, what);
        };
        auto disp = [](GameStatusId code, Side side, bool chk, int lang) {
            GameStatus g; g.code = code; g.payload.side = side; g.payload.inCheck = chk;
            return GameStatusDisplayIn(g, GameEndState(), lang);
        };
        // identity -> display, English (byte-invariance against the pre-Step-2 literals)
        eq(disp(GS_SIDE_TO_MOVE, Side::White, false, 0), "White to move", "step2: side to move W");
        eq(disp(GS_SIDE_TO_MOVE, Side::Black, true, 0), "Black to move - Check!", "step2: side to move B in check");
        eq(disp(GS_CHECKMATE, Side::White, false, 0), "Checkmate - White wins!", "step2: mate W");
        eq(disp(GS_CHECKMATE, Side::Black, false, 0), "Checkmate - Black wins!", "step2: mate B");
        eq(disp(GS_STALEMATE, Side::White, false, 0), "Stalemate - Draw", "step2: stalemate");
        eq(disp(GS_RESIGN_ARM, Side::White, false, 0), "White - press X again to resign", "step2: resign arm W");
        eq(disp(GS_RESIGN_ARM, Side::Black, false, 0), "Black - press X again to resign", "step2: resign arm B");
        eq(disp(GS_RESIGNED, Side::Black, false, 0), "Black resigned - White wins!", "step2: resigned B");
        eq(disp(GS_RESIGNED, Side::White, false, 0), "White resigned - Black wins!", "step2: resigned W");
        eq(disp(GS_DRAW_OFFER_OPEN, Side::Black, false, 0), "Draw offered - Black: D accepts, a move declines", "step2: offer open, Black responds (ST-27)");
        eq(disp(GS_DRAW_OFFER_OPEN, Side::White, false, 0), "Draw offered - White: D accepts, a move declines", "step2: offer open, White responds (ST-28)");
        eq(disp(GS_DRAW_OFFER_WAITING, Side::White, false, 0), "Draw already offered - waiting for the reply", "step2: offer waiting");
        eq(disp(GS_DRAW_DECLINED_ONCE, Side::White, false, 0), "The AI already declined - play a move first", "step2: declined once");
        eq(disp(GS_DRAW_AGREED, Side::White, false, 0), "Draw - agreed", "step2: agreed");
        eq(disp(GS_DRAW_AGREED_AI, Side::White, false, 0), "Draw - agreed with the AI", "step2: agreed AI");
        eq(disp(GS_DRAW_DECLINED_AI, Side::White, false, 0), "The AI declines the draw", "step2: declined AI");
        eq(disp(GS_DRAW_FIFTY, Side::White, false, 0), "Draw - fifty-move rule", "step2: fifty");
        eq(disp(GS_DRAW_MATERIAL, Side::White, false, 0), "Draw - insufficient material", "step2: material");
        eq(disp(GS_DRAW_THREEFOLD, Side::White, false, 0), "Draw - threefold repetition", "step2: threefold");
        eq(disp(GS_FLAG_FALL, Side::White, false, 0), "Time - White wins on time", "step2: flag W");
        eq(disp(GS_FLAG_FALL, Side::Black, false, 0), "Time - Black wins on time", "step2: flag B");
        eq(disp(GS_MUSIC_SAVE_FAILED, Side::White, false, 0), "Music choice could not be saved", "step2: music save (HUD case)");
        eq(disp(GS_PGN_SAVED, Side::White, false, 0), "Saved to game.pgn", "step2: pgn saved");
        eq(disp(GS_PGN_WRITE_FAILED, Side::White, false, 0), "Could not write game.pgn", "step2: pgn write failed");
        eq(disp(GS_PGN_NOT_FOUND, Side::White, false, 0), "game.pgn not found", "step2: pgn not found (HUD form)");
        eq(disp(GS_PGN_MALFORMED, Side::White, false, 0), "PGN load failed - the file is malformed - your game was kept", "step2: pgn malformed");
        eq(disp(GS_PGN_NO_MOVES, Side::White, false, 0), "PGN load failed - no moves found - your game was kept", "step2: pgn no moves");
        { GameStatus g; g.code = GS_REVIEWING; g.payload.ply = 3; g.payload.total = 10;
          eq(GameStatusDisplayIn(g, GameEndState(), 0), "Reviewing move 3 of 10 - U for live", "step2: reviewing"); }
        { GameStatus g; g.code = GS_TC_SET; g.payload.tcIndex = 0;
          eq(GameStatusDisplayIn(g, GameEndState(), 0), "Time control: 10+0", "step2: tc set notation"); }
        { GameStatus g; g.code = GS_TC_NEXT_GAME; g.payload.tcIndex = 5;
          eq(GameStatusDisplayIn(g, GameEndState(), 0), "Next game: No clock - finish this one or press R", "step2: tc next, No clock in English"); }
        // identity -> display, Arabic spot checks (payload-bearing codes)
        eq(disp(GS_CHECKMATE, Side::White, false, 1), "كش مات - فاز الأبيض!", "step2 ar: mate W");
        eq(disp(GS_SIDE_TO_MOVE, Side::Black, true, 1), "دور الأسود - كش!", "step2 ar: side to move B in check");
        eq(disp(GS_DRAW_OFFER_OPEN, Side::Black, false, 1), "عُرض التعادل - الأسود: D للقبول، وأي نقلة للرفض", "step2 ar: offer open");
        { GameStatus g; g.code = GS_TC_NEXT_GAME; g.payload.tcIndex = 5;
          eq(GameStatusDisplayIn(g, GameEndState(), 1), "اللعبة التالية: بدون ساعة - أنهِ هذه أو اضغط R", "step2 ar: tc next, No clock localized"); }
        { GameStatus g; g.code = GS_REVIEWING; g.payload.ply = 3; g.payload.total = 10;
          eq(GameStatusDisplayIn(g, GameEndState(), 1), "مراجعة النقلة 3 من 10 - U للعودة إلى اللعب", "step2 ar: reviewing"); }

        // the count formatter: complete messages at the addendum's n set
        auto loaded = [](int n, PgnLoadedEndingKind e, Side stm, int lang) {
            GameStatus g; g.code = GS_PGN_LOADED; g.payload.pgn.moveCount = n; g.payload.pgn.ending = e; g.payload.pgn.sideToMove = stm;
            return GameStatusDisplayIn(g, GameEndState(), lang);
        };
        const int ns[8] = {0, 1, 2, 3, 10, 11, 21, 102};
        const char* arPrefix[8] = {
            "لم يتم تحميل أي نقلات من PGN", "تم تحميل نقلة واحدة من PGN", "تم تحميل نقلتين من PGN",
            "تم تحميل 3 نقلات من PGN", "تم تحميل 10 نقلات من PGN", "تم تحميل 11 نقلة من PGN",
            "تم تحميل 21 نقلة من PGN", "تم تحميل 102 نقلة من PGN" };
        for (int i = 0; i < 8; i++) {
            char lbl[96];
            snprintf(lbl, sizeof(lbl), "step2 counts: ST-15 EN n=%d (legacy composition)", ns[i]);
            eq(loaded(ns[i], PgnLoadedEndingKind::SideToMove, Side::White, 0),
               "Loaded " + std::to_string(ns[i]) + " moves from PGN - White to move", lbl);
            snprintf(lbl, sizeof(lbl), "step2 counts: ST-15 AR n=%d", ns[i]);
            eq(loaded(ns[i], PgnLoadedEndingKind::SideToMove, Side::White, 1),
               string(arPrefix[i]) + " - دور الأبيض", lbl);
            snprintf(lbl, sizeof(lbl), "step2 counts: ST-16 EN n=%d", ns[i]);
            eq(loaded(ns[i], PgnLoadedEndingKind::WhiteWins, Side::White, 0),
               "Loaded " + std::to_string(ns[i]) + " moves from PGN - White wins", lbl);
            snprintf(lbl, sizeof(lbl), "step2 counts: ST-16 AR n=%d", ns[i]);
            eq(loaded(ns[i], PgnLoadedEndingKind::WhiteWins, Side::White, 1),
               string(arPrefix[i]) + " - فاز الأبيض", lbl);
        }
        eq(loaded(4, PgnLoadedEndingKind::SideToMove, Side::Black, 0), "Loaded 4 moves from PGN - Black to move", "step2 counts: ST-15 black to move");
        // ST-41 failed-at: EN legacy (incl. "after 1 moves"), AR count clauses
        auto failedAt = [](int n, int lang) {
            GameStatus g; g.code = GS_PGN_FAILED_AT; g.payload.count = n; g.payload.san = "exd8=Q";
            return GameStatusDisplayIn(g, GameEndState(), lang);
        };
        eq(failedAt(0, 0), "PGN load failed at 'exd8=Q' after 0 moves - your game was kept", "step2 counts: ST-41 EN n=0");
        eq(failedAt(1, 0), "PGN load failed at 'exd8=Q' after 1 moves - your game was kept", "step2 counts: ST-41 EN n=1 (legacy grammar kept)");
        eq(failedAt(0, 1), "فشل تحميل PGN عند 'exd8=Q' قبل أي نقلة - احتُفظ بلعبتك", "step2 counts: ST-41 AR n=0 (whole-sentence zero form)");
        eq(failedAt(1, 1), "فشل تحميل PGN عند 'exd8=Q' بعد نقلة واحدة - احتُفظ بلعبتك", "step2 counts: ST-41 AR n=1");
        eq(failedAt(2, 1), "فشل تحميل PGN عند 'exd8=Q' بعد نقلتين - احتُفظ بلعبتك", "step2 counts: ST-41 AR n=2 (dual)");
        eq(failedAt(3, 1), "فشل تحميل PGN عند 'exd8=Q' بعد 3 نقلات - احتُفظ بلعبتك", "step2 counts: ST-41 AR n=3");
        eq(failedAt(11, 1), "فشل تحميل PGN عند 'exd8=Q' بعد 11 نقلة - احتُفظ بلعبتك", "step2 counts: ST-41 AR n=11");
        // RES-05 countdown: EN legacy for every n; AR second forms
        const char* arSecs[8] = {
            "التراجع تلقائيًا الآن", "التراجع تلقائيًا بعد ثانية واحدة", "التراجع تلقائيًا بعد ثانيتين",
            "التراجع تلقائيًا بعد 3 ثوانٍ", "التراجع تلقائيًا بعد 10 ثوانٍ", "التراجع تلقائيًا بعد 11 ثانية",
            "التراجع تلقائيًا بعد 21 ثانية", "التراجع تلقائيًا بعد 102 ثانية" };
        for (int i = 0; i < 8; i++) {
            char lbl[96];
            snprintf(lbl, sizeof(lbl), "step2 counts: RES-05 EN n=%d", ns[i]);
            eq(ResCountdownDisplayIn(ns[i], 0), "Reverting automatically in " + std::to_string(ns[i]) + " s", lbl);
            snprintf(lbl, sizeof(lbl), "step2 counts: RES-05 AR n=%d", ns[i]);
            eq(ResCountdownDisplayIn(ns[i], 1), arSecs[i], lbl);
        }

        // gameEnd + real PGN loads (the suite's CWD is its scratch dir)
        {
            FILE* f = fopen("game.pgn", "wb"); fputs("1. f3 e5 2. g4 Qh4# 0-1\n", f); fclose(f);
            Check(LoadPGN() == PgnLoadResult::Loaded, "step2 pgn: fool's mate loads");
            Check(gameStatus.code == GS_PGN_LOADED && gameStatus.payload.pgn.moveCount == 4 && gameStatus.payload.pgn.ending == PgnLoadedEndingKind::BlackWins, "step2 pgn: loaded identity + payload (board-ended; the count is plies, as the legacy text counted)");
            Check(gameOver && gameEnd.kind == GameEndKind::Checkmate && gameEnd.side == Side::Black, "step2 pgn: gameEnd carries the mate");
            string t, sb; GameOverParts(t, sb);
            eq(t, "Black wins", "step2 pgn: panel title (board-ended)"); eq(sb, "by checkmate", "step2 pgn: panel reason (board-ended)");
            PawnStateRef().lang = 1; GameOverParts(t, sb); PawnStateRef().lang = 0;
            eq(t, "فاز الأسود", "step2 pgn ar: panel title"); eq(sb, "بكش مات", "step2 pgn ar: panel reason");
        }
        {
            FILE* f = fopen("game.pgn", "wb"); fputs("1. e4 e5 1-0\n", f); fclose(f);
            Check(LoadPGN() == PgnLoadResult::Loaded, "step2 pgn: token-ended game loads");
            Check(gameStatus.code == GS_PGN_LOADED && gameEnd.kind == GameEndKind::ImportedResult, "step2 pgn: gameEnd is the imported result");
            string t, sb; GameOverParts(t, sb);
            eq(t, "White wins", "step2 pgn: panel title (token)"); eq(sb, "final result imported from PGN", "step2 pgn: panel reason (token)");
        }
        {
            // Step 2 fix round (a): an end standing outranks a later status overwrite - the panel keeps the result; the status line keeps the news
            FILE* f = fopen("game.pgn", "wb"); fputs("1. f3 e5 2. g4 Qh4# 0-1\n", f); fclose(f);
            Check(LoadPGN() == PgnLoadResult::Loaded, "step2 fix: fool's mate reloads for the overwrite case");
            SetGameStatus(GS_MUSIC_NO_RESPONSE); // the M-key failure standing over the finished game
            string t, sb; GameOverParts(t, sb);
            eq(t, "Black wins", "step2 fix: panel title survives a music-status overwrite");
            eq(sb, "by checkmate", "step2 fix: panel reason survives a music-status overwrite");
            eq(GameStatusDisplayIn(gameStatus, gameEnd, 0), string(UiStringIn(UIS_ST_29, 0)), "step2 fix: the status line still carries the overwriting status");
            PawnStateRef().lang = 1; GameOverParts(t, sb); PawnStateRef().lang = 0;
            eq(t, "فاز الأسود", "step2 fix ar: panel title survives the overwrite"); eq(sb, "بكش مات", "step2 fix ar: panel reason survives the overwrite");
        }
        {
            // Step 2 fix round (b): an imported result survives the loaded status being replaced - it lives in gameEnd, not in the loaded payload
            FILE* f = fopen("game.pgn", "wb"); fputs("1. e4 e5 1-0\n", f); fclose(f);
            Check(LoadPGN() == PgnLoadResult::Loaded, "step2 fix: token-ended game reloads for the replacement case");
            Check(gameEnd.kind == GameEndKind::ImportedResult && gameEnd.imported == PgnLoadedEndingKind::WhiteWins, "step2 fix: gameEnd carries the imported result kind");
            SetGameStatus(GS_TC_SET); // a later status replaces GS_PGN_LOADED outright
            string t, sb; GameOverParts(t, sb);
            eq(t, "White wins", "step2 fix: panel title survives the loaded status being replaced");
            eq(sb, "final result imported from PGN", "step2 fix: panel reason survives the loaded status being replaced");
            f = fopen("game.pgn", "wb"); fputs("1. e4 e5 1/2-1/2\n", f); fclose(f);
            Check(LoadPGN() == PgnLoadResult::Loaded, "step2 fix: draw-token game loads");
            Check(gameEnd.imported == PgnLoadedEndingKind::Draw, "step2 fix: gameEnd carries the imported draw");
            SetGameStatus(GS_MUSIC_NO_RESPONSE);
            GameOverParts(t, sb);
            eq(t, "Draw", "step2 fix: imported draw title survives replacement"); eq(sb, "final result imported from PGN", "step2 fix: imported draw reason survives replacement");
        }
        {
            FILE* f = fopen("game.pgn", "wb"); fputs("1. e4 Zz9\n", f); fclose(f);
            Check(LoadPGN() != PgnLoadResult::Loaded, "step2 pgn: a bad SAN fails the load");
            Check(gameStatus.code == GS_PGN_FAILED_AT && gameStatus.payload.count == 1 && gameStatus.payload.san == "Zz9", "step2 pgn: failed-at identity + payload");
        }
        {
            // review enter/exit preserves a resignation end (the backup wins): start from the loaded finished game above so the move log is real, then stand a resignation on it
            gameOver = true; gameResult = "0-1";
            SetGameStatus(GS_RESIGNED); gameStatus.payload.side = Side::Black;
            gameEnd.kind = GameEndKind::Resignation; gameEnd.side = Side::Black;
            EnterReview(); ShowPly(0); ExitReview();
            Check(gameStatus.code == GS_RESIGNED && gameEnd.kind == GameEndKind::Resignation && gameEnd.side == Side::Black, "step2: review round-trip preserves the resignation status + gameEnd");
            Restart();
        }
        {
            // DismissIfPost matches on (identity, payload): a payload mismatch leaves the note standing
            PawnStateRef().lang = 0;
            PawnPostPayload pm; pm.choice = PCHOICE_MUSIC;
            PawnPostPayload pg; pg.choice = PCHOICE_GUIDE;
            PawnStatusPost(POST_CHOICE_SAVE_FAILED, pm);
            PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, pg);
            eq(string(PawnStatusView()), "music choice could not be saved", "step2: DismissIfPost with another choice's payload leaves the note");
            PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, pm);
            eq(string(PawnStatusView()), "", "step2: DismissIfPost with the own payload clears it");
            // F6: naming the derived reset-arm identity can never retire the derived condition (the genuine-condition half stands in pawn_tests beside the ARM fixtures - the arm state is pawn session state)
            PawnStatusDismissIfPost(POST_COND_RESET_ARM);
            eq(string(PawnStatusView()), "", "step2: DismissIfPost(POST_COND_*) reaches only the transient store (F6)");
            // Step 2 fix round: a derived identity can never be STORED either - posting one plants nothing (a stored POST_COND_* would render its text here, no condition standing)
            PawnStatusPost(POST_COND_RESET_ARM);
            eq(string(PawnStatusView()), "", "step2 fix: PawnStatusPost rejects POST_COND_RESET_ARM (nothing stored)");
            PawnStatusPost(POST_COND_TOUR_PAUSED);
            eq(string(PawnStatusView()), "", "step2 fix: PawnStatusPost rejects POST_COND_TOUR_PAUSED (nothing stored)");
        }
        {
            // descriptions through the table: the Settings language row carries the NEW D-SET-10 text
            eq(string(PawnSettingsRowDesc(6)), string(UiStringIn(UIS_D_SET_LANGUAGE, 0)), "step2: Settings row 6 description is the table's D-SET-10 (the language row's text, at its Step 3 home)");
            eq(string(UiStringIn(UIS_D_SET_LANGUAGE, 0)), "The language of the whole game - menus, buttons and the Guider. When you change it, the Guider speaks a line first; everything switches once he finishes.", "step2: D-SET-10 English is the census text, not the old Guider sentence");
            string txt; int vis = -1, cost = -1; string note;
            GraphicsRowDesc(18, txt, vis, cost, note);
            eq(txt, string(UiStringIn(UIS_D_GFX_18, 0)), "step2: Graphics row 18 description is D-GFX-18");
            GraphicsRowDesc(19, txt, vis, cost, note);
            eq(txt, string(UiStringIn(UIS_D_GFX_19, 0)), "step2: Graphics row 19 description is the meters legend");
            // the rbuf[220] audit, as a standing check: every case-8 format composition in both languages, worst-case 5-digit sizes, fits the 512-byte composition buffer with room to spare - and the Arabic ones would have been at risk in the old 220
            int worst = 0;
            const UiStrId fmt8[4] = { UIS_D_GFX_08A, UIS_D_GFX_08B, UIS_D_GFX_08E, UIS_D_GFX_08F };
            for (int lang = 0; lang <= 1; lang++)
                for (int k = 0; k < 4; k++) {
                    char probe[512];
                    snprintf(probe, sizeof(probe), UiStringIn(fmt8[k], lang), 19200, 10800, 19200, 10800);
                    int len = (int)strlen(probe);
                    if (len > worst) worst = len;
                }
            Check(worst > 0 && worst < 512, "step2: case-8 compositions fit the std::string-era buffer (worst measured in the report)");
        }
        {
            // Step 2 fix round: wrapping packs LOGICAL words - a wrapped Arabic paragraph keeps its reading order across lines (the Step 2 build packed the visual-order string, which put the ending on line 1)
            auto splitWords = [](const string& t) {
                vector<string> ws; size_t i = 0;
                while (i <= t.size()) { size_t j = t.find(' ', i); ws.push_back(t.substr(i, j == string::npos ? string::npos : j - i)); if (j == string::npos) break; i = j + 1; }
                return ws;
            };
            // walk the stored (shaped) lines: each line's tokens, read back-to-front, must be the shaped forms of the next logical words, in order
            auto checkOrder = [&](const vector<string>& stored, const vector<string>& logical, const char* what) {
                size_t k = 0; bool ok = true;
                for (const string& line : stored) {
                    vector<string> toks = splitWords(line);
                    for (int ti = (int)toks.size() - 1; ti >= 0 && ok; ti--) {
                        if (k >= logical.size() || toks[ti] != PawnShapeVisualShared(logical[k])) ok = false;
                        else k++;
                    }
                }
                Check(ok && k == logical.size(), what);
            };
            const string arPara = "القطة الصغيرة تجلس فوق الحصيرة الزرقاء الكبيرة بينما تشرق الشمس خلف التلال البعيدة وترسم ظلالا طويلة فوق الأرض الرطبة الهادئة";
            vector<string> arWords = splitWords(arPara);
            PawnStateRef().lang = 1;
            vector<string> subLines;
            int sn = WrapSubtitleLines(arPara, 700, 700, subLines);
            Check(sn >= 2, "step2 fix wrap: the Arabic paragraph wraps to at least two subtitle lines");
            checkOrder(subLines, arWords, "step2 fix wrap: subtitle lines keep the logical word order (line 1 holds the beginning)");
            string dlines[2];
            int dn = WrapDescLines(arPara, 684, 700, 700, dlines); // a width at which this paragraph takes exactly the two stored lines
            Check(dn == 2, "step2 fix wrap: the Arabic paragraph wraps to two description lines");
            if (dn >= 2) checkOrder(vector<string>(dlines, dlines + 2), arWords, "step2 fix wrap: description lines keep the logical word order");
            PawnStateRef().lang = 0;
            // English controls: byte-identical rejoin (RowVisual is the identity, so the stock wrap is untouched)
            const string enPara = "by mutual agreement after a very long and hard-fought endgame struggle with no progress and many attempts";
            vector<string> enSub;
            int en = WrapSubtitleLines(enPara, 700, 700, enSub);
            string rejoined;
            for (const string& L : enSub) rejoined += (rejoined.empty() ? "" : " ") + L;
            Check(en >= 2 && rejoined == enPara, "step2 fix wrap: the English subtitle control rejoins byte-identically");
            string edlines[2];
            int edn = WrapDescLines(enPara, 564, 700, 700, edlines); // a width at which this paragraph takes exactly the two stored lines
            string erejoined;
            for (int li = 0; li < edn && li < 2; li++) erejoined += (erejoined.empty() ? "" : " ") + edlines[li];
            Check(edn == 2 && erejoined == enPara, "step2 fix wrap: the English description control rejoins byte-identically");
        }
        {
            // gap G5: the ratified Arabic for the confirmation-save status - exact text, byte size, and fit on the notice panel's own wrap
            eq(string(UiStringIn(UIS_RES_B14, 0)), "Could not save the confirmation - reverted.", "step2 fix: G5 English verbatim");
            eq(string(UiStringIn(UIS_RES_B14, 1)), "تعذّر حفظ تأكيد دقة العرض؛ تم التراجع عن التغيير.", "step2 fix: G5 Arabic is the ratified wording");
            ResStatus rs; rs.code = RS_CONFIRM_SAVE_REVERTED;
            string disp = ResStatusDisplayIn(rs, 1);
            Check(disp.size() > 0 && disp.size() < 512, "step2 fix: G5 Arabic byte length is sane (no fixed buffer on its display path)");
            PawnStateRef().lang = 1;
            vector<string> lines;
            int n = WrapSubtitleLines(disp, 700, 700, lines);
            bool fits = n >= 1;
            for (const string& L : lines) if (UITextWidthAtSize(L.c_str(), 14, 0, 700, 700) > 412.6f) fits = false;
            Check(fits, "step2 fix: G5 Arabic wraps inside the notice panel's inner width");
            PawnStateRef().lang = 0;
        }
    }

    // ---- Batch 1B fix round: StartGame + config keys under a session ----
    {
        ui = UI_GAME; paused = false; reviewing = false; promoPending = false;
        aiEnabled = false; aiPlaysWhite = false; tcIndex = 0; aiLevel = 1;
        Check(OnlineHostBegin(0, 0, 51998, false, ""), "1b-fix: LAN host session begins (ui)");
        SetGameStatus(GS_NONE);
        StartGame(true);
        Check(!aiEnabled && gameStatus.code == GS_ONLINE_LOCKED,
              "1b-fix: StartGame refused with locked status, config unchanged");
        OnKeyboard('a', 0, 0);
        Check(!aiEnabled && gameStatus.code == GS_ONLINE_LOCKED,
              "1b-fix: AI toggle key refused, config unchanged");
        OnKeyboard('c', 0, 0);
        Check(!aiPlaysWhite, "1b-fix: AI colour key refused, config unchanged");
        OnKeyboard('k', 0, 0);
        Check(tcIndex == 0, "1b-fix: time-control key refused, config unchanged");
        OnKeyboard('3', 0, 0);
        Check(aiLevel == 1, "1b-fix: difficulty key refused, config unchanged");
        OnlineShutdown();
        ui = UI_MENU; menuPage = MenuPage::Main;
    }


    // ---- Batch 1C: pause Reconnect row + EN/AR strings ----
    {
        // Joiner PeerGone: row 4 is Reconnect, row 5 Leave.
        gOnline = OnlineGameState{};
        gOnline.role = OnlineRole::Joiner;
        gOnline.phase = OnlinePhase::PeerGone;
        gOnline.peerGone = true;
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_RECONNECT, 0),
              "1c-ui: joiner PeerGone pause row is Reconnect");
        Check(PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1c-ui: joiner PeerGone pause keeps Leave session");
        // Attempt in progress: row reports progress, activation
        // is a no-op (no duplicate reconnect, pause stays up).
        gOnline.reconnecting = true;
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_RECONNECTING, 0),
              "1c-ui: attempt in progress label");
        paused = true; pauseSel = 4;
        PauseSyncSelection(); // 3B-interaction: Reconnecting is information, selection falls back visibly
        Check(pauseSel == 0 && paused && gOnline.reconnecting,
              "1c-ui: duplicate Reconnect activation refused (row non-selectable, fallback Resume)");
        // Host PeerGone: no Reconnect row, Leave only.
        gOnline.role = OnlineRole::Host;
        gOnline.reconnecting = false;
        Check(PauseRowLabel(4) == UiStringIn(UIS_PAUSE_RESTART, 0),
              "1c-ui: host PeerGone has no Reconnect row");
        Check(PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1c-ui: host PeerGone pause keeps Leave session");
        // Live joiner: unchanged rows.
        gOnline.role = OnlineRole::Joiner;
        gOnline.phase = OnlinePhase::InGame;
        gOnline.peerGone = false;
        Check(PauseRowLabel(4) == UiStringIn(UIS_PAUSE_RESTART, 0),
              "1c-ui: live game pause rows unchanged");
        gOnline = OnlineGameState{};
        paused = false;
        // New strings: EN/AR parity, byte-length sane for the
        // composed HUD buffer, and pause-row labels fit the
        // shell panel inner width at menu size in both languages.
        const UiStrId ids[] = {UIS_ON_RECONNECTING, UIS_ON_SYNCING,
                               UIS_ON_PEER_GONE_JOINER, UIS_ON_LEGACY,
                               UIS_ON_RECONNECT_FIRST,
                               UIS_ON_WAITING_ELAPSED};
        bool parity = true, bytesOk = true;
        for (UiStrId id : ids) {
            const char* en = UiStringIn(id, 0);
            const char* ar = UiStringIn(id, 1);
            if (!en[0] || !ar[0]) parity = false;
            if (strlen(en) >= 200 || strlen(ar) >= 200) bytesOk = false;
        }
        Check(parity, "1c-ui: new strings present EN+AR");
        Check(bytesOk, "1c-ui: new strings byte-length within HUD buffer");
        ShellLayout L = ComputeShellLayout(1280, 800, 2);
        bool fit = true;
        for (int lang = 0; lang <= 1; lang++) {
            PawnStateRef().lang = lang;
            string row = RowVisual(UiString(UIS_ON_RECONNECTING));
            if (UITextWidthAtSize(row.c_str(), MENU_TEXT_SIZE, 0, 1280, 800) >
                (L.px1 - L.px0 - 48 * L.s)) fit = false;
        }
        PawnStateRef().lang = 0;
        Check(fit, "1c-ui: Reconnecting pause label fits panel EN+AR");
        // Desync HUD is role-aware (1C fix round): joiner gets
        // the Reconnect instruction; host gets desync +
        // waiting/elapsed and never the Reconnect instruction.
        // Asserted in both languages on the composed text.
        for (int lang = 0; lang <= 1; lang++) {
            PawnStateRef().lang = lang;
            gOnline = OnlineGameState{};
            gOnline.phase = OnlinePhase::PeerGone;
            gOnline.peerGone = true;
            gOnline.status = OnlineStatus::Desync;
            gOnline.peerGoneSinceMs = 1000;
            string desync = UiStringIn(UIS_ON_DESYNC, lang);
            string recon = UiStringIn(UIS_ON_PEER_GONE_JOINER, lang);
            gOnline.role = OnlineRole::Joiner;
            string joinerText = OnlinePeerGoneHudText(61000);
            Check(joinerText.find(desync) != string::npos &&
                  joinerText.find(recon) != string::npos,
                  lang ? "1c-fix-ui: joiner Desync HUD instructs Reconnect (AR)"
                       : "1c-fix-ui: joiner Desync HUD instructs Reconnect (EN)");
            gOnline.role = OnlineRole::Host;
            string hostText = OnlinePeerGoneHudText(61000);
            Check(hostText.find(desync) != string::npos &&
                  hostText.find(recon) == string::npos &&
                  hostText.find("1:00") != string::npos,
                  lang ? "1c-fix-ui: host Desync HUD waits with elapsed (AR)"
                       : "1c-fix-ui: host Desync HUD waits with elapsed (EN)");
        }
        PawnStateRef().lang = 0;
        gOnline = OnlineGameState{};
    }


    // ---- Batch 1D: Finished rows, Leave confirmation, HUD ----
    {
        auto fakeOnline = [&](OnlineRole role, OnlinePhase phase,
                              OnlineStatus status, bool gone) {
            gOnline = OnlineGameState{};
            gOnline.role = role;
            gOnline.phase = phase;
            gOnline.status = status;
            gOnline.peerGone = gone;
            gOnline.peerState = gone ? OnlinePeerState::Gone
                                     : OnlinePeerState::Live;
            gOnline.peerGoneSinceMs = 1000;
            gameOver = phase == OnlinePhase::Finished;
        };
        // Finished pause rows (D2): one Leave, row 4 by state.
        fakeOnline(OnlineRole::Host, OnlinePhase::Finished,
                   OnlineStatus::GameFinished, false);
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_GAME_FINISHED, 0) &&
              PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1d-ui: finished connected host rows");
        fakeOnline(OnlineRole::Joiner, OnlinePhase::Finished,
                   OnlineStatus::GameFinished, false);
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_GAME_FINISHED, 0),
              "1d-ui: finished connected joiner row 4 info");
        fakeOnline(OnlineRole::Joiner, OnlinePhase::Finished,
                   OnlineStatus::PeerGone, true);
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_RECONNECT, 0),
              "1d-ui: finished disconnected joiner keeps Reconnect");
        fakeOnline(OnlineRole::Joiner, OnlinePhase::Finished,
                   OnlineStatus::HostEnded, true);
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_GAME_FINISHED, 0),
              "1d-ui: no Reconnect after HostEnded");
        fakeOnline(OnlineRole::Host, OnlinePhase::Finished,
                   OnlineStatus::PeerLeft, true);
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_GAME_FINISHED, 0),
              "1d-ui: host finished+gone row 4 info, never Reconnect");
        // Row 4 info is non-selectable (3B-interaction C5):
        // selection reconciles to the first actionable row.
        paused = true; pauseSel = 4;
        PauseSyncSelection();
        Check(paused && pauseSel == 0 && gOnline.phase == OnlinePhase::Finished,
              "1d-ui: Game finished row is non-interactive");
        // Leave from Finished is immediate (no confirmation).
        ui = UI_GAME; paused = true; pauseSel = 5;
        PauseActivate();
        Check(!OnlineSessionActive() && ui == UI_MENU && !paused,
              "1d-ui: Leave from Finished immediate");
        gameOver = false;

        // Two-step Leave confirmation (unfinished game).
        fakeOnline(OnlineRole::Host, OnlinePhase::InGame,
                   OnlineStatus::Connected, false);
        ui = UI_GAME; paused = true; pauseSel = 5;
        Check(PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1d-ui: leave row plain before arming");
        PauseActivate();
        Check(OnlineSessionActive() && paused &&
              PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE_CONFIRM, 0),
              "1d-ui: first press arms with consequence");
        OnKeyboard(27, 0, 0);  // Esc cancels, pause stays
        Check(paused && OnlineSessionActive() &&
              PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1d-ui: Esc disarms confirmation");
        PauseActivate();  // arm again
        OnSpecial(GLUT_KEY_DOWN, 0, 0);  // focus change disarms
        Check(PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1d-ui: focus change disarms confirmation");
        pauseSel = 5;
        PauseActivate();  // arm
        gOnline.status = OnlineStatus::PeerGone;  // state change
        gOnline.phase = OnlinePhase::PeerGone;
        gOnline.peerGone = true;
        Check(PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0) &&
              OnlineSessionActive(),
              "1d-ui: state change disarms confirmation");
        PauseActivate();  // arm in PeerGone
        Check(PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE_CONFIRM, 0),
              "1d-ui: PeerGone leave also confirms");
        PauseActivate();  // second press leaves
        Check(!OnlineSessionActive() && ui == UI_MENU,
              "1d-ui: second press leaves session");

        // HUD failure reasons + finished variants, EN+AR.
        for (int lang = 0; lang <= 1; lang++) {
            PawnStateRef().lang = lang;
            string recon = UiStringIn(UIS_ON_PEER_GONE_JOINER, lang);
            struct { OnlineStatus st; UiStrId id; const char* n; }
            reasons[] = {
                {OnlineStatus::AuthFailed, UIS_ON_AUTH_FAILED, "auth"},
                {OnlineStatus::ConnectFailed, UIS_ON_CONNECT_FAILED, "connect"},
                {OnlineStatus::Rejected, UIS_ON_REJECTED, "rejected"},
            };
            for (auto& r : reasons) {
                fakeOnline(OnlineRole::Joiner, OnlinePhase::PeerGone,
                           r.st, true);
                string txt = OnlinePeerGoneHudText(61000);
                Check(txt.find(UiStringIn(r.id, lang)) != string::npos &&
                      txt.find(recon) != string::npos,
                      lang ? "1d-ui: joiner failure reason HUD (AR)"
                           : "1d-ui: joiner failure reason HUD (EN)");
            }
            fakeOnline(OnlineRole::Joiner, OnlinePhase::PeerGone,
                       OnlineStatus::PeerGone, true);
            Check(OnlinePeerGoneHudText(61000) == recon,
                  lang ? "1d-ui: generic PeerGone HUD unchanged (AR)"
                       : "1d-ui: generic PeerGone HUD unchanged (EN)");
            fakeOnline(OnlineRole::Host, OnlinePhase::Finished,
                       OnlineStatus::PeerGone, true);
            string hostTxt = OnlinePeerGoneHudText(61000);
            Check(hostTxt.find(UiStringIn(UIS_ON_GAME_FINISHED, lang)) != string::npos &&
                  hostTxt.find("1:00") != string::npos &&
                  hostTxt.find(recon) == string::npos,
                  lang ? "1d-ui: host finished awaiting HUD (AR)"
                       : "1d-ui: host finished awaiting HUD (EN)");
            fakeOnline(OnlineRole::Joiner, OnlinePhase::Finished,
                       OnlineStatus::HostEnded, true);
            string endTxt = OnlinePeerGoneHudText(61000);
            Check(endTxt == UiStringIn(UIS_ON_HOST_ENDED, lang),
                  lang ? "1d-ui: HostEnded HUD final (AR)"
                       : "1d-ui: HostEnded HUD final (EN)");
            fakeOnline(OnlineRole::Host, OnlinePhase::Finished,
                       OnlineStatus::PeerLeft, true);
            Check(OnlinePeerGoneHudText(61000) ==
                      UiStringIn(UIS_ON_PEER_LEFT, lang),
                  lang ? "1d-ui: PeerLeft HUD (AR)"
                       : "1d-ui: PeerLeft HUD (EN)");
        }
        PawnStateRef().lang = 0;
        gameOver = false;
        gOnline = OnlineGameState{};

        // New strings parity + confirm label fits panel EN+AR.
        const UiStrId ids[] = {UIS_ON_PEER_LEFT, UIS_ON_GAME_FINISHED,
                               UIS_ON_LEAVE_CONFIRM, UIS_ON_FINISHED_LEAVE,
                               UIS_GO_HINT_ONLINE, UIS_ON_REJECTED};
        bool parity = true, bytesOk = true;
        for (UiStrId id : ids) {
            if (!UiStringIn(id, 0)[0] || !UiStringIn(id, 1)[0])
                parity = false;
            if (strlen(UiStringIn(id, 0)) >= 200 ||
                strlen(UiStringIn(id, 1)) >= 200) bytesOk = false;
        }
        Check(parity && bytesOk, "1d-ui: new strings EN+AR, byte-sane");
        ShellLayout L = ComputeShellLayout(1280, 800, 2);
        bool fit = true;
        for (int lang = 0; lang <= 1; lang++) {
            PawnStateRef().lang = lang;
            string row = RowVisual(UiString(UIS_ON_LEAVE_CONFIRM));
            if (UITextWidthAtSize(row.c_str(), MENU_TEXT_SIZE, 0, 1280, 800) >
                (L.px1 - L.px0 - 48 * L.s)) fit = false;
        }
        PawnStateRef().lang = 0;
        Check(fit, "1d-ui: Leave confirmation label fits panel EN+AR");

        // AI safeguard: restored aiEnabled never moves on the
        // online board; a local StartGame owns the board again.
        Restart();
        boardFromOnline = true;
        aiEnabled = true; aiPlaysWhite = true;
        aiPending = true; aiAfterAnim = false;
        ui = UI_GAME; paused = false; reviewing = false;
        OnTimer(0);
        Check(!AIThinkBusy() && moveLog.empty(),
              "1d-ui: AI does not think on abandoned online board");
        playAsBlack = true;
        StartGame(true);
        Check(!boardFromOnline && aiEnabled && aiPlaysWhite &&
              aiPending,
              "1d-ui: local StartGame clears board ownership, AI armed");
        aiPending = false; aiEnabled = false; playAsBlack = false;
        Restart();
    }


    // ---- Batch 1D fix round: legacy / mode / retired rows ----
    {
        auto fakeOnline = [&](OnlineRole role, OnlinePhase phase,
                              OnlineStatus status, bool gone) {
            gOnline = OnlineGameState{};
            gOnline.role = role;
            gOnline.phase = phase;
            gOnline.status = status;
            gOnline.peerGone = gone;
            gOnline.peerState = gone ? OnlinePeerState::Failed
                                     : OnlinePeerState::Live;
            gOnline.peerGoneSinceMs = 1000;
            gameOver = phase == OnlinePhase::Finished;
        };
        auto onlineLabels = [&]() {
            string all;
            int n = OnlineStopCount();
            for (int i = 0; i < n; i++)
                all += OnlineRowLabel(i) + "|";
            return all;
        };
        string recon = UiStringIn(UIS_ON_RECONNECT, 0);
        // Legacy PeerGone: pause info row + Leave, Online page
        // explanation + Leave, no Reconnect anywhere, direct
        // manager call refused.
        fakeOnline(OnlineRole::Joiner, OnlinePhase::PeerGone,
                   OnlineStatus::LegacySession, true);
        onlineMode = 1;
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_LEGACY, 0) &&
              PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1d-fix-ui: PeerGone+Legacy pause rows, no Reconnect");
        paused = true; pauseSel = 4; PauseSyncSelection();
        Check(paused && pauseSel == 0 && OnlineSessionActive(),
              "1d-fix-ui: legacy pause row non-interactive");
        Check(onlineLabels().find(recon) == string::npos &&
              onlineLabels().find(UiStringIn(UIS_ON_LEGACY, 0)) != string::npos &&
              onlineLabels().find(UiStringIn(UIS_ON_LEAVE, 0)) != string::npos,
              "1d-fix-ui: PeerGone+Legacy Online page, no Reconnect");
        OnlineReconnect();
        Check(!gOnline.reconnecting &&
              gOnline.phase == OnlinePhase::PeerGone,
              "1d-fix-ui: direct Reconnect refused, PeerGone+Legacy");
        // Legacy Finished: same, row 4 stays Game finished.
        fakeOnline(OnlineRole::Joiner, OnlinePhase::Finished,
                   OnlineStatus::LegacySession, true);
        Check(PauseRowLabel(4) == UiStringIn(UIS_ON_GAME_FINISHED, 0) &&
              PauseRowLabel(5) == UiStringIn(UIS_ON_LEAVE, 0),
              "1d-fix-ui: Finished+Legacy pause rows, no Reconnect");
        Check(onlineLabels().find(recon) == string::npos &&
              onlineLabels().find(UiStringIn(UIS_ON_LEGACY, 0)) != string::npos,
              "1d-fix-ui: Finished+Legacy Online page, no Reconnect");
        OnlineReconnect();
        Check(!gOnline.reconnecting &&
              gOnline.phase == OnlinePhase::Finished,
              "1d-fix-ui: direct Reconnect refused, Finished+Legacy");
        gameOver = false;

        // Remotely retired live game: HUD text + pause info
        // row (both directions, EN+AR), activation no-op.
        for (int lang = 0; lang <= 1; lang++) {
            PawnStateRef().lang = lang;
            fakeOnline(OnlineRole::Joiner, OnlinePhase::Failed,
                       OnlineStatus::HostEnded, true);
            gOnline.remoteRetired = true; gameOver = false;
            Check(OnlinePeerGoneHudText(61000) ==
                      UiStringIn(UIS_ON_HOST_ENDED, lang) &&
                  PauseRowLabel(4) == UiStringIn(UIS_ON_HOST_ENDED, lang),
                  lang ? "1d-fix-ui: retired HostEnded HUD/row (AR)"
                       : "1d-fix-ui: retired HostEnded HUD/row (EN)");
            fakeOnline(OnlineRole::Host, OnlinePhase::Failed,
                       OnlineStatus::PeerLeft, true);
            gOnline.remoteRetired = true; gameOver = false;
            Check(OnlinePeerGoneHudText(61000) ==
                      UiStringIn(UIS_ON_PEER_LEFT, lang) &&
                  PauseRowLabel(4) == UiStringIn(UIS_ON_PEER_LEFT, lang),
                  lang ? "1d-fix-ui: retired PeerLeft HUD/row (AR)"
                       : "1d-fix-ui: retired PeerLeft HUD/row (EN)");
        }
        PawnStateRef().lang = 0;
        paused = true; pauseSel = 4; PauseSyncSelection();
        Check(paused && pauseSel == 0 && OnlineSessionActive() &&
              gOnline.phase == OnlinePhase::Failed,
              "1d-fix-ui: retired info row non-interactive");
        // Failed initial connection is NOT remote-retired:
        // no final-departure row is invented for it.
        fakeOnline(OnlineRole::Joiner, OnlinePhase::Failed,
                   OnlineStatus::ConnectFailed, true);
        gameOver = false;
        Check(!gOnline.remoteRetired &&
              PauseRowLabel(4) == UiStringIn(UIS_PAUSE_RESTART, 0),
              "1d-fix-ui: failed initial connection not retired");

        // Mutation boundaries incl. StartGame under the
        // retired state (online suite proves the other five
        // after actual remote departures).
        gOnline = OnlineGameState{};
        Restart();
        {
            Move m; m.from = 52; m.to = 36; m.promo = 0;
            m.isEP = false; m.isCastleK = m.isCastleQ = false;
            DoMove(m, true, PAWN_SRC_PLAYER);
        }
        fakeOnline(OnlineRole::Host, OnlinePhase::Failed,
                   OnlineStatus::PeerLeft, true);
        gOnline.remoteRetired = true; gameOver = false;
        aiEnabled = false; ui = UI_GAME;
        {
            Move m; m.from = 12; m.to = 28; m.promo = 0;
            m.isEP = false; m.isCastleK = m.isCastleQ = false;
            DoMove(m, true, PAWN_SRC_PLAYER);
        }
        Undo(); Restart();
        bool pgnBlocked = ParsePGN("1. d4 d5") == PgnLoadResult::OnlineLocked;
        EnterReview();
        StartGame(true);
        Check(moveLog.size() == 1 && pgnBlocked && !reviewing &&
              !aiEnabled && OnlineSessionActive(),
              "1d-fix-ui: all mutation boundaries blocked when retired");
        gOnline = OnlineGameState{};
        Restart();

        // Mode switch cannot bypass Leave confirmation:
        // first activation (Enter path) arms only, second
        // leaves and only then flips the mode.
        fakeOnline(OnlineRole::Host, OnlinePhase::InGame,
                   OnlineStatus::Connected, false);
        onlineMode = 0; onlineSel = 0;
        ui = UI_MENU; menuPage = MenuPage::Online;
        OnlineActivate();
        Check(OnlineSessionActive() && onlineMode == 0 &&
              OnlineRowLabel(0) ==
                  UiStringIn(UIS_ON_LEAVE_CONFIRM, 0),
              "1d-fix-ui: Mode first press arms, session intact");
        OnlineActivate();
        Check(!OnlineSessionActive() && onlineMode == 1,
              "1d-fix-ui: Mode second press leaves, then switches");
        // Arrow/adjust path shares the confirmation.
        fakeOnline(OnlineRole::Joiner, OnlinePhase::PeerGone,
                   OnlineStatus::PeerGone, true);
        onlineMode = 1; onlineSel = 0;
        OnlineAdjust(1);
        Check(OnlineSessionActive() && onlineMode == 1,
              "1d-fix-ui: Mode arrow first press arms only");
        LeaveDisarm();
        gOnline = OnlineGameState{};
        onlineMode = 0; gameOver = false; paused = false;
        ui = UI_MENU; menuPage = MenuPage::Main;
    }

    // Batch 2A L6: every adjust family surfaces save failure, value stands.
    {
        namespace fs=std::filesystem; std::error_code ec;
        auto squat=[&](){ fs::create_directory(SettingsTmpPath(),ec); };
        auto unsquat=[&](){ fs::remove_all(SettingsTmpPath(),ec); };
        squat(); ui=UI_MENU; menuPage=MenuPage::Main; settings.rich=true; MenuSetLook(false);
        Check(!settings.rich && PersistenceSaveFailed(), "2A L6 Look family save failure surfaced value stands"); unsquat(); SaveSettingsOrStatus();
        squat(); menuPage=MenuPage::NewGame; newGameSel=6; int sc=settings.scene; MenuAdjust(1);
        Check(settings.scene!=sc && PersistenceSaveFailed(), "2A L6 NewGame scene family save failure"); unsquat(); SaveSettingsOrStatus();
        squat(); ui=UI_SETTINGS; settingsSel=1; settings.sfxVol=50; int sfx=settings.sfxVol; SettingsAdjust(1);
        Check(settings.sfxVol!=sfx && PersistenceSaveFailed(), "2A L6 Settings family save failure"); unsquat(); SaveSettingsOrStatus();
        squat(); ui=UI_GRAPHICS; graphicsSel=1; int sh=settings.shadows; GraphicsAdjust(1);
        Check(settings.shadows!=sh && PersistenceSaveFailed(), "2A L6 Graphics family save failure"); unsquat(); SaveSettingsOrStatus();
        squat(); ui=UI_GAME; bool panel=settings.panel; OnKeyboard('\t',0,0);
        Check(settings.panel!=panel && PersistenceSaveFailed(), "2A L6 in-game Tab family save failure"); unsquat(); SaveSettingsOrStatus();
        Check(!PersistenceSaveFailed(), "2A L6 success clears standing failure");
        // L11 compile-time gate: this TU defines the macro before
        // including ui.cpp, so validator body exists HERE; release
        // ui.cpp compile (no macro, verified separately) has empty
        // bodies. No env var is involved.
        auto cwdBefore=fs::current_path();
#ifdef STAUNTON_VALIDATE_PHASE4
        ValidatePhase4();
        Check(fs::current_path()==cwdBefore, "2A-fix L11 macro build validator runs + restores cwd; release body compile-gated");
#else
        Check(false, "2A-fix L11 ui_tests must define STAUNTON_VALIDATE_PHASE4");
#endif
    }

    // ---------- Batch 2B: menu/keyboard AI contract, strings, HUD rows ----------
    {
        auto eq = [](const string& got, const string& want, const char* what) {
            if (got != want) printf("  2B mismatch (%s):\n    got  [%s]\n    want [%s]\n", what, got.c_str(), want.c_str());
            Check(got == want, what);
        };
        auto writePgn = [](const char* bytes) {
            FILE* f = fopen("game.pgn", "wb");
            if (f) { fputs(bytes, f); fclose(f); }
        };
        PawnStateRef().lang = 0;
        // refusal identities render named EN/AR, never display-text logic
        {
            struct Row { PgnRefusalReason reason; const char* en; };
            const Row rows[] = {
                {PgnRefusalReason::SetupInvalid, "PGN load failed - the set-up position (FEN) is invalid - your game was kept"},
                {PgnRefusalReason::ConflictingResult, "PGN load failed - the result contradicts the game - your game was kept"},
                {PgnRefusalReason::MultipleGames, "PGN load failed - the file holds more than one game - your game was kept"},
                {PgnRefusalReason::Variant, "PGN load failed - this chess variant is not supported - your game was kept"},
                {PgnRefusalReason::TooLarge, "PGN load failed - the file is too large - your game was kept"},
                {PgnRefusalReason::ReadFailed, "PGN load failed - the file could not be read - your game was kept"},
            };
            bool enOk = true, arOk = true;
            for (size_t k = 0; k < sizeof(rows) / sizeof(rows[0]); k++) {
                GameStatus g; g.code = GS_PGN_REFUSED; g.payload.pgnReason = rows[k].reason;
                if (GameStatusDisplayIn(g, GameEndState(), 0) != rows[k].en) enOk = false;
                string ar = GameStatusDisplayIn(g, GameEndState(), 1);
                if (ar.empty() || ar == rows[k].en) arOk = false;
            }
            Check(enOk, "2B D9: every refusal reason renders its named EN status");
            Check(arOk, "2B D10: every refusal reason renders an AR status");
            eq(PawnPostDisplayIn(POST_PGN_LOAD_FAILED, PawnPostPayload(), 0),
               "PGN load failed - your game was kept", "2B L3: generic load-failure pawn post EN");
            Check(PawnPostDisplayIn(POST_PGN_LOAD_FAILED, PawnPostPayload(), 1) !=
                  PawnPostDisplayIn(POST_PGN_LOAD_FAILED, PawnPostPayload(), 0),
                  "2B L3: generic load-failure pawn post AR");
            eq(PawnPostDisplayIn(POST_PGN_NOT_FOUND, PawnPostPayload(), 0),
               "game.pgn not found", "2B D8: not-found post no longer claims next to the game");
        }
        // HUD rows number from the setup origin
        Check(ParsePGN("[SetUp \"1\"]\n[FEN \"4k3/8/8/8/8/8/8/4K2R b - - 0 23\"]\n\n23... Kd7 24. Rh7+ Ke6") == PgnLoadResult::Loaded,
              "2B HUD: black-first FEN game loads for row numbering");
        {
            vector<string> rows = HudMoveRows();
            Check(rows.size() == 2 && rows[0] == "23...  Kd7" && rows[1] == "24.  Rh7+    Ke6",
                  "2B D1: HUD rows open 23... then 24. for a black-first setup");
        }
        // menu load failure: AI preserved, generic post (never not-found)
        Restart();
        Check(ParsePGN("1. e4") == PgnLoadResult::Loaded, "2B L3: setup AI-to-move game");
        aiEnabled = true; aiPlaysWhite = false; aiPending = true; aiWait = 0.3f;
        writePgn("1. d4 Blah\n");
        ui = UI_MENU; menuPage = MenuPage::Main; mainMenuSel = 3;
        PawnStatusDismiss();
        MenuActivate();
        Check(aiEnabled && aiPending && aiWait == 0.3f && moveLog.size() == 1,
              "2B L3: menu load failure preserves aiEnabled/aiPending exactly");
        eq(string(PawnStatusView()), "PGN load failed - your game was kept",
           "2B L3: malformed menu load posts generic failure, not not-found");
        // menu not-found: its own post, AI preserved
        remove("game.pgn");
        PawnStatusDismiss();
        MenuActivate();
        Check(aiEnabled && aiPending, "2B L3: menu not-found preserves AI");
        eq(string(PawnStatusView()), "game.pgn not found",
           "2B L3: absent file keeps the not-found post");
        // menu load success: AI off, pending cleared, game page
        writePgn("1. d4 d5\n");
        MenuActivate();
        Check(!aiEnabled && !aiPending && !aiAfterAnim && ui == UI_GAME && moveLog.size() == 2,
              "2B D6: menu load success turns AI off and clears pending");
        // keyboard L success preserves AI and arms pending for AI to move
        aiEnabled = true; aiPlaysWhite = false; aiPending = false;
        writePgn("1. c4\n");
        ui = UI_GAME; paused = false;
        OnKeyboard('l', 0, 0);
        Check(aiEnabled && aiPending && moveLog.size() == 1,
              "2B D6: keyboard L success preserves AI, arms aiPending");
        // keyboard L failure changes nothing
        writePgn("1. g3 Blah\n");
        aiWait = 0.25f;
        OnKeyboard('l', 0, 0);
        Check(aiEnabled && aiPending && aiWait == 0.25f && moveLog.size() == 1,
              "2B D6: keyboard L failure preserves AI state exactly");
        aiEnabled = false; aiPending = false;
        remove("game.pgn"); remove("game.pgn.bak");
        Restart();
        ui = UI_MENU; menuPage = MenuPage::Main;
    }


    // ---- Batch 3A pixel-truth: longest online status EN/AR at
    // three sizes, ink containment from framebuffer pixels
    // (differential vs an empty draw), PPM captures written. ----
    {
        glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB);
        glutInitWindowSize(1600, 900);
        glutCreateWindow("batch3a-pixel");
        UITextInit();
        const int sizes[3][2] = {{700,700},{1280,720},{1536,864}};
        const UiStrId ids[2] = { UIS_ON_MANUAL_FWD, UIS_ON_ADDR_MISMATCH };
        for (int si = 0; si < 3; si++) for (int lg = 0; lg < 2; lg++) {
            int w = sizes[si][0], h = sizes[si][1];
            winW = w; winH = h; PawnStateRef().lang = lg;
            glViewport(0, 0, w, h);
            auto render = [&](const string& logical) {
                glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
                glMatrixMode(GL_PROJECTION); glLoadIdentity(); gluOrtho2D(0,w,0,h);
                glMatrixMode(GL_MODELVIEW); glLoadIdentity();
                float s = UiLayoutScaleFor(w,h);
                if (!logical.empty())
                    DrawFittedCentered(w/2.0f, h/2.0f, 19, 13, 404.0f*s, 17.0f*s, 0,
                                       1,1,1, logical);
                glFinish();
                vector<unsigned char> px((size_t)w*h*3);
                glReadBuffer(GL_BACK);
                glReadPixels(0,0,w,h,GL_RGB,GL_UNSIGNED_BYTE,px.data());
                return px;
            };
            string logical = UiStringIn(ids[lg], lg);
            auto withText = render(logical);
            auto empty = render("");
            int minX=w,maxX=-1,minY=h,maxY=-1; long ink=0;
            for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
                size_t o=((size_t)y*w+x)*3;
                if (abs((int)withText[o]-(int)empty[o])>24) {
                    ink++; if(x<minX)minX=x; if(x>maxX)maxX=x; if(y<minY)minY=y; if(y>maxY)maxY=y;
                }
            }
            float s = UiLayoutScaleFor(w,h);
            float wash0 = w/2.0f - 202.0f*s, wash1 = w/2.0f + 202.0f*s;
            printf("[batch3a-pixel] %dx%d lang=%d ink=%ld bbox x %d..%d wash %.0f..%.0f y %d..%d\n",
                   w,h,lg,ink,minX,maxX,wash0,wash1,minY,maxY);
            Check(ink > 200, "3A pixel: status ink present");
            Check(minX >= wash0-2 && maxX <= wash1+2, "3A pixel: status ink contained in wash span");
            char fn[128]; snprintf(fn,sizeof(fn),"batch3a_%dx%d_lang%d.ppm",w,h,lg);
            FILE* f=fopen(fn,"wb");
            if (f) { fprintf(f,"P6\n%d %d\n255\n",w,h);
                for (int y=h-1;y>=0;y--) fwrite(&withText[(size_t)y*w*3],1,(size_t)w*3,f);
                fclose(f); }
        }
        PawnStateRef().lang = 0;
    }

    // ---- Batch 3A fix round: C6 HUD name floor/fallback (unit,
    // through the same HudNamePresent the clock plate draws with)
    // + real-surface pixel evidence (DrawMenu online status,
    // DrawMenu longest pawn post, DrawHUD max dynamic name). ----
    {
        string w24(24, 'W'), ar24, em24;
        for (int i = 0; i < 24; i++) { ar24 += u8"ش"; em24 += u8"😀"; }
        const string names[3] = {w24, ar24, em24};
        bool hudOk = true;
        const int hsizes[3][2] = {{700,700},{1280,720},{1536,864}};
        for (auto& sz : hsizes) for (int lg = 0; lg < 2; lg++) for (auto& nm : names)
            for (float avail : {300.0f, 150.0f, 80.0f, 40.0f, 0.0f, -25.0f}) {
                HudNamePresentation P = HudNamePresent(nm, avail, sz[0], sz[1], lg);
                if (P.size < 11.0f) hudOk = false;
                if (P.lines.empty()) hudOk = false;
                float lim = P.fallback ? P.spanW - 16.0f * UiLayoutScaleFor(sz[0], sz[1]) : P.spanW;
                for (auto& ln : P.lines)
                    if (UITextWidthAtSize(ln.c_str(), P.size, 0, sz[0], sz[1]) > lim + 0.6f) hudOk = false;
                if (avail <= 0 && !P.fallback) hudOk = false;
                if (!P.fallback && P.lines.size() > 2) hudOk = false; // in-plate drawing limit (fix round 2)
            }
        Check(hudOk, "3A fix C6: HUD name FitTextSizeIn floor 11, fallback contained, zero/negative avail defined (W/Arabic/emoji x24)");

        auto capture = [&](int w, int h, const std::function<void()>& draw) {
            winW = w; winH = h; glViewport(0, 0, w, h);
            glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT);
            draw();
            glFinish();
            vector<unsigned char> px((size_t)w*h*3);
            glReadBuffer(GL_BACK);
            glReadPixels(0,0,w,h,GL_RGB,GL_UNSIGNED_BYTE,px.data());
            return px;
        };
        auto diffBox = [&](const vector<unsigned char>& a, const vector<unsigned char>& b, int w, int h,
                           int& minX, int& maxX, int& minY, int& maxY, long& ink) {
            minX=w; maxX=-1; minY=h; maxY=-1; ink=0;
            for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
                size_t o=((size_t)y*w+x)*3;
                if (abs((int)a[o]-(int)b[o])>24 || abs((int)a[o+1]-(int)b[o+1])>24 || abs((int)a[o+2]-(int)b[o+2])>24) {
                    ink++; if(x<minX)minX=x; if(x>maxX)maxX=x; if(y<minY)minY=y; if(y>maxY)maxY=y;
                }
            }
        };
        auto brightBox = [&](const vector<unsigned char>& a, int w, int h, float rx0, float ry0, float rx1, float ry1,
                             int& minX, int& maxX, int& minY, int& maxY, long& ink) {
            minX=w; maxX=-1; minY=h; maxY=-1; ink=0;
            for (int y=0;y<h;y++) for (int x=0;x<w;x++) {
                if (x<rx0 || x>rx1 || y<ry0 || y>ry1) continue;
                size_t o=((size_t)y*w+x)*3;
                if (a[o]>180 && a[o+1]>180 && a[o+2]>160) {
                    ink++; if(x<minX)minX=x; if(x>maxX)maxX=x; if(y<minY)minY=y; if(y>maxY)maxY=y;
                }
            }
        };
        settings.uianim = false; // entrance fade completed: real surface at full opacity
        const int psizes[2][2] = {{700,700},{1280,720}};
        for (auto& sz : psizes) for (int lg = 0; lg < 2; lg++) {
            int w = sz[0], h = sz[1]; float s = UiLayoutScaleFor(w,h);
            PawnStateRef().lang = lg;
            int minX,maxX,minY,maxY; long ink;
            // (a) online wrapped status plate vs neighbouring rows
            ui = UI_MENU; menuPage = MenuPage::Online; onlineSel = 0;
            gOnline = OnlineGameState(); gOnline.role = OnlineRole::Host; gOnline.phase = OnlinePhase::Hosting;
            gOnline.connectCode = "203.0.113.7:51820#0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
            gOnline.status = lg == 1 ? OnlineStatus::AddrMismatch : OnlineStatus::ManualForward;
            auto onWith = capture(w,h,[]{ DrawMenu(); });
            gOnline.status = OnlineStatus::Clear;
            auto onBase = capture(w,h,[]{ DrawMenu(); });
            diffBox(onWith,onBase,w,h,minX,maxX,minY,maxY,ink);
            ShellLayout L = ComputeShellLayout(w,h,1);
            auto rows = OnlineRows(); int sIdx = -1;
            for (int i=0;i<(int)rows.size();i++) if (rows[i]==ON_STATUS) sIdx=i;
            float prevBot = sIdx>0 ? L.rowBase[sIdx-1]-10.5f*s : L.py1;
            float nextTop = sIdx+1<(int)rows.size() ? L.rowBase[sIdx+1]+25.5f*s : L.py0;
            printf("[batch3a-fix-pixel] online %dx%d lang=%d ink=%ld bbox x %d..%d y %d..%d neighbours %.0f..%.0f panel %.0f..%.0f\n",
                   w,h,lg,ink,minX,maxX,minY,maxY,nextTop,prevBot,L.px0,L.px1);
            Check(ink>200 && sIdx>=0, "3A fix pixel: online status ink on real DrawMenu surface");
            Check(minX>=L.px0-2 && maxX<=L.px1+2 && minY>=nextTop-2 && maxY<=prevBot+2,
                  "3A fix pixel: online wrapped plate does not overlap neighbouring rows");
            // (b) longest pawn post on Main footer
            gOnline = OnlineGameState();
            ui = UI_MENU; menuPage = MenuPage::Main;
            PawnPostId bestId = POST_NONE; PawnPostPayload bestP; float bestW = -1;
            for (int id = 1; id <= POST_PGN_LOAD_FAILED; id++) { if (id == POST_COND_RESET_ARM || id == POST_COND_TOUR_PAUSED) continue;
                for (int cell = 0; cell < 9; cell++) for (int ch = 0; ch < 7; ch++) {
                    PawnPostPayload pp; pp.cell = cell; pp.choice = (PawnChoiceId)ch; pp.again = cell%2; pp.page = cell%2;
                    string txt = PawnPostDisplayIn((PawnPostId)id, pp, lg);
                    float tw = UITextWidthAtSize(RowVisualIn(txt,lg).c_str(), 12, 0, w, h);
                    if (tw > bestW) { bestW = tw; bestId = (PawnPostId)id; bestP = pp; }
                }
            }
            // derived posts (longest overall) wrap contained at footer width
            {
                bool derivedOk = true;
                for (int cell = 0; cell < 9; cell++) {
                    PawnPostPayload pp; pp.cell = cell;
                    string txt = PawnPostDisplayIn(POST_COND_TOUR_PAUSED, pp, lg);
                    auto lines = WrapTextLinesIn(txt, 404.0f*s, 11.0f, 0, w, h, lg);
                    for (auto& ln : lines) if (UITextWidthAtSize(ln.c_str(), 11, 0, w, h) > 404.0f*s + 0.6f) derivedOk = false;
                }
                Check(derivedOk, "3A fix pixel: derived pawn posts wrap contained at footer width");
            }
            PawnStateRef().tour = 0; PawnStateRef().guide = 0; PawnStateRef().guidegfx = 0; // no derived condition overriding the post
            PawnStatusPost(bestId, bestP);
            printf("[batch3a-fix-pixel] pawnpost viewlen=%d\n", (int)strlen(PawnStatusView()));
            auto postWith = capture(w,h,[]{ DrawMenu(); });
            PawnStatusPost(POST_PGN_NOT_FOUND); // short-post baseline: hint/version state identical
            auto postBase = capture(w,h,[]{ DrawMenu(); });
            PawnStatusDismiss();
            diffBox(postWith,postBase,w,h,minX,maxX,minY,maxY,ink);
            ShellLayout M = ComputeShellLayout(w,h,0);
            float lastTileBot = M.rowBase[M.stops-1]-10.5f*s;
            printf("[batch3a-fix-pixel] pawnpost %dx%d lang=%d id=%d ink=%ld bbox x %d..%d y %d..%d footer %.0f..%.0f panel %.0f..%.0f\n",
                   w,h,lg,(int)bestId,ink,minX,maxX,minY,maxY,M.verBase+14*s,lastTileBot,M.px0,M.px1);
            Check(ink>100, "3A fix pixel: longest pawn post ink on real DrawMenu surface");
            Check(minX>=M.px0-2 && maxX<=M.px1+2 && maxY<=lastTileBot+2 && minY>=M.py0+8*s,
                  "3A fix pixel: longest pawn post contained in footer, no row/version overlap");
            // (c) max dynamic HUD name: actual presentation containment
            // (fix round 2). Name-colour ink is isolated inside the
            // actual plate geometry (clock/pip zones excluded).
            ui = UI_GAME; paused = false; clocksOn = true; state.wc = 900; state.bc = 900;
            string peerNm = lg==1 ? ar24 : w24;
            gOnline = OnlineGameState(); gOnline.role = OnlineRole::Host; gOnline.phase = OnlinePhase::InGame;
            gOnline.localIsWhite = true; gOnline.peerName = peerNm;
            auto hudWith = capture(w,h,[]{ DrawHUD(); });
            HUDContent hc; hc.nameW=RowVisualIn(UiStringIn(UIS_HUD_YOU,lg),lg); hc.nameB=RowVisualIn(peerNm,lg);
            hc.nameWLogical=UiStringIn(UIS_HUD_YOU,lg); hc.nameBLogical=peerNm; hc.clockW="15:00"; hc.clockB="15:00";
            HUDLayout HL = ComputeHUDLayout(w,h,hc,lg);
            float cwB = UITextWidthAtSize("15:00", 21, 1, w, h);
            float availB = HL.bW - 14*s - cwB - 18*s;
            HudNamePresentation NP = HudNamePresent(peerNm, availB, w, h, lg);
            if (!NP.fallback)
                brightBox(hudWith,w,h,HL.bX0+12*s,HL.plateTop-HL.plateH,HL.bX0+HL.bW-14*s-cwB-2,HL.plateTop,minX,maxX,minY,maxY,ink);
            else {
                float bx0 = HL.bX0; if (bx0 + NP.spanW > w - 10*s) bx0 = w - 10*s - NP.spanW; if (bx0 < 10*s) bx0 = 10*s;
                float by1 = HL.plateTop - HL.plateH - 4*s;
                float by0 = by1 - (18.0f*s + 14.0f*s*(float)NP.lines.size());
                brightBox(hudWith,w,h,bx0+4*s,by0,bx0+NP.spanW-4*s,by1,minX,maxX,minY,maxY,ink); // inside border ring, padding still observable
            }
            printf("[batch3a-fix2-pixel] hudname %dx%d lang=%d ink=%ld bbox x %d..%d y %d..%d fallback=%d lines=%d avail=%.0f blackplate %.0f..%.0f\n",
                   w,h,lg,ink,minX,maxX,minY,maxY,(int)NP.fallback,(int)NP.lines.size(),availB,HL.bX0,HL.bX0+HL.bW);
            Check(ink>50, "3A fix2 pixel: max HUD name ink on real DrawHUD surface");
            if (!NP.fallback) {
                Check(NP.lines.size()<=2, "3A fix2 pixel: in-plate HUD name at most two lines");
                Check(minX>=HL.bX0+14*s-2 && maxX<=HL.bX0+14*s+availB+2 &&
                      minY>=HL.plateTop-HL.plateH-2 && maxY<=HL.plateTop+2,
                      "3A fix2 pixel: HUD name ink inside black plate text area");
            } else {
                float bx0 = HL.bX0; if (bx0 + NP.spanW > w - 10*s) bx0 = w - 10*s - NP.spanW; if (bx0 < 10*s) bx0 = 10*s;
                float by1 = HL.plateTop - HL.plateH - 4*s;
                float by0 = by1 - (18.0f*s + 14.0f*s*(float)NP.lines.size());
                Check(minX>=bx0+8*s-2 && maxX<=bx0+NP.spanW-8*s+2 && minY>=by0-2 && maxY<=by1+2,
                      "3A fix2 pixel: HUD name ink inside fallback plate inner area");
            }
            gOnline = OnlineGameState();
        }
        // (d) fallback branch rendered: narrow window forces >2-line
        // wrap -> plate-backed block below the clock plate. Peer on
        // the white (left) plate so the side plate cannot overlap it.
        for (int lg = 0; lg < 2; lg++) {
            int w = 240, h = 700; float s = UiLayoutScaleFor(w,h);
            PawnStateRef().lang = lg;
            ui = UI_GAME; paused = false; clocksOn = true; state.wc = 900; state.bc = 900;
            string peerNm = lg==1 ? ar24 : w24;
            gOnline = OnlineGameState(); gOnline.role = OnlineRole::Host; gOnline.phase = OnlinePhase::InGame;
            gOnline.localIsWhite = false; gOnline.peerName = peerNm;
            auto hudWith = capture(w,h,[]{ DrawHUD(); });
            int minX,maxX,minY,maxY; long ink;
            HUDContent hc; hc.nameB=RowVisualIn(UiStringIn(UIS_HUD_YOU,lg),lg); hc.nameW=RowVisualIn(peerNm,lg);
            hc.nameBLogical=UiStringIn(UIS_HUD_YOU,lg); hc.nameWLogical=peerNm; hc.clockW="15:00"; hc.clockB="15:00";
            HUDLayout HL = ComputeHUDLayout(w,h,hc,lg);
            float cwW = UITextWidthAtSize("15:00", 21, 1, w, h);
            float availW = HL.wW - 14*s - cwW - 18*s;
            HudNamePresentation NP = HudNamePresent(peerNm, availW, w, h, lg);
            float bx0 = HL.wX0; if (bx0 + NP.spanW > w - 10*s) bx0 = w - 10*s - NP.spanW; if (bx0 < 10*s) bx0 = 10*s;
            float by1 = HL.plateTop - HL.plateH - 4*s;
            float by0 = by1 - (18.0f*s + 14.0f*s*(float)NP.lines.size());
            brightBox(hudWith,w,h,bx0+4*s,by0,bx0+NP.spanW-4*s,by1,minX,maxX,minY,maxY,ink); // inside border ring, padding still observable
            printf("[batch3a-fix2-pixel] hudfallback %dx%d lang=%d ink=%ld bbox x %d..%d y %d..%d fallback=%d lines=%d span=%.0f inner %.0f..%.0f y %.0f..%.0f\n",
                   w,h,lg,ink,minX,maxX,minY,maxY,(int)NP.fallback,(int)NP.lines.size(),NP.spanW,bx0+8*s,bx0+NP.spanW-8*s,by0,by1);
            Check(NP.fallback, "3A fix2 pixel: narrow window exercises HUD fallback branch");
            Check(ink>50, "3A fix2 pixel: fallback HUD name ink on real DrawHUD surface");
            Check(minX>=bx0+8*s-2 && maxX<=bx0+NP.spanW-8*s+2 && minY>=by0-2 && maxY<=by1+2,
                  "3A fix2 pixel: fallback HUD name ink inside fallback plate inner area and vertical bounds");
            gOnline = OnlineGameState();
        }
        PawnStateRef().lang = 0;
        ui = UI_MENU; menuPage = MenuPage::Main;
    }



    // ---- Batch 3B-scale C7: width-aware scale formula,
    // containment, below-floor contract, pixel captures ----
    {
        auto nearF = [](float a, float b){ return fabsf(a-b) < 0.002f; };
        Check(nearF(UiLayoutScaleFor(700,700), 1.0f), "3B-scale: 700x700 reference s=1 exactly");
        Check(nearF(UiLayoutScaleFor(1280,720), 720.0f/700.0f), "3B-scale: wide window height-bound");
        Check(nearF(UiLayoutScaleFor(400,1000), 396.0f/696.0f), "3B-scale: tall/narrow 400x1000 width-bound (w-4)/696");
        Check(nearF(UiLayoutScaleFor(500,900), 496.0f/696.0f), "3B-scale: 500x900 width-bound");
        Check(nearF(UiLayoutScaleFor(700,350), 0.5f), "3B-scale: small landscape 700x350 height-bound");
        Check(UiWindowBelowFloor(639,700) && UiWindowBelowFloor(700,479) && !UiWindowBelowFloor(640,480),
              "3B-scale: supported floor 640x480");
        bool contain = true;
        for (int w = 200; w <= 1600; w += 37) for (int h : {350,480,700,1000}) {
            float s = UiLayoutScaleFor(w,h);
            if (696.0f*s > w - 3.9f) contain = false; // Controls plate + 2px margins
            ShellLayout L = ComputeShellLayout(w,h,0);
            if (L.px0 < -0.6f || L.px1 > w + 0.6f) contain = false;
        }
        Check(contain, "3B-scale: Controls plate + shell panel contained at every swept size");
        // fix round: degenerate sizes - no positive scale floor.
        // Containment must hold all the way down (the old 0.05
        // floor overflowed a 30px window); w<=4/h<=0 is the
        // defined zero-scale degenerate policy.
        bool tinyContain = true;
        for (int w = 5; w <= 200; w++) for (int h : {5,30,35,100,350,700}) {
            float s = UiLayoutScaleFor(w,h);
            if (!(s > 0.0f) || 696.0f*s > w - 3.9f) tinyContain = false;
            if (700.0f*s > h + 0.6f) tinyContain = false;
        }
        Check(tinyContain, "3B-scale fix: containment holds at degenerate sizes, no scale floor");
        Check(nearF(UiLayoutScaleFor(30,700), 26.0f/696.0f) && 696.0f*UiLayoutScaleFor(30,700) <= 26.1f,
              "3B-scale fix: 30px window plate is 26px, contained (was 34.8 under the 0.05 floor)");
        Check(UiLayoutScaleFor(4,700) == 0.0f && UiLayoutScaleFor(1,700) == 0.0f
              && UiLayoutScaleFor(700,0) == 0.0f && UiWindowBelowFloor(4,700),
              "3B-scale fix: w<=4 or h<=0 is zero-scale degenerate, below-floor policy applies");
        // Graphics two-column breakpoint: plate 844s contained
        bool gfxOk = true;
        for (int w = 640; w <= 1600; w += 16) {
            SettingsLayout L = ComputeSettingsLayout(w, 700, 1);
            float s = UiLayoutScaleFor(w,700);
            float plateW = (L.mode == 1 ? 844.0f : 668.0f) * s;
            if (plateW > w + 0.6f) gfxOk = false;
        }
        Check(gfxOk, "3B-scale: Graphics plate (single/two-column) contained, breakpoint 848s");
        // pixel captures: real DrawControls/DrawMenu surfaces
        settings.uianim = false;
        const int csizes[3][2] = {{400,1000},{500,900},{700,350}};
        for (auto& sz : csizes) for (int lg = 0; lg < 2; lg++) {
            int w = sz[0], h = sz[1]; float s = UiLayoutScaleFor(w,h);
            PawnStateRef().lang = lg; winW = w; winH = h; glViewport(0,0,w,h);
            ui = UI_CONTROLS;
            glClearColor(0,0,0,1); glClear(GL_COLOR_BUFFER_BIT); DrawControls(); glFinish();
            vector<unsigned char> px((size_t)w*h*3);
            glReadBuffer(GL_BACK); glReadPixels(0,0,w,h,GL_RGB,GL_UNSIGNED_BYTE,px.data());
            long ink = 0; int minX=w,maxX=-1;
            for (int y=0;y<h;y++) for (int x=0;x<w;x++) { size_t o=((size_t)y*w+x)*3;
                if (px[o]>40||px[o+1]>40||px[o+2]>40) { ink++; if(x<minX)minX=x; if(x>maxX)maxX=x; } }
            printf("[batch3b-pixel] controls %dx%d lang=%d s=%.3f ink=%ld bbox x %d..%d plate %.0f..%.0f\n",
                   w,h,lg,s,ink,minX,maxX,w/2.0f-348*s,w/2.0f+348*s);
            Check(ink > 500, "3B-scale pixel: Controls surface ink present narrow/tall/landscape");
            Check(minX >= w/2.0f-348*s-4 && maxX <= w/2.0f+348*s+4,
                  "3B-scale pixel: Controls ink contained in plate span");
            char fn[128]; snprintf(fn,sizeof(fn),"batch3b_controls_%dx%d_lang%d.ppm",w,h,lg);
            FILE* f=fopen(fn,"wb");
            if (f) { fprintf(f,"P6\n%d %d\n255\n",w,h);
                for (int y=h-1;y>=0;y--) fwrite(&px[(size_t)y*w*3],1,(size_t)w*3,f); fclose(f); }
        }
        PawnStateRef().lang = 0; ui = UI_MENU; menuPage = MenuPage::Main; winW = 700; winH = 700;
    }


    // ---- Batch 3B-interaction: C5/C8/C9/C10, controls, C13 ----
    {
        winW = 700; winH = 700; settings.uianim = false;
        PawnStateRef().lang = 0;
        auto clickAt = [&](float gx, float gy) {
            OnMouse(GLUT_LEFT_BUTTON, GLUT_DOWN, (int)gx, (int)(winH - gy));
            OnMouse(GLUT_LEFT_BUTTON, GLUT_UP, (int)gx, (int)(winH - gy));
        };
        auto hoverAt = [&](float gx, float gy) { OnPassiveMotion((int)gx, (int)(winH - gy)); };
        ShellLayout ML = ComputeShellLayout(700, 700, 1);
        auto rowGy = [&](int stop) { return ML.rowBase[stop] + 6.0f * ML.s; };

        // C5: hover/click share the hit clamp; info rows dead to both.
        gOnline = OnlineGameState{}; onlineMode = 1; editField = -1;
        ui = UI_MENU; menuPage = MenuPage::Online; OnlineSelectionReset(); OnlineSyncSelection();
        Check(OnlineRows().size() == 6 && OnlineRowIdAt(4) == ON_STATUS,
              "3B-inter C5: join setup rows include status info row");
        onlineSel = 3; OnlineSyncSelection(); // Connect
        hoverAt(350, rowGy(4)); // status tile
        Check(onlineSel == 3, "3B-inter C5: hover on status row does not steal selection");
        hoverAt(350, rowGy(7)); // tile past the row list
        Check(onlineSel == 3, "3B-inter C5: hover on empty tile does not park selection past rows");
        clickAt(350, rowGy(4));
        Check(onlineSel == 3 && editField < 0, "3B-inter C5: click on status row activates nothing");
        OnSpecial(GLUT_KEY_DOWN, 0, 0);
        Check(OnlineRowIdAt(onlineSel) == ON_BACK, "3B-inter C5: keyboard down skips status to Back");
        OnSpecial(GLUT_KEY_UP, 0, 0);
        Check(OnlineRowIdAt(onlineSel) == ON_CONNECT, "3B-inter C5: keyboard up skips status to Connect");
        // Hover-then-Enter acts on the hovered actionable row.
        joinCodeText.clear(); joinName = "Player";
        hoverAt(350, rowGy(3));
        OnKeyboard(13, 0, 0);
        Check(gOnline.status == OnlineStatus::BadCode && onlineMode == 1,
              "3B-inter C5: hover-then-Enter activates Connect (bad code), nothing else");
        gOnline = OnlineGameState{};

        // C10: identity preserved where present, first-actionable
        // fallback where the selected identity vanished.
        auto selectOnlineId = [&](int id) {
            auto rows = OnlineRows();
            for (int i = 0; i < (int)rows.size(); i++) if ((int)rows[i] == id) onlineSel = i;
            OnlineSyncSelection();
        };
        onlineMode = 1; gOnline = OnlineGameState{};
        selectOnlineId(ON_CONNECT);
        gOnline.role = OnlineRole::Joiner; gOnline.phase = OnlinePhase::Connecting;
        OnlineSyncSelection();
        Check(OnlineRowIdAt(onlineSel) == ON_MODE,
              "3B-inter C10: Connect vanishing into Connecting falls back to Mode, never Leave");
        // Late Enter after the flip activates the fallback, not Leave.
        OnKeyboard(13, 0, 0);
        Check(onlineMode == 0, "3B-inter C10: late Enter after phase flip activates fallback Mode");
        gOnline = OnlineGameState{}; onlineMode = 0;
        gOnline.role = OnlineRole::Host; gOnline.phase = OnlinePhase::Hosting;
        OnlineSyncSelection();
        selectOnlineId(ON_CANCEL);
        gOnline.phase = OnlinePhase::PeerWaiting; OnlineSyncSelection();
        Check(OnlineRowIdAt(onlineSel) == ON_CANCEL && onlineSel == 5,
              "3B-inter C10: Cancel identity preserved Hosting -> PeerWaiting (index moves)");
        selectOnlineId(ON_START_GAME);
        gOnline.phase = OnlinePhase::InGame; OnlineSyncSelection();
        Check(OnlineRowIdAt(onlineSel) == ON_MODE,
              "3B-inter C10: Start game vanishing into InGame falls back to Mode");
        selectOnlineId(ON_LEAVE);
        gOnline.phase = OnlinePhase::Finished; OnlineSyncSelection();
        Check(OnlineRowIdAt(onlineSel) == ON_LEAVE,
              "3B-inter C10: Leave identity preserved InGame -> Finished");
        gOnline = OnlineGameState{}; onlineMode = 1;
        gOnline.role = OnlineRole::Joiner; gOnline.phase = OnlinePhase::PeerGone; gOnline.peerGone = true;
        OnlineSyncSelection();
        selectOnlineId(ON_RECONNECT);
        gOnline.reconnecting = true; OnlineSyncSelection();
        Check(OnlineRowIdAt(onlineSel) == ON_MODE,
              "3B-inter C10: Reconnect becoming progress falls back to Mode");
        gOnline.reconnecting = false; OnlineSyncSelection();
        Check(OnlineRowIdAt(onlineSel) == ON_MODE,
              "3B-inter C10: selection does not jump back when Reconnect returns");
        // Pause identities.
        gOnline = OnlineGameState{}; ui = UI_GAME; paused = true; pauseSel = 4; PauseSyncSelection();
        Check(PauseRowIdentity(pauseSel) == PR_RESTART, "3B-inter C10: pause Restart selected");
        gOnline.role = OnlineRole::Host; gOnline.phase = OnlinePhase::Finished; gameOver = true;
        PauseSyncSelection();
        Check(pauseSel == 0, "3B-inter C10: Restart becoming Finished info falls back to Resume");
        gameOver = false; gOnline = OnlineGameState{};

        // C9: centre click focus-then-adjust, incl. initially
        // selected; resets on hover-away and keyboard.
        ui = UI_MENU; menuPage = MenuPage::NewGame; newGameSel = 2; aiLevel = 0;
        CentreArmReset();
        clickAt(350, rowGy(2));
        Check(aiLevel == 0 && newGameSel == 2, "3B-inter C9: first centre click on selected row only focuses");
        clickAt(350, rowGy(2));
        Check(aiLevel == 1, "3B-inter C9: second centre click adjusts +1");
        clickAt(350, rowGy(2));
        Check(aiLevel == 2, "3B-inter C9: repeated centre clicks keep adjusting");
        hoverAt(350, rowGy(3)); hoverAt(350, rowGy(2));
        clickAt(350, rowGy(2));
        Check(aiLevel == 2, "3B-inter C9: hover to a different row resets the arm");
        clickAt(350, rowGy(2));
        Check(aiLevel == 0, "3B-inter C9: re-armed second click adjusts again (wraps)");
        OnSpecial(GLUT_KEY_DOWN, 0, 0); OnSpecial(GLUT_KEY_UP, 0, 0);
        clickAt(350, rowGy(2));
        Check(aiLevel == 0, "3B-inter C9: keyboard navigation resets the arm");
        { float lc, rc; MenuArrowCentres(350, MenuRowLabel(2), lc, rc);
          clickAt(rc, rowGy(2));
          Check(aiLevel == 1, "3B-inter C9: arrow-zone click adjusts immediately"); }
        // Settings + Graphics centre rows.
        ui = UI_SETTINGS; settingsSel = 0; settings.musicVol = 50; CentreArmReset();
        { SettingsLayout SL = ComputeSettingsLayout(700, 700, 0);
          float gy = SL.rowBase[0] + 6.0f * SL.s;
          clickAt(350, gy);
          Check(settings.musicVol == 50, "3B-inter C9: Settings first centre click focuses only");
          clickAt(350, gy);
          Check(settings.musicVol == 55, "3B-inter C9: Settings second centre click adjusts"); }
        ui = UI_GRAPHICS; graphicsSel = 3; settings.quality = 0; CentreArmReset();
        { SettingsLayout GL = ComputeSettingsLayout(700, 700, 1);
          float gy = GL.rowBase[3] + 6.0f * GL.s;
          clickAt(350, gy);
          Check(settings.quality == 0, "3B-inter C9: Graphics first centre click focuses only");
          clickAt(350, gy);
          Check(settings.quality == 1, "3B-inter C9: Graphics second centre click adjusts"); }
        // Online Mode + Name edit row.
        gOnline = OnlineGameState{}; onlineMode = 0; ui = UI_MENU; menuPage = MenuPage::Online;
        OnlineSelectionReset(); OnlineSyncSelection();
        clickAt(350, rowGy(0));
        Check(onlineMode == 0, "3B-inter C9: Online Mode first centre click focuses only");
        clickAt(350, rowGy(0));
        Check(onlineMode == 1, "3B-inter C9: Online Mode second centre click switches");
        // Fix round: the mode switch is a row-set transition, so
        // it disarms even though the gate click caused it - the
        // next centre click only focuses, it does not switch back.
        clickAt(350, rowGy(0));
        Check(onlineMode == 1, "3B-inter fix C9: first centre click after mode transition only focuses");
        clickAt(350, rowGy(0));
        Check(onlineMode == 0, "3B-inter fix C9: re-armed second click switches back to Host");
        clickAt(350, rowGy(0));
        Check(onlineMode == 0, "3B-inter fix C9: transition disarms in both directions");
        clickAt(350, rowGy(0));
        Check(onlineMode == 1, "3B-inter fix C9: second click switches to Join again");
        OnlineSyncSelection();
        clickAt(350, rowGy(1)); // Name
        Check(editField < 0, "3B-inter C9: Name first centre click focuses only");
        clickAt(350, rowGy(1));
        Check(editField == 0, "3B-inter C9: Name second centre click opens the edit");
        OnKeyboard(27, 0, 0);
        Check(editField < 0, "3B-inter C8: Esc cancels the edit");
        // Fix round: Esc disarmed the centre gate, so one centre
        // click only focuses instead of reopening on the stale arm.
        clickAt(350, rowGy(1));
        Check(editField < 0, "3B-inter fix C9: centre click after Esc only focuses");
        clickAt(350, rowGy(1));
        Check(editField == 0, "3B-inter fix C9: second click reopens the edit");
        editBuf = "Zed";
        OnKeyboard(13, 0, 0);
        Check(editField < 0 && joinName == "Zed", "3B-inter fix C8: Enter commits the name");
        clickAt(350, rowGy(1));
        Check(editField < 0, "3B-inter fix C9: centre click after Enter only focuses");
        clickAt(350, rowGy(1));
        Check(editField == 0, "3B-inter fix C9: second click reopens after Enter");
        // Fix round: mouse arrow adjustment commits the edit
        // first. Rejected edit: stays open, flash, Mode unchanged.
        editBuf.clear();
        { float lc, rc; MenuArrowCentres(350, MenuRowLabel(0), lc, rc);
          clickAt(rc, rowGy(0)); }
        Check(editField == 0 && onlineMode == 1 && joinName == "Zed" &&
              onlineFlash == UiString(UIS_ON_EDIT_NAME_INVALID),
              "3B-inter fix C8: arrow click with rejected edit adjusts nothing, edit stays open");
        // Valid edit: commits, then the arrow adjustment happens.
        editBuf = "Zed2";
        { float lc, rc; MenuArrowCentres(350, MenuRowLabel(0), lc, rc);
          clickAt(rc, rowGy(0)); }
        Check(editField < 0 && joinName == "Zed2" && onlineMode == 0,
              "3B-inter fix C8: arrow click commits valid edit, then adjusts Mode");
        // Back to Join for the editing fixtures below.
        clickAt(350, rowGy(0)); clickAt(350, rowGy(0));
        Check(onlineMode == 1, "3B-inter fix C9: centre clicks return to Join setup");
        OnlineSyncSelection();

        // C8: editing swallows arrows/F11; scalar typing/backspace.
        joinName = "Player";
        OnlineOpenEdit(0, joinName);
        Check(editBuf.capacity() >= 97, "3B-inter C8: edit buffer capacity covers 24x4-byte scalars + terminator");
        int selBefore = onlineSel; bool fsBefore = fullscreenOn;
        OnSpecial(GLUT_KEY_DOWN, 0, 0); OnSpecial(GLUT_KEY_LEFT, 0, 0); OnSpecial(GLUT_KEY_F11, 0, 0);
        Check(editField == 0 && onlineSel == selBefore && fullscreenOn == fsBefore && onlineMode == 1,
              "3B-inter C8: arrows and F11 swallowed while editing");
        editBuf.clear();
        string sh = u8"ش";
        for (int i = 0; i < 24; i++) for (unsigned char b : sh) OnlineEditKey(b);
        bool valid = false;
        Check(Utf8ScalarCount(editBuf, &valid) == 24 && valid && editBuf.size() == 48,
              "3B-inter C8: 24 Arabic scalars typeable (48 bytes, not a 24-byte cap)");
        for (unsigned char b : sh) OnlineEditKey(b);
        Check(Utf8ScalarCount(editBuf) == 24 && onlineFlash == UiString(UIS_ON_EDIT_TRIMMED),
              "3B-inter C8: 25th scalar rejected with trimmed flash");
        OnlineEditKey(8);
        Check(Utf8ScalarCount(editBuf, &valid) == 23 && valid && editBuf.size() == 46,
              "3B-inter C8: backspace removes a whole scalar, UTF-8 intact");
        OnKeyboard(13, 0, 0);
        Check(editField < 0 && Utf8ScalarCount(joinName) == 23,
              "3B-inter C8: Enter commits the Arabic name");
        // Invalid commit: stays open, flash, old value stands.
        OnlineOpenEdit(0, joinName); editBuf.clear();
        OnKeyboard(13, 0, 0);
        Check(editField == 0 && Utf8ScalarCount(joinName) == 23 &&
              onlineFlash == UiString(UIS_ON_EDIT_NAME_INVALID),
              "3B-inter C8: empty name rejected with flash, edit stays open");
        OnKeyboard(27, 0, 0);
        Check(editField < 0 && Utf8ScalarCount(joinName) == 23,
              "3B-inter C8: Esc restores the committed name");
        // Paste trimming/validation core (clipboard itself is
        // Windows-only; the trim/validate path is shared).
        { bool trimmed = false, v = true;
          string cand = Utf8TrimToCaps(string(30, 'W'), 24, 96, trimmed, v);
          Check(cand.size() == 24 && trimmed && v, "3B-inter C8: over-limit paste trims to 24 scalars");
          string bad = "abc\xff\xfe";
          Utf8TrimToCaps(bad, 24, 96, trimmed, v);
          Check(!v, "3B-inter C8: invalid UTF-8 paste detected for whole rejection");
          string em; for (int i = 0; i < 30; i++) em += u8"😀";
          cand = Utf8TrimToCaps(em, 24, 96, trimmed, v);
          Check(cand.size() == 96 && Utf8ScalarCount(cand) == 24 && trimmed,
                "3B-inter C8: emoji paste trims at scalar+byte caps together"); }
        // Port/IP/code rejection flashes.
        onlineMode = 0; gOnline = OnlineGameState{}; OnlineSyncSelection();
        OnlineOpenEdit(2, "51820"); editBuf.clear();
        OnlineEditKey('x');
        Check(editBuf.empty() && onlineFlash == UiString(UIS_ON_EDIT_INVALID_CHARS),
              "3B-inter C8: letter rejected in port field with flash");
        OnlineEditKey('8'); OnlineEditKey('0');
        int portBefore = onlinePort;
        OnKeyboard(13, 0, 0);
        Check(editField == 2 && onlinePort == portBefore &&
              onlineFlash == UiString(UIS_ON_EDIT_PORT_INVALID),
              "3B-inter C8: out-of-range port rejected with flash, stays editing");
        OnKeyboard(27, 0, 0);
        OnlineOpenEdit(3, ""); editBuf = "999.1.1.1";
        OnKeyboard(13, 0, 0);
        Check(editField == 3 && onlineFlash == UiString(UIS_ON_EDIT_IP_INVALID),
              "3B-inter C8: invalid public IP rejected with flash");
        OnKeyboard(27, 0, 0);
        OnlineOpenEdit(1, ""); editBuf.clear();
        OnKeyboard(13, 0, 0);
        Check(editField == 1 && onlineFlash == UiString(UIS_ON_EDIT_CODE_INVALID),
              "3B-inter C8: empty code rejected with flash");
        OnKeyboard(27, 0, 0);
        joinName = "Player";

        // Controls closes only on Esc/Enter/Space (keyboard).
        ui = UI_CONTROLS; controlsReturn = 0;
        OnKeyboard('x', 0, 0); OnKeyboard('m', 0, 0);
        Check(ui == UI_CONTROLS, "3B-inter controls: stray keys do not close Controls");
        OnKeyboard(27, 0, 0);
        Check(ui == UI_MENU, "3B-inter controls: Esc closes Controls");
        ui = UI_CONTROLS; OnKeyboard(13, 0, 0);
        Check(ui == UI_MENU, "3B-inter controls: Enter closes Controls");
        ui = UI_CONTROLS; OnKeyboard(' ', 0, 0);
        Check(ui == UI_MENU, "3B-inter controls: Space closes Controls");

        // C13 pixel: footer/version at 0.52 over the brightest
        // scene (white clear under veil+panel), EN and AR.
        for (int lg = 0; lg < 2; lg++) {
            PawnStateRef().lang = lg;
            ui = UI_MENU; menuPage = MenuPage::Main; mainMenuSel = 1;
            PawnStatusDismiss();
            winW = 700; winH = 700; glViewport(0, 0, 700, 700);
            glClearColor(1, 1, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
            DrawMenu(); glFinish();
            vector<unsigned char> px((size_t)700 * 700 * 3);
            glReadBuffer(GL_BACK);
            glReadPixels(0, 0, 700, 700, GL_RGB, GL_UNSIGNED_BYTE, px.data());
            ShellLayout L = ComputeShellLayout(700, 700, 0);
            int y0 = (int)(L.verBase - 5), y1 = (int)(L.verBase + 15);
            double inkLum = 0; long ink = 0; int bgR = 0, bgG = 0, bgB = 0; long bgN = 0;
            for (int y = y0; y < y1; y++) for (int x = 200; x < 500; x++) {
                size_t o = ((size_t)y * 700 + x) * 3;
                double lum = (0.2126 * px[o] + 0.7152 * px[o+1] + 0.0722 * px[o+2]) / 255.0;
                if (lum > 0.34) { inkLum += lum; ink++; }
                else { bgR += px[o]; bgG += px[o+1]; bgB += px[o+2]; bgN++; }
            }
            double bgLum = bgN ? (0.2126 * bgR / bgN + 0.7152 * bgG / bgN + 0.0722 * bgB / bgN) / 255.0 : 0;
            double meanInk = ink ? inkLum / ink : 0;
            double ratio = (meanInk + 0.05) / (bgLum + 0.05);
            printf("[batch3b-inter-pixel] footer lang=%d ink=%ld inkLum=%.3f bgLum=%.3f ratio=%.2f\n",
                   lg, ink, meanInk, bgLum, ratio);
            Check(ink > 40, "3B-inter C13 pixel: footer ink present over brightest scene");
            Check(meanInk > 0.40 && ratio > 1.8,
                  "3B-inter C13 pixel: 0.52 footer readable composited over brightest scene");
            char fn[128]; snprintf(fn, sizeof(fn), "batch3b_inter_footer_lang%d.ppm", lg);
            FILE* f = fopen(fn, "wb");
            if (f) { fprintf(f, "P6\n700 700\n255\n");
                for (int y = 699; y >= 0; y--) fwrite(&px[(size_t)y * 700 * 3], 1, 700 * 3, f);
                fclose(f); }
        }
        // Settings footer (localized) at 0.52, same brightest scene.
        for (int lg = 0; lg < 2; lg++) {
            PawnStateRef().lang = lg;
            ui = UI_SETTINGS; settingsSel = 0;
            glClearColor(1, 1, 1, 1); glClear(GL_COLOR_BUFFER_BIT);
            DrawSettings(); glFinish();
            vector<unsigned char> px((size_t)700 * 700 * 3);
            glReadBuffer(GL_BACK);
            glReadPixels(0, 0, 700, 700, GL_RGB, GL_UNSIGNED_BYTE, px.data());
            SettingsLayout SL = ComputeSettingsLayout(700, 700, 0);
            long ink = 0; double inkLum = 0, bgLumSum = 0; long bgN = 0;
            for (int y = (int)(SL.foot2Base - 5); y < (int)(SL.foot2Base + 15); y++)
                for (int x = 200; x < 500; x++) {
                    size_t o = ((size_t)y * 700 + x) * 3;
                    double lum = (0.2126 * px[o] + 0.7152 * px[o+1] + 0.0722 * px[o+2]) / 255.0;
                    if (lum > 0.34) { ink++; inkLum += lum; }
                    else { bgLumSum += lum; bgN++; }
                }
            double meanInk = ink ? inkLum / ink : 0;
            double bgLum = bgN ? bgLumSum / bgN : 0;
            double ratio = (meanInk + 0.05) / (bgLum + 0.05);
            printf("[batch3b-inter-pixel] settings-footer lang=%d ink=%ld inkLum=%.3f bgLum=%.3f ratio=%.2f\n",
                   lg, ink, meanInk, bgLum, ratio);
            Check(ink > 40 && ratio > 1.8,
                  "3B-inter C13 pixel: localized settings footer readable over brightest scene (plate-backed)");
        }
        PawnStateRef().lang = 0;
        gOnline = OnlineGameState{}; onlineMode = 0; editField = -1;
        ui = UI_MENU; menuPage = MenuPage::Main; paused = false;
    }


    // ---- Batch 4A: layout capacities (H6/H7/M11/M15/L17) ----
    {
        winW = 700; winH = 700; PawnStateRef().lang = 0;
        // Named stops keep their values; counts derive from them.
        Check(MAIN_LOOK_STOP == 0 && MAIN_QUIT_STOP == 7 && MAIN_STOPS == 8 &&
              MAIN_MUSIC_STOP == MAIN_STOPS && NEWGAME_STOPS == 8 &&
              PAUSE_QUIT_ROW + 1 == PAUSE_ROWS && PAUSE_ROWS == 7,
              "4A M11: named Main/NewGame/Pause stops keep values, music stop derived");
        Check(SETTINGS_ROWS == 12 && GRAPHICS_ROWS == 20 &&
              SETTINGS_LAYOUT_ROWS >= GRAPHICS_ROWS && SETTINGS_LAYOUT_ROWS >= SETTINGS_ROWS,
              "4A H6: shared extents unchanged, layout capacity covers both pages");
        // GFX_ORDER is a permutation (compile-time asserted too).
        {
            bool seen[GRAPHICS_ROWS] = {false}; bool perm = GFX_ORDER_COUNT == GRAPHICS_ROWS;
            for (int i = 0; i < GFX_ORDER_COUNT; i++) {
                if (GFX_ORDER[i] < 0 || GFX_ORDER[i] >= GRAPHICS_ROWS || seen[GFX_ORDER[i]]) perm = false;
                else seen[GFX_ORDER[i]] = true;
            }
            Check(perm && GFX_ORDER[0] == 10 && GFX_ORDER[1] == 0 &&
                  GFX_GUIDE_ROW == 18 && GFX_BACK_ROW == 19,
                  "4A H6: one GFX_ORDER, permutation of all rows, featured/guide/Back pinned");
            SettingsLayout two = ComputeSettingsLayout(1536, 864, 1);
            SettingsLayout one = ComputeSettingsLayout(700, 700, 1);
            bool placed = two.mode == 1;
            for (int i = 0; i < GRAPHICS_ROWS; i++)
                if (two.rowHitX1[i] <= two.rowHitX0[i] || one.rowHitX1[i] <= one.rowHitX0[i]) placed = false;
            Check(placed, "4A H6: every Graphics row placed in both column modes");
        }
        // Controls counts derive from the tables, shared accessors.
        Check(CONTROLS_LEFT_COUNT == 10 && CONTROLS_RIGHT_COUNT == 12 &&
              ControlsColumnCount(0) == CONTROLS_LEFT_COUNT &&
              ControlsColumnCount(1) == CONTROLS_RIGHT_COUNT &&
              ControlsColumnRows(0) == CONTROLS_LEFT && ControlsColumnRows(1) == CONTROLS_RIGHT,
              "4A L17: controls counts derived and shared by draw/validator");
        // Preset tables + guarded API (D5).
        Check(PRESET_TIERS == 4 && PRESET_FIELDS == 9 && PRESET_MAP_SIZES == 4 &&
              PRESET_RECOMMENDED_STATE == 4 && PRESET_STATES == 5,
              "4A M15: preset counts derived, Recommended is its own state");
        Check(PF_SHADOWS == 0 && PF_MAPSIZE_IDX == 3 && PF_BOARDDETAIL == 8 && PF_COUNT == PRESET_FIELDS,
              "4A fix: preset field identities pin the bundle schema, PF_COUNT == table width");
        {
            Settings saved = settings;
            settings.shadows = 1; settings.sceneshadow = 0; settings.quality = 1;
            settings.mapsize = 1024; settings.hdrmsaa = 2; settings.post = 0;
            settings.fxaa = 0; settings.aniso = 4; settings.boarddetail = 0;
            settings.autopreset = 1; settings.rectier = 2;
            Settings before = settings;
            for (int bad : {-1, PRESET_TIERS, PRESET_RECOMMENDED_STATE, 99}) {
                ApplyPreset(bad);
                Check(settings.shadows == before.shadows && settings.sceneshadow == before.sceneshadow &&
                      settings.quality == before.quality && settings.mapsize == before.mapsize &&
                      settings.hdrmsaa == before.hdrmsaa && settings.post == before.post &&
                      settings.fxaa == before.fxaa && settings.aniso == before.aniso &&
                      settings.boarddetail == before.boarddetail &&
                      settings.autopreset == before.autopreset && settings.rectier == before.rectier,
                      "4A M15: ApplyPreset out-of-range (incl. Recommended sentinel) is a no-op");
            }
            ApplyPreset(3);
            Check(settings.quality == 2 && settings.mapsize == 4096 && settings.aniso == 8,
                  "4A M15: valid ApplyPreset still applies the Very High bundle");
            Check(string(PresetTierName(0)) == UiString(UIS_VAL_TIER_LOW) &&
                  string(PresetTierName(1)) == UiString(UIS_VAL_MEDIUM) &&
                  string(PresetTierName(2)) == UiString(UIS_VAL_TIER_HIGH) &&
                  string(PresetTierName(3)) == UiString(UIS_VAL_TIER_VERY_HIGH) &&
                  string(PresetTierName(-1)) == UiString(UIS_VAL_CUSTOM) &&
                  string(PresetTierName(PRESET_RECOMMENDED_STATE)) == UiString(UIS_VAL_CUSTOM) &&
                  string(PresetTierName(99)) == UiString(UIS_VAL_CUSTOM),
                  "4A M15/D5: invalid tier names Custom, never Very High/Recommended");
            settings = saved;
        }
        // Online capacity: every phase x role x mode list fits,
        // and the maximum is the host-setup-public list (8).
        {
            OnlineGameState savedOnline = gOnline;
            int savedMode = onlineMode, savedPublic = onlinePublic;
            size_t maxRows = 0; bool allFit = true;
            const OnlinePhase phases[] = {OnlinePhase::Idle, OnlinePhase::Hosting,
                OnlinePhase::PeerWaiting, OnlinePhase::Connecting, OnlinePhase::WaitingStart,
                OnlinePhase::InGame, OnlinePhase::Finished, OnlinePhase::PeerGone,
                OnlinePhase::Failed};
            for (int mode = 0; mode < 2; mode++)
            for (int pub = 0; pub < 2; pub++)
            for (auto role : {OnlineRole::Off, OnlineRole::Host, OnlineRole::Joiner})
            for (auto phase : phases)
            for (int legacy = 0; legacy < 2; legacy++) {
                onlineMode = mode; onlinePublic = pub;
                gOnline = OnlineGameState{}; gOnline.role = role; gOnline.phase = phase;
                gOnline.status = legacy ? OnlineStatus::LegacySession : OnlineStatus::Clear;
                gOnline.peerGone = legacy != 0;
                size_t n = OnlineRows().size();
                if (n > maxRows) maxRows = n;
                if (n > (size_t)ONLINE_MAX_ROWS || n > (size_t)ShellLayout::ROW_CAPACITY) allFit = false;
            }
            Check(allFit && maxRows == 8 && ONLINE_MAX_ROWS == 8 &&
                  ShellLayout::ROW_CAPACITY >= ONLINE_MAX_ROWS,
                  "4A H7: every Online phase/role/mode list fits derived capacity, max 8");
            // Kind 3 geometry is byte-identical to kind 1's rows.
            onlineMode = 0; onlinePublic = 1; gOnline = OnlineGameState{};
            ShellLayout on = ComputeShellLayout(700, 700, 3);
            ShellLayout ng = ComputeShellLayout(700, 700, 1);
            bool same = on.stops == (int)OnlineRows().size() && on.px0 == ng.px0 && on.px1 == ng.px1 &&
                        on.py0 == ng.py0 && on.py1 == ng.py1 && on.hintBase == ng.hintBase;
            for (int i = 0; i < on.stops; i++) if (on.rowBase[i] != ng.rowBase[i]) same = false;
            Check(same && MenuShellKind() != 3, // menuPage is Main here
                  "4A H7: Online shell kind 3 geometry identical to New Game rows");
            menuPage = MenuPage::Online;
            Check(MenuShellKind() == 3, "4A H7: Online page maps to shell kind 3");
            menuPage = MenuPage::Main;
            gOnline = savedOnline; onlineMode = savedMode; onlinePublic = savedPublic;
        }
        // Pause labels: unsized table asserted at compile time;
        // every row labels, out-of-range is empty.
        {
            bool labels = true;
            for (int i = 0; i < PAUSE_ROWS; i++) if (PauseRowLabel(i).empty()) labels = false;
            Check(labels && PauseRowLabel(-1).empty() && PauseRowLabel(PAUSE_ROWS).empty(),
                  "4A M11: pause labels complete, out-of-range empty");
        }
        ui = UI_MENU; menuPage = MenuPage::Main; paused = false;
    }

    AudioShutdown(); // the game shuts its stream down at exit, and so does this test - returning with a stream still playing races the driver's thread against process teardown (an exit crash on Windows taught this)

    printf("----\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures;
}
