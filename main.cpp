#include "Staunton.h"
#include "online_game.h" // OnlineShutdown in ShutdownGame (Batch 1A)
#include <GL/freeglut_ext.h> // glutCloseFunc
#include <cerrno> //errno/ENOENT for the first-run test in LoadSettings - included explicitly, not relied on indirectly
#include <chrono> //steady_clock for the confirmation countdown and the verification deadline (monotonic, never frame counts)
#include <map> //the per-device session-original display modes
#include <vector> //the retained DEVMODE buffers (public struct + driver-private bytes)
#include <climits>
#ifndef _WIN32
#include <unistd.h>
#include <dirent.h>
#else
#include <process.h>
#endif

// on hybrid-GPU laptops (integrated + discrete graphics), ask
// the driver for the discrete card. These two exported symbols are the
// vendors' documented hints - NVIDIA's NvOptimusEnablement and AMD's
// AmdPowerXpressRequestHighPerformance. The driver reads them from the
// .exe before any window exists and creates the OpenGL context on the
// high-performance GPU. Without them the game can land on the integrated
// GPU and crawl, fixable only by hand in Windows' per-app graphics
// settings (a setting that resets when Windows is reinstalled or the
// .exe moves).
#ifdef _WIN32
extern "C" __declspec(dllexport) unsigned long NvOptimusEnablement = 1;
extern "C" __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
#endif

// =====================================================================
//  STAUNTON - a complete chess game.
//  Full rules: legal moves, check, checkmate, stalemate, castling,
//  en passant, promotion (your choice), chess clocks, draws by the
//  fifty-move rule, threefold repetition and insufficient material.
//  Board: row 0 = rank 8 (black side), row 7 = rank 1 (white side).
//  Piece codes: 1 pawn, 2 knight, 3 bishop, 4 rook, 5 queen, 6 king.
//  Positive = white, negative = black, 0 = empty.
// =====================================================================

// ----------------------------- settings -----------------------------
// Player-tweakable, saved to settings.txt beside the game and
// reloaded at startup: music/effects volume, shadow quality,
// piece animation, camera speed.
// performance measurement state (functions near DisplayAll)
int perfFrames = 0, perfWindowStart = 0, perfLastFrameMs = 0;
int perfWorstMs = 0, perfWorstShown = 0;
float perfFps = 0.0f;
int aiThinkMs = -1;

Settings settings;

// benchmark-mode state. Latched at startup from a one-shot
// bench=1 in settings.txt (see BenchConsume, by DisplayAll below);
// while it is set, the scene-animation clock is frozen and
// InitGraphics selects the benchmark callbacks instead of the game's.
bool benchActive = false;
bool gAnimFreeze = false; //STAUNTON_AB_DUMP freezes the scene-animation clock for the A/B pair (see SceneAnimSeconds)
float gAnimFreezeT = 0.0f;

// (SceneAnimSeconds, the scene-visual animation clock, is defined
// inline in Staunton.h so the normal path carries no
// cross-unit call; it reads the flag above.)

// diagnostics: STAUNTON_ROUGH_FLAT restores the full original
// board block (original cube, positive overrides, captured
// bindings untouched); STAUNTON_GEOM_ONLY takes only the new geometry
// with the old materials, isolating the diffuse-grain side effect.
static bool RoughFlatMode() { static int c = -1; if (c < 0) { const char* e = getenv("STAUNTON_ROUGH_FLAT"); c = (e && e[0] == '1') ? 1 : 0; } return c == 1; }
static bool GeomOnlyMode()  { static int c = -1; if (c < 0) { const char* e = getenv("STAUNTON_GEOM_ONLY");  c = (e && e[0] == '1') ? 1 : 0; } return c == 1; }

static int  g_fileMapsize = -1;
static bool g_mapsizeOverride = false;
void MapSizeOverrideClear() { if (g_mapsizeOverride) { g_mapsizeOverride = false; g_fileMapsize = settings.mapsize; } }
bool MapSizeOverrideActive() { return g_mapsizeOverride; }
int MapSizeOverrideFileValue() { return g_fileMapsize; }
void MapSizeOverrideRestore(bool active, int fileValue) { g_mapsizeOverride = active; g_fileMapsize = fileValue; }
// Batch 2A M7: independent scene/rich diagnostic overrides.
static int g_fileScene = 0; static bool g_sceneOverride = false;
static bool g_fileRich = false; static bool g_richOverride = false;
void DiagnosticSceneRichOverrideBegin(bool scene,bool rich){ if(scene&&!g_sceneOverride){g_fileScene=settings.scene;g_sceneOverride=true;} if(rich&&!g_richOverride){g_fileRich=settings.rich;g_richOverride=true;} }
static void SceneOverrideBegin() { if (!g_sceneOverride) { g_fileScene = settings.scene; g_sceneOverride = true; } }
static void RichOverrideBegin() { if (!g_richOverride) { g_fileRich = settings.rich; g_richOverride = true; } }
void SceneOverrideClear() { if (g_sceneOverride) { g_sceneOverride = false; g_fileScene = settings.scene; } }
void RichOverrideClear() { if (g_richOverride) { g_richOverride = false; g_fileRich = settings.rich; } }
bool SceneOverrideActive() { return g_sceneOverride; }
bool RichOverrideActive() { return g_richOverride; }
int SceneOverrideFileValue() { return g_fileScene; }
bool RichOverrideFileValue() { return g_fileRich; }
void SceneRichOverrideRestore(bool sa,int sv,bool ra,bool rv) { g_sceneOverride=sa; g_fileScene=sv; g_richOverride=ra; g_fileRich=rv; }
// Batch 2A D7 perftiming file-value override + L6 standing failure.
static bool g_perftimingOverride = false; static int g_filePerftiming = 0;
static bool g_persistenceSaveFailed = false;
bool PersistenceSaveFailed() { return g_persistenceSaveFailed; }
// Batch 2A D6: unknown/comment/blank lines from loaded snapshot, preserved verbatim.
// External edits after load are NOT merged; loaded snapshot wins next save.
static vector<string> g_preservedSettingsLines;
static bool gFirstRunApplied = false;
static bool gFirstRunPending = false;
const int RES_LADDER[][2] = { {0, 0}, {1280, 720}, {1366, 768}, {1600, 900}, {1920, 1080}, {2560, 1440}, {3840, 2160} };
static_assert((int)(sizeof(RES_LADDER) / sizeof(RES_LADDER[0])) == RES_LADDER_COUNT, "RES_LADDER must hold exactly RES_LADDER_COUNT rungs");
static bool ResIsLadderPair(int w, int h) { for (int i = 1; i < RES_LADDER_COUNT; i++) if (RES_LADDER[i][0] == w && RES_LADDER[i][1] == h) return true; return false; }
int gNativeDispW = 0, gNativeDispH = 0;
string SettingsTmpPath() {
#ifdef _WIN32
    return "settings.txt." + to_string((long long)_getpid()) + ".tmp";
#else
    return "settings.txt." + to_string((long long)getpid()) + ".tmp";
#endif
}
static const char* kKnownSettingsKeys[] = {
 "music","musictrack","musicauto","sfx","shadows","anim","cam","scene","quality","perf","fullscreen","panel","uianim","cine","rich","sceneshadow","mapsize","studyshadows","snapmode","perftiming","culltight","fpscap","post","hdrmsaa","fxaa","aniso","boarddetail","autopreset","rectier","resw","resh","confw","confh","confbpp","confrate","confmon","bench","benchlabel","benchmatrix",
 "pawnfmt","pawnconsent","pawnenabled","pawndefer","pawnlang","pawntour","pawnbeat","pawnreset","pawnguide","pawnstats","pawncovered","pawnguidegfx","pawncoveredgfx","pawnlanghome","pawnqualityowed","guideacc", nullptr};
static bool IsKnownSettingsKey(const string& k) { for (int i=0;kKnownSettingsKeys[i];i++) if (k==kKnownSettingsKeys[i]) return true; return false; }
bool SettingsLineKey(const char* line, string& key) {
    if (!line) return false; const unsigned char* p=(const unsigned char*)line;
    if (p[0]==0xEF && p[1]==0xBB && p[2]==0xBF) p+=3;
    while (*p==' '||*p=='\t') p++;
    if (!((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||*p=='_')) return false;
    const unsigned char* s=p;
    while ((*p>='a'&&*p<='z')||(*p>='A'&&*p<='Z')||(*p>='0'&&*p<='9')||*p=='_') p++;
    key.assign((const char*)s,p-s);
    while (*p==' '||*p=='\t') p++;
    return *p=='=';
}
static const char* SettingsValuePtr(const char* line, const char* key) {
    string k; if (!SettingsLineKey(line,k) || k!=key) return nullptr;
    const char* eq=strchr(line,'='); return eq?eq+1:nullptr;
}
bool SettingsParseIntLine(const char* line, const char* key, int& out) {
    const char* v=SettingsValuePtr(line,key); if(!v) return false;
    while(*v==' '||*v=='\t') v++;
    if(!*v) return false;
    errno=0; char* end=nullptr; long x=strtol(v,&end,10);
    if(end==v) return false;
    while(*end==' '||*end=='\t'||*end=='\r'||*end=='\n') end++;
    if(*end) return false; // whole logical line must be the value; no smuggled suffix
    if(errno==ERANGE) x=(x<0?INT_MIN:INT_MAX);
    if(x>INT_MAX)x=INT_MAX; if(x<INT_MIN)x=INT_MIN;
    out=(int)x; return true;
}
static bool SettingsParseStringLine(const char* line,const char* key,string& out,size_t maxLen) {
    const char* v=SettingsValuePtr(line,key); if(!v) return false;
    while(*v==' '||*v=='\t') v++;
    string s=v; while(!s.empty()&&(s.back()=='\n'||s.back()=='\r')) s.pop_back();
    if(s.size()>maxLen) return false; // reject whole, never truncate identity/label
    out=s; return true;
}
bool SaveSettings() {
    string tmp=SettingsTmpPath();
    FILE* f=fopen(tmp.c_str(),"w"); if(!f){g_persistenceSaveFailed=true;return false;}
    int fileScene=g_sceneOverride?g_fileScene:settings.scene;
    int fileRich=g_richOverride?(g_fileRich?1:0):(settings.rich?1:0);
    int filePerf=g_perftimingOverride?g_filePerftiming:settings.perftiming;
    int rc=fprintf(f,"music=%d\nmusictrack=%d\nmusicauto=%d\nsfx=%d\nshadows=%d\nanim=%d\ncam=%d\nscene=%d\nquality=%d\nperf=%d\nfullscreen=%d\npanel=%d\nuianim=%d\ncine=%d\nrich=%d\nsceneshadow=%d\nmapsize=%d\nstudyshadows=%d\nsnapmode=%d\nperftiming=%d\nculltight=%d\nfpscap=%d\npost=%d\nhdrmsaa=%d\nfxaa=%d\naniso=%d\nboarddetail=%d\nautopreset=%d\nrectier=%d\nresw=%d\nresh=%d\nconfw=%d\nconfh=%d\nconfbpp=%d\nconfrate=%d\nconfmon=%s\nbench=%d\nbenchlabel=%s\nbenchmatrix=%d\n",
      settings.musicVol,settings.musicTrack,settings.musicAuto?1:0,settings.sfxVol,settings.shadows,settings.anim?1:0,settings.camSpeed,fileScene,settings.quality,settings.perf?1:0,settings.fullscreen?1:0,settings.panel?1:0,settings.uianim?1:0,settings.cine?1:0,fileRich,settings.sceneshadow?1:0,(g_mapsizeOverride&&g_fileMapsize>0)?g_fileMapsize:settings.mapsize,settings.studymap?1:0,settings.snapmode,filePerf,settings.culltight,settings.fpscap,settings.post,settings.hdrmsaa,settings.fxaa,settings.aniso,settings.boarddetail,settings.autopreset,settings.rectier,settings.resw,settings.resh,settings.confw,settings.confh,settings.confbpp,settings.confrate,settings.confmon.c_str(),settings.bench,settings.benchlabel,settings.benchmatrix);
    // Preserved lines BEFORE pawn block: guideacc stays last in file
    // (truncation argument + recovery-candidate completeness).
    for(size_t i=0;rc>=0&&i<g_preservedSettingsLines.size();i++){
        const string& l=g_preservedSettingsLines[i];
        if(fwrite(l.data(),1,l.size(),f)!=l.size()) rc=-1;
        else if(l.empty()||l.back()!='\n'){ if(fputc('\n',f)==EOF) rc=-1; }
    }
    if(rc>=0) rc=PawnSettingsWrite(f);
    bool wok=(rc>=0);
    bool sok=wok&&FileSync(f); // fflush+fsync/_commit before close/replace
    bool cok=(fclose(f)==0);
    if(!wok||!sok||!cok){remove(tmp.c_str());g_persistenceSaveFailed=true;return false;}
    FileReplaceResult rr=FileReplaceEx(tmp.c_str(),"settings.txt");
    if(rr==FileReplaceResult::Failed){remove(tmp.c_str());g_persistenceSaveFailed=true;return false;}
    if(rr==FileReplaceResult::PublishedUnconfirmed){
        // Published: transaction stands, callers must not roll back.
        // Durability unconfirmed is a standing persistence warning.
        g_persistenceSaveFailed=true; return true;
    }
    g_persistenceSaveFailed=false;
    { PawnPostPayload p; p.choice=PCHOICE_SETTINGS;
      PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED,p); } // direct SaveSettings success also clears generic post (fix L6)
    return true;
}
bool SaveSettingsOrStatus() {
    bool ok=SaveSettings();
    PawnPostPayload p; p.choice=PCHOICE_SETTINGS;
    if(!ok||PersistenceSaveFailed()) PawnStatusPost(POST_CHOICE_SAVE_FAILED,p); // incl. published-unconfirmed
    else PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED,p);
    return ok;
}
static bool SettingsCandidateComplete(const string& path) {
    ifstream in(path.c_str(),ios::binary); if(!in) return false;
    string line,lastKey; bool hasFmt=false,hasMusic=false,hasScene=false,any=false,lastGuideValid=false;
    while(std::getline(in,line)){
        if(line.size()>8192) return false;
        string k; if(SettingsLineKey(line.c_str(),k)){
            lastKey=k; any=true; lastGuideValid=false;
            int v;
            if(k=="pawnfmt"&&SettingsParseIntLine(line.c_str(),"pawnfmt",v)) hasFmt=true;
            if(k=="music"&&SettingsParseIntLine(line.c_str(),"music",v)) hasMusic=true;
            if(k=="scene"&&SettingsParseIntLine(line.c_str(),"scene",v)) hasScene=true;
            if(k=="guideacc"&&SettingsParseIntLine(line.c_str(),"guideacc",v)) lastGuideValid=true;
        } else if(line.find_first_not_of(" \t\r")!=string::npos){ lastKey.clear(); lastGuideValid=false; }
    }
    // Required fields parse-valid, incl. actual guideacc integer tail:
    // guideacc= / guideacc=not-a-number is incomplete, never recovery.
    return any&&hasFmt&&hasMusic&&hasScene&&lastKey=="guideacc"&&lastGuideValid;
}
static string FindSettingsRecoveryCandidate() {
    vector<string> names;
#ifdef _WIN32
    WIN32_FIND_DATAA fd; HANDLE h=FindFirstFileA("settings.txt*.tmp",&fd);
    if(h!=INVALID_HANDLE_VALUE){do{names.push_back(fd.cFileName);}while(FindNextFileA(h,&fd));FindClose(h);}
#else
    DIR* d=opendir("."); if(d){struct dirent* e;while((e=readdir(d))!=nullptr)names.push_back(e->d_name);closedir(d);}
#endif
    string best; long long bestTime=-1;
    for(size_t i=0;i<names.size();i++){
        const string& n=names[i]; bool shape=(n=="settings.txt.tmp");
        if(!shape&&n.rfind("settings.txt.",0)==0&&n.size()>17&&n.substr(n.size()-4)==".tmp"){
            shape=true; for(size_t j=13;j<n.size()-4;j++) if(n[j]<'0'||n[j]>'9') shape=false;
        }
        if(!shape||!SettingsCandidateComplete(n)) continue; // incomplete never recovery/first-run replacement; foreign files never removed
        struct stat st; long long mt=(stat(n.c_str(),&st)==0)?(long long)st.st_mtime:-1;
        if(mt>bestTime||(mt==bestTime&&n>best)){best=n;bestTime=mt;} // newest; deterministic name tie-break
    }
    return best;
}
static void LoadSettingsFrom(const string& path) {
    ifstream in(path.c_str(),ios::binary); if(!in) return;
    g_preservedSettingsLines.clear();
    string raw; bool first=true;
    while(std::getline(in,raw)){
        string line=raw; if(!line.empty()&&line.back()=='\r') line.pop_back();
        string parseLine=line;
        if(first&&parseLine.size()>=3&&(unsigned char)parseLine[0]==0xEF&&(unsigned char)parseLine[1]==0xBB&&(unsigned char)parseLine[2]==0xBF) parseLine.erase(0,3);
        first=false;
        if(line.size()>8192) continue; // overlong logical line rejected whole, never split/smuggled or written truncated
        string key; bool hasKey=SettingsLineKey(parseLine.c_str(),key);
        int v; string sv; bool handled=false;
        if(hasKey&&IsKnownSettingsKey(key)){
            if(key=="confmon"){ if(SettingsParseStringLine(parseLine.c_str(),"confmon",sv,511)){settings.confmon=sv;handled=true;} else continue; }
            else if(key=="benchlabel"){ if(SettingsParseStringLine(parseLine.c_str(),"benchlabel",sv,63)){strncpy(settings.benchlabel,sv.c_str(),63);settings.benchlabel[63]=0;handled=true;} else continue; }
            else if(SettingsParseIntLine(parseLine.c_str(),key.c_str(),v)){
                handled=true;
                if(key=="music")settings.musicVol=max(0,min(100,v));
                else if(key=="musictrack")settings.musicTrack=max(0,min(MusicTrackCount()-1,v));
                else if(key=="musicauto")settings.musicAuto=(v!=0);
                else if(key=="sfx")settings.sfxVol=max(0,min(100,v));
                else if(key=="shadows")settings.shadows=max(0,min(2,v));
                else if(key=="anim")settings.anim=(v!=0);
                else if(key=="cam")settings.camSpeed=max(0,min(2,v));
                else if(key=="scene")settings.scene=max(0,min(SCENE_COUNT-1,v));
                else if(key=="quality")settings.quality=max(0,min(2,v));
                else if(key=="perf")settings.perf=(v!=0);
                else if(key=="fullscreen")settings.fullscreen=(v!=0);
                else if(key=="panel")settings.panel=(v!=0);
                else if(key=="uianim")settings.uianim=(v!=0);
                else if(key=="cine")settings.cine=(v!=0);
                else if(key=="rich")settings.rich=(v!=0);
                else if(key=="sceneshadow")settings.sceneshadow=(v!=0)?1:0;
                else if(key=="mapsize")settings.mapsize=(v<=512)?512:(v<=1024)?1024:(v<=2048)?2048:4096;
                else if(key=="studyshadows")settings.studymap=(v!=0)?1:0;
                else if(key=="snapmode")settings.snapmode=max(-1,min(2,v));
                else if(key=="perftiming")settings.perftiming=(v!=0)?1:0;
                else if(key=="culltight")settings.culltight=(v!=0)?1:0;
                else if(key=="fpscap")settings.fpscap=v<0?0:v>2?2:v;
                else if(key=="post")settings.post=v?1:0;
                else if(key=="hdrmsaa")settings.hdrmsaa=v>=4?4:v>=2?2:0;
                else if(key=="fxaa")settings.fxaa=v?1:0;
                else if(key=="aniso")settings.aniso=v>=8?8:v>=4?4:v>=2?2:1;
                else if(key=="boarddetail")settings.boarddetail=v?1:0;
                else if(key=="autopreset")settings.autopreset=v?1:0;
                else if(key=="rectier")settings.rectier=v<0?0:v>3?3:v;
                else if(key=="resw")settings.resw=v;
                else if(key=="resh")settings.resh=v;
                else if(key=="confw")settings.confw=v;
                else if(key=="confh")settings.confh=v;
                else if(key=="confbpp")settings.confbpp=v;
                else if(key=="confrate")settings.confrate=v;
                else if(key=="bench")settings.bench=(v!=0)?1:0;
                else if(key=="benchmatrix")settings.benchmatrix=(v!=0)?1:0;
                else handled=PawnSettingsParse(parseLine.c_str());
            }
        }
        if(!handled) g_preservedSettingsLines.push_back(line); // unknown/comment/blank/malformed snapshot preserved verbatim
    }
    PawnSettingsLoaded();
    if(!((settings.resw==0&&settings.resh==0)||ResIsLadderPair(settings.resw,settings.resh))){settings.resw=0;settings.resh=0;}
    // L10 lone benchmatrix: clear now; next save writes cleared. bench+matrix untouched.
    if(settings.benchmatrix&&settings.bench!=1){settings.benchmatrix=0;printf("[settings] lone benchmatrix=1 cleared (bench is not 1)\n");fflush(stdout);}
    // D7 perftiming consume-before-run: persist cleared first; only then runtime stays on.
    if(settings.perftiming){
        g_perftimingOverride=true; g_filePerftiming=0;
        if(SaveSettings()){ /* runtime settings.perftiming remains 1 this launch; serializer writes 0 */ }
        else { settings.perftiming=0; g_filePerftiming=1; g_persistenceSaveFailed=true; printf("[settings] perftiming request could not be consumed (save failed); profiler not enabled, request left on disk\n"); fflush(stdout); }
    }
}
void LoadSettings() {
    FILE* f=fopen("settings.txt","r");
    if(f){fclose(f);LoadSettingsFrom("settings.txt");return;}
    if(errno==ENOENT){
        string cand=FindSettingsRecoveryCandidate(); // primary absent: newest complete tmp wins; primary existing always wins above
        if(!cand.empty()){printf("[settings] settings.txt missing; recovered complete candidate %s\n",cand.c_str());fflush(stdout);LoadSettingsFrom(cand);return;}
        gFirstRunPending=true;
    }
}

static void CompleteSettingsLoad() {
// PHASE 2 of the split loader - runs where LoadSettings used to
// be called (context current, before LoadModels). The first-run
// application: guess the hardware tier and apply Recommended
// once; committed only if the checked save lands (a failed save leaves
// the next launch a first run); never re-guessed afterwards.
    if (!gFirstRunPending) return;
    gFirstRunPending = false;
    settings.autopreset = 1;
    settings.rectier = RecommendTier();
    ApplyPreset(settings.rectier);
    if (SaveSettings()) gFirstRunApplied = true;
}

float CamFactor() { return settings.camSpeed == 0 ? 0.6f : settings.camSpeed == 2 ? 1.7f : 1.0f; }

// ----------------------------- fullscreen -----------------------------
bool fullscreenOn = false;
int savedWinX = 80, savedWinY = 80, savedWinW = 700, savedWinH = 700;

static const char* STAUNTON_WINDOW_TITLE = "Chess - Staunton " STAUNTON_VERSION; // the window title, shared by glutCreateWindow and the focus guard's window lookup (GameHwnd finds the window by it)

// ============================ resolution ============================
// The ceiling is the monitor's PREFERRED physical mode (DisplayConfig),
// never the largest enumerated mode; the fullscreen window is refitted
// by a three-stage asynchronous state machine (leave -> resize -> enter,
// each stage completing on observed state, never on assumed timing);
// verification reads the actual display mode back with dmFields
// validation and proves screen-space coverage on the intended monitor;
// confirmed modes refit and verify too (only the countdown is waived,
// and their preference save waits for verification);
// captures are mandatory before any apply; rollback targets are
// per-operation (the pending-previous for a transaction, the
// session-original for Native / leaving / shutdown); a failed
// restoration is a persistent recovery state, never a reported
// "reverted"; REFUSED_CLEAN means no mode change occurred - proven by
// read-back where a changing call was attempted.
// The three concepts stay separate in code: the
// PREFERENCE (settings.resw/resh), the APPLIED MODE (the Win32 block),
// the CONFIRMATION RECORD (settings.conf*). The display-mode core is
// Windows-only; elsewhere a fullscreen resolution behaves as Native.

static ResStatus gResStatus; // the last resolution problem (identity + payload), shown on the Resolution row until another choice succeeds
static ResStatus gResNotice; // prominent dismissible overlay notice on refusal/revert
static ResStatus ResPlain(ResStatusId code) { ResStatus r; r.code = code; return r; }
static ResStatus ResSized(ResStatusId code, int w, int h) { ResStatus r; r.code = code; r.w = w; r.h = h; return r; }
static void ResSetStatus(const ResStatus& s) { gResStatus = s; glutPostRedisplay(); }
static void ResSetFailure(const ResStatus& s) { gResStatus = s; gResNotice = s; glutPostRedisplay(); }
string ResStatusText() { return ResStatusDisplayIn(gResStatus, UiCommittedLang()); }
bool ResNoticeActive() { return gResNotice.code != RS_NONE && !ResConfirmActive(); }
string ResNoticeText() { return ResStatusDisplayIn(gResNotice, UiCommittedLang()); }
void ResNoticeDismiss() { if (gResNotice.code != RS_NONE) { gResNotice = ResStatus(); glutPostRedisplay(); } }
void RestoreAllDisplayModes(); // defined below; the atexit registration inside the Win32 block needs it early

static void ResWindowedSizeFor(int& w, int& h); // below, after the monitor helpers

#ifdef _WIN32
// A retained display mode: the full DEVMODEA buffer - the public struct
// PLUS up to 8192 bytes of driver-private data (dmDriverExtra). The
// capacity is declared BEFORE every enumeration call, as the API
// requires; a driver needing more makes the mode unusable (fail safe).
struct ModeBuf {
    vector<unsigned char> data;
    ModeBuf() : data(sizeof(DEVMODEA) + 8192) { reset(); }
    void reset() { memset(data.data(), 0, data.size()); dm()->dmSize = sizeof(DEVMODEA); dm()->dmDriverExtra = 8192; }
    DEVMODEA* dm() { return (DEVMODEA*)data.data(); }
    const DEVMODEA* dm() const { return (const DEVMODEA*)data.data(); }
};

static map<string, ModeBuf> gOrigModes; // device name -> the mode that device ran before Staunton first changed it this session (ENUM_CURRENT_SETTINGS captures)
static string gFsDevice;                // the device carrying Staunton's applied fullscreen mode, when one is applied
static bool gFsModeApplied = false;

static HWND GameHwnd() { static HWND h = NULL; if (!h) h = FindWindowA(NULL, STAUNTON_WINDOW_TITLE); return h; }

static bool ResCaptureCurrent(const string& dev, ModeBuf& out) {
    out.reset();
    return EnumDisplaySettingsExA(dev.c_str(), ENUM_CURRENT_SETTINGS, out.dm(), 0) != 0;
}

// A read-back of the live mode with dmFields validation: a field is
// trusted only when its flag says the API populated it. The
// refresh is -1 when no concrete frequency is reported - 0/1 are the
// DEFAULT sentinel, never a literal rate.
struct ModeReadback { bool ok = false; int w = 0, h = 0, bpp = 0, rate = -1; };
static ModeReadback ResReadCurrent(const string& dev) {
    ModeReadback r;
    ModeBuf cur;
    if (!ResCaptureCurrent(dev, cur)) return r;
    const DEVMODEA* d = cur.dm();
    DWORD f = d->dmFields;
    if (!(f & DM_PELSWIDTH) || !(f & DM_PELSHEIGHT) || !(f & DM_BITSPERPEL)) return r;
    r.w = (int)d->dmPelsWidth; r.h = (int)d->dmPelsHeight; r.bpp = (int)d->dmBitsPerPel;
    if ((f & DM_DISPLAYFREQUENCY) && d->dmDisplayFrequency > 1) r.rate = (int)d->dmDisplayFrequency;
    r.ok = true;
    return r;
}
static bool ResReadbackMatches(const ModeBuf& m, const ModeReadback& r) {
    const DEVMODEA* d = m.dm();
    if (!r.ok || r.w != (int)d->dmPelsWidth || r.h != (int)d->dmPelsHeight || r.bpp != (int)d->dmBitsPerPel) return false;
// Refresh: an explicitly recorded rate
// must be confirmed by the read-back - a restore that lands the
// right size at the WRONG rate is not the mode that was asked for.
// A DEFAULT rate (the field absent, or the 0/1 sentinel) is the
// deliberate policy "the driver chooses" and accepts any reported
// rate - the same rule verification applies to a fresh candidate.
    if ((d->dmFields & DM_DISPLAYFREQUENCY) && d->dmDisplayFrequency > 1 && r.rate != (int)d->dmDisplayFrequency) return false;
    return true;
}
static bool ResSameMode(const ModeBuf& a, const ModeBuf& b) {
    const DEVMODEA* x = a.dm(); const DEVMODEA* y = b.dm();
    if (x->dmPelsWidth != y->dmPelsWidth || x->dmPelsHeight != y->dmPelsHeight || x->dmBitsPerPel != y->dmBitsPerPel) return false;
// Refresh: when BOTH records carry a
// concrete rate they must agree - otherwise a mode restored at a
// different refresh would read as "the original is back" and the
// applied-mode bookkeeping would skip a restore still owed.
// When exactly ONE side
// carries a concrete rate, identity is UNPROVEN - and this
// comparison backs the restoration bookkeeping, where unproven
// must read as "not identical": the conservative answer costs at
// most one extra checked restore, the optimistic one can skip a
// restore that is actually owed. (The DEFAULT candidate policy
// in ResReadbackMatches is a different question.)
    bool xRate = (x->dmFields & DM_DISPLAYFREQUENCY) && x->dmDisplayFrequency > 1;
    bool yRate = (y->dmFields & DM_DISPLAYFREQUENCY) && y->dmDisplayFrequency > 1;
    if (xRate && yRate) return x->dmDisplayFrequency == y->dmDisplayFrequency;
    if (xRate != yRate) return false;
    return true;
}

// The monitor behind the game window, resolved once per adapter for the
// session: the persistent physical identity and the preferred
// physical mode come from the Display Configuration path whose SOURCE
// name matches the window monitor's GDI device name - one mechanism for
// both, so they can never disagree about which monitor they describe.
struct ResMonitorInfo {
    string szDevice;      // the window monitor's GDI device name (the ChangeDisplaySettingsExA-side identity)
    string monId;         // the target's monitorDevicePath as UTF-8; "" = unavailable or ambiguous (fail closed)
    int prefW = 0, prefH = 0; // the target's preferred physical mode; 0 = unavailable
};
static map<string, ResMonitorInfo> gMonCache; // adapter DeviceName -> resolved info

static bool WideToUtf8(const wchar_t* in, string& out) {
    out.clear();
    int need = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, in, -1, NULL, 0, NULL, NULL);
    if (need <= 1) return false; // conversion failed (or the string was empty) - identity unavailable, never substituted
    vector<char> buf(need);
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, in, -1, buf.data(), need, NULL, NULL) != need) return false;
    out = buf.data();
    return true;
}

static bool ResResolveDevice(string& devName, ResMonitorInfo& info) {
    devName.clear(); info = ResMonitorInfo();
    HWND hwnd = GameHwnd();
    if (!hwnd) return false;
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXA mi; mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoA(mon, &mi)) return false;
    info.szDevice = mi.szDevice;
    DISPLAY_DEVICEA ad; memset(&ad, 0, sizeof(ad)); ad.cb = sizeof(ad);
    bool found = false;
    for (DWORD i = 0; EnumDisplayDevicesA(NULL, i, &ad, 0); i++) {
        if (strcmp(ad.DeviceName, mi.szDevice) == 0) { found = true; break; }
        memset(&ad, 0, sizeof(ad)); ad.cb = sizeof(ad);
    }
    if (!found) return false;
    devName = ad.DeviceName; // the enumerated adapter name - the only kind ChangeDisplaySettingsExA accepts
    auto cit = gMonCache.find(devName);
    if (cit != gMonCache.end()) { info.monId = cit->second.monId; info.prefW = cit->second.prefW; info.prefH = cit->second.prefH; return true; }
    // The DisplayConfig walk. Buffer sizing races the topology, so an
    // ERROR_INSUFFICIENT_BUFFER retries the whole sizing+query pair
    // (bounded) instead of reading as "no monitor".
    wchar_t szDevW[64];
    MultiByteToWideChar(CP_ACP, 0, mi.szDevice, -1, szDevW, 64);
    for (int attempt = 0; attempt < 3; attempt++) {
        UINT32 nPaths = 0, nModes = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &nPaths, &nModes) != ERROR_SUCCESS) break;
        vector<DISPLAYCONFIG_PATH_INFO> paths(nPaths);
        vector<DISPLAYCONFIG_MODE_INFO> modes(nModes);
        LONG rc = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &nPaths, paths.data(), &nModes, modes.data(), NULL);
        if (rc == ERROR_INSUFFICIENT_BUFFER) continue;
        if (rc != ERROR_SUCCESS) break;
        int matches = 0; bool ambiguous = false;
        string theId; int pw = 0, ph = 0;
        for (UINT32 i = 0; i < nPaths; i++) {
            DISPLAYCONFIG_SOURCE_DEVICE_NAME sn; memset(&sn, 0, sizeof(sn));
            sn.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME; sn.header.size = sizeof(sn);
            sn.header.adapterId = paths[i].sourceInfo.adapterId; sn.header.id = paths[i].sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&sn.header) != ERROR_SUCCESS) continue;
            if (wcscmp(sn.viewGdiDeviceName, szDevW) != 0) continue;
            DISPLAYCONFIG_TARGET_DEVICE_NAME tn; memset(&tn, 0, sizeof(tn));
            tn.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME; tn.header.size = sizeof(tn);
            tn.header.adapterId = paths[i].targetInfo.adapterId; tn.header.id = paths[i].targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&tn.header) != ERROR_SUCCESS) continue;
            string idu;
            if (!WideToUtf8(tn.monitorDevicePath, idu)) continue;
            DISPLAYCONFIG_TARGET_PREFERRED_MODE pm; memset(&pm, 0, sizeof(pm));
            pm.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_PREFERRED_MODE; pm.header.size = sizeof(pm);
            pm.header.adapterId = paths[i].targetInfo.adapterId; pm.header.id = paths[i].targetInfo.id;
            int tw = 0, th = 0;
            if (DisplayConfigGetDeviceInfo(&pm.header) == ERROR_SUCCESS && pm.width > 0 && pm.height > 0) { tw = (int)pm.width; th = (int)pm.height; }
            if (matches == 0) { theId = idu; pw = tw; ph = th; }
            else if (idu != theId) ambiguous = true; // a DIFFERENT physical target shares this source (clone) - fail closed, never guess
            matches++;
        }
        if (matches > 0 && !ambiguous) { info.monId = theId; info.prefW = pw; info.prefH = ph; }
        break;
    }
    gMonCache[devName] = info;
    return true;
}

// The ceiling for one device: its preferred physical mode,
// else the session-original's dimensions as the conservative fallback.
// Never the largest enumerated mode.
static bool ResCeilingDims(const string& dev, const ResMonitorInfo& info, int& cw, int& ch) {
    if (info.prefW > 0 && info.prefH > 0) { cw = info.prefW; ch = info.prefH; return true; }
    auto it = gOrigModes.find(dev);
    if (it != gOrigModes.end()) { cw = (int)it->second.dm()->dmPelsWidth; ch = (int)it->second.dm()->dmPelsHeight; return true; }
    ModeReadback r = ResReadCurrent(dev);
    if (r.ok) { cw = r.w; ch = r.h; return true; }
    return false;
}

// Candidate selection: fields are trusted
// only when dmFields says they were populated; the current bit depth is
// preferred; the highest EXPLICIT refresh wins, where 0/1 (or an absent
// frequency field) is the hardware-default sentinel, never a literal rate.
static bool ResFindCandidate(const string& dev, int w, int h, ModeBuf& out, int& outBpp, int& outRateId) {
    ModeBuf cur; int curBpp = 0;
    if (ResCaptureCurrent(dev, cur)) curBpp = (int)cur.dm()->dmBitsPerPel;
    bool have = false; int bestScore = -1;
    for (DWORD i = 0; ; i++) {
        ModeBuf c;
        if (!EnumDisplaySettingsExA(dev.c_str(), (int)i, c.dm(), 0)) break;
        DEVMODEA* d = c.dm();
        DWORD need = DM_PELSWIDTH | DM_PELSHEIGHT | DM_BITSPERPEL;
        if ((d->dmFields & need) != need) continue;
        if ((int)d->dmPelsWidth != w || (int)d->dmPelsHeight != h) continue;
        if (d->dmDriverExtra > 8192) continue; // cannot retain it whole - fail safe
        bool rateExplicit = (d->dmFields & DM_DISPLAYFREQUENCY) && d->dmDisplayFrequency > 1;
        int rateId = rateExplicit ? (int)d->dmDisplayFrequency : -1;
        int score = 0;
        if ((int)d->dmBitsPerPel == curBpp) score += 100000; // current depth first
        else score += (int)d->dmBitsPerPel;                  // else the deepest available
        score += rateExplicit ? (int)d->dmDisplayFrequency : 0; // explicit rates outrank the default option
        if (!have || score > bestScore) { have = true; bestScore = score; out = c; outBpp = (int)d->dmBitsPerPel; outRateId = rateId; }
    }
    return have;
}

// A resolution change never moves the monitor in the virtual desktop and
// never rotates it: both fields are stripped from every
// candidate before it is tested, applied or restored.
static void ResStripFields(ModeBuf& m) { m.dm()->dmFields &= ~(DM_POSITION | DM_DISPLAYORIENTATION); }
static bool ResTestMode(const string& dev, ModeBuf& m) {
    ResStripFields(m);
    return ChangeDisplaySettingsExA(dev.c_str(), m.dm(), NULL, CDS_TEST, NULL) == DISP_CHANGE_SUCCESSFUL;
}
static bool ResApplyModeRaw(const string& dev, ModeBuf& m) {
    ResStripFields(m);
    return ChangeDisplaySettingsExA(dev.c_str(), m.dm(), NULL, CDS_FULLSCREEN, NULL) == DISP_CHANGE_SUCCESSFUL;
}
static bool ResRestoreModeRaw(const string& dev, ModeBuf& m) {
    ResStripFields(m);
    return ChangeDisplaySettingsExA(dev.c_str(), m.dm(), NULL, 0, NULL) == DISP_CHANGE_SUCCESSFUL;
}
// A restore counts as successful only when a field-validated read-back
// shows the target mode actually active - an API success
// return alone never clears a recovery or completes a rollback.
static bool ResTryRestoreChecked(const string& dev, const ModeBuf& targetIn) {
    ModeBuf t = targetIn;
    if (!ResRestoreModeRaw(dev, t)) return false;
    return ResReadbackMatches(targetIn, ResReadCurrent(dev));
}
static bool ResCaptureOriginal(const string& dev) { // before the changing call, never after; the result is reported - capture is a precondition, not a courtesy
    if (gOrigModes.find(dev) != gOrigModes.end()) return true;
    ModeBuf cur;
    if (!ResCaptureCurrent(dev, cur)) return false;
    gOrigModes[dev] = cur;
    return true;
}
static void ResRegisterAtexit() {
    static bool done = false;
    if (!done) { done = true; atexit(RestoreAllDisplayModes); }
}

// The confirmation-record match (the rate rule): an explicit
// candidate rate must equal the record exactly; a DEFAULT-policy
// candidate pre-matches only a DEFAULT record - against a record
// holding an effective rate its landing rate is unknowable in advance,
// so it runs the transaction and re-records.
static bool ResRecordMatches(const string& monId, int w, int h, int bpp, int rateId) {
    if (monId.empty() || settings.confmon != monId || settings.confw != w || settings.confh != h || settings.confbpp != bpp) return false;
    if (rateId > 0) return settings.confrate == rateId;
    return settings.confrate == -1;
}
#endif // _WIN32

// The three UI queries share one cached lookup: the row's description
// renders every frame while the row is selected, and a candidate
// enumeration per frame would be real churn. The cache refreshes at
// most twice a second; the APPLY paths never use it - they resolve and
// enumerate fresh, on the click.
#ifdef _WIN32
struct ResQueryCache { int w = -1, h = -1; bool offered = false, confirmed = false, above = false; int cw = 0, ch = 0; DWORD tick = 0; };
static ResQueryCache g_resQueryCache;
static void ResQueryMode(int w, int h, ResQueryCache& q) {
    DWORD now = GetTickCount();
    if (q.w == w && q.h == h && now - q.tick < 500) return;
    q.w = w; q.h = h; q.tick = now;
    q.offered = false; q.confirmed = false; q.above = false; q.cw = 0; q.ch = 0;
    string dev; ResMonitorInfo info; ModeBuf cand; int bpp = 0, rateId = 0;
    if (!ResResolveDevice(dev, info)) return;
    if (ResCeilingDims(dev, info, q.cw, q.ch) && (w > q.cw || h > q.ch)) { q.above = true; return; }
    if (!ResFindCandidate(dev, w, h, cand, bpp, rateId)) return;
    q.offered = true;
    q.confirmed = ResRecordMatches(info.monId, w, h, bpp, rateId);
}
#endif // _WIN32

bool ResIsConfirmed(int w, int h) { // the row's description shares this one rule with the apply paths (which re-derive it fresh inside ResOpenModeTx)
#ifdef _WIN32
    ResQueryMode(w, h, g_resQueryCache); return g_resQueryCache.confirmed;
#else
    (void)w; (void)h; return false;
#endif
}
bool ResModeOffered(int w, int h) {
#ifdef _WIN32
    ResQueryMode(w, h, g_resQueryCache); return g_resQueryCache.offered;
#else
    (void)w; (void)h; return false;
#endif
}
bool ResAboveCeiling(int w, int h, int& ceilW, int& ceilH) {
    ceilW = 0; ceilH = 0;
#ifdef _WIN32
    ResQueryMode(w, h, g_resQueryCache); ceilW = g_resQueryCache.cw; ceilH = g_resQueryCache.ch; return g_resQueryCache.above;
#else
    (void)w; (void)h; return false;
#endif
}

#ifdef _WIN32
// The restoration recovery state: entered when a restore
// call fails or its read-back disagrees. It holds the device and THE
// FAILED OPERATION'S target - never a global default - and retries on
// the frame tick until a checked restore lands. While it is active no
// new resolution transaction may open.
struct ResRecovery {
    bool active = false;
    string device;
    ModeBuf target;
    chrono::steady_clock::time_point nextTry;
    bool refitOwed = false; //a fullscreen refit is owed when the target lands - remembered HERE, because on a first fullscreen entry the transaction never committed and gFsDevice was never assigned, so the tick cannot infer it from the bookkeeping
};
static ResRecovery gRecovery;
// (the RES_RECOVERY_STATUS text is RES-B02 in the string table now)
static void ResArmFinish(const string& dev, const ModeBuf& target, bool wasApplied, const ResStatus& status, const string& szDevice); // defined with the transaction machinery below
bool ResConfirmActive(); // defined with the transaction state below
static void ResEnterRecovery(const string& dev, const ModeBuf& target) {
    gRecovery.active = true;
    gRecovery.device = dev;
    gRecovery.target = target;
    gRecovery.nextTry = chrono::steady_clock::now() + chrono::seconds(1);
    gRecovery.refitOwed = true; // every current entry path is a fullscreen context (a row change, a fullscreen entry, a rollback, a Native restore) - the tick re-verifies the window is actually fullscreen before arming anything
    ResSetFailure(ResPlain(RS_RECOVERY));
}
static void ResRecoveryTick() {
    if (!gRecovery.active) return;
    if (chrono::steady_clock::now() < gRecovery.nextTry) return;
    gRecovery.nextTry = chrono::steady_clock::now() + chrono::seconds(1);
    string dev = gRecovery.device;
    if (ResTryRestoreChecked(dev, gRecovery.target)) {
        ModeBuf landed = gRecovery.target;
        gRecovery.active = false;
        bool refitOwed = gRecovery.refitOwed;
        gRecovery.refitOwed = false;
        auto oit = gOrigModes.find(dev);
        bool wasApplied = !(oit != gOrigModes.end() && ResSameMode(oit->second, landed)); // computed for any device: a FINISH pass armed below borrows it even when gFsDevice was never assigned (the first-entry path)
        if (gFsDevice == dev) gFsModeApplied = wasApplied; // refresh the applied-mode bookkeeping for what actually landed
// restoring the mode is not the whole recovery -
// the fullscreen window may still be fitted to the failed
// attempt's size. When a refit is owed, the window is
// fullscreen and no transaction is open, arm a refit-only
// FINISH pass at the restored size, verified like any other
// completion; the restored status lands with it. The owed
// flag - not gFsDevice - carries this, so the first-entry
// failure (where nothing ever committed) is covered too.
        if (refitOwed && glutGet(GLUT_FULL_SCREEN) == 1 && !ResConfirmActive()) {
            ResArmFinish(dev, landed, wasApplied, ResPlain(RS_RESTORED), dev);
            return;
        }
        ResSetStatus(ResPlain(RS_RESTORED));
    }
}
#endif // _WIN32

// The pending transaction. The pending values live HERE, never in
// settings, until a commit saves them through a checked save - so no
// ordinary save path can commit them. States: REFIT (the
// three-stage window refit), VERIFYING (mode + coverage proof), ARMED
// (verified, the prompt drawn but not yet presented), PENDING (the
// countdown, running from presentation). Kinds: ROW (a change while
// fullscreen), ENTRY (a custom preference applied on fullscreen
// entry), NATIVE (restoring the session-original in fullscreen),
// FINISH (a refit-only completion after a rollback - the mode is
// already where it belongs; only the window must catch up).
enum ResTxState { RTX_NONE, RTX_REFIT, RTX_VERIFYING, RTX_ARMED, RTX_PENDING };
enum ResTxKind { TK_ROW, TK_ENTRY, TK_NATIVE, TK_FINISH };
struct ResTx {
    ResTxState state = RTX_NONE;
    ResTxKind kind = TK_ROW;
    bool confirmed = false; // the record matched at open: the countdown is waived, the refit and verification are NOT
    string device, szDevice, monId;
    int w = 0, h = 0, bpp = 0, rateId = 0; // rateId: the requested refresh POLICY (-1 = DEFAULT, the driver chooses)
    int effRate = -1;                     // the effective rate read back at verification (-1 = not reported)
    int oldResw = 0, oldResh = 0;         // the preference as it was when the transaction opened
    int oldConfW = 0, oldConfH = 0, oldConfBpp = 0, oldConfRate = 0; string oldConfMon; // the record as it was, for the failed-save rollback
    int refitStage = 0; bool refitCalled = false; // 0 LEAVE, 1 RESIZE, 2 ENTER - each issues its call once and completes on observed state
    chrono::steady_clock::time_point refitDeadline, refitStageStart, verifyDeadline, deadline;
    ResStatus pendingStatus; // TK_FINISH: the failure identity to show once the window has caught up (RS_NONE = stay silent, e.g. an Esc rollback)
#ifdef _WIN32
    ModeBuf prevMode; bool prevValid = false; // the mode active immediately before this transaction (captured before the changing call - mandatory)
    ModeBuf appliedMode;                      // the candidate that was applied
    ModeBuf finishTarget; bool finishTargetValid = false; // TK_FINISH: the mode the pass must end at, preserved so a mode-side verification failure can re-prove it instead of settling on an unverified display
    bool finishRetried = false;               // TK_FINISH: the single re-prove + refit retry has been spent
#endif
};
static ResTx gTx;

bool ResConfirmActive() { return gTx.state != RTX_NONE; }
int ResConfirmPhase() { return gTx.state == RTX_NONE ? 0 : (gTx.state == RTX_REFIT || gTx.state == RTX_VERIFYING) ? 1 : 2; }
void ResConfirmPendingSize(int& w, int& h) { if (gTx.kind == TK_NATIVE) { w = 0; h = 0; } else { w = gTx.w; h = gTx.h; } }
int ResConfirmSecondsLeft() {
    if (gTx.state != RTX_PENDING) return 15;
    double s = chrono::duration<double>(gTx.deadline - chrono::steady_clock::now()).count();
    int v = (int)ceil(s); return v < 0 ? 0 : v > 15 ? 15 : v;
}

#ifdef _WIN32
// Starts the refit stages toward the transaction's current (w,h).
static void ResTxBeginRefit() {
    gTx.state = RTX_REFIT;
    gTx.refitStage = 0;
    gTx.refitCalled = false;
    gTx.refitDeadline = chrono::steady_clock::now() + chrono::seconds(2);
    glutPostRedisplay();
}

// Arms a refit-only FINISH pass at a mode that is ALREADY in effect:
// carries the target's bpp and refresh policy plus the
// monitor identity, so the completion is proven by the same
// ResVerifyNow checks as any other transaction
// instead of trusting GLUT_FULL_SCREEN alone. prevValid is borrowed:
// whether a custom mode remains applied at the finish size.
static void ResArmFinish(const string& dev, const ModeBuf& target, bool wasApplied, const ResStatus& status, const string& szDevice) {
    const DEVMODEA* td = target.dm();
    gTx = ResTx();
    gTx.kind = TK_FINISH;
    gTx.device = dev; gTx.szDevice = szDevice;
    gTx.w = (int)td->dmPelsWidth; gTx.h = (int)td->dmPelsHeight; gTx.bpp = (int)td->dmBitsPerPel;
    gTx.rateId = ((td->dmFields & DM_DISPLAYFREQUENCY) && td->dmDisplayFrequency > 1) ? (int)td->dmDisplayFrequency : -1;
    gTx.pendingStatus = status;
    gTx.prevValid = wasApplied;
    gTx.finishTarget = target; gTx.finishTargetValid = true; //preserved for ResFinishFail's mode-failure path
    ResTxBeginRefit();
}

// A FINISH pass verified: settle the applied-mode bookkeeping and
// deliver the status the pass was armed with ("" = stay silent).
static void ResFinishComplete() {
    gFsDevice = gTx.device;
    gFsModeApplied = gTx.prevValid; // borrowed at arming
    ResStatus st = gTx.pendingStatus;
    gTx.state = RTX_NONE;
    if (st.code != RS_NONE) ResSetFailure(st); else { gResStatus = ResStatus(); gResNotice = ResStatus(); }
    glutPostRedisplay();
}

// A FINISH pass whose final proof failed. A GEOMETRY failure is
// settled here: the mode side was proven by the checked restore that
// armed the pass, so the bookkeeping settles on that known state and
// only the wording reports the failure, in the established FINISH
// vocabulary. A MODE failure is different: the read-back contradicts
// the restore, so the display
// is NOT known to be at the target - the target is re-proven with a
// checked restore, one refit retry is allowed if it lands, and
// recovery takes the target if it cannot be proven at all. The
// bookkeeping never settles on an unverified mode.
static void ResFinishFail(const string& failKind) {
    if (failKind == "mode" && gTx.finishTargetValid) {
        string dev = gTx.device, szDevice = gTx.szDevice;
        ModeBuf target = gTx.finishTarget;
        bool wasApplied = gTx.prevValid;
        ResStatus st = gTx.pendingStatus;
        bool retried = gTx.finishRetried;
        if (!ResTryRestoreChecked(dev, target) || retried) { gTx.state = RTX_NONE; ResEnterRecovery(dev, target); return; }
        ResArmFinish(dev, target, wasApplied, st, szDevice);
        gTx.finishRetried = true;
        return;
    }
    ResStatus fail = ResSized(failKind == "fit" ? RS_WINDOW_FIT : RS_NOT_APPLIED, gTx.w, gTx.h);
    gFsDevice = gTx.device;
    gFsModeApplied = gTx.prevValid; // borrowed at arming
    gTx.state = RTX_NONE;
    ResSetFailure(fail);
    glutPostRedisplay();
}

// Rolls the transaction back to its pending-previous mode: a CHECKED
// restore, then a refit-only FINISH pass so the window catches up with
// the restored mode while the game stays fullscreen. A failed restore
// is never called "reverted" - it enters the recovery state with the
// pending-previous as its target.
static void ResTxRollbackStart(const ResStatus& reason) {
    string dev = gTx.device;
    string szDevice = gTx.szDevice;
    ModeBuf prev = gTx.prevMode;
    bool prevOk = gTx.prevValid;
    if (!prevOk || !ResTryRestoreChecked(dev, prev)) { gTx.state = RTX_NONE; ResEnterRecovery(dev, prev); return; }
    bool wasApplied = true; // after a successful rollback the applied state is whatever prev is relative to the device original
    auto it = gOrigModes.find(dev);
    if (it != gOrigModes.end() && ResSameMode(it->second, prev)) wasApplied = false;
    ResArmFinish(dev, prev, wasApplied, reason, szDevice);
}

// Verification passed. Commits the transaction kind's bookkeeping -
// including its checked save, which happens ONLY now, after the refit
// and verification. (TK_FINISH never routes here: its
// completion is ResFinishComplete, on the same proof.)
static void ResCommitTx() {
    bool resCommitted = false; // Stage 3: a resolution value actually changed and its save succeeded - the fiddle count is taken at this commit, never at the request
    if (gTx.kind == TK_ROW && gTx.confirmed) {
        int ow = gTx.oldResw, oh = gTx.oldResh;
        settings.resw = gTx.w; settings.resh = gTx.h;
        if (!SaveSettings()) {
            settings.resw = ow; settings.resh = oh;
            ResTxRollbackStart(ResPlain(RS_SAVE_FAILED)); // checked restore + the window's refit back, or recovery - never a bare mode restore
            return;
        }
        resCommitted = (gTx.w != ow || gTx.h != oh);
    } else if (gTx.kind == TK_NATIVE) {
        int ow = gTx.oldResw, oh = gTx.oldResh;
        settings.resw = 0; settings.resh = 0;
        if (!SaveSettings()) {
            settings.resw = ow; settings.resh = oh;
// the save failing after a successful restore
// rolls back to the pending-previous (the custom mode that
// was active) through the full rollback path.
            ResTxRollbackStart(ResPlain(RS_SAVE_FAILED));
            return;
        }
        resCommitted = (ow != 0 || oh != 0);
        gFsModeApplied = false; // the desktop is back at its session-original mode
    }
    if (resCommitted) PawnNoteResolutionCommitted();
    // TK_ENTRY (either flavour) and unconfirmed kinds have nothing to
    // save here: an entry's preference was already persisted, and an
    // unconfirmed ROW commits through ResConfirmAnswer instead.
    if (gTx.kind == TK_ROW || gTx.kind == TK_ENTRY) { gFsDevice = gTx.device; gFsModeApplied = true; }
    gTx.state = RTX_NONE;
    gResStatus = ResStatus();
    glutPostRedisplay();
}

// A verification or refit failure. The wording distinguishes a mode
// that did not take effect from a window that did not fit;
// a Native failure after its restore succeeded re-applies the
// pending-previous instead.
static void ResTxFail(const string& failKind) {
    ResStatus reason = ResSized(failKind == "fit" ? RS_WINDOW_FIT : RS_NOT_APPLIED, gTx.w, gTx.h);
    if (gTx.kind == TK_NATIVE) {
        // the display sits at the session-original; rolling back means
        // re-applying the custom mode that was active before.
        string dev = gTx.device;
        string szDevice = gTx.szDevice;
        ModeBuf prev = gTx.prevMode;
        ModeBuf apply = prev;
        bool ok = gTx.prevValid && ResApplyModeRaw(dev, apply) && ResReadbackMatches(prev, ResReadCurrent(dev));
        if (!ok) { gTx.state = RTX_NONE; ResEnterRecovery(dev, prev); return; }
        ResArmFinish(dev, prev, true, reason, szDevice); // a custom mode is applied at the finish size
        return;
    }
    ResTxRollbackStart(reason);
}
#endif // _WIN32

void ResConfirmAnswer(bool keep) {
    if (gTx.state != RTX_PENDING) return; // answers count once the prompt has been presented (the gate swallows everything else meanwhile)
    if (!keep) {
#ifdef _WIN32
        ResTxRollbackStart(ResStatus()); // Esc: silent
#else
        gTx.state = RTX_NONE;
#endif
        return;
    }
    // Commit: the preference (ROW) and/or the confirmation record,
    // through ONE checked save. A failed save rolls back exactly like
    // Esc - and restores the previous record, never a half-written one.
    if (gTx.kind == TK_ROW) { settings.resw = gTx.w; settings.resh = gTx.h; }
    settings.confw = gTx.w; settings.confh = gTx.h; settings.confbpp = gTx.bpp;
    settings.confrate = gTx.effRate > 0 ? gTx.effRate : -1; // the EFFECTIVE rate when Windows reported one
    settings.confmon = gTx.monId;
    if (!SaveSettings()) {
        settings.resw = gTx.oldResw; settings.resh = gTx.oldResh;
        settings.confw = gTx.oldConfW; settings.confh = gTx.oldConfH; settings.confbpp = gTx.oldConfBpp; settings.confrate = gTx.oldConfRate; settings.confmon = gTx.oldConfMon;
#ifdef _WIN32
        ResTxRollbackStart(ResPlain(RS_CONFIRM_SAVE_REVERTED)); // gap G5: this wording is in neither the census RES-B list nor the spec's 13 codes - it carries its own identity (Step 2 report)
#else
        gTx.state = RTX_NONE;
#endif
        return;
    }
#ifdef _WIN32
    gFsDevice = gTx.device; gFsModeApplied = true;
#endif
    if (gTx.kind == TK_ROW && (gTx.w != gTx.oldResw || gTx.h != gTx.oldResh)) PawnNoteResolutionCommitted(); // the confirmation committed a changed resolution (Stage 3): counted here, at the commit - an unconfirmed or rolled-back change never reaches this line
    gTx.state = RTX_NONE;
    gResStatus = ResStatus();
    glutPostRedisplay();
}

void ResConfirmFramePresented() {
// the countdown starts only after a frame that
// drew the overlay has actually been SWAPPED to the screen.
    if (gTx.state == RTX_ARMED) { gTx.state = RTX_PENDING; gTx.deadline = chrono::steady_clock::now() + chrono::seconds(15); }
}

#ifdef _WIN32
// The three refit stages: each issues ONE FreeGLUT call,
// returns to the event loop, and completes only on its OBSERVED state -
// the design assumes no synchronous behaviour from any FreeGLUT build.
// At a cold start the window is windowed, so LEAVE is satisfied
// immediately and no exit event is ever waited for.
static void ResLogFitFail(const char* where, int stage) {
    HWND hwnd = GameHwnd();
    RECT cr{0,0,0,0}; POINT tl{0,0}, br{0,0};
    MONITORINFOEXA mi; mi.cbSize = sizeof(mi); memset(&mi.rcMonitor, 0, sizeof(mi.rcMonitor)); mi.szDevice[0] = 0;
    if (hwnd) {
        GetClientRect(hwnd, &cr); tl = {cr.left, cr.top}; br = {cr.right, cr.bottom};
        ClientToScreen(hwnd, &tl); ClientToScreen(hwnd, &br);
        HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
        if (mon) GetMonitorInfoA(mon, &mi);
    }
    int gw = glutGet(GLUT_WINDOW_WIDTH), gh = glutGet(GLUT_WINDOW_HEIGHT), fs = glutGet(GLUT_FULL_SCREEN);
    fprintf(stderr, "[res-fit-fail] %s stage=%d target=%dx%d win=%dx%d glut=%dx%d fs=%d client=(%ld,%ld,%ld,%ld) mon=(%ld,%ld,%ld,%ld) dev=%s/%s\n",
            where, stage, gTx.w, gTx.h, winW, winH, gw, gh, fs,
            tl.x, tl.y, br.x, br.y, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right, mi.rcMonitor.bottom,
            gTx.szDevice.c_str(), mi.szDevice);
    fflush(stderr);
}

static void ResRefitTick() {
    if (chrono::steady_clock::now() > gTx.refitDeadline) {
        ResLogFitFail("refit_timeout", gTx.refitStage);
        if (gTx.kind == TK_FINISH) { ResFinishFail("fit"); return; } // the mode is already correct; only the window failed to catch up
        ResTxFail("fit");
        return;
    }
    if (gTx.refitStage == 0) { // LEAVE
        if (glutGet(GLUT_FULL_SCREEN) == 0) { gTx.refitStage = 1; gTx.refitCalled = false; }
        else if (!gTx.refitCalled) { glutLeaveFullScreen(); gTx.refitCalled = true; }
    } else if (gTx.refitStage == 1) { // RESIZE
        if (!gTx.refitCalled) {
            glutReshapeWindow(gTx.w, gTx.h);
            gTx.refitCalled = true;
            gTx.refitStageStart = chrono::steady_clock::now();
        } else if ((winW == gTx.w && winH == gTx.h) ||
                   chrono::steady_clock::now() - gTx.refitStageStart > chrono::milliseconds(150)) {
            // FreeGLUT's bordered glutReshapeWindow can land off by a few non-client DPI pixels
            // (e.g. 1602x908 at 1600x900) when a mode switch changes scaling; advance to ENTER
            // so glutFullScreen strips borders and ResVerifyNow proves the exact fullscreen size.
            gTx.refitStage = 2; gTx.refitCalled = false;
        }
    } else { // ENTER
        if (glutGet(GLUT_FULL_SCREEN) == 1) {
// EVERY kind, FINISH included,
// goes through verification - a rollback's completion is
// the mode read-back, client size and screen-space
// coverage proof, not GLUT's fullscreen flag alone.
            gTx.state = RTX_VERIFYING; // verification gets a FRESH budget after the refit
            gTx.verifyDeadline = chrono::steady_clock::now() + chrono::seconds(2);
            glutPostRedisplay();
            return;
        }
        if (!gTx.refitCalled) { glutFullScreen(); gTx.refitCalled = true; }
    }
}

// Verification: the mode read-back (fields
// validated), the refresh rule (an explicit policy must match exactly;
// a DEFAULT policy accepts whatever valid rate the driver landed on),
// the client size, the app's reshape state, and real screen-space
// coverage on the intended monitor.
static bool ResVerifyNow(string& failKind) {
    ModeReadback r = ResReadCurrent(gTx.device);
    if (!r.ok || r.w != gTx.w || r.h != gTx.h || r.bpp != gTx.bpp) { failKind = "mode"; return false; }
    if (gTx.rateId > 0 && r.rate != gTx.rateId) { failKind = "mode"; return false; }
    gTx.effRate = r.rate;
    int cw = glutGet(GLUT_WINDOW_WIDTH), ch = glutGet(GLUT_WINDOW_HEIGHT);
    if (cw != gTx.w || ch != gTx.h || winW != gTx.w || winH != gTx.h) { failKind = "fit"; return false; }
    HWND hwnd = GameHwnd();
    if (!hwnd) { failKind = "fit"; return false; }
    HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFOEXA mi; mi.cbSize = sizeof(mi);
    if (!mon || !GetMonitorInfoA(mon, &mi)) { failKind = "fit"; return false; }
    if (gTx.szDevice != mi.szDevice) { failKind = "fit"; return false; } // still on the intended physical monitor
    RECT cr;
    if (!GetClientRect(hwnd, &cr)) { failKind = "fit"; return false; }
    POINT tl{cr.left, cr.top}, br{cr.right, cr.bottom};
    ClientToScreen(hwnd, &tl); ClientToScreen(hwnd, &br);
    if (tl.x != mi.rcMonitor.left || tl.y != mi.rcMonitor.top || br.x != mi.rcMonitor.right || br.y != mi.rcMonitor.bottom) { failKind = "fit"; return false; }
    return true;
}
#endif // _WIN32

void ResConfirmTick() {
#ifdef _WIN32
    ResRecoveryTick(); // an active recovery retries on the frame tick, transaction or not
    if (gTx.state == RTX_REFIT) { ResRefitTick(); return; }
    if (gTx.state == RTX_VERIFYING) {
        string failKind;
        if (ResVerifyNow(failKind)) {
            if (gTx.kind == TK_FINISH) { ResFinishComplete(); return; } //a rollback completes only on the full proof (finding 4)
            if (gTx.confirmed || gTx.kind == TK_NATIVE) ResCommitTx(); // verified and accepted - no countdown
            else gTx.state = RTX_ARMED; // the prompt may arm; the countdown starts at its presentation
        }
        else if (chrono::steady_clock::now() > gTx.verifyDeadline) {
            if (failKind == "fit") ResLogFitFail("verify_timeout", -1);
            if (gTx.kind == TK_FINISH) { ResFinishFail(failKind); return; }
            ResTxFail(failKind);
        }
        return;
    }
#endif
    if (gTx.state == RTX_PENDING) {
        if (chrono::steady_clock::now() > gTx.deadline) {
#ifdef _WIN32
            ResTxRollbackStart(ResStatus()); // timeout = Esc; an entry transaction leaves the game fullscreen at the restored mode
#else
            gTx.state = RTX_NONE;
#endif
        }
    }
}

void RestoreAllDisplayModes() { // the central restoration (shutdown + atexit safeguard)
#ifdef _WIN32
    if (gRecovery.active) { ModeBuf t = gRecovery.target; ResRestoreModeRaw(gRecovery.device, t); gRecovery.active = false; } // one best-effort attempt at an outstanding recovery target first
    if (gTx.state != RTX_NONE && gTx.prevValid) { ModeBuf p = gTx.prevMode; ResRestoreModeRaw(gTx.device, p); } // then a live transaction's pending-previous
    gTx.state = RTX_NONE;
    for (auto& kv : gOrigModes) { ModeBuf o = kv.second; ResRestoreModeRaw(kv.first, o); } // the ultimate objective: every changed device back to its session-original
    gFsModeApplied = false;
#endif
}

#ifdef _WIN32
static UINT_PTR g_heartbeatTimerId = 0;
#endif

void ShutdownGame() {
    // Online teardown first (Batch 1A, audit H1): the window X
    // lands here via glutCloseFunc, and a live session must
    // send BYE, close its listener and remove its UPnP mapping
    // on this path exactly as on the menu quit paths.
    // Idempotent - safe when no session ever started.
    OnlineShutdown();
    OnlineUiShutdown();
    RestoreAllDisplayModes();
    AudioShutdown();
    UITextShutdown(); //the font atlases and text program die while the GL context still exists (idempotent - several exit routes land here)
    AIThinkShutdown();
#ifdef _WIN32
    if (g_heartbeatTimerId) { KillTimer(nullptr, g_heartbeatTimerId); g_heartbeatTimerId = 0; }
#endif
    if (gQuad) { gluDeleteQuadric(gQuad); gQuad = nullptr; }
}

#ifdef _WIN32
enum ResTxOpen { TXO_REFUSED, TXO_STARTED, TXO_RECOVERY };
// Opens a ROW or ENTRY transaction for (w,h): every refusal before the
// changing call is REFUSED_CLEAN by construction; a failed changing
// call earns that label only when a field-validated read-back PROVES
// the previous mode intact - otherwise the recovery state opens with
// the pending-previous retained.
static ResTxOpen ResOpenModeTx(ResTxKind kind, int w, int h) {
    gResNotice = ResStatus();
    if (gRecovery.active) { ResSetFailure(ResPlain(RS_RECOVERY)); return TXO_REFUSED; }
    if (gTx.state != RTX_NONE) return TXO_REFUSED; // defensive - the modal input gate already prevents a second open
    string dev; ResMonitorInfo info;
    if (!ResResolveDevice(dev, info)) { ResSetFailure(ResPlain(RS_NO_DISPLAY)); return TXO_REFUSED; }
    int cw = 0, ch = 0;
    if (ResCeilingDims(dev, info, cw, ch) && (w > cw || h > ch)) {
        ResStatus tooBig = ResSized(RS_TOO_BIG, w, h); tooBig.cw = cw; tooBig.ch = ch;
        ResSetFailure(tooBig);
        return TXO_REFUSED;
    }
    ModeBuf cand; int bpp = 0, rateId = 0;
    if (!ResFindCandidate(dev, w, h, cand, bpp, rateId)) {
        ResSetFailure(ResSized(RS_NOT_OFFERED, w, h));
        return TXO_REFUSED;
    }
    bool confirmed = ResRecordMatches(info.monId, w, h, bpp, rateId);
    ModeBuf prev; // the mandatory captures, BEFORE the changing call
    if (!ResCaptureOriginal(dev) || !ResCaptureCurrent(dev, prev)) { ResSetFailure(ResPlain(RS_NO_CAPTURE)); return TXO_REFUSED; }
    ResRegisterAtexit(); //the safeguard arms as soon as the session-original exists - BEFORE any call that might change the display, so even an uncertain failed apply carries the same ultimate restoration protection as a successful one
    ModeBuf apply = cand;
    if (!ResTestMode(dev, apply)) {
        ResSetFailure(ResSized(RS_REFUSED, w, h));
        return TXO_REFUSED;
    }
    if (!ResApplyModeRaw(dev, apply)) {
        if (ResReadbackMatches(prev, ResReadCurrent(dev))) {
            ResSetFailure(ResSized(RS_REFUSED, w, h));
            return TXO_REFUSED;
        }
        ResEnterRecovery(dev, prev);
        return TXO_RECOVERY;
    }
    gTx = ResTx();
    gTx.kind = kind; gTx.confirmed = confirmed;
    gTx.device = dev; gTx.szDevice = info.szDevice; gTx.monId = info.monId;
    gTx.w = w; gTx.h = h; gTx.bpp = bpp; gTx.rateId = rateId;
    gTx.oldResw = settings.resw; gTx.oldResh = settings.resh;
    gTx.oldConfW = settings.confw; gTx.oldConfH = settings.confh; gTx.oldConfBpp = settings.confbpp; gTx.oldConfRate = settings.confrate; gTx.oldConfMon = settings.confmon;
    gTx.prevMode = prev; gTx.prevValid = true;
    gTx.appliedMode = apply;
    ResTxBeginRefit();
    return TXO_STARTED;
}

// Native while fullscreen: restore the session-original,
// then the SAME refit + verification pipeline as any other mode change
// - only the countdown is skipped. The (0,0) save happens last, at
// commit; its failure rolls back to the pending-previous.
static void ResBeginNativeTx() {
    gResNotice = ResStatus();
    if (!gFsModeApplied) { // the desktop already runs its original mode - preference bookkeeping only
        int ow = settings.resw, oh = settings.resh;
        settings.resw = 0; settings.resh = 0;
        if (!SaveSettings()) { settings.resw = ow; settings.resh = oh; ResSetFailure(ResPlain(RS_SAVE_FAILED)); return; }
        gResStatus = ResStatus();
        return;
    }
    if (gRecovery.active) { ResSetFailure(ResPlain(RS_RECOVERY)); return; }
    if (gTx.state != RTX_NONE) return;
    string dev = gFsDevice;
    auto it = gOrigModes.find(dev);
    if (it == gOrigModes.end()) { ResSetFailure(ResPlain(RS_NO_ORIGINAL)); return; } // unreachable under mandatory capture - and never permission to proceed as if nothing were owed
    ModeBuf orig = it->second;
    ModeBuf prev;
    if (!ResCaptureCurrent(dev, prev)) { ResSetFailure(ResPlain(RS_NO_CAPTURE)); return; }
    ResRegisterAtexit(); //armed before the restore attempt, not only after it succeeds
    if (!ResTryRestoreChecked(dev, orig)) { ResEnterRecovery(dev, orig); return; } // the restoration itself failed: the recovery target IS the session-original
    gTx = ResTx();
    gTx.kind = TK_NATIVE; gTx.confirmed = true; // routes verification success straight to commit - no countdown, ever
    gTx.device = dev;
    HWND hwnd = GameHwnd();
    HMONITOR mon = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) : NULL;
    MONITORINFOEXA mi; mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoA(mon, &mi)) gTx.szDevice = mi.szDevice;
    const DEVMODEA* od = orig.dm();
    gTx.w = (int)od->dmPelsWidth; gTx.h = (int)od->dmPelsHeight; gTx.bpp = (int)od->dmBitsPerPel;
    gTx.rateId = ((od->dmFields & DM_DISPLAYFREQUENCY) && od->dmDisplayFrequency > 1) ? (int)od->dmDisplayFrequency : -1;
    gTx.oldResw = settings.resw; gTx.oldResh = settings.resh;
    gTx.prevMode = prev; gTx.prevValid = true;
    gTx.appliedMode = orig;
    ResTxBeginRefit();
}
#endif // _WIN32

void ResApplyChoice(int w, int h) {
    if (benchActive) return; // the bench never reaches the menu, but the contract is absolute: no mode work during a run
    if (fullscreenOn) {
#ifdef _WIN32
        if (w == 0) { ResBeginNativeTx(); return; }
        ResOpenModeTx(TK_ROW, w, h); // confirmed or not is decided inside, by the one record rule; the save waits for verification
        return;
#else
        { int ow = settings.resw, oh = settings.resh; settings.resw = w; settings.resh = h;
          if (SaveSettings()) { if (w != ow || h != oh) PawnNoteResolutionCommitted(); }
          else { settings.resw = ow; settings.resh = oh; } } // non-Windows: fullscreen is the display's own mode - the preference is bookkeeping only; the commit counts only behind a successful checked save (Stage 3 fix round, P2: a failed save committed nothing), and a failed save also rolls the preference back to ow/oh - the attempted values must not stay live in memory, where a later unrelated save would persist a resolution the player never successfully chose (rollback fix)
        return;
#endif
    }
// Windowed: resize immediately, save immediately; a failed save
// reverts BOTH the preference and the window dimensions.
    int ow = settings.resw, oh = settings.resh;
    settings.resw = w; settings.resh = h;
    int cw, ch; ResWindowedSizeFor(cw, ch); glutReshapeWindow(cw, ch);
    if (!SaveSettings()) {
        settings.resw = ow; settings.resh = oh;
        ResWindowedSizeFor(cw, ch); glutReshapeWindow(cw, ch);
        ResSetFailure(ResPlain(RS_SAVE_REVERTED));
    } else {
        gResStatus = ResStatus();
        if (w != ow || h != oh) PawnNoteResolutionCommitted(); // a changed resolution committed (Stage 3): counted at the commit, so a rolled-back change above never counts
    }
}

// Entering fullscreen with a saved custom preference (the
// tri-state): 0 = NO_MODE (Native or the bench - the caller follows the
// plain path, including its own glutFullScreen); 1 = MACHINE_OWNS (a
// custom application is underway - the caller must NOT issue its own
// glutFullScreen; REFIT_ENTER performs the actual entry); 2 = PLAIN
// (refused clean, or recovery opened - enter plainly at the current
// desktop mode; a named status is already set).
static int ResEnterFullscreenMode() {
    if (benchActive || settings.resw <= 0) return 0;
#ifdef _WIN32
    return ResOpenModeTx(TK_ENTRY, settings.resw, settings.resh) == TXO_STARTED ? 1 : 2;
#else
    return 0;
#endif
}

// Leaving fullscreen: restore the current device's
// original mode FIRST - checked, with its read-back - keep its record,
// leave the confirmation record untouched. A failed restore keeps the
// game fullscreen and says so; a missing record (unreachable under
// mandatory capture) is a failure, never permission to proceed.
static bool ResLeaveFullscreenMode() {
#ifdef _WIN32
    if (!gFsModeApplied) {
        if (gRecovery.active) {
            ResRecoveryTick();
            if (gRecovery.active) { ResSetFailure(ResPlain(RS_STILL_FULLSCREEN)); return false; }
        }
        return true;
    }
    auto it = gOrigModes.find(gFsDevice);
    if (it == gOrigModes.end()) { ResSetFailure(ResPlain(RS_STILL_FULLSCREEN)); return false; }
    if (gRecovery.active && gRecovery.device == gFsDevice) ResRecoveryTick(); // one immediate retry of an outstanding recovery target before the leave's own restore
    ModeBuf orig = it->second;
    if (!ResTryRestoreChecked(gFsDevice, orig)) { ResSetFailure(ResPlain(RS_STILL_FULLSCREEN)); return false; }
    gFsModeApplied = false;
    if (gRecovery.active && gRecovery.device == gFsDevice) gRecovery.active = false; // the desktop is home at its session-original - the recovery's purpose is fulfilled
#endif
    return true;
}

// The windowed size the preference asks for, capped so the OUTER window
// fits the target monitor's work area. At startup the
// monitor is the one under the intended position (100,100); afterwards
// it is the window's monitor. Non-Windows: the GLUT screen size stands in.
static void ResCappedSize(int wantW, int wantH, int& outW, int& outH, bool startup) {
    outW = wantW; outH = wantH;
#ifdef _WIN32
    HMONITOR mon = NULL;
    if (startup || !GameHwnd()) { POINT pt; pt.x = 100; pt.y = 100; mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST); }
    else mon = MonitorFromWindow(GameHwnd(), MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi; mi.cbSize = sizeof(mi);
    if (mon && GetMonitorInfoA(mon, &mi)) {
        int fw = 2 * (GetSystemMetrics(SM_CXSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER));
        int fh = 2 * (GetSystemMetrics(SM_CYSIZEFRAME) + GetSystemMetrics(SM_CXPADDEDBORDER)) + GetSystemMetrics(SM_CYCAPTION); // SM_CXPADDEDBORDER is the one padded-border metric - it serves both axes
        int aw = (int)(mi.rcWork.right - mi.rcWork.left) - fw, ah = (int)(mi.rcWork.bottom - mi.rcWork.top) - fh;
        if (aw > 0 && outW > aw) outW = aw;
        if (ah > 0 && outH > ah) outH = ah;
    }
#else
    int sw = glutGet(GLUT_SCREEN_WIDTH), sh = glutGet(GLUT_SCREEN_HEIGHT);
    if (sw > 0 && outW > sw) outW = sw;
    if (sh > 0 && outH > sh) outH = sh;
#endif
    if (outW < 200) outW = 200;
    if (outH < 200) outH = 200;
}
static float g_uiScale = 1.0f;

static float QueryMonitorUiScale(bool startup) {
#ifdef _WIN32
    UINT dpi = 96;
    HWND hwnd = startup ? NULL : GameHwnd();
    if (hwnd) {
        HMODULE user32 = GetModuleHandleA("user32.dll");
        if (user32) {
            typedef UINT (WINAPI *PFN_GetDpiForWindow)(HWND);
            PFN_GetDpiForWindow pGetDpi = (PFN_GetDpiForWindow)GetProcAddress(user32, "GetDpiForWindow");
            if (pGetDpi) {
                UINT d = pGetDpi(hwnd);
                if (d > 0) dpi = d;
            }
        }
    }
    if (dpi == 96) {
        POINT pt; pt.x = 100; pt.y = 100;
        HMONITOR mon = hwnd ? MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
                            : MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
        bool gotMonDpi = false;
        if (mon) {
            HMODULE shcore = GetModuleHandleA("shcore.dll");
            bool loaded = false;
            if (!shcore) { shcore = LoadLibraryA("shcore.dll"); loaded = (shcore != NULL); }
            if (shcore) {
                typedef HRESULT (WINAPI *PFN_GetDpiForMonitor)(HMONITOR, int, UINT*, UINT*);
                PFN_GetDpiForMonitor pMonDpi = (PFN_GetDpiForMonitor)GetProcAddress(shcore, "GetDpiForMonitor");
                UINT dx = 0, dy = 0;
                if (pMonDpi && SUCCEEDED(pMonDpi(mon, 0, &dx, &dy)) && dx > 0) {
                    dpi = dx;
                    gotMonDpi = true;
                }
                if (loaded) FreeLibrary(shcore);
            }
        }
        if (!gotMonDpi) {
            HMODULE gdi32 = GetModuleHandleA("gdi32.dll");
            bool loadedGdi = false;
            if (!gdi32) { gdi32 = LoadLibraryA("gdi32.dll"); loadedGdi = (gdi32 != NULL); }
            if (gdi32) {
                typedef int (WINAPI *PFN_GetDeviceCaps)(HDC, int);
                PFN_GetDeviceCaps pCaps = (PFN_GetDeviceCaps)GetProcAddress(gdi32, "GetDeviceCaps");
                HDC dc = pCaps ? GetDC(NULL) : NULL;
                if (dc) {
                    int lx = pCaps(dc, LOGPIXELSX);
                    if (lx > 0) dpi = (UINT)lx;
                    ReleaseDC(NULL, dc);
                }
                if (loadedGdi) FreeLibrary(gdi32);
            }
        }
    }
    if (dpi < 96) dpi = 96;
    if (dpi > 480) dpi = 480;
    return (float)dpi / 96.0f;
#else
    (void)startup;
    return 1.0f;
#endif
}

float UiScale() { return g_uiScale; }
void UpdateUiScale(bool startup) { g_uiScale = QueryMonitorUiScale(startup); }

static void ResWindowedSizeFor(int& w, int& h) {
    int defSz = (int)lroundf(700.0f * QueryMonitorUiScale(false));
    int wantW = settings.resw > 0 ? settings.resw : defSz, wantH = settings.resh > 0 ? settings.resh : defSz;
    ResCappedSize(wantW, wantH, w, h, false);
}
static void ResInitialWindowSize(int& w, int& h) {
    int defSz = (int)lroundf(700.0f * QueryMonitorUiScale(true));
    int wantW = settings.resw > 0 ? settings.resw : defSz, wantH = settings.resh > 0 ? settings.resh : defSz;
    ResCappedSize(wantW, wantH, w, h, true);
}
bool ResWindowedCapped() {
    if (fullscreenOn) return false;
    int defSz = (int)lroundf(700.0f * QueryMonitorUiScale(false));
    int wantW = settings.resw > 0 ? settings.resw : defSz, wantH = settings.resh > 0 ? settings.resh : defSz;
    int w, h; ResCappedSize(wantW, wantH, w, h, false);
    return w != wantW || h != wantH;
}

void EnterFullscreen() {
    savedWinX = glutGet(GLUT_WINDOW_X);
    savedWinY = glutGet(GLUT_WINDOW_Y);
    savedWinW = glutGet(GLUT_WINDOW_WIDTH);
    savedWinH = glutGet(GLUT_WINDOW_HEIGHT);
    int entry = ResEnterFullscreenMode(); //exclusive ownership - on a machine-owned entry the state machine's REFIT_ENTER performs the actual glutFullScreen
    fullscreenOn = true;
    if (entry != 1) glutFullScreen();
}

bool LeaveFullscreen() {
    if (!ResLeaveFullscreenMode()) return false; // the desktop mode is restored BEFORE any window maths - a failed restore keeps the game fullscreen
    fullscreenOn = false;
    int w, h; ResWindowedSizeFor(w, h); // the CURRENT selected size, recomputed against the restored work area - never the stale captured size
    glutReshapeWindow(w, h);
    int px = savedWinX, py = savedWinY;
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    glutPositionWindow(px, py);
    return true;
}

void ToggleFullscreen() {
    bool was = fullscreenOn;
    if (!fullscreenOn) EnterFullscreen();
    else LeaveFullscreen();
    if (fullscreenOn != was) {
        settings.fullscreen = fullscreenOn;
        SaveSettingsOrStatus(); // persists the fullscreen flag - never a pending resolution (a transaction's values live outside settings until they commit)
    }
    glutPostRedisplay();
}

// Sound kinds: 0 move, 1 capture, 2 game end, 3 check.
#ifdef _WIN32
typedef BOOL (WINAPI *PlaySoundFn)(const char*, void*, unsigned long);
static PlaySoundFn g_PlaySound = nullptr;
static bool g_SoundTried = false;
bool PlayWav(const char* file) {
    if (!g_SoundTried) {
        g_SoundTried = true;
        HMODULE h = LoadLibraryA("winmm.dll");
        if (h) g_PlaySound = (PlaySoundFn)GetProcAddress(h, "PlaySoundA");
    }
    if (!g_PlaySound) return false;
    if (GetFileAttributesA(file) == INVALID_FILE_ATTRIBUTES) return false;
    return g_PlaySound(file, nullptr, 0x00020000 | 0x0001) != 0; // SND_FILENAME | SND_ASYNC
}
#endif


void OnDisplay() {
    KickTimer();
    PerfTimerFrameBegin(); //harvests a previous frame's timer queries (a no-op unless perftiming=1)
    glDisable(GL_TEXTURE_2D);
    if (settings.quality >= 1) glEnable(GL_MULTISAMPLE); else glDisable(GL_MULTISAMPLE);
    const SceneDef& sc = SCENES[settings.scene];
    LiveScene LS;
    ComputeLiveScene(LS);
    bool postBound = PostBeginWorld(); //binds the HDR world target when Post is on (Rich only, never in solo mode); false = the direct path, exactly as before. It must be decided before the clear - the target has to be bound when the clear lands
    bool msWorld = postBound && PostMsaaBound(); //the world renders into the multisample target this frame
    if (msWorld) glEnable(GL_MULTISAMPLE); //multisample rasterization must be ON for the world pass whenever the MS target is bound - the quality-based state above disables it at Low, which would silently alias the very edges MSAA exists to smooth. The quality-based state is restored after the coordinates draw, before the composite
    if (postBound) glClearColor(powf(LS.bg[0], 2.2f), powf(LS.bg[1], 2.2f), powf(LS.bg[2], 2.2f), 1); //the clear colour is a display value - inside the HDR target it is written linear, like every other world colour path (the linear inventory, item 3)
    else glClearColor(LS.bg[0], LS.bg[1], LS.bg[2], 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    SetTransformations();
    MarkersCaptureWorld(); //this frame's base modelview/projection/viewport, for the marker pass

    float lightPos[4] = {LS.lightPos[0], LS.lightPos[1], LS.lightPos[2], 1.0f};
    glLightfv(GL_LIGHT0, GL_POSITION, lightPos);
    float lightCol[4] = {LS.lightCol[0], LS.lightCol[1], LS.lightCol[2], 1.0f};
    glLightfv(GL_LIGHT0, GL_DIFFUSE, lightCol);
    float lightAmb[4] = {LS.amb[0], LS.amb[1], LS.amb[2], 1.0f};
    glLightfv(GL_LIGHT0, GL_AMBIENT, lightAmb);
    glDisable(GL_LIGHT1); // off by default every frame; the Study's floor lamp enables it for itself
    { float z[4] = {0.0f, 0.0f, 0.0f, 1.0f}; glLightfv(GL_LIGHT1, GL_DIFFUSE, z); glLightfv(GL_LIGHT1, GL_SPECULAR, z); glLightfv(GL_LIGHT1, GL_AMBIENT, z); } // GLSL gl_LightSource[1] ignores glDisable(GL_LIGHT1), so zero its terms every frame before RichBegin()
    glDisable(GL_LIGHT2); // v1.99.0: the piece rim's light - off by default every frame, terms zeroed on the same discipline as LIGHT1; PieceRimBegin arms it only around the visible piece draw
    { float z[4] = {0.0f, 0.0f, 0.0f, 1.0f}; glLightfv(GL_LIGHT2, GL_DIFFUSE, z); glLightfv(GL_LIGHT2, GL_SPECULAR, z); glLightfv(GL_LIGHT2, GL_AMBIENT, z); }
    if (sc.fogDensity > 0.0f) {
        float fogCol[4] = {LS.fogCol[0], LS.fogCol[1], LS.fogCol[2], 1.0f};
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_EXP2);
        glFogfv(GL_FOG_COLOR, fogCol);
        glFogf(GL_FOG_DENSITY, sc.fogDensity);
    } else {
        glDisable(GL_FOG);
    }

    RichBegin(sc.fogDensity > 0.0f, LS.lightPos[0], LS.lightPos[1], LS.lightPos[2]);
    PerfTimerBegin(PT_SCENE); //the scene draw, shadow-map passes included (they are timed separately inside it)
    DrawScene();
    PerfTimerEnd(PT_SCENE); 
    if (soloIdx >= 0) { RichEnd(); PerfTimerFrameEnd(); return; } // solo stage: no board, no pieces
    PerfTimerBegin(PT_POST); //the fallback shadow passes, frame, board and pieces
    if (settings.sceneshadow == 1) DrawSceneShadows(); // scene shadows answer to their own switch alone - the old condition also fired on piece-shadows=Projected, so the Study's stencil fallback (and Garden/Midnight dressing) rendered with Scene shadows Off, against the menu. The fallback behaviour is unchanged: inside the pass, the map serves when it can and the stencil serves when it cannot
    float defSpec[4] = {0.4f, 0.4f, 0.4f, 1.0f};
    glMaterialfv(GL_FRONT, GL_SPECULAR, defSpec);
    glMaterialf(GL_FRONT, GL_SHININESS, 25.0f);

    RichSetSurface(0.0f, 0.0f, 1.30f); // frame, board and pieces each get their own material
// Rich-only material state
// management for the frame/board. The shader samples ARM
// unconditionally, so the bindings the room draw left on units 1/2
// ARE the pre-stage state: capture them before any bind,
// return the selector to unit 0 immediately, and in full mode only,
// substitute the generated maps for the frame/board and restore the
// captured state before the pieces. The diagnostics never change a
// binding. Classic never enters this path.
    const bool s3Rich = RichActive();
    const bool s3Full = s3Rich && !RoughFlatMode() && !GeomOnlyMode();
    GLint s3CapNor = 0, s3CapArm = 0;
    if (s3Rich && pActiveTexture) {
        pActiveTexture(GL_TEXTURE1); glGetIntegerv(GL_TEXTURE_BINDING_2D, &s3CapNor);
        pActiveTexture(GL_TEXTURE2); glGetIntegerv(GL_TEXTURE_BINDING_2D, &s3CapArm);
        pActiveTexture(GL_TEXTURE0);
    }
    if (s3Full && pActiveTexture) {
        pActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, frameArmTex);
        pActiveTexture(GL_TEXTURE0);
    }
    if (s3Full) RichSetMaterial(-1.0f, 0.35f); // the frame: map-driven roughness now (was the flat 0.38 lacquer), envAmt unchanged
    else RichSetMaterial(0.38f, 0.35f); // the frame: lacquer, its reflection softened
    DrawFrame();
    if (s3Full && pActiveTexture) {
// the detail normal serves
// the BOARD only. On the frame its repeating UVs compressed
// the relief into a chevron moire on the bevel; the frame
// keeps the grain roughness, which read correctly.
        if (settings.boarddetail) { pActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, boardNorTex); }
        pActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, boardArmTex);
        pActiveTexture(GL_TEXTURE0);
        if (settings.boarddetail) RichSetSurface(0.0f, 1.0f, 1.30f);
        RichSetMaterial(-1.0f, 0.10f); // the board top: map-driven (was the flat 0.85 satin)
    } else RichSetMaterial(0.85f, 0.10f); // the board top: satin - a flat expanse turns the lacquer's reflection into a sheen band at grazing angles
    DrawBoard();
    if (s3Full) { // restore the captured state before the shadow continuation and the pieces
        if (pActiveTexture) {
            pActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, (GLuint)s3CapNor);
            pActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, (GLuint)s3CapArm);
            pActiveTexture(GL_TEXTURE0);
        }
        RichSetSurface(0.0f, 0.0f, 1.30f); // hasNor back to 0 for the pieces
    }
    ApplyBoardShadowMap(); // the scene's shadow map, continued onto the board top (flagged by DrawScene)
    if (settings.shadows == 2 && !PiecesCastIntoMap()) DrawProjectedShadows(); //in Rich the pieces cast into the shadow map instead - never both, or every piece shadow doubles

    RichSetMaterial(0.38f, 0.5f); // the pieces keep the full lacquer
    PieceRimBegin(); // v1.99.0: the rim window - the board, frame and shadows are already drawn; only the visible pieces catch it
    DrawVisiblePieceSet(); //the piece placement lives in ONE shared function (render.cpp) - the visible draw and the shadow-map casters both call it, so a shadow can never drift from its piece
    PieceRimEnd();
    PerfTimerEnd(PT_POST); 
    RichEnd();
    glDisable(GL_TEXTURE_2D);
    DrawCoordinates(); //still fixed-function and still here - but with the HDR target bound it lands inside the world image and is finished with it (its colours convert at the source, in DrawCoordinates itself)
    if (msWorld) { if (settings.quality >= 1) glEnable(GL_MULTISAMPLE); else glDisable(GL_MULTISAMPLE); } //restore the quality-based state for everything after the world pass (the coordinates above drew into the MS target too, so the restore belongs here, not at the resolve)
    DrawMarkersPass(); //marker rework (9 Dec 2026): the markers draw IN THE WORLD now - after the pieces and coordinates, before the composite, depth-tested against the world the frame already drew. The HUD and menus still draw after everything in DisplayAll
    if (postBound) { PerfTimerBegin(PT_COMP); PostComposite(); PerfTimerEnd(PT_COMP); } //bloom, the one tone map, gamma and vignette into the LDR intermediate, then FXAA to the screen. The HUD and menus draw after this in DisplayAll, untouched. PT_COMP brackets the composite - a no-op unless perftiming=1
    PerfTimerFrameEnd(); 
}


// -------------------- performance measurement --------------------
void PerfFrameTick() {
    int nowMs = glutGet(GLUT_ELAPSED_TIME);
    if (perfLastFrameMs != 0 && perfWindowStart != 0) {
        int gap = nowMs - perfLastFrameMs;
        if (gap > perfWorstMs) perfWorstMs = gap;
    }
    perfLastFrameMs = nowMs;
    if (perfWindowStart == 0) { perfWindowStart = nowMs; perfFrames = 0; return; }
    perfFrames++;
    if (nowMs - perfWindowStart >= 500) {
        perfFps = perfFrames * 1000.0f / (nowMs - perfWindowStart);
        perfWorstShown = perfWorstMs;
        perfFrames = 0;
        perfWindowStart = nowMs;
        perfWorstMs = 0;
    }
}

// -------------------- benchmark mode --------------------
// A deterministic measurement run, requested by a one-shot bench=1 in
// settings.txt (consumed at startup - BenchConsume below). The run
// visits scenes 0..3 in order from the standard initial position, with
// the standard camera locked (current and target set equal), the
// scene-animation clock frozen at phase 0 (SceneAnimSeconds), the
// software frame cap bypassed, VSync requested off on Windows, and its
// own continuous-redraw idle callback in place of the 16 ms game
// timer - the timer chain is never started, so KickTimer (which only
// revives a chain that has ticked before) stays inert and no logic,
// chess-clock, AI or camera-easing tick runs. Per scene: 5 s of warmup
// (frames render but are not sampled), a single glFinish, then 30 s of
// frame times stamped with a high-resolution clock at DisplayAll
// entry - each delta is one full frame, swap included. Samples sit in
// a preallocated buffer; nothing is written to disk during the run.
// At the end, one block of rows is appended to benchlog.csv and the
// process exits. With bench=0 none of this runs: InitGraphics
// registers the ordinary callbacks, and the only trace in the frame
// path is the one gate test in DisplayAll.
// The frame time recorded is an inter-frame interval - rendering,
// buffer swap and event-loop time together - not a pure GPU
// execution time, and the benchmark does not measure GPU utilisation.
// Rules the run keeps: a benchlabel setting is written into every row
// so A/B builds of one version can be told apart; the writer never
// appends under a foreign header (a benchlog.csv whose first line is
// not this schema's header is rotated aside untouched and a fresh
// file started - the fallback destination gets the same validation,
// and the header comparison strips line endings, since Windows text
// mode writes CRLF); the focus-loss guard fails closed (window not
// found, or focus never acquired before measurement, marks the run
// invalid); the resolution guard arms when the first measurement
// begins, not at the first reshape (a fullscreen window passes
// through its 700x700 creation size at startup); the VSync record is
// split into extension/set/reported fields and its status claims
// only what the API proves; a run whose interval could not be set
// to 0 is marked invalid.

// GL_SAMPLES is an OpenGL 1.3 token (multisampling) that
// lives in the extension headers the owner's Code::Blocks MinGW does
// not ship - the standing
// guard rule: a token the target headers may lack is defined in the
// file that uses it. The value is the specification's (0x80A9).
#ifndef GL_SAMPLES
#define GL_SAMPLES 0x80A9
#endif

static const double BENCH_WARMUP_S = 5.0;
static const double BENCH_MEASURE_S = 30.0;
static double benchWarmupS = BENCH_WARMUP_S, benchMeasureS = BENCH_MEASURE_S; // variables, so matrix mode (and the STAUNTON_BENCH_FAST diagnostic) can shorten segments; the CSV prints these values, so a shortened run stays self-describing
static const int BENCH_MAX_SAMPLES = 65536; // >2000 fps sustained for 30 s: unreachable headroom - hitting it invalidates the run rather than truncating silently

static bool benchInvalid = false;
static string benchInvalidReason;
static int benchPhase = 0; // 0 warmup, 1 measurement
static int benchSceneIdx = 0;
static double benchSegStart = 0.0, benchLastStamp = 0.0;
static bool benchStarted = false;
static float benchSamples[BENCH_MAX_SAMPLES];
static int benchSampleCount = 0;
static int benchOver33 = 0, benchOver50 = 0;
static bool benchSizeKnown = false;
static bool benchSizeArmed = false; //the resolution guard arms when the first measurement begins
static int benchFbW = 0, benchFbH = 0;
// configured values latched before the run's runtime overrides, so
// the CSV records both what the player had saved and what the run used
static int benchCfgFpscap = 0, benchCfgPerftiming = 0, benchCfgPerf = 0;
static bool benchCfgCine = false;
static int benchVsyncExtPresent = 0, benchVsyncSetSuccess = 0;
static int benchVsyncRequested = 0, benchVsyncReported = -1;
static string benchVsyncStatus = "not attempted";
#ifdef _WIN32
static HWND benchHwnd = NULL; // the game window, for the focus-loss guard
static bool benchFocusSeen = false;
#endif
static string benchGlVendor, benchGlRenderer, benchGlVersion;
static int benchRefreshHz = 0, benchMsaaSamples = 0;
static string benchRunId, benchTimestamp;

struct BenchSceneResult {
    int frames = 0;
    double avgMs = 0.0, avgFps = 0.0, p95Ms = 0.0, p99Ms = 0.0;
    int over33 = 0, over50 = 0;
// the HDR MSAA / FXAA state captured when this
// scene's measurement interval OPENED (after warmup) - the fields
// are defined as the start-of-interval configuration; a mid-
// interval effective change invalidates the run instead of
// rewriting a scene's row (see BenchOnFrame)
    int msaaReq = 0, msaaEff = 0, msaaActive = 0, msaaFallback = 0, fxaaActive = 0;
// the shadow resources' effective state at the
// same measurement-open snapshot - allocation verdicts, so a row
// can distinguish "4096 requested" from "4096 map actually built"
    int shWide = 0, shTight = 0, shRawWide = 0, shRawTight = 0, shPcss = 0;
};
static int benchMsaaSnapEff = 0; //the effective count the live measurement must keep matching
static BenchSceneResult benchResults[SCENE_COUNT];

// -------------------- audit matrix mode --------------------
// Requested by benchmatrix=1 alongside bench=1 (one-shot, consumed
// with it in BenchConsume). Instead of measuring only the launched
// configuration, the run cycles the settings audit's configurations
// itself: each entry below is applied live at a segment boundary
// (every audited field is read per frame or rebuilds on change),
// the dressed scenes 1-3 are measured
// under it (5 s warmup + 18 s measurement), and the whole table runs
// twice - the second pass in reverse order, so thermal drift over
// the ~28-minute run lands on both sides of every comparison. The
// Board (scene 0) is not swept: none of the audited configurations
// is a Board question, and its cache is priced separately. Rows are
// stamped from a per-configuration snapshot taken when the
// configuration was applied, under the label auditmx/<name> p<pass>.
// One launch, no settings edits between configurations; the base
// every entry starts from is the audit's canonical baseline (forced
// in BenchConsume - inherited player values could silently
// duplicate a configuration), and only the run's runtime copies
// change - nothing is saved back.
struct BenchMatrixCfg { const char* name; int shadows, sceneshadow, studymap, mapsize, post, fxaa, hdrmsaa, boarddetail, culltight; }; // -1 = keep the launched (base) value
static const BenchMatrixCfg BENCH_MATRIX[] = {
    { "base",      -1, -1, -1,   -1, -1, -1, -1, -1, -1 },
    { "noscene",   -1,  0, -1,   -1, -1, -1, -1, -1, -1 },
    { "nopieces",   0, -1, -1,   -1, -1, -1, -1, -1, -1 },
    { "stencil",   -1, -1,  0,   -1, -1, -1, -1, -1, -1 },
    { "map512",    -1, -1, -1,  512, -1, -1, -1, -1, -1 },
    { "map1024",   -1, -1, -1, 1024, -1, -1, -1, -1, -1 },
    { "map4096",   -1, -1, -1, 4096, -1, -1, -1, -1, -1 },
    { "nodetail",  -1, -1, -1,   -1, -1, -1, -1,  0, -1 },
    { "nopost",    -1, -1, -1,   -1,  0, -1, -1, -1, -1 },
    { "nofxaa",    -1, -1, -1,   -1, -1,  0, -1, -1, -1 },
    { "msaa2",     -1, -1, -1,   -1, -1, -1,  2, -1, -1 },
    { "msaa4",     -1, -1, -1,   -1, -1, -1,  4, -1, -1 },
    { "culltight", -1, -1, -1,   -1, -1, -1, -1, -1,  1 },
};
static constexpr int BENCH_MATRIX_COUNT = (int)(sizeof(BENCH_MATRIX) / sizeof(BENCH_MATRIX[0])); // derived from the table (13 today)
struct BenchCfgFields { int shadows, sceneshadow, studymap, mapsize, post, fxaa, hdrmsaa, boarddetail, culltight; };
static BenchCfgFields benchMxBase; // the launched values, captured in BenchConsume before any entry applies
static bool benchMatrix = false;
static bool benchMxRichChecked = false; //the first measurement-open verifies Rich actually activated (a rich=1 setting alone does not prove it)
static int benchMxPass = 0, benchMxPos = 0; // pass 0/1; position within the pass (pass 1 walks the table in reverse)
static BenchSceneResult benchMxResults[2][BENCH_MATRIX_COUNT][SCENE_COUNT - 1]; // [pass][config][scene - 1]
struct BenchMxSnap { BenchCfgFields f; char label[64]; };
static BenchMxSnap benchMxSnap[2][BENCH_MATRIX_COUNT]; // [pass][config], recorded when the configuration was applied
static int BenchMatrixCfgAt(int pass, int pos) { return pass == 0 ? pos : (BENCH_MATRIX_COUNT - 1 - pos); }
static void BenchMatrixApply(int pass, int cfg) {
    const BenchMatrixCfg& c = BENCH_MATRIX[cfg];
    settings.shadows = benchMxBase.shadows; settings.sceneshadow = benchMxBase.sceneshadow;
    settings.studymap = benchMxBase.studymap; settings.mapsize = benchMxBase.mapsize;
    settings.post = benchMxBase.post; settings.fxaa = benchMxBase.fxaa;
    settings.hdrmsaa = benchMxBase.hdrmsaa; settings.boarddetail = benchMxBase.boarddetail;
    settings.culltight = benchMxBase.culltight;
    if (c.shadows >= 0) settings.shadows = c.shadows;
    if (c.sceneshadow >= 0) settings.sceneshadow = c.sceneshadow;
    if (c.studymap >= 0) settings.studymap = c.studymap;
    if (c.mapsize >= 0) settings.mapsize = c.mapsize;
    if (c.post >= 0) settings.post = c.post;
    if (c.fxaa >= 0) settings.fxaa = c.fxaa;
    if (c.hdrmsaa >= 0) settings.hdrmsaa = c.hdrmsaa;
    if (c.boarddetail >= 0) settings.boarddetail = c.boarddetail;
    if (c.culltight >= 0) settings.culltight = c.culltight;
    snprintf(settings.benchlabel, sizeof(settings.benchlabel), "auditmx/%s p%d", c.name, pass + 1);
    BenchMxSnap& s = benchMxSnap[pass][cfg];
    s.f.shadows = settings.shadows; s.f.sceneshadow = settings.sceneshadow; s.f.studymap = settings.studymap;
    s.f.mapsize = settings.mapsize; s.f.post = settings.post; s.f.fxaa = settings.fxaa;
    s.f.hdrmsaa = settings.hdrmsaa; s.f.boarddetail = settings.boarddetail; s.f.culltight = settings.culltight;
    snprintf(s.label, sizeof(s.label), "%s", settings.benchlabel);
    printf("[bench] matrix pass %d: configuration %s (shadows %d, sceneshadow %d, studymap %d, mapsize %d, post %d, fxaa %d, hdrmsaa %d, boarddetail %d, culltight %d)\n",
           pass + 1, c.name, settings.shadows, settings.sceneshadow, settings.studymap, settings.mapsize,
           settings.post, settings.fxaa, settings.hdrmsaa, settings.boarddetail, settings.culltight);
    fflush(stdout);
}
static BenchSceneResult& BenchResultSlot() { // the result record the current segment writes into
    if (benchMatrix) return benchMxResults[benchMxPass][BenchMatrixCfgAt(benchMxPass, benchMxPos)][benchSceneIdx - 1];
    return benchResults[benchSceneIdx];
}
static bool BenchAdvance() { // advance to the next segment; true = the run is complete
    if (!benchMatrix) {
        if (benchSceneIdx >= SCENE_COUNT - 1) return true;
        benchSceneIdx++;
        settings.scene = benchSceneIdx;
        return false;
    }
    if (benchSceneIdx < SCENE_COUNT - 1) { benchSceneIdx++; settings.scene = benchSceneIdx; return false; }
    benchMxPos++;
    if (benchMxPos >= BENCH_MATRIX_COUNT) {
        benchMxPass++;
        if (benchMxPass >= 2) return true;
        benchMxPos = 0;
    }
    BenchMatrixApply(benchMxPass, BenchMatrixCfgAt(benchMxPass, benchMxPos));
    benchSceneIdx = 1;
    settings.scene = 1;
    return false;
}

// the schema header lives in one constant so the
// write path and the migration check in BenchFinishRun can never
// drift apart.
static const char BENCH_CSV_HEADER[] = "run_id,timestamp,schema,version,git_sha,build_label,gl_vendor,gl_renderer,gl_version,fb_width,fb_height,refresh_hz,msaa_samples,hdr_msaa_requested,hdr_msaa_effective,hdr_msaa_active,hdr_msaa_fallback,fxaa_requested,fxaa_active,shadow_wide_ok,shadow_tight_ok,shadow_raw_wide_ok,shadow_raw_tight_ok,shadow_pcss_active,vsync_extension_present,vsync_set_success,vsync_interval_requested,vsync_interval_reported,vsync_status,renderer,quality,shadows,sceneshadow,post,mapsize,studymap,snapmode,culltight,boarddetail,anim,perf_configured,perf_effective,panel,theme,fullscreen_configured,cine_configured,fpscap_configured,fpscap_effective,perftiming_configured,perftiming_effective,cam_theta,cam_phi,cam_dist,scene,scene_name,warmup_s,measure_s,frames,avg_ms,avg_fps,p95_ms,p99_ms,frames_over_33ms,frames_over_50ms,valid,invalid_reason\n";

static void BenchInvalidate(const string& why) {
    if (!benchInvalid) { benchInvalid = true; benchInvalidReason = why; }
}

static double BenchNowSec() {
#ifdef _WIN32
    static LARGE_INTEGER freq = {};
    static bool haveFreq = false;
    if (!haveFreq) { QueryPerformanceFrequency(&freq); haveFreq = true; }
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)(freq.QuadPart ? freq.QuadPart : 1);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec / 1000000000.0;
#endif
}

static void BenchApplySwapInterval() {
#ifdef _WIN32
    typedef BOOL (WINAPI *SwapIntervalFn)(int);
    typedef int (WINAPI *GetSwapIntervalFn)();
    SwapIntervalFn setFn = (SwapIntervalFn)wglGetProcAddress("wglSwapIntervalEXT");
    GetSwapIntervalFn getFn = (GetSwapIntervalFn)wglGetProcAddress("wglGetSwapIntervalEXT");
    benchVsyncRequested = 0;
    benchVsyncExtPresent = setFn ? 1 : 0;
    if (!setFn) {
        benchVsyncStatus = "uncontrolled (WGL_EXT_swap_control unavailable)";
        BenchInvalidate("VSync could not be controlled (WGL_EXT_swap_control unavailable)");
        return;
    }
    benchVsyncSetSuccess = setFn(0) ? 1 : 0;
    if (getFn) benchVsyncReported = getFn();
    if (!benchVsyncSetSuccess) {
        benchVsyncStatus = "uncontrolled (wglSwapIntervalEXT call failed)";
        BenchInvalidate("VSync could not be disabled (wglSwapIntervalEXT call failed)");
    } else if (benchVsyncReported == 0) {
// the status claims only what the API proves: a driver control-panel override can still impose
// a presentation limit the API cannot see - comparing the
// measured FPS against the recorded refresh rate is the
// owner's cross-check
        benchVsyncStatus = "api_reports_zero";
    } else {
        benchVsyncStatus = "uncontrolled (interval 0 not in effect)";
        BenchInvalidate("VSync interval not 0 (a driver or control-panel limit may be in effect)");
    }
#else
    benchVsyncRequested = 0;
    benchVsyncReported = -1;
    benchVsyncStatus = "n/a (non-Windows build)";
#endif
}

static string BenchCsvQ(const string& s) {
    if (s.find_first_of(",\"\n") == string::npos) return s;
    string out = "\"";
    for (size_t i = 0; i < s.size(); i++) { if (s[i] == '"') out += "\"\""; else out += s[i]; }
    out += "\"";
    return out;
}

static void BenchFinalizeScene() {
    BenchSceneResult& r = BenchResultSlot();
    r.frames = benchSampleCount;
    r.over33 = benchOver33;
    r.over50 = benchOver50;
    if (benchSampleCount > 0) {
        static float sorted[BENCH_MAX_SAMPLES];
        memcpy(sorted, benchSamples, sizeof(float) * benchSampleCount);
        sort(sorted, sorted + benchSampleCount);
        double totalMs = 0.0;
        for (int i = 0; i < benchSampleCount; i++) totalMs += benchSamples[i];
        r.avgMs = totalMs / benchSampleCount;
        r.avgFps = totalMs > 0.0 ? benchSampleCount * 1000.0 / totalMs : 0.0;
// nearest-rank convention: the rank is
// ceil(p x n), 1-based - the formula any future tool must use
// to reproduce these percentiles from raw samples
        int i95 = (int)ceil(0.95 * benchSampleCount) - 1;
        int i99 = (int)ceil(0.99 * benchSampleCount) - 1;
        if (i95 < 0) i95 = 0;
        if (i99 < 0) i99 = 0;
        r.p95Ms = sorted[i95];
        r.p99Ms = sorted[i99];
    }
}

// one header check for every destination the
// writer can land on - the fallback file gets exactly the same
// validation as benchlog.csv itself.
// returns 0 = the file exists and starts with this schema's header
// (append, no header needed); 1 = absent or empty (write the header
// first); 2 = exists under a foreign header (never touch it)
static int BenchCsvState(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return 1;
    char firstLine[4096];
    bool got = fgets(firstLine, sizeof(firstLine), f) != NULL;
    fclose(f);
    if (!got) return 1;
// compare with line endings stripped on both sides. The
// CSV is written in text mode, which translates the header's
// trailing "\n" to "\r\n" on Windows; the exact strcmp then
// judged the game's own header foreign, so on Windows every run
// rotated the previous log aside instead of appending. Linux
// writes LF only, which is why builder tests never saw it.
    char want[4096];
    snprintf(want, sizeof(want), "%s", BENCH_CSV_HEADER);
    for (int pass = 0; pass < 2; pass++) {
        char* s = pass == 0 ? firstLine : want;
        size_t n = strlen(s);
        while (n > 0 && (s[n - 1] == '\r' || s[n - 1] == '\n')) s[--n] = '\0';
    }
    return strcmp(firstLine, want) == 0 ? 0 : 2;
}

// one row builder for both modes - the audited fields and the
// label arrive as arguments (live settings for a classic run, the
// per-configuration snapshot for a matrix run); everything else on
// the row is run-wide state that neither mode changes mid-run.
static void BenchAppendRow(string& out, const BenchSceneResult& r, int s, const char* label,
                           int shadows, int sceneshadow, int post, int mapsize, int studymap, int culltight, int fxaaReq, int boarddetail) {
    char buf[1024];
    const char* rendererName = RichActive() ? "Rich" : "Classic";
    snprintf(buf, sizeof(buf), "%s,%s,4," STAUNTON_VERSION ",not-stamped,", benchRunId.c_str(), benchTimestamp.c_str());
    out += buf;
    out += BenchCsvQ(label) + ",";
    out += BenchCsvQ(benchGlVendor) + "," + BenchCsvQ(benchGlRenderer) + "," + BenchCsvQ(benchGlVersion) + ",";
    snprintf(buf, sizeof(buf), "%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,", benchFbW, benchFbH, benchRefreshHz, benchMsaaSamples, r.msaaReq, r.msaaEff, r.msaaActive, r.msaaFallback, fxaaReq, r.fxaaActive, r.shWide, r.shTight, r.shRawWide, r.shRawTight, r.shPcss, benchVsyncExtPresent, benchVsyncSetSuccess, benchVsyncRequested, benchVsyncReported);
    out += buf;
    out += BenchCsvQ(benchVsyncStatus) + ",";
    snprintf(buf, sizeof(buf), "%s,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,0,%d,%d,%d,%d,%d,off (bench),%d,0,%.1f,%.1f,%.1f,%d,",
             rendererName, settings.quality, shadows, sceneshadow, post, mapsize,
             studymap, settings.snapmode, culltight, boarddetail, settings.anim ? 1 : 0, benchCfgPerf,
             settings.panel ? 1 : 0, themeIndex, settings.fullscreen ? 1 : 0, benchCfgCine ? 1 : 0,
             benchCfgFpscap, benchCfgPerftiming, (double)camTheta, (double)camPhi, (double)camDist, s);
    out += buf;
    out += BenchCsvQ(SCENES[s].name) + ",";
    snprintf(buf, sizeof(buf), "%.0f,%.0f,%d,%.4f,%.3f,%.4f,%.4f,%d,%d,%d,",
             benchWarmupS, benchMeasureS, r.frames, r.avgMs, r.avgFps, r.p95Ms, r.p99Ms, r.over33, r.over50, benchInvalid ? 0 : 1);
    out += buf;
    out += BenchCsvQ(benchInvalidReason) + "\n";
}

static void BenchFinishRun() {
    // the whole block is built in memory, then appended in one write.
// schema migration safeguard - rows are only
// ever appended under this exact header. An existing benchlog.csv
// whose first line differs is
// rotated aside untouched and a fresh file is started; if the
// rotation itself fails, this run goes to a separate schema-4
// file instead. Neither dataset is ever corrupted.
// the fallback destination is chosen with the
// same header validation (BenchCsvState) - a fallback file that
// already exists under a foreign header is preserved and skipped,
// and the first clean candidate wins.
    const char* benchPath = "benchlog.csv";
    bool needHeader = true;
    int csvState = BenchCsvState(benchPath);
    if (csvState == 0) {
        needHeader = false; // this schema already: append
    } else if (csvState == 2) {
        // foreign header: rotate the file aside untouched
        char rotated[64];
        bool rotatedOk = false;
        for (int n = 1; n < 100 && !rotatedOk; n++) {
            if (n == 1) snprintf(rotated, sizeof(rotated), "benchlog.pre-schema4.csv");
            else snprintf(rotated, sizeof(rotated), "benchlog.pre-schema4-%d.csv", n);
            FILE* ex = fopen(rotated, "rb");
            if (ex) { fclose(ex); continue; }
            rotatedOk = (rename(benchPath, rotated) == 0);
        }
        if (rotatedOk) {
            printf("[bench] existing benchlog.csv has a different header - rotated to %s, starting a fresh schema-4 file\n", rotated);
            // benchlog.csv no longer exists: needHeader stays true
        } else {
            static char fallback[64];
            benchPath = NULL;
            for (int n = 1; n < 100 && !benchPath; n++) {
                if (n == 1) snprintf(fallback, sizeof(fallback), "benchlog.schema4.csv");
                else snprintf(fallback, sizeof(fallback), "benchlog.schema4-%d.csv", n);
                int fs = BenchCsvState(fallback);
                if (fs == 2) continue; // foreign header there too: preserve it, move on
                needHeader = (fs == 1);
                benchPath = fallback;
            }
            if (benchPath) printf("[bench] could not rotate the existing benchlog.csv - writing this run to %s instead\n", benchPath);
            else printf("[bench] ERROR: no clean destination file available - results not written to a file\n");
        }
    }
    // csvState == 1: absent or empty - needHeader stays true
    string out;
    if (needHeader) out += BENCH_CSV_HEADER;
    if (benchMatrix) {
        for (int p = 0; p < 2; p++)
            for (int pos = 0; pos < BENCH_MATRIX_COUNT; pos++) {
                int cfg = BenchMatrixCfgAt(p, pos);
                const BenchMxSnap& sn = benchMxSnap[p][cfg];
                for (int s = 1; s < SCENE_COUNT; s++)
                    BenchAppendRow(out, benchMxResults[p][cfg][s - 1], s, sn.label,
                                   sn.f.shadows, sn.f.sceneshadow, sn.f.post, sn.f.mapsize, sn.f.studymap, sn.f.culltight, sn.f.fxaa, sn.f.boarddetail);
            }
    } else {
        for (int s = 0; s < SCENE_COUNT; s++)
            BenchAppendRow(out, benchResults[s], s, settings.benchlabel[0] ? settings.benchlabel : STAUNTON_VERSION,
                           settings.shadows, settings.sceneshadow, settings.post, settings.mapsize, settings.studymap, settings.culltight, settings.fxaa, settings.boarddetail);
    }
    FILE* f = benchPath ? fopen(benchPath, "a") : NULL;
    if (f) { fputs(out.c_str(), f); fclose(f); printf("[bench] results appended to %s (run %s)\n", benchPath, benchRunId.c_str()); }
    else if (benchPath) printf("[bench] ERROR: could not open %s for append\n", benchPath);
    if (benchMatrix) {
        for (int p = 0; p < 2; p++)
            for (int pos = 0; pos < BENCH_MATRIX_COUNT; pos++) {
                int cfg = BenchMatrixCfgAt(p, pos);
                for (int s = 1; s < SCENE_COUNT; s++) {
                    const BenchSceneResult& r = benchMxResults[p][cfg][s - 1];
                    printf("[bench] %s scene %d (%s): %d frames, avg %.3f ms (%.1f fps), p95 %.3f ms, p99 %.3f ms\n",
                           benchMxSnap[p][cfg].label, s, SCENES[s].name, r.frames, r.avgMs, r.avgFps, r.p95Ms, r.p99Ms);
                }
            }
    } else {
        for (int s = 0; s < SCENE_COUNT; s++) {
            const BenchSceneResult& r = benchResults[s];
            printf("[bench] scene %d (%s): %d frames, avg %.3f ms (%.1f fps), p95 %.3f ms, p99 %.3f ms\n",
                   s, SCENES[s].name, r.frames, r.avgMs, r.avgFps, r.p95Ms, r.p99Ms);
        }
    }
    if (benchInvalid) printf("[bench] run marked INVALID: %s\n", benchInvalidReason.c_str());
    fflush(stdout);
    ShutdownGame(); //display restoration joins the AI shutdown on every exit path (it includes AIThinkShutdown)
    exit(0);
}

static void BenchOnFrame() {
    double now = BenchNowSec();
    if (!benchStarted) {
        benchStarted = true;
        benchSceneIdx = benchMatrix ? 1 : 0; //the matrix sweeps the dressed scenes 1-3
        benchPhase = 0;
        benchSegStart = now;
        benchLastStamp = 0.0;
        return;
    }
#ifdef _WIN32
    if (benchHwnd) { //focus-loss guard - frames measured while another application is foregrounded are not a measurement. Only a loss AFTER the game window has held focus counts, so a launch that is still coming to the front cannot false-fire
        HWND fg = GetForegroundWindow();
        if (fg == benchHwnd) benchFocusSeen = true;
        else if (benchFocusSeen) BenchInvalidate("focus lost during the run");
    }
#endif
    if (benchPhase == 0) { // warmup: frames render but are not sampled
        if (now - benchSegStart >= benchWarmupS) {
#ifdef _WIN32
            if (!benchFocusSeen) BenchInvalidate("game window never held foreground focus"); //fail closed - measurement may not begin on a window that was never foregrounded
#endif
            if (!benchSizeArmed) { //arm the resolution guard on the settled size (the first measurement only; the flag persists across scenes)
                benchSizeArmed = true;
                int cw = glutGet(GLUT_WINDOW_WIDTH), ch = glutGet(GLUT_WINDOW_HEIGHT);
                if (cw > 0 && ch > 0) { benchFbW = cw; benchFbH = ch; benchSizeKnown = true; }
            }
            glFinish(); // drain the warmup's work once, then measure clean - never per frame
            if (benchMatrix && !benchMxRichChecked) { //by the first measurement-open, frames have rendered - if Rich was ever going to activate, it has; if it has not, every matrix comparison would be measuring the wrong renderer
                benchMxRichChecked = true;
                if (!RichActive()) BenchInvalidate("audit matrix requires the Rich renderer (Rich did not activate)");
            }
            { //the measurement interval opens - snapshot the HDR MSAA / FXAA state this scene's row will report (start-of-interval configuration by definition)
                BenchSceneResult& sr = BenchResultSlot();
                sr.msaaReq = settings.hdrmsaa;
                sr.msaaEff = PostHdrMsaaEffective();
                sr.msaaActive = PostHdrMsaaActive() ? 1 : 0;
                sr.msaaFallback = PostHdrMsaaFallback() ? 1 : 0;
                sr.fxaaActive = PostFxaaActive() ? 1 : 0;
                ShadowResourceState(&sr.shWide, &sr.shTight, &sr.shRawWide, &sr.shRawTight, &sr.shPcss); //the shadow resources' effective state joins the same snapshot
                benchMsaaSnapEff = sr.msaaEff;
            }
            benchPhase = 1;
            benchSegStart = now;
            benchLastStamp = now;
            benchSampleCount = 0;
            benchOver33 = 0;
            benchOver50 = 0;
            if (!benchSizeKnown) {
                benchFbW = glutGet(GLUT_WINDOW_WIDTH);
                benchFbH = glutGet(GLUT_WINDOW_HEIGHT);
                if (benchFbW > 0 && benchFbH > 0) benchSizeKnown = true;
            }
        }
        return;
    }
// the defensive effective-state check - ANY change of the
// effective HDR MSAA count during measurement invalidates the
// run (the resolve-failure hook in DisplayAll is the immediate
// signal for that one cause; this check is the guarantee that
// covers every transition, expected or not). Startup fallback
// stays valid: the snapshot was taken after warmup.
    {
        int curEff = PostHdrMsaaEffective();
        if (curEff != benchMsaaSnapEff) {
            char rb[160];
            snprintf(rb, sizeof(rb), "HDR MSAA effective changed mid-measurement (scene %d: %d -> %d)", benchSceneIdx, benchMsaaSnapEff, curEff);
            BenchInvalidate(rb);
            benchMsaaSnapEff = curEff;
        }
    }
    // measurement: the delta since the previous frame's stamp is that
    // frame's full cost, buffer swap included
    double dtMs = (now - benchLastStamp) * 1000.0;
    benchLastStamp = now;
    if (benchSampleCount < BENCH_MAX_SAMPLES) {
        benchSamples[benchSampleCount++] = (float)dtMs;
        if (dtMs > 33.3) benchOver33++;
        if (dtMs > 50.0) benchOver50++;
    } else {
        BenchInvalidate("sample buffer overflow");
    }
    if (now - benchSegStart >= benchMeasureS) {
        BenchFinalizeScene();
        if (BenchAdvance()) BenchFinishRun(); // never returns
        benchPhase = 0;
        benchSegStart = now;
        benchLastStamp = 0.0;
    }
}

// One-shot consumption, called in InitGraphics right after
// LoadSettings. The persisted flag is cleared through the ordinary
// SaveSettings and the clear is verified by re-reading the file; if
// the clear cannot be verified the benchmark aborts and the game
// starts normally, rather than risk the benchmark re-running on every
// launch. No other saved setting is altered: the save writes back the
// values just loaded, with bench as the only changed field.
static bool BenchConsume() {
    if (settings.bench != 1) return false;
    benchCfgFpscap = settings.fpscap;
    benchCfgPerftiming = settings.perftiming;
    benchCfgPerf = settings.perf ? 1 : 0;
    benchCfgCine = settings.cine;
    bool wantMatrix = settings.benchmatrix == 1; //latched with the bench request, cleared with it below
    if (wantMatrix) {
// the matrix base is the audit's
// canonical baseline, NOT whatever the player happens to run.
// Inherited values could silently turn a configuration into a
// duplicate of the base (a 4096 player map under map4096, a 4x
// MSAA request under msaa4) and the comparison would measure
// nothing while looking like data. The audited fields are
// therefore forced to the baseline the audit's comparisons are
// defined against; everything else stays the player's.
        benchMxBase.shadows = 2; benchMxBase.sceneshadow = 1;
        benchMxBase.studymap = 1; benchMxBase.mapsize = 2048;
        benchMxBase.post = 1; benchMxBase.fxaa = 1;
        benchMxBase.hdrmsaa = 0; benchMxBase.boarddetail = 1;
        benchMxBase.culltight = 0;
    } else {
        benchMxBase.shadows = settings.shadows; benchMxBase.sceneshadow = settings.sceneshadow;
        benchMxBase.studymap = settings.studymap; benchMxBase.mapsize = settings.mapsize;
        benchMxBase.post = settings.post; benchMxBase.fxaa = settings.fxaa;
        benchMxBase.hdrmsaa = settings.hdrmsaa; benchMxBase.boarddetail = settings.boarddetail;
        benchMxBase.culltight = settings.culltight;
    }
    settings.bench = 0;
    settings.benchmatrix = 0;
    SaveSettings();
    bool cleared = false;
    FILE* f = fopen("settings.txt", "r");
    if (f) {
        char line[64];
        cleared = true; // SaveSettings writes every key, bench included
        while (fgets(line, sizeof(line), f)) {
            int v;
            if (sscanf(line, "bench=%d", &v) == 1 && v != 0) cleared = false;
            if (sscanf(line, "benchmatrix=%d", &v) == 1 && v != 0) cleared = false; //the matrix flag is verified cleared on the same pass
        }
        fclose(f);
    }
    if (!cleared) {
        printf("[bench] could not verify the one-shot request was cleared - benchmark aborted, starting normally\n");
        fflush(stdout);
        return false;
    }
    benchActive = true;
    benchMatrix = wantMatrix; 
    if (benchMatrix) {
        benchMeasureS = 18.0; //13 configurations x 3 scenes x 2 passes at 5 + 18 s lands just under the owner's 30-minute budget
// preflight. The comparisons are
// defined for the Rich renderer, and the diagnostic
// environment overrides would silently falsify specific
// configurations (an FXAA override makes base and nofxaa
// identical; a map-size override fights the matrix's own
// values). Either condition marks the run invalid with the
// reason recorded, in the benchmark's existing language.
        if (!settings.rich) BenchInvalidate("audit matrix requires the Rich renderer (rich=0 in settings)");
        if (getenv("STAUNTON_BENCH_FAST")) BenchInvalidate("STAUNTON_BENCH_FAST diagnostic run - segment durations shortened, not audit evidence"); //a FAST run's rows carry their real durations, but nothing that fast should ever be mistaken for the audit's numbers
        static const char* mxTraps[] = { "STAUNTON_FXAA", "STAUNTON_MAPSIZE", "STAUNTON_ROUGH_FLAT", "STAUNTON_GEOM_ONLY" };
        for (int i = 0; i < 4; i++) {
            if (getenv(mxTraps[i])) {
                char rb[128];
                snprintf(rb, sizeof(rb), "diagnostic override %s is set - it would falsify the audit matrix", mxTraps[i]);
                BenchInvalidate(rb);
            }
        }
    }
    if (getenv("STAUNTON_BENCH_FAST")) { benchWarmupS = 0.5; benchMeasureS = 1.0; } // diagnostic only: a shortened run records its real durations in the CSV, so it can never pass for a full one
    settings.perftiming = 0; // runtime only, never saved (the save above already preserved the player's value): the profiler's glFinish brackets would poison the frame times
    settings.perf = false; // runtime only, same treatment: the run does not measure its own performance overlay
    time_t t0 = time(0);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t0);
#else
    localtime_r(&t0, &tmv);
#endif
    char idb[32], tsb[32];
    strftime(idb, sizeof(idb), "%Y%m%d-%H%M%S", &tmv);
    strftime(tsb, sizeof(tsb), "%Y-%m-%d %H:%M:%S", &tmv);
    benchRunId = idb;
    benchTimestamp = tsb;
    printf("[bench] benchmark run %s: scenes 0-3 in order, %.0f s warmup + %.0f s measurement each, uncapped\n",
           benchRunId.c_str(), benchWarmupS, benchMeasureS);
    if (benchMatrix) printf("[bench] audit matrix: %d configurations x scenes 1-3 x 2 passes (second pass reversed), %.0f s warmup + %.0f s measurement per segment\n",
                            BENCH_MATRIX_COUNT, benchWarmupS, benchMeasureS);
    fflush(stdout);
    return true;
}

// Runs in InitGraphics just before the callbacks are registered, only
// on a benchmark launch: the game view on scene 0, a fresh position,
// no AI, the standard camera locked, and the run's context recorded.
static void BenchSetup() {
#ifdef _WIN32
    benchHwnd = FindWindowA(NULL, STAUNTON_WINDOW_TITLE); // for the focus-loss guard
    if (!benchHwnd) BenchInvalidate("focus guard unavailable (game window not found)"); //fail closed - a valid run must mean the focus check was available and passed
#endif
    ui = UI_GAME;
    if (benchMatrix) { //the matrix starts on the first dressed scene under the first configuration
        benchMxPass = 0;
        benchMxPos = 0;
        settings.quality = 2; //runtime only - the audit's comparisons are defined at High (the tight cascade and the tier resources exist only there); the saved value is untouched
        EnsureTiersForSettings(); //LoadModels ran during InitGraphics, BEFORE this override - without the top-up, a saved Low/Medium would leave the high-detail piece models unloaded and ActivePieceList would silently fall back to the base set under rows stamped High. This is the same on-demand call the settings UI makes when the player raises quality mid-session.
        BenchMatrixApply(0, BenchMatrixCfgAt(0, 0));
        settings.scene = 1; // runtime only - the saved scene is untouched
        benchSceneIdx = 1;
    } else {
        settings.scene = 0; // runtime only - the saved scene is untouched
        benchSceneIdx = 0;
    }
    Restart(); // the standard initial position: no move played, no animation in flight
    aiEnabled = false; // runtime only: no AI think can start during the run
    camTheta = camThetaT = 0.0f; // the standard camera, current and target locked together
    camPhi = camPhiT = 39.0f;
    camDist = camDistT = 12.8f;
    if (!settings.fullscreen) glutReshapeWindow(700, 700); // the fixed benchmark resolution; a fullscreen run records its real size instead
    BenchApplySwapInterval();
    const GLubyte* v;
    v = glGetString(GL_VENDOR); benchGlVendor = v ? (const char*)v : "";
    v = glGetString(GL_RENDERER); benchGlRenderer = v ? (const char*)v : "";
    v = glGetString(GL_VERSION); benchGlVersion = v ? (const char*)v : "";
    GLint msaa = 0;
    glGetIntegerv(GL_SAMPLES, &msaa);
    benchMsaaSamples = (int)msaa;
#ifdef _WIN32
    DEVMODEA dm = {};
    dm.dmSize = sizeof(dm);
    if (EnumDisplaySettingsA(NULL, ENUM_CURRENT_SETTINGS, &dm) && dm.dmDisplayFrequency > 1)
        benchRefreshHz = (int)dm.dmDisplayFrequency;
#endif
}

static void BenchIdle() { glutPostRedisplay(); } // the continuous redraw the uncapped measurement needs
static void BenchNoMouse(int, int, int, int) {}
static void BenchNoMotion(int, int) {}
static void BenchNoKeys(unsigned char, int, int) {}
static void BenchNoSpecial(int, int, int) {}
static void BenchReshape(int w, int h) {
    OnReshape(w, h);
    if (w <= 0 || h <= 0) return;
// until the guard arms (the first measurement begins),
// sizes simply re-latch. At startup the window passes through its
// 700x700 creation size before a fullscreen switch lands, and
// latching that first event as final made every fullscreen run
// report "resolution changed mid-run". Once armed,
// any size change invalidates, exactly as before.
    if (!benchSizeArmed) { benchFbW = w; benchFbH = h; benchSizeKnown = true; }
    else if (w != benchFbW || h != benchFbH) BenchInvalidate("resolution changed mid-run");
}
static void BenchWindowStatus(int s) {
    if (s == GLUT_HIDDEN) BenchInvalidate("window hidden or minimised during the run");
}

// -------------------- capture diagnostics --------------------
// STAUNTON_DUMP=<file.ppm>: after 3 s, write the back buffer (world +
// marker pass, no HUD) to a PPM and exit. STAUNTON_AB_DUMP=<dir>: the
// frozen pair - freeze the scene-animation clock,
// render with markers and write with.ppm + hulls.txt, then render the
// identical frame with the marker pass suppressed and write
// without.ppm. Both renders pass through the same state; the only
// difference is the marker pass itself.
static bool WritePPM(const char* path) {
    // Batch 5A (L12): validate before readback, then publish the
    // encoded PPM atomically. The caller may claim a capture only
    // when this returns true - after the checked write, sync,
    // close and replace have all completed.
    if (!PathHasSuffixCI(path, ".ppm") || winW <= 0 || winH <= 0) return false;
    vector<unsigned char> px((size_t)winW * winH * 3);
    GLint packWas = 4; glGetIntegerv(GL_PACK_ALIGNMENT, &packWas); //the rows below are tightly packed, so read back at alignment 1 - at the default 4, a width not divisible by 4 would come back row-padded and skew the whole image 
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, winW, winH, GL_RGB, GL_UNSIGNED_BYTE, px.data());
    glPixelStorei(GL_PACK_ALIGNMENT, packWas);
    return DiagnosticWritePPM(path, px.data(), winW, winH);
}
long gDispFrames = 0; int gDispT0 = 0; //end-to-end frame-cost window (STAUNTON_FPS_WINDOW), counted in DisplayAll
static void DumpHook() {
    static const char* dumpPath = getenv("STAUNTON_DUMP");
    static const char* abDir = getenv("STAUNTON_AB_DUMP");
    { static int fpsWin = -1; if (fpsWin < 0) { const char* e = getenv("STAUNTON_FPS_WINDOW"); fpsWin = e ? atoi(e) : 0; }
      if (fpsWin > 0 && gDispT0 > 0 && glutGet(GLUT_ELAPSED_TIME) - gDispT0 >= fpsWin) {
          int el = glutGet(GLUT_ELAPSED_TIME) - gDispT0;
          printf("[fpswin] frames=%ld elapsed=%d ms -> avg frame %.2f ms (%.1f fps)\n", gDispFrames, el, (double)el / (double)gDispFrames, (double)gDispFrames * 1000.0 / (double)el);
          fflush(stdout); ShutdownGame(); exit(0); } }
    bool abArmed = abDir && abDir[0];
    if (!dumpPath && !abArmed) return;
    if (glutGet(GLUT_ELAPSED_TIME) < 3000) return;
    if (abArmed) {
        gAnimFreezeT = SceneAnimSeconds();
        gAnimFreeze = true; // both renders below now share one frozen scene pose
        char withPath[512], withoutPath[512];
        int withLen = snprintf(withPath, sizeof withPath, "%s/with.ppm", abDir);
        int withoutLen = snprintf(withoutPath, sizeof withoutPath, "%s/without.ppm", abDir);
        bool pathsOk = withLen >= 0 && withLen < (int)sizeof withPath && withoutLen >= 0 && withoutLen < (int)sizeof withoutPath;
        bool withOk = false, withoutOk = false;
        if (pathsOk) {
            OnDisplay(); // with markers, frozen
            withOk = WritePPM(withPath);
            gMarkersSuppress = true;
            OnDisplay(); // without markers, same frozen state
            withoutOk = WritePPM(withoutPath);
        }
        if (withOk && withoutOk) printf("[ab-dump] frozen pair written to %s (marker pass avg %.0f us; perf %.1f fps)\n", abDir, MarkersPassAvgUs(), (double)perfFps); //perf fps for the end-to-end pass-cost comparison
        else fprintf(stderr, "[ab-dump] failed to write frozen pair to %s\n", abDir);
        ShutdownGame(); exit(0); // diagnostics exit through the same shutdown as every other path (Batch 1A)
    }
    if (!WritePPM(dumpPath)) {
        fprintf(stderr, "[dump] failed to write %s (STAUNTON_DUMP must name a .ppm file)\n", dumpPath[0] ? dumpPath : "(empty path)");
        ShutdownGame(); exit(0);
    }
    { char p[512]; int planLen = snprintf(p, sizeof p, "%s.plan.txt", dumpPath);
      if (planLen < 0 || planLen >= (int)sizeof p || !MarkersDumpPlan(p)) fprintf(stderr, "[dump] warning: failed to write marker plan for %s\n", dumpPath); }
    { double h, e, pt, pe; MarkersPhaseAvgs(h, e, pt, pe);
      printf("[dump] %s (marker pass avg %.0f us: gen %.0f + draw %.0f; prims %.0f generated, %.0f emitted per frame; perf %.1f fps)\n", dumpPath, MarkersPassAvgUs(), h, e, pt, pe, (double)perfFps); } //perf fps for the end-to-end pass-cost comparison (markers on vs STAUNTON_NO_MARKERS)
    ShutdownGame(); exit(0); // diagnostics exit through the same shutdown as every other path (Batch 1A)
}

void DisplayAll() {
    if (gDispT0 == 0) gDispT0 = glutGet(GLUT_ELAPSED_TIME); else gDispFrames++; // fps-window counting (diagnostic)
// the frame-rate cap (Graphics: 60 / 120 / Unlimited). The
// 16 ms logic timer is not the only source of redisplays - mouse
// motion during a camera drag posts its own, one per event - so
// the render rate used to run as fast as events arrived while the
// camera moved, however idle the game was at 62. The draw is now
// gated on a schedule: a redisplay before the next due time is
// dropped (the previous frame stays on screen) and the due time
// advances by the cap interval per drawn frame, so the rate
// averages at the cap without fighting the timer's own jitter.
// Logic is untouched: OnTimer still ticks every 16 ms, so
// animation, clocks and camera easing keep their pace, and the
// FPS meter counts drawn frames only. Solo mode bypasses the
// gate - it steps frames deliberately. Benchmark mode
// bypasses it too: the run is uncapped by design, and the saved
// cap is recorded in benchlog.csv as the configured value.
// the intervals are the true fractional ones (1000/60,
// 1000/120 ms) on a double accumulator - whole-millisecond
// 16/8 ms intervals actually capped at 62.5/125, not the advertised
// 60/120. The fractional deadlines average to 16.67/8.33
// ms; with sufficiently frequent redisplays the observed gaps
// approximate 16/17 or 8/9 ms, while delayed or missed posts can
// produce longer gaps.
// the gate thins draws but cannot create them - above the
// 60 cap, OnIdle posts the extra redisplays this gate admits
// (the 16 ms timer chain's ~62 posts/s would otherwise be the real
// ceiling for 120 and Unlimited alike).
    if (settings.fpscap != 2 && soloIdx < 0 && !benchActive) {
        static double nextDrawMs = 0.0;
        double interval = settings.fpscap == 1 ? 1000.0 / 120.0 : 1000.0 / 60.0;
        double nowMs = (double)glutGet(GLUT_ELAPSED_TIME);
        if (nextDrawMs != 0.0 && nowMs < nextDrawMs) return;
        nextDrawMs += interval;
        if (nextDrawMs <= nowMs) nextDrawMs = nowMs + interval; // fell behind (a stall, an AI think): resync - never burst to catch up
    }
    ResConfirmTick(); //the confirmation verification deadline and countdown timeout advance every frame, drawn or not
    if (benchActive) BenchOnFrame(); //stamps the frame and drives the run's phases (may end the process at the run's end)
    PerfFrameTick();
    OnDisplay();
    if (PostSkipPresentation()) { //an HDR MSAA resolve failed inside that OnDisplay - present nothing this frame (no UI draw, no swap: a swapped back buffer is not guaranteed to hold the previous frame). The next frame renders single-sample and presents normally
        if (benchActive) BenchInvalidate("HDR MSAA resolve failed during the run");
        return;
    }
    DumpHook(); // diagnostics: STAUNTON_DUMP / STAUNTON_AB_DUMP frame captures (no-op unless armed)
    if (ui == UI_MENU) DrawMenu();
    else if (ui == UI_CONTROLS) DrawControls();
    else if (ui == UI_SETTINGS) DrawSettings();
    else if (ui == UI_GRAPHICS) DrawGraphics();
    else if (ui == UI_TESTS) DrawTests(); 
    else {
        DrawHUD();
        DrawPromoPicker();
        if (paused) DrawPause();
    }
    if ((ui == UI_MENU && menuPage == MenuPage::Main) || ui == UI_GAME || ui == UI_SETTINGS || ui == UI_GRAPHICS) PawnDrawPass(); //the Pawn's own pass, after the page - the Main menu page, the game page where his own strict tour gate decides (never in the board-scene path), and the Settings/Graphics family where his guide gate decides (Phase 3)
    bool resOverlayDrawn = ResConfirmPhase() == 2; //the prompt draws only once the mode is verified (phases: 1 = refit/checking - the row label carries that stage - 2 = awaiting the answer)
    if (resOverlayDrawn || ResNoticeActive()) DrawResConfirmOverlay();
    glutSwapBuffers();
    if (resOverlayDrawn) ResConfirmFramePresented(); // the countdown starts at presentation (post-swap), never at the draw call
}

#ifdef _WIN32
// Windows SetTimer heartbeat: the OS delivers this through
// the message queue GLUT pumps, independent of GLUT's own fragile
// timer delivery - if the game loop's heartbeat ever stalls (the
// Alt-Tab freeze), this restarts it within a tenth of a second.
static void CALLBACK HeartbeatProc(HWND, UINT, UINT_PTR, DWORD) { KickTimer(); }
#endif

void InitGraphics(int argc, char** argv) {
    glutInit(&argc, argv);
    glutInitDisplayMode(GLUT_DOUBLE | GLUT_RGB | GLUT_DEPTH | GLUT_STENCIL | GLUT_MULTISAMPLE);
    LoadSettings(); // phase 1: parse only, GL-independent - the saved windowed size and the bench request must be known BEFORE the window exists (the two-phase split; phase 2 runs below where this call used to sit)
    UpdateUiScale(true);
    int initW = 700, initH = 700;
    if (!settings.bench) ResInitialWindowSize(initW, initH); // the loaded preference, work-area capped; Native scales by UiScale(), and a bench run always starts 700x700
    glutInitWindowSize(initW, initH);
    glutInitWindowPosition(100, 100);
    glutCreateWindow(STAUNTON_WINDOW_TITLE);
    UpdateUiScale(false);
    glutCloseFunc(ShutdownGame); // the window X restores any display mode Staunton changed, alongside the AI shutdown
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glEnable(GL_LIGHT0);
    glEnable(GL_COLOR_MATERIAL);
    glEnable(GL_NORMALIZE);

    gQuad = gluNewQuadric();
    gluQuadricNormals(gQuad, GLU_SMOOTH);
    gNativeDispW = glutGet(GLUT_SCREEN_WIDTH); gNativeDispH = glutGet(GLUT_SCREEN_HEIGHT); //captured before ANY mode application (a saved-fullscreen launch included) - RecommendTier reads this cache all session, so a resolution change can never feed back into the guess
    CompleteSettingsLoad(); // phase 2: settings first - LoadModels selects model tiers from them, and the saved preferences must exist before that choice is made
    g_fileMapsize = settings.mapsize; //the loaded value is the file's value for the whole session, whatever the session does
    BenchConsume(); //latch and consume a one-shot bench=1 if present (a no-op otherwise); sets benchActive for the callback selection at the end of this function
    PawnResetConsumeAtStartup(); //consume a pawn reset armed at close, the same one-shot discipline (a no-op otherwise)
    { // STAUNTON_MAPSIZE=4096 raises the shadow-map size for this session only. The placement after BenchConsume() is load-bearing: its SaveSettings (the bench one-shot) must serialize the loaded value, never the override. While the override is active, SaveSettings itself serializes g_fileMapsize (see its mapsize argument), so no save path - F11, a Graphics change, anything - can persist 4096; the load clamp (<=2048, LoadSettings) remains as a second line of defence.
        const char* msEnv = getenv("STAUNTON_MAPSIZE");
        if (msEnv && strcmp(msEnv, "4096") == 0) { settings.mapsize = 4096; g_mapsizeOverride = true; printf("[stage4] STAUNTON_MAPSIZE=4096: shadow maps at 4096 for this session (file value %d preserved)\n", g_fileMapsize); fflush(stdout); } //exact string match (review) - atoi would also have accepted "4096abc"
    }
    LoadModels();
    MakeWoodTexture(woodLightTex, 256, 0.98f, 0.93f, 0.82f, 0.90f, 0.80f, 0.62f); //the board woods stay 256 - the mip chain is their minification fix
    MakeWoodTexture(woodDarkTex, 256, 0.30f, 0.20f, 0.12f, 0.11f, 0.07f, 0.04f);
    {
        // Texture chapter: per-piece baked maps live per tier
        // (textures/hi|lo/light|dark_<piece>.bmp) - the hi and lo
        // models carry different UV layouts, so their maps are not
        // interchangeable. A missing map is a LOUD diagnostic, never
        // a silent one: the piece falls back to the procedural wood
        // and this line says so (D-T6).
        const char* pn[7] = {"", "pawn", "knight", "bishop", "rook", "queen", "king"};
        const char* tn[2] = {"hi", "lo"};
        for (int tier = 0; tier < 2; tier++)
            for (int t = 1; t <= 6; t++) {
                char pathBuf[80];
                snprintf(pathBuf, sizeof(pathBuf), "textures/%s/light_%s.bmp", tn[tier], pn[t]);
                pieceTexLight[tier][t] = LoadBmpTexture(pathBuf);
                snprintf(pathBuf, sizeof(pathBuf), "textures/%s/dark_%s.bmp", tn[tier], pn[t]);
                pieceTexDark[tier][t] = LoadBmpTexture(pathBuf);
                printf("[textures] %s %s: light %s, dark %s\n", tn[tier], pn[t],
                       pieceTexLight[tier][t] ? "loaded" : "ABSENT (procedural fallback)",
                       pieceTexDark[tier][t] ? "loaded" : "ABSENT (procedural fallback)");
                // Option A: Classic-presentation derivatives live
                // beside the canonical maps (classic_light|dark_*).
                // A missing derivative is diagnosed and Classic
                // falls back to the canonical map for that slot.
                snprintf(pathBuf, sizeof(pathBuf), "textures/%s/classic_light_%s.bmp", tn[tier], pn[t]);
                pieceTexLightClassic[tier][t] = LoadBmpTexture(pathBuf);
                snprintf(pathBuf, sizeof(pathBuf), "textures/%s/classic_dark_%s.bmp", tn[tier], pn[t]);
                pieceTexDarkClassic[tier][t] = LoadBmpTexture(pathBuf);
                printf("[textures] %s %s classic: light %s, dark %s\n", tn[tier], pn[t],
                       pieceTexLightClassic[tier][t] ? "loaded" : "ABSENT (canonical used)",
                       pieceTexDarkClassic[tier][t] ? "loaded" : "ABSENT (canonical used)");
                fflush(stdout);
            }
    }
    boardTex = LoadBmpTexture("textures/planks.bmp");
    LoadRoomModels();
    InitRichRenderer();
    UITextInit(); //the font backend initialises after Rich - window and context exist, capability is known; any failure degrades to bitmap/GLUT text and never blocks startup
    MakeWoodTexture(grainTex, 512, 0.96f, 0.96f, 0.96f, 0.83f, 0.83f, 0.83f); // the grain grows to 512 (the grain maps build on it)
    MakeGrainArmTexture(boardArmTex, 0.85f, 0.20f, true);  //grain ARM centred on the board's flat 0.85
    MakeGrainArmTexture(frameArmTex, 0.38f, 0.16f, false); //centred on the frame's flat 0.38
    MakeGrainNormalTexture(boardNorTex, 0.008f);           //strength calibrated by STAUNTON_ROUGH_TEST (mean tilt target 3-6 deg)
    if (getenv("STAUNTON_ROUGH_TEST")) RoughSelfTest();    // diagnostic (inert when unset)
    if (g_mapsizeOverride && getenv("STAUNTON_MAPSIZE_TEST")) { SaveSettings(); printf("[stage4-test] post-startup SaveSettings under the override: file mapsize must read %d\n", g_fileMapsize); fflush(stdout); } // regression hook (inert unless both variables are set): exercises the real save path mid-override-session
    MakeGrassTexture();
    if (getenv("STAUNTON_MIP_TEST")) { MipSelfTest(); MipRenderParityProbe(); } // diagnostics: the numeric chain tests + the magnification parity probe (inert when unset)
    if (getenv("STAUNTON_ANISO_AUDIT")) AnisoAuditRun();  // diagnostic: every surface texture's driver-side anisotropy

    float ambient[4] = {0.25f, 0.25f, 0.25f, 1.0f};
    glLightfv(GL_LIGHT0, GL_AMBIENT, ambient);
    float specular[4] = {0.4f, 0.4f, 0.4f, 1.0f};
    glMaterialfv(GL_FRONT, GL_SPECULAR, specular);
    glMaterialf(GL_FRONT, GL_SHININESS, 25.0f);

    if (gFirstRunApplied) AnisoApplyAll(); //the first run's Recommended application ran before any texture existed - re-apply its aniso level to the completed registry
    if (settings.fullscreen) EnterFullscreen(); //through the mode-aware entry (a bench run still enters plainly - ResEnterFullscreenMode skips it)
    Restart();
    MusicStart();
#ifdef TESTPROMO
    for (int i = 0; i < 64; i++) state.b[i] = 0;
    state.b[60] = KING; state.b[4] = -KING;
    state.b[8] = PAWN;
    state.b[27] = -QUEEN; state.b[28] = -PAWN; state.b[35] = PAWN; state.b[36] = KNIGHT;
    state.b[20] = -ROOK; state.b[50] = BISHOP; state.b[45] = -BISHOP; state.b[52] = -KNIGHT;
    state.wt = true; state.castling = 0; state.ep = -1;
    EvaluateEnd();
    promoPending = true; promoFrom = 8; promoTo = 0;
#endif
#ifdef TESTV14
    ui = UI_GAME;
    {
        const char* mv[7] = {"e2e4","e7e5","f1c4","b8c6","d1h5","g8f6","h5f7"};
        for (int i = 0; i < 7; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        SavePGN();
        themeIndex = 2;
        tcIndex = TC_5_3; activeTc = TC_5_3;
        EnterReview();
        ReviewStep(-1);
        ReviewStep(-1);
    }
#endif
#ifdef TESTV15
    ui = UI_GAME;
    {
        const char* mv[7] = {"e2e4","e7e5","f1c4","b8c6","d1h5","g8f6","h5f7"};
        for (int i = 0; i < 7; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
    }
#endif
#ifdef TESTV16
    ui = UI_CONTROLS;
    controlsReturn = 0;
#endif
#ifdef TESTV17
    ui = UI_SETTINGS;
    settingsReturn = 0;
#endif
#ifdef TESTV18
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV18;
    ui = UI_GAME;
#endif
#ifdef TESTV19
    settings.shadows = 2;
    ui = UI_GAME;
#endif
#ifdef TESTV19L
    settings.shadows = 1;
    ui = UI_GAME;
#endif
#ifdef TESTV111
    settings.quality = TESTV111;
    settings.shadows = 2;
    ui = UI_GAME;
#endif
#ifdef TESTV117
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV117;
    ui = UI_GAME;
    {
        const char* mv[6] = {"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6"};
        for (int i = 0; i < 6; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        selectedFrom = 51; // the d2 pawn, held selected: glow + move discs
        currentLegal = LegalMoves(state, state.wt);
        camPhi = camPhiT = 52.0f; camDist = camDistT = 11.5f;
        const char* pe = getenv("STAUNTON_PHI"); //the A/B gate also runs this fixture at the 10-degree camera floor
        if (pe) camPhi = camPhiT = (float)atof(pe);
        const char* te = getenv("STAUNTON_THETA"); //hull validation covers azimuth as well as elevation
        if (te) camTheta = camThetaT = (float)atof(te);
        const char* de = getenv("STAUNTON_DIST"); //the furniture-occlusion verification runs this fixture at the minimum orbit distance, where the lounge chair crosses the near squares (the owner's bug report was a close camera)
        if (de) camDist = camDistT = (float)atof(de);
    }
#endif
#ifdef TESTV120
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV120;
    ui = UI_GAME;
    {
// check + selection + capture in one
// frame. Qxf7+ with the f7 pawn UNDEFENDED (no Bc4 in this line),
// so the black king stands in check AND can capture the queen.
        const char* mv[5] = {"e2e4","e7e5","d1h5","b8c6","h5f7"};
        for (int i = 0; i < 5; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        selectedFrom = 4; // the black king on e8: check and selection share the square, Kxf7 is the capture
        currentLegal = LegalMoves(state, state.wt);
        camPhi = camPhiT = 52.0f; camDist = camDistT = 11.5f;
    }
#endif
#ifdef TESTV121
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV121;
    ui = UI_GAME;
    {
// check isolated - the scholar's-mate line WITH Bc4, so
// Qxf7+ is defended and the king simply stands in check; nothing selected.
        const char* mv[7] = {"e2e4","e7e5","f1c4","b8c6","d1h5","g8f6","h5f7"};
        for (int i = 0; i < 7; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        camPhi = camPhiT = 52.0f; camDist = camDistT = 11.5f;
    }
#endif
#ifdef TESTV122
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV122;
    ui = UI_GAME;
    {
// capture isolated - the TESTV117 line with the b5 bishop
// selected; Bxc6 is the capture, the rest are quiet discs.
        const char* mv[6] = {"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6"};
        for (int i = 0; i < 6; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        selectedFrom = 25; // the bishop on b5
        currentLegal = LegalMoves(state, state.wt);
        camPhi = camPhiT = 52.0f; camDist = camDistT = 11.5f;
    }
#endif
#ifdef TESTV123
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV123;
    ui = UI_GAME;
    {
// own-piece hover, no selection - the TESTV117 line with
// the f3 knight hovered.
        const char* mv[6] = {"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6"};
        for (int i = 0; i < 6; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        aiEnabled = false;
        hoverSq = 45; // the knight on f3
        camPhi = camPhiT = 52.0f; camDist = camDistT = 11.5f;
    }
#endif
#ifdef TESTV123B
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV123B;
    ui = UI_GAME;
    {
// the composition fixture - the d2 pawn selected (as
// TESTV117) with its d4 target hovered: gold disc at full
// strength over the restrained ivory glow.
        const char* mv[6] = {"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6"};
        for (int i = 0; i < 6; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        aiEnabled = false;
        selectedFrom = 51; // the d2 pawn
        hoverSq = 35;      // its d4 target
        currentLegal = LegalMoves(state, state.wt);
        camPhi = camPhiT = 52.0f; camDist = camDistT = 11.5f;
    }
#endif
#ifdef TESTV124
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV124;
    ui = UI_GAME;
    {
// the hint pair - the TESTV117 position with an f3-to-d4
// hint held on screen.
        const char* mv[6] = {"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6"};
        for (int i = 0; i < 6; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        hintFrom = 45; hintTo = 35; hintUntilMs = 2000000000;
        camPhi = camPhiT = 52.0f; camDist = camDistT = 11.5f;
    }
#endif
#ifdef TESTV118
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = TESTV118;
    ui = UI_GAME;
    {
        const char* mv[6] = {"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6"};
        for (int i = 0; i < 6; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        selectedFrom = 51;
        currentLegal = LegalMoves(state, state.wt);
        // no camera lines: the framing under test is the game's own
    }
#endif
    {
        const char* soloEnv = getenv("STAUNTON_SOLO");
        if (soloEnv) {
            soloIdx = atoi(soloEnv);
            DiagnosticSceneRichOverrideBegin(true,true); settings.scene = 1; settings.rich = true; ui = UI_GAME;
            if (getenv("STAUNTON_CLASSIC")) settings.rich = false;
            camTheta = 38.0f; camPhi = 46.0f; camDist = 11.5f;
            if (soloIdx == 6 || soloIdx == 7 || soloIdx == 10) { camDist = 17.5f; camPhi = 48.0f; }
            if (soloIdx == 11) { camDist = 16.0f; camPhi = 50.0f; }
            if (soloIdx == 4 || soloIdx == 5) { camDist = 6.0f; camPhi = 58.0f; }
            if (soloIdx == 17 || soloIdx == 18) { camDist = 19.0f; camPhi = 50.0f; }
            if (soloIdx == 19 || soloIdx == 23) { camDist = 8.5f; camPhi = 50.0f; }
            if (soloIdx == 20) { camDist = 6.5f; camPhi = 52.0f; }
            if (soloIdx == 21) { camDist = 8.0f; camPhi = 50.0f; }
            if (soloIdx == 22) { camDist = 9.5f; camPhi = 50.0f; }
        }
    }
#ifdef TESTRICH
    DiagnosticSceneRichOverrideBegin(true,true); settings.scene = 1; // The Study under the Rich renderer
    settings.rich = true;
    ui = UI_GAME;
    camTheta = -64.0f; camPhi = 35.0f; camDist = 15.0f; // just past the near armchair, looking in
#endif
#ifdef TESTCASES
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = 1; // the bookcase wall, face-on from the board
    ui = UI_GAME;
    camTheta = 0.0f; camPhi = 25.0f; camDist = 9.5f;
#endif
#ifdef TESTV119
    DiagnosticSceneRichOverrideBegin(true,false); settings.scene = 1; // The Study, rebuilt
    ui = UI_GAME;
    {
        const char* mv[6] = {"e2e4","e7e5","g1f3","b8c6","f1b5","a7a6"};
        for (int i = 0; i < 6; i++) {
            string c = mv[i];
            int from = (7 - (c[1] - '1')) * 8 + (c[0] - 'a');
            int to = (7 - (c[3] - '1')) * 8 + (c[2] - 'a');
            vector<Move> lg = LegalMoves(state, state.wt);
            for (size_t j = 0; j < lg.size(); j++)
                if (lg[j].from == from && lg[j].to == to) { DoMove(lg[j], true); break; }
        }
        selectedFrom = 51;
        currentLegal = LegalMoves(state, state.wt);
        camPhi = 46.0f; camDist = 15.5f; // wide enough to judge the room
    }
#endif
    if (settings.cine) { camPhi = 24.0f; camDist = 10.2f; } // cinematic start framing
    camThetaT = camTheta; camPhiT = camPhi; camDistT = camDist; // test hooks set the camera directly
    if (benchActive) BenchSetup(); //after the test hooks and the cinematic framing, so the run's conditions are the last word
    if (benchActive) {
// the benchmark's own callback set - continuous redraw,
// input locked, and NO game timer: the 16 ms chain never
// starts, so no logic, chess-clock, AI or camera-easing tick
// runs during the measurement
        glutDisplayFunc(DisplayAll);
        glutMouseFunc(BenchNoMouse);
        glutMotionFunc(BenchNoMotion);
        glutPassiveMotionFunc(BenchNoMotion);
        glutKeyboardFunc(BenchNoKeys);
        glutSpecialFunc(BenchNoSpecial);
        glutWindowStatusFunc(BenchWindowStatus);
        glutIdleFunc(BenchIdle);
        glutReshapeFunc(BenchReshape);
    } else {
        glutDisplayFunc(DisplayAll);
        glutMouseFunc(OnMouse);
        glutMotionFunc(OnMotion);
        glutPassiveMotionFunc(OnPassiveMotion);
        glutKeyboardFunc(OnKeyboard);
        glutSpecialFunc(OnSpecial);
        glutWindowStatusFunc(OnWindowStatus);
        glutEntryFunc(OnEntry);
        glutIdleFunc(OnIdle);
        glutReshapeFunc(OnReshape);
        glutTimerFunc(16, OnTimer, 0);
    }
#ifdef _WIN32
    g_heartbeatTimerId = SetTimer(nullptr, 1, 100, (TIMERPROC)HeartbeatProc);
#endif
    glutMainLoop();
}

#ifdef _WIN32
static void EnableDpiAwareness() {
    HMODULE user32 = GetModuleHandleA("user32.dll");
    if (user32) {
        typedef BOOL (WINAPI *PFN_SetDpiCtx)(HANDLE);
        PFN_SetDpiCtx pSetCtx = (PFN_SetDpiCtx)GetProcAddress(user32, "SetProcessDpiAwarenessContext");
        if (pSetCtx && pSetCtx((HANDLE)(LONG_PTR)-4)) return; // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    }
    HMODULE shcore = LoadLibraryA("shcore.dll");
    if (shcore) {
        typedef HRESULT (WINAPI *PFN_SetDpiAware)(int);
        PFN_SetDpiAware pSetAware = (PFN_SetDpiAware)GetProcAddress(shcore, "SetProcessDpiAwareness");
        if (pSetAware && SUCCEEDED(pSetAware(2))) { FreeLibrary(shcore); return; } // PROCESS_PER_MONITOR_DPI_AWARE
        FreeLibrary(shcore);
    }
    if (user32) {
        typedef BOOL (WINAPI *PFN_SetAwareOld)(void);
        PFN_SetAwareOld pOld = (PFN_SetAwareOld)GetProcAddress(user32, "SetProcessDPIAware");
        if (pOld) pOld();
    }
}
#endif

int main(int argc, char** argv) {
#ifdef _WIN32
    EnableDpiAwareness();
#endif
    srand((unsigned)time(0));
    InitGraphics(argc, argv);
    return 0;
}
