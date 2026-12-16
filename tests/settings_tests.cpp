// Staunton - settings_tests.cpp (v1.91: musictrack persistence coverage)
//
// The audio suite asserts the switch moves settings.musicTrack
// in memory; this target asserts the choice survives the actual
// file: SaveSettings writes it, LoadSettings reads it back,
// older files without the key keep the default, and out-of-range
// values clamp to the track table. LoadSettings is the v1.82
// phase-1 loader - parse and validate only, no GL - so it can
// run headless against a scratch directory.
//
// It links the whole game with the game's own main renamed out
// of the way (main.cpp is the settings code's home). It is
// deliberately NOT a unit in Staunton.cbp. Build and run by hand:
//
//   Linux:  g++ -O2 -std=c++17 -Dmain=StauntonGameMain -c main.cpp -o st_main.o
//           g++ -O2 -std=c++17 -I. tests/settings_tests.cpp ui.cpp ui_text.cpp engine.cpp
//               audio.cpp rich.cpp render.cpp scenes.cpp st_main.o
//               -o settings_tests -lGL -lglut -lm && ./settings_tests
//   MinGW:  same shape, with -lfreeglut -lopengl32 -lglu32
//
// Exit code is the number of failed checks (0 = all pass).
#include "Staunton.h"
#include <cstdio>
#include <string>
#include <filesystem>

static int g_checks = 0, g_failures = 0;
static void Check(bool ok, const char* name) {
    g_checks++;
    if (!ok) { g_failures++; printf("FAIL: %s\n", name); }
}
static std::string ReadFile(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return "";
    std::string out;
    char buf[512];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    fclose(f);
    return out;
}
static void WriteFile(const char* path, const char* text) {
    FILE* f = fopen(path, "wb");
    fputs(text, f);
    fclose(f);
}

int main(int, char**) { // Staunton.h declares the game's main with this signature
    namespace fs = std::filesystem;
    std::error_code ec;
    fs::remove_all("settings_test_scratch", ec);
    fs::create_directories("settings_test_scratch");
    fs::current_path("settings_test_scratch");

    // round-trip: a chosen track survives save -> reset -> load
    settings = Settings();
    settings.musicTrack = 3;
    settings.musicVol = 42;
    Check(SaveSettings(), "persist: save succeeds");
    Check(ReadFile("settings.txt").find("musictrack=3") != std::string::npos, "persist: the file carries musictrack=3");
    settings = Settings();
    LoadSettings();
    Check(settings.musicTrack == 3, "persist: round-trip restores the track");
    Check(settings.musicVol == 42, "persist: round-trip restores the volume");

    // a legacy file (written before v1.91) has no musictrack key:
    // the struct default stands, and the keys it does have load
    WriteFile("settings.txt", "music=37\nsfx=25\n");
    settings = Settings();
    LoadSettings();
    Check(settings.musicTrack == 0, "persist: legacy file leaves the default track");
    Check(settings.musicVol == 37, "persist: legacy keys still load");

    // out-of-range values clamp to the track table at load
    WriteFile("settings.txt", "musictrack=99\n");
    settings = Settings();
    LoadSettings();
    Check(settings.musicTrack == MusicTrackCount() - 1, "persist: too-large track clamps to the last");
    WriteFile("settings.txt", "musictrack=-2\n");
    settings = Settings();
    LoadSettings();
    Check(settings.musicTrack == 0, "persist: negative track clamps to the first");

    // no file at all (first run): defaults stand
    fs::remove("settings.txt", ec);
    settings = Settings();
    LoadSettings();
    Check(settings.musicTrack == 0, "persist: absent file leaves the defaults");

    // auto-play: on by default, persists, and a legacy file
    // without the key keeps the default
    settings = Settings();
    Check(settings.musicAuto, "persist: auto-play defaults to on");
    settings.musicAuto = false;
    Check(SaveSettings(), "persist: save with auto-play off succeeds");
    Check(ReadFile("settings.txt").find("musicauto=0") != std::string::npos, "persist: the file carries musicauto=0");
    settings = Settings();
    LoadSettings();
    Check(!settings.musicAuto, "persist: round-trip restores auto-play off");
    WriteFile("settings.txt", "music=37\n");
    settings = Settings();
    LoadSettings();
    Check(settings.musicAuto, "persist: legacy file leaves auto-play on");

    // ---- Batch 2A ----
    auto resetAll=[&](){ settings=Settings(); PawnStateRef()=PawnState(); };
    // L9 parser + D6 preservation + duplicate last-wins + overflow
    WriteFile("settings.txt","\xEF\xBB\xBF music = 44\nmusic=55\n# keep me\nfuturekey=hello\nscene=999999999999999999999\n");
    resetAll(); LoadSettings();
    Check(settings.musicVol==55,"2A L9 BOM/spacing/duplicate last-wins");
    Check(settings.scene==3,"2A L9 overflow clamps safely");
    Check(SaveSettings(),"2A D6 save with preserved lines");
    { std::string f=ReadFile("settings.txt"); Check(f.find("# keep me")!=std::string::npos&&f.find("futurekey=hello")!=std::string::npos,"2A D6 unknown/comment preserved"); }
    // external edit after load not merged: snapshot wins
    WriteFile("settings.txt","music=10\nexternal=1\n"); resetAll(); LoadSettings();
    WriteFile("settings.txt","music=99\nexternal=2\n"); settings.musicVol=20; SaveSettings();
    { std::string f=ReadFile("settings.txt"); Check(f.find("music=20")!=std::string::npos&&f.find("external=1")!=std::string::npos&&f.find("external=2")==std::string::npos,"2A D6 loaded snapshot wins external edit"); }
    // overlong smuggle + confmon reject whole
    { std::string big="music=33"; big+=std::string(9000,'x'); big+="\nscene=2\nconfmon="; big+=std::string(600,'m'); big+="\n";
      WriteFile("settings.txt",big.c_str()); resetAll(); LoadSettings();
      Check(settings.musicVol==35&&settings.scene==2,"2A L9 overlong line rejected whole, next line loads");
      Check(settings.confmon.empty(),"2A L9 overlong confmon rejected not truncated");
      SaveSettings(); Check(ReadFile("settings.txt").find(std::string(600,'m'))==std::string::npos,"2A L9 truncated confmon not written back"); }
    // M7 independent overrides
    resetAll(); settings.scene=2; settings.rich=false; DiagnosticSceneRichOverrideBegin(true,true); settings.scene=1; settings.rich=true; SaveSettings();
    { std::string f=ReadFile("settings.txt"); Check(f.find("scene=2")!=std::string::npos&&f.find("rich=0")!=std::string::npos,"2A M7 diagnostic scene/rich not persisted"); }
    settings.scene=3; SceneOverrideClear(); SaveSettings();
    { std::string f=ReadFile("settings.txt"); Check(f.find("scene=3")!=std::string::npos&&f.find("rich=0")!=std::string::npos,"2A M7 explicit scene clears only scene"); }
    settings.rich=true; RichOverrideClear(); SaveSettings();
    Check(ReadFile("settings.txt").find("rich=1")!=std::string::npos,"2A M7 explicit rich clears rich");
    // L10 benchmatrix/perftiming
    WriteFile("settings.txt","bench=0\nbenchmatrix=1\n"); resetAll(); LoadSettings(); Check(settings.benchmatrix==0,"2A L10 lone benchmatrix cleared at load"); SaveSettings(); Check(ReadFile("settings.txt").find("benchmatrix=0")!=std::string::npos,"2A L10 cleared benchmatrix next save");
    WriteFile("settings.txt","bench=1\nbenchmatrix=1\n"); resetAll(); LoadSettings(); Check(settings.benchmatrix==1,"2A L10 bench+matrix preserved");
    WriteFile("settings.txt","perftiming=1\n"); resetAll(); LoadSettings();
    Check(settings.perftiming==1&&ReadFile("settings.txt").find("perftiming=0")!=std::string::npos,"2A D7 perftiming consumed persisted before run");
    resetAll(); LoadSettings(); Check(settings.perftiming==0,"2A D7 perftiming second launch clean");
    WriteFile("settings.txt","perftiming=1\n"); fs::create_directory(SettingsTmpPath(),ec); resetAll(); LoadSettings();
    Check(settings.perftiming==0&&ReadFile("settings.txt").find("perftiming=1")!=std::string::npos,"2A D7 perftiming save failure no run request intact");
    fs::remove_all(SettingsTmpPath(),ec);
    // L7/L8 recovery + foreign tmp untouched
    fs::remove("settings.txt",ec);
    WriteFile("settings.txt.424242.tmp","music=66\nscene=2\npawnfmt=3\nguideacc=0\n");
    WriteFile("settings.txt.111111.tmp","music=11\nscene=1\npawnfmt=3\n"); // incomplete: guideacc not last
    resetAll(); LoadSettings(); Check(settings.musicVol==66,"2A L7 newest complete tmp recovered, incomplete ignored");
    Check(fs::exists("settings.txt.424242.tmp")&&fs::exists("settings.txt.111111.tmp"),"2A D5 foreign PID tmps not removed");
    WriteFile("settings.txt","music=22\n"); resetAll(); LoadSettings(); Check(settings.musicVol==22,"2A L7 primary settings wins over tmp");
    fs::remove("settings.txt.424242.tmp",ec); fs::remove("settings.txt.111111.tmp",ec);
    // Fix L7 recovery: malformed required tails/fields never complete.
    fs::remove("settings.txt",ec);
    WriteFile("settings.txt.222222.tmp","music=77\nscene=2\npawnfmt=3\nguideacc=\n");
    WriteFile("settings.txt.333333.tmp","music=88\nscene=2\npawnfmt=3\nguideacc=not-a-number\n");
    WriteFile("settings.txt.444444.tmp","music=loud\nscene=2\npawnfmt=3\nguideacc=0\n");
    WriteFile("settings.txt.555555.tmp","music=55\nscene=later\npawnfmt=3\nguideacc=0\n");
    resetAll(); settings.musicVol=33; LoadSettings();
    Check(settings.musicVol!=77&&settings.musicVol!=88&&settings.musicVol!=55,"2A-fix L7 empty/malformed guideacc + malformed music/scene candidates rejected");
    fs::remove("settings.txt.222222.tmp",ec); fs::remove("settings.txt.333333.tmp",ec);
    fs::remove("settings.txt.444444.tmp",ec); fs::remove("settings.txt.555555.tmp",ec);
    // Fix L7 tri-state: published-unconfirmed is published, no rollback.
    WriteFile("replace.tmp","new-state\n"); WriteFile("replace.txt","old-state\n");
    gFileReplaceFailDirSyncForTest=true;
    Check(FileReplaceEx("replace.tmp","replace.txt")==FileReplaceResult::PublishedUnconfirmed
          &&ReadFile("replace.txt")=="new-state\n","2A-fix L7 dir-sync failure after rename = published-unconfirmed, new file stands");
    gFileReplaceFailDirSyncForTest=false;
    Check(FileReplaceEx("missing.tmp","replace.txt")==FileReplaceResult::Failed
          &&ReadFile("replace.txt")=="new-state\n","2A-fix L7 pre-publication failure leaves old target");
    resetAll(); settings.musicVol=61; gFileReplaceFailDirSyncForTest=true;
    Check(SaveSettings()&&PersistenceSaveFailed()&&ReadFile("settings.txt").find("music=61")!=std::string::npos,
          "2A-fix L7 SaveSettings published-unconfirmed: stands + warning, not rollback-failure");
    gFileReplaceFailDirSyncForTest=false;
    { PawnPostPayload pp; pp.choice=PCHOICE_SETTINGS; PawnStatusPost(POST_CHOICE_SAVE_FAILED,pp); }
    Check(SaveSettings()&&!PersistenceSaveFailed()&&PawnStatusView()[0]=='\0',
          "2A-fix L6 direct SaveSettings success clears generic persistence post");
    // pawn transaction keys max + guideacc last
    resetAll(); PawnStateRef().langHome=1; PawnStateRef().qualityOwed=2; PawnStateRef().stats=20261212; PawnStateRef().beat=0x7fffffff; PawnStateRef().guide=1|(6<<2)|0xf800; PawnStateRef().guidegfx=1|(1<<2)|(1<<9)|0xf800; PawnStateRef().covered=0x3ff; PawnStateRef().coveredgfx=0x1f;
    SaveSettings(); { std::string f=ReadFile("settings.txt"); size_t a=f.find("pawnlanghome=1"),b=f.find("pawnqualityowed=2"),c=f.find("guideacc=");
      Check(a<b&&b<c&&f.rfind("guideacc=")==c,"2A D2 transaction keys before guideacc last");
      Check(f.size()<4096,"2A D2 max pawn serialization bounded"); }
    resetAll(); LoadSettings(); Check(PawnStateRef().langHome==1&&PawnStateRef().qualityOwed==2,"2A M9/M10 transaction records round-trip");
    // L14 cursor repairs: guide state1 cursor10 no DONE; gfx cursor7
    WriteFile("settings.txt","pawnfmt=3\npawnguide=41\npawnguidegfx=29\nguideacc=0\n"); resetAll(); LoadSettings();
    Check(((PawnStateRef().guide>>2)&0xf)==10&&(PawnStateRef().guide&(1<<10))&&(PawnStateRef().guide&3)==1,"2A L14 cursor==pastEnd no DONE canonical closing");
    Check(((PawnStateRef().guidegfx>>2)&0xf)==5&&(PawnStateRef().guidegfx&(1<<10)),"2A L14 cursor>pastEnd bounded repair");
    WriteFile("settings.txt","pawnfmt=3\npawnguide=1066\nguideacc=0\n"); resetAll(); LoadSettings(); // state2 cursor10 DONE
    Check(PawnStateRef().guide==1066,"2A L14 exact pastEnd+DONE unchanged");
    // L6 save failure status/standing
    fs::create_directory(SettingsTmpPath(),ec); Check(!SaveSettingsOrStatus()&&PersistenceSaveFailed(),"2A L6 save failure surfaced standing");
    fs::remove_all(SettingsTmpPath(),ec); Check(SaveSettingsOrStatus()&&!PersistenceSaveFailed(),"2A L6 later success clears failure");


    // Batch 2B: pure export helpers (this suite has no GLUT
    // init, so the posting SavePGN/ParsePGN paths are covered in
    // the engine suite; here the canonical serialisation and the
    // TimeControl export form are pinned)
    {
        GameState fenState;
        for (int i = 0; i < 64; i++) fenState.b[i] = 0;
        fenState.b[4] = -KING; fenState.b[60] = KING; fenState.b[63] = ROOK; fenState.b[0] = -ROOK;
        fenState.wt = false; fenState.castling = 1 | 8; fenState.ep = -1; fenState.half = 37;
        Check(SerializeFEN(fenState, 4321) == "r3k3/8/8/8/8/8/8/4K2R b Kq - 37 4321",
              "2B D2 settings: FEN serialisation canonical (Kq order, counters exact)");
        int keepTc = activeTc;
        activeTc = 0;
        Check(BuildPGN().find("[TimeControl \"600+0\"]") != string::npos,
              "2B D7 settings: BuildPGN exports 600+0 for the 10+0 preset");
        activeTc = 5;
        Check(BuildPGN().find("[TimeControl \"-\"]") != string::npos,
              "2B D7 settings: BuildPGN exports - for no clock");
        activeTc = keepTc;
    }

    printf("----\n%d checks, %d failed\n", g_checks, g_failures);
    return g_failures;
}
