// Staunton - pawn.cpp
// Pawn the Guider: the menu companion. This unit owns his one
// persisted state object, the narrow settings interface main.cpp
// serialises through, the line table, the dialogue/typewriter
// runtime with its blip voice and music ducking, the first-launch
// consent flow, the presence pass, and the one-shot reset.
// Phase 2 adds the tour: the defer question after the opt-in,
// the gated beat sequence, and the ONE presence exception -
// during the tour, and only while its strict gate holds, he
// stands in the corner of the game page. Outside the tour
// nothing here draws or speaks during active play and no new
// duck begins there - an already-active duck may only complete
// its short release (see PawnTick). Every activity gate checks
// consent AND enablement together.
#include "Staunton.h"
#include "arabic_pipeline.h" // the Pawn's Arabic pipeline (Arabic chapter, Step 2): logical text in, visual-order text out
#include <cstdio>
#include <cstring>
#include <cmath>

// ----------------------------- tunables -----------------------------
// Named so the owner's ear/eye acceptance pass can move them
// without hunting through logic.
static const int PAWN_TYPE_MS = 26;          // typewriter: ms per character
static const int PAWN_BLIP_EVERY = 3;        // delivery blips: one per this many characters
static const float PAWN_DUCK_DEPTH = 0.575f; // ducked music level, as a fraction of the player's volume
static const int PAWN_DUCK_DOWN_MS = 150;    // envelope: time to reach the depth
static const int PAWN_DUCK_HOLD_MS = 250;    // envelope: hold after delivery ends, before release
static const int PAWN_DUCK_UP_MS = 375;      // envelope: time back to full volume
static const int PAWN_DUCK_RETRY_MS = 100;   // a refused live-volume application is retried no more often than this
static const int PAWN_IDLE_SPEAK_MS = 45000; // menu idle before menu_idle_long is observed (Stage 3: the old per-key 120 s cooldown is replaced outright by the one global 45 s ambient cooldown - PAWN_AMBIENT_COOLDOWN_MS below)
static const int PAWN_DOZE_MS = 20000;       // idle before the silent doze pose
static const int PAWN_POKE_COOLDOWN_MS = 1200;
static const int PAWN_RESET_CONFIRM_MS = 4000; // the Settings reset's quick-confirmation window

// Batch 4B (D7): the guides' domain counts as shared compile-time
// extents. The stop tables below are written unsized and
// static_asserted against these, so a stop added to a table
// without the count (or the reverse) fails compilation. The
// covered masks derive from the counts - values unchanged
// (0x3FF / 0x1F), so persisted records stay compatible. Legacy
// migration numbers (unified 14-stop schema, pawnfmt=2 order)
// are historical formats, deliberately NOT derived from these.
constexpr int PAWN_GUIDE_SETTINGS_STOPS = 10;
constexpr int PAWN_GUIDE_GRAPHICS_STOPS = 5;
constexpr int PAWN_GUIDE_MAX_STOPS = PAWN_GUIDE_SETTINGS_STOPS > PAWN_GUIDE_GRAPHICS_STOPS
                                   ? PAWN_GUIDE_SETTINGS_STOPS : PAWN_GUIDE_GRAPHICS_STOPS;
static_assert(PAWN_GUIDE_SETTINGS_STOPS < 31 && PAWN_GUIDE_GRAPHICS_STOPS < 31,
              "covered-mask shifts must stay inside the mask's int width");
constexpr int PAWN_GUIDE_SETTINGS_COVERED_MASK = (1 << PAWN_GUIDE_SETTINGS_STOPS) - 1;
constexpr int PAWN_GUIDE_GRAPHICS_COVERED_MASK = (1 << PAWN_GUIDE_GRAPHICS_STOPS) - 1;
// The special stops, named (values are persisted cursor/covered
// indices and must never reorder).
constexpr int PAWN_STOP_S_SCENE = 3;    // S3; its covered bit is the tour scene beat's record too
constexpr int PAWN_STOP_S_LANGUAGE = 6; // S6, the language beat
constexpr int PAWN_STOP_S_OFF = 7;      // S7, the Guider on/off switch
constexpr int PAWN_STOP_S_RESET = 8;    // S8, the Reset row
constexpr int PAWN_STOP_G_ACCIDENT = 1; // G1, the quality accident
// The persisted guide cursor is a 4-bit field (read & 0xF), so the
// past-end cursor (== stop count) must fit it: at most 15 stops
// per guide, whatever the mask width would allow. The named
// special stops must stay inside their owning guide.
static_assert(PAWN_GUIDE_SETTINGS_STOPS <= 15 && PAWN_GUIDE_GRAPHICS_STOPS <= 15,
              "guide past-end cursor must fit the persisted 4-bit cursor field");
static_assert(PAWN_STOP_S_SCENE >= 0 && PAWN_STOP_S_SCENE < PAWN_GUIDE_SETTINGS_STOPS &&
              PAWN_STOP_S_LANGUAGE >= 0 && PAWN_STOP_S_LANGUAGE < PAWN_GUIDE_SETTINGS_STOPS &&
              PAWN_STOP_S_OFF >= 0 && PAWN_STOP_S_OFF < PAWN_GUIDE_SETTINGS_STOPS &&
              PAWN_STOP_S_RESET >= 0 && PAWN_STOP_S_RESET < PAWN_GUIDE_SETTINGS_STOPS &&
              PAWN_STOP_G_ACCIDENT >= 0 && PAWN_STOP_G_ACCIDENT < PAWN_GUIDE_GRAPHICS_STOPS,
              "named special stops must lie inside their owning guide");

// ----------------------------- persisted state -----------------------------
static PawnState g_Pawn;
PawnState& PawnStateRef() { return g_Pawn; }

// The narrow persistence interface: main.cpp's serializer writes
// through PawnSettingsWrite and its loader hands each line to
// PawnSettingsParse; neither touches the fields directly.
// Wave 2 (§9.5): the migration's trigger reads the LOADED FILE's
// key set, not the record's values - so the parse records whether
// each of the two new keys was seen during this load. The flags
// are consumed (and cleared) by PawnSettingsLoaded, which
// LoadSettings calls once after every load's parse loop.
// v1.98.4 (Separation §8.1): the schema is MARKED, not inferred -
// a pawnfmt key, written FIRST, names the pawn-block schema (2 =
// the separated two-guide schema; 3 = the same schema after the
// full-game Arabic expansion's Step 3 stop reorder, brief D8).
// The parse records the marker's presence and value the same
// way; PawnSettingsLoaded's detection precedence consumes all
// of it.
static bool g_PawnSawCovered = false;
static bool g_PawnSawGuideacc = false;
static bool g_PawnSawFmt = false;
static int g_PawnFmtValue = 0;

// Arabic expansion Step 4 (brief §3): the language commit's
// staged-save seam. -2 = no transaction staged, and the
// serializer writes the committed g_Pawn.lang. During the
// commit's single SaveSettings call the stage carries the
// CANDIDATE language, so the file receives the new value while
// the committed field still holds the old one; the field is
// assigned only after the write reports success, and a failed
// write leaves the game exactly as it was. The stage never
// stands outside that one synchronous span.
static int g_PawnLangStage = -2;

bool PawnSettingsParse(const char* line) {
    int v; // Batch 2A L9: shared strtol parser, spacing/BOM tolerant, whole-line
    if (SettingsParseIntLine(line,"pawnfmt",v)) { g_PawnSawFmt=true; g_PawnFmtValue=v; return true; }
    if (SettingsParseIntLine(line,"pawnconsent",v)) { g_Pawn.consent=v<0?0:v>2?2:v; return true; }
    if (SettingsParseIntLine(line,"pawnenabled",v)) { g_Pawn.enabled=v?1:0; return true; }
    if (SettingsParseIntLine(line,"pawndefer",v)) { g_Pawn.defer=v?1:0; return true; }
    if (SettingsParseIntLine(line,"pawnlang",v)) { g_Pawn.lang=v<-1?-1:v>1?1:v; return true; }
    if (SettingsParseIntLine(line,"pawntour",v)) { g_Pawn.tour=v<0?0:v>3?3:v; return true; }
    if (SettingsParseIntLine(line,"pawnbeat",v)) { g_Pawn.beat=v<0?0:v; return true; }
    if (SettingsParseIntLine(line,"pawnreset",v)) { g_Pawn.resetArmed=v?1:0; return true; }
    if (SettingsParseIntLine(line,"pawnguide",v)) { g_Pawn.guide=v<0?0:v; return true; }
    if (SettingsParseIntLine(line,"pawnstats",v)) { g_Pawn.stats=v<0?0:v; return true; }
    if (SettingsParseIntLine(line,"pawncovered",v)) { g_Pawn.covered=v<0?0:(v&0x3FFF); g_PawnSawCovered=true; return true; }
    if (SettingsParseIntLine(line,"pawnguidegfx",v)) { g_Pawn.guidegfx=v<0?0:v; return true; }
    if (SettingsParseIntLine(line,"pawncoveredgfx",v)) { g_Pawn.coveredgfx=v<0?0:(v&PAWN_GUIDE_GRAPHICS_COVERED_MASK); return true; }
    if (SettingsParseIntLine(line,"pawnlanghome",v)) { g_Pawn.langHome=v<-1?-1:v>1?1:v; return true; } // Batch 2A additive
    if (SettingsParseIntLine(line,"pawnqualityowed",v)) { g_Pawn.qualityOwed=v<-1?-1:v>2?2:v; return true; }
    if (SettingsParseIntLine(line,"guideacc",v)) { g_Pawn.guideacc=v<0?0:v; g_PawnSawGuideacc=true; return true; }
    return false;
}
int PawnSettingsWrite(FILE* f) {
    // Batch 2A D2: SIXTEEN keys, pawnfmt first, guideacc LAST.
    // Additive pawnlanghome/pawnqualityowed before guideacc; pawnfmt stays 3.
    // Loading compat only: an older build may load/ignore them, but its save
    // is NOT guaranteed to preserve transaction state. Worst-case serialized
    // pawn block (max legal values incl. stats/beat/guide records) is <512
    // bytes; 1024 buffer re-derived with both transaction records populated,
    // so no partial transaction field can be produced by truncation.
    char buf[1024];
    int n=snprintf(buf,sizeof(buf),"pawnfmt=%d\npawnconsent=%d\npawnenabled=%d\npawndefer=%d\npawnlang=%d\npawntour=%d\npawnbeat=%d\npawnreset=%d\npawnguide=%d\npawnstats=%d\npawncovered=%d\npawnguidegfx=%d\npawncoveredgfx=%d\npawnlanghome=%d\npawnqualityowed=%d\nguideacc=%d\n",
      3,g_Pawn.consent,g_Pawn.enabled,g_Pawn.defer,(g_PawnLangStage>=0?g_PawnLangStage:g_Pawn.lang),g_Pawn.tour,g_Pawn.beat,g_Pawn.resetArmed,g_Pawn.guide,g_Pawn.stats,g_Pawn.covered,g_Pawn.guidegfx,g_Pawn.coveredgfx,g_Pawn.langHome,g_Pawn.qualityOwed,g_Pawn.guideacc);
    if(n<0||n>=(int)sizeof(buf)) return -1;
    return fwrite(buf,1,(size_t)n,f)==(size_t)n?n:-1;
}
// Post-parse normalization (ChatGPT's Phase 3 implementation
// caution): the serializer writes pawntour BEFORE pawnbeat, and
// the loader reads the file sequentially, so the legacy
// reclassification cannot happen inside the pawntour line's own
// parse - bit 15 may not have been read yet. Once the whole file
// is in: a pawntour=2 whose beat record carries the natural_ever
// bit is a genuine natural completion; a pawntour=2 without it is
// a pre-split record that proves neither outcome, and loads as
// Ended (3) - the reading that grants nothing unearned.
static void PawnGuideMigrateLoaded(); // Wave 2 (§9.5): defined with the guide record's helpers below; PawnSettingsLoaded calls it once per load
static void PawnGuideSeparateLoaded(); // v1.98.4 (Separation §8.3): the separation migration, defined with the guide record's helpers below; runs on the legacy path only, after the Wave-2 migration has normalized the record to the unified format
static void PawnGuidePermuteLoaded(); // Full-game Arabic expansion, Step 3 (brief D8): the stop-order permutation - defined with the guide record's helpers below; PawnSettingsLoaded calls it on the pawnfmt=2 path and at the end of the legacy path, always before the new stop order is interpreted

static void PawnGuideCursorRepairLoaded() {
    // Batch 2A L14/D8, AFTER migrations/permutation: bounded canonical repair.
    // Valid pastEnds are the guides' stop counts. cursor>pastEnd clamps to pastEnd; cursor>=pastEnd
    // without DONE gains DONE (closing/completed canonical record), state preserved
    // so closing sequence/exit remains reachable. Exact pastEnd+DONE unchanged.
    int curS=(g_Pawn.guide>>2)&0xF, curG=(g_Pawn.guidegfx>>2)&0xF;
    if ((g_Pawn.guide&3)==1 && curS>=PAWN_GUIDE_SETTINGS_STOPS) { g_Pawn.guide=(g_Pawn.guide&~(0xF<<2))|(PAWN_GUIDE_SETTINGS_STOPS<<2); g_Pawn.guide|=(1<<10); }
    if ((g_Pawn.guidegfx&3)==1 && curG>=PAWN_GUIDE_GRAPHICS_STOPS) { g_Pawn.guidegfx=(g_Pawn.guidegfx&~(0xF<<2))|(PAWN_GUIDE_GRAPHICS_STOPS<<2); g_Pawn.guidegfx|=(1<<10); }
    // Stale transaction records cannot fire later: langHome only at
    // Settings S6 in progress; qualityOwed only at Graphics G1 with OWED.
    if (!((g_Pawn.guide&3)==1 && ((g_Pawn.guide>>2)&0xF)==PAWN_STOP_S_LANGUAGE)) g_Pawn.langHome=-1;
    if (!((g_Pawn.guidegfx&3)==1 && ((g_Pawn.guidegfx>>2)&0xF)==PAWN_STOP_G_ACCIDENT && (g_Pawn.guidegfx&(1<<9)))) g_Pawn.qualityOwed=-1;
}
void PawnSettingsLoaded() {
    if (g_Pawn.tour == 2 && !(g_Pawn.beat & (1 << 15))) g_Pawn.tour = 3;
    // Wave 2 (§9.4): a guideacc value above 2 is not a
    // disposition - it normalizes to 0 (never clamped to 2, which
    // would invent an Already-Low reading the file never earned).
    if (g_Pawn.guideacc > 2) g_Pawn.guideacc = 0;
    if (g_Pawn.langHome < -1) g_Pawn.langHome = -1; if (g_Pawn.langHome > 1) g_Pawn.langHome = 1;
    if (g_Pawn.qualityOwed < -1) g_Pawn.qualityOwed = -1; if (g_Pawn.qualityOwed > 2) g_Pawn.qualityOwed = 2;
    // v1.98.4 (Separation §8.1): schema detection, in precedence
    // order. (1) The marker stands at >= 2: the file IS the
    // separated schema - NEITHER separation-era migration runs,
    // pawnguide is the Settings guide's record full stop, and any
    // missing key has already defaulted its own field at parse (a
    // missing guideacc reads 0 and the disposition self-heals at
    // its named first observers). Only the separated schema's own
    // normalizations apply: the covered masks (§6.1 - the parse
    // held the unified width), and the stale-owner defence (the
    // implementation review's carry item P2-3: a separated record
    // whose SUSPENDED is clear can carry no owner - Park/Bind/
    // Release keep them paired, so owner bits standing over a
    // clear suspension are stale by construction and normalize to
    // NONE here; the status helper ALSO treats that combination
    // as the residual case, so the helper is total even if a
    // record reaches it unnormalized).
    // Full-game Arabic expansion, Step 3 (brief D8): the marker
    // at exactly 2 predates the Settings guide's stop reorder -
    // its covered bits and its Settings cursor still speak the
    // OLD stop order (Reset 6, tour 7, Guider 8, language 9), so
    // the permutation runs here, inside this branch, before the
    // narrowing and before anything interprets a stop index. A
    // marker at >= 3 already speaks the new order and loads
    // verbatim. The permutation runs exactly once per record:
    // the next ordinary save writes pawnfmt=3 (PawnSettingsWrite),
    // so a migrated file never re-enters this branch.
    if (g_PawnSawFmt && g_PawnFmtValue >= 2) {
        if (g_PawnFmtValue == 2) PawnGuidePermuteLoaded();
        g_Pawn.covered &= PAWN_GUIDE_SETTINGS_COVERED_MASK; // ten stops (bits 0-9)
        g_Pawn.coveredgfx &= PAWN_GUIDE_GRAPHICS_COVERED_MASK;
        if (!(g_Pawn.beat & (1 << 3)) && ((g_Pawn.beat >> 4) & 0x3) != 0) g_Pawn.beat &= ~(0x3 << 4); // SUSPENDED is bit 3 (PAWN_BEAT_FLAG_SUSPENDED, defined below); the owner bits are 4-5 (§7.1)
        g_PawnSawCovered = false; g_PawnSawGuideacc = false; g_PawnSawFmt = false; g_PawnFmtValue = 0;
        PawnGuideCursorRepairLoaded();
        return;
    }
    // (2) No marker: the file is legacy. Stray new keys in a
    // marker-less file are IGNORED (§8.1 case (b)): no build
    // writes them without the marker ahead of them, so their
    // fields default here and the migrations below own the rest.
    g_Pawn.guidegfx = 0;
    g_Pawn.coveredgfx = 0;
    g_PawnSawFmt = false; g_PawnFmtValue = 0;
    PawnGuideMigrateLoaded(); // §9.5: runs when the loaded file lacked either new key; consumes the parse's seen-flags either way
    PawnGuideSeparateLoaded(); // §8.3: consumes the resulting UNIFIED record (the composition of §8.1 case (e) - idempotent, and neither migration writes anything itself)
    PawnGuidePermuteLoaded();
    PawnGuideCursorRepairLoaded();
}

// ----------------------------- the line table -----------------------------
// All of the Pawn's dialogue, keyed by stable IDs. English is the
// first locale; the language scope is his dialogue only. Phase 1
// text stays ASCII-safe (the glyph map is printable ASCII), so the
// library's em dashes are written as the game's own " - ".
enum { MOOD_FLAT = 0, MOOD_SMUG = 1, MOOD_WOUNDED = 2 };
struct PawnLineDef { const char* id; int mood; const char* text; const char* ar; }; // ar: the Arabic translation (logical order); Step 4 filled every entry - the fetch's English fallback is a safety net, never a shipped outcome
static const PawnLineDef kPawnLines[] = {
    { "greet_first",     MOOD_FLAT,    "Oh good, you're awake. I'm Pawn the Guider. Yes, that's my real title. No, I did not choose it.", u8"\u0623\u062e\u064a\u0631\u064b\u0627 \u0627\u0633\u062a\u064a\u0642\u0638\u062a! \u0623\u0646\u0627 \u0627\u0644\u0628\u064a\u062f\u0642 \u0627\u0644\u0645\u0631\u0634\u062f. \u0646\u0639\u0645\u060c \u0647\u0630\u0627 \u0644\u0642\u0628\u064a \u0627\u0644\u0631\u0633\u0645\u064a \u0641\u0639\u0644\u064b\u0627. \u0644\u0627\u060c \u0644\u0645 \u0623\u062e\u062a\u0631\u0647." }, // Step 4 table
    { "greet_language",  MOOD_FLAT,    "One problem: I don't know which language you speak yet. Pick one, and I'll finally be able to introduce myself properly.", u8"\u0645\u0634\u0643\u0644\u0629 \u0635\u063a\u064a\u0631\u0629: \u0644\u0627 \u0623\u0639\u0631\u0641 \u0628\u0639\u062f \u0623\u064a \u0644\u063a\u0629 \u062a\u062a\u062d\u062f\u062b. \u0627\u062e\u062a\u0631 \u0648\u0627\u062d\u062f\u0629\u060c \u0644\u0623\u062a\u0645\u0643\u0646 \u0623\u062e\u064a\u0631\u064b\u0627 \u0645\u0646 \u062a\u0642\u062f\u064a\u0645 \u0646\u0641\u0633\u064a \u0643\u0645\u0627 \u064a\u0646\u0628\u063a\u064a." }, // Step 4 table
    { "greet_after_pick", MOOD_SMUG,   "There we go. Now I can talk. You have no idea how long I've been standing here in silence. It has been at least four seconds.", u8"\u0647\u0627 \u0642\u062f \u0623\u0635\u0628\u062d \u0643\u0644 \u0634\u064a\u0621 \u0643\u0645\u0627 \u064a\u0646\u0628\u063a\u064a. \u0623\u062e\u064a\u0631\u064b\u0627 \u0623\u0633\u062a\u0637\u064a\u0639 \u0627\u0644\u0643\u0644\u0627\u0645. \u0644\u0646 \u062a\u0635\u062f\u0642 \u0643\u0645 \u0648\u0642\u0641\u062a \u0647\u0646\u0627 \u0641\u064a \u0635\u0645\u062a. \u0623\u0631\u0628\u0639 \u062b\u0648\u0627\u0646\u064d \u0639\u0644\u0649 \u0627\u0644\u0623\u0642\u0644." },
    { "greet_name_joke", MOOD_SMUG,    "Pawn the Guider. It sounds important, doesn't it? I move one square at a time. The title is doing a lot of heavy lifting.", u8"\u0627\u0644\u0628\u064a\u062f\u0642 \u0627\u0644\u0645\u0631\u0634\u062f. \u064a\u0628\u062f\u0648 \u0627\u0633\u0645\u064b\u0627 \u0645\u0647\u0645\u064b\u0627\u060c \u0623\u0644\u064a\u0633 \u0643\u0630\u0644\u0643\u061f \u0623\u0646\u0627 \u0623\u062a\u062d\u0631\u0643 \u0645\u0631\u0628\u0639\u064b\u0627 \u0648\u0627\u062d\u062f\u064b\u0627 \u0641\u064a \u0643\u0644 \u0645\u0631\u0629. \u0627\u0644\u0644\u0642\u0628 \u0647\u0648 \u0645\u0646 \u064a\u062d\u0645\u0644 \u0627\u0644\u0639\u0628\u0621 \u0643\u0644\u0647." },
    { "optin_ask",       MOOD_FLAT,    "So - want me to show you around? I promise I'll be funny. Mostly.", u8"\u0625\u0630\u0646\u060c \u0623\u062a\u0631\u064a\u062f \u0623\u0646 \u0623\u0631\u064a\u0643 \u0627\u0644\u0645\u0643\u0627\u0646\u061f \u0623\u0639\u062f\u0643 \u0623\u0646 \u0623\u0643\u0648\u0646 \u0638\u0631\u064a\u0641\u064b\u0627. \u0641\u064a \u0627\u0644\u063a\u0627\u0644\u0628." },
    { "optin_yes",       MOOD_SMUG,    "Excellent choice. Best decision you've made all day, and the day only just started.", u8"\u0627\u062e\u062a\u064a\u0627\u0631 \u0645\u0645\u062a\u0627\u0632. \u0623\u0641\u0636\u0644 \u0642\u0631\u0627\u0631 \u0627\u062a\u062e\u0630\u062a\u0647 \u0627\u0644\u064a\u0648\u0645\u060c \u0648\u0627\u0644\u064a\u0648\u0645 \u0628\u0627\u0644\u0643\u0627\u062f \u0628\u062f\u0623." },
    { "optin_no",        MOOD_WOUNDED, "Fair enough. I'll be over here. Standing still. It's my entire profession, remember?", u8"\u0644\u0627 \u0628\u0623\u0633. \u0633\u0623\u0628\u0642\u0649 \u0647\u0646\u0627. \u0648\u0627\u0642\u0641\u064b\u0627 \u0641\u064a \u0645\u0643\u0627\u0646\u064a. \u0647\u0630\u0647 \u0645\u0647\u0646\u062a\u064a \u0643\u0644\u0647\u0627\u060c \u062a\u0630\u0643\u0651\u0631\u061f" },
    { "defer_ask",       MOOD_FLAT,    "I can show you around right now, or whenever you feel like it. The tour waits. I am very good at waiting.", u8"\u0623\u0633\u062a\u0637\u064a\u0639 \u0623\u0646 \u0623\u0631\u064a\u0643 \u0627\u0644\u0645\u0643\u0627\u0646 \u0627\u0644\u0622\u0646\u060c \u0623\u0648 \u0645\u062a\u0649 \u0645\u0627 \u0631\u063a\u0628\u062a. \u0627\u0644\u062c\u0648\u0644\u0629 \u062a\u0646\u062a\u0638\u0631. \u0648\u0623\u0646\u0627 \u0628\u0627\u0631\u0639 \u062c\u062f\u064b\u0627 \u0641\u064a \u0627\u0644\u0627\u0646\u062a\u0638\u0627\u0631." },
    { "defer_now",       MOOD_SMUG,    "Excellent. Follow me. Metaphorically. I will be in the corner, pointing at things.", u8"\u0645\u0645\u062a\u0627\u0632. \u0627\u062a\u0628\u0639\u0646\u064a. \u0645\u062c\u0627\u0632\u064b\u0627 \u0628\u0627\u0644\u0637\u0628\u0639. \u0633\u0623\u0643\u0648\u0646 \u0641\u064a \u0627\u0644\u0631\u0643\u0646\u060c \u0623\u0634\u064a\u0631 \u0625\u0644\u0649 \u0627\u0644\u0623\u0634\u064a\u0627\u0621." },
    { "defer_later",     MOOD_FLAT,    "No rush. When you want the tour, it lives in Settings. I will be here. Standing. Professionally.", u8"\u0644\u0627 \u062f\u0627\u0639\u064a \u0644\u0644\u0639\u062c\u0644\u0629. \u0639\u0646\u062f\u0645\u0627 \u062a\u0631\u064a\u062f \u0627\u0644\u062c\u0648\u0644\u0629\u060c \u0633\u062a\u062c\u062f\u0647\u0627 \u0641\u064a \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a. \u0648\u0633\u0623\u0643\u0648\u0646 \u0647\u0646\u0627. \u0648\u0627\u0642\u0641\u064b\u0627. \u0628\u0627\u062d\u062a\u0631\u0627\u0641\u064a\u0629." },
    { "tut_start_game",  MOOD_FLAT,    "Step one: start a game. Press the big obvious button. I would do it myself, but I have no arms. Pawn problems.", u8"\u0627\u0644\u062e\u0637\u0648\u0629 \u0627\u0644\u0623\u0648\u0644\u0649: \u0627\u0628\u062f\u0623 \u0644\u0639\u0628\u0629. \u0627\u0636\u063a\u0637 \u0627\u0644\u0632\u0631 \u0627\u0644\u0643\u0628\u064a\u0631 \u0627\u0644\u0648\u0627\u0636\u062d. \u0643\u0646\u062a \u0633\u0623\u0636\u063a\u0637\u0647 \u0628\u0646\u0641\u0633\u064a\u060c \u0644\u0643\u0646\u0646\u064a \u0628\u0644\u0627 \u0630\u0631\u0627\u0639\u064a\u0646. \u0645\u0634\u0627\u0643\u0644 \u0628\u064a\u0627\u062f\u0642." },
    { "tut_detour_settings", MOOD_FLAT, "Settings first? Fine, rearrange the furniture. The tour waits. It is patient. One of us is.", u8"\u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a \u0623\u0648\u0644\u064b\u0627\u061f \u062d\u0633\u0646\u064b\u0627\u060c \u0623\u0639\u062f \u062a\u0631\u062a\u064a\u0628 \u0627\u0644\u0623\u062b\u0627\u062b \u0643\u0645\u0627 \u062a\u0634\u0627\u0621. \u0627\u0644\u062c\u0648\u0644\u0629 \u0633\u062a\u0646\u062a\u0638\u0631. \u0625\u0646\u0647\u0627 \u0635\u0628\u0648\u0631\u0629. \u0623\u062d\u062f\u0646\u0627 \u0639\u0644\u0649 \u0627\u0644\u0623\u0642\u0644 \u0635\u0628\u0648\u0631." },
    { "tut_detour_graphics", MOOD_SMUG, "Graphics? Polishing the room before your first game. Bold priorities. I approve, sadly.", u8"\u0627\u0644\u0631\u0633\u0648\u0645\u064a\u0627\u062a\u061f \u062a\u0644\u0645\u064a\u0639 \u0627\u0644\u063a\u0631\u0641\u0629 \u0642\u0628\u0644 \u0623\u0648\u0644 \u0644\u0639\u0628\u0629 \u0644\u0643. \u0623\u0648\u0644\u0648\u064a\u0627\u062a \u062c\u0631\u064a\u0626\u0629. \u0648\u0623\u0646\u0627 \u0623\u0648\u0627\u0641\u0642\u060c \u0644\u0644\u0623\u0633\u0641." },
    { "tut_detour_controls", MOOD_SMUG, "The controls page? That is literally my job. I explain the buttons. It is the whole job.", u8"\u0635\u0641\u062d\u0629 \u0627\u0644\u062a\u062d\u0643\u0645\u061f \u0647\u0630\u0647 \u0648\u0638\u064a\u0641\u062a\u064a \u062d\u0631\u0641\u064a\u064b\u0627. \u0623\u0646\u0627 \u0623\u0634\u0631\u062d \u0627\u0644\u0623\u0632\u0631\u0627\u0631. \u0647\u0630\u0647 \u0647\u064a \u0627\u0644\u0648\u0638\u064a\u0641\u0629 \u0643\u0644\u0647\u0627." },
    { "tut_wandered_off", MOOD_FLAT,   "Oh, wandering off? Fine. I'll just wait here. I am excellent at waiting. It is, again, my whole job.", u8"\u0623\u0648\u0647\u060c \u0623\u062a\u062a\u062c\u0648\u0644 \u0628\u0639\u064a\u062f\u064b\u0627\u061f \u062d\u0633\u0646\u064b\u0627. \u0633\u0623\u0646\u062a\u0638\u0631 \u0647\u0646\u0627. \u0623\u0646\u0627 \u0645\u0645\u062a\u0627\u0632 \u0641\u064a \u0627\u0644\u0627\u0646\u062a\u0638\u0627\u0631. \u0625\u0646\u0647\u0627\u060c \u0645\u062c\u062f\u062f\u064b\u0627\u060c \u0648\u0638\u064a\u0641\u062a\u064a \u0643\u0644\u0647\u0627." },
    { "tut_game_finished", MOOD_WOUNDED, "Game over - and the tour is not. We were in the middle of something. It will keep. So will I.", u8"\u0627\u0646\u062a\u0647\u062a \u0627\u0644\u0644\u0639\u0628\u0629\u060c \u0648\u0644\u0645 \u062a\u0646\u062a\u0647\u0650 \u0627\u0644\u062c\u0648\u0644\u0629. \u0643\u0646\u0627 \u0641\u064a \u0645\u0646\u062a\u0635\u0641 \u0623\u0645\u0631 \u0645\u0647\u0645. \u0633\u062a\u0646\u062a\u0638\u0631. \u0648\u0623\u0646\u0627 \u0623\u064a\u0636\u064b\u0627." },
    { "tut_resume",      MOOD_SMUG,    "Ah, there you are. New game, same tour - right where we left it. I waited. I am magnificent at waiting.", u8"\u0623\u0647\u0644\u064b\u0627\u060c \u0647\u0627 \u0623\u0646\u062a \u0630\u0627. \u0644\u0639\u0628\u0629 \u062c\u062f\u064a\u062f\u0629\u060c \u0648\u0627\u0644\u062c\u0648\u0644\u0629 \u0646\u0641\u0633\u0647\u0627\u060c \u0645\u0646 \u062d\u064a\u062b \u062a\u0631\u0643\u0646\u0627\u0647\u0627 \u062a\u0645\u0627\u0645\u064b\u0627. \u0644\u0642\u062f \u0627\u0646\u062a\u0638\u0631\u062a. \u0623\u0646\u0627 \u0631\u0627\u0626\u0639 \u0641\u064a \u0627\u0644\u0627\u0646\u062a\u0638\u0627\u0631." },
    { "tut_resume_days", MOOD_FLAT,    "Days, that took. I counted them. The tour is exactly where you left it. So am I. That is the job.", u8"\u0623\u064a\u0627\u0645. \u0627\u0633\u062a\u063a\u0631\u0642 \u0627\u0644\u0623\u0645\u0631 \u0623\u064a\u0627\u0645\u064b\u0627\u060c \u0648\u0642\u062f \u0639\u062f\u062f\u062a\u0647\u0627. \u0627\u0644\u062c\u0648\u0644\u0629 \u062d\u064a\u062b \u062a\u0631\u0643\u062a\u0647\u0627 \u062a\u0645\u0627\u0645\u064b\u0627. \u0648\u0623\u0646\u0627 \u0623\u064a\u0636\u064b\u0627. \u0647\u0630\u0647 \u0647\u064a \u0627\u0644\u0648\u0638\u064a\u0641\u0629." },
    { "tut_first_move",  MOOD_FLAT,    "Your move. Pick a piece, pick a square. If it's a bad move, I will pretend I didn't see it. I am very loyal like that.", u8"\u062f\u0648\u0631\u0643. \u0627\u062e\u062a\u0631 \u0642\u0637\u0639\u0629 \u0648\u0627\u062e\u062a\u0631 \u0645\u0631\u0628\u0639\u064b\u0627. \u0648\u0625\u0646 \u0643\u0627\u0646\u062a \u062d\u0631\u0643\u0629 \u0633\u064a\u0626\u0629\u060c \u0633\u0623\u062a\u0638\u0627\u0647\u0631 \u0628\u0623\u0646\u0646\u064a \u0644\u0645 \u0623\u0631\u0647\u0627. \u0623\u0646\u0627 \u0645\u062e\u0644\u0635 \u0647\u0643\u0630\u0627." },
    { "tut_mute_accident", MOOD_WOUNDED, "Oops. I pressed something and the music stopped. That was... M, by the way. M for mute. Press it again. Please. The silence is unsettling.", u8"\u0623\u0648\u0628\u0633. \u0636\u063a\u0637\u062a \u0634\u064a\u0626\u064b\u0627 \u0641\u062a\u0648\u0642\u0641\u062a \u0627\u0644\u0645\u0648\u0633\u064a\u0642\u0649. \u0643\u0627\u0646 \u0630\u0644\u0643... \u062d\u0631\u0641 M\u060c \u0628\u0627\u0644\u0645\u0646\u0627\u0633\u0628\u0629. M \u0644\u0643\u062a\u0645 \u0627\u0644\u0635\u0648\u062a. \u0627\u0636\u063a\u0637\u0647 \u0645\u062c\u062f\u062f\u064b\u0627. \u0623\u0631\u062c\u0648\u0643. \u0647\u0630\u0627 \u0627\u0644\u0635\u0645\u062a \u0645\u0642\u0644\u0642." },
    { "tut_unmute",      MOOD_SMUG,    "Music's back. See? You fixed my mistake faster than I made it. You're hired as my assistant.", u8"\u0639\u0627\u062f\u062a \u0627\u0644\u0645\u0648\u0633\u064a\u0642\u0649. \u0623\u0631\u0623\u064a\u062a\u061f \u0623\u0635\u0644\u062d\u062a \u062e\u0637\u0626\u064a \u0623\u0633\u0631\u0639 \u0645\u0645\u0627 \u0627\u0631\u062a\u0643\u0628\u062a\u0647. \u0623\u0646\u062a \u0645\u0639\u064a\u0651\u0646 \u0645\u0633\u0627\u0639\u062f\u064b\u0627 \u0644\u064a." },
    { "tut_mute_accident_on", MOOD_WOUNDED, "Who turned that on? ...It was me. I pressed M. In my defence, the silence was showing off. Press M again and mute it back. Quickly, before I start enjoying it.", u8"\u0645\u0646 \u0634\u063a\u0651\u0644 \u0647\u0630\u0627\u061f ...\u0623\u0646\u0627. \u0636\u063a\u0637\u062a M. \u062f\u0641\u0627\u0639\u064b\u0627 \u0639\u0646 \u0646\u0641\u0633\u064a\u060c \u0643\u0627\u0646 \u0627\u0644\u0635\u0645\u062a \u064a\u0633\u062a\u0639\u0631\u0636. \u0627\u0636\u063a\u0637 M \u0645\u062c\u062f\u062f\u064b\u0627 \u0648\u0627\u0643\u062a\u0645\u0647. \u0628\u0633\u0631\u0639\u0629\u060c \u0642\u0628\u0644 \u0623\u0646 \u0623\u0628\u062f\u0623 \u0628\u0627\u0644\u0627\u0633\u062a\u0645\u062a\u0627\u0639 \u0628\u0647." },
    { "tut_remute",      MOOD_SMUG,    "And... quiet. Perfect. You fixed my mistake, I take the credit. That is management.", u8"\u0648... \u0647\u062f\u0648\u0621. \u0645\u062b\u0627\u0644\u064a. \u0623\u0646\u062a \u0623\u0635\u0644\u062d\u062a \u062e\u0637\u0626\u064a\u060c \u0648\u0623\u0646\u0627 \u0622\u062e\u0630 \u0627\u0644\u0641\u0636\u0644. \u0647\u0630\u0647 \u0647\u064a \u0627\u0644\u0625\u062f\u0627\u0631\u0629." },
    { "tut_scene_key",   MOOD_FLAT,    "Press B and the whole room changes. I have lived in four rooms and I still get lost in all of them.", u8"\u0627\u0636\u063a\u0637 B \u0648\u0633\u062a\u062a\u063a\u064a\u0631 \u0627\u0644\u063a\u0631\u0641\u0629 \u0643\u0644\u0647\u0627. \u0639\u0634\u062a \u0641\u064a \u0623\u0631\u0628\u0639 \u063a\u0631\u0641 \u0648\u0645\u0627 \u0632\u0644\u062a \u0623\u062a\u0648\u0647 \u0641\u064a\u0647\u0627 \u062c\u0645\u064a\u0639\u064b\u0627." },
    { "tut_scene_done",  MOOD_SMUG,    "A new room! Fresh walls, same pawn. I redecorate by standing still while the world changes. Efficient.", u8"\u063a\u0631\u0641\u0629 \u062c\u062f\u064a\u062f\u0629! \u062c\u062f\u0631\u0627\u0646 \u062c\u062f\u064a\u062f\u0629\u060c \u0648\u0627\u0644\u0628\u064a\u062f\u0642 \u0646\u0641\u0633\u0647. \u0623\u0646\u0627 \u0623\u062c\u062f\u0651\u062f \u0627\u0644\u062f\u064a\u0643\u0648\u0631 \u0628\u0627\u0644\u0648\u0642\u0648\u0641 \u0633\u0627\u0643\u0646\u064b\u0627 \u0628\u064a\u0646\u0645\u0627 \u064a\u062a\u063a\u064a\u0631 \u0627\u0644\u0639\u0627\u0644\u0645. \u0643\u0641\u0627\u0621\u0629." },
    { "tut_hint",        MOOD_SMUG,    "Stuck? Press H and I'll whisper a suggestion. Well - the game will. I will take the credit.", u8"\u0639\u0627\u0644\u0642\u061f \u0627\u0636\u063a\u0637 H \u0648\u0633\u0623\u0647\u0645\u0633 \u0644\u0643 \u0628\u0627\u0642\u062a\u0631\u0627\u062d. \u062d\u0633\u0646\u064b\u0627\u060c \u0627\u0644\u0644\u0639\u0628\u0629 \u0647\u064a \u0627\u0644\u062a\u064a \u0633\u062a\u0647\u0645\u0633. \u0648\u0623\u0646\u0627 \u0622\u062e\u0630 \u0627\u0644\u0641\u0636\u0644." },
    { "tut_hint_done",   MOOD_SMUG,    "See? The game just said its best idea out loud. I knew it too. I was being polite.", u8"\u0623\u0631\u0623\u064a\u062a\u061f \u0627\u0644\u0644\u0639\u0628\u0629 \u0642\u0627\u0644\u062a \u0623\u0641\u0636\u0644 \u0641\u0643\u0631\u0629 \u0644\u062f\u064a\u0647\u0627 \u0628\u0635\u0648\u062a \u0639\u0627\u0644\u064d. \u0648\u0623\u0646\u0627 \u0643\u0646\u062a \u0623\u0639\u0631\u0641\u0647\u0627 \u0623\u064a\u0636\u064b\u0627. \u062a\u0631\u0643\u062a\u064f \u0644\u0647\u0627 \u0627\u0644\u0643\u0644\u0627\u0645\u060c \u0645\u0646 \u0628\u0627\u0628 \u0627\u0644\u0623\u062f\u0628." },
    { "tut_nudge_move",  MOOD_FLAT,    "No no, I am not the button for that. Move a piece. Any legal move. That is the whole assignment.", u8"\u0644\u0627\u060c \u0644\u0627\u060c \u0644\u0633\u062a \u0623\u0646\u0627 \u0627\u0644\u0632\u0631 \u0627\u0644\u0645\u062e\u0635\u0635 \u0644\u0630\u0644\u0643. \u062d\u0631\u0651\u0643 \u0642\u0637\u0639\u0629. \u0623\u064a \u062d\u0631\u0643\u0629 \u0642\u0627\u0646\u0648\u0646\u064a\u0629. \u0647\u0630\u0627 \u0647\u0648 \u0627\u0644\u0645\u0637\u0644\u0648\u0628 \u0643\u0644\u0647." },
    { "tut_nudge_unmute", MOOD_WOUNDED, "M. The letter M. It brings the music back. I am pointing at it. I have no fingers, but imagine.", u8"M. \u062d\u0631\u0641 \u0627\u0644\u0640 M. \u064a\u0639\u064a\u062f \u0627\u0644\u0645\u0648\u0633\u064a\u0642\u0649. \u0623\u0646\u0627 \u0623\u0634\u064a\u0631 \u0625\u0644\u064a\u0647. \u0644\u0627 \u0623\u0635\u0627\u0628\u0639 \u0644\u062f\u064a\u060c \u0644\u0643\u0646 \u062a\u062e\u064a\u0651\u0644." },
    { "tut_nudge_mute",  MOOD_WOUNDED, "M. The letter M. It brings the quiet back. Press it before I start enjoying this song.", u8"M. \u062d\u0631\u0641 \u0627\u0644\u0640 M. \u064a\u0639\u064a\u062f \u0627\u0644\u0647\u062f\u0648\u0621. \u0627\u0636\u063a\u0637\u0647 \u0642\u0628\u0644 \u0623\u0646 \u0623\u0628\u062f\u0623 \u0628\u0627\u0644\u0627\u0633\u062a\u0645\u062a\u0627\u0639 \u0628\u0647\u0630\u0647 \u0627\u0644\u0623\u063a\u0646\u064a\u0629." },
    { "tut_nudge_scene", MOOD_FLAT,    "B. The letter B. New room, remember? Press it and watch the walls change.", u8"B. \u062d\u0631\u0641 \u0627\u0644\u0640 B. \u063a\u0631\u0641\u0629 \u062c\u062f\u064a\u062f\u0629\u060c \u062a\u0630\u0643\u0651\u0631\u061f \u0627\u0636\u063a\u0637\u0647 \u0648\u0631\u0627\u0642\u0628 \u0627\u0644\u062c\u062f\u0631\u0627\u0646 \u062a\u062a\u063a\u064a\u0631." },
    { "tut_nudge_hint",  MOOD_SMUG,    "H. The letter H. The game thinks for you, once, for free. Press it.", u8"H. \u062d\u0631\u0641 \u0627\u0644\u0640 H. \u0627\u0644\u0644\u0639\u0628\u0629 \u062a\u0641\u0643\u0631 \u0646\u064a\u0627\u0628\u0629\u064b \u0639\u0646\u0643\u060c \u0645\u0631\u0629 \u0648\u0627\u062d\u062f\u0629\u060c \u0645\u062c\u0627\u0646\u064b\u0627. \u0627\u0636\u063a\u0637\u0647." },
    { "tut_promotion",   MOOD_SMUG,    "Your pawn reached the end! That's me, by the way. That's my whole dream. You can turn it into a queen. I would. Queens get to move anywhere. Show-offs.", u8"\u0648\u0635\u0644 \u0628\u064a\u062f\u0642\u0643 \u0625\u0644\u0649 \u0627\u0644\u0646\u0647\u0627\u064a\u0629! \u0647\u0630\u0627 \u0623\u0646\u0627\u060c \u0628\u0627\u0644\u0645\u0646\u0627\u0633\u0628\u0629. \u0647\u0630\u0627 \u062d\u0644\u0645\u064a \u0643\u0644\u0647. \u064a\u0645\u0643\u0646\u0643 \u062a\u062d\u0648\u064a\u0644\u0647 \u0625\u0644\u0649 \u0645\u0644\u0643\u0629. \u0648\u0623\u0646\u0627 \u0633\u0623\u0641\u0639\u0644. \u0627\u0644\u0645\u0644\u0643\u0627\u062a \u064a\u062a\u062d\u0631\u0643\u0646 \u0625\u0644\u0649 \u0623\u064a \u0645\u0643\u0627\u0646. \u0645\u0633\u062a\u0639\u0631\u0636\u0627\u062a." },
    { "tut_check",       MOOD_WOUNDED, "Check! That means the king is in danger. Not my king, obviously. I would never let that happen. I was... elsewhere.", u8"\u0643\u0634! \u0647\u0630\u0627 \u064a\u0639\u0646\u064a \u0623\u0646 \u0627\u0644\u0645\u0644\u0643 \u0641\u064a \u062e\u0637\u0631. \u0644\u064a\u0633 \u0645\u0644\u0643\u064a \u0628\u0627\u0644\u0637\u0628\u0639. \u0623\u0646\u0627 \u0644\u0627 \u0623\u0633\u0645\u062d \u0628\u062d\u062f\u0648\u062b \u0630\u0644\u0643 \u0623\u0628\u062f\u064b\u0627. \u0643\u0646\u062a... \u0641\u064a \u0645\u0643\u0627\u0646 \u0622\u062e\u0631." },
    { "tut_done",        MOOD_SMUG,    "And that's the tour. From now on, I stay quiet during your games - a professional, see? - but I'll be in the menus if you miss me. You will.", u8"\u0648\u0628\u0647\u0630\u0627 \u062a\u0646\u062a\u0647\u064a \u0627\u0644\u062c\u0648\u0644\u0629. \u0645\u0646 \u0627\u0644\u0622\u0646 \u0641\u0635\u0627\u0639\u062f\u064b\u0627 \u0633\u0623\u0628\u0642\u0649 \u0635\u0627\u0645\u062a\u064b\u0627 \u0623\u062b\u0646\u0627\u0621 \u0644\u0639\u0628\u0643\u060c \u0645\u062d\u062a\u0631\u0641\u060c \u0623\u0631\u0623\u064a\u062a\u061f \u0644\u0643\u0646\u0646\u064a \u0633\u0623\u0643\u0648\u0646 \u0641\u064a \u0627\u0644\u0642\u0648\u0627\u0626\u0645 \u0625\u0646 \u0627\u0641\u062a\u0642\u062f\u062a\u0646\u064a. \u0648\u0633\u062a\u0641\u0639\u0644." },
    { "guide_offer",     MOOD_SMUG,    "You found my page. Everything here changes how the game looks and sounds - including me. Want me to walk you through it?", u8"\u0648\u062c\u062f\u062a \u0635\u0641\u062d\u062a\u064a. \u0643\u0644 \u0634\u064a\u0621 \u0647\u0646\u0627 \u064a\u063a\u064a\u0651\u0631 \u0634\u0643\u0644 \u0627\u0644\u0644\u0639\u0628\u0629 \u0648\u0635\u0648\u062a\u0647\u0627\u060c \u0648\u0623\u0646\u0627 \u0645\u0646 \u0628\u064a\u0646\u0647\u0627. \u0623\u062a\u0631\u064a\u062f \u0623\u0646 \u0622\u062e\u0630\u0643 \u0641\u064a \u062c\u0648\u0644\u0629\u061f" },
    { "guide_later",     MOOD_FLAT,    "Fine. It starts from my row down there, whenever you want it. I will practise my pointing.", u8"\u062d\u0633\u0646\u064b\u0627. \u062a\u0628\u062f\u0623 \u0645\u0646 \u0633\u0637\u0631\u064a \u0647\u0646\u0627\u0643 \u0641\u064a \u0627\u0644\u0623\u0633\u0641\u0644\u060c \u0645\u062a\u0649 \u0645\u0627 \u0631\u063a\u0628\u062a. \u0648\u0633\u0623\u062a\u062f\u0631\u0628 \u0639\u0644\u0649 \u0627\u0644\u0625\u0634\u0627\u0631\u0629." },
    { "guide_uianim",    MOOD_SMUG,    "This one makes the menus glide and bounce a little. Turn it off and everything snaps. Efficient. Joyless. Like a knight's sense of humour.", u8"\u0647\u0630\u0627 \u064a\u062c\u0639\u0644 \u0627\u0644\u0642\u0648\u0627\u0626\u0645 \u062a\u0646\u0632\u0644\u0642 \u0648\u062a\u0631\u062a\u062f \u0642\u0644\u064a\u0644\u064b\u0627. \u0623\u0648\u0642\u0641\u0647 \u0641\u064a\u062a\u062d\u0631\u0643 \u0643\u0644 \u0634\u064a\u0621 \u0628\u062d\u062f\u0629. \u0643\u0641\u0627\u0621\u0629 \u0628\u0644\u0627 \u0628\u0647\u062c\u0629. \u0645\u062b\u0644 \u0631\u0648\u062d \u0627\u0644\u062f\u0639\u0627\u0628\u0629 \u0639\u0646\u062f \u0627\u0644\u062d\u0635\u0627\u0646." },
    { "guide_preset",    MOOD_FLAT,    "The big lever. One choice sets all nine graphics options below it at once. For people who want pretty without the homework.", u8"\u0627\u0644\u0631\u0627\u0641\u0639\u0629 \u0627\u0644\u0643\u0628\u064a\u0631\u0629. \u0627\u062e\u062a\u064a\u0627\u0631 \u0648\u0627\u062d\u062f \u064a\u0636\u0628\u0637 \u062e\u064a\u0627\u0631\u0627\u062a \u0627\u0644\u0631\u0633\u0648\u0645\u064a\u0627\u062a \u0627\u0644\u062a\u0633\u0639\u0629 \u0623\u0633\u0641\u0644\u0647 \u062f\u0641\u0639\u0629 \u0648\u0627\u062d\u062f\u0629. \u0644\u0645\u0646 \u064a\u0631\u064a\u062f \u0627\u0644\u062c\u0645\u0627\u0644 \u062f\u0648\u0646 \u0648\u0627\u062c\u0628 \u0645\u0646\u0632\u0644\u064a." },
    { "guide_quality",   MOOD_WOUNDED, "This decides how pretty I am. Lowest: I am a rumour of a pawn. Highest: you can count my regrets.", u8"\u0647\u0630\u0627 \u064a\u062d\u062f\u062f \u0645\u062f\u0649 \u0648\u0633\u0627\u0645\u062a\u064a. \u0639\u0646\u062f \u0623\u062f\u0646\u0649 \u0645\u0633\u062a\u0648\u0649: \u0623\u0646\u0627 \u0645\u062c\u0631\u062f \u0625\u0634\u0627\u0639\u0629 \u0639\u0646 \u0628\u064a\u062f\u0642. \u0639\u0646\u062f \u0623\u0639\u0644\u0649 \u0645\u0633\u062a\u0648\u0649: \u064a\u0645\u0643\u0646\u0643 \u0623\u0646 \u062a\u062d\u0635\u064a \u0643\u0644 \u0645\u0627 \u0646\u062f\u0645\u062a \u0639\u0644\u064a\u0647\u060c \u0648\u0627\u062d\u062f\u064b\u0627 \u0648\u0627\u062d\u062f\u064b\u0627." },
    { "guide_potato",    MOOD_WOUNDED, "Bold. I now have the detail of a potato.", u8"\u062c\u0631\u064a\u0621. \u0623\u0635\u0628\u062d\u062a\u064f \u0627\u0644\u0622\u0646 \u0628\u0645\u0633\u062a\u0648\u0649 \u062a\u0641\u0627\u0635\u064a\u0644 \u062d\u0628\u0629 \u0628\u0637\u0627\u0637\u0633." },
    { "guide_potato_chapter", MOOD_WOUNDED, "That was me. I did that. I am a potato now. Your turn - change it to anything. Even back. Especially back.", u8"\u0647\u0630\u0627 \u0643\u0646\u062a \u0623\u0646\u0627. \u0623\u0646\u0627 \u0645\u0646 \u0641\u0639\u0644 \u0630\u0644\u0643. \u0635\u0631\u062a\u064f \u062d\u0628\u0629 \u0628\u0637\u0627\u0637\u0633 \u0627\u0644\u0622\u0646. \u062f\u0648\u0631\u0643: \u063a\u064a\u0651\u0631\u0647\u0627 \u0625\u0644\u0649 \u0623\u064a \u0634\u064a\u0621. \u0628\u0644 \u0623\u0639\u062f\u0647\u0627 \u0643\u0645\u0627 \u0643\u0627\u0646\u062a. \u062e\u0627\u0635\u0629\u064b \u0623\u0639\u062f\u0647\u0627 \u0643\u0645\u0627 \u0643\u0627\u0646\u062a." },
    { "guide_looks",     MOOD_SMUG,    "Two wardrobes. Classic is my work suit. Rich is the same suit, but the light loves it more.", u8"\u062e\u0632\u0627\u0646\u062a\u0627 \u0645\u0644\u0627\u0628\u0633. Classic \u0628\u062f\u0644\u0629 \u0639\u0645\u0644\u064a. \u0648 Rich \u0627\u0644\u0628\u062f\u0644\u0629 \u0646\u0641\u0633\u0647\u0627\u060c \u0644\u0643\u0646 \u0627\u0644\u0636\u0648\u0621 \u064a\u062d\u0628\u0647\u0627 \u0623\u0643\u062b\u0631." },
    { "guide_offswitch", MOOD_WOUNDED, "And this... is the button that closes me. This one you do not need to press either. I am showing it to you because I trust you. That was not a guilt trip. It was a little bit a guilt trip.", u8"\u0648\u0647\u0630\u0627... \u0647\u0648 \u0627\u0644\u0632\u0631 \u0627\u0644\u0630\u064a \u064a\u063a\u0644\u0642\u0646\u064a. \u0648\u0647\u0630\u0627 \u0623\u064a\u0636\u064b\u0627 \u0644\u0627 \u062a\u062d\u062a\u0627\u062c \u0625\u0644\u0649 \u0636\u063a\u0637\u0647. \u0623\u0639\u0631\u0636\u0647 \u0639\u0644\u064a\u0643 \u0644\u0623\u0646\u0646\u064a \u0623\u062b\u0642 \u0628\u0643. \u0644\u0645 \u064a\u0643\u0646 \u0630\u0644\u0643 \u062a\u0623\u0646\u064a\u0628 \u0636\u0645\u064a\u0631. \u0643\u0627\u0646 \u0642\u0644\u064a\u0644\u064b\u0627 \u0645\u0646 \u062a\u0623\u0646\u064a\u0628 \u0627\u0644\u0636\u0645\u064a\u0631." },
    { "guide_locked_off", MOOD_WOUNDED, "Not while I am talking. That switch closes me, and I have not finished. It works again the moment I am done - press me, and we carry on.", u8"\u0644\u064a\u0633 \u0623\u062b\u0646\u0627\u0621 \u062d\u062f\u064a\u062b\u064a. \u0647\u0630\u0627 \u0627\u0644\u0645\u0641\u062a\u0627\u062d \u064a\u063a\u0644\u0642\u0646\u064a\u060c \u0648\u0644\u0645 \u0623\u0646\u062a\u0647\u0650 \u0628\u0639\u062f. \u0633\u064a\u0639\u0645\u0644 \u0645\u062c\u062f\u062f\u064b\u0627 \u0644\u062d\u0638\u0629 \u0623\u0646\u062a\u0647\u064a\u060c \u0627\u0636\u063a\u0637 \u0639\u0644\u064a\u0651 \u0648\u0646\u0643\u0645\u0644." },
    { "guide_locked_tour", MOOD_FLAT,   "Not yet. The tour waits until I finish - and I am not long. Press me, and we carry on.", u8"\u0644\u064a\u0633 \u0628\u0639\u062f. \u0627\u0644\u062c\u0648\u0644\u0629 \u062a\u0646\u062a\u0638\u0631 \u062d\u062a\u0649 \u0623\u0646\u062a\u0647\u064a\u060c \u0648\u0644\u0646 \u0623\u0637\u064a\u0644. \u0627\u0636\u063a\u0637 \u0639\u0644\u064a\u0651 \u0648\u0646\u0643\u0645\u0644." },
    { "guide_locked_end", MOOD_WOUNDED, "You cannot end me mid-sentence. I finish, and then the row is yours again. Press me, and we carry on.", u8"\u0644\u0627 \u064a\u0645\u0643\u0646\u0643 \u0625\u0646\u0647\u0627\u0626\u064a \u0641\u064a \u0645\u0646\u062a\u0635\u0641 \u0627\u0644\u062c\u0645\u0644\u0629. \u0623\u0646\u062a\u0647\u064a \u0623\u0646\u0627 \u0623\u0648\u0644\u064b\u0627\u060c \u062b\u0645 \u064a\u0639\u0648\u062f \u0627\u0644\u0633\u0637\u0631 \u0644\u0643. \u0627\u0636\u063a\u0637 \u0639\u0644\u064a\u0651 \u0648\u0646\u0643\u0645\u0644." },
    { "guide_locked_back", MOOD_FLAT,   "Leaving cuts me off mid-sentence. I finish first - it is not far now. Press me, and we carry on.", u8"\u0627\u0644\u0645\u063a\u0627\u062f\u0631\u0629 \u062a\u0642\u0637\u0639\u0646\u064a \u0641\u064a \u0645\u0646\u062a\u0635\u0641 \u0627\u0644\u062c\u0645\u0644\u0629. \u0623\u0646\u062a\u0647\u064a \u0623\u0648\u0644\u064b\u0627\u060c \u0644\u0645 \u064a\u062a\u0628\u0642\u064e\u0651 \u0627\u0644\u0643\u062b\u064a\u0631. \u0627\u0636\u063a\u0637 \u0639\u0644\u064a\u0651 \u0648\u0646\u0643\u0645\u0644." },
    { "walk_music",      MOOD_SMUG,    "Music volume. Five songs share this slider. Up, down, gone entirely - give it a nudge and hear what changes.", u8"\u0645\u0633\u062a\u0648\u0649 \u0635\u0648\u062a \u0627\u0644\u0645\u0648\u0633\u064a\u0642\u0649. \u062e\u0645\u0633 \u0623\u063a\u0627\u0646\u064d \u064a\u0636\u0628\u0637\u0647\u0627 \u0647\u0630\u0627 \u0627\u0644\u0645\u0624\u0634\u0631. \u0627\u0631\u0641\u0639 \u0645\u0633\u062a\u0648\u0649 \u0627\u0644\u0635\u0648\u062a\u060c \u0627\u062e\u0641\u0636\u0647\u060c \u0623\u0648 \u0627\u0643\u062a\u0645\u0647 \u062a\u0645\u0627\u0645\u064b\u0627\u060c \u062d\u0631\u0651\u0643\u0647 \u0642\u0644\u064a\u0644\u064b\u0627 \u0648\u0627\u0633\u0645\u0639 \u0645\u0627 \u064a\u062a\u063a\u064a\u0631." },
    { "walk_effects",    MOOD_FLAT,    "Effects volume. Every click and thud - and every blip I make. My whole voice is on this slider. No pressure.", u8"\u0645\u0633\u062a\u0648\u0649 \u0635\u0648\u062a \u0627\u0644\u0645\u0624\u062b\u0631\u0627\u062a. \u0643\u0644 \u0646\u0642\u0631\u0629 \u0648\u062e\u0628\u0637\u060c \u0648\u0643\u0644 \u0635\u0648\u062a \u0635\u063a\u064a\u0631 \u0623\u0635\u062f\u0631\u0647. \u0635\u0648\u062a\u064a \u0643\u0644\u0647 \u0639\u0644\u0649 \u0647\u0630\u0627 \u0627\u0644\u0645\u0624\u0634\u0631. \u062f\u0648\u0646 \u0623\u064a \u0636\u063a\u0637." },
    { "walk_camera",     MOOD_FLAT,    "Camera speed. How fast the view swings when you look around. Slow is a stroll. Fast is a merry-go-round. Try both.", u8"\u0633\u0631\u0639\u0629 \u0627\u0644\u0643\u0627\u0645\u064a\u0631\u0627. \u0645\u062f\u0649 \u0633\u0631\u0639\u0629 \u062a\u062d\u0631\u0643 \u0627\u0644\u0645\u0634\u0647\u062f \u0639\u0646\u062f\u0645\u0627 \u062a\u0646\u0638\u0631 \u062d\u0648\u0644\u0643. \u0627\u0644\u0628\u0637\u064a\u0626\u0629 \u0646\u0632\u0647\u0629. \u0648\u0627\u0644\u0633\u0631\u064a\u0639\u0629 \u062f\u0648\u0651\u0627\u0645\u0629. \u062c\u0631\u0651\u0628 \u0643\u0644\u064a\u0647\u0645\u0627." },
    { "walk_scene",      MOOD_FLAT,    "The room we stand in. There are four, and I live in all of them. This chooses which one. Change it - the walls are used to it.", u8"\u0627\u0644\u063a\u0631\u0641\u0629 \u0627\u0644\u062a\u064a \u0646\u0642\u0641 \u0641\u064a\u0647\u0627. \u0647\u0646\u0627\u0643 \u0623\u0631\u0628\u0639 \u063a\u0631\u0641\u060c \u0648\u0623\u0639\u064a\u0634 \u0641\u064a\u0647\u0627 \u062c\u0645\u064a\u0639\u064b\u0627. \u0647\u0630\u0627 \u064a\u062e\u062a\u0627\u0631 \u0623\u064a\u0647\u0627 \u062a\u0643\u0648\u0646. \u063a\u064a\u0651\u0631\u0647\u0627\u060c \u0627\u0644\u062c\u062f\u0631\u0627\u0646 \u0645\u0639\u062a\u0627\u062f\u0629." },
    { "walk_scene_again", MOOD_SMUG,   "This one you have already tried - you changed my room once, under orders, and survived. It still works. Again, if you like.", u8"\u0647\u0630\u0627 \u062c\u0631\u0651\u0628\u062a\u0647 \u0645\u0646 \u0642\u0628\u0644\u060c \u063a\u064a\u0651\u0631\u062a \u063a\u0631\u0641\u062a\u064a \u0645\u0631\u0629\u064b \u0628\u0623\u0645\u0631\u064d \u0645\u0646 \u0623\u062d\u062f\u0647\u0645 \u0648\u0646\u062c\u0648\u062a. \u0648\u0645\u0627 \u0632\u0627\u0644 \u064a\u0639\u0645\u0644. \u0645\u062c\u062f\u062f\u064b\u0627\u060c \u0625\u0646 \u0631\u063a\u0628\u062a." },
    { "walk_theme",      MOOD_FLAT,    "What the board wears. Different colours, different mood. The pieces never notice. I always notice. Try one on.", u8"\u0645\u0627 \u062a\u0631\u062a\u062f\u064a\u0647 \u0627\u0644\u0631\u0642\u0639\u0629. \u0623\u0644\u0648\u0627\u0646 \u0645\u062e\u062a\u0644\u0641\u0629 \u0648\u0645\u0632\u0627\u062c \u0645\u062e\u062a\u0644\u0641. \u0627\u0644\u0642\u0637\u0639 \u0644\u0627 \u062a\u0644\u0627\u062d\u0638 \u0623\u0628\u062f\u064b\u0627. \u0623\u0646\u0627 \u0623\u0644\u0627\u062d\u0638 \u062f\u0627\u0626\u0645\u064b\u0627. \u062c\u0631\u0651\u0628 \u0648\u0627\u062d\u062f\u064b\u0627." },
    { "walk_shadows_piece", MOOD_FLAT, "Piece shadows - mine and every piece's. Projected is honest. Blob is a puddle with confidence. Off is denial. Try them.", u8"\u0638\u0644\u0627\u0644 \u0627\u0644\u0642\u0637\u0639\u060c \u0638\u0644\u064a \u0648\u0638\u0644 \u0643\u0644 \u0642\u0637\u0639\u0629. Projected \u0635\u0627\u062f\u0642. \u0648 Blob \u0628\u0642\u0639\u0629 \u0648\u0627\u062b\u0642\u0629 \u0641\u064a \u0646\u0641\u0633\u0647\u0627. \u0648 Off \u0625\u0646\u0643\u0627\u0631. \u062c\u0631\u0651\u0628 \u0647\u0630\u0647 \u0627\u0644\u062e\u064a\u0627\u0631\u0627\u062a." },
    { "walk_shadows_scene", MOOD_FLAT, "Scene shadows. The room's own shadows - pillars, corners, atmosphere. On costs a little speed. Off costs a little soul.", u8"\u0638\u0644\u0627\u0644 \u0627\u0644\u0645\u0634\u0647\u062f. \u0638\u0644\u0627\u0644 \u0627\u0644\u063a\u0631\u0641\u0629 \u0630\u0627\u062a\u0647\u0627: \u0623\u0639\u0645\u062f\u0629 \u0648\u0623\u0631\u0643\u0627\u0646 \u0648\u0623\u062c\u0648\u0627\u0621. \u0627\u0644\u062a\u0634\u063a\u064a\u0644 \u064a\u0643\u0644\u0651\u0641 \u0642\u0644\u064a\u0644\u064b\u0627 \u0645\u0646 \u0627\u0644\u0633\u0631\u0639\u0629. \u0648\u0627\u0644\u0625\u064a\u0642\u0627\u0641 \u064a\u0643\u0644\u0651\u0641 \u0642\u0644\u064a\u0644\u064b\u0627 \u0645\u0646 \u0627\u0644\u0631\u0648\u062d." },
    { "walk_reset",      MOOD_WOUNDED, "The reset row. Two presses and I forget everything - the tour, this walk, you. No need to press it - press me instead, and we carry on.", u8"\u0633\u0637\u0631 \u0625\u0639\u0627\u062f\u0629 \u0627\u0644\u0636\u0628\u0637. \u0636\u063a\u0637\u062a\u0627\u0646 \u0648\u0623\u0646\u0633\u0649 \u0643\u0644 \u0634\u064a\u0621: \u0627\u0644\u062c\u0648\u0644\u0629\u060c \u0648\u0647\u0630\u0627 \u0627\u0644\u0645\u0634\u0648\u0627\u0631\u060c \u0648\u0623\u0646\u062a. \u0644\u0627 \u062d\u0627\u062c\u0629 \u0644\u0636\u063a\u0637\u0647\u060c \u0627\u0636\u063a\u0637 \u0639\u0644\u064a\u0651 \u0623\u0646\u0627 \u0648\u0646\u0643\u0645\u0644." },
    { "walk_reset_tried", MOOD_SMUG,   "Ha - nothing. That is the rule now: nothing that closes me works while I am mid-explanation. I finish first. Press me, and we carry on.", u8"\u0647\u0627\u060c \u0644\u0627 \u0634\u064a\u0621. \u0647\u0630\u0647 \u0647\u064a \u0627\u0644\u0642\u0627\u0639\u062f\u0629 \u0627\u0644\u0622\u0646: \u0644\u0627 \u0634\u064a\u0621 \u064a\u063a\u0644\u0642\u0646\u064a \u064a\u0639\u0645\u0644 \u0623\u062b\u0646\u0627\u0621 \u0634\u0631\u062d\u064a. \u0623\u0646\u062a\u0647\u064a \u0623\u0646\u0627 \u0623\u0648\u0644\u064b\u0627. \u0627\u0636\u063a\u0637 \u0639\u0644\u064a\u0651 \u0648\u0646\u0643\u0645\u0644." },
    { "walk_tour_row",   MOOD_FLAT,    "My other tour - the game one. First game, first move, the keys that matter. This row starts it, resumes it, ends it. You do not need to press this one either - we are doing the settings one. Stay with me.", u8"\u062c\u0648\u0644\u062a\u064a \u0627\u0644\u0623\u062e\u0631\u0649\u060c \u062c\u0648\u0644\u0629 \u0627\u0644\u0644\u0639\u0628\u0629. \u0623\u0648\u0644 \u0644\u0639\u0628\u0629\u060c \u0648\u0623\u0648\u0644 \u062d\u0631\u0643\u0629\u060c \u0648\u0627\u0644\u0645\u0641\u0627\u062a\u064a\u062d \u0627\u0644\u0645\u0647\u0645\u0629. \u0647\u0630\u0627 \u0627\u0644\u0633\u0637\u0631 \u064a\u0628\u062f\u0623\u0647\u0627 \u0648\u064a\u0633\u062a\u0623\u0646\u0641\u0647\u0627 \u0648\u064a\u0646\u0647\u064a\u0647\u0627. \u0648\u0647\u0630\u0627 \u0623\u064a\u0636\u064b\u0627 \u0644\u0627 \u062a\u062d\u062a\u0627\u062c \u0625\u0644\u0649 \u0636\u063a\u0637\u0647\u060c \u0641\u0646\u062d\u0646 \u0641\u064a \u062c\u0648\u0644\u0629 \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a. \u0627\u0628\u0642\u064e \u0645\u0639\u064a." },
    { "walk_guider_ask", MOOD_WOUNDED, "So here is my one request of the whole walk: do not press it. I have asked for nothing else. I am asking for this.", u8"\u0641\u0647\u0630\u0627 \u0637\u0644\u0628\u064a \u0627\u0644\u0648\u062d\u064a\u062f \u0641\u064a \u0627\u0644\u0645\u0634\u0648\u0627\u0631 \u0643\u0644\u0647: \u0644\u0627 \u062a\u0636\u063a\u0637\u0647. \u0644\u0645 \u0623\u0637\u0644\u0628 \u0634\u064a\u0626\u064b\u0627 \u0622\u062e\u0631. \u0623\u0637\u0644\u0628 \u0647\u0630\u0627." },
    { "walk_guider_back", MOOD_WOUNDED, "You pressed it. Everything went quiet, and then you brought me back. I am choosing to remember the second part.", u8"\u0636\u063a\u0637\u062a\u0647. \u0633\u0627\u062f \u0627\u0644\u0635\u0645\u062a \u0643\u0644 \u0634\u064a\u0621\u060c \u062b\u0645 \u0623\u0639\u062f\u062a\u0646\u064a. \u0627\u062e\u062a\u0631\u062a \u0623\u0646 \u0623\u062a\u0630\u0643\u0631 \u0627\u0644\u062c\u0632\u0621 \u0627\u0644\u062b\u0627\u0646\u064a." },
    // Step 3B (the owner's beat): the language stop's lines. The
    // ask and the nudge come in two variants - the one presented
    // names the OTHER language, chosen by the language standing
    // when the stop presents (PawnGuideStopLineId); each variant
    // carries both texts, and the fetch picks by the snapshot.
    { "walk_language_ask_ar",   MOOD_FLAT, "Last one of mine: the language I speak. This row flips it - go on, switch me to Arabic and let's hear how I sound.", u8"\u0622\u062e\u0631 \u0645\u0627 \u0639\u0646\u062f\u064a: \u0627\u0644\u0644\u063a\u0629 \u0627\u0644\u062a\u064a \u0623\u062a\u062d\u062f\u062b \u0628\u0647\u0627. \u0647\u0630\u0627 \u0627\u0644\u0633\u0637\u0631 \u064a\u0628\u062f\u0651\u0644\u0647\u0627\u060c \u0647\u064a\u0627\u060c \u062d\u0648\u0651\u0644\u0646\u064a \u0625\u0644\u0649 \u0627\u0644\u0639\u0631\u0628\u064a\u0629 \u0648\u0644\u0646\u0633\u0645\u0639 \u0643\u064a\u0641 \u0623\u0628\u062f\u0648 \u0628\u0647\u0627." },
    { "walk_language_ask_en",   MOOD_FLAT, "Last one of mine: the language I speak. This row flips it - go on, switch me to English and let's hear how I sound.", u8"\u0622\u062e\u0631 \u0645\u0627 \u0639\u0646\u062f\u064a: \u0627\u0644\u0644\u063a\u0629 \u0627\u0644\u062a\u064a \u0623\u062a\u062d\u062f\u062b \u0628\u0647\u0627. \u0647\u0630\u0627 \u0627\u0644\u0633\u0637\u0631 \u064a\u0628\u062f\u0651\u0644\u0647\u0627\u060c \u0647\u064a\u0627\u060c \u062d\u0648\u0651\u0644\u0646\u064a \u0625\u0644\u0649 \u0627\u0644\u0625\u0646\u062c\u0644\u064a\u0632\u064a\u0629 \u0648\u0644\u0646\u0633\u0645\u0639 \u0643\u064a\u0641 \u0623\u0628\u062f\u0648 \u0628\u0647\u0627." },
    { "walk_language_sample",   MOOD_FLAT, "And this is me in English. Read me slowly - if this feels comfortable, you can leave me this way for good.", u8"\u0648\u0647\u0630\u0627 \u0623\u0646\u0627 \u0628\u0627\u0644\u0639\u0631\u0628\u064a\u0629. \u0627\u0642\u0631\u0623 \u0639\u0644\u0649 \u0645\u0647\u0644\u0643\u060c \u0641\u0625\u0646 \u0628\u062f\u0627 \u0644\u0643 \u0647\u0630\u0627 \u0627\u0644\u0643\u0644\u0627\u0645 \u0648\u0627\u0636\u062d\u064b\u0627 \u0648\u0645\u0631\u064a\u062d\u064b\u0627\u060c \u064a\u0645\u0643\u0646\u0643 \u0623\u0646 \u062a\u062a\u0631\u0643\u0646\u064a \u0647\u0643\u0630\u0627 \u062f\u0627\u0626\u0645\u064b\u0627." },
    { "walk_language_return",   MOOD_FLAT, "And back to normal. That was just a test drive - the row stays yours whenever you want it.", u8"\u0648\u0639\u062f\u0646\u0627 \u0643\u0645\u0627 \u0643\u0646\u0627. \u0643\u0627\u0646\u062a \u062a\u0644\u0643 \u0645\u062c\u0631\u062f \u062a\u062c\u0631\u0628\u0629\u060c \u0648\u0627\u0644\u0633\u0637\u0631 \u064a\u0628\u0642\u0649 \u0644\u0643\u060c \u062a\u0628\u062f\u0651\u0644\u0647 \u0645\u062a\u0649 \u0645\u0627 \u0634\u0626\u062a." },
    { "walk_language_nudge_ar", MOOD_FLAT, "Still with me? The language row - give it a flip to Arabic. I want you to hear the other me.", u8"\u0645\u0627 \u0632\u0644\u062a \u0645\u0639\u064a\u061f \u0633\u0637\u0631 \u0627\u0644\u0644\u063a\u0629: \u0628\u062f\u0651\u0644\u0647 \u0625\u0644\u0649 \u0627\u0644\u0639\u0631\u0628\u064a\u0629. \u0623\u0631\u064a\u062f\u0643 \u0623\u0646 \u062a\u0633\u0645\u0639 \u0627\u0644\u0646\u0633\u062e\u0629 \u0627\u0644\u0623\u062e\u0631\u0649 \u0645\u0646\u064a." },
    { "walk_language_nudge_en", MOOD_FLAT, "Still with me? The language row - give it a flip to English. I want you to hear the other me.", u8"\u0645\u0627 \u0632\u0644\u062a \u0645\u0639\u064a\u061f \u0633\u0637\u0631 \u0627\u0644\u0644\u063a\u0629: \u0628\u062f\u0651\u0644\u0647 \u0625\u0644\u0649 \u0627\u0644\u0625\u0646\u062c\u0644\u064a\u0632\u064a\u0629. \u0623\u0631\u064a\u062f\u0643 \u0623\u0646 \u062a\u0633\u0645\u0639 \u0627\u0644\u0646\u0633\u062e\u0629 \u0627\u0644\u0623\u062e\u0631\u0649 \u0645\u0646\u064a." },
    // Arabic expansion Step 4 (brief §5): the language-switch
    // transition lines. lang_switch is ONE line spoken in the
    // TARGET language via PawnSpeakInLanguage - each text names
    // its own language, so the target snapshot selects the right
    // one. The English texts write the brief's em dashes as
    // " - ", the table's ASCII convention. Arabic copy is the
    // brief's §5 owner-veto draft, verbatim.
    { "lang_switch", MOOD_FLAT, "There we are. From now on, everything here speaks English - the menus, the buttons, and me. Welcome back.", u8"\u0647\u0627 \u0646\u062d\u0646 \u0630\u0627. \u0645\u0646 \u0627\u0644\u0622\u0646 \u0641\u0635\u0627\u0639\u062f\u064b\u0627\u060c \u0643\u0644 \u0634\u064a\u0621 \u0647\u0646\u0627 \u064a\u062a\u0643\u0644\u0645 \u0627\u0644\u0639\u0631\u0628\u064a\u0629 \u2014 \u0627\u0644\u0642\u0648\u0627\u0626\u0645\u060c \u0648\u0627\u0644\u0623\u0632\u0631\u0627\u0631\u060c \u0648\u0623\u0646\u0627. \u0623\u0647\u0644\u064b\u0627 \u0628\u0643 \u0645\u0646 \u062c\u062f\u064a\u062f." },
    { "lang_nowork", MOOD_FLAT, "Already my language. No work for me here - everything is already as you asked.", u8"\u0647\u0630\u0647 \u0644\u063a\u062a\u064a \u0623\u0635\u0644\u064b\u0627. \u0644\u0627 \u0639\u0645\u0644 \u0644\u064a \u0647\u0646\u0627\u060c \u0641\u0643\u0644 \u0634\u064a\u0621 \u0643\u0645\u0627 \u0637\u0644\u0628\u062a\u0647 \u0628\u0627\u0644\u0641\u0639\u0644." },
    { "lang_savefail", MOOD_FLAT, "Hmm - I tried, but the game could not save that change, so we stay as we were. Nothing is broken; it just did not take.", u8"\u062d\u0627\u0648\u0644\u062a\u060c \u0644\u0643\u0646 \u0627\u0644\u0644\u0639\u0628\u0629 \u0644\u0645 \u062a\u0633\u062a\u0637\u0639 \u062d\u0641\u0638 \u0647\u0630\u0627 \u0627\u0644\u062a\u063a\u064a\u064a\u0631\u060c \u0641\u0628\u0642\u064a\u0646\u0627 \u0643\u0645\u0627 \u0643\u0646\u0627. \u0644\u0645 \u064a\u062a\u0639\u0637\u0644 \u0634\u064a\u0621\u061b \u0627\u0644\u062a\u063a\u064a\u064a\u0631 \u0641\u0642\u0637 \u0644\u0645 \u064a\u062a\u0645." },
    { "guide_done",      MOOD_SMUG,    "And that is every setting worth a guided tour. The rest you can poke on your own time. You drive, I comment. It has always been the arrangement. Now it is official.", u8"\u0648\u0628\u0647\u0630\u0627 \u062a\u0646\u062a\u0647\u064a \u0643\u0644 \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a \u0627\u0644\u062a\u064a \u062a\u0633\u062a\u062d\u0642 \u062c\u0648\u0644\u0629. \u0623\u0645\u0627 \u0627\u0644\u0628\u0627\u0642\u064a \u0641\u064a\u0645\u0643\u0646\u0643 \u0627\u0633\u062a\u0643\u0634\u0627\u0641\u0647 \u0639\u0644\u0649 \u0631\u0627\u062d\u062a\u0643. \u0623\u0646\u062a \u062a\u0642\u0648\u062f\u060c \u0648\u0623\u0646\u0627 \u0623\u0639\u0644\u0651\u0642. \u0643\u0627\u0646 \u0647\u0630\u0627 \u0647\u0648 \u0627\u0644\u0627\u062a\u0641\u0627\u0642 \u062f\u0627\u0626\u0645\u064b\u0627. \u0648\u0627\u0644\u0622\u0646 \u0623\u0635\u0628\u062d \u0631\u0633\u0645\u064a\u064b\u0627." },
    { "guide_done_gfx",  MOOD_SMUG,    "And that is every pixel worth a guided tour. The rest you can poke on your own time. You drive, I comment. Same arrangement, glossier room.", u8"\u0648\u0628\u0647\u0630\u0627 \u0634\u0631\u062d\u0646\u0627 \u0643\u0644 \u0628\u0643\u0633\u0644 \u064a\u0633\u062a\u062d\u0642 \u062c\u0648\u0644\u0629. \u0648\u0627\u0644\u0628\u0627\u0642\u064a \u062c\u0631\u0651\u0628\u0647 \u0641\u064a \u0648\u0642\u062a\u0643. \u0623\u0646\u062a \u062a\u0642\u0648\u062f\u060c \u0648\u0623\u0646\u0627 \u0623\u0639\u0644\u0651\u0642. \u0627\u0644\u0627\u062a\u0641\u0627\u0642 \u0646\u0641\u0633\u0647\u060c \u0648\u063a\u0631\u0641\u0629 \u0623\u0643\u062b\u0631 \u0644\u0645\u0639\u0627\u0646\u064b\u0627." },
    { "guide_recommend_gfx", MOOD_SMUG, "That is this page done. The Graphics page has a tour of its own, if you ever fancy it - the big lever, the shadows, my two wardrobes. It starts from its own row over there. No rush. I will be here, being patient, professionally.", u8"\u0648\u0628\u0647\u0630\u0627 \u0627\u0646\u062a\u0647\u062a \u0647\u0630\u0647 \u0627\u0644\u0635\u0641\u062d\u0629. \u0635\u0641\u062d\u0629 \u0627\u0644\u0631\u0633\u0648\u0645\u064a\u0627\u062a \u0644\u0647\u0627 \u062c\u0648\u0644\u0629 \u062e\u0627\u0635\u0629 \u0628\u0647\u0627 \u0625\u0646 \u0631\u063a\u0628\u062a \u064a\u0648\u0645\u064b\u0627: \u0627\u0644\u0631\u0627\u0641\u0639\u0629 \u0627\u0644\u0643\u0628\u064a\u0631\u0629\u060c \u0648\u0627\u0644\u0638\u0644\u0627\u0644\u060c \u0648\u062e\u0632\u0627\u0646\u062a\u0627 \u0645\u0644\u0627\u0628\u0633\u064a. \u062a\u0628\u062f\u0623 \u0645\u0646 \u0633\u0637\u0631\u0647\u0627 \u0647\u0646\u0627\u0643. \u0644\u0627 \u0639\u062c\u0644\u0629. \u0633\u0623\u0643\u0648\u0646 \u0647\u0646\u0627\u060c \u0635\u0628\u0648\u0631\u064b\u0627\u060c \u0628\u0627\u062d\u062a\u0631\u0627\u0641\u064a\u0629." },
    { "guide_recommend_settings", MOOD_SMUG, "That is the graphics done. The Settings page has a tour of its own - the sounds, the room, and a few rows of mine I would rather not describe without blushing. It starts from my row over there. Whenever you like.", u8"\u0648\u0628\u0647\u0630\u0627 \u0627\u0646\u062a\u0647\u062a \u0627\u0644\u0631\u0633\u0648\u0645\u064a\u0627\u062a. \u0635\u0641\u062d\u0629 \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a \u0644\u0647\u0627 \u062c\u0648\u0644\u0629 \u062e\u0627\u0635\u0629 \u0628\u0647\u0627: \u0627\u0644\u0623\u0635\u0648\u0627\u062a\u060c \u0648\u0627\u0644\u063a\u0631\u0641\u0629\u060c \u0648\u0628\u0639\u0636 \u0627\u0644\u062e\u064a\u0627\u0631\u0627\u062a \u0627\u0644\u062e\u0627\u0635\u0629 \u0628\u064a \u0623\u0641\u0636\u0644 \u0623\u0644\u0627 \u0623\u0635\u0641\u0647\u0627 \u062f\u0648\u0646 \u0623\u0646 \u064a\u062d\u0645\u0631\u0651 \u0648\u062c\u0647\u064a. \u062a\u0628\u062f\u0623 \u0645\u0646 \u0633\u0637\u0631\u064a \u0647\u0646\u0627\u0643. \u0645\u062a\u0649 \u0645\u0627 \u0631\u063a\u0628\u062a." },
    { "joke_bubble",     MOOD_WOUNDED, "He spent three hours moving my speech bubble. Three. Hours. I could have learned to fly.", u8"\u0623\u0645\u0636\u0649 \u062b\u0644\u0627\u062b \u0633\u0627\u0639\u0627\u062a \u0641\u064a \u062a\u062d\u0631\u064a\u0643 \u0641\u0642\u0627\u0639\u0629 \u0643\u0644\u0627\u0645\u064a. \u062b\u0644\u0627\u062b. \u0633\u0627\u0639\u0627\u062a. \u0643\u0627\u0646 \u0628\u0625\u0645\u0643\u0627\u0646\u064a \u062a\u0639\u0644\u0651\u0645 \u0627\u0644\u0637\u064a\u0631\u0627\u0646." },
    { "joke_budget",     MOOD_FLAT,    "I was supposed to have a real voice. Then the developer saw the budget. The budget was zero. So: blips.", u8"\u0643\u0627\u0646 \u0645\u0646 \u0627\u0644\u0645\u0641\u062a\u0631\u0636 \u0623\u0646 \u0623\u0645\u0644\u0643 \u0635\u0648\u062a\u064b\u0627 \u062d\u0642\u064a\u0642\u064a\u064b\u0627. \u062b\u0645 \u0631\u0623\u0649 \u0627\u0644\u0645\u0637\u0648\u0651\u0631 \u0627\u0644\u0645\u064a\u0632\u0627\u0646\u064a\u0629. \u0648\u0643\u0627\u0646\u062a \u0627\u0644\u0645\u064a\u0632\u0627\u0646\u064a\u0629 \u0635\u0641\u0631\u064b\u0627. \u0641\u0623\u0635\u0628\u062d\u062a: \u0628\u064a\u0628." },
    { "joke_complaints", MOOD_WOUNDED, "The developer made the chess engine smarter than me on purpose. I filed a complaint. He is also the complaints department.", u8"\u062c\u0639\u0644 \u0627\u0644\u0645\u0637\u0648\u0651\u0631 \u0645\u062d\u0631\u0643 \u0627\u0644\u0634\u0637\u0631\u0646\u062c \u0623\u0630\u0643\u0649 \u0645\u0646\u064a \u0639\u0645\u062f\u064b\u0627. \u0642\u062f\u0651\u0645\u062a \u0634\u0643\u0648\u0649. \u0648\u0647\u0648 \u0623\u064a\u0636\u064b\u0627 \u0642\u0633\u0645 \u0627\u0644\u0634\u0643\u0627\u0648\u0649." },
    { "poke_1",          MOOD_WOUNDED, "Hey. Careful. I am fragile. I am also the guide. Show some respect.", u8"\u0645\u0647\u0644\u064b\u0627. \u0639\u0644\u0649 \u0631\u0633\u0644\u0643. \u0623\u0646\u0627 \u0647\u0634\u0651. \u0648\u0623\u0646\u0627 \u0627\u0644\u0645\u0631\u0634\u062f \u0623\u064a\u0636\u064b\u0627. \u0623\u0638\u0647\u0631 \u0628\u0639\u0636 \u0627\u0644\u0627\u062d\u062a\u0631\u0627\u0645." },
    { "poke_2",          MOOD_FLAT,    "Again? I am not a button. I am a personality.", u8"\u0645\u062c\u062f\u062f\u064b\u0627\u061f \u0644\u0633\u062a \u0632\u0631\u064b\u0627. \u0623\u0646\u0627 \u0634\u062e\u0635\u064a\u0629." },
    { "poke_3",          MOOD_SMUG,    "Okay, that's three. I am telling the king about this.", u8"\u062d\u0633\u0646\u064b\u0627\u060c \u0647\u0630\u0647 \u0647\u064a \u0627\u0644\u0645\u0631\u0629 \u0627\u0644\u062b\u0627\u0644\u062b\u0629. \u0633\u0623\u062e\u0628\u0631 \u0627\u0644\u0645\u0644\u0643 \u0628\u0647\u0630\u0627." },
    { "off_back",        MOOD_SMUG,    "I'm back! Did you miss me? Don't answer that. I already know.", u8"\u0639\u062f\u062a! \u0647\u0644 \u0627\u0641\u062a\u0642\u062f\u062a\u0646\u064a\u061f \u0644\u0627 \u062a\u062c\u0628. \u0623\u0639\u0631\u0641 \u0627\u0644\u0625\u062c\u0627\u0628\u0629." },
    { "menu_idle_long",  MOOD_FLAT,    "Take your time. I'm a pawn. Standing still is my entire profession.", u8"\u062e\u0630 \u0648\u0642\u062a\u0643. \u0623\u0646\u0627 \u0628\u064a\u062f\u0642. \u0627\u0644\u0648\u0642\u0648\u0641 \u0633\u0627\u0643\u0646\u064b\u0627 \u0647\u0648 \u0645\u0647\u0646\u062a\u064a \u0643\u0644\u0647\u0627." },
    { "menu_idle_long_2", MOOD_FLAT,   "Still here. Still a pawn. The profession has not changed.", u8"\u0645\u0627 \u0632\u0644\u062a \u0647\u0646\u0627. \u0648\u0645\u0627 \u0632\u0644\u062a \u0628\u064a\u062f\u0642\u064b\u0627. \u0644\u0645 \u062a\u062a\u063a\u064a\u0631 \u0627\u0644\u0645\u0647\u0646\u0629." },
    { "menu_idle_long_3", MOOD_FLAT,   "I have been practising standing still. I am ready for the championships.", u8"\u0643\u0646\u062a \u0623\u062a\u062f\u0631\u0628 \u0639\u0644\u0649 \u0627\u0644\u0648\u0642\u0648\u0641 \u0633\u0627\u0643\u0646\u064b\u0627. \u0623\u0646\u0627 \u0645\u0633\u062a\u0639\u062f \u0644\u0644\u0628\u0637\u0648\u0644\u0629." },
    // Phase 3, Stage 3: the menu reactions, the game-end lines,
    // the change reactions and the developer joke. This table is
    // the single text source for his dialogue; the Line Library
    // is its draft origin, not a verbatim copy of it - most lines
    // began there, some drifted in the shipping, and a few drifts
    // are kept deliberately. The lines marked owner-approved
    // verbatim (menu_idle_long's first-fire text, menu_music_switch
    // and end_resign_fast) are exact and do not change. The potato
    // reaction REUSES the guide's chapter line above (guide_potato
    // - now the one remaining shared ID); the off-switch reaction
    // has its own key (react_offswitch) below.
    { "menu_settings_fiddle", MOOD_FLAT,    "Stop changing the settings too much, you will crash the game.", u8"\u0643\u0641\u0651 \u0639\u0646 \u062a\u063a\u064a\u064a\u0631 \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a \u0643\u062b\u064a\u0631\u064b\u0627\u060c \u0641\u0642\u062f \u062a\u062a\u0633\u0628\u0628 \u0641\u064a \u062a\u0639\u0637\u0644 \u0627\u0644\u0644\u0639\u0628\u0629." },
    { "menu_settings_again",  MOOD_WOUNDED, "You again. The settings were fine. They were fine last time too.", u8"\u0623\u0646\u062a \u0645\u062c\u062f\u062f\u064b\u0627. \u0643\u0627\u0646\u062a \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a \u062c\u064a\u062f\u0629. \u0648\u0643\u0627\u0646\u062a \u062c\u064a\u062f\u0629 \u0641\u064a \u0627\u0644\u0645\u0631\u0629 \u0627\u0644\u0645\u0627\u0636\u064a\u0629 \u0623\u064a\u0636\u064b\u0627." },
    { "menu_music_switch",    MOOD_SMUG,    "We have five songs. You've heard all of them. Twice. I counted.", u8"\u0644\u062f\u064a\u0646\u0627 \u062e\u0645\u0633 \u0623\u063a\u0627\u0646\u064d. \u0648\u0642\u062f \u0633\u0645\u0639\u062a\u0647\u0627 \u062c\u0645\u064a\u0639\u064b\u0627. \u0645\u0631\u062a\u064a\u0646. \u0623\u0646\u0627 \u0639\u062f\u062f\u062a\u0647\u0627." },
    { "menu_music_loop",      MOOD_SMUG,    "Ah, this one again. My favourite. All five of them are my favourite. I can't choose. I am a pawn, not a critic.", u8"\u0622\u0647\u060c \u0647\u0630\u0647 \u0645\u062c\u062f\u062f\u064b\u0627. \u0627\u0644\u0645\u0641\u0636\u0644\u0629 \u0644\u062f\u064a. \u0627\u0644\u0623\u063a\u0627\u0646\u064a \u0627\u0644\u062e\u0645\u0633 \u0643\u0644\u0647\u0627 \u0645\u0641\u0636\u0644\u0629 \u0644\u062f\u064a. \u0644\u0627 \u0623\u0633\u062a\u0637\u064a\u0639 \u0627\u0644\u0627\u062e\u062a\u064a\u0627\u0631. \u0623\u0646\u0627 \u0628\u064a\u062f\u0642\u060c \u0644\u0633\u062a \u0646\u0627\u0642\u062f\u064b\u0627." },
    { "menu_return",          MOOD_SMUG,    "You're back! I kept your seat warm. By standing on it. It is a very small seat.", u8"\u0639\u062f\u062a! \u0623\u0628\u0642\u064a\u062a \u0645\u0642\u0639\u062f\u0643 \u062f\u0627\u0641\u0626\u064b\u0627. \u0628\u0627\u0644\u0648\u0642\u0648\u0641 \u0639\u0644\u064a\u0647. \u0625\u0646\u0647 \u0645\u0642\u0639\u062f \u0635\u063a\u064a\u0631 \u062c\u062f\u064b\u0627." },
    { "menu_quit_hover",      MOOD_WOUNDED, "Leaving already? Fine. I'll guard the board. Nothing can get past me. Except, historically, everything.", u8"\u0623\u0633\u062a\u063a\u0627\u062f\u0631 \u0628\u0647\u0630\u0647 \u0627\u0644\u0633\u0631\u0639\u0629\u061f \u062d\u0633\u0646\u064b\u0627. \u0633\u0623\u062d\u0631\u0633 \u0627\u0644\u0631\u0642\u0639\u0629. \u0644\u0627 \u0634\u064a\u0621 \u064a\u0633\u062a\u0637\u064a\u0639 \u062a\u062c\u0627\u0648\u0632\u064a. \u0628\u0627\u0633\u062a\u062b\u0646\u0627\u0621 \u0643\u0644 \u0634\u064a\u0621\u060c \u0644\u0648 \u0631\u0627\u062c\u0639\u0646\u0627 \u0627\u0644\u062a\u0627\u0631\u064a\u062e." },
    { "end_win",              MOOD_SMUG,    "You won. I take partial credit. I was here the whole time, being supportive. Silently. From the menu.", u8"\u0641\u0632\u062a. \u0622\u062e\u0630 \u062c\u0632\u0621\u064b\u0627 \u0645\u0646 \u0627\u0644\u0641\u0636\u0644. \u0643\u0646\u062a \u0647\u0646\u0627 \u0637\u0648\u0627\u0644 \u0627\u0644\u0648\u0642\u062a\u060c \u0623\u062f\u0639\u0645\u0643. \u0628\u0635\u0645\u062a. \u0645\u0646 \u0627\u0644\u0642\u0627\u0626\u0645\u0629." },
    { "end_win_2",            MOOD_SMUG,    "Another one. I keep a list of my contributions. It is a short list. It says 'morale'.", u8"\u0648\u0627\u062d\u062f\u0629 \u0623\u062e\u0631\u0649. \u0623\u062d\u062a\u0641\u0638 \u0628\u0642\u0627\u0626\u0645\u0629 \u0628\u0645\u0633\u0627\u0647\u0645\u0627\u062a\u064a. \u0625\u0646\u0647\u0627 \u0642\u0627\u0626\u0645\u0629 \u0642\u0635\u064a\u0631\u0629. \u0645\u0643\u062a\u0648\u0628 \u0641\u064a\u0647\u0627: \u0645\u0639\u0646\u0648\u064a\u0627\u062a." },
    { "end_lose",             MOOD_WOUNDED, "You lost. Shake it off. Even the king falls sometimes. Usually because nobody protected him. Not naming names.", u8"\u062e\u0633\u0631\u062a. \u062a\u062c\u0627\u0648\u0632 \u0627\u0644\u0623\u0645\u0631. \u062d\u062a\u0649 \u0627\u0644\u0645\u0644\u0643 \u064a\u0633\u0642\u0637 \u0623\u062d\u064a\u0627\u0646\u064b\u0627. \u0639\u0627\u062f\u0629\u064b \u0644\u0623\u0646 \u0623\u062d\u062f\u064b\u0627 \u0644\u0645 \u064a\u062d\u0645\u0647. \u062f\u0648\u0646 \u0630\u0643\u0631 \u0623\u0633\u0645\u0627\u0621." },
    { "end_lose_2",           MOOD_WOUNDED, "Again? The knights send their regards. I made that up. Blame them anyway.", u8"\u0645\u062c\u062f\u062f\u064b\u0627\u061f \u0627\u0644\u0623\u062d\u0635\u0646\u0629 \u062a\u0631\u0633\u0644 \u062a\u062d\u064a\u0627\u062a\u0647\u0627. \u0623\u0646\u0627 \u0627\u062e\u062a\u0631\u0639\u062a \u0647\u0630\u0627. \u0623\u0644\u0642\u0650 \u0627\u0644\u0644\u0648\u0645 \u0639\u0644\u064a\u0647\u0627 \u0639\u0644\u0649 \u0623\u064a \u062d\u0627\u0644." },
    { "end_draw",             MOOD_FLAT,    "A draw. Nobody won. Philosophically, that's the most chess outcome possible.", u8"\u062a\u0639\u0627\u062f\u0644. \u0644\u0645 \u064a\u0641\u0632 \u0623\u062d\u062f. \u0641\u0644\u0633\u0641\u064a\u064b\u0627\u060c \u0647\u0630\u0647 \u0623\u0643\u062b\u0631 \u0646\u062a\u064a\u062c\u0629 \u0634\u0637\u0631\u0646\u062c\u064a\u0629 \u0645\u0645\u0643\u0646\u0629." },
    { "end_resign_fast",      MOOD_SMUG,    "Bold. I usually get captured against my will, but sure, your way works too.", u8"\u062c\u0631\u064a\u0621. \u0639\u0627\u062f\u0629\u064b \u0645\u0627 \u064a\u062a\u0645 \u0623\u0633\u0631\u064a \u0631\u063a\u0645\u064b\u0627 \u0639\u0646\u064a\u060c \u0644\u0643\u0646 \u0644\u0627 \u0628\u0623\u0633\u060c \u0637\u0631\u064a\u0642\u062a\u0643 \u062a\u0646\u062c\u062d \u0623\u064a\u0636\u064b\u0627." },
    { "end_queen_lost",       MOOD_WOUNDED, "You lost the queen. She was the strongest piece we had and you let her go. I am saying nothing. I am saying it very loudly.", u8"\u062e\u0633\u0631\u062a \u0627\u0644\u0645\u0644\u0643\u0629. \u0643\u0627\u0646\u062a \u0623\u0642\u0648\u0649 \u0642\u0637\u0639\u0629 \u0644\u062f\u064a\u0646\u0627 \u0648\u0641\u0631\u0651\u0637\u062a \u0628\u0647\u0627. \u0623\u0646\u0627 \u0645\u0634 \u0647\u0642\u0648\u0644 \u062d\u0627\u062c\u0629. \u0648\u0647\u0642\u0648\u0644\u0647\u0627 \u0628\u0635\u0648\u062a \u0639\u0627\u0644\u064a \u062c\u062f\u064b\u0627." },
    { "dev_bugs_chapters",    MOOD_WOUNDED, "Somewhere there is a list of my bugs. It has chapters.", u8"\u0641\u064a \u0645\u0643\u0627\u0646 \u0645\u0627 \u062a\u0648\u062c\u062f \u0642\u0627\u0626\u0645\u0629 \u0628\u0623\u062e\u0637\u0627\u0626\u064a. \u0648\u0644\u0647\u0627 \u0641\u0635\u0648\u0644." },
    { "react_rich",           MOOD_SMUG,    "Oh, we are fancy now. Hold on, let me stand straighter.", u8"\u0623\u0648\u0647\u060c \u0623\u0635\u0628\u062d\u0646\u0627 \u0641\u062e\u0645\u064a\u0646 \u0627\u0644\u0622\u0646. \u0644\u062d\u0638\u0629\u060c \u062f\u0639\u0646\u064a \u0623\u0642\u0641 \u0628\u0627\u0633\u062a\u0642\u0627\u0645\u0629." },
    { "react_reset",          MOOD_WOUNDED, "That one makes me forget everything. The tour, the jokes, you. Especially you. No hard feelings. I will not remember having them.", u8"\u0647\u0630\u0627 \u064a\u062c\u0639\u0644\u0646\u064a \u0623\u0646\u0633\u0649 \u0643\u0644 \u0634\u064a\u0621: \u0627\u0644\u062c\u0648\u0644\u0629\u060c \u0648\u0627\u0644\u0646\u0643\u0627\u062a\u060c \u0648\u0623\u0646\u062a. \u062e\u0635\u0648\u0635\u064b\u0627 \u0623\u0646\u062a. \u0644\u0627 \u0636\u063a\u064a\u0646\u0629. \u0644\u0646 \u0623\u062a\u0630\u0643\u0631 \u062d\u062a\u0649 \u0623\u0646\u0646\u064a \u0634\u0639\u0631\u062a \u0628\u0647\u0627." },
    { "react_offswitch",      MOOD_WOUNDED, "You are looking at my off switch. I can see you looking. I am not nervous. Pawns do not sweat.", u8"\u0623\u0646\u062a \u062a\u0646\u0638\u0631 \u0625\u0644\u0649 \u0645\u0641\u062a\u0627\u062d \u0625\u064a\u0642\u0627\u0641\u064a. \u0623\u0631\u0627\u0643 \u062a\u0646\u0638\u0631. \u0644\u0633\u062a \u0645\u062a\u0648\u062a\u0631\u064b\u0627. \u0627\u0644\u0628\u064a\u0627\u062f\u0642 \u0644\u0627 \u062a\u0639\u0631\u0642." },
    { "crossroads_tour",      MOOD_SMUG,    "A scheduling problem. The tour is still running, and this page is guide country. Finish the tour first - or park it, and I guide you here?", u8"\u0645\u0634\u0643\u0644\u0629 \u0641\u064a \u062a\u0646\u0638\u064a\u0645 \u0627\u0644\u0645\u0648\u0627\u0639\u064a\u062f. \u0627\u0644\u062c\u0648\u0644\u0629 \u0645\u0627 \u062a\u0632\u0627\u0644 \u0645\u0633\u062a\u0645\u0631\u0629\u060c \u0648\u0647\u0630\u0647 \u0627\u0644\u0635\u0641\u062d\u0629 \u0645\u0646\u0637\u0642\u062a\u064a \u0623\u0646\u0627\u060c \u0623\u0631\u0636 \u0627\u0644\u0645\u0631\u0634\u062f\u064a\u0646. \u0646\u0646\u0647\u064a \u0627\u0644\u062c\u0648\u0644\u0629 \u0623\u0648\u0644\u064b\u0627\u060c \u0623\u0645 \u0646\u0631\u0643\u0646\u0647\u0627 \u0648\u0623\u0631\u0634\u062f\u0643 \u0647\u0646\u0627\u061f" },
    { "crossroads_stay",      MOOD_WOUNDED, "Good. Tour first. I respect a priority. Even one that is not me.", u8"\u062c\u064a\u062f. \u0627\u0644\u062c\u0648\u0644\u0629 \u0623\u0648\u0644\u064b\u0627. \u0623\u062d\u062a\u0631\u0645 \u0627\u0644\u0623\u0648\u0644\u0648\u064a\u0627\u062a\u060c \u062d\u062a\u0649 \u0644\u0648 \u0644\u0645 \u0623\u0643\u0646 \u0623\u0646\u0627 \u0627\u0644\u0623\u0648\u0644\u0648\u064a\u0629." },
    { "crossroads_to_guide_gfx",  MOOD_SMUG,    "Parked. The tour waits where it stands. This page has a guide of its own, and it starts here - first stop is the big lever. Stay put.", u8"\u0623\u064f\u0648\u0642\u0641\u062a \u0627\u0644\u062c\u0648\u0644\u0629 \u0645\u0624\u0642\u062a\u064b\u0627. \u0633\u062a\u0646\u062a\u0638\u0631 \u062d\u064a\u062b \u062a\u0648\u0642\u0641\u062a. \u0647\u0630\u0647 \u0627\u0644\u0635\u0641\u062d\u0629 \u0644\u0647\u0627 \u0645\u0631\u0634\u062f\u0647\u0627 \u0627\u0644\u062e\u0627\u0635\u060c \u0648\u064a\u0628\u062f\u0623 \u0645\u0646 \u0647\u0646\u0627: \u0623\u0648\u0644 \u0645\u062d\u0637\u0629 \u0647\u064a \u0627\u0644\u0631\u0627\u0641\u0639\u0629 \u0627\u0644\u0643\u0628\u064a\u0631\u0629. \u0627\u0628\u0642\u064e \u062d\u064a\u062b \u0623\u0646\u062a." },
    { "crossroads_to_guide_gfx_offer",  MOOD_SMUG,    "Parked. The tour waits where it stands. But no guiding yet - I have a question waiting for you on the Settings page. Answer it 'now' and my Settings tour begins; answer 'later' and this page's tour is yours to start, from its own row, right here.", u8"\u0623\u064f\u0648\u0642\u0641\u062a \u0627\u0644\u062c\u0648\u0644\u0629 \u0645\u0624\u0642\u062a\u064b\u0627. \u0633\u062a\u0646\u062a\u0638\u0631 \u062d\u064a\u062b \u062a\u0648\u0642\u0641\u062a. \u0644\u0643\u0646 \u0644\u0627 \u0625\u0631\u0634\u0627\u062f \u0628\u0639\u062f\u060c \u0641\u0644\u062f\u064a \u0633\u0624\u0627\u0644 \u064a\u0646\u062a\u0638\u0631\u0643 \u0641\u064a \u0635\u0641\u062d\u0629 \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a. \u0627\u062e\u062a\u0631 Now \u0648\u0633\u062a\u0628\u062f\u0623 \u062c\u0648\u0644\u0629 \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a \u0627\u0644\u062e\u0627\u0635\u0629 \u0628\u064a\u061b \u0627\u062e\u062a\u0631 Later \u0648\u0633\u062a\u0635\u0628\u062d \u062c\u0648\u0644\u0629 \u0647\u0630\u0647 \u0627\u0644\u0635\u0641\u062d\u0629 \u0644\u0643\u060c \u062a\u0628\u062f\u0623\u0647\u0627 \u0645\u0646 \u0633\u0637\u0631\u0647\u0627\u060c \u0645\u0646 \u0647\u0646\u0627 \u062a\u0645\u0627\u0645\u064b\u0627." },
    // (crossroads_to_guide is RETIRED with v1.98.4: under the
    // per-page crossroads (Separation §7.2) no path speaks it -
    // the Settings answer owes no acknowledgement, and the
    // Graphics answer speaks one of the two lines above.)
    { "tut_ended",            MOOD_WOUNDED, "Oh - ending it there? Fine. The tour lives in Settings, if you ever want it back. I will be here. Standing. It is a whole thing.", u8"\u0623\u0648\u0647\u060c \u0623\u062a\u0646\u0647\u064a\u0647\u0627 \u0647\u0646\u0627\u061f \u062d\u0633\u0646\u064b\u0627. \u0627\u0644\u062c\u0648\u0644\u0629 \u0645\u0648\u062c\u0648\u062f\u0629 \u0641\u064a \u0627\u0644\u0625\u0639\u062f\u0627\u062f\u0627\u062a \u0625\u0646 \u0623\u0631\u062f\u062a\u0647\u0627 \u064a\u0648\u0645\u064b\u0627. \u0648\u0633\u0623\u0643\u0648\u0646 \u0647\u0646\u0627. \u0648\u0627\u0642\u0641\u064b\u0627. \u0625\u0646\u0647\u0627 \u0642\u0635\u0629 \u0628\u062d\u062f \u0630\u0627\u062a\u0647\u0627." },
};
static const int kPawnLineCount = (int)(sizeof(kPawnLines) / sizeof(kPawnLines[0]));

static const PawnLineDef* PawnFindLine(const char* id) {
    if (!id) return nullptr;
    for (int i = 0; i < kPawnLineCount; i++)
        if (strcmp(kPawnLines[i].id, id) == 0) return &kPawnLines[i];
    return nullptr;
}
const char* PawnLineText(const char* id) {
    const PawnLineDef* d = PawnFindLine(id);
    return d ? d->text : nullptr;
}
// The language-aware fetch (Arabic chapter, Step 2): the text a
// line is spoken in. Arabic with a translation present returns
// it; anything else - English selected, or the translation not
// yet written - returns the English text, never a blank line.
static const char* PawnLineTextFor(const PawnLineDef* def, int lang) {
    if (!def) return nullptr;
    return (lang == 1 && def->ar) ? def->ar : def->text;
}
// The pipeline, exported for the UI's row draws (full-game
// Arabic, Step 1): ui.cpp shapes the strings it draws from the
// UI string table through this same function, so a menu row and
// a dialogue line can never render Arabic two different ways.
string PawnShapeVisualShared(const string& logical) { return PawnShapeVisual(logical); }

// The one place that decides which language NEW lines start in
// (§6A: a line already speaking keeps its own language to its
// end - the dialogue runtime snapshots this at speak time).
static int PawnEffectiveLang() {
    // The persisted selector is the only source (final
    // assembled-diff review: the Step 2 diagnostic override
    // that read STAUNTON_PAWN_LANG from the environment is
    // removed - a stray variable must never outvote the
    // player's own Settings choice).
    return g_Pawn.lang == 1 ? 1 : 0;
}
int PawnLineCount() { return kPawnLineCount; }
const char* PawnLineIdAt(int i) { return (i >= 0 && i < kPawnLineCount) ? kPawnLines[i].id : nullptr; }
const char* PawnLineArAt(int i) { return (i >= 0 && i < kPawnLineCount) ? kPawnLines[i].ar : nullptr; }

// Character counts and byte offsets go through the one UTF-8
// iterator, so measuring and drawing can never drift apart.
static int PawnCountChars(const char* text) {
    int n = 0;
    const char* p = text;
    while (*p) { NextChar(p); n++; }
    return n;
}
static int PawnByteLenForChars(const char* text, int chars) {
    const char* p = text;
    for (int i = 0; i < chars && *p; i++) NextChar(p);
    return (int)(p - text);
}

// ----------------------------- the blip voice -----------------------------
// Short procedural PCM: a sine with a per-mood pitch contour and
// a fast attack / decay envelope, at the effects pool's format
// (22050 Hz mono 16-bit). Pitch and cadence are tunables for the
// owner's ear (PawnSynthBlip's bases, PAWN_BLIP_EVERY above).
int PawnSynthBlip(int mood, int variant, short* out, int cap) {
    const int rate = 22050;
    float base = mood == MOOD_SMUG ? 640.0f : mood == MOOD_WOUNDED ? 500.0f : 660.0f;
    float sweep = mood == MOOD_SMUG ? 280.0f : mood == MOOD_WOUNDED ? -190.0f : -30.0f;
    int durMs = mood == MOOD_WOUNDED ? 85 : 65;
    int n = rate * durMs / 1000;
    if (!out || cap < n) return 0;
    float jit = 1.0f + ((variant * 37) % 5 - 2) * 0.02f; // deterministic per-blip variation, so a run of blips is not one stamped sound
    double phase = 0;
    for (int i = 0; i < n; i++) {
        float t = (float)i / (float)n;
        double freq = (double)((base + sweep * t) * jit);
        phase += 2.0 * 3.14159265358979 * freq / rate;
        float attack = t < 0.08f ? t / 0.08f : 1.0f;
        float env = attack * powf(1.0f - t, 1.6f);
        float s = (float)(sin(phase) + 0.3 * sin(2.0 * phase)) * env * 0.42f;
        int v = (int)(s * 32767.0f);
        if (v > 32767) v = 32767; else if (v < -32768) v = -32768;
        out[i] = (short)v;
    }
    return n;
}

// The generated-blip submission (audio.cpp's PlaySfxGenerated);
// a variable rather than a direct call so the suite can stand in
// a succeeding or refusing double on platforms where waveOut
// does not exist and the real submission is silence by contract.
static bool (*g_BlipSubmit)(const short*, unsigned long) = PlaySfxGenerated;

// Fire one blip. Returns its audible length in ms, or 0 when
// the submission failed and there was only silence.
static int PawnFireBlip(int mood, int variant) {
    static short buf[4096]; // synth scratch only - audio.cpp copies the samples into the voice's own buffer before returning, so the device never reads this
    int n = PawnSynthBlip(mood, variant, buf, 4096);
    if (n <= 0) return 0;
    if (!g_BlipSubmit(buf, (unsigned long)n)) return 0; // waveOut only; failure is silence
    // round to the nearest millisecond: plain truncation
    // systematically shortened every window (a 65 ms blip became
    // 64 ms), and the duck envelope is timed against this length
    return (n * 1000 + 11025) / 22050;
}

static void PawnDuckNoteBlip(int nowMs, int audibleMs); // ducking section, below: a successfully submitted blip is audible delivery, and delivery is what the duck follows
static void PawnArmLangDwell(int completionMs); // guide section, below: the language sample's reading pause arms at the moment the sample completes, anchored at the completion's own timestamp

// ----------------------------- dialogue runtime -----------------------------
// Priorities: a new line may replace an existing one - still
// delivering or completed and lingering - ONLY at strictly
// greater priority. An equal- or lower-priority arrival is
// discarded, never queued (the reaction budget's coalesce rule).
enum { PRIO_IDLE = 10, PRIO_POKE = 30, PRIO_OFFBACK = 50, PRIO_TOUR = 80, PRIO_ONBOARD = 100 }; // the tour sits above every ambient line and below onboarding: it never interrupts a question, and no poke or idle line interrupts it
struct PawnDialogue {
    bool active = false;
    const PawnLineDef* line = nullptr;
    const char* text = nullptr; // the line's text in the language it STARTED in (§6A snapshot: a mid-line language switch never re-voices the active line)
    int lang = 0;
    int startMs = 0;
    int totalChars = 0;
    int revealed = 0;
    bool complete = false;
    int priority = 0;
    int blipsFired = 0;
};
static PawnDialogue g_Dlg;
static int g_LastLineEndMs = -100000;
static int g_LastTickMs = 0;

// ------------------- language flip + exit note (redesign, 8 Dec) -------------------
// The owner's redesign of the Step 4 transition: a Language-row
// flip is a SETTING, not a speech act - it lands at the click
// through the checked, staged write (PawnLangFlip), Pawn present
// or not, and nothing anywhere pends on a line. What the voice
// owes for a flip is only a NOTE, delivered when the player
// leaves the Settings page: the record below tracks the visit
// (the language it opened with) and the single owed line - the
// switch announcement, snapshotting the exit language, or the
// save-failure explanation, which outranks it. The definitions
// live with the guide beat's flip hook below; the state sits
// here with the dialogue runtime it serves.
struct PawnLangNote {
    bool visitOpen = false; // the player stands on the Settings page
    int noteBase = 0;       // the baseline the announcement is measured against: the visit's opening language, moved silently by any flip that lands while he is absent - a change he could not hear never earns an announcement (D4: eligibility is judged at the flip's own moment, not at the exit's)
    bool noteOwed = false;  // the switch announcement is owed (derived at the visit's exit)
    int noteLang = 0;       // the announcement's snapshot: the language at exit
    bool failOwed = false;  // a flip's save failed this visit while he was present to explain it (or an earlier one not yet explained): the explanation is owed and outranks the announcement
};
static PawnLangNote g_LangNote;
static void PawnLangNoteClear() { g_LangNote.noteOwed = false; g_LangNote.failOwed = false; }

bool PawnSpeaking() { return g_Dlg.active && !g_Dlg.complete; }

static void PawnStopBlips() { StopSfxGenerated(); }

static void PawnDialogueStop() {
    if (g_Dlg.active) PawnStopBlips();
    g_Dlg = PawnDialogue();
}

// Start a line. With UI animations off the text is instant and
// the line gets at most one soft opening blip (no per-character
// burst); when that blip is actually submitted it is audible
// delivery, so it carries a short duck envelope of its own.
// Returns false when the line is missing or an existing line
// outranks it (see the priority rule above).
// langOverride >= 0 pins the line's language snapshot to that
// language instead of the committed one - the Step 4 transition
// line's mechanism (PawnSpeakInLanguage), and the ONLY override:
// the committed language itself never moves to fake a target.
static bool PawnSpeakAs(const char* id, int priority, int nowMs, int langOverride) {
    const PawnLineDef* def = PawnFindLine(id);
    if (!def) return false;
    if (g_Dlg.active && priority <= g_Dlg.priority) return false; // delivering or lingering: only a strictly higher priority replaces
    PawnDialogueStop();
    g_Dlg.active = true;
    g_Dlg.line = def;
    g_Dlg.lang = langOverride >= 0 ? (langOverride == 1 ? 1 : 0) : PawnEffectiveLang();
    g_Dlg.text = PawnLineTextFor(def, g_Dlg.lang);
    g_Dlg.startMs = nowMs;
    g_Dlg.priority = priority;
    g_Dlg.totalChars = PawnCountChars(g_Dlg.text);
    if (!settings.uianim) {
        g_Dlg.revealed = g_Dlg.totalChars;
        g_Dlg.complete = true;
        g_LastLineEndMs = nowMs;
        PawnArmLangDwell(nowMs); // a line born complete (animations off) arms the sample's pause at its birth
        int blipMs = PawnFireBlip(def->mood, 0);
        if (blipMs > 0) PawnDuckNoteBlip(nowMs, blipMs); // ducking follows audible delivery - a failed submission stays unducked
    }
    return true;
}

static bool PawnSpeak(const char* id, int priority, int nowMs) {
    return PawnSpeakAs(id, priority, nowMs, -1);
}

// Speak a line in an explicitly given language, whatever the
// committed language stands at - the exit note's announcement
// is delivered in the language the visit ENDED in, through this
// per-line override (the brief's PawnSpeakInLanguage(id,
// targetLang)); the priority is the caller's, as with PawnSpeak.
static bool PawnSpeakInLanguage(const char* id, int targetLang, int priority, int nowMs) {
    return PawnSpeakAs(id, priority, nowMs, targetLang);
}

// The two-click rule's first half: complete the line (delivery -
// and with it the duck - ends; the bubble itself may linger).
static void PawnCompleteLine(int nowMs) {
    if (!g_Dlg.active || g_Dlg.complete) return;
    g_Dlg.revealed = g_Dlg.totalChars;
    g_Dlg.complete = true;
    g_LastLineEndMs = nowMs;
    PawnArmLangDwell(nowMs); // click completion arms the sample's pause in the same instant - a fast second click finds it standing
    PawnStopBlips();
}

// The two-click rule's second half: dismiss the bubble.
static void PawnDismissLine(int nowMs) {
    if (!g_Dlg.active) return;
    PawnDialogueStop();
    g_LastLineEndMs = nowMs;
}

// Re-present a line whose delivery already COMPLETED as a static,
// finished bubble: full text, no typewriter, no blips, no duck.
// This is not a second delivery - it is the same finished line
// still awaiting its dismissal (the no-repeat rule: a completed
// line is never delivered twice for the same trigger).
static bool PawnReshowCompleted(const char* id, int priority, int nowMs) {
    const PawnLineDef* def = PawnFindLine(id);
    if (!def) return false;
    if (g_Dlg.active && priority <= g_Dlg.priority) return false;
    PawnDialogueStop();
    g_Dlg.active = true;
    g_Dlg.line = def;
    g_Dlg.lang = PawnEffectiveLang();
    g_Dlg.text = PawnLineTextFor(def, g_Dlg.lang);
    g_Dlg.startMs = nowMs;
    g_Dlg.priority = priority;
    g_Dlg.totalChars = PawnCountChars(g_Dlg.text);
    g_Dlg.revealed = g_Dlg.totalChars;
    g_Dlg.complete = true;
    PawnArmLangDwell(nowMs); // a re-presented sample keeps (or takes) its armed pause
    return true;
}

// ----------------------------- music ducking -----------------------------
// The envelope state. audio.cpp's MusicVolPacked multiplies the
// player's volume by PawnDuckGain(); the gain moves only here,
// driven by actual delivery (the typewriter running, or the
// instant-delivery opening blip's audible window), never by a
// lingering bubble. settings.musicVol is never written.
static float g_DuckGain = 1.0f;
static float g_DuckPushed = 1.0f; // the last gain the live volume path ACCEPTED
static int g_DuckPrevMs = -1;
static int g_DeliveryEndMs = -1;  // when delivery last ended; -1 while delivering or fully released
static int g_DuckRetryMs = 0;     // a refused application may be retried no sooner than this
static int g_BlipDuckStartMs = 0; // the instant-delivery blip's audible window (start)
static int g_BlipDuckUntilMs = -1; // ... and its end; -1 = no blip window

// The live-volume application the duck pushes through
// (audio.cpp's MusicApplyVolume); a variable so the suite can
// substitute a refusing double and prove the bookkeeping on
// platforms whose volume path cannot refuse.
static bool (*g_DuckApply)() = MusicApplyVolume;

float PawnDuckGain() { return g_DuckGain; }

// A successfully submitted instant-delivery blip opens its
// audible window: for its length, the duck treats the blip as
// delivery and reaches the same depth within the window.
static void PawnDuckNoteBlip(int nowMs, int audibleMs) {
    g_BlipDuckStartMs = nowMs;
    g_BlipDuckUntilMs = nowMs + audibleMs;
}

// Begin the release now (disable / reset / interrupt / menu
// exit): the gain still ramps back smoothly over the up-time.
static void PawnDuckForceRelease(int nowMs) {
    g_BlipDuckUntilMs = -1; // a forced release ends any blip window too: nothing is delivering any more
    if (g_DuckGain < 1.0f) g_DeliveryEndMs = nowMs - PAWN_DUCK_HOLD_MS;
}

// The blip window's gain as a pure function of elapsed time:
// 1 at the window's start, the depth at its end, linear between.
// Because it is computed from the clock rather than accumulated
// tick by tick, any frame cadence - the real ~16-17 ms loop,
// finer, or irregular - lands on the same gain at the same
// moment, and the descent reaches the depth inside the window.
static float PawnBlipDuckGainAt(int elapsedMs, int windowMs) {
    if (windowMs < 1) windowMs = 1;
    if (elapsedMs < 0) elapsedMs = 0;
    if (elapsedMs > windowMs) elapsedMs = windowMs;
    float frac = (float)elapsedMs / (float)windowMs;
    return 1.0f - (1.0f - PAWN_DUCK_DEPTH) * frac;
}

static void PawnDuckService(int nowMs) {
    if (g_DuckPrevMs < 0) { g_DuckPrevMs = nowMs; return; }
    int dt = nowMs - g_DuckPrevMs;
    g_DuckPrevMs = nowMs;
    if (dt < 0) dt = 0; else if (dt > 100) dt = 100; // a stalled tick must not teleport the envelope
    bool typing = g_Dlg.active && !g_Dlg.complete;
    bool blipWindow = g_BlipDuckUntilMs >= 0 && nowMs < g_BlipDuckUntilMs;
    if (g_BlipDuckUntilMs >= 0 && !blipWindow) {
        // the blip window has expired since the last tick: settle
        // the gain to the value the elapsed-time envelope had
        // actually reached at the window's end (the full depth -
        // the function is clamped there), so the release below
        // starts from the reached gain, and date the delivery's
        // end at the window's end, not at this late tick
        if (!typing) {
            float reached = PawnBlipDuckGainAt(nowMs - g_BlipDuckStartMs, g_BlipDuckUntilMs - g_BlipDuckStartMs);
            if (reached < g_DuckGain) g_DuckGain = reached;
            g_DeliveryEndMs = g_BlipDuckUntilMs;
        }
        g_BlipDuckUntilMs = -1; // the window is spent
    }
    bool delivering = typing || blipWindow;
    if (delivering) {
        g_DeliveryEndMs = -1;
        if (blipWindow && !typing) {
            // the blip's own envelope, from elapsed time (see
            // PawnBlipDuckGainAt): the gain follows the clock, so
            // the tick cadence cannot strand the descent partway
            float target = PawnBlipDuckGainAt(nowMs - g_BlipDuckStartMs, g_BlipDuckUntilMs - g_BlipDuckStartMs);
            if (target < g_DuckGain) g_DuckGain = target;
        } else {
            float step = (1.0f - PAWN_DUCK_DEPTH) * (float)dt / (float)PAWN_DUCK_DOWN_MS;
            g_DuckGain -= step;
            if (g_DuckGain < PAWN_DUCK_DEPTH) g_DuckGain = PAWN_DUCK_DEPTH;
        }
    } else if (g_DuckGain < 1.0f) {
        if (g_DeliveryEndMs < 0) g_DeliveryEndMs = nowMs;
        if (nowMs - g_DeliveryEndMs >= PAWN_DUCK_HOLD_MS) {
            float step = (1.0f - PAWN_DUCK_DEPTH) * (float)dt / (float)PAWN_DUCK_UP_MS;
            g_DuckGain += step;
            if (g_DuckGain > 1.0f) g_DuckGain = 1.0f;
        }
    }
    // push only what changed, and record only what the device
    // ACCEPTED: a refusal leaves the pushed gain where it was
    // and schedules a bounded retry instead of hammering the
    // device every frame or believing the gain was applied
    if (g_DuckGain != g_DuckPushed && nowMs >= g_DuckRetryMs) {
        if (g_DuckApply()) g_DuckPushed = g_DuckGain;
        else g_DuckRetryMs = nowMs + PAWN_DUCK_RETRY_MS;
    }
}

// ----------------------------- the reaction engine -----------------------------
// A line record: id, trigger, conditions (checked in the post),
// once/cooldown policy, priority, mood (in the line table), text
// key (the id itself). Events carry a source; Phase 1 sources are
// the player and the system. One line at a time: a reaction that
// cannot speak now is dropped, not queued.
enum PawnTrigger { TRIG_POKE = 1, TRIG_OFF_BACK = 2, TRIG_IDLE_LONG = 3 };
// the event sources (PAWN_SRC_*) are declared in Staunton.h -
// ui.cpp and engine.cpp tag their events with them too
struct PawnReactionDef { int trigger; const char* lineId; int priority; int cooldownMs; bool oncePerVisit; };
static const PawnReactionDef kReactions[] = {
    { TRIG_OFF_BACK,  "off_back",       PRIO_OFFBACK, 0,                    false },
};
static int g_LastReactionMs[4] = { -100000, -100000, -100000, -100000 }; // by trigger
static int g_ReactionVisit[4] = { -1, -1, -1, -1 };                     // visit of last firing (once-per-visit rules)
static int g_LastEventSource = PAWN_SRC_SYSTEM;                          // provenance of the most recent event (Phase 3 consumes)

static bool PawnPostReaction(int trigger, int source, int nowMs, int visit) {
    g_LastEventSource = source;
    const PawnReactionDef* def = nullptr;
    for (size_t i = 0; i < sizeof(kReactions) / sizeof(kReactions[0]); i++)
        if (kReactions[i].trigger == trigger) { def = &kReactions[i]; break; }
    if (!def) return false;
    if (def->oncePerVisit && g_ReactionVisit[trigger] == visit) return false;
    if (def->cooldownMs > 0 && nowMs - g_LastReactionMs[trigger] < def->cooldownMs) return false;
    if (!PawnSpeak(def->lineId, def->priority, nowMs)) return false;
    g_LastReactionMs[trigger] = nowMs;
    g_ReactionVisit[trigger] = visit;
    return true;
}

// ------------------- Stage 3: the ambient budget system -------------------
// Every Stage 3 AMBIENT reaction (the menu reactions and the
// fiddle pair) is governed by ONE system, and the vocabulary is
// exact: an event is OBSERVED when its condition becomes true
// (only while consent is accepted and he is enabled - §2 item 9);
// observing CONSUMES it (its budget is spent, once, at that
// moment, whatever happens next); the consumed events of a tick
// are then PROCESSED in the brief's fixed order - processing
// checks the ONE global 45 s cooldown, and a processing that the
// cooldown permits ADVANCES the global timestamp immediately,
// whether or not any line is then delivered; DELIVERY is
// attempted only into a free stage and is discarded, never
// queued, when the stage is busy, the result owns the visit, or
// the surface cannot hold him. A blocked event is spent, not
// deferred; a permitted-but-undelivered one has still advanced
// the timestamp. The §4 action/focus reactions are NOT ambient:
// they keep their own budgets and never touch this timestamp.
static const int PAWN_AMBIENT_COOLDOWN_MS = 45000; // the one global ambient cooldown (Stage 3 §2 item 1); the idle THRESHOLD below stays 45 s and is a different number that happens to match
static const int PAWN_QUIT_DWELL_MS = 6000;        // the Quit dwell before menu_quit_hover is observed (Stage 3, decision D4)
static const int PAWN_FIDDLE_THRESHOLD = 5;        // value-changing adjustments per family visit that observe the fiddle event (Stage 3, decision D1)
static int g_AmbientLastMs = -1000000;             // when the last ambient processing was permitted (any key); starts long ago
// Per-key visit budgets, consumed at observation: Main-visit keys
// store g_Visit, family-visit keys store g_FamilyVisit.
enum { AMBK_QUIT = 0, AMBK_IDLE = 1, AMBK_LOOP = 2 };
static int g_MainAmbientVisit[3] = { -1, -1, -1 };
enum { AMBF_FIDDLE = 0, AMBF_OFF = 1, AMBF_RESET = 2 }; // v1.98.2: only AMBF_FIDDLE is still consumed - the OFF/RESET keys are retired (their reactions are launch-lifetime one-shots now, g_OffReactSeen / g_ResetReactSeen - cleared by nothing in-session, a Guider Reset included); the keys and the array keep their shape for the runtime clear's sweep
static int g_FamilyAmbientVisit[3] = { -1, -1, -1 };
// Pending Main observations awaiting the tick's ordered ambient
// processing (latched at the arrival step, or by the music notes).
static bool g_PendReturn = false; // menu_return, latched at arrival step 2(b)
static bool g_PendJoke = false;   // dev_bugs_chapters, observed at arrival step 2(d); its BUGS_SPENT bit is NOT set here - §4.1's exception: this one node spends on delivery, not observation (see PawnAmbientProcess)
static bool g_PendSwitch = false; // the fifth-switch threshold event, observed at the switch's completion
static bool g_PendLoop = false;   // a loop rotation observed on Main; its visit budget is already spent
static int g_QuitSinceMs = -1;    // the current continuous Quit dwell began (Main only; -1 = not dwelling)
static int g_IdleLongDeliveries = 0; // §3.8: menu_idle_long-family lines actually PRESENTED this session - the idle rotation keys on deliveries, never on observations
// The game-end result's visit veto (§5.3 step 5): the visit a
// presented result owns admits no ambient delivery, though the
// events are still observed, consumed and cooldown-processed.
static int g_ResultVetoVisit = -1;
// The family reactions' presenting state (§9.6): identity by
// STATE, never by line ID - one reaction still reuses a guide
// chapter line ID (guide_potato, the one remaining shared ID
// since the off-switch reaction gained its own react_offswitch
// key), and no guide
// consumer may ever mistake one for a chapter. (The functions
// that run this state live with the family layout section,
// below; the state itself is declared here because the tick and
// the runtime clear consult it.)
struct PawnFamilyReactionState {
    bool active = false;
    const char* lineId = nullptr; // the line the state owns (a table pointer, compared by identity with the dialogue's)
    int homePage = 0;             // UI_SETTINGS or UI_GRAPHICS: the page of observation
};
static PawnFamilyReactionState g_FamReact;
// The Reset row's quick-confirmation window (its action lives
// with the Settings rows, far below): declared here because
// PawnTick polices the window's lifetime (v1.98.2 - the lapse
// and page discipline in PawnTick).
static int g_ResetConfirmUntilMs = 0;
// The fiddle counter and the again-chain carrier (decision D2:
// session-only, in-memory; a below-threshold visit breaks the
// chain, a period with no family visit does not).
static int g_FiddleCount = 0;          // value-changing adjustments in the current family visit
static int g_FiddleVisitSeen = 0;      // the family visit the counter belongs to
static bool g_FiddleThisQualified = false; // the current (or most recent) family visit reached the threshold
static bool g_FiddlePrevQualified = false; // the family visit before it did
// The §4 session budgets: once per session each.
static bool g_PotatoSeen = false;
static bool g_RichSeen = false;
// v1.98.2: the two focus reactions (the off switch, the Reset
// row) join the session budgets. They were once per family
// VISIT (the AMBF_OFF / AMBF_RESET keys below), so leaving the
// family and returning re-armed them and the same line greeted
// every return hover; the owner's rule is "only one time and
// thats it" - once per game launch. Runtime-only, in this
// pattern - with one deliberate difference from the pair
// above: their lifetime is the LAUNCH, so static
// initialization is their only clearing. NOTHING in-session
// clears them - no family re-entry, page hop or guide
// start/stop, and NOT a Guider Reset: PawnResetConsumeRun
// reaches PawnRuntimeClear, so a clear there would re-arm
// them mid-launch and break the rule (fix round 1, P1 -
// they stand outside PawnRuntimeClear on purpose). Never
// persisted: a saved flag would make them once-ever, which
// he does not want.
static bool g_OffReactSeen = false;
static bool g_ResetReactSeen = false;
// The music bookkeeping (§3): the session switch counter, its
// one-shot latch, and the heard-set. Bookkeeping advances even
// while he is off (§2 item 9); observation never does.
static int g_MusSwitchCount = 0;
static bool g_MusSwitchSpent = false;
// Batch 4B (D8): the heard-set capacity stays 16 - deliberately
// larger than today's track count, named and asserted so a
// future track table cannot silently outgrow it.
constexpr int PAWN_HEARD_CAPACITY = 16;
static_assert(PAWN_HEARD_CAPACITY >= MUSIC_TRACK_COUNT, "the heard-set must cover every music track");
static bool g_Heard[PAWN_HEARD_CAPACITY] = {}; // tracks are indices into audio.cpp's table
static bool g_HeardInit = false;
static void PawnHeardSeed() {
    for (int i = 0; i < PAWN_HEARD_CAPACITY; i++) g_Heard[i] = false;
    int t = MusicActiveTrack();
    if (t >= 0 && t < PAWN_HEARD_CAPACITY) g_Heard[t] = true; // the track playing when the set is created counts as heard
    g_HeardInit = true;
}
static void PawnHeardAdd(int track) { if (track >= 0 && track < PAWN_HEARD_CAPACITY) g_Heard[track] = true; }
// The ambient gate (§2 item 9): observation and budget
// consumption require consent accepted AND the Guider enabled.
static bool PawnAmbientGate() { return g_Pawn.consent == 1 && g_Pawn.enabled; }
// (PawnAmbientProcess itself lives just before PawnTick: it reads
// the flow/dialogue state, which is defined below.)

// ----------------------------- the first-launch flow -----------------------------
// greeting -> language -> opt-in -> the tour defer question, at
// the first safe Main-menu visit while consent is Unasked (the
// defer step also opens on its own for players who accepted
// before the question existed). The flow step is the source of
// truth; the dialogue is just its current line. Dismissing a
// step's line advances the narration steps; the language,
// opt-in and defer steps advance only on an explicit chip
// answer - dismissing a question's bubble is not an answer.
enum PawnFlowStep {
    FLOW_NONE = 0, FLOW_GREET, FLOW_LANGUAGE, FLOW_AFTER_PICK,
    FLOW_NAME_JOKE, FLOW_OPTIN, FLOW_YES, FLOW_NO,
    FLOW_DEFER, FLOW_DEFER_NOW, FLOW_DEFER_LATER // Phase 2: the tour defer question and its two answer narrations
};
static int g_Flow = FLOW_NONE;
static bool g_FlowLineUp = false;     // the step's line is (or was) on screen; its dismissal advances
static bool g_StepSpoken = false;     // the step's line has been presented
static bool g_StepInterrupted = false; // the step's line was cut MID-delivery by leaving the Main page
static bool g_StepWasComplete = false; // the step's line had COMPLETED delivery when the player left (no-repeat rule)

int PawnFlowStep() { return g_Flow; }

static const char* PawnFlowLineId(int step) {
    switch (step) {
        case FLOW_GREET: return "greet_first";
        case FLOW_LANGUAGE: return "greet_language";
        case FLOW_AFTER_PICK: return "greet_after_pick";
        case FLOW_NAME_JOKE: return "greet_name_joke";
        case FLOW_OPTIN: return "optin_ask";
        case FLOW_YES: return "optin_yes";
        case FLOW_NO: return "optin_no";
        case FLOW_DEFER: return "defer_ask";
        case FLOW_DEFER_NOW: return "defer_now";
        case FLOW_DEFER_LATER: return "defer_later";
    }
    return nullptr;
}

static void PawnFlowSetStep(int step) {
    g_Flow = step;
    g_StepSpoken = false;
    g_StepInterrupted = false;
    g_StepWasComplete = false;
    g_FlowLineUp = false;
}

static void PawnFlowService(int nowMs) {
    if (g_Flow == FLOW_NONE) return;
    if (g_Dlg.active) { g_FlowLineUp = true; return; }
    if (g_FlowLineUp) {
        // the step's line was dismissed: advance the narration
        // steps; the two choice steps wait for their chip
        g_FlowLineUp = false;
        g_StepWasComplete = false; // the dismissal consumes the completion too: the choice steps do not advance here, so a restored question left marked complete would resurrect itself on the next tick
        switch (g_Flow) {
            case FLOW_GREET: PawnFlowSetStep(FLOW_LANGUAGE); break;
            case FLOW_AFTER_PICK: PawnFlowSetStep(FLOW_NAME_JOKE); break;
            case FLOW_NAME_JOKE: PawnFlowSetStep(FLOW_OPTIN); break;
            case FLOW_YES: PawnFlowSetStep(FLOW_DEFER); break; // Phase 2: the tour question follows the welcome
            case FLOW_NO: PawnFlowSetStep(FLOW_NONE); break; // optin_no was the final word; presence ends with it
            case FLOW_DEFER_NOW: PawnFlowSetStep(FLOW_NONE); break; // the tour itself starts from here - its first beat is offered by the tour service once this line is gone
            case FLOW_DEFER_LATER: PawnFlowSetStep(FLOW_NONE); break;
            default: break; // FLOW_LANGUAGE / FLOW_OPTIN / FLOW_DEFER: no advance without an answer
        }
        return;
    }
    if (!g_Dlg.active && g_StepSpoken && g_StepWasComplete) {
        // the step's line completed delivery before the player
        // left the page: restore it as a finished bubble - the
        // same line, still awaiting its dismissal or its chip
        // answer - instead of delivering it a second time
        const char* id = PawnFlowLineId(g_Flow);
        if (id && PawnReshowCompleted(id, PRIO_ONBOARD, nowMs)) g_FlowLineUp = true; // on screen again: its dismissal advances, as before
        return;
    }
    if (!g_StepSpoken || g_StepInterrupted) {
        const char* id = PawnFlowLineId(g_Flow);
        if (id && PawnSpeak(id, PRIO_ONBOARD, nowMs)) {
            g_StepSpoken = true;
            g_StepInterrupted = false;
            g_FlowLineUp = true;
        } else {
            g_StepSpoken = true; // a missing line must never wedge onboarding (the suite asserts every line resolves)
        }
    }
}

static void PawnTourRuntimeReset(); // the tour's session runtime (defined with the tour below) - a fresh tour start clears it

// The chip answers. Both are checked state transitions through
// the save path: if the save fails, the in-memory change is
// rolled back and the flow does NOT advance - the chips stay up
// and the step is simply unanswered, so the player can answer
// again. (For the opt-in this matters most on No: Declined is
// permanent once recorded, so a failed save must never record
// it - the file on disk would still say Unasked and he would
// ask again next launch while this session believed otherwise.)
static void PawnAnswerLanguage(int chosen, int nowMs) {
    if (g_Flow != FLOW_LANGUAGE) return;
    int prevLang = g_Pawn.lang;
    g_Pawn.lang = chosen == 1 ? 1 : 0; // the chip's own language (Arabic chapter, Step 3: the selector is live)
    if (!SaveSettings()) { g_Pawn.lang = prevLang; return; }
    PawnDismissLine(nowMs);
    PawnFlowSetStep(FLOW_AFTER_PICK);
}
static void PawnAnswerOptIn(bool yes, int nowMs) {
    if (g_Flow != FLOW_OPTIN) return;
    int prevConsent = g_Pawn.consent;
    g_Pawn.consent = yes ? 1 : 2;
    if (!SaveSettings()) { g_Pawn.consent = prevConsent; return; }
    PawnDismissLine(nowMs);
    PawnFlowSetStep(yes ? FLOW_YES : FLOW_NO);
}
// The defer answers, same checked discipline - with the tour's
// crash-safety contract on Now: the FULL start record
// (defer answered, tour In progress, beat record at its start)
// is saved BEFORE defer_now is dismissed, so a close at any
// later moment - even mid-line - resumes at the tour's first
// beat rather than at a half-started tour. If the save fails,
// all three fields roll back and the question stays up.
static void PawnAnswerDefer(bool now, int nowMs) {
    if (g_Flow != FLOW_DEFER) return;
    if (now) {
        int prevDefer = g_Pawn.defer, prevTour = g_Pawn.tour, prevBeat = g_Pawn.beat;
        g_Pawn.defer = 1; g_Pawn.tour = 1; g_Pawn.beat = 0;
        if (!SaveSettings()) { g_Pawn.defer = prevDefer; g_Pawn.tour = prevTour; g_Pawn.beat = prevBeat; return; }
        PawnTourRuntimeReset();
        PawnDismissLine(nowMs);
        PawnFlowSetStep(FLOW_DEFER_NOW);
    } else {
        int prevDefer = g_Pawn.defer;
        g_Pawn.defer = 1;
        if (!SaveSettings()) { g_Pawn.defer = prevDefer; return; }
        PawnDismissLine(nowMs);
        PawnFlowSetStep(FLOW_DEFER_LATER);
    }
}

// ----------------------------- the tour (Phase 2) -----------------------------
// The guided tutorial. The persisted model: pawndefer records
// that the Now/Later question was answered; pawntour is Not
// started / In progress / Completed; pawnbeat packs the beat
// record - its low byte is the NEXT pending core beat (0 first
// game, 1 first move, 2 music toggle, 3 scene, 4 hint, 5 core
// complete) and its high bits are the one-shot flags below. The
// helpers here are the only readers/writers of the packed value.
//
// Beats complete on EVENTS, not on their lines: a beat's line is
// an offer the tour service makes in the right context, and it
// is re-offered in each new context until the event lands. The
// game reports events through the PawnNote* seam (Staunton.h)
// and stays ignorant of beats; everything tour-shaped is
// decided here. Save discipline follows one rule: anything the
// player can do again (start a game, move, toggle back, press
// B, display a hint) completes behind the checked save with a
// full rollback on failure, so a failed save never silently
// advances the record; one-way consumptions (a floating line
// firing, the resume debt) are recorded in memory at the same
// moment their save is attempted, so they can never double-fire
// within the session even if that save fails.
static const int PAWN_BEAT_CURSOR_MASK = 0x07; // §5.3.2 (v1.97.0): narrowed from 0xFF to free bit 3 - cursor values are 0-5 and every existing save carries bits 3-7 as zero, so existing records read identically
static const int PAWN_BEAT_FLAG_SUSPENDED = 1 << 3; // §5.3.2: the tour is SUSPENDED for the guide (the crossroads' "Guide me here") - the record stays In progress, its behaviour is parked; cleared only in the guide's completion and End-guide transactions
static const int PAWN_BEAT_FLAG_PROMO = 1 << 8;   // §4.2: the promotion line has been HEARD (set only at its presentation - or retired by the core-completion write when it was not owed); an owed-but-unpresented promotion lives in the runtime owed mask only, never here
static const int PAWN_BEAT_FLAG_CHECK = 1 << 9;   // §4.2: the check line has been HEARD (same discipline as PROMO)
static const int PAWN_BEAT_FLAG_RESUME = 1 << 10; // a wandered-off departure owes its tut_resume
static const int PAWN_BEAT_FLAG_DONE = 1 << 11;   // tut_done's presentation has begun - recorded before delivery, so a process that dies during it restores a finished bubble instead of delivering it twice
static const int PAWN_BEAT_FLAG_PAYOFF = 1 << 12;       // the accident's payoff line is owed - written in the same checked save as the beat's completion, so a restart cannot lose it
static const int PAWN_BEAT_FLAG_PAYOFF_REMUTE = 1 << 13; // the owed payoff is tut_remute (the accident unmuted the music); clear = tut_unmute (it muted)
static const int PAWN_BEAT_FLAG_PAYOFF_SEEN = 1 << 14;   // the payoff's presentation has begun - recorded before delivery, so a process that dies during it restores a finished bubble
static const int PAWN_BEAT_FLAG_NATURAL = 1 << 15;       // natural_ever (Phase 3): the tour was NATURALLY completed at least once - history, not current state; set only inside the completion transaction, cleared by neither Replay nor End, read only by the developer-joke gate

// ------------------------- the guide records (Phase 3; separated v1.98.4) -------------------------
// TWO packed records since the Separation round, one per guide,
// in the same packing style (Separation §6.1). Shared layout:
// bits 0-1 the guide's current state (0 Not started / 1 In
// progress / 2 Naturally Completed / 3 Ended), bits 2-5 the stop
// cursor (the NEXT pending stop), bit 10 the done-line
// presentation marker, bit 11 guide_natural_ever (the guide's
// sticky natural-completion HISTORY: set inside the completion
// transaction, cleared by Reset, never by Replay).
// pawnguide (the Settings guide) additionally carries: bits 6-7
// the SHARED offer resolution (0 unresolved / 1 Now / 2 Later /
// 3 suppressed - the one offer lives in this record, §5), bit 12
// joke_bubble's flag, bit 14 joke_complaints' flag, bit 15 the
// bug-chapters joke's consumed flag (storage only, §6.2). Its
// bits 8, 9, 13 are reserved-zero after the separation migration.
// pawnguidegfx (the Graphics guide) additionally carries: bit 8
// the quality accident HANDLED - performed, or forestalled by
// the player's own earlier change (bit 9 distinguishes them: it
// stands only when the accident actually performed), bit 9
// restoration owed, bit 13 joke_budget's flag. Its bits 6-7 and
// 12, 14, 15 are reserved-zero.
static const int PAWN_GUIDE_STATE_MASK = 0x3;
static const int PAWN_GUIDE_CURSOR_SHIFT = 2;
static const int PAWN_GUIDE_CURSOR_MASK = 0xF;
static const int PAWN_GUIDE_OFFER_SHIFT = 6;
static const int PAWN_GUIDE_OFFER_MASK = 0x3;
static const int PAWN_GUIDE_FLAG_ACCIDENT = 1 << 8;   // the Graphics record's (reserved-zero in the Settings record)
static const int PAWN_GUIDE_FLAG_OWED = 1 << 9;       // the Graphics record's (reserved-zero in the Settings record)
static const int PAWN_GUIDE_FLAG_DONE = 1 << 10;      // both records
static const int PAWN_GUIDE_FLAG_NATURAL = 1 << 11;   // both records
static const int PAWN_GUIDE_FLAG_JOKE_BUBBLE = 1 << 12;    // the Settings record's
static const int PAWN_GUIDE_FLAG_JOKE_BUDGET = 1 << 13;    // the Graphics record's (reserved-zero in the Settings record)
static const int PAWN_GUIDE_FLAG_JOKE_COMPLAINTS = 1 << 14; // the Settings record's
static const int PAWN_GUIDE_FLAG_BUGS_SPENT = 1 << 15;      // the Settings record's (storage only)

static bool PawnBeatFlag(int f) { return (g_Pawn.beat & f) != 0; }



// The record primitives, parameterised by record: the two guides
// share every rule that touches the packed shape, so the shape
// lives here once. clearAccident clears ACCIDENT | OWED | DONE -
// on the Settings record the first two are reserved-zero and
// never stand, so the one primitive serves both records exactly.
static void PawnGuideRecWrite(int& rec, int state, int cursor, bool clearAccident) {
    int g = rec;
    g = (g & ~PAWN_GUIDE_STATE_MASK) | (state & PAWN_GUIDE_STATE_MASK);
    g = (g & ~(PAWN_GUIDE_CURSOR_MASK << PAWN_GUIDE_CURSOR_SHIFT)) | ((cursor & PAWN_GUIDE_CURSOR_MASK) << PAWN_GUIDE_CURSOR_SHIFT);
    if (clearAccident) g &= ~(PAWN_GUIDE_FLAG_ACCIDENT | PAWN_GUIDE_FLAG_OWED | PAWN_GUIDE_FLAG_DONE);
    rec = g;
}
static int PawnGuideRecState(int rec) { return rec & PAWN_GUIDE_STATE_MASK; }
static int PawnGuideRecCursor(int rec) { return (rec >> PAWN_GUIDE_CURSOR_SHIFT) & PAWN_GUIDE_CURSOR_MASK; }

// The Settings guide's accessors keep their Phase 3 names - the
// tour, the reactions and the rows read the Settings guide
// through them, exactly as they read the unified guide before.
static void PawnGuideWrite(int state, int cursor, bool clearAccident) { PawnGuideRecWrite(g_Pawn.guide, state, cursor, clearAccident); }
static int PawnGuideState() { return PawnGuideRecState(g_Pawn.guide); }
static int PawnGuideCursor() { return PawnGuideRecCursor(g_Pawn.guide); }
static int PawnGuideOffer() { return (g_Pawn.guide >> PAWN_GUIDE_OFFER_SHIFT) & PAWN_GUIDE_OFFER_MASK; }
static void PawnGuideSetOffer(int v) { g_Pawn.guide = (g_Pawn.guide & ~(PAWN_GUIDE_OFFER_MASK << PAWN_GUIDE_OFFER_SHIFT)) | ((v & PAWN_GUIDE_OFFER_MASK) << PAWN_GUIDE_OFFER_SHIFT); }
// The Graphics guide's accessors, the mirror set.
static void PawnGuideGfxWrite(int state, int cursor, bool clearAccident) { PawnGuideRecWrite(g_Pawn.guidegfx, state, cursor, clearAccident); }
static int PawnGuideGfxState() { return PawnGuideRecState(g_Pawn.guidegfx); }
static int PawnGuideGfxCursor() { return PawnGuideRecCursor(g_Pawn.guidegfx); }
// D9 (Separation §6.4): the natural-history reader keeps its old
// meaning - the complete walk was naturally completed at least
// once - so it reads BOTH guides' NATURAL bits.
static bool PawnGuideNaturalEver() { return (g_Pawn.guide & PAWN_GUIDE_FLAG_NATURAL) != 0 && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_NATURAL) != 0; }

// ------------------- Separation §7.1: the parking owner -------------------
// The tour's SUSPENDED bit has exactly one guide that parked it,
// and only that guide's closing may release it. The owner lives
// in pawnbeat's free bits 4-5: 0 NONE (no owner - no suspension,
// or a foreign record), 1 SETTINGS, 2 GRAPHICS, 3 PENDING (the
// crossroads parked the tour and no guide has started yet).
// After load, the owner changes ONLY through Park (the
// crossroads' guide answer, with the SUSPENDED set), Bind (a
// PENDING owner rebinds at a guide's actual start, under the
// standing suspension), Release (a completion/End transaction
// clears SUSPENDED and resets the owner together) and the Reset
// full-state restore - and through no other write. The §8.4
// migration is schema translation at load, not a fifth operation.
static const int PAWN_BEAT_OWNER_SHIFT = 4;
static const int PAWN_BEAT_OWNER_MASK = 0x3;
enum { PAWN_OWNER_NONE = 0, PAWN_OWNER_SETTINGS = 1, PAWN_OWNER_GRAPHICS = 2, PAWN_OWNER_PENDING = 3 };
static int PawnBeatOwner() { return (g_Pawn.beat >> PAWN_BEAT_OWNER_SHIFT) & PAWN_BEAT_OWNER_MASK; }
static void PawnBeatSetOwner(int owner) { g_Pawn.beat = (g_Pawn.beat & ~(PAWN_BEAT_OWNER_MASK << PAWN_BEAT_OWNER_SHIFT)) | ((owner & PAWN_BEAT_OWNER_MASK) << PAWN_BEAT_OWNER_SHIFT); }
// Bind: a guide actually starting takes a PENDING parking over.
// Any other owner (SETTINGS / GRAPHICS / NONE) is untouched by a
// start - starting the non-parking guide changes nothing about
// the suspension (I1). Runtime mutation only; the caller folds
// it into the start's own checked transaction.
static void PawnGuideBindPending(int ownerOfGuide) {
    if (PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED) && PawnBeatOwner() == PAWN_OWNER_PENDING) PawnBeatSetOwner(ownerOfGuide);
}
// Release: the closing guide's half of its completion/End
// transaction. SUSPENDED clears - and the owner resets to NONE
// in the same write - ONLY when the stored owner is this guide,
// or under the NONE fallback (a foreign unbound suspension names
// no parking guide, so the first closing of either guide clears
// it). A non-matching closing leaves both bit-for-bit untouched.
// Runtime mutation only; the caller saves.
static void PawnGuideReleaseSuspension(int ownerOfGuide) {
    if (!PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED)) return;
    int owner = PawnBeatOwner();
    if (owner == ownerOfGuide || owner == PAWN_OWNER_NONE) {
        g_Pawn.beat &= ~PAWN_BEAT_FLAG_SUSPENDED;
        PawnBeatSetOwner(PAWN_OWNER_NONE);
    }
}

// Wave 2 (§9.5): the settings migration. The trigger is the
// loaded FILE's key set, never the record's values: a file
// lacking EITHER new key (pawncovered, guideacc) is an old-format
// or truncated file, and its guide record is judged by the old
// ten-chapter walk's meaning. A file carrying BOTH keys never
// migrates - a current-format file's cursor already speaks the
// new walk, and re-running the cases on it would misjudge honest
// mid-walk records. The migration is a pure function of the
// loaded record (the same input migrates identically every load:
// idempotent), writes nothing itself (the migrated state persists
// at the next ordinary save, under §9.5's named consequence), and
// never touches pawnbeat, pawntour or pawnstats.
static void PawnGuideMigrateLoaded() {
    bool newFormat = g_PawnSawCovered && g_PawnSawGuideacc;
    g_PawnSawCovered = false; g_PawnSawGuideacc = false; // consumed either way - the next load's parse starts clean
    if (newFormat) return;
    int state = PawnGuideState();
    int flags = g_Pawn.guide;
    if (state == 2 && (flags & PAWN_GUIDE_FLAG_NATURAL)) {
        // Case A (tested FIRST - it outranks Case B on overlap):
        // the one record the old build's completion wrote. The
        // walk is complete under both walks; only the cursor's
        // scale changed (10 -> 14). The accident flags clear
        // whatever the file carried; state, offer, the joke flags
        // and BUGS_SPENT carry over untouched.
        PawnGuideWrite(2, 14, true);
    } else if (state == 1 || (flags & (PAWN_GUIDE_FLAG_ACCIDENT | PAWN_GUIDE_FLAG_OWED | PAWN_GUIDE_FLAG_DONE))) {
        // Case B: any other record carrying guide progress (an
        // in-progress walk at any old cursor, or an accident /
        // closing flag standing) restarts the walk at stop 0 in
        // the fresh-start shape - the same shape the baseline's
        // own Start writes. The state stays 1 if it was 1, else
        // becomes 0; offer, joke flags, BUGS_SPENT and NATURAL
        // carry over verbatim.
        PawnGuideWrite(state == 1 ? 1 : 0, 0, true);
    }
    // Case C: no progress - the guide record stands as loaded;
    // only the schema normalizes (both fields 0, both keys
    // written at the next save).
    g_Pawn.covered = 0; // every case: the covered record starts empty - a value a one-key file carried is untrusted and discarded
    g_Pawn.guideacc = 0; // every case: no disposition exists until the new walk's own advance writes one
}

// v1.98.4 (Separation §8.3/§8.4): the separation migration. Runs
// on the legacy path only (PawnSettingsLoaded's precedence rule
// 2), after any Wave-2 migration has normalized the record to
// the unified format. A pure function of the loaded unified
// record; it writes nothing itself (the migrated state persists
// at the next ordinary save). The unified record splits by home
// page: Settings stops {0-5, 11-13} become S0-S8, Graphics stops
// {6-10} become G0-G4 - the covered split, the cursor mapping and
// the joke-flag transplants all follow that one split. (Step 3B
// later appended the language stop as S9, and the expansion's
// Step 3 permutation runs after this migration on the legacy
// path, re-mapping the Settings record into the new stop order.)
// It never
// touches pawntour or pawnstats, and touches pawnbeat ONLY for
// §8.4's parking-owner binding (owner bits, only when SUSPENDED
// stands).
static void PawnGuideSeparateLoaded() {
    int state = PawnGuideState();
    int cursor = PawnGuideCursor();
    int flags = g_Pawn.guide;
    int offer = PawnGuideOffer();
    bool natural = (flags & PAWN_GUIDE_FLAG_NATURAL) != 0;
    // Covered split (all cases): Settings takes unified bits
    // {0,1,2,3,4,5,11,12,13} -> positions {0..8}; Graphics takes
    // {6,7,8,9,10} -> {0..4}. The parse held the loaded value at
    // full unified width (0x3FFF) for exactly this read.
    int uni = g_Pawn.covered;
    int sCov = 0, gCov = 0;
    static const int kSCovFrom[9] = { 0, 1, 2, 3, 4, 5, 11, 12, 13 };
    for (int i = 0; i < 9; i++) if (uni & (1 << kSCovFrom[i])) sCov |= (1 << i);
    for (int i = 0; i < 5; i++) if (uni & (1 << (6 + i))) gCov |= (1 << i);
    // D6 (as amended): ACCIDENT is legitimate history at ANY
    // cursor and is preserved always; only the genuinely stale
    // residue normalizes - with the unified cursor BEYOND stop 7,
    // a standing OWED or a nonzero guideacc is residue stop 7's
    // completion should have cleared. At cursor 7 itself (M5)
    // nothing is normalized: the in-flight combination
    // transplants intact.
    int accident = flags & PAWN_GUIDE_FLAG_ACCIDENT;
    int owed = flags & PAWN_GUIDE_FLAG_OWED;
    if (cursor > 7) { owed = 0; g_Pawn.guideacc = 0; }
    // The state/cursor mapping (M1-M8). A guide that does not
    // receive the state takes state 0 with its mapped covered
    // standing as history.
    int sState = 0, sCursor = 0, gState = 0, gCursor = 0;
    bool sDone = false; // DONE transplants verbatim in the two cursor-14 closing shapes only (M7/M8) - the closing mark is its only honest writer
    if (state == 2) {
        // M1 - unified Completed: both guides Completed, cursors
        // past-end. (NATURAL lands per D7 below, never from the
        // state alone.)
        sState = 2; sCursor = 10; gState = 2; gCursor = 5; // Step 3B: the Settings past-end is 10 since S9 joined
    } else if (state == 1 && cursor == 14) {
        // M7 - the closing mark: the Settings guide receives the
        // closing state at ITS past-end cursor, DONE standing;
        // the Graphics guide takes state 0 with its mapped
        // covered, NOT Completed.
        sState = 1; sCursor = 10; sDone = (flags & PAWN_GUIDE_FLAG_DONE) != 0;
    } else if (state == 3 && cursor == 14) {
        // M8 - the closing mark, ended before completion: M7's
        // shape at state 3.
        sState = 3; sCursor = 10; sDone = (flags & PAWN_GUIDE_FLAG_DONE) != 0;
    } else if (cursor <= 5) {
        // M2 (state 1) / M6 (state 3): the pending stop is a
        // Settings stop - the Settings guide takes the state at
        // the same cursor.
        if (state == 1 || state == 3) { sState = state; sCursor = cursor; }
    } else if (cursor <= 10) {
        // M3/M5 (state 1) / M6 (state 3): a Graphics stop - the
        // Graphics guide takes the state at cursor - 6.
        if (state == 1 || state == 3) { gState = state; gCursor = cursor - 6; }
    } else {
        // M4 (state 1) / M6 (state 3): a Settings closing stop -
        // the Settings guide takes the state at cursor - 5.
        if (state == 1 || state == 3) { sState = state; sCursor = cursor - 5; }
    }
    // Assemble the two records. The offer stays in the Settings
    // record (its home, §5/§6.1); the Settings jokes and
    // BUGS_SPENT stay with it; the accident pair and the budget
    // joke move to the Graphics record with their bit numbers
    // kept (§6.1/§6.2). D7 (generalized): a standing legacy
    // NATURAL sets NATURAL on BOTH records, in every case.
    int sRec = (sState & PAWN_GUIDE_STATE_MASK) | ((sCursor & PAWN_GUIDE_CURSOR_MASK) << PAWN_GUIDE_CURSOR_SHIFT)
             | ((offer & PAWN_GUIDE_OFFER_MASK) << PAWN_GUIDE_OFFER_SHIFT)
             | (flags & (PAWN_GUIDE_FLAG_JOKE_BUBBLE | PAWN_GUIDE_FLAG_JOKE_COMPLAINTS | PAWN_GUIDE_FLAG_BUGS_SPENT))
             | (sDone ? PAWN_GUIDE_FLAG_DONE : 0)
             | (natural ? PAWN_GUIDE_FLAG_NATURAL : 0);
    int gRec = (gState & PAWN_GUIDE_STATE_MASK) | ((gCursor & PAWN_GUIDE_CURSOR_MASK) << PAWN_GUIDE_CURSOR_SHIFT)
             | accident | owed
             | (flags & PAWN_GUIDE_FLAG_JOKE_BUDGET)
             | (natural ? PAWN_GUIDE_FLAG_NATURAL : 0);
    g_Pawn.guide = sRec;
    g_Pawn.guidegfx = gRec;
    g_Pawn.covered = sCov;
    g_Pawn.coveredgfx = gCov;
    // §8.4's parking-owner binding: for EVERY SUSPENDED-standing
    // legacy record, by the unified record's state and offer.
    // State 1 binds the guide that receives the In-Progress
    // state; state 0 binds PENDING (the crossroads parked and
    // nothing started - at offer 0, 2 or 3 alike); state 0 at
    // offer 1 and states 2/3 are the named FOREIGN combinations
    // and bind NONE (§7.1's fallback governs them). A record with
    // SUSPENDED clear takes NONE trivially.
    if (PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED)) {
        int owner = PAWN_OWNER_NONE;
        if (state == 1) owner = (gState == 1) ? PAWN_OWNER_GRAPHICS : PAWN_OWNER_SETTINGS;
        else if (state == 0 && offer != 1) owner = PAWN_OWNER_PENDING;
        PawnBeatSetOwner(owner);
    } else {
        PawnBeatSetOwner(PAWN_OWNER_NONE);
    }
}

// Full-game Arabic expansion, Step 3 (brief D8): the stop-order
// permutation. Step 3 moved the Language row ahead of the Guider
// rows in Settings and the Settings guide's stops now follow the
// row order (brief S3), so the four back stops trade places:
//   old S6 (Reset, row 7)        -> new S8
//   old S7 (tour row, row 8)     -> new S9
//   old S8 (Guider switch, row 6)-> new S7
//   old S9 (Language, row 10)    -> new S6
// Stops S0-S5 (the player rows) keep their indices. EVERY
// pre-Step-3 record speaks the old order - a pawnfmt=2 file's
// own fields, and equally the record the legacy path's two
// migrations reconstruct - so this runs on both routes into the
// new schema (PawnSettingsLoaded), always before any stop index
// is interpreted, and exactly once per record (the next save
// writes pawnfmt=3). It translates the two places stop indices
// live: the Settings guide's covered bits, and the Settings
// guide's CURSOR (a mid-walk record resumes at the same stop it
// stopped at - the cursor is guide progress too, and D8's ruling
// is that no player's guide progress is lost). A cursor at the
// past-end (10) or beyond the table is not a stop and stands
// untouched. The Graphics guide's record and covered mask are
// NOT translated: its stops never moved. Nothing else in the
// pawn block carries a stop index, and nothing else is touched -
// the selected language (pawnlang) and every unrelated setting
// stand exactly as loaded. Like the migrations above, this is a
// pure function of the loaded record and writes nothing itself.
static void PawnGuidePermuteLoaded() {
    // The pawnfmt=2 source format is historical: exactly ten
    // source stops, whatever the current guide's count becomes.
    // Its permutation, source mask and source-cursor bound use
    // this fixed count, never PAWN_GUIDE_SETTINGS_STOPS - an old
    // past-end cursor (10) must stand untouched even if the
    // current guide one day grows past it.
    constexpr int PAWN_FMT2_SETTINGS_STOPS = 10;
    constexpr int PAWN_FMT2_SETTINGS_COVERED_MASK = (1 << PAWN_FMT2_SETTINGS_STOPS) - 1;
    static const int kNewStop[PAWN_FMT2_SETTINGS_STOPS] = { 0, 1, 2, 3, 4, 5, 8, 9, 7, 6 }; // indexed by the OLD stop: old 6->8, 7->9, 8->7, 9->6
    int old = g_Pawn.covered & PAWN_FMT2_SETTINGS_COVERED_MASK;
    int cov = 0;
    for (int i = 0; i < PAWN_FMT2_SETTINGS_STOPS; i++) if (old & (1 << i)) cov |= (1 << kNewStop[i]);
    g_Pawn.covered = cov;
    int cursor = PawnGuideCursor();
    if (cursor >= 0 && cursor < PAWN_FMT2_SETTINGS_STOPS) PawnGuideWrite(PawnGuideState(), kNewStop[cursor], false);
}
static bool PawnTourNaturalEver() { return (g_Pawn.beat & PAWN_BEAT_FLAG_NATURAL) != 0; }

// ------------------- Stage 3: the day stamp (pawnstats) -------------------
// g_Pawn.stats carries the last Main-presence day as a local
// YYYYMMDD integer (0 = never stamped). Day gaps are ORDINAL
// differences, never arithmetic on the packed integer: the
// days-from-civil conversion (Howard Hinnant's public-domain
// algorithm) makes month, year and leap boundaries exact.
static long PawnDaysFromCivil(int y, int m, int d) {
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = (long)y - era * 400;
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}
static int PawnStampOrdinal(int stamp) { // a YYYYMMDD stamp -> its day ordinal; a non-stamp reads as long ago
    if (stamp < 10000101 || stamp > 99991231) return -1000000;
    return (int)PawnDaysFromCivil(stamp / 10000, (stamp / 100) % 100, stamp % 100);
}
static int g_PawnTodayOverride = 0; // test seam: a YYYYMMDD standing in for today; 0 = the real local date
static int PawnTodayStamp() {
    if (g_PawnTodayOverride != 0) return g_PawnTodayOverride;
    time_t t0 = time(nullptr);
    struct tm tmv;
#ifdef _WIN32
    localtime_s(&tmv, &t0);
#else
    localtime_r(&t0, &tmv);
#endif
    return (tmv.tm_year + 1900) * 10000 + (tmv.tm_mon + 1) * 100 + tmv.tm_mday;
}

static int PawnBeatCursor() { return g_Pawn.beat & PAWN_BEAT_CURSOR_MASK; }

static const char* PawnBeatLineId(int cursor) {
    switch (cursor) {
        case 0: return "tut_start_game";
        case 1: return "tut_first_move";
        case 3: return "tut_scene_key";
        case 4: return "tut_hint";
    }
    return nullptr; // beat 2's line depends on the accident's direction; cursor 5 is tut_done, owned by the completion path
}

// ------------------- v1.98.4: the status mechanism (Separation §10) -------------------
// The status line stops being a string that sites write and
// forget (the old menuStatus global, whose reset-done string
// stood on every page indefinitely - the owner's re-play catch).
// It is a small mechanism with one invariant: NO STORED STATUS
// CAN OUTLIVE ITS MOMENT - a transient dies by the clock or by a
// page change; a condition lives exactly as long as its state
// lives, because it is never stored at all.
//
// (a) TRANSIENTS: every post goes through PawnStatusPost, which
// stamps the text with the current tick clock and the current
// page-visit generation. A transient expires 6000 ms after its
// post (D5 - a chosen readability interval; the longest transient
// in the census is 105 characters), centrally, in PawnTick. Any
// change of page identity DELETES the transient immediately and
// bumps the generation - page identity is the top-level ui value
// PLUS, inside UI_MENU, the menu sub-page (menuPage), so a Main
// <-> New Game change is a page change. The view helper honours
// only a transient stamped with the current generation, so a
// status cleared by leaving cannot reappear on return even if
// some path failed to delete it. A DEFERRED post (the music
// machinery's landing-time reports, audio.cpp) stamps at LANDING
// with the then-current generation - the generation rule retires
// posts made before a change, never posts that arrive after it.
// (b) CONDITIONS: two statuses state a standing condition and are
// never stored - the status-view helper derives them from live
// state: the reset-arm confirm (its window stands AND the
// current page is Settings) and the tour-paused note (selected
// by the §10.1b matrix below). A standing condition draws
// INSTEAD of any live transient (the transient's clock runs
// regardless); the reset-arm condition outranks the paused note.
// (c) DISMISS: several baseline clears fire on the SAME page, at
// the moment of a success - expiry and the page rule cannot
// reproduce them, so the mechanism carries the two explicit
// operations of §10.1c: an unconditional dismiss, and a
// dismiss-if-own (the baseline's exact-string own-note
// discipline).
// (d) THE SEAM IS TOTAL: no direct assignment to a status string
// remains outside this section, and no read outside the view
// helper - the build report proves both by grep sweep.
static const int PAWN_STATUS_TRANSIENT_MS = 6000; // D5
static PawnPostId g_StatusPostId = POST_NONE; // the live transient's identity (POST_NONE = none stored)
static PawnPostPayload g_StatusPayload;       // its typed payload (choice / again / page)
static int g_StatusPostMs = 0;       // the tick clock at its post
static int g_StatusPostGen = -1;     // the page-visit generation at its post
static int g_StatusGeneration = 0;   // bumped at every page-identity change
static int g_StatusPageUi = -1;      // the page identity the generation belongs to (ui ...)
static int g_StatusPageMenu = -1;    // ... plus menuPage inside UI_MENU (-1 elsewhere)

static int PawnStatusMenuPart() { return ui == UI_MENU ? (int)menuPage : -1; }

void PawnStatusPost(PawnPostId id, const PawnPostPayload& payload) {
    if (id == POST_NONE) return;
    // the DERIVED identities are never stored (spec §6.3, flag
    // F5): the view derives them from live state at read time, so
    // a post naming one is a caller bug - reject it outright
    // rather than plant a transient that would surface after the
    // condition itself has lapsed (Step 2 fix round).
    if (id == POST_COND_RESET_ARM || id == POST_COND_TOUR_PAUSED) return;
    g_StatusPostId = id; // a repost of the same identity is a fresh post: the stamp refreshes
    g_StatusPayload = payload;
    g_StatusPostMs = g_LastTickMs;
    g_StatusPostGen = g_StatusGeneration;
}
void PawnStatusDismiss() { g_StatusPostId = POST_NONE; }
void PawnStatusDismissIfPost(PawnPostId id, const PawnPostPayload& payload) {
    // the own-note discipline, by identity: only this site's own
    // note clears. The comparison reaches the transient store
    // ONLY - a derived condition (POST_COND_*) is never stored, so
    // naming one here can never retire the condition itself (spec
    // F6: the reset-arm site's state clear is what retires it).
    if (g_StatusPostId == id && g_StatusPayload == payload) g_StatusPostId = POST_NONE;
}
static PawnPostPayload ChoiceSaveFailedPayload(PawnChoiceId choice) {
    PawnPostPayload p; p.choice = choice; return p;
}

// The tour-paused condition's text (§10.1b's matrix, stated
// completely there - this selection implements it cell for
// cell): the condition is tour == 1 && (SUSPENDED || the
// Settings guide is In Progress || the Graphics guide is In
// Progress). Nine strings; the baseline paused string is retired
// - no cell selects it. Rows: owner SETTINGS + Settings running
// (rows 1-2) -> (i-S); owner SETTINGS + Settings not running
// (rows 3-4, foreign) -> (iv-S); owner GRAPHICS mirrors (rows
// 5-6 -> (i-G), rows 7-8 foreign -> (iv-G)); owner PENDING +
// nothing running splits on the offer (row 9 -> (iii-a), rows
// 10-11 -> (iii-b)); owner PENDING + a guide running (row 12,
// foreign) -> (iv-P); owner NONE + SUSPENDED + nothing running
// (row 13, foreign) -> (iv); owner NONE + a guide running -
// SUSPENDED standing (row 14, foreign) or clear (row 15, the
// residual wait) -> (ii). Carry item P2-3's helper half: with
// SUSPENDED clear the owner is read as NONE whatever bits stand
// (load normalizes them too), so the helper is total over any
// record that can load.
static int PawnStatusPausedCell() {
    if (g_Pawn.tour != 1) return -1;
    bool susp = PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED);
    bool sIP = PawnGuideState() == 1;
    bool gIP = PawnGuideGfxState() == 1;
    if (!susp && !sIP && !gIP) return -1; // row 16: the condition itself is false
    int owner = susp ? PawnBeatOwner() : PAWN_OWNER_NONE;
    if (owner == PAWN_OWNER_SETTINGS) return sIP ? 0   // (i-S) (v1.98.5: no "or end" - the cut-off lock took the guide rows' End away while a run stands; the text promises only what the player can do)
                                                  : 1; // (iv-S)
    if (owner == PAWN_OWNER_GRAPHICS) return gIP ? 2   // (i-G)
                                                  : 3; // (iv-G)
    if (owner == PAWN_OWNER_PENDING) {
        if (sIP || gIP) return 4; // (iv-P)
        return PawnGuideOffer() == 0 ? 5  // (iii-a)
                                     : 6; // (iii-b) - offer 1 lands here too (row 11): a resolved offer waits on the row start that Binds
    }
    // owner NONE: a guide running draws the residual (ii) -
    // SUSPENDED standing (row 14) or clear (row 15) alike; with
    // nothing running, SUSPENDED stands by elimination (the
    // condition check above), and the generic (iv) is its text
    // (row 13).
    if (sIP || gIP) return 7; // (ii)
    return 8; // (iv) (v1.98.5: no "or ended" - a running guide can no longer be ended, only finished)
}

// The one status-view helper: every reader - the five draw sites
// and DrawControls' plate geometry alike - goes through here, so
// layout and text can never disagree about whether a status
// stands.
const char* PawnStatusLogical() {
    // Batch 3A C11: logical-order form, so the shared status
    // draw can wrap on logical words and shape each line -
    // wrapping the shaped whole would reverse Arabic lines.
    static string logical;
    PawnPostId id = POST_NONE;
    PawnPostPayload p;
    if (g_ResetConfirmUntilMs != 0) id = POST_COND_RESET_ARM;
    else if (int cell = PawnStatusPausedCell(); cell >= 0) { id = POST_COND_TOUR_PAUSED; p.cell = cell; }
    else if (g_StatusPostId != POST_NONE && g_StatusPostGen == g_StatusGeneration) { id = g_StatusPostId; p = g_StatusPayload; }
    if (id == POST_NONE) { logical.clear(); return logical.c_str(); }
    logical = PawnPostDisplayIn(id, p, UiCommittedLang());
    return logical.c_str();
}
const char* PawnStatusView() {
    // the view renders the standing identity in the committed
    // language at read time (spec §6) and returns display-ready
    // text (shaped under Arabic): every reader draws it verbatim.
    static string disp;
    string logical = PawnStatusLogical();
    disp = UiCommittedLang() == 1 ? PawnShapeVisual(logical) : logical;
    return disp.c_str();
}

// The mechanism's tick half, in PawnTick - the exact home of the
// two per-string policing blocks it replaces: page-identity
// changes delete the transient and bump the generation; the
// 6000 ms expiry deletes it by the clock.
static void PawnStatusTick(int nowMs) {
    int mp = PawnStatusMenuPart();
    if (g_StatusPageUi != (int)ui || g_StatusPageMenu != mp) {
        g_StatusPageUi = (int)ui;
        g_StatusPageMenu = mp;
        g_StatusGeneration++;
        g_StatusPostId = POST_NONE; // a page change deletes the transient immediately - a deletion, not a hiding
    }
    if (g_StatusPostId != POST_NONE && nowMs - g_StatusPostMs >= PAWN_STATUS_TRANSIENT_MS) g_StatusPostId = POST_NONE;
}

// ------------------- the language flip + exit note (redesign, 8 Dec) -------------------
// The definitions behind the state block at the dialogue
// runtime. The Settings Language row calls PawnLangFlip;
// PawnTick calls the visit edges and the note service.
static void PawnGuideLanguageFlipped(int prevLang, int newLang); // the guide beat's flip hook (defined with the guide, below)
// (PawnPresent needs no forward declaration - Staunton.h declares it.)

// THE flip: a checked, STAGED transaction that lands at the
// click, in the same instant, whatever the stage holds and
// whether he can speak or not. The candidate language is
// serialized through g_PawnLangStage while the committed field
// still holds the old value; the field is assigned only after
// the write succeeds. On failure nothing has moved: the row
// stands at the old language, the section-10 status note posts
// at once (the feedback this flip always gave), and the spoken
// explanation is owed to the exit slot (D3).
static void PawnLangFlip(int target, int nowMs) {
    target = target == 1 ? 1 : 0;
    if (target == g_Pawn.lang) return; // no work: the binary row cannot ask for this, and nothing is owed for it
    int prev = g_Pawn.lang;
    int prevHome = g_Pawn.langHome;
    // Batch 2A M9: sample flip records home in SAME checked save; flip home
    // or any explicit flip outside the language stop clears/supersedes it.
    bool atLangStop = (g_Pawn.consent==1 && g_Pawn.enabled && PawnGuideState()==1 && PawnGuideCursor()==PAWN_STOP_S_LANGUAGE);
    int home = prevHome>=0 ? prevHome : (prev<0?0:prev);
    g_Pawn.langHome = (atLangStop && target!=home) ? home : -1;
    g_PawnLangStage = target;
    bool ok = SaveSettings();
    g_PawnLangStage = -2;
    if (!ok) g_Pawn.langHome = prevHome;
    if (!ok) {
        PawnStatusPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_LANGUAGE));
        if (PawnPresent()) g_LangNote.failOwed = true; // set at the failure, never displaced by an announcement - and only when he was there for it: a failure he could not speak of earns no explanation later (D4)
        return;
    }
    g_Pawn.lang = target;
    if (!PawnPresent() && g_LangNote.visitOpen) g_LangNote.noteBase = target; // a silent flip is absorbed into the baseline: his return before the exit cannot make it announcement-worthy (D4)
    PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_LANGUAGE)); // a success clears this choice's own earlier failure note, never an unrelated one (section-10 semantics)
    PawnGuideLanguageFlipped(prev, target); // the guide beat hears the flip exactly as it always did (Step 3B)
    (void)nowMs; // the flip itself is timeless; the parameter keeps the row's call shape beside the other row actions
}

// The visit edges, observed in PawnTick: entering the Settings
// page opens a visit (and supersedes an announcement still
// unspoken - the player is back where flips happen, and THIS
// visit's exit will derive the note afresh); leaving it derives
// the announcement from the visit's net change over the flips
// he was present for (the noteBase accounting), when a failure
// does not already own the slot.
static void PawnLangVisitEdges(int ui) {
    if (ui == UI_SETTINGS && !g_LangNote.visitOpen) {
        g_LangNote.visitOpen = true;
        g_LangNote.noteBase = g_Pawn.lang;
        g_LangNote.noteOwed = false;
    } else if (ui != UI_SETTINGS && g_LangNote.visitOpen) {
        g_LangNote.visitOpen = false;
        if (!g_LangNote.failOwed && PawnPresent() && g_Pawn.lang != g_LangNote.noteBase) {
            g_LangNote.noteOwed = true;
            g_LangNote.noteLang = g_Pawn.lang;
        }
    }
}

// The tick half: deliver the owed note once the player is off
// the Settings page. The note is a menu courtesy - it waits for
// a free stage like any line (a lingering bubble delays it, and
// the player's click frees the stage), it dies when he is
// switched off or a game begins, and the failure explanation
// always precedes an announcement.
static void PawnLangNoteService(int nowMs) {
    if (g_LangNote.visitOpen) return; // notes play only after he leaves Settings
    if (!g_LangNote.noteOwed && !g_LangNote.failOwed) return;
    if (!PawnPresent() || ui == UI_GAME) { PawnLangNoteClear(); return; }
    if (g_Dlg.active) return; // the stage is someone's: retry next tick
    if (g_LangNote.failOwed) {
        // the explanation snapshots the standing language at
        // delivery - the old one, since the flip rolled back
        if (PawnSpeak("lang_savefail", PRIO_TOUR, nowMs)) g_LangNote.failOwed = false;
    } else if (g_LangNote.noteOwed) {
        if (PawnSpeakInLanguage("lang_switch", g_LangNote.noteLang, PRIO_TOUR, nowMs)) g_LangNote.noteOwed = false;
    }
}

// session runtime - never persisted directly; the persisted
// facts (defer/tour/beat) are saved at the transitions
static bool g_TourInGame = false;      // a game begun through StartGame is the tour's live context
static bool g_TourGameEnded = false;   // gameOver rose inside that game; the departure is processed at the next Main arrival
static int g_TourContextId = 0;        // bumps at each context entry (Main arrival, fresh tour game, in-place restart)
static int g_TourOfferCtx = -1;        // the context the pending beat's line was last offered in
static int g_TourOfferBeat = -1;
static bool g_TourWanderedOwed = false; // a departure line is owed in this Main visit
static const char* g_TourWanderedId = "tut_wandered_off"; // which departure line: tut_wandered_off for an abandoned game, tut_game_finished for a finished one (§3.6 - chosen at the departure seam, where the difference is known)
static int g_ResumeDebtDayOrdinal = 0; // §3.5: the day ordinal latched when the standing RESUME debt was created (0 = no latch). Runtime-only: a restart loses it and the resume presents the ordinary line; the persisted RESUME flag itself is unaffected
static bool g_AccidentOut = false;     // the music accident has been performed and awaits the player's toggle back
static bool g_AccidentMuted = false;   // the accident muted the music (false: it unmuted it)
// §4.2's one-shot queue (replaces the single pending-line slot
// FOR THE TWO FLOATING ONE-SHOTS ONLY - tut_promotion and
// tut_check; the music payoff keeps its own machinery in
// g_TourPayoffLine and the persisted PAYOFF bits). The split is
// owed vs heard: the persisted PROMO/CHECK bits in g_Pawn.beat
// mean HEARD and are set only at presentation, while what is
// merely OWED lives in these runtime-only structures - an owed
// FIFO of depth 2 in event order, and an owed mask carrying the
// PROMO/CHECK bits for the queued lines. Because the persisted
// bits stay unset while a line is only owed, any unrelated
// SaveSettings() may serialize g_Pawn.beat at any moment without
// ever claiming an unheard line was heard - the isolation is
// structural, and neither PawnSettingsWrite() nor SaveSettings()
// changes for it.
static const char* g_TourOneShotQueue[2] = { nullptr, nullptr }; // the owed FIFO (event order); depth 2 - there are only two floating one-shots
static int g_TourOneShotCount = 0;                               // entries currently in the FIFO
static int g_TourOwedMask = 0;                                   // PAWN_BEAT_FLAG_PROMO / PAWN_BEAT_FLAG_CHECK bits owed but not yet presented
static void PawnOneShotQueueClear() { g_TourOneShotQueue[0] = nullptr; g_TourOneShotQueue[1] = nullptr; g_TourOneShotCount = 0; g_TourOwedMask = 0; }
static void PawnOneShotQueuePush(const char* id, int bit) {
    if (g_TourOwedMask & bit) return;      // already owed: the event earns it once
    if (g_TourOneShotCount >= 2) return;   // depth 2 is the whole universe of floating one-shots; unreachable while the mask guard stands
    g_TourOneShotQueue[g_TourOneShotCount++] = id;
    g_TourOwedMask |= bit;
}
static const char* g_TourDetourLine = nullptr; // a beat-0 detour comment owed at the next Main arrival (session-only, like the floating lines)
static int g_TourDetourSeen = 0; // bitmask: which destinations already earned their detour comment this tour run (1 Settings, 2 Graphics, 4 Controls)
static const char* g_TourPayoffLine = nullptr;  // a REQUIRED beat-completion line owed delivery (tut_unmute / tut_remute) - its own slot: a floating line can never displace it, and a departure never drops it
static bool g_TutDonePresented = false; // tut_done has been presented since the core completed (later presentations are static restorations)
static bool g_TutDoneHandled = false;  // the completion transaction's final step has run (or the tour moved on without it)
static bool g_TourRowEndArmed = false; // the Settings tour row currently presents End tour instead of Resume
static bool g_TutEndedOwed = false; // §5.4 (v1.97.0): tut_ended is owed presentation - runtime-only, visit-scoped: set by the tour row's End-tour completion (never while suspended), presented by the family service on Settings, dropped unpresented at family exit, cleared by PawnSilence
static bool g_WasInFamily = false;
static int g_PrevFamilyPage = 0;        // the family page the previous tick stood on (0 = outside the family) - the §3.3 coordinator's hop edge reads it      // the previous tick's page was inside the Settings/Graphics family
static int g_FamilyVisit = 0;           // counts family visits (a continuous family presence); Stage 3's focus budgets key off it
static int g_Visit = 0;                 // increments on each arrival at the Main page (declared here: Stage 3's music note, above the presence section, keys a budget off it)
static bool g_WasOnMain = false;        // the previous tick ended on the Main page (declared here with g_Visit: the music note reads it to tell a pending arrival from a settled visit - Stage 3 fix round)
static bool g_PrevGameOverTour = false; // the tick's gameOver edge tracking
static bool g_TourWasInGamePage = false; // the tick's game-page edge tracking (leaving the page ends his on-screen game context)
static bool (*g_TourToggleHook)() = nullptr; // test seam: when set, the accident performs its toggle through this instead of MusicToggle() (a refusing device)

enum { TSHOW_NONE = 0, TSHOW_BEAT, TSHOW_FLOAT, TSHOW_DONE, TSHOW_RESUME, TSHOW_WANDERED, TSHOW_COMPLETION, TSHOW_NUDGE };
static int g_TourShow = TSHOW_NONE;         // what the tour currently has on screen
static const char* g_TourShowId = nullptr;  // its line id - a dismissal is matched against the live dialogue
static bool g_TourShowSeen = false;         // the shown line was observed active; its disappearance is a dismissal
static int g_TourShowBeat = -1;             // the beat a TSHOW_BEAT line was offered for (the cursor at offer time)
static const char* g_TourNudgeId = nullptr; // a nudge owed by a poke at a still-owed instruction (the click path sets it, the service speaks it)

static void PawnTourClearShow() { g_TourShow = TSHOW_NONE; g_TourShowId = nullptr; g_TourShowSeen = false; g_TourShowBeat = -1; g_TourNudgeId = nullptr; }

static void PawnTourRuntimeReset() {
    g_TourInGame = false; g_TourGameEnded = false;
    g_TourOfferCtx = -1; g_TourOfferBeat = -1;
    g_TourWanderedOwed = false;
    g_TourWanderedId = "tut_wandered_off";
    g_ResumeDebtDayOrdinal = 0; // a fresh tour start clears the RESUME debt, so its day latch clears with it (§3.5); Reset reaches this reset too, through PawnRuntimeClear
    g_AccidentOut = false; g_AccidentMuted = false;
    PawnOneShotQueueClear(); // §4.2 req 7: a fresh tour start clears the owed FIFO and mask explicitly - and Reset clears them too, by specification, reaching this reset through PawnRuntimeClear (the persisted bits were never set for unpresented lines, so nothing is lost a later run cannot re-earn)
    g_TourPayoffLine = nullptr;
    g_TourDetourLine = nullptr; g_TourDetourSeen = 0;
    g_TutDonePresented = false; g_TutDoneHandled = false;
    g_TourRowEndArmed = false;
    PawnTourClearShow();
}

static bool PawnTourStateOn() { return g_Pawn.consent == 1 && g_Pawn.enabled != 0 && g_Pawn.tour == 1 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED); } // §5.3.2.1: the EFFECTIVE running predicate - In progress, not suspended, consent/enabled standing. The single behavioural gate; the §8.8 audit table says which raw-record readers re-point here and which stay raw
static bool PawnTourGate() { // the strict in-game gate: all seven conditions, or he is not there
    return PawnTourStateOn() && ui == UI_GAME && !paused && !gameOver && !reviewing;
}

static void PawnTourOnSilence() {
    // switched off mid-tour (the Settings toggle): his screen
    // state clears with everything else - total, immediate
    // silence. An outstanding accident is abandoned as a beat
    // device; the music itself is left exactly as it stands (it
    // is the player's control, not his prop), and the beat
    // performs a fresh accident against the then-current state
    // when he is back
    PawnTourClearShow();
    // §4.2 req 6: the owed one-shot FIFO and owed mask are
    // deliberately NOT cleared here - switch-off preserves the
    // queue. The queue's rule is "heard-or-owed, never dropped":
    // nothing presents while he is disabled (the tour service is
    // gated off), and on re-enable the service resumes and
    // presents the head into a free stage. This is a deliberate
    // break from the payoff's precedent below - an owed payoff
    // IS abandoned on silence; the queue is not.
    g_TourPayoffLine = nullptr;
    g_TourDetourLine = nullptr; // a detour joke is session fluff: it dies with the silence
    g_Pawn.beat &= ~(PAWN_BEAT_FLAG_PAYOFF | PAWN_BEAT_FLAG_PAYOFF_REMUTE | PAWN_BEAT_FLAG_PAYOFF_SEEN); // an owed payoff is abandoned with everything else on his stage - in memory here; the Settings-off transaction clears the same bits before its own save, so the abandonment is persisted there
    g_AccidentOut = false;
}

// advance the beat cursor behind the checked save; on failure
// the record rolls back and the beat stays pending
static bool PawnTourAdvance() {
    int prev = g_Pawn.beat;
    g_Pawn.beat = (prev & ~PAWN_BEAT_CURSOR_MASK) | ((PawnBeatCursor() + 1) & PAWN_BEAT_CURSOR_MASK);
    if (!SaveSettings()) { g_Pawn.beat = prev; return false; }
    return true;
}

// Wave 2 (§7.2): the scene beat's own advance - the beat cursor
// AND covered bit 3 move in the one checked save, and a failed
// save rolls BOTH back: the walk's scene stop reads the bit as
// "the room has been changed under orders before", so the bit
// may only stand when the beat truly completed, and the beat may
// only complete when the bit is written with it.
static bool PawnTourAdvanceSceneBeat() {
    int prevBeat = g_Pawn.beat;
    int prevCovered = g_Pawn.covered;
    g_Pawn.beat = (prevBeat & ~PAWN_BEAT_CURSOR_MASK) | ((PawnBeatCursor() + 1) & PAWN_BEAT_CURSOR_MASK);
    g_Pawn.covered |= (1 << PAWN_STOP_S_SCENE);
    if (!SaveSettings()) { g_Pawn.beat = prevBeat; g_Pawn.covered = prevCovered; return false; }
    return true;
}

static void PawnTourShowLine(int kind, const char* id, int nowMs) {
    if (PawnSpeak(id, PRIO_TOUR, nowMs)) { g_TourShow = kind; g_TourShowId = id; g_TourShowSeen = true; if (kind == TSHOW_BEAT) g_TourShowBeat = PawnBeatCursor(); }
}

// the nudge a poke earns while a beat's instruction is still
// owed: he comments, and repeats the key (or the move) the
// player actually has to make. Beat 2's text follows the
// accident's direction - the key is M either way, but what
// it restores differs
static const char* PawnTourNudgeFor(int beat) {
    switch (beat) {
        case 1: return "tut_nudge_move";
        case 2: return g_AccidentMuted ? "tut_nudge_unmute" : "tut_nudge_mute";
        case 3: return "tut_nudge_scene";
        case 4: return "tut_nudge_hint";
    }
    return nullptr;
}

// the completion transaction's final step: tut_done has been
// delivered AND dismissed - only now does the tour record
// Completed, behind its own checked save. A failed save leaves
// the tour In progress with the core complete; the service
// re-presents tut_done as a finished bubble (the Phase 1
// no-repeat machinery) and its next dismissal retries the save,
// so the tour never completes silently on a failed write.
static void PawnTourFinishDone() {
    int prevTour = g_Pawn.tour, prevBeat = g_Pawn.beat;
    g_Pawn.tour = 2;
    g_Pawn.beat |= PAWN_BEAT_FLAG_NATURAL; // the history bit is written in the same checked transaction as the completion itself (Phase 3): a failed save leaves neither behind
    if (!SaveSettings()) { g_Pawn.tour = prevTour; g_Pawn.beat = prevBeat; return; }
    g_TutDoneHandled = true;
    g_TourRowEndArmed = false;
}

// the accident's payoff, as the record remembers it: the
// runtime slot is only this session's mirror - after a restart
// the packed record alone reconstitutes what is owed, and in
// which direction
// line ids compare by VALUE, never by address: the standard
// does not guarantee that two identical string literals share
// storage, and the slot's ownership checks (below) must hold
// on any compiler - a pooled-literal coincidence is not a
// mechanism
static bool PawnSameLineId(const char* a, const char* b) { return a && b && strcmp(a, b) == 0; }

static const char* PawnTourPayoffOwed() {
    // the persisted music payoff outranks any session comment:
    // the record is checked FIRST, so a comment parked in the
    // slot (say, by a B press in the first frame after a
    // restart) can never shadow it, be presented through its
    // marker path, or settle its obligation by mistake
    if (PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF)) return PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF_REMUTE) ? "tut_remute" : "tut_unmute";
    if (g_TourPayoffLine) return g_TourPayoffLine;
    return nullptr;
}

// the payoff's dismissal settles its record: the owed flags
// clear behind their own checked save. A failed save leaves
// the record as it stands - the service restores the payoff
// as a finished bubble and its next dismissal retries
static void PawnTourFinishPayoff() {
    int prev = g_Pawn.beat;
    g_Pawn.beat &= ~(PAWN_BEAT_FLAG_PAYOFF | PAWN_BEAT_FLAG_PAYOFF_REMUTE | PAWN_BEAT_FLAG_PAYOFF_SEEN);
    // the slot is deliberately NOT cleared here: every
    // presentation path already consumed the slot when the
    // dismissed line went on stage, so whatever the slot holds
    // now is a NEWER comment, owed after this one - clearing
    // it would erase a line the player has not seen yet
    if (g_Pawn.beat == prev) return; // a session-only payoff (the scene and hint comments): nothing was persisted, so nothing needs settling
    if (!SaveSettings()) g_Pawn.beat = prev;
}

// beat 2's offer performs the accident FIRST, through the
// game's own toggle (its provenance is the Tutorial - the
// toggle is his, and the note seam never sees it), so the line
// that follows describes the state the player is actually in.
// A device refusal skips the beat entirely: there is no state
// to fix and no accident line that would be true.
static void PawnTourOfferAccident(int nowMs) {
    if (!g_AccidentOut) {
        bool wasMuted = !musicOn;
        bool ok = g_TourToggleHook ? g_TourToggleHook() : MusicToggle();
        if (!ok) {
            // the skip advances in memory even if its save
            // fails: the player has no event that could retry
            // this beat, so a strict rollback would wedge the
            // tour on a dead device. The next successful save
            // persists the record as it stands
            g_Pawn.beat = (g_Pawn.beat & ~PAWN_BEAT_CURSOR_MASK) | 3;
            SaveSettings();
            return;
        }
        g_LastEventSource = PAWN_SRC_TUTORIAL;
        g_AccidentOut = true;
        g_AccidentMuted = !wasMuted; // he flipped it: was playing -> he muted it; was muted -> he unmuted it
    }
    g_TourOfferCtx = g_TourContextId; g_TourOfferBeat = 2;
    PawnTourShowLine(TSHOW_BEAT, g_AccidentMuted ? "tut_mute_accident" : "tut_mute_accident_on", nowMs);
}

// arriving at the Main menu ends the tour-game context: a game
// that finished, or one the player walked away from, both count
// as a DEPARTURE - but only one of them is wandering (§3.6): a
// finished game (gameOver rose inside it) earns tut_game_finished,
// an abandoned one tut_wandered_off. The RESUME flag is set in
// both cases, exactly as before. (A pause trip to Settings and
// back never reaches the Main page, so it never lands here.)
static void PawnTourDeparture() {
    if (g_Pawn.tour == 1 && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED)) return; // §5.3.2.1's early suspension guard: a suspended tour's in-game context is exactly what suspension exists to preserve, and this seam's clears run before its PawnTourStateOn() check - so the guard is suspension-specific and FIRST. It is deliberately NOT a generic !PawnTourStateOn() guard: switch-off mid-game keeps its shipped departure behaviour
    if (!g_TourInGame && !g_TourGameEnded) return;
    bool finished = g_TourGameEnded; // captured BEFORE the flags clear: after the clear, finished and abandoned are indistinguishable
    g_TourInGame = false; g_TourGameEnded = false;
    PawnOneShotQueueClear(); // §4.2 req 4: the owed one-shot FIFO is discarded and the owed mask cleared with it - an unpresented one-shot belonged to the game that just ended, and its persisted bit was never set, so nothing on disk contradicts the clearing (no save is needed and none is implied); a later tour game can earn the line again. The music payoff is NOT part of this: it is not cleared here - it stays owed across the departure, exactly as before, and the next tour game presents it
    int cursor = PawnBeatCursor();
    if (PawnTourStateOn() && cursor >= 1 && cursor <= 4) {
        if (!PawnBeatFlag(PAWN_BEAT_FLAG_RESUME)) {
            g_Pawn.beat |= PAWN_BEAT_FLAG_RESUME;
            g_ResumeDebtDayOrdinal = PawnStampOrdinal(PawnTodayStamp()); // §3.5: the absence is latched WITH the debt, at the departure that created it - if the flag already stands, the existing latch stands with it, and intervening Main arrivals can never shrink the figure
            SaveSettings(); // the debt is recorded in memory at the same moment; a failed save only risks losing the acknowledgement across a restart
        }
        g_TourWanderedOwed = true;
        g_TourWanderedId = finished ? "tut_game_finished" : "tut_wandered_off";
    }
}

// §4.2 req 2 - presentation of the owed queue's head: the
// persisted bit means HEARD, so it is set in memory and its
// persistence attempted at this moment (the standing one-way
// pattern: memory-first, SaveSettings() attempted, a failure
// risks only a replay after a restart - it can never double-fire
// in-session). The owed bit clears and the FIFO pops at
// presentation, whatever the save's outcome.
static void PawnTourPresentOneShotHead(int nowMs) {
    const char* id = g_TourOneShotQueue[0];
    if (!id) { PawnOneShotQueueClear(); return; }
    int bit = strcmp(id, "tut_promotion") == 0 ? PAWN_BEAT_FLAG_PROMO : PAWN_BEAT_FLAG_CHECK;
    g_Pawn.beat |= bit;
    SaveSettings();
    g_TourOwedMask &= ~bit;
    g_TourOneShotQueue[0] = g_TourOneShotQueue[1];
    g_TourOneShotQueue[1] = nullptr;
    if (g_TourOneShotCount > 0) g_TourOneShotCount--;
    PawnTourShowLine(TSHOW_FLOAT, id, nowMs);
}

// The tour service: runs from the tick on the Main page and on
// the game page. It watches the line it has up for dismissal,
// then offers whatever the state calls for in this context -
// and only ever into a free stage: the tour never interrupts a
// line, never queues behind one, and onboarding outranks it.
static void PawnTourService(int nowMs, bool onMain) {
    if (!PawnTourStateOn()) { PawnTourClearShow(); return; }
    if (PawnGuideState() == 1) return; // the exclusion guard (Phase 3, Stage 2): while the Settings guide runs, the tour presents nothing - its show state freezes where it stands and resumes when the guide ends. The row transitions already refuse the pair; this covers a restored pair of In-progress records, which must never make both guides speak
    if (g_TourShow != TSHOW_NONE) {
        if (g_Dlg.active && g_Dlg.line && g_TourShowId && strcmp(g_Dlg.line->id, g_TourShowId) == 0) {
            // an instruction (or its nudge) whose action has
            // just landed retires itself: the tour carries on
            // without waiting for a click on him (owner's
            // ruling, 2 Dec) - the dismissal processing below
            // then runs exactly as if it had been clicked away
            if ((g_TourShow == TSHOW_BEAT || g_TourShow == TSHOW_NUDGE) && g_TourShowBeat >= 0 && PawnBeatCursor() != g_TourShowBeat) PawnDialogueStop();
            else { g_TourShowSeen = true; return; }
        }
        if (g_Dlg.active) return; // a different line holds the stage (a question outranks the tour): wait
        int kind = g_TourShow;
        bool seen = g_TourShowSeen;
        int shownBeat = g_TourShowBeat; // the nudge inherits its beat from the instruction it guards - the clear below would otherwise forget it, and the carry-on check needs it while the nudge is up
        const char* nudge = g_TourNudgeId; // copied before the clear drops it: a poke at an owed instruction spends it here
        PawnTourClearShow();
        if (seen && kind == TSHOW_DONE) {
            PawnTourFinishDone();
            if (g_Pawn.tour == 2) return; // completed: nothing more to offer
            // a failed final save falls through: tut_done is
            // re-presented below as a finished bubble
        }
        if (seen && kind == TSHOW_COMPLETION) PawnTourFinishPayoff();
        if (kind == TSHOW_BEAT && nudge && !onMain && PawnBeatCursor() == shownBeat) { // the last guard is the stale-nudge race (ChatGPT's v1.93.2 review): a poke and its keypress inside one service gap - the beat already advanced, so the nudge is discarded and the processing below carries on with the new beat
            // poked instead of pressing the key: the nudge
            // speaks now, and its own dismissal (handled just
            // below, on a later tick) re-offers the instruction
            PawnTourShowLine(TSHOW_NUDGE, nudge, nowMs);
            if (g_TourShow == TSHOW_NUDGE) { g_TourShowBeat = shownBeat; return; }
            g_TourOfferCtx = -1; g_TourOfferBeat = -1; // it could not speak: re-offer the instruction instead of losing it
        } else if (kind == TSHOW_NUDGE) {
            // the nudge is done: the instruction it guarded
            // re-offers, if its beat is still the pending one
            g_TourOfferCtx = -1; g_TourOfferBeat = -1;
        }
        // a failed payoff clear falls through likewise: the
        // record still owes it as presented, so it is restored
        // below as a finished bubble and its next dismissal
        // retries the clear
    }
    if (g_Dlg.active) return;
    if (g_Flow != FLOW_NONE) return;
    int cursor = PawnBeatCursor();
    // §4.2.3's presentation order - one-shot queue head, then the
    // owed music payoff, then tut_done - is the order of this
    // code path, not a preference among ready lines (§8.6,
    // normative): the queue-head dispatch sits BEFORE the
    // cursor >= 5 completion branch below, because that branch
    // returns ahead of everything after it - a dispatch placed
    // where the old floating line was handled (in the in-game
    // path) would never be reached at cursor 5, and a queued
    // one-shot could still lose to the payoff slot or the
    // farewell after core completion (§4.2.5's case). The queue
    // waits for a free stage inside the same game: the stage is
    // free here (no dialogue, no flow - checked above), and the
    // presence gate is the context's own.
    if (g_TourOneShotCount > 0) {
        if (onMain ? !PawnPresent() : !PawnTourGate()) return;
        PawnTourPresentOneShotHead(nowMs);
        return;
    }
    if (cursor >= 5) {
        // his comment on the hint is spoken BEFORE the
        // farewell: it rides the session slot the completion
        // transaction left behind. A record payoff cannot be
        // owed here - that transaction clears those bits
        // itself, so the slot is the only source at cursor 5
        if (g_TourPayoffLine) {
            if (onMain ? !PawnPresent() : !PawnTourGate()) return;
            const char* id = g_TourPayoffLine;
            g_TourPayoffLine = nullptr;
            PawnTourShowLine(TSHOW_COMPLETION, id, nowMs);
            return;
        }
        // the completion transaction, step 3: tut_done is owed
        // in whichever presence context comes first - the game
        // the tour finished in, or the menus after it
        if (g_TutDoneHandled) return;
        if (onMain ? !PawnPresent() : !PawnTourGate()) return;
        if (!g_TutDonePresented && !PawnBeatFlag(PAWN_BEAT_FLAG_DONE)) {
            // the presentation marker is a CHECKED prerequisite
            // of delivery: the flag is saved first, and only a
            // successful save lets the line begin - if the
            // process dies during it, the next launch finds the
            // flag and restores a finished bubble instead of
            // delivering tut_done a second time. A failed save
            // rolls the flag back and delivers nothing; the
            // next service tick retries the save
            int prev = g_Pawn.beat;
            g_Pawn.beat |= PAWN_BEAT_FLAG_DONE;
            if (!SaveSettings()) { g_Pawn.beat = prev; return; }
            if (PawnSpeak("tut_done", PRIO_TOUR, nowMs)) { g_TourShow = TSHOW_DONE; g_TourShowId = "tut_done"; g_TourShowSeen = true; g_TutDonePresented = true; }
        } else {
            // presented once already (the app closed during it,
            // or its final save failed): restore it as a
            // finished bubble, never a second delivery
            if (PawnReshowCompleted("tut_done", PRIO_TOUR, nowMs)) { g_TourShow = TSHOW_DONE; g_TourShowId = "tut_done"; g_TourShowSeen = true; }
        }
        return;
    }
    if (!onMain) {
        if (!PawnTourGate()) return;
        // a wandered-off return is acknowledged before the beat
        if (PawnBeatFlag(PAWN_BEAT_FLAG_RESUME)) {
            g_Pawn.beat &= ~PAWN_BEAT_FLAG_RESUME;
            SaveSettings(); // cleared in memory as it is spoken; a failed save only risks a replay after a restart
            // §3.5: the days variant is chosen from the latch
            // taken when this debt was created - a gap of two or
            // more days speaks tut_resume_days; anything else (a
            // same-day or next-day return, or no latch after a
            // restart) speaks the ordinary line. The latch clears
            // here, at presentation, whichever variant speaks.
            int resumeGap = 0;
            if (g_ResumeDebtDayOrdinal != 0) {
                int g = PawnStampOrdinal(PawnTodayStamp()) - g_ResumeDebtDayOrdinal;
                if (g > 0) resumeGap = g;
            }
            g_ResumeDebtDayOrdinal = 0;
            PawnTourShowLine(TSHOW_RESUME, resumeGap >= 2 ? "tut_resume_days" : "tut_resume", nowMs);
            return;
        }
        // a REQUIRED payoff owed from the accident delivers
        // before anything optional, and before the next beat's
        // offer - it is part of the lesson, not a reaction.
        // Its presentation marker is a checked prerequisite,
        // exactly like tut_done's: the SEEN flag saves first
        // and only then does the line begin, so a process that
        // dies during it restores a finished bubble instead of
        // delivering the payoff twice - and a process that
        // died before it finds the payoff still owed here
        if (const char* payoff = PawnTourPayoffOwed()) {
            if (!PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF)) {
                // a session-only payoff (the scene and hint
                // comments): no record stands behind it, so no
                // presentation marker - it is spoken from its
                // slot and spent
                g_TourPayoffLine = nullptr;
                PawnTourShowLine(TSHOW_COMPLETION, payoff, nowMs);
                return;
            }
            if (!PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF_SEEN)) {
                int prev = g_Pawn.beat;
                g_Pawn.beat |= PAWN_BEAT_FLAG_PAYOFF_SEEN;
                if (!SaveSettings()) { g_Pawn.beat = prev; return; }
                if (PawnSameLineId(g_TourPayoffLine, payoff)) g_TourPayoffLine = nullptr; // the record governs from here - only its own session mirror is retired; a session comment parked in the slot belongs to a later beat and is not the record's to clear
                PawnTourShowLine(TSHOW_COMPLETION, payoff, nowMs);
            } else {
                if (PawnReshowCompleted(payoff, PRIO_TOUR, nowMs)) { g_TourShow = TSHOW_COMPLETION; g_TourShowId = payoff; g_TourShowSeen = true; }
            }
            return;
        }
        // (an owed floating one-shot is no longer handled here:
        // §4.2's queue head is dispatched above, before the
        // cursor >= 5 branch, so it outranks this payoff path
        // and the farewell alike - see the dispatch's comment)
        // the pending beat's own offer, once per context
        if (cursor >= 1 && cursor <= 4 && !(g_TourOfferCtx == g_TourContextId && g_TourOfferBeat == cursor)) {
            if (cursor == 2) { PawnTourOfferAccident(nowMs); return; }
            const char* id = PawnBeatLineId(cursor);
            if (id) { g_TourOfferCtx = g_TourContextId; g_TourOfferBeat = cursor; PawnTourShowLine(TSHOW_BEAT, id, nowMs); }
        }
        return;
    }
    // the Main-menu context: the wandered-off line for the game
    // just left, then the first beat for a tour not yet in a game
    if (!PawnPresent()) return;
    if (g_TourWanderedOwed) {
        g_TourWanderedOwed = false;
        PawnTourShowLine(TSHOW_WANDERED, g_TourWanderedId, nowMs); // the departure seam chose the line (§3.6): finished is not wandering
        return;
    }
    // a detour comment precedes the start line's re-offer: he
    // remarks on where the player went before he asks again
    if (g_TourDetourLine) {
        const char* id = g_TourDetourLine;
        g_TourDetourLine = nullptr;
        PawnTourShowLine(TSHOW_FLOAT, id, nowMs);
        return;
    }
    if (cursor == 0 && !(g_TourOfferCtx == g_TourContextId && g_TourOfferBeat == 0)) {
        g_TourOfferCtx = g_TourContextId; g_TourOfferBeat = 0;
        PawnTourShowLine(TSHOW_BEAT, "tut_start_game", nowMs);
    }
}

// ----------------------------- the tour's event seam -----------------------------
// The notes the rest of the game reports through. Each checks
// the tour state first, so a note outside the tour is free.
void PawnNoteGameStarted() {
    if (!PawnTourStateOn()) return;
    g_TourInGame = true;
    g_TourGameEnded = false;
    g_TourWanderedOwed = false;
    g_TourContextId++;
    if (PawnBeatCursor() == 0) PawnTourAdvance(); // beat 0 completes on this seam only (StartGame) - the Load-PGN path never calls here; a failed save leaves it pending for the next fresh game
}

void PawnNoteMove(int source, bool promotion, bool givesCheck) {
    if (!PawnTourStateOn()) return;
    int cursor = PawnBeatCursor();
    if (cursor >= 5) return; // the core is complete: the floating beats retired with it
    if (source != PAWN_SRC_PLAYER) return; // the AI's moves - and every other system move - never advance the tour or fire its lines
    if (cursor == 1) PawnTourAdvance(); // the first-move beat; a failed save leaves it pending for the next player move
    if (gameOver) return; // a move that ended the game leaves no open tour context: his floating lines do not speak over the result
    // §4.2 - the floating one-shots QUEUE; their flags mean
    // "heard-or-owed", never "dropped". This is a deliberate,
    // bounded revision of the Phase 1 no-queue rule for these
    // two lines only (invariant 6): dialogue generally is still
    // discarded, never queued - these two are obligations. At
    // the event the line is appended to the owed FIFO and its
    // bit is set in the runtime OWED MASK ONLY: g_Pawn.beat is
    // not touched and no save is attempted here, because the
    // persisted bits mean HEARD and are set only at presentation
    // (PawnTourPresentOneShotHead). A delivering line or an
    // already-owed one-shot no longer drops the event - the
    // queue waits for a free stage inside the same game.
    if (promotion && !PawnBeatFlag(PAWN_BEAT_FLAG_PROMO) && !(g_TourOwedMask & PAWN_BEAT_FLAG_PROMO)) {
        PawnOneShotQueuePush("tut_promotion", PAWN_BEAT_FLAG_PROMO);
    }
    if (givesCheck && !PawnBeatFlag(PAWN_BEAT_FLAG_CHECK) && !(g_TourOwedMask & PAWN_BEAT_FLAG_CHECK)) {
        PawnOneShotQueuePush("tut_check", PAWN_BEAT_FLAG_CHECK);
    }
}

void PawnNoteMusicToggled(int source) {
    if (source != PAWN_SRC_PLAYER) return; // the accident's own toggle never passes through here - it calls MusicToggle directly, tagged Tutorial at its site
    if (!PawnTourStateOn()) return;
    if (PawnBeatCursor() != 2 || !g_AccidentOut) return;
    if (ui != UI_GAME || paused || gameOver || reviewing) return; // the toggle back counts only inside the live tour game - a menu toggle never completes the beat
    bool accidentMuted = g_AccidentMuted;
    // the completion is ONE checked transaction: the cursor
    // advance and the owed payoff (with its direction) are
    // written together, so a restart between the toggle and
    // the payoff's presentation can neither lose the line nor
    // resurrect the beat. A failed save rolls the whole record
    // back - the accident stays outstanding and the next
    // in-game toggle retries the completion
    int prev = g_Pawn.beat;
    g_Pawn.beat = (prev & ~PAWN_BEAT_CURSOR_MASK) | ((PawnBeatCursor() + 1) & PAWN_BEAT_CURSOR_MASK)
                | PAWN_BEAT_FLAG_PAYOFF | (accidentMuted ? 0 : PAWN_BEAT_FLAG_PAYOFF_REMUTE);
    if (!SaveSettings()) { g_Pawn.beat = prev; return; }
    g_AccidentOut = false;
    g_TourPayoffLine = accidentMuted ? "tut_unmute" : "tut_remute"; // this session's mirror of the record written above
}

void PawnNoteSceneChanged() {
    if (!PawnTourGate()) return; // the full strict gate (review finding, v1.93.1): the B handler still reaches this note on the game-over screen - a finished, paused or reviewed game must never advance the beat. Review-mode B never reaches the note at all
    if (PawnBeatCursor() != 3) return;
    // his comment on the new room is owed next (owner's
    // playtest ruling, 2 Dec: he comments after EVERY key,
    // not only M) - session-only: if the slot is somehow
    // occupied (the music payoff mid-flight), the comment is
    // dropped rather than displacing a required line
    if (PawnTourAdvanceSceneBeat() && !g_TourPayoffLine) g_TourPayoffLine = "tut_scene_done"; // §7.2: the scene beat's advance writes covered bit 3 in the same checked save
}

void PawnNoteHintDisplayed() {
    if (!PawnTourStateOn()) return;
    if (PawnBeatCursor() != 4) return;
    if (ui != UI_GAME || gameOver) return; // the hint landed in the live game (HintService itself never lands one on a finished game)
    // the completion transaction, steps 1-2: the cursor moves
    // to core-complete and both floating beats retire, behind
    // ONE checked save; a failure rolls the whole record back
    // and the next displayed hint retries. Steps 3-4 (deliver
    // tut_done; record Completed at its dismissal) run in the
    // tour service above
    int prev = g_Pawn.beat;
    const char* accidentMirror = PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF) ? (PawnBeatFlag(PAWN_BEAT_FLAG_PAYOFF_REMUTE) ? "tut_remute" : "tut_unmute") : nullptr;
    // §4.2 req 5: the floating beats' retirement writes the
    // persisted bit only for a one-shot NOT currently owed - a
    // one-shot standing in the owed mask is not retired here:
    // it presents before the farewell (§4.2.3's order) and sets
    // its own persisted bit at presentation. A not-owed one-shot
    // retires as before (it can never fire later - PawnNoteMove
    // is gated at cursor >= 5).
    int floatingRetire = (PAWN_BEAT_FLAG_PROMO | PAWN_BEAT_FLAG_CHECK) & ~g_TourOwedMask;
    g_Pawn.beat = (prev & ~(PAWN_BEAT_CURSOR_MASK | PAWN_BEAT_FLAG_DONE | PAWN_BEAT_FLAG_PAYOFF | PAWN_BEAT_FLAG_PAYOFF_REMUTE | PAWN_BEAT_FLAG_PAYOFF_SEEN)) | 5 | floatingRetire;
    if (!SaveSettings()) { g_Pawn.beat = prev; return; }
    // the slot, after the transaction: a stale accident mirror
    // (its record is cleared by this very transaction) is
    // retired and replaced; a free slot is taken for his hint
    // comment (the owner's every-key ruling - spoken before
    // the farewell, which stays the tour's last word); a
    // session comment already pending there is owed FIRST and
    // is never overwritten - first-owed, first-shown, and the
    // hint comment simply yields (a comment, not a state)
    if (!g_TourPayoffLine || PawnSameLineId(g_TourPayoffLine, accidentMirror)) g_TourPayoffLine = "tut_hint_done";
    g_TutDonePresented = false;
    g_TutDoneHandled = false;
}

// ----------------------------- the two guides (Phase 3; separated v1.98.4) -----------------------------
// The tour's siblings: TWO focus-driven walks, one per family
// page (Separation §3). The Settings guide walks the Settings
// page's rows (stops S0-S9); the Graphics guide walks the
// Graphics page's rows (G0-G4). Each guide's persisted model is
// its own packed record (pawnguide / pawnguidegfx - the packing
// sits beside pawnbeat's above); the stops are comments keyed to
// rows - a stop speaks when its page is up, completes by its
// kind's rule (a verified change on its own row for TRY stops,
// its line's dismissal for COMMENT stops), and the two guides
// share nothing but the one dialogue stage, arbitrated by the
// §3.3 coordinator in the tick. Starting, running, completing,
// ending or replaying one guide writes NO field of the other's
// record, covered record, or runtime (invariant I1); both may
// stand In progress at once (I2); neither service reads the
// other's state to gate its own presentations (I4 - the only
// both-guides readers are the tour's arbitration, the closing
// recommendation, and the coordinator, §3.3/§7.3/§9).
//
// The show machine mirrors PawnTourService's: it watches the
// line it has up for dismissal, processes the dismissal, then
// presents whatever the state calls for - dismissal processing
// BEFORE new presentations in the same tick, and only ever into
// a free stage. Leaving the family suspends a show where it
// stands (the coordinator banks its hold): a line cut
// mid-delivery is re-spoken on return, a completed one is
// restored as a finished bubble - the no-repeat rule, on the
// family pages. The offer's dismissal processing is the one
// exception to page-binding: it runs on whichever family page
// the Settings guide's shadow pass ticks on, because a dismissed
// question must record its suppression even if the player has
// already moved. Every other show's dismissal processing is
// home-bound like its presentation: a dismissal taken on the
// home page but not yet processed waits there, unprocessed,
// until the player returns to that page.
enum { GSHOW_NONE = 0, GSHOW_OFFER, GSHOW_LATER, GSHOW_JOKE, GSHOW_CHAPTER, GSHOW_POTATO, GSHOW_DONE, GSHOW_DONE_JOKE, GSHOW_ASK, GSHOW_BACK, GSHOW_RESET_TRIED, GSHOW_RECOMMEND, GSHOW_LOCKED, GSHOW_LANG_SAMPLE, GSHOW_LANG_RETURN }; // the last two: Step 3B, the language stop's sample and return lines
static const int PAWN_LANG_DWELL_MS = 5000;  // Step 3B: the sample's reading pause - the line stands, undismissable, this long after it finishes typing (the owner's number: a few seconds to test-read a language)
static const int PAWN_LANG_NUDGE_MS = 20000; // Step 3B: the ask dismissed and no flip for this long earns the one nudge

// Wave 2 (§8.5): the switch-off interruption record. Captured as
// the FIRST destructive-state operation of PawnSilence() - before
// the silence path's own stops - so nothing the switch-off is
// about to destroy is lost. Runtime-only, never persisted. It
// holds up to three INDEPENDENT components, each consumed at its
// own handoff in the owning guide's service return order and at
// no other moment: the interrupted SHOW (with its four-state
// delivery field), the adopted PENDING RESTORATION, and (the
// Settings guide's) the adopted OWED-ACKNOWLEDGEMENT flag. A
// later switch-off re-captures per component: a component the new
// silence actually interrupted replaces its slot; a component it
// did not touch is retained verbatim. The record clears only at
// its named call sites (its own service once fully served,
// Reset's runtime clear, the guide row's End, a fresh guide
// start, guide completion) - never inside
// PawnGuideStopPresentation(), which End and Reset also call.
// Per-guide since v1.98.4: each guide carries its OWN record.
enum { GINT_DELIVERY_NONE = 0, GINT_DELIVERY_MID, GINT_DELIVERY_COMPLETED, GINT_DELIVERY_SUSPENDED, GINT_DELIVERY_DISMISSED };
struct PawnGuideInterrupt {
    bool active = false;             // the record stands (at least one component held)
    bool hasShow = false;            // the show component
    int showKind = GSHOW_NONE;
    const char* showId = nullptr;
    int showStop = -1;
    int delivery = GINT_DELIVERY_NONE; // the show's four-state delivery field at capture
    bool suspendedMid = false;       // for GINT_DELIVERY_SUSPENDED: the recorded mid-delivery verdict
    bool hasRestore = false;         // the pending-restoration component
    int restoreKind = GSHOW_NONE;
    const char* restoreId = nullptr;
    int restoreStop = -1;
    bool hasLater = false;           // the owed-acknowledgement component (the Settings guide's)
};

// One guide's whole session runtime. The semantics are per
// guide; the fields a guide does not own simply never move for
// it (the Settings guide has no potato; the Graphics guide has
// no ask). Runtime-only: a restart before the cursor advances
// loses the per-stop flags and the stop's line presents again.
struct PawnGuideRt {
    int show = GSHOW_NONE;           // what this guide currently has on screen
    const char* showId = nullptr;    // its line id - a dismissal is matched against the live dialogue
    bool showSeen = false;           // the shown line was observed active; its disappearance is a dismissal
    int showStop = -1;               // the stop a GSHOW_CHAPTER line was presented for (this guide's own index)
    bool suspended = false;          // the show was up when the player left its page; it resumes on return
    bool suspendedMid = false;       // ... and its line was still delivering (re-speak, not reshow)
    PawnGuideInterrupt interrupt;    // the §8.5 switch-off record
    // §6.4.8's pending restoration: a dismissal-seam reshow that
    // fails arms this record from the dismissed show's (kind, id,
    // stop) instead of dropping the show. RUNTIME-ONLY, never
    // persisted. Retried by the service in the show's own
    // position, ahead of the presentations cascade; while it
    // stands the cascade does not run and family reactions are
    // refused (§6.4.7). Cleared by PawnGuideStopPresentation()
    // and the runtime reset - NOT by PawnGuideClearShow().
    bool pendingRestore = false;
    int pendingKind = GSHOW_NONE;
    const char* pendingId = nullptr;
    int pendingStop = -1;
    // The per-stop runtime (the B1 pattern): presented (the
    // stop's line has been presented in this run), latched (a
    // qualifying change landed while the stop was PENDING - the
    // stop may complete once its line has delivered; the advance
    // retries while this stands), dismissed (the line was shown
    // and dismissed - not re-presented while the dismissal
    // stands), and the carry-on hold budget (v1.98.3 fix rounds
    // 1-2: a REMAINING presented-time budget, banked at every
    // interruption seam - the line must be PRESENTED for its
    // typing time in total before a banked latch retires it).
    // Sized to the larger guide; only the first stopCount
    // entries are live for a guide.
    bool stopPresented[PAWN_GUIDE_MAX_STOPS] = {};
    bool stopLatched[PAWN_GUIDE_MAX_STOPS] = {};
    bool stopDismissed[PAWN_GUIDE_MAX_STOPS] = {};
    int stopHoldLeftMs[PAWN_GUIDE_MAX_STOPS] = {};     // presented ms the carry-on still owes the stop's line; 0 = no hold stands
    int stopHoldStampMs[PAWN_GUIDE_MAX_STOPS] = {};    // when the current presented stretch began
    bool stopHoldTicking[PAWN_GUIDE_MAX_STOPS] = {};   // a presented stretch is accumulating against the budget
    bool rowEndArmed = false;        // this guide's row currently presents End guide instead of Resume
    // The cut-off lock's bookkeeping (v1.98.5, both guides).
    bool lockedOwed = false;         // a cut-off press was intercepted while this guide runs and its answer could not present yet
    const char* lockedOwedId = nullptr; // the owed locked answer's line
    int lockedRestoreKind = 0;       // the show the locked answer preempted, owed back at the answer's dismissal (GSHOW_NONE = nothing was up)
    const char* lockedRestoreId = nullptr;
    int lockedRestoreStop = -1;
    // The Settings guide's own owed/session flags.
    bool offerUp = false;            // the offer question is currently presented on a family page
    bool laterOwed = false;          // guide_later is owed presentation (the Later answer's acknowledgement)
    bool askPresented = false;       // S7's second line (walk_guider_ask) has been presented in this run - the walk_guider_back reaction arms off it (§8.3)
    bool askOwed = false;            // walk_guider_ask is owed presentation
    bool backOwed = false;           // the walk_guider_back reaction is armed and unpresented (§8.3): runtime-only, visit-independent; spent only by its presentation, dropped at its named exits
    bool resetTriedOwed = false;     // S8's tried line is owed presentation (the guided press landed at an unfit layout)
    // Step 3B: the language stop's staged beat (the Settings
    // guide's; inert on the Graphics guide's runtime).
    int langStage = 0;               // 0 awaiting the flip, 1 the sample phase, 2 the return phase
    int langOrig = 0;                // the language the stop started under (effective: unset reads as English)
    bool langOrigSet = false;        // langOrig has been captured (at the ask's presentation, or at the first flip)
    bool langFlipBanked = false;     // a qualifying flip landed (the player stands on the other language)
    bool langSampleOwed = false;     // the sample line is owed presentation
    bool langReturnOwed = false;     // the return line is owed presentation (the flip-back already landed)
    bool langHome = false;           // the player flipped back themselves: the return needs no write
    int langDwellUntilMs = 0;        // the sample's reading pause: dismissals are refused before this (0 = not armed)
    int langCarryStampMs = 0;        // when the standing sample/return line was first observed complete (0 = not yet): the auto-carry's clock (redesign, 8 Dec)
    int langAskDismissedMs = 0;      // when the ask line was dismissed (the nudge's clock)
    bool langNudgeDone = false;      // the nudge has been spoken for this stop
    // The Graphics guide's own owed/session flags.
    bool potatoOwed = false;         // the potato line is owed (the quality accident's second half)
    bool budgetJokeOwed = false;     // the budget joke is owed presentation (G0 COMPLETED with its one-shot flag unset - the joke rides the completion, ahead of G1)
    bool accidentTried = false;      // the quality accident was performed, failed, or forestalled for this run of G1
    bool accidentLineDone = false;   // G1's line was delivered and dismissed with the accident standing: the stop now waits for the potato line's own dismissal and must not re-present its line
    bool doneSpoken = false;         // the Graphics closing: guide_done_gfx has had its fresh delivery in this closing sequence (the Settings guide speaks its done line from the ask's dismissal processing instead, and never reads this)
};
static PawnGuideRt g_GuideRtS;       // the Settings guide's runtime
static PawnGuideRt g_GuideRtG;       // the Graphics guide's runtime

// Step 3B's reading pause, armed at the source (final
// assembled-diff review correction): every path that completes
// the sample line calls here in the same instant - the click
// that finishes its typing included - so the pause never waits
// for the guide tick to observe the completion (a fast second
// click used to find the deadline still zero and dismiss the
// sample early). The deadline is anchored at the completion's
// own timestamp, which every caller passes: the pause is a
// full five seconds from the moment the sample finished, not
// from the previous tick. All timestamps are the one monotonic
// stream; the click guard keeps comparing against
// g_LastTickMs, which can only hold the sample a little
// longer, never release it early. The guide tick keeps its
// own arming as a backstop for any completion that reaches
// the sample without passing a completion site.
static void PawnArmLangDwell(int completionMs) {
    if (g_GuideRtS.show == GSHOW_LANG_SAMPLE && g_GuideRtS.langDwellUntilMs == 0
        && g_Dlg.active && g_Dlg.complete && g_Dlg.line
        && strcmp(g_Dlg.line->id, "walk_language_sample") == 0)
        g_GuideRtS.langDwellUntilMs = completionMs + PAWN_LANG_DWELL_MS;
}
static int g_GuideFocusPage = 0;     // the last family focus note: page (UI_SETTINGS / UI_GRAPHICS) ...
static int g_GuideFocusRow = -1;     // ... and its raw row (family-level: the reactions read it, not the walks)

static void PawnGuideClearInterrupt(PawnGuideRt& R) { R.interrupt = PawnGuideInterrupt(); }
static void PawnGuideInterruptSyncActive(PawnGuideRt& R) { R.interrupt.active = R.interrupt.hasShow || R.interrupt.hasRestore || R.interrupt.hasLater; }
static void PawnGuideArmPendingRestore(PawnGuideRt& R, int kind, const char* id, int stop) {
    R.pendingRestore = true; R.pendingKind = kind; R.pendingId = id; R.pendingStop = stop;
}
static void PawnGuideClearPendingRestore(PawnGuideRt& R) {
    R.pendingRestore = false; R.pendingKind = GSHOW_NONE; R.pendingId = nullptr; R.pendingStop = -1;
}

// Separation §3.1: the stop tables - grouping changes, nothing
// else. No stop changes its line, its row, or its relative
// order; the unified table splits by home page. A stop's line
// explains its row; a TRY stop completes when a verified change
// lands on its own row after its line has been presented (the
// change itself carries the walk on: the line retires by
// itself, no dismissal between explaining and trying); a COMMENT
// stop completes on its line's dismissal; G1 is the accident's
// own machinery; S7 is the Guider beat's two-line close. A
// pending stop presents on its guide's own initiative when its
// home page is up (v1.98.1: no focus is consulted - the guide
// leads). The cursor is the NEXT pending stop; past-the-end is
// the guide's own stop count. A guide's own row is not a stop -
// the walk ends where it began, and the row that starts, resumes
// and ends it is the frame, not a station.
enum { STOP_TRY = 0, STOP_COMMENT, STOP_ACCIDENT, STOP_LANGUAGE }; // STOP_LANGUAGE: Step 3B - the stop completes through its own staged beat (ask, flip, sample, return), never through a plain dismissal or latch
struct PawnStopDef { const char* lineId; int page; int row; int kind; };
static const PawnStopDef kPawnStopsS[] = {
    { "walk_music",         UI_SETTINGS, 0, STOP_TRY },      // S0: Music volume (was stop 0)
    { "walk_effects",       UI_SETTINGS, 1, STOP_TRY },      // S1: Effects volume (was stop 1)
    { "walk_camera",        UI_SETTINGS, 2, STOP_TRY },      // S2: Camera speed (was stop 2)
    { "walk_scene",         UI_SETTINGS, 3, STOP_TRY },      // S3: Scene (was stop 3; variant walk_scene_again when the tour already earned it)
    { "walk_theme",         UI_SETTINGS, 4, STOP_TRY },      // S4: Board theme (was stop 4)
    { "guide_uianim",       UI_SETTINGS, 5, STOP_TRY },      // S5: UI animations (was stop 5)
    { "walk_language_ask_ar", UI_SETTINGS, 6, STOP_LANGUAGE }, // S6 (Step 3B's beat, moved here by the expansion's Step 3): his language row - the ask asks for a flip to the other language (variant by the standing language), the flip earns a sample line in the new language behind a reading pause, and he flips himself back before the walk carries on. Was S9 while the row sat last among the Guider rows; the row move (row 10 -> row 6) put it first of the back stops, and saved records translate through the pawnfmt 2->3 permutation (D8)
    { "guide_offswitch",    UI_SETTINGS, 7, STOP_COMMENT },  // S7: his own On/Off switch (row 7; was S8 at row 6) - the two-line beat; completes only through walk_guider_ask's dismissal
    { "walk_reset",         UI_SETTINGS, 8, STOP_COMMENT },  // S8: the Reset row (row 8; was S6 at row 7) - the safe try-press stop: a guided press lands walk_reset_tried instead of a reset, and its dismissal completes the stop; a plain dismissal still completes it. v1.98.5: at every OTHER stop the same press is a cut-off-lock vector, answered with the same line through the locked show (no completion)
    { "walk_tour_row",      UI_SETTINGS, 9, STOP_COMMENT },  // S9: his tour row (row 9; was S7 at row 8) - the walk's last stop: its dismissal's advance folds the closing mark, and the closing sequence opens at that seam
};
static const PawnStopDef kPawnStopsG[] = {
    { "guide_preset",       UI_GRAPHICS, 0, STOP_TRY },      // G0: Preset (was stop 6) - the Graphics guide opens here
    { "guide_quality",      UI_GRAPHICS, 3, STOP_ACCIDENT }, // G1: Scene detail (was stop 7) - the accident's stop
    { "guide_looks",        UI_GRAPHICS, 10, STOP_TRY },     // G2: Renderer (was stop 8)
    { "walk_shadows_piece", UI_GRAPHICS, 1, STOP_TRY },      // G3: Piece shadows (was stop 9)
    { "walk_shadows_scene", UI_GRAPHICS, 2, STOP_TRY },      // G4: Scene shadows (was stop 10)
};

// A guide's static description: everything the shared machinery
// needs to run either guide without knowing which it is holding.
struct PawnGuideDef {
    int homePage;         // UI_SETTINGS / UI_GRAPHICS - every show of this guide homes here (§3.2)
    int owner;            // this guide's §7.1 parking-owner value (PAWN_OWNER_SETTINGS / PAWN_OWNER_GRAPHICS)
    int stopCount;        // PAWN_GUIDE_SETTINGS_STOPS / PAWN_GUIDE_GRAPHICS_STOPS
    int pastEnd;          // the past-end cursor (== stopCount)
    const PawnStopDef* stops;
    int* rec;             // the guide's packed record (&g_Pawn.guide / &g_Pawn.guidegfx)
    int* covered;         // the guide's covered record (&g_Pawn.covered / &g_Pawn.coveredgfx)
    const char* doneLine; // this guide's closing line ("guide_done" / "guide_done_gfx")
    const char* recommendLine; // the line THIS guide's close speaks to recommend the OTHER guide (§9)
    bool isSettings;
};
static_assert((int)(sizeof(kPawnStopsS) / sizeof(kPawnStopsS[0])) == PAWN_GUIDE_SETTINGS_STOPS,
              "kPawnStopsS must hold exactly PAWN_GUIDE_SETTINGS_STOPS stops");
static_assert((int)(sizeof(kPawnStopsG) / sizeof(kPawnStopsG[0])) == PAWN_GUIDE_GRAPHICS_STOPS,
              "kPawnStopsG must hold exactly PAWN_GUIDE_GRAPHICS_STOPS stops");
static PawnGuideDef kGuideS = { UI_SETTINGS, PAWN_OWNER_SETTINGS, PAWN_GUIDE_SETTINGS_STOPS, PAWN_GUIDE_SETTINGS_STOPS, kPawnStopsS, &g_Pawn.guide, &g_Pawn.covered, "guide_done", "guide_recommend_gfx", true };
static PawnGuideDef kGuideG = { UI_GRAPHICS, PAWN_OWNER_GRAPHICS, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_GUIDE_GRAPHICS_STOPS, kPawnStopsG, &g_Pawn.guidegfx, &g_Pawn.coveredgfx, "guide_done_gfx", "guide_recommend_settings", false };
static const PawnGuideDef& PawnGuideForPage(int page) { return page == UI_GRAPHICS ? kGuideG : kGuideS; }
static PawnGuideRt& PawnGuideRtFor(const PawnGuideDef& G) { return G.isSettings ? g_GuideRtS : g_GuideRtG; }
static int PawnGuideDefState(const PawnGuideDef& G) { return PawnGuideRecState(*G.rec); }
static int PawnGuideDefCursor(const PawnGuideDef& G) { return PawnGuideRecCursor(*G.rec); }

static const char* PawnGuideStopLineId(const PawnGuideDef& G, int stop) {
    if (G.isSettings && stop == PAWN_STOP_S_SCENE && (g_Pawn.covered & (1 << PAWN_STOP_S_SCENE))) return "walk_scene_again"; // the covered record chooses the scene stop's variant; the bit is stable while S3 pends (tour and guide never run at once)
    if (G.isSettings && stop == PAWN_STOP_S_LANGUAGE) { int home = g_GuideRtS.langOrigSet ? g_GuideRtS.langOrig : (g_Pawn.langHome>=0 ? g_Pawn.langHome : (g_Pawn.lang < 0 ? 0 : g_Pawn.lang)); return home == 1 ? "walk_language_ask_en" : "walk_language_ask_ar"; } // Step 3B: the language stop's ask names the language OTHER than the one the beat started under (its home) - keyed on the captured original, not the live value, so a flip that landed before the ask presented (or a reshow after one) cannot flip the variant mid-stop
    return G.stops[stop].lineId;
}

// The carry-on hold helpers, per guide (the budget semantics are
// §-unchanged: banked at every interruption seam, resumed at the
// restore, cleared by exhaustion in the line's presence, by the
// player's dismissal, or with the run's per-stop runtime).
// Batch 4B (D7): every hold helper guards BOTH bounds against
// the owning guide's stopCount - the old `stop >= 9` literal
// silently dropped S9's hold and would have done the same to
// any latched stop landing at index 9. S9 is COMMENT today and
// never latches, so behaviour is unchanged; the guard is now
// the guide's own domain.
static void PawnGuideHoldSet(PawnGuideRt& R, int stopCount, int stop, int totalMs, int nowMs) {
    if (stop < 0 || stop >= stopCount) return;
    R.stopHoldLeftMs[stop] = totalMs;
    R.stopHoldStampMs[stop] = nowMs;
    R.stopHoldTicking[stop] = true;
}
static void PawnGuideHoldBank(PawnGuideRt& R, int stopCount, int stop, int nowMs) {
    if (stop < 0 || stop >= stopCount) return;
    if (R.stopHoldLeftMs[stop] > 0 && R.stopHoldTicking[stop]) {
        int elapsed = nowMs - R.stopHoldStampMs[stop];
        if (elapsed < 0) elapsed = 0;
        R.stopHoldLeftMs[stop] -= elapsed;
        if (R.stopHoldLeftMs[stop] < 0) R.stopHoldLeftMs[stop] = 0;
    }
    R.stopHoldTicking[stop] = false;
}
static void PawnGuideHoldRearm(PawnGuideRt& R, int stopCount, int stop, int nowMs) {
    if (stop < 0 || stop >= stopCount) return;
    if (R.stopHoldLeftMs[stop] <= 0) return; // no hold stands: nothing to accumulate against
    R.stopHoldStampMs[stop] = nowMs;
    R.stopHoldTicking[stop] = true;
}
static void PawnGuideHoldClear(PawnGuideRt& R, int stopCount, int stop) {
    if (stop < 0 || stop >= stopCount) return;
    R.stopHoldLeftMs[stop] = 0;
    R.stopHoldTicking[stop] = false;
}
static bool PawnGuideHoldSatisfied(PawnGuideRt& R, int stopCount, int stop, int nowMs) {
    if (stop < 0 || stop >= stopCount) return true; // no hold can stand outside the guide's domain
    if (R.stopHoldLeftMs[stop] <= 0) return true;
    if (!R.stopHoldTicking[stop]) return false; // a standing budget with no presented stretch never ripens on its own
    return nowMs - R.stopHoldStampMs[stop] >= R.stopHoldLeftMs[stop];
}
static void PawnGuideResetStopRuntime(const PawnGuideDef& G, PawnGuideRt& R) {
    for (int i = 0; i < G.stopCount; i++) { R.stopPresented[i] = false; R.stopLatched[i] = false; R.stopDismissed[i] = false; R.stopHoldLeftMs[i] = 0; R.stopHoldStampMs[i] = 0; R.stopHoldTicking[i] = false; }
    R.lockedOwed = false; R.lockedOwedId = nullptr; R.lockedRestoreKind = GSHOW_NONE; R.lockedRestoreId = nullptr; R.lockedRestoreStop = -1; // a fresh run holds no cut-off lock bookkeeping either
    if (G.isSettings) { R.askPresented = false; R.askOwed = false; R.backOwed = false; R.resetTriedOwed = false;
        R.langStage = 0; R.langOrig = 0; R.langOrigSet = false; R.langFlipBanked = false; R.langSampleOwed = false; R.langReturnOwed = false; R.langHome = false; R.langDwellUntilMs = 0; R.langCarryStampMs = 0; R.langAskDismissedMs = 0; R.langNudgeDone = false; } // a fresh run holds neither the ask's bookkeeping nor a completion-owed line, nor the language beat's stage
    else R.budgetJokeOwed = false;
    PawnGuideClearInterrupt(R); // a fresh run holds no interrupted show (§8.5's named clears: a fresh start is one)
}

static void PawnGuideClearShow(PawnGuideRt& R) {
    R.show = GSHOW_NONE; R.showId = nullptr; R.showSeen = false; R.showStop = -1;
    R.suspended = false; R.suspendedMid = false;
    R.langCarryStampMs = 0; // a cleared show takes the auto-carry's clock with it: the next language line starts its own span
}

static bool PawnGuideSpeakAs(PawnGuideRt& R, int kind, const char* id, int nowMs) {
    if (!PawnSpeak(id, PRIO_TOUR, nowMs)) return false;
    R.show = kind; R.showId = id; R.showSeen = true;
    if (kind == GSHOW_ASK) R.askPresented = true; // §8.3: the ask has been presented in this run - the reaction may arm off it
    return true;
}
static bool PawnGuideReshowAs(PawnGuideRt& R, int kind, const char* id, int nowMs) {
    if (!PawnReshowCompleted(id, PRIO_TOUR, nowMs)) return false;
    R.show = kind; R.showId = id; R.showSeen = true;
    if (kind == GSHOW_ASK) R.askPresented = true;
    return true;
}
static bool PawnGuideSpeakStop(const PawnGuideDef& G, PawnGuideRt& R, int stop, int nowMs) {
    if (G.isSettings && stop == PAWN_STOP_S_LANGUAGE && !R.langOrigSet) { R.langOrig = g_Pawn.langHome>=0 ? g_Pawn.langHome : (g_Pawn.lang < 0 ? 0 : g_Pawn.lang); R.langOrigSet = true; if (g_Pawn.langHome>=0 && g_Pawn.lang!=R.langOrig) R.langFlipBanked=true; } // Step 3B: the language the beat must return to, captured BEFORE its ask resolves (the variant reads it); a flip that landed earlier captured it in the hook instead
    if (!PawnGuideSpeakAs(R, GSHOW_CHAPTER, PawnGuideStopLineId(G, stop), nowMs)) return false;
    R.showStop = stop;
    return true;
}
static bool PawnGuideReshowStop(const PawnGuideDef& G, PawnGuideRt& R, int stop, int nowMs) {
    if (!PawnGuideReshowAs(R, GSHOW_CHAPTER, PawnGuideStopLineId(G, stop), nowMs)) return false;
    R.showStop = stop;
    PawnGuideHoldBank(R, G.stopCount, stop, nowMs); // a reshow folds whatever stretch was presented into the hold's remaining budget - in the known paths the dismissal already cleared the hold (the bank is then a no-op); any path that restores a held line without a dismissal keeps the budget honest instead of dropping it
    PawnGuideHoldRearm(R, G.stopCount, stop, nowMs); // and the restored stretch starts accumulating against what remains
    return true;
}

// §6.4.7 (v1.97.0): the shared fit predicate - declared here,
// defined with the family layout section below (it consumes
// ComputePawnLayoutFamily and the bubble's wrap). Consulted by
// every family presenter BEFORE it speaks: the crossroads, the
// guides (fresh, resumed and restored presentations), tut_ended
// and the family reactions. Chip sets are named here so the
// presenters and the draw share one chip table (PawnChipDefsFor,
// with the predicate): the gate's stacking decision and the
// draw's stacked geometry come from the same source.
enum { PCHIPS_NONE = 0, PCHIPS_LANGUAGE, PCHIPS_DEFER, PCHIPS_OPTIN, PCHIPS_CROSSROADS, PCHIPS_OFFER };
static bool PawnFamilyPresentationFits(int homePage, const char* lineId, int chipSet);
static bool PawnCrossroadsStageFree(); // the crossroads section, below - the guide service's pending-restoration retry (§6.4.8) consults it for a free stage

// §6.4.7: the restoration paths present without PawnSpeak(), so
// the gate wraps the reshows themselves. A gated reshow that the
// fit predicate refuses never reaches PawnReshowCompleted; the
// caller's seam decides what the failure means (the resume seam
// keeps the show suspended; the dismissal seam arms §6.4.8).
// Every show of a guide homes on that guide's page (§3.2 - the
// per-stop page lookup and the joke_budget special case of the
// unified build are subsumed: each joke's home is its guide's
// page, §6.2).
static bool PawnGuideReshowAsGated(const PawnGuideDef& G, PawnGuideRt& R, int kind, const char* id, int nowMs) {
    if (!PawnFamilyPresentationFits(G.homePage, id, kind == GSHOW_OFFER ? PCHIPS_OFFER : PCHIPS_NONE)) return false;
    return PawnGuideReshowAs(R, kind, id, nowMs);
}
static bool PawnGuideReshowStopGated(const PawnGuideDef& G, PawnGuideRt& R, int stop, int nowMs) {
    if (!PawnFamilyPresentationFits(G.homePage, PawnGuideStopLineId(G, stop), PCHIPS_NONE)) return false;
    return PawnGuideReshowStop(G, R, stop, nowMs);
}

static bool PawnFamilyLayoutViable(int w, int h, int kind); // the family layout section, below - the guide services consult it
static void PawnFamilyReactionPresent(const char* lineId, int homePage, int nowMs); // the Stage 3 family-reaction path (§9.6), with the family layout section below - the observation notes up here deliver through it
static void PawnFamilyAmbientPresent(const char* lineId, int homePage, int nowMs); // the fiddle pair's ambient-governed sibling of the above
static void PawnFamilyReactionStop(); // stops a presenting family reaction by its own state - silence and Reset call it before any generic stop

// The show-home boundary (fix round 2, P2): a show carried to the
// wrong family page by a hop no tick has observed yet must not
// surface there - drawing and clicking happen between ticks, and
// the coordinator's suspension runs on a tick. With per-guide
// show state the question becomes: does the LIVE dialogue belong
// to the OTHER guide's show? If it does, this page is not its
// home and neither its bubble nor its chips answer here. This
// page's own guide's show is home by construction. The FIGURE's
// presence is not this gate's business - he may stand on both
// family pages while a guide runs; he may not speak, or be
// answered, from a page that does not own the show. With no
// foreign show live there is nothing to gate. This composes with
// the coordinator's suspension (the state cleanup) and with the
// presence rules.
static bool PawnGuideShowAtHome() {
    const PawnGuideRt& other = (ui == UI_GRAPHICS) ? g_GuideRtS : g_GuideRtG;
    if (other.show != GSHOW_NONE && g_Dlg.active && g_Dlg.line && other.showId && strcmp(g_Dlg.line->id, other.showId) == 0) return false;
    return true;
}

// One guide's presentation dies; its PROGRESS is untouched.
// Shared by silence (the switch-off, both guides), that guide
// row's End and the reset's runtime clear. The stop is by the
// guide's OWN show state: the live dialogue is stopped only when
// it is this guide's show line - never the other guide's (the
// unified build's line-prefix test could not tell the two
// guides' lines apart; the show machine can, and I1 requires it).
static void PawnGuideStopPresentationFor(const PawnGuideDef& G, PawnGuideRt& R) {
    if (g_Dlg.active && g_Dlg.line && R.showId && strcmp(g_Dlg.line->id, R.showId) == 0) PawnDialogueStop();
    PawnGuideClearShow(R);
    PawnGuideClearPendingRestore(R); // §6.4.8: the pending restoration is presentation state - silence and the guide row's End clear it (PawnGuideClearShow above deliberately does not)
    if (G.isSettings) { R.offerUp = false; R.laterOwed = false; }
}
static void PawnGuideStopPresentation() {
    PawnGuideStopPresentationFor(kGuideS, g_GuideRtS);
    PawnGuideStopPresentationFor(kGuideG, g_GuideRtG);
}

static void PawnGuideRuntimeResetFor(const PawnGuideDef& G, PawnGuideRt& R) {
    PawnGuideClearShow(R);
    PawnGuideClearPendingRestore(R); // §6.4.8: Reset clears the pending restoration with the rest of the runtime
    PawnGuideResetStopRuntime(G, R); // a fresh run forgets which stops were presented, latched or dismissed (and clears the §8 runtime with it)
    PawnGuideClearInterrupt(R); // §8.5: Reset's runtime clear is one of the record's named clearing call sites
    R.backOwed = false; // §8.3: Reset is one of the reaction's named exits (the Settings guide's field; inert on the Graphics guide's)
    R.offerUp = false;
    R.laterOwed = false;
    R.potatoOwed = false;
    R.accidentTried = false;
    R.accidentLineDone = false;
    R.doneSpoken = false;
    R.rowEndArmed = false;
}
static void PawnGuideRuntimeReset() {
    PawnGuideRuntimeResetFor(kGuideS, g_GuideRtS);
    PawnGuideRuntimeResetFor(kGuideG, g_GuideRtG);
    g_GuideFocusPage = 0;
    g_GuideFocusRow = -1;
}

// §3.3's boundary operation, shared by the page-hop and
// family-exit seams in the tick: suspend THIS guide's live show
// where it stands - bank its hold, record the mid-delivery
// verdict, stop the dialogue. A show whose line was already
// dismissed is NOT suspended: its dismissal processing simply
// waits for the return to its home page. The owning guide's
// PERSISTED state is never written here - suspension is
// runtime-only, as today.
static void PawnGuideSuspendLiveShow(const PawnGuideDef& G, PawnGuideRt& R, int nowMs) {
    if (R.show == GSHOW_NONE) return;
    if (!g_Dlg.active || !g_Dlg.line || !R.showId || strcmp(g_Dlg.line->id, R.showId) != 0) return;
    if (R.show == GSHOW_CHAPTER && R.showStop >= 0 && R.showStop < G.stopCount) PawnGuideHoldBank(R, G.stopCount, R.showStop, nowMs);
    R.suspendedMid = !g_Dlg.complete;
    R.suspended = true;
    PawnDialogueStop();
}

// Wave 2 (§8.5): the switch-off capture for ONE guide - reads
// that guide's live presentation state exactly as the switch-off
// finds it and (re)captures the components it actually
// interrupts. PawnSilence runs it for both guides (the §3.3
// coordinator's capture event); components a silence does not
// touch are retained verbatim.
static void PawnGuideCaptureInterruptFor(const PawnGuideDef& G, PawnGuideRt& R, int nowMs) {
    if (R.show != GSHOW_NONE) {
        // the show component - with its delivery state read from
        // the LIVE state, never inferred from a stopped dialogue:
        // a suspended show's verdict comes from the suspension
        // state itself (silence is about to stop the dialogue,
        // and a stopped dialogue reads as neither active nor
        // complete)
        R.interrupt.hasShow = true;
        R.interrupt.showKind = R.show;
        R.interrupt.showId = R.showId;
        R.interrupt.showStop = R.showStop;
        if (R.show == GSHOW_CHAPTER && R.showStop >= 0 && R.showStop < G.stopCount) PawnGuideHoldBank(R, G.stopCount, R.showStop, nowMs); // the capture banks the presented stretch into the hold's remaining budget - the §8.5 restore owes what is left (a show captured already-suspended was banked at its suspension; the bank is then a no-op)
        if (R.suspended) {
            R.interrupt.delivery = GINT_DELIVERY_SUSPENDED;
            R.interrupt.suspendedMid = R.suspendedMid;
        } else if (g_Dlg.active && g_Dlg.line && R.showId && strcmp(g_Dlg.line->id, R.showId) == 0) {
            R.interrupt.delivery = g_Dlg.complete ? GINT_DELIVERY_COMPLETED : GINT_DELIVERY_MID;
            R.interrupt.suspendedMid = false;
        } else {
            R.interrupt.delivery = GINT_DELIVERY_DISMISSED; // the show stands dismissed, its processing not yet run: it returns to that processing, never to a re-presentation
            R.interrupt.suspendedMid = false;
        }
    }
    if (R.pendingRestore) {
        // the pending-restoration component: adopted whole - the
        // record, not the §6.4.8 slot the silence path is about
        // to clear, carries it across the disabled interval
        R.interrupt.hasRestore = true;
        R.interrupt.restoreKind = R.pendingKind;
        R.interrupt.restoreId = R.pendingId;
        R.interrupt.restoreStop = R.pendingStop;
    }
    if (G.isSettings && R.laterOwed) R.interrupt.hasLater = true; // the owed-acknowledgement component, adopted before the stop clears the flag (the Settings guide's - guide_later is its line)
    PawnGuideInterruptSyncActive(R); // no show, no restoration, no owed acknowledgement: no record
}

// §9's recommendation condition, judged live at the closing
// slot: the OTHER guide is UNVISITED - state 0 (Not started)
// AND covered == 0. Started-and-ended (3), In progress (1),
// Completed (2) are all visited; so is state 0 with covered
// standing (the migration can produce it, and the player did
// cover those stops). Pure read: the recommendation writes
// nothing to the other guide, ever.
static bool PawnGuideRecommendOwed(const PawnGuideDef& G) {
    const PawnGuideDef& O = G.isSettings ? kGuideG : kGuideS;
    return PawnGuideRecState(*O.rec) == 0 && *O.covered == 0;
}

// Wave 2 (§9.4), the Graphics guide's: G1's disposition snapshot
// - the quality the player had at the moment G1 became pending
// decides the stop's case: above the minimum is Eligible, at it
// is Already Low. Written ONLY inside the checked transaction
// that lands the Graphics cursor on G1 (PawnGuideAdvanceStop),
// read at the stop, and cleared inside the stop's completion
// transactions - so no instant, in memory or on disk, has G1
// pending without its disposition.
static int PawnGuideStop7DispositionFor(int quality) { return quality > 0 ? 1 : 2; }

// The legacy initialization (§9.4): a record with G1 pending and
// NO disposition (guideacc 0 - a state only a file the guide
// never wrote can produce) is initialized by its first observer,
// from the quality that observer legitimately holds: the service
// from the current setting, the graphics note (and ui.cpp's
// consult) from the adjustment's qualityBefore - never from a
// value a change has already mutated. Runtime-only until the
// next checked save writes it.
static void PawnGuideEnsureStop7Disposition(int qualityHint) {
    if (PawnGuideGfxState() != 1 || PawnGuideGfxCursor() != 1) return;
    if (g_Pawn.guideacc != 0) return;
    g_Pawn.guideacc = PawnGuideStop7DispositionFor(qualityHint);
}

// The stop cursor's advance, one checked transaction (§5.2.2):
// the cursor advance and the completed stop's covered bit commit
// together or not at all - and the same transaction carries
// §9.4's disposition write when it lands the Graphics cursor on
// G1, and the disposition's clearing when it completes G1. A
// failed save rolls all three records back and the caller
// restores the dismissed line as a finished bubble, so the
// completion can be retried - a failed save never silently
// advances a guide. Landing on a guide's past-end cursor by
// advancing its LAST stop also sets the DONE marker in the same
// write (the closing mark's shape): only the Graphics guide can
// reach its past-end this way - the Settings guide's past-end
// comes through PawnGuideMarkClosing alone, its last stop never
// advancing through here.
static bool PawnGuideAdvanceStop(const PawnGuideDef& G, PawnGuideRt& R) {
    int prevRec = *G.rec;
    int prevCovered = *G.covered;
    int prevAcc = g_Pawn.guideacc;
    int prevQualityOwed = g_Pawn.qualityOwed; int prevQuality = settings.quality;
    int prevLangHome = g_Pawn.langHome;
    int stop = PawnGuideDefCursor(G);
    PawnGuideRecWrite(*G.rec, 1, stop + 1, false);
    *G.covered |= (1 << stop);
    if (!G.isSettings) {
        if (stop == PAWN_STOP_G_ACCIDENT) { g_Pawn.guideacc = 0; *G.rec &= ~PAWN_GUIDE_FLAG_OWED; if (g_Pawn.qualityOwed>=0) { settings.quality=g_Pawn.qualityOwed; g_Pawn.qualityOwed=-1; } } // Batch 2A D3: restore owed quality + clear record in same checked save; failure below rolls both back for retry
        else if (stop + 1 == 1) g_Pawn.guideacc = PawnGuideStop7DispositionFor(settings.quality); // G1 becomes pending: its disposition is written in this same transaction, from the quality at this moment
    }
    if (G.isSettings && stop == PAWN_STOP_S_LANGUAGE) g_Pawn.langHome = -1; // language stop complete: sample transaction closed in same save
    if (stop + 1 == G.pastEnd) *G.rec |= PAWN_GUIDE_FLAG_DONE;
    if (!SaveSettings()) { *G.rec = prevRec; *G.covered = prevCovered; g_Pawn.guideacc = prevAcc; g_Pawn.qualityOwed=prevQualityOwed; settings.quality=prevQuality; g_Pawn.langHome=prevLangHome; return false; }
    if (!G.isSettings && stop == 0 && !(*G.rec & PAWN_GUIDE_FLAG_JOKE_BUDGET)) R.budgetJokeOwed = true; // the budget joke rides G0's completion (its flag unset) - the presentations serve it ahead of G1. Set only on the committed advance: a failed save completes nothing and owes nothing
    return true;
}

// v1.98.2: S8's guided press (the owner's design). While the
// Settings guide stands at the Reset stop and its line has
// presented, activating the Reset row is HIS experiment, not the
// player's reset: the whole Pawn record is left untouched, no
// confirm window opens, no status is written - the tried line
// takes the stage (S7's two-line beat is the model: the second
// line replaces the first) and the stop completes at the tried
// line's dismissal, through the ordinary dismissal processing.
// Returns true when the press was the guide's; outside the gate
// (guide not running EFFECTIVELY, another stop, S8 not yet
// presented) the row is exactly itself - a press in the
// not-yet-presented gap is a REAL press, an accepted edge,
// recorded rather than silently extended. The gate reads the
// effective running state (fix round 1, P1): the persisted
// record stays In Progress while he is switched off and the
// per-stop presented flags survive silence, so consent + enabled
// are required here exactly as the guide service requires them
// at its own head - without them the interception stayed live
// while he was off and swallowed a real Reset.
static bool PawnGuideResetTriedPress() {
    PawnGuideRt& R = g_GuideRtS;
    if (PawnGuideState() != 1 || g_Pawn.consent != 1 || !g_Pawn.enabled || PawnGuideCursor() != PAWN_STOP_S_RESET || !R.stopPresented[PAWN_STOP_S_RESET]) return false;
    // fix round 1 (P2): a standing REAL arm dies at the
    // interception. The gap sequence - a real press arms the
    // window before the stop presents, the guided press lands
    // after - must not leave the old window live underneath the
    // experiment, where a later activation would read as its
    // confirmation. The note clears by the own-note discipline:
    // only while it still holds the exact confirm string (under
    // §10 the string is the derived condition's - dismiss-if-own
    // reaches the live transient, and the arm's STATE clear above
    // is what retires the condition itself).
    if (g_ResetConfirmUntilMs != 0) {
        g_ResetConfirmUntilMs = 0;
        PawnStatusDismissIfPost(POST_COND_RESET_ARM); // F6: reaches the transient store only - the arm STATE clear above is what retires the condition itself
    }
    if (R.show == GSHOW_RESET_TRIED || R.resetTriedOwed) return true; // his answer already stands (or is owed): a second press is not a new experiment - and never an arm
    if (R.interrupt.hasShow && R.interrupt.showKind == GSHOW_RESET_TRIED) return true; // fix round 1 (P2): the answer stands in the interruption record too - a switch-off captured the tried line before the return order could serve it; the press is consumed the same way, and the held component is left standing for its own resumption
    // the stop's own restoration machinery is superseded by the
    // press: the player has answered the stop another way, so a
    // pending restoration or a captured show naming THIS stop
    // must not resurrect its line over the tried line
    if (R.pendingRestore && R.pendingKind == GSHOW_CHAPTER && R.pendingStop == PAWN_STOP_S_RESET) PawnGuideClearPendingRestore(R);
    if (R.interrupt.hasShow && R.interrupt.showKind == GSHOW_CHAPTER && R.interrupt.showStop == PAWN_STOP_S_RESET) { R.interrupt.hasShow = false; PawnGuideInterruptSyncActive(R); }
    if (R.interrupt.hasRestore && R.interrupt.restoreKind == GSHOW_CHAPTER && R.interrupt.restoreStop == PAWN_STOP_S_RESET) { R.interrupt.hasRestore = false; PawnGuideInterruptSyncActive(R); } // fix round 1 (P2): the record's RESTORE component can name this stop the same way - a silence adopts a standing pending restoration into it, and on return it would re-arm (service step 1) and compete with the tried line. Components naming anything else - another stop's restoration, the owed acknowledgement - are not this stop's to clear and stand untouched
    PawnDialogueStop();
    PawnGuideClearShow(R); // the stop's show - up, suspended or dismissed-unprocessed - is replaced whole
    if (PawnFamilyPresentationFits(UI_SETTINGS, "walk_reset_tried", PCHIPS_NONE)
        && PawnGuideSpeakAs(R, GSHOW_RESET_TRIED, "walk_reset_tried", g_LastTickMs)) {
        R.showStop = 8;
        return true;
    }
    R.resetTriedOwed = true; // unfit (or the stage refused): the answer is owed, and the presentations retry it ahead of S9
    return true;
}

// v1.98.5 (the owner's ruling at his v1.98.4 re-play): while a
// guide is explaining, nothing that can cut him off or close
// him works - the Off switch, the Reset, the tour's start, his
// own End, the page's Back. Starting the guide was the player's
// free choice, the guides are short, and he finishes first.
// The press is consumed here and he answers with the vector's
// own line; the show he was in the middle of is owed back after
// the answer (its identity rides in the locked bookkeeping and
// its restoration is armed at the answer's dismissal, so the
// answer always presents first). A press landing while the
// answer already stands - or is owed - is consumed silently:
// it is not a new event. Returns false only when this guide is
// not the one explaining (the caller then applies its own
// discipline for the other guide's run, if any).
// PawnGuideLockedCaptureShow (fix round 3): preserve the guide's
// standing show into the locked restoration fields, banking its
// reading hold first (a CHAPTER banks by its stop; the potato
// banks stop 1, the fused hold's owner whatever showStop says -
// the same banking as the suspension and capture seams, review
// P2-1), and clear the live show bookkeeping. Used at a preempt
// (the dialogue is then stopped) and at a foreign tenant (the
// dialogue is NOT ours to stop - but the show may not stay live
// either: the moment the tenant leaves, the dismissal seam would
// read the standing show's inactivity as its dismissal and
// consume it, a chapter advancing unseen - review P2-2
// continued). The locked answer's dismissal arms this
// restoration and the show returns whole.
static void PawnGuideLockedCaptureShow(const PawnGuideDef& G, PawnGuideRt& R) {
    if (R.show == GSHOW_CHAPTER && R.showStop >= 0 && R.showStop < G.stopCount) PawnGuideHoldBank(R, G.stopCount, R.showStop, g_LastTickMs);
    else if (R.show == GSHOW_POTATO) PawnGuideHoldBank(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT, g_LastTickMs);
    R.lockedRestoreKind = R.show; R.lockedRestoreId = R.showId; R.lockedRestoreStop = R.showStop;
    PawnGuideClearShow(R);
}

static bool PawnGuideLockedReact(const PawnGuideDef& G, PawnGuideRt& R, const char* lineId) {
    if ((G.isSettings ? PawnGuideState() : PawnGuideGfxState()) != 1) return false;
    if (g_Pawn.consent != 1 || !g_Pawn.enabled) return false; // while he is OFF the vectors are themselves again (the TRYPRESS-OFF discipline): the lock binds a speaking guide, not a silenced record
    if (R.suspended) return true; // a captured guide's press is consumed silently - the answer is owed to the return, and the suspension's bookkeeping is not a stage to speak over
    if (R.show == GSHOW_LOCKED || R.lockedOwed) return true; // his answer already stands (or is owed)
    if (R.interrupt.hasShow && R.interrupt.showKind == GSHOW_LOCKED) return true; // the answer stands in the interruption record too, as at the tried press
    // Stage ownership is established BEFORE anything is stopped
    // (fix round, review P2-2): the active dialogue is this
    // guide's own show only when its line identity matches
    // R.showId AND no family reaction is presenting - reactions
    // are identified by STATE, never by line ID (the family
    // section's doctrine: one reaction still reuses a guide
    // chapter line ID, guide_potato, and no guide consumer may
    // mistake it for a chapter; the stop tables hold no
    // guide_potato chapter - G1's lines are guide_quality and
    // guide_potato_chapter - but the state test makes the
    // identity collision-proof regardless, fix round 3). Any
    // other tenant - a family reaction presenting over a
    // displaced show of ours, a pairing the presenters'
    // stage-busy gates make unreachable in honest play - keeps
    // its dialogue untouched: the answer is owed behind it, and
    // the tenant's own return machinery owns the stage until it
    // frees.
    bool stageOurs = R.show != GSHOW_NONE && g_Dlg.active && g_Dlg.line && R.showId
                     && strcmp(g_Dlg.line->id, R.showId) == 0 && !g_FamReact.active;
    if (g_Dlg.active && !stageOurs) {
        // The tenant keeps its dialogue - but our own show may
        // not stay LIVE behind it (fix round 3, review P2-2
        // continued): the moment the tenant leaves, the
        // dismissal seam would read the standing show's
        // inactivity as its dismissal and consume it unseen.
        // The show is preserved as a restoration instead -
        // captured, banked, cleared - and returns whole after
        // the owed answer is dismissed.
        if (R.show != GSHOW_NONE) PawnGuideLockedCaptureShow(G, R);
        R.lockedOwed = true; R.lockedOwedId = lineId;
        return true;
    }
    if (R.show != GSHOW_NONE) {
        // Bank the interrupted show's reading hold before it
        // goes down (fix round, review P2-1): the hold helpers
        // count only presented time, and the answer's display
        // is not the show's presentation - the suspension and
        // capture seams bank the same way, and the restoration
        // re-arms what is left. The potato's hold belongs to
        // stop 1 whatever showStop says.
        PawnGuideLockedCaptureShow(G, R);
        PawnDialogueStop();
        // the interrupted show is replaced whole; it returns through the restoration armed at the answer's dismissal
    }
    if (!g_Dlg.active && PawnFamilyPresentationFits(G.homePage, lineId, PCHIPS_NONE)
        && PawnGuideSpeakAs(R, GSHOW_LOCKED, lineId, g_LastTickMs)) {
        R.showStop = -1;
        return true;
    }
    R.lockedOwed = true; R.lockedOwedId = lineId; // unfit (or the stage refused): the answer is owed, and the presentations retry it ahead of the pending stop
    return true;
}

// v1.98.5: the family pages' Back (and Esc, which calls it) -
// leaving a page whose guide is explaining cuts him off
// mid-sentence, so it does not work either: he finishes first,
// and the press is answered on the page. ui.cpp's Back
// functions consult this and stay put when it answers true.
bool PawnGuideLockedLeave(int page) {
    if (page == UI_SETTINGS) return PawnGuideLockedReact(kGuideS, g_GuideRtS, "guide_locked_back");
    if (page == UI_GRAPHICS) return PawnGuideLockedReact(kGuideG, g_GuideRtG, "guide_locked_back");
    return false;
}

// (The closing mark - FLAG_DONE established before guide_done
// is delivered, tut_done's discipline - rides the LAST stop's
// advance: PawnGuideAdvanceStop folds it into the same checked
// transaction as the cursor and the stop's covered bit. Until
// Step 3B that stop was S8 and its ask's dismissal ran a bespoke
// mark, PawnGuideMarkClosing; Step 3B's language stop owned the
// seam while it stood last, through the ordinary advance; the
// expansion's Step 3 reorder made the tour stop (S9) last, and
// the seam is the plain last-stop advance again - the shape the
// Graphics guide always had.)

// The completion transaction, per guide: state Naturally
// Completed, cursor at its past-end, the accident flags cleared
// and natural_ever set - all in the one checked write (the
// tour's completion shape). §7.1's Release rides in the same
// transaction: a standing SUSPENDED clears - and the parking
// owner resets to NONE - ONLY when the stored owner is THIS
// guide (or the NONE fallback); a non-matching completion leaves
// both bit-for-bit untouched, including when the non-parking
// guide completes first. A failed save rolls BOTH records back
// whole.
static bool PawnGuideComplete(const PawnGuideDef& G, PawnGuideRt& R) {
    int prev = *G.rec;
    int prevBeat = g_Pawn.beat;
    PawnGuideRecWrite(*G.rec, 2, G.pastEnd, true); // the cursor REMAINS at its past-the-end value - §5.2.5 stage 3
    *G.rec |= PAWN_GUIDE_FLAG_NATURAL;
    PawnGuideReleaseSuspension(G.owner);
    if (!SaveSettings()) { *G.rec = prev; g_Pawn.beat = prevBeat; return false; }
    PawnGuideClearInterrupt(R); // §8.5: the guide leaves In progress - the record's named exit clear
    R.backOwed = false; // §8.3: the walk's completion is one of the reaction's named exits (the Settings guide's field; inert on the Graphics guide's)
    return true;
}

// A guide's fresh start, shared by its row's Start/Replay, the
// offer's Now answer (the Settings guide) and the crossroads'
// guide answer: the fresh-run write (state In progress at stop
// 0, accident/done flags reset; the offer, the joke flags and
// natural_ever are history and stay) plus §7.1's Bind - a
// PENDING parking owner rebinds to this guide in the start's own
// transaction. The caller saves (each start site folds the write
// into its own checked transaction and rolls back on failure);
// this helper performs the record writes and the new run's
// session resets, which the caller runs only on success where
// the baseline did.
static void PawnGuideFreshStartWrite(const PawnGuideDef& G) {
    PawnGuideRecWrite(*G.rec, 1, 0, true);
    PawnGuideBindPending(G.owner);
}
static void PawnGuideFreshStartRuntime(const PawnGuideDef& G, PawnGuideRt& R) {
    PawnGuideResetStopRuntime(G, R); // the new run's per-stop bookkeeping starts clean
    R.accidentTried = false; R.potatoOwed = false; R.accidentLineDone = false; // the accident's session bookkeeping belongs to the run that just ended (the Graphics guide's fields; inert on the Settings guide's)
    R.doneSpoken = false;
    R.rowEndArmed = false;
}

// Step 3B: the language row's flip note. PawnSettingsRowAdjust
// calls it after the row's checked save lands, with the value
// the flip came FROM and the one it landed on. It speaks only
// to the Settings guide standing at its language stop (the same
// effective-running gate as the Reset stop's press); at any
// other time a language change is the player's own business and
// the beat hears nothing. A flip before the ask has presented
// still counts (the owner's out-of-order rule): the original is
// captured from the flip's own starting value, the ask still
// presents and is dismissed, and only then does the sample
// play.
static void PawnGuideLanguageFlipped(int prevLang, int newLang) {
    PawnGuideRt& R = g_GuideRtS;
    if (PawnGuideState() != 1 || g_Pawn.consent != 1 || !g_Pawn.enabled || PawnGuideCursor() != 6) return;
    if (!R.langOrigSet) { R.langOrig = g_Pawn.langHome>=0 ? g_Pawn.langHome : (prevLang < 0 ? 0 : prevLang); R.langOrigSet = true; }
    if (R.langStage == 0) {
        R.langFlipBanked = (newLang != R.langOrig); // a flip back home before the sample un-asks the beat: the player stands where they started, and the ask means nothing until they leave it again
        R.langHome = !R.langFlipBanked;
        if (R.langFlipBanked && R.stopDismissed[PAWN_STOP_S_LANGUAGE]) { R.langStage = 1; R.langSampleOwed = true; }
    } else if (R.langStage == 1) {
        R.langHome = (newLang == R.langOrig); // the player returned it themselves: the return line will need no write of its own
    }
    // stage 2: the return already landed - a further flip is the player's settled choice, and the beat does not chase it
}

// The guide's change note: ui.cpp calls it from exactly the
// PawnNoteFamilyAdjusted call sites (plus, through
// PawnNoteResolutionCommitted, the resolution-commit sites), with
// the raw page/row of the verified change. The note routes BY
// PAGE (§3.2): a Settings change notes the Settings guide's
// pending stop, a Graphics change the Graphics guide's. Wave 2
// (§5.2.2): the judgement is ROW EQUALITY - the change completes
// a TRY stop when its (page, row) IS the pending stop's own
// (page, row); the service then completes the stop behind the
// same checked advance a dismissal performs for COMMENT stops.
// G1 is the named exception: it is not judged here at all (its
// Scene detail row reaches this note too, through the same call
// site) - it is judged by value through PawnNoteGraphicsAdjusted
// (§9). v1.98.3: the latch arms when the stop becomes PENDING
// (the cursor's arrival), NOT when its line presents - the
// change is banked against the line, never a skip past it; the
// carry-on still requires the line FULLY DELIVERED before the
// stop completes (the service's gate). The gates below are the
// service's own: a change landing before the guide starts, while
// he is switched off, or while the show stands suspended counts
// for nothing - and row equality already confines the latch to
// the pending stop, so a change aimed at a FUTURE stop's row
// banks nothing for it either.
void PawnNoteGuideChanged(int page, int row) {
    const PawnGuideDef& G = PawnGuideForPage(page);
    PawnGuideRt& R = PawnGuideRtFor(G);
    if (PawnGuideDefState(G) != 1) return;
    if (g_Pawn.consent != 1 || !g_Pawn.enabled || R.suspended) return; // the service's gates, as at PawnGuideResetTriedPress: off or suspended, the change is not the guide's to count
    int cursor = PawnGuideDefCursor(G);
    if (cursor < 0 || cursor >= G.stopCount) return;
    if (G.stops[cursor].kind != STOP_TRY) return; // COMMENT stops complete on dismissal; G1 is value-judged elsewhere
    if (G.stops[cursor].page != page || G.stops[cursor].row != row) return; // only the pending stop's own row counts
    R.stopLatched[cursor] = true; // v1.98.3: armed at pending - no presented gate stands here any more
}

// Wave 2 (§5.3): the anchor marker's exports, and no more: the
// CURRENT page's guide's pending stop (page, row) - the row reads
// -1 when no stop is pending, that guide is not running, its
// show is suspended, or the stop's line has not been presented in
// this run yet (§5.3.2: the marker exists to point at what the
// player was just told to try; before the first presentation
// there is nothing to point at) - and whether the pending stop's
// line is currently the active dialogue (the marker's full-alpha
// condition; for S7, either of its two lines).
int PawnGuidePendingRow() {
    const PawnGuideDef& G = PawnGuideForPage(ui);
    const PawnGuideRt& R = PawnGuideRtFor(G);
    if (PawnGuideDefState(G) != 1 || R.suspended) return -1;
    int cursor = PawnGuideDefCursor(G);
    if (cursor < 0 || cursor >= G.stopCount) return -1;
    if (!R.stopPresented[cursor]) return -1;
    return G.stops[cursor].row;
}
int PawnGuidePendingRowPage() {
    const PawnGuideDef& G = PawnGuideForPage(ui);
    const PawnGuideRt& R = PawnGuideRtFor(G);
    if (PawnGuideDefState(G) != 1 || R.suspended) return 0;
    int cursor = PawnGuideDefCursor(G);
    if (cursor < 0 || cursor >= G.stopCount) return 0;
    if (!R.stopPresented[cursor]) return 0;
    return G.homePage;
}
bool PawnGuidePendingLineActive() {
    const PawnGuideDef& G = PawnGuideForPage(ui);
    const PawnGuideRt& R = PawnGuideRtFor(G);
    if (PawnGuideDefState(G) != 1) return false;
    int cursor = PawnGuideDefCursor(G);
    if (cursor < 0 || cursor >= G.stopCount) return false;
    if (!g_Dlg.active || !g_Dlg.line) return false;
    if (R.show == GSHOW_CHAPTER && R.showStop == cursor
        && strcmp(g_Dlg.line->id, PawnGuideStopLineId(G, cursor)) == 0) return true;
    if (G.isSettings && cursor == PAWN_STOP_S_OFF && R.show == GSHOW_ASK && strcmp(g_Dlg.line->id, "walk_guider_ask") == 0) return true; // S7's second line is the stop's line too
    return false;
}

// The quality accident (G1): at its stop's presentation the
// Graphics guide sets Scene detail to Low itself, in ONE checked
// transaction with the accident + restoration-owed flags - the
// music accident's shape, on a setting instead of a toggle. Wave
// 2 (§9.4): whether it may perform at all is decided ONLY by the
// persisted disposition snapshot, never by the quality at
// presentation time - the disposition said Eligible when the
// stop became pending, or the accident never performs. A failed
// save rolls both the record and the setting back and the stop
// proceeds as a plain TRY stop.
static void PawnGuidePerformAccident() {
    PawnGuideRt& R = g_GuideRtG;
    if (R.accidentTried) return;
    R.accidentTried = true;
    if (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) return; // already handled (a restart found the flag standing): performed, and the setting on disk is already Low - or forestalled, and the player's own value stands. Either way it must not perform now
    PawnGuideEnsureStop7Disposition(settings.quality); // the legacy initialization: the service is an observer too (§9.4)
    if (g_Pawn.guideacc != 1) return; // not Eligible: the Already-Low case never performs, whatever the current quality reads
    if (settings.quality <= 0) return; // the snapshot said Eligible but the setting already sits at the bottom (a change since would have forestalled, so honest play cannot reach this): nothing to perform, nothing owed - the stop proceeds plain
    int prevGuide = g_Pawn.guidegfx;
    int prevQuality = settings.quality;
    int prevOwed = g_Pawn.qualityOwed;
    g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_ACCIDENT | PAWN_GUIDE_FLAG_OWED;
    g_Pawn.qualityOwed = prevQuality; // Batch 2A M10: owed value persisted with accident; prior Low never reaches here (no-op)
    settings.quality = 0;
    if (!SaveSettings()) { g_Pawn.guidegfx = prevGuide; settings.quality = prevQuality; g_Pawn.qualityOwed=prevOwed; return; }
    g_LastEventSource = PAWN_SRC_TUTORIAL; // provenance: this change is his, not the player's - the notes below key off exactly that distinction
}

// Wave 2 (§9.4): ui.cpp's GraphicsAdjust consults BEFORE it
// saves (and, on a forestall, instead of saving plainly). The
// consult also performs the legacy disposition initialization
// from the adjustment's qualityBefore where the record lacks
// one - the adjustment seam is one of the disposition's named
// first observers. (The consult's NAME keeps its Wave 2 form;
// its stop is the Graphics guide's G1 now.)
int PawnGuideStop7Case(int qualityBefore) {
    if (PawnGuideGfxState() != 1 || PawnGuideGfxCursor() != 1) return 0;
    if (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) return 0; // the accident already performed (or a forestall already committed): changes are just play
    PawnGuideEnsureStop7Disposition(qualityBefore);
    if (g_Pawn.guideacc == 1) return 1; // Eligible, accident not yet performed: a quality move forestalls the stop
    if (g_Pawn.guideacc == 2) return 2; // the plain Already-Low case: the ordinary save stands; PawnNoteGraphicsAdjusted judges the change
    return 0;
}

// Wave 2 (§9.4): the forestall's ONE checked transaction - the
// forestall disposition (ACCIDENT set, OWED clear: the accident
// never performed), the cursor advance, G1's covered bit and the
// disposition's clearing commit together or not at all, in the
// single save ui.cpp substitutes for its plain one. The new
// quality is NOT persisted independently first: on failure the
// caller restores the whole pre-adjustment settings state and
// the adjustment is refused whole.
bool PawnGuideForestallCommit() {
    if (PawnGuideGfxState() != 1 || PawnGuideGfxCursor() != 1) return false;
    int prevGuide = g_Pawn.guidegfx;
    int prevCovered = g_Pawn.coveredgfx;
    int prevAcc = g_Pawn.guideacc;
    PawnGuideGfxWrite(1, 2, false);
    g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_ACCIDENT; // OWED stays clear - the distinguisher: the accident was handled without performing
    g_Pawn.coveredgfx |= (1 << 1);
    g_Pawn.guideacc = 0; int prevOwedF=g_Pawn.qualityOwed; g_Pawn.qualityOwed=-1; // explicit choice supersedes
    if (!SaveSettings()) { g_Pawn.guidegfx = prevGuide; g_Pawn.coveredgfx = prevCovered; g_Pawn.guideacc = prevAcc; g_Pawn.qualityOwed=prevOwedF; return false; }
    g_GuideRtG.accidentTried = true; // the latch is set only once the transaction has COMMITTED (fix round, HOLD P1): set before the save, it survived a failed save as an uncommitted runtime outcome - the record rolled back but the latch did not, and the Eligible accident stayed suppressed for the rest of the process
    return true;
}

int PawnQualityOwedClearForExplicitChoice() { int prev=g_Pawn.qualityOwed; g_Pawn.qualityOwed=-1; return prev; } // Batch 2A D3
void PawnQualityOwedRestore(int v) { g_Pawn.qualityOwed=v; }
void PawnNoteSettingsFocus(int page, int row) {
    int prevPage = g_GuideFocusPage, prevRow = g_GuideFocusRow;
    g_GuideFocusPage = page;
    g_GuideFocusRow = row;
    // Stage 3's focus reactions (the off switch, the Reset row):
    // observed on the focus EDGE onto the row - focus is a level
    // for the guide, an event for these. They live outside the
    // guide (a focus that belongs to a running chapter never
    // feeds them) and under the §2 item 9 gate: while he is off,
    // a focus is neither observed nor latch-consumed. v1.98.2:
    // each is a LAUNCH one-shot (g_OffReactSeen /
    // g_ResetReactSeen, consumed at observation - spent even if
    // the layout then refuses delivery, the collapsed-layout
    // ruling) - the per-visit budgets they replaced re-armed on
    // every return to the family, and the same line greeted
    // every return hover. Nothing in-session re-arms them, a
    // Guider Reset included (fix round 1, P1).
    if (page == prevPage && row == prevRow) return; // not a new focus
    if (!PawnAmbientGate()) return;
    if (PawnGuideState() == 1 || PawnTourStateOn()) return; // outside the guide only; the tour exclusion likewise (§8.8: EFFECTIVE - a suspended tour does not exclude the reactions; the suspended-offer window behaves as an ordinary offer-due visit)
    if (PawnTarget2ForRow(page, row) == PGT_GUIDE_RESET) {
        if (g_ResetReactSeen) return; // this session's one shot is spent
        g_ResetReactSeen = true; // consumed at observation, delivery or not
        PawnFamilyReactionPresent("react_reset", UI_SETTINGS, g_LastTickMs);
    } else if (PawnTargetForRow(page, row) == PGT_GUIDE_OFFSWITCH) {
        if (g_OffReactSeen) return;
        g_OffReactSeen = true; // consumed at observation, delivery or not
        PawnFamilyReactionPresent("react_offswitch", UI_SETTINGS, g_LastTickMs); // the reaction has its OWN line ID (§3.2): inside the guide, chapter 9 keeps guide_offswitch, where "I am showing it to you" is true; its identity is the reaction state, never the ID
    }
}

// A completed Graphics adjustment (ui.cpp's GraphicsAdjust,
// player path only). The guide's quality chapter judges the
// change by VALUE - a preset change counts when it moves
// quality - and only a PLAYER change counts: the accident's own
// write never passes through here (it saves directly, tagged
// Tutorial at its site).
void PawnNoteGraphicsAdjusted(int source, int qualityBefore, int qualityAfter) {
    if (source != PAWN_SRC_PLAYER) return;
    // Stage 3's potato reaction (§4): the player set quality to
    // its minimum - observed by VALUE, so a preset landing on the
    // minimum counts, judged outside the Graphics guide only (its
    // habitat now, Separation §6.2; the accident's own write the accident's own write
    // never reaches this note at all). Once per session.
    if (PawnGuideGfxState() != 1 && !PawnTourStateOn() && PawnAmbientGate()
        && qualityAfter == 0 && qualityBefore != qualityAfter && !g_PotatoSeen) {
        g_PotatoSeen = true; // consumed at observation, delivery or not
        PawnFamilyReactionPresent("guide_potato", UI_GRAPHICS, g_LastTickMs); // the reaction REUSES the chapter's line ID (§7); its identity is the reaction state, never the ID
    }
    if (PawnGuideGfxState() != 1 || PawnGuideGfxCursor() != 1) return; // G1 pends (the unified build's stop 7)
    if (qualityBefore == qualityAfter) return;
    // Wave 2 (§9): stop 7 is judged by VALUE here, and its cases
    // are read off the persisted disposition, never off the
    // quality's current value alone.
    PawnGuideEnsureStop7Disposition(qualityBefore); // §9.4: this note is one of the disposition's named first observers - a legacy record initializes from THIS adjustment's before-value, never from the value the change already wrote
    if (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) {
        // v1.98.5 (the owner's re-play of v1.98.4): the potato
        // line is a REQUEST - "change it to anything. Even
        // back." - so a player change while it is outstanding
        // is its completion under the carry-on law, not "just
        // play": the latch arms (behind the plain case's gates,
        // below) and the potato retires by itself once it has
        // finished delivering. The dismissal remains as the
        // fallback for a player who never changes it. Before
        // v1.98.5 completion rode the dismissal alone, and the
        // asked-for change visibly did nothing. (A forestall
        // already committed and advanced the stop never reaches
        // here: the cursor check above has already returned.)
        if (g_Pawn.consent == 1 && g_Pawn.enabled && !g_GuideRtG.suspended) g_GuideRtG.stopLatched[PAWN_STOP_G_ACCIDENT] = true;
        return;
    }
    if (g_Pawn.guideacc == 1 && !g_GuideRtG.accidentTried) return; // Eligible and unperformed: this change is the forestall, and its unified commit inside GraphicsAdjust owns it - it either already advanced the stop (the cursor check above) or refused the adjustment whole (in which case this note never ran)
    // The plain case: the disposition reads Already Low, or the
    // accident was tried and declined. A change while the stop
    // is pending completes it under §5.2.2 exactly as at any
    // other TRY stop - through the latch, so the finished line
    // retires by itself and a failed advance can retry.
    // v1.98.3: the presented gate is gone here too - the latch
    // arms at pending, under the same service gates as
    // PawnNoteGuideChanged (a change while he is off or the
    // show suspended counts for nothing); the disposition and
    // accident machinery above is untouched.
    if (g_Pawn.consent != 1 || !g_Pawn.enabled || g_GuideRtG.suspended) return;
    g_GuideRtG.stopLatched[PAWN_STOP_G_ACCIDENT] = true; // G1's latch (the unified build's stop 7)
}

// Stage 3's Rich reaction (§4): the player switched TO Rich and
// Rich actually took - the effective state, not the request.
// Once per session. Observed at the same call site as the note
// above (ui.cpp's GraphicsAdjust), outside the guide only.
void PawnNoteGraphicsRich(int source, bool richBefore, bool richAfter) {
    if (source != PAWN_SRC_PLAYER) return;
    if (PawnGuideGfxState() == 1 || PawnTourStateOn()) return; // §8.8: the tour exclusion reads EFFECTIVE; the guide limb is the GRAPHICS guide's now (Separation §6.2: react_rich re-homes with the guide that owns the Graphics page)
    if (!PawnAmbientGate()) return;
    if (!richAfter || richBefore) return; // a switch TO Rich, not away, not a no-op
    if (!RichActive()) return; // requested is not active: nothing to admire
    if (g_RichSeen) return;
    g_RichSeen = true; // consumed at observation, delivery or not
    PawnFamilyReactionPresent("react_rich", UI_GRAPHICS, g_LastTickMs);
}

// Stage 3's fiddle counting (§3, decision D1): ui.cpp calls this
// only after verifying a real value change completed on the
// current family page - its own act, not a rollback's, not a
// navigation's, never a Guider row's. Five in one family visit
// observe the fiddle event (or the again event, when the
// immediately preceding visit also reached five - decision D2);
// the pair share one budget per family visit, and the event is
// ambient: the global cooldown governs its delivery.
void PawnNoteFamilyAdjusted() {
    if (!PawnAmbientGate()) return; // while he is off, no family observation is taken (§3's gate paragraph)
    if (PawnGuideState() == 1 || PawnGuideGfxState() == 1 || PawnTourStateOn()) return; // EITHER guide's habitat is its own: chapter-driven changes are not fiddling (Separation §6.3 - the fiddle reads either guide; §8.8: the tour limb reads EFFECTIVE)
    if (g_FiddleVisitSeen != g_FamilyVisit) { g_FiddleCount = 0; g_FiddleThisQualified = false; g_FiddleVisitSeen = g_FamilyVisit; } // safety alignment; the tick's family edge normally maintains this
    g_FiddleCount++;
    if (g_FiddleCount != PAWN_FIDDLE_THRESHOLD) return; // the event is REACHING five; further changes in the visit are not new events
    g_FiddleThisQualified = true; // the chain reads reaching, not delivery (D2): a cooldown-blocked or busy-stage first visit still arms the again
    if (g_FamilyAmbientVisit[AMBF_FIDDLE] == g_FamilyVisit) return; // the pair's shared budget for this visit is spent
    g_FamilyAmbientVisit[AMBF_FIDDLE] = g_FamilyVisit;
    PawnFamilyAmbientPresent(g_FiddlePrevQualified ? "menu_settings_again" : "menu_settings_fiddle", ui, g_LastTickMs);
}

// A committed resolution change IS a family adjustment (§3); its
// confirmation transaction lives in main.cpp, so the count is
// taken here, at the commit, never at the request.
void PawnNoteResolutionCommitted() { PawnNoteFamilyAdjusted(); PawnNoteGuideChanged(UI_GRAPHICS, 8); } // the guide's note shadows the commit too - Wave 2: Graphics row 8 is no stop's row (the fullscreen chapter is cut, §6.2), so the guide's half of this note is inert by row equality; the fiddle half is untouched

// ------------------- Stage 3: the music observations (§3) -------------------
// A switch counts when it COMPLETES, by whichever path completes
// it. The completion feeds the bookkeeping unconditionally (the
// heard-set and the counter advance even while he is off - §2
// item 9); only the fifth completion's OBSERVATION is gated, and
// while he is off the moment passes unobserved and unqueued -
// the one-shot is spent either way.
static void PawnMusicSwitchCompleted(int toTrack) {
    if (!g_HeardInit) PawnHeardSeed();
    PawnHeardAdd(toTrack);
    g_MusSwitchCount++;
    if (g_MusSwitchCount == 5 && !g_MusSwitchSpent) {
        g_MusSwitchSpent = true; // the threshold moment is one-shot per Guider session, spent however it passes
        if (PawnAmbientGate()) g_PendSwitch = true; // observed only under the gate
    }
}

void PawnNoteManualSwitch(int toTrack) { PawnMusicSwitchCompleted(toTrack); }

// The poll's outcome, handed over by OnTimer between the poll
// and the tick. Inside the poll step the order is fixed (§2
// item 8): a manual completion is credited (above) BEFORE a
// rotation is observed (here). A rotation's bookkeeping (the
// heard-set) happens on every page; its OBSERVATION as the loop
// reaction happens only for a rotation on Main, under the gate,
// once per Main visit - a rotation landing elsewhere is never
// presented and never replayed on arrival.
void PawnNoteMusicPoll(const MusPollResult& r) {
    if (!g_HeardInit) PawnHeardSeed();
    if (r.manualTo >= 0) PawnMusicSwitchCompleted(r.manualTo);
    if (r.rotatedTo >= 0) {
        bool heard = r.rotatedTo < PAWN_HEARD_CAPACITY && g_Heard[r.rotatedTo];
        PawnHeardAdd(r.rotatedTo);
        bool onMain = (ui == UI_MENU && menuPage == MenuPage::Main);
        if (heard && onMain && PawnAmbientGate()) {
            // the visit this observation belongs to (fix round,
            // P1): OnTimer hands the poll over BEFORE the tick,
            // so on the first callback after an arrival the
            // tick's visit increment has not run yet - the
            // observation is the INCOMING visit's, not the one
            // just left. Charging the old visit let a second
            // qualifying rotation pass the once-per-visit check
            // again inside the same visit.
            int visit = g_WasOnMain ? g_Visit : g_Visit + 1;
            if (g_MainAmbientVisit[AMBK_LOOP] != visit) {
                g_MainAmbientVisit[AMBK_LOOP] = visit; // consumed at observation
                g_PendLoop = true;
            }
        }
    }
}

// ------------------- Stage 3: the game-end recorder (§5) -------------------
// The recorder watches ONE game: the one the most recent
// user-facing fresh-game action started against the AI. It is
// armed with a SNAPSHOT (the human's colour, from the mode at
// the start) because the live mode can change mid-game - the
// A/C toggles can turn the AI off after the snapshot was taken,
// and classification reads the snapshot, never the live mode.
// It records at most one result, into a one-line slot whose
// lifecycle is its own: fresh-game actions never touch the slot,
// Reset clears it, and the next Main arrival arbitrates it.
static bool g_RecArmed = false;
static bool g_RecHumanWhite = true;
static bool g_RecQueenLost = false;
static bool g_RecLatched = false;   // this game has recorded (or is recording) its one result
static bool g_RecSuppress = false;  // a PGN import transaction is running: notes are inert
static bool g_RecSavedArmed = false, g_RecSavedHumanWhite = true, g_RecSavedQueen = false, g_RecSavedLatched = false; // the import transaction's saved copy
static bool g_ResultSlotPending = false;
static const char* g_ResultSlotLine = nullptr;
// §3.7's session cadence: per-result-type counters for the
// win/lose classifications only, runtime-only. Queen-lost and
// fast-resignation classifications outrank win/lose and never
// touch these; a draw never does either.
static int g_RecWinCount = 0;
static int g_RecLoseCount = 0;

void PawnNoteFreshGame() {
    // Disarm/replace FIRST, in both modes (§5.3): a stale latch
    // or queen fact from the previous game can never leak into
    // the new one. Against the AI the recorder arms with a fresh
    // snapshot; two-player leaves it disarmed. The pending
    // result slot is NOT touched: it has its own lifecycle.
    g_RecArmed = false;
    g_RecQueenLost = false;
    g_RecLatched = false;
    if (aiEnabled) {
        g_RecArmed = true;
        g_RecHumanWhite = !aiPlaysWhite;
    }
}

static void PawnRecordFinish(bool resignFast) {
    if (!g_RecArmed || g_RecLatched || g_RecSuppress) return;
    if (!gameOver) return;
    g_RecLatched = true;
    const char* id;
    if (g_RecQueenLost) id = "end_queen_lost"; // the queen fact outranks the manner of the ending
    else if (resignFast) id = "end_resign_fast";
    else if (gameResult == "1/2-1/2") id = "end_draw";
    else {
        // §3.7's cadence, counted HERE, at classification: the
        // session's first win/loss speaks its base line, the
        // second its variant, the third NOTHING, and thereafter
        // even counts speak the variant and odd counts are
        // silent. A silenced result is a classification outcome,
        // not a protected-stage spend: the slot still resolves
        // (with no line), so it owns no visit, vetoes no ambient
        // delivery, and clears exactly as a delivered one does.
        bool whiteWon = (gameResult == "1-0");
        bool isWin = (whiteWon == g_RecHumanWhite);
        int& count = isWin ? g_RecWinCount : g_RecLoseCount;
        count++;
        if (count == 1) id = isWin ? "end_win" : "end_lose";
        else if (count % 2 == 0) id = isWin ? "end_win_2" : "end_lose_2";
        else id = nullptr; // silence: the slot resolves with no line
    }
    g_ResultSlotPending = true; // latest wins: a newer record replaces an undelivered older one
    g_ResultSlotLine = id;
}

void PawnNoteGameFinished() { PawnRecordFinish(false); }

void PawnNoteGameResigned(bool whiteResigned, int plies) {
    // Only the SNAPSHOTTED human's own quick resignation is a
    // fast resignation; the former AI side resigning (the
    // A-toggle case) is a human win, classified by the generic
    // path - never end_resign_fast.
    bool fast = (whiteResigned == g_RecHumanWhite) && plies < 20;
    PawnRecordFinish(fast);
}

void PawnNoteQueenCapture(int source, int capturedCode) {
    if (!g_RecArmed || g_RecSuppress) return;
    if (source != PAWN_SRC_SYSTEM) return; // the fact is the AI capturing, judged at the capture itself
    int humanQueen = g_RecHumanWhite ? QUEEN : -QUEEN; // piece codes: positive is White (Staunton.h)
    if (capturedCode == humanQueen) g_RecQueenLost = true;
}

void PawnRecorderImportBegin() {
    g_RecSavedArmed = g_RecArmed;
    g_RecSavedHumanWhite = g_RecHumanWhite;
    g_RecSavedQueen = g_RecQueenLost;
    g_RecSavedLatched = g_RecLatched;
    g_RecSuppress = true; // the import's internal restarts and instant moves never record
}

void PawnRecorderImportEnd(bool success) {
    g_RecSuppress = false;
    if (success) {
        g_RecArmed = false; // a loaded game is never eligible
        g_RecQueenLost = false;
        g_RecLatched = false;
    } else {
        g_RecArmed = g_RecSavedArmed; // failure restores the transaction's saved state whole
        g_RecHumanWhite = g_RecSavedHumanWhite;
        g_RecQueenLost = g_RecSavedQueen;
        g_RecLatched = g_RecSavedLatched;
    }
    // the slot is not part of the transaction: it survives either way
}

// The offer's answers, the defer's checked discipline - with
// the crash-safety contract on Now: the FULL start record
// (offer answered, guide In progress at chapter 0, accident
// history cleared) is saved BEFORE the question line is
// dismissed, so a close at any later moment resumes inside the
// guide rather than at a half-started one. If the save fails,
// the whole guide record rolls back and the question stays up.

static void PawnAnswerGuideOffer(bool now, int nowMs) {
    PawnGuideRt& R = g_GuideRtS;
    if (R.show != GSHOW_OFFER) return;
    if (now) {
        // §3.2: resolve + start, ONE transaction - the offer
        // resolves (Now: value 1 - the encoding is the baseline's:
        // 0 unanswered, 1 Now, 2 Later, 3 suppressed), the
        // Settings guide starts at S0, and §7.1's Bind rides in
        // the same write (a PENDING parking owner rebinds to
        // SETTINGS; any other owner value is untouched). A failed
        // save rolls the whole answer back: the question stands
        // unanswered, exactly as at baseline.
        int prevGuide = g_Pawn.guide;
        int prevBeat = g_Pawn.beat;
        PawnGuideSetOffer(1);
        PawnGuideFreshStartWrite(kGuideS);
        if (!SaveSettings()) { g_Pawn.guide = prevGuide; g_Pawn.beat = prevBeat; return; }
        PawnGuideFreshStartRuntime(kGuideS, R);
        PawnGuideClearShow(R);
        R.offerUp = false;
        PawnDismissLine(nowMs); // the question goes; the presentations speak the opening joke, then S0
        return;
    }
    // Later (value 2): the offer RESOLVES and nothing else
    // happens - no guide starts, no owner moves (§3.2). The
    // acknowledgement presents at the next service tick.
    int prev = g_Pawn.guide;
    PawnGuideSetOffer(2);
    if (!SaveSettings()) { g_Pawn.guide = prev; return; } // a failed save loses nothing: the question stands unanswered and the chips stay up
    PawnGuideClearShow(R);
    R.offerUp = false;
    PawnDismissLine(nowMs);
    R.laterOwed = true; // his acknowledgement presents at the next service tick
}

// One guide's service (Separation §3/§7.3): dismissal processing
// first, then presentations, dismissal processing BEFORE new
// presentations in the same tick, and only ever into a free
// stage. The head guard is consent + enabled + onboarding ONLY -
// §7.3: no tour term stands here any more. The exclusion is
// one-way and lives at the transitions (a guide start refuses an
// unsuspended running tour; the tour's starts and service read
// both guides): a guide the tour suspended resumes the moment
// the tour itself suspends, and neither guide's service is ever
// gated by the other's state (I4).
//
// The service runs on the guide's HOME page. The single
// exception is the Settings guide's SHADOW pass (shadow=true),
// ticked from the Graphics page for exactly one job: the offer's
// dismissal processing, which is page-independent by design (a
// dismissed question records its suppression even if the player
// has already moved). Every other dismissal, and every
// presentation, is home-bound: a dismissal taken on the home page
// but not yet processed waits there, unprocessed, until the
// player returns.
static void PawnGuideServiceFor(const PawnGuideDef& G, PawnGuideRt& R, int nowMs, bool shadow) {
    if (g_Pawn.consent != 1 || !g_Pawn.enabled) return;
    if (g_Flow != FLOW_NONE) return; // onboarding outranks him everywhere (the tour's own rule)
    bool atHome = (ui == G.homePage);
    if (!atHome && !shadow) return;

    if (shadow) {
        // the shadow pass: the offer's dismissal processing, and
        // nothing else. The offer's line was dismissed on the
        // Settings page and the player has already moved; the
        // suppression lands here, checked, exactly as it would
        // have at home. A failed save records nothing and speaks
        // nothing from here (fix round, review P2-2): the record
        // rolls back, the question stands unanswered, and the
        // home pass re-presents it fresh when the player returns
        // to Settings. The shadow pass never presents.
        if (R.show == GSHOW_OFFER && R.showSeen && !R.suspended
            && !(g_Dlg.active && g_Dlg.line && R.showId && strcmp(g_Dlg.line->id, R.showId) == 0)) {
            R.show = GSHOW_NONE; R.showId = nullptr; R.showSeen = false; R.showStop = -1;
            int prev = g_Pawn.guide;
            PawnGuideSetOffer(3);
            if (!SaveSettings()) { g_Pawn.guide = prev; R.offerUp = false; return; } // fix round (review P2-2): no re-speak from here - a Settings-owned show started on Graphics would occupy the shared stage invisibly; the rolled-back offer re-presents at home instead
            R.offerUp = false;
        }
        return;
    }

    if (UiWindowBelowFloor(winW, winH) && g_Dlg.active && !g_Dlg.complete && R.show != GSHOW_NONE && !R.suspended) {
        // 3B-scale below-floor: a mid-line show suspends (no
        // invisible delivery); a FINISHED bubble's dismissal
        // still processes below, arming pending restoration.
        PawnGuideSuspendLiveShow(G, R, nowMs);
        return;
    }
    if (!PawnFamilyLayoutViable(winW, winH, G.isSettings ? 0 : 1)) {
        // no placement: no presence AND no guide activity (fix
        // round, P1). The presence gate has always refused to
        // draw him at a collapsed size; the service now refuses
        // to act there too - no new presentation starts and no
        // guide action performs (the quality accident above
        // all: it must never save a setting he is not on screen
        // to explain). A show already up is suspended and
        // stopped with the same discipline as leaving the
        // family, so the typewriter later in PawnTick has
        // nothing invisible left to advance. A dismissal
        // already taken is not processed here either: like a
        // departure, it waits for his return to a viable size.
        PawnGuideSuspendLiveShow(G, R, nowMs);
        return;
    }

    if (R.pendingRestore) {
        // §6.4.8: the pending restoration is the guide's next
        // presentation - retried here, in the show's own position
        // (after the layout-viability gate, ahead of the
        // presentations cascade), under the suspended show's
        // discipline: its home page (this service only runs at
        // home), a free stage, and the §6.4.7 fit predicate at
        // the current layout. While it stands, the cascade does
        // not run - no fresh presentation overtakes it. Success
        // restores through the reshows exactly as a baseline
        // reshow does and clears the record; any failure leaves
        // it pending for a later tick.
        if (!PawnCrossroadsStageFree()) return;
        bool ok = R.pendingKind == GSHOW_CHAPTER
            ? PawnGuideReshowStopGated(G, R, R.pendingStop, nowMs)
            : PawnGuideReshowAsGated(G, R, R.pendingKind, R.pendingId, nowMs);
        if (ok) PawnGuideClearPendingRestore(R);
        return;
    }

    if (R.show != GSHOW_NONE) {
        if (R.suspended) {
            // back home after a suspension: the show resumes
            // where the page change cut it - re-spoken if it was
            // mid-delivery, restored finished if it had
            // completed. (The wrong-page case cannot arise here:
            // the coordinator suspends a live show at the hop,
            // and this service only runs at home.)
            if (!PawnFamilyPresentationFits(ui, R.showId, R.show == GSHOW_OFFER ? PCHIPS_OFFER : PCHIPS_NONE)) return; // §6.4.7: a restored finished bubble is a NEW presentation at the current layout and is gated like one - unfit, the show stays suspended and retries; nothing is consumed, nothing advances
            bool mid = R.suspendedMid;
            int kind = R.show; const char* id = R.showId; int stop = R.showStop;
            R.suspended = false; R.suspendedMid = false;
            bool ok = mid ? PawnGuideSpeakAs(R, kind, id, nowMs) : PawnGuideReshowAs(R, kind, id, nowMs);
            if (ok && kind == GSHOW_CHAPTER) { R.showStop = stop; PawnGuideHoldRearm(R, G.stopCount, stop, nowMs); } // fix round 2: the resumed presentation accumulates against the hold's remaining budget again (a no-op when no hold stands)
            if (!ok) R.suspended = true; // could not resume (a higher line holds the stage): stay suspended and retry
            return;
        }
        if (g_Dlg.active && g_Dlg.line && R.showId && strcmp(g_Dlg.line->id, R.showId) == 0) {
            // The carry-on (the LAW): a qualifying change landed
            // while the stop's line was still up - once the line
            // has finished delivering, it retires by itself and
            // its dismissal is processed below, with no click on
            // him. Pure comments never do this. Wave 2 (§9.1):
            // G1's fused pair is the same law with its own
            // trigger - when the accident stands, the finished
            // instruction retires by itself and the potato line
            // presents in the same beat; while the potato does
            // not fit, the instruction STANDS finished and the
            // potato stays owed (and that wait is click-proof -
            // §9.1.2, at PawnClickAt).
            if (R.show == GSHOW_LANG_SAMPLE && g_Dlg.complete && R.langDwellUntilMs == 0)
                R.langDwellUntilMs = nowMs + PAWN_LANG_DWELL_MS; // Step 3B: the reading pause starts when the sample finishes typing - observed here, in its presence, like the carry-on holds
            bool carryOn = false;
            if (R.show == GSHOW_POTATO && g_Dlg.complete && R.stopLatched[PAWN_STOP_G_ACCIDENT]) {
                // v1.98.5: the asked-for change landed while the
                // potato stood (the note latched the stop): the
                // potato retires by itself under the same law,
                // and the dismissal processing below advances
                // G1. A born-complete latched potato (animations
                // off) first stands for its typing time, under
                // the hold armed where it was spoken; a banked
                // hold whose stretch was interrupted resumes
                // accumulating in this stretch.
                if (R.stopHoldLeftMs[PAWN_STOP_G_ACCIDENT] > 0 && !R.stopHoldTicking[PAWN_STOP_G_ACCIDENT]) PawnGuideHoldRearm(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT, nowMs);
                carryOn = PawnGuideHoldSatisfied(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT, nowMs);
                if (carryOn && R.stopHoldLeftMs[PAWN_STOP_G_ACCIDENT] > 0) PawnGuideHoldClear(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT); // spent in the line's presence, as at the chapter branch below
            } else if (R.show == GSHOW_CHAPTER && g_Dlg.complete && R.showStop >= 0 && R.showStop < G.stopCount) {
                if (!G.isSettings && R.showStop == PAWN_STOP_G_ACCIDENT && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED)) {
                    // v1.98.5 (the owner's re-play of v1.98.4):
                    // the fused pair retired the instruction the
                    // instant it finished typing, and the potato
                    // line replaced it unread. The pair now waits
                    // out the same reading hold as a born-complete
                    // latched line: the hold arms at the
                    // completion's first observation, for the
                    // line's own typing duration, and ripens in
                    // its presence; a click skips sooner, through
                    // the dismissal seam below (which clears the
                    // hold as it serves the potato).
                    if (R.stopHoldLeftMs[PAWN_STOP_G_ACCIDENT] <= 0 && !R.stopHoldTicking[PAWN_STOP_G_ACCIDENT]) PawnGuideHoldSet(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT, g_Dlg.totalChars * PAWN_TYPE_MS, nowMs);
                    carryOn = PawnFamilyPresentationFits(UI_GRAPHICS, "guide_potato_chapter", PCHIPS_NONE) && PawnGuideHoldSatisfied(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT, nowMs);
                    if (carryOn && R.stopHoldLeftMs[PAWN_STOP_G_ACCIDENT] > 0) PawnGuideHoldClear(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT); // spent in the line's presence, as at the latched branch below
                } else if (R.stopLatched[R.showStop]) {
                    // a TRY stop's latch (G1's plain case latches
                    // the same way) - with the carry-on hold: a
                    // stop whose latch stood BEFORE its line
                    // presented, the line itself born complete
                    // (animations off), is owed the delivery
                    // interval it never had. The carry-on waits
                    // out the hold's remaining presented-time
                    // budget (fix round 2: the budget banks
                    // across interruptions, so the wait is the
                    // line's own typing duration in total
                    // presented time, however many sittings it
                    // takes) - so the instruction stands readable
                    // first (the owner's rule: "hold it for its
                    // typing time, click skips sooner"; a click
                    // reaches the dismissal processing below,
                    // which this gate never touches).
                    carryOn = PawnGuideHoldSatisfied(R, G.stopCount, R.showStop, nowMs);
                    if (carryOn && R.stopHoldLeftMs[R.showStop] > 0) PawnGuideHoldClear(R, G.stopCount, R.showStop); // the budget stands exhausted in the line's presence: the record's work is done
                }
            }
            if ((R.show == GSHOW_LANG_SAMPLE || R.show == GSHOW_LANG_RETURN) && g_Dlg.complete) {
                // The language stop's own carry (owner's redesign,
                // 8 Dec): the sample stands through its reading
                // dwell, the return through the same span after
                // its typing - then both retire by themselves
                // under the carry-on law, and the dismissal
                // processing below runs the beat (the flip-back,
                // the advance) exactly as a click would have. A
                // click still skips sooner, through the same
                // dismissal seam.
                if (R.langCarryStampMs == 0) R.langCarryStampMs = nowMs;
                if (nowMs - R.langCarryStampMs >= PAWN_LANG_DWELL_MS && nowMs >= R.langDwellUntilMs) carryOn = true;
            }
            if (carryOn) PawnDialogueStop();
            else { R.showSeen = true; return; }
        }
        if (g_Dlg.active) return; // a different line holds the stage: wait
        // ---- the dismissal processing ----
        int kind = R.show; const char* id = R.showId; int chapter = R.showStop; bool seen = R.showSeen;
        (void)id;
        PawnGuideClearShow(R);
        if (seen) {
            switch (kind) {
                case GSHOW_OFFER: {
                    // a plain dismissal is an answer too:
                    // suppression, recorded checked - and
                    // page-independent within the family, so it
                    // lands even if the player has already moved
                    // to Graphics (the shadow pass runs this same
                    // processing from there). A failed save
                    // re-presents the question fresh rather than
                    // losing the answer or suppressing on a guess.
                    int prev = g_Pawn.guide;
                    PawnGuideSetOffer(3);
                    if (!SaveSettings()) { g_Pawn.guide = prev; if (PawnFamilyPresentationFits(UI_SETTINGS, "guide_offer", PCHIPS_OFFER)) PawnGuideSpeakAs(R, GSHOW_OFFER, "guide_offer", nowMs); return; } // §6.4.7/§6.4.8 audited non-branch: the re-speak is FRESH by design, so a gate refusal arms no pending state - the presentations cascade re-offers while the offer stands unanswered
                    R.offerUp = false;
                    break;
                }
                case GSHOW_LATER: break; // a comment: nothing follows it
                case GSHOW_JOKE: break;  // one-shots: their flags were set at presentation
                case GSHOW_CHAPTER: {
                    if (chapter < 0 || chapter >= G.stopCount) break; // a chapter show always carries its stop; the guard keeps the table reads below total
                    PawnGuideHoldClear(R, G.stopCount, chapter); // fix round 2: a dismissal of the stop's line ends the hold outright - the player's click above all: the reading requirement is satisfied by his explicit act, never carried past it (the carry-on's own dismissal lands here too, its budget already exhausted at the gate)
                    if (!G.isSettings && chapter == PAWN_STOP_G_ACCIDENT && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED)) {
                        R.potatoOwed = true; // the accident's second half is owed before the cursor moves; the presentations below speak it (the fused pair reaches this same seam through the carry-on, with no dismissal between the two lines)
                        R.accidentLineDone = true; // and G1 has spoken: from here it waits for the potato line's own dismissal (§9.2)
                        break;
                    }
                    if (G.isSettings && chapter == PAWN_STOP_S_OFF) {
                        // Wave 2 (§8.1/§5.2.3): dismissing
                        // guide_offswitch completes NOTHING - the
                        // cursor and S7's covered bit stand
                        // exactly as they were; the dismissal asks
                        // the beat's question instead. The ask
                        // presents now if it fits, and is owed
                        // otherwise (the presentations retry it);
                        // only the ASK's dismissal completes the
                        // stop, through the ordinary advance.
                        R.stopDismissed[PAWN_STOP_S_OFF] = true;
                        if (PawnFamilyPresentationFits(UI_SETTINGS, "walk_guider_ask", PCHIPS_NONE)
                            && PawnGuideSpeakAs(R, GSHOW_ASK, "walk_guider_ask", nowMs)) return;
                        R.askOwed = true;
                        break;
                    }
                    if (G.isSettings && chapter == PAWN_STOP_S_LANGUAGE) {
                        // Step 3B: dismissing the language stop's
                        // ask completes nothing - the stop waits
                        // for its flip. The dismissal is the
                        // nudge's clock start; a flip banked
                        // before it (the out-of-order player)
                        // promotes the beat to the sample at once.
                        R.stopDismissed[PAWN_STOP_S_LANGUAGE] = true;
                        R.langAskDismissedMs = nowMs;
                        if (R.langStage == 0 && R.langFlipBanked) { R.langStage = 1; R.langSampleOwed = true; }
                        break;
                    }
                    if (G.stops[chapter].kind == STOP_TRY || (!G.isSettings && chapter == PAWN_STOP_G_ACCIDENT)) {
                        // A TRY stop's dismissal no longer
                        // advances - it marks the line
                        // shown-and-dismissed for this run. The
                        // stop completes only when its latch
                        // stands (a qualifying change after the
                        // line armed at pending), behind the same
                        // checked advance: a failed save restores
                        // the line finished and its next dismissal
                        // retries; with the latch standing and no
                        // line up, the presentations below retry
                        // the advance each tick instead - and the
                        // line never reappears either way. G1
                        // reaches this branch only in its plain
                        // case (the accident standing took the
                        // branch above; the Eligible case
                        // forestalls inside GraphicsAdjust).
                        R.stopDismissed[chapter] = true;
                        if (R.stopLatched[chapter]) {
                            if (!PawnGuideAdvanceStop(G, R)) { if (!PawnGuideReshowStopGated(G, R, chapter, nowMs)) PawnGuideArmPendingRestore(R, GSHOW_CHAPTER, PawnGuideStopLineId(G, chapter), chapter); return; } // §6.4.8: a refused or failed reshow arms the pending restoration
                            R.stopLatched[chapter] = false; R.stopDismissed[chapter] = false;
                            if (!G.isSettings && chapter == PAWN_STOP_G_ACCIDENT) R.accidentTried = false;
                        }
                        break;
                    }
                    // COMMENT stops (S7, S8, S9): the dismissal
                    // itself completes the stop, behind the same
                    // checked advance.
                    if (!PawnGuideAdvanceStop(G, R)) { if (!PawnGuideReshowStopGated(G, R, chapter, nowMs)) PawnGuideArmPendingRestore(R, GSHOW_CHAPTER, PawnGuideStopLineId(G, chapter), chapter); return; } // save failed: the line returns finished, its next dismissal retries - §6.4.8: a refused or failed reshow arms the pending restoration instead of dropping the show
                    if (G.isSettings && chapter == G.stopCount - 1) {
                        // Expansion Step 3: the LAST stop just
                        // completed - the advance folded FLAG_DONE
                        // into its checked write, and the closing
                        // sequence opens at this seam, exactly as
                        // it opened at the language stop's return
                        // while that stop stood last (Step 3B's
                        // shape, transplanted to the new last
                        // stop): an owed reaction ahead of
                        // guide_done, guide_done delivered FRESH
                        // behind it, and the done line's own
                        // dismissal runs the complaints /
                        // recommendation / completion chain
                        // untouched. Unfit or refused, FLAG_DONE
                        // stands and the presentations restore
                        // guide_done finished.
                        if (R.backOwed && PawnFamilyPresentationFits(UI_SETTINGS, "walk_guider_back", PCHIPS_NONE)
                            && PawnGuideSpeakAs(R, GSHOW_BACK, "walk_guider_back", nowMs)) { R.backOwed = false; return; }
                        if (PawnFamilyPresentationFits(UI_SETTINGS, "guide_done", PCHIPS_NONE) && PawnGuideSpeakAs(R, GSHOW_DONE, "guide_done", nowMs)) return;
                    }
                    break;
                }
                case GSHOW_RESET_TRIED: {
                    // v1.98.2: the tried line's dismissal
                    // completes S8, behind the same checked
                    // advance as a COMMENT stop's dismissal - a
                    // failed save restores the tried line
                    // finished (or arms its restoration) and its
                    // next dismissal retries.
                    if (!PawnGuideAdvanceStop(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_RESET_TRIED, "walk_reset_tried", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_RESET_TRIED, "walk_reset_tried", chapter); return; }
                    break;
                }
                case GSHOW_LOCKED: {
                    // v1.98.5: the cut-off answer completes
                    // nothing and writes nothing - its only
                    // business is handing the stage back to the
                    // show it interrupted, whose restoration is
                    // armed now (never earlier: the answer
                    // presented first). A restoration already
                    // standing outranks it: it names a completion
                    // line whose retry must not be overwritten,
                    // and a preempted chapter re-presents through
                    // the cascade on its own.
                    if (R.lockedRestoreKind != GSHOW_NONE) {
                        if (!R.pendingRestore) PawnGuideArmPendingRestore(R, R.lockedRestoreKind, R.lockedRestoreId, R.lockedRestoreStop);
                        R.lockedRestoreKind = GSHOW_NONE; R.lockedRestoreId = nullptr; R.lockedRestoreStop = -1;
                        return; // the hand-back owns the stage: no fresh presentation in this same tick may overtake the restoration - the pending-restoration service serves it at the head of the next tick, ahead of the cascade (without this return the cascade presented the NEXT line at the dismissal's own tick and the restore starved behind it)
                    }
                    break;
                }
                case GSHOW_ASK: {
                    // The ask's dismissal ADVANCES like any
                    // other stop's, behind the same checked
                    // write. A failed save restores the ask
                    // finished (or arms its restoration); the
                    // next dismissal retries the advance - and
                    // neither of S7's lines is ever repeated once
                    // the advance stands. (Before Step 3B this
                    // case ran the closing itself, through
                    // PawnGuideMarkClosing; Step 3B moved the
                    // closing mark to the then-last stop's
                    // advance, and the expansion's Step 3 keeps
                    // it there - the mark's transaction lives in
                    // the last stop's advance, where AdvanceStop
                    // folds it in - the Graphics guide's shape
                    // all along.)
                    if (!PawnGuideAdvanceStop(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_ASK, "walk_guider_ask", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_ASK, "walk_guider_ask", chapter); return; }
                    break;
                }
                case GSHOW_LANG_SAMPLE: {
                    // Step 3B: the sample's dismissal runs the
                    // return - his own flip back, behind the same
                    // checked save as the player's flip was. A
                    // dismissal that somehow outran the reading
                    // pause (the click path is gated; a forced
                    // seam is not) restores the sample finished
                    // and retries after the pause. A failed flip
                    // does the same: nothing about the beat
                    // advances on an unsaved language.
                    if (nowMs < R.langDwellUntilMs) { if (!PawnGuideReshowAsGated(G, R, GSHOW_LANG_SAMPLE, "walk_language_sample", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_LANG_SAMPLE, "walk_language_sample", 6); return; }
                    if (!R.langHome && g_Pawn.lang != R.langOrig) {
                        int prevLang = g_Pawn.lang; int prevHome2=g_Pawn.langHome;
                        g_Pawn.lang = R.langOrig; g_Pawn.langHome=-1;
                        if (!SaveSettings()) { g_Pawn.lang = prevLang; g_Pawn.langHome=prevHome2; if (!PawnGuideReshowAsGated(G, R, GSHOW_LANG_SAMPLE, "walk_language_sample", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_LANG_SAMPLE, "walk_language_sample", 6); return; }
                    }
                    R.langStage = 2;
                    if (PawnFamilyPresentationFits(UI_SETTINGS, "walk_language_return", PCHIPS_NONE)
                        && PawnGuideSpeakAs(R, GSHOW_LANG_RETURN, "walk_language_return", nowMs)) return;
                    R.langReturnOwed = true; // unfit or refused: the return is owed, and the presentations serve it
                    break;
                }
                case GSHOW_LANG_RETURN: {
                    // Step 3B: the return's dismissal advances
                    // the language stop, behind the same checked
                    // write as every stop's advance. While this
                    // stop stood last (Step 3B), the dismissal
                    // also opened the closing sequence here; the
                    // expansion's Step 3 moved the stop to S6, so
                    // the advance is ordinary now and the closing
                    // seam lives at the new last stop's dismissal
                    // (the COMMENT branch above). A failed save
                    // restores the return finished (or arms its
                    // restoration); the next dismissal retries.
                    if (!PawnGuideAdvanceStop(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_LANG_RETURN, "walk_language_return", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_LANG_RETURN, "walk_language_return", 6); return; }
                    break;
                }
                case GSHOW_BACK: break; // the reaction is a comment (§8.3): its dismissal hands the stage back to the walk exactly where it froze
                case GSHOW_POTATO: {
                    // Wave 2 (§9.2): the potato line's dismissal
                    // completes G1 - latch or no latch, quality
                    // restored or not. Chapter completion IS the
                    // joke's whole demand now; the player's quality
                    // is their own business from here.
                    if (!PawnGuideAdvanceStop(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_POTATO, "guide_potato_chapter", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_POTATO, "guide_potato_chapter", chapter); return; } // the reshow restores the GSHOW_POTATO presentation's own line, finished, as it was presented - §6.4.8: a refused or failed reshow arms the pending restoration
                    R.accidentTried = false; R.accidentLineDone = false;
                    break;
                }
                case GSHOW_DONE: {
                    if (!G.isSettings) {
                        // the Graphics closing (§5.2.5/§9): no
                        // complaints slot stands here - the joke
                        // is the Settings closing's (§6.2). The
                        // recommendation, when owed, is the
                        // closing sequence's last beat before the
                        // completion transaction.
                        if (PawnGuideRecommendOwed(G)) {
                            if (PawnFamilyPresentationFits(UI_GRAPHICS, "guide_recommend_settings", PCHIPS_NONE) && PawnGuideSpeakAs(R, GSHOW_RECOMMEND, "guide_recommend_settings", nowMs)) return;
                            break; // unfit or refused: the recommendation stands owed in the derivation itself (the other guide still unvisited, this guide still In progress at its past-end) - guide_done_gfx restores finished and its next dismissal retries
                        }
                        if (!PawnGuideComplete(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_DONE, "guide_done_gfx", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_DONE, "guide_done_gfx", chapter); return; } // §6.4.8: a refused or failed reshow arms the pending restoration
                        break;
                    }
                    if (!(g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_COMPLAINTS)) {
                        // §8.5 step 2's insertion, mirrored: an
                        // owed reaction presents ahead of the
                        // closing joke (the next fresh line). The
                        // joke is not attempted - its flag stays
                        // untouched; guide_done is restored
                        // finished behind the reaction and its
                        // next dismissal retries the joke.
                        if (R.backOwed && PawnFamilyPresentationFits(UI_SETTINGS, "walk_guider_back", PCHIPS_NONE)
                            && PawnGuideSpeakAs(R, GSHOW_BACK, "walk_guider_back", nowMs)) { R.backOwed = false; return; }
                        if (!PawnFamilyPresentationFits(UI_SETTINGS, "joke_complaints", PCHIPS_NONE)) return; // fix round (diff review P2): the fit check runs BEFORE the flag - the joke_bubble/joke_budget ordering. An unfit joke is NOT consumed: its flag stays clear and the completion below does not run; FLAG_DONE already stands, so the presentations cascade restores guide_done finished at a fitting layout and its dismissal retries the joke - the ask branch's own retry shape
                        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_COMPLAINTS; // set at presentation, persisted by the completion transaction below or the next checked save
                        if (PawnGuideSpeakAs(R, GSHOW_DONE_JOKE, "joke_complaints", nowMs)) return; // fit passed but the speak itself failed: the baseline speak-failure path below runs
                    }
                    // §9: the recommendation is the closing
                    // sequence's LAST beat - behind the complaints
                    // slot, ahead of the completion transaction.
                    if (PawnGuideRecommendOwed(G)) {
                        if (PawnFamilyPresentationFits(UI_SETTINGS, "guide_recommend_gfx", PCHIPS_NONE) && PawnGuideSpeakAs(R, GSHOW_RECOMMEND, "guide_recommend_gfx", nowMs)) return;
                        return; // unfit or refused: the completion does NOT run - the recommendation stands owed in the derivation itself, guide_done restores finished, and its next dismissal retries the recommendation (the joke slot's own retry shape)
                    }
                    if (!PawnGuideComplete(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_DONE, "guide_done", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_DONE, "guide_done", chapter); return; } // §6.4.8: a refused or failed reshow arms the pending restoration
                    break;
                }
                case GSHOW_DONE_JOKE: {
                    // §9 again: behind the complaints joke, the
                    // recommendation - or the completion.
                    if (PawnGuideRecommendOwed(G)) {
                        if (PawnFamilyPresentationFits(UI_SETTINGS, "guide_recommend_gfx", PCHIPS_NONE) && PawnGuideSpeakAs(R, GSHOW_RECOMMEND, "guide_recommend_gfx", nowMs)) return;
                        if (!PawnGuideReshowAsGated(G, R, GSHOW_DONE_JOKE, "joke_complaints", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_DONE_JOKE, "joke_complaints", chapter); // unfit: the joke restores finished and its next dismissal retries the recommendation
                        return;
                    }
                    if (!PawnGuideComplete(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_DONE_JOKE, "joke_complaints", nowMs)) PawnGuideArmPendingRestore(R, GSHOW_DONE_JOKE, "joke_complaints", chapter); return; } // §6.4.8: a refused or failed reshow arms the pending restoration
                    break;
                }
                case GSHOW_RECOMMEND: {
                    // §9: the recommendation is a pure comment -
                    // its dismissal runs the completion
                    // transaction, and nothing else follows it.
                    if (!PawnGuideComplete(G, R)) { if (!PawnGuideReshowAsGated(G, R, GSHOW_RECOMMEND, G.recommendLine, nowMs)) PawnGuideArmPendingRestore(R, GSHOW_RECOMMEND, G.recommendLine, chapter); return; } // §6.4.8: a refused or failed reshow arms the pending restoration
                    break;
                }
                default: break;
            }
        }
        if (g_Dlg.active) return; // the processing put a line up (a reshow, the done sequence): done for this tick
        if (!G.isSettings && !R.doneSpoken && PawnGuideDefState(G) == 1 && PawnGuideDefCursor(G) == G.pastEnd && (*G.rec & PAWN_GUIDE_FLAG_DONE)) {
            // the Graphics guide just closed inside this
            // processing (its last stop's advance set the mark):
            // guide_done_gfx is delivered FRESH here, at the
            // completing seam - the Settings guide's ask seam is
            // the model. Unfit or refused, the presentations'
            // closing branch restores it finished. The fresh
            // delivery happens ONCE per closing sequence
            // (doneSpoken, fix round - review P2-1): a dismissal
            // that could not land the recommendation falls
            // through to that restore instead of re-delivering
            // the done line fresh, and its next dismissal
            // retries the recommendation.
            if (PawnFamilyPresentationFits(UI_GRAPHICS, "guide_done_gfx", PCHIPS_NONE) && PawnGuideSpeakAs(R, GSHOW_DONE, "guide_done_gfx", nowMs)) R.doneSpoken = true;
            return;
        }
    }

    // ---- Wave 2 (§8.5): the return order's later steps ----
    // (Step 1 - the record's pending-restoration component -
    // was re-armed ahead of the pending-restoration retry above.)
    if (G.isSettings) {
        if (R.backOwed && PawnGuideState() != 1) R.backOwed = false; // the walk left In progress while he was off (an End the row allowed in his absence): the reaction dies with it - §8.3's named exit
        if (R.backOwed && !R.interrupt.hasShow && PawnGuideState() == 1 && !g_Dlg.active && PawnCrossroadsStageFree()) {
            // Step 2: the reaction - owed presentation class (the
            // tut_ended class, NOT an invariant-9 reaction). It
            // presents ahead of the show restoration and of any
            // fresh stop line; a fit refusal defers it unconsumed
            // to the next free stage. The held-show deferral
            // (v8): while the record holds an unserved show
            // component this step does not run at all - the
            // reaction is a guide show, and the no-new-show
            // discipline binds it like any other.
            if (PawnFamilyPresentationFits(UI_SETTINGS, "walk_guider_back", PCHIPS_NONE)
                && PawnGuideSpeakAs(R, GSHOW_BACK, "walk_guider_back", nowMs)) { R.backOwed = false; return; } // spent only by its presentation
        }
    }
    if (R.interrupt.hasShow) {
        // Step 3: the interrupted show's own resumption, by its
        // captured delivery state. While the component stands,
        // no new guide show begins (the cascade below is never
        // reached): deferrals here are permitted only because
        // this step retries when the block clears (§9.3).
        int kind = R.interrupt.showKind; const char* id = R.interrupt.showId; int stop = R.interrupt.showStop;
        if (R.interrupt.delivery == GINT_DELIVERY_MID) {
            if (!PawnCrossroadsStageFree()) return;
            if (!PawnFamilyPresentationFits(ui, id, kind == GSHOW_OFFER ? PCHIPS_OFFER : PCHIPS_NONE)) return; // unfit: the component stands unconsumed and retries
            if (PawnGuideSpeakAs(R, kind, id, nowMs)) { // a fresh delivery of the captured line - the typewriter starts over
                if (kind == GSHOW_CHAPTER) { R.showStop = stop; PawnGuideHoldRearm(R, G.stopCount, stop, nowMs); } // fix round 2: the restored presentation accumulates against the hold's remaining budget (a no-op when no hold stands)
                R.interrupt.hasShow = false; PawnGuideInterruptSyncActive(R);
            }
            return;
        }
        if (R.interrupt.delivery == GINT_DELIVERY_COMPLETED) {
            if (!PawnCrossroadsStageFree()) return;
            if (!PawnFamilyPresentationFits(ui, id, kind == GSHOW_OFFER ? PCHIPS_OFFER : PCHIPS_NONE)) return; // unfit: the component stands unconsumed and retries
            if (PawnGuideReshowAs(R, kind, id, nowMs)) { // a finished reshow of the captured line
                if (kind == GSHOW_CHAPTER) { R.showStop = stop; PawnGuideHoldRearm(R, G.stopCount, stop, nowMs); } // fix round 2: the restored presentation accumulates against the hold's remaining budget - from THIS moment, not the reshow's reset startMs plus a fresh duration (a no-op when no hold stands)
                R.interrupt.hasShow = false; PawnGuideInterruptSyncActive(R);
            }
            return;
        }
        if (R.interrupt.delivery == GINT_DELIVERY_SUSPENDED || R.interrupt.delivery == GINT_DELIVERY_DISMISSED) {
            // Hand the show back to the live show state, exactly
            // as the switch-off found it: a suspended show
            // re-enters the suspension discipline with its
            // recorded verdict (the suspended branch above serves
            // it); a dismissed show returns to dismissal
            // processing and is NEVER re-presented (the show
            // block above runs it). Either handoff lands on the
            // next tick.
            R.show = kind; R.showId = id; R.showStop = stop; R.showSeen = true;
            if (R.interrupt.delivery == GINT_DELIVERY_SUSPENDED) { R.suspended = true; R.suspendedMid = R.interrupt.suspendedMid; }
            R.interrupt.hasShow = false; PawnGuideInterruptSyncActive(R);
            return;
        }
        return; // a held component with no delivery state: stand (unreachable by construction)
    }
    if (G.isSettings && R.interrupt.hasLater && !R.laterOwed) {
        // Step 4: the record's owed-acknowledgement component
        // rejoins HERE, as the flag itself - the cascade below
        // serves guide_later in its baseline position. (The flag
        // can be handed off while other components stand; its
        // presentation is a show, and waits in the flag until the
        // stage frees, exactly as an ordinary owed guide_later
        // does.)
        R.laterOwed = true;
        R.interrupt.hasLater = false; PawnGuideInterruptSyncActive(R);
    }

    // ---- the presentations ----
    if (g_Dlg.active) return;
    int state = PawnGuideDefState(G);
    int cursor = PawnGuideDefCursor(G);
    if (G.isSettings && state != 1 && PawnGuideOffer() == 0 && !PawnTourStateOn()) {
        // the offer: asked on the Settings page only, and only
        // while the tour is not running - its own presentation
        // rule, kept from baseline: the crossroads owns a
        // tour-running family entry (its question must win the
        // stage over the offer, and an unfit question deferred
        // for the visit must not be pre-empted by the offer
        // slipping in underneath). Section 7.3(b)'s ungating
        // covers an In-Progress guide's service. Fix round
        // (review P2-3): the gate is "not In Progress", not
        // "state 0" - a foreign Completed or Ended record with
        // the offer still unanswered (STA-F12's construction)
        // must still be able to ask its question, or the
        // (iii-a) status promises a question that can never
        // appear while both guide rows refuse on it. Honest
        // play cannot tell the difference: a guide that really
        // ran has its offer answered (1, 2 or 3) long before
        // it can complete or end, so states 2/3 at offer 0
        // arise only from foreign or migrated records.
        if (!PawnFamilyPresentationFits(UI_SETTINGS, "guide_offer", PCHIPS_OFFER)) return; // §6.4.7: unfit, the offer does not start - it stays due and is re-attempted on later ticks
        if (PawnGuideSpeakAs(R, GSHOW_OFFER, "guide_offer", nowMs)) R.offerUp = true;
        return;
    }
    if (G.isSettings && R.laterOwed) {
        if (!PawnFamilyPresentationFits(UI_SETTINGS, "guide_later", PCHIPS_NONE)) return; // §6.4.7: unfit, it stays owed
        if (PawnGuideSpeakAs(R, GSHOW_LATER, "guide_later", nowMs)) R.laterOwed = false;
        return;
    }
    if (state != 1) return;
    if (cursor == G.pastEnd && (*G.rec & PAWN_GUIDE_FLAG_DONE)) {
        // §5.2.5 stage 2: the mark stands (the last stop
        // completed) with the closing sequence unfinished:
        // the done line is restored as a finished bubble, never
        // re-delivered. This branch stands AHEAD of the
        // past-the-end return below - the baseline's restore
        // discipline, per guide.
        PawnGuideReshowAsGated(G, R, GSHOW_DONE, G.doneLine, nowMs); // §6.4.7: the restoration paths are gated like fresh presentations - unfit, this standing per-tick retry (§6.4.8's audited non-branch: no pending state) simply retries next tick
        return;
    }
    if (cursor >= G.pastEnd) return;
    if (G.isSettings && R.askOwed) {
        // S7's second line is owed (guide_offswitch was
        // dismissed at an unfit layout): it retries here, ahead
        // of everything else at the stop - the ask is the stop's
        // own pending business, not a fresh presentation
        if (!PawnFamilyPresentationFits(UI_SETTINGS, "walk_guider_ask", PCHIPS_NONE)) return; // unfit, it stays owed
        if (PawnGuideSpeakAs(R, GSHOW_ASK, "walk_guider_ask", nowMs)) R.askOwed = false;
        return;
    }
    if (G.isSettings && R.langSampleOwed) {
        // Step 3B: the language stop's sample is owed (the flip
        // landed and the ask stands dismissed): it retries here,
        // ahead of the stop presentations, like the ask's own
        // owed line above
        if (!PawnFamilyPresentationFits(UI_SETTINGS, "walk_language_sample", PCHIPS_NONE)) return; // unfit, it stays owed
        if (PawnGuideSpeakAs(R, GSHOW_LANG_SAMPLE, "walk_language_sample", nowMs)) R.langSampleOwed = false;
        return;
    }
    if (G.isSettings && R.langReturnOwed) {
        // Step 3B: the return is owed (the flip-back landed but
        // the line could not present at the sample's dismissal)
        if (!PawnFamilyPresentationFits(UI_SETTINGS, "walk_language_return", PCHIPS_NONE)) return; // unfit, it stays owed
        if (PawnGuideSpeakAs(R, GSHOW_LANG_RETURN, "walk_language_return", nowMs)) R.langReturnOwed = false;
        return;
    }
    if (!G.isSettings && R.potatoOwed) {
        if (!PawnFamilyPresentationFits(UI_GRAPHICS, "guide_potato_chapter", PCHIPS_NONE)) return; // §6.4.7: unfit, it stays owed
        if (PawnGuideSpeakAs(R, GSHOW_POTATO, "guide_potato_chapter", nowMs)) {
            R.potatoOwed = false; // G1's owed second half has its own line; the §4 potato REACTION keeps guide_potato
            if (R.stopLatched[PAWN_STOP_G_ACCIDENT] && g_Dlg.complete) PawnGuideHoldSet(R, PAWN_GUIDE_GRAPHICS_STOPS, PAWN_STOP_G_ACCIDENT, g_Dlg.totalChars * PAWN_TYPE_MS, nowMs); // v1.98.5: born complete AND already latched (the change landed before the potato could present - animations off): the carry-on owes it its typing duration first, exactly as at a chapter's SpeakStop
        }
        return;
    }
    if (!G.isSettings) {
        // fix round 1 (P2), re-keyed: the budget joke's
        // obligation is DERIVED here, not only remembered in the
        // runtime flag: the flag is set after G0's durable
        // advance (in PawnGuideAdvanceStop), so a restart in
        // that interval starts with it false, the cursor already
        // at G1 and the persisted joke flag unset - and the joke
        // would be lost for good. The persisted record proves
        // the obligation on its own: the cursor only passes G0
        // by completing it, and a presented joke sets its flag -
        // so a running Graphics guide at cursor >= 1 with the
        // flag unset holds an unspent joke, owed exactly as the
        // no-restart path owes it, and the branch below serves
        // it ahead of the pending stop.
        if (cursor >= 1 && !(g_Pawn.guidegfx & PAWN_GUIDE_FLAG_JOKE_BUDGET)) R.budgetJokeOwed = true;
        if (R.budgetJokeOwed) {
            // v1.98.2: the budget joke rides G0's COMPLETION -
            // guide_preset led, the player pulled the lever, and
            // the aside lands behind the change, ahead of G1's
            // presentation (the v1.98.1 shape cold-opened the
            // Graphics act with it, in front of the instruction
            // it blocked, and the owner found it did not land).
            // The §6.4.7 fit gate stands BEFORE the one-shot flag
            // is set, the existing joke discipline; unfit, it
            // stays owed and G1 does not present behind it.
            if (!PawnFamilyPresentationFits(UI_GRAPHICS, "joke_budget", PCHIPS_NONE)) return; // unfit, it stays owed
            g_Pawn.guidegfx |= PAWN_GUIDE_FLAG_JOKE_BUDGET; // set at presentation, the accepted one-shot pattern
            if (PawnGuideSpeakAs(R, GSHOW_JOKE, "joke_budget", nowMs)) R.budgetJokeOwed = false;
            return;
        }
    }
    if (G.isSettings && R.resetTriedOwed) {
        // v1.98.2: S8's tried line is owed (the guided press
        // landed at an unfit layout): it retries here, ahead of
        // the stop presentations - S9 does not present while the
        // Reset stop's own business stands
        if (!PawnFamilyPresentationFits(UI_SETTINGS, "walk_reset_tried", PCHIPS_NONE)) return; // unfit, it stays owed
        if (PawnGuideSpeakAs(R, GSHOW_RESET_TRIED, "walk_reset_tried", nowMs)) { R.resetTriedOwed = false; R.showStop = 8; }
        return;
    }
    if (R.lockedOwed) {
        // v1.98.5: a cut-off press was intercepted at an unfit
        // layout: its answer retries here, ahead of the pending
        // stop - the player is owed the answer before the walk
        // moves on. An answer whose guide is no longer running
        // is dropped, never delivered late.
        if (state != 1) { R.lockedOwed = false; R.lockedOwedId = nullptr; }
        else if (!PawnFamilyPresentationFits(G.homePage, R.lockedOwedId, PCHIPS_NONE)) return; // unfit, it stays owed
        else if (PawnGuideSpeakAs(R, GSHOW_LOCKED, R.lockedOwedId, nowMs)) { R.lockedOwed = false; R.lockedOwedId = nullptr; R.showStop = -1; return; }
        else return; // the stage refused: it stays owed
    }
    if (!G.isSettings && cursor == PAWN_STOP_G_ACCIDENT && R.accidentLineDone) return; // G1 has spoken and its potato has been presented: the stop completes at the potato's dismissal - its line is not re-presented
    if ((G.stops[cursor].kind == STOP_TRY || (!G.isSettings && cursor == PAWN_STOP_G_ACCIDENT)) && R.stopLatched[cursor] && R.stopPresented[cursor]) { // G1's plain case latches and retries exactly like a TRY stop's
        // The latch stands with no dismissal pending (the change
        // landed after the line was dismissed) - the advance
        // retries here, at the guide's next tick, behind the same
        // checked save. While it keeps failing the stop stays
        // pending with the latch standing, and its line is NOT
        // re-presented: the player already fulfilled its request.
        // v1.98.3: the presented condition is load-bearing now -
        // the latch arms at PENDING, so it can stand before the
        // line has ever been shown; this retry is only for a stop
        // whose line HAS been shown. An unpresented stop falls
        // through to its presentation below, and the carry-on
        // completes it once the line has delivered in full.
        if (PawnGuideAdvanceStop(G, R)) {
            R.stopLatched[cursor] = false; R.stopDismissed[cursor] = false;
            if (!G.isSettings && !R.doneSpoken && PawnGuideDefCursor(G) == G.pastEnd && (*G.rec & PAWN_GUIDE_FLAG_DONE)) {
                // the latch-retry closed the Graphics guide:
                // its done line is delivered fresh at this seam
                // too (the dismissal seam's twin) - and, like
                // the twin, only once per closing sequence
                if (PawnFamilyPresentationFits(UI_GRAPHICS, "guide_done_gfx", PCHIPS_NONE) && PawnGuideSpeakAs(R, GSHOW_DONE, "guide_done_gfx", nowMs)) R.doneSpoken = true;
            }
        }
        return;
    }
    if ((G.stops[cursor].kind == STOP_TRY || (!G.isSettings && cursor == PAWN_STOP_G_ACCIDENT)) && R.stopDismissed[cursor]) return; // shown-and-dismissed for this run - it is not re-presented; the stop waits for its change
    if (G.isSettings && cursor == PAWN_STOP_S_OFF && R.stopDismissed[PAWN_STOP_S_OFF]) return; // guide_offswitch was dismissed: the ask owns the stop now (owed above, or already presented and answered)
    if (G.isSettings && cursor == PAWN_STOP_S_LANGUAGE && R.langStage == 0 && R.stopDismissed[PAWN_STOP_S_LANGUAGE] && !R.langFlipBanked && !R.langNudgeDone
        && R.langAskDismissedMs > 0 && nowMs - R.langAskDismissedMs >= PAWN_LANG_NUDGE_MS) {
        // Step 3B: the ask was dismissed, no flip came, and the
        // wait has run long - the one nudge. A comment-class show
        // (GSHOW_JOKE): its dismissal is inert for the stop, and
        // it is spent by its presentation, once per stop.
        const char* nudgeId = g_Pawn.lang == 1 ? "walk_language_nudge_en" : "walk_language_nudge_ar";
        if (!PawnFamilyPresentationFits(UI_SETTINGS, nudgeId, PCHIPS_NONE)) return; // unfit, it stays owed
        if (PawnGuideSpeakAs(R, GSHOW_JOKE, nudgeId, nowMs)) R.langNudgeDone = true;
        return;
    }
    if (G.isSettings && cursor == PAWN_STOP_S_LANGUAGE && R.langStage > 0) return; // Step 3B: the beat has moved past its ask - the sample and the return own the stop (served above as owed lines, or already up)
    if (G.isSettings && cursor == PAWN_STOP_S_LANGUAGE && R.stopDismissed[PAWN_STOP_S_LANGUAGE]) return; // Step 3B: the ask was dismissed - the stop waits for its flip (the nudge above is its only other voice)
    const PawnStopDef& st = G.stops[cursor];
    if (G.isSettings && cursor == 0 && !(g_Pawn.guide & PAWN_GUIDE_FLAG_JOKE_BUBBLE)) {
        // the opening joke: the Settings guide's first breath,
        // ahead of its first stop's line - it needs no focus
        // (his presence is the occasion). Its flag is set at
        // presentation, the accepted one-shot pattern.
        if (!PawnFamilyPresentationFits(UI_SETTINGS, "joke_bubble", PCHIPS_NONE)) return; // §6.4.7: unfit, the joke does not start - its flag is set only on a gated presentation attempt, so it stays presentable
        g_Pawn.guide |= PAWN_GUIDE_FLAG_JOKE_BUBBLE;
        if (PawnGuideSpeakAs(R, GSHOW_JOKE, "joke_bubble", nowMs)) return;
    }
    // v1.98.1: NO focus gate stands here. The walk leads (§5):
    // a pending stop on its home page presents on the guide's
    // own initiative - line and marker together - and the
    // player's change on its row carries the walk on. The
    // chapter-era rule that a stop waited for the player's
    // focus (hover included) on its own row stalled the chain
    // at every stop in real play: an unpresented stop cannot
    // latch a change, so nothing carried on until the player
    // pointed at each row in turn. Focus keeps its other jobs
    // (the ambient reactions in PawnNoteSettingsFocus live
    // outside the guide); the walk never consults it.
    if (!PawnFamilyPresentationFits(st.page, PawnGuideStopLineId(G, cursor), PCHIPS_NONE)) return; // §6.4.7: unfit, the stop does not start - the pending state that produced it is untouched and it is re-attempted on later ticks. The gate stands BEFORE G1's accident below: a viable-but-unfit layout must not partially start the stop (no quality change, no accident transaction) while its instruction defers
    if (!G.isSettings && cursor == PAWN_STOP_G_ACCIDENT) { PawnGuideEnsureStop7Disposition(settings.quality); PawnGuidePerformAccident(); } // the accident performs at its stop's presentation, before the instruction line speaks - and only once the instruction is known to fit, and only when the persisted disposition says Eligible (§9.4)
    if (PawnGuideSpeakStop(G, R, cursor, nowMs)) {
        R.stopPresented[cursor] = true; // presentation in this run is what arms the stop's MARKER (§5.3.2) - the latch has armed at pending since v1.98.3, so a change landing before this moment is banked, and the carry-on spends it once this line has delivered in full
        if (R.stopLatched[cursor] && g_Dlg.complete) PawnGuideHoldSet(R, G.stopCount, cursor, g_Dlg.totalChars * PAWN_TYPE_MS, nowMs); // fix round 1: the latch stood at this presentation AND the line was born complete (animations off - complete in the same instant it is spoken): the carry-on owes it its typing duration, or the banked latch would retire it unread on the next tick. Fix round 2: the debt is recorded as a remaining presented-time budget, banked across any interruption, so the interval survives the doors round 1 left open
    }
}

// The tick's guide entry: the page's own guide runs its full
// service; on the Graphics page the Settings guide additionally
// runs its shadow pass (the offer's page-independent dismissal
// processing, §3.2). Neither service reads the tour's state
// (§7.3) and neither reads the other's (§3, I4).
static void PawnGuideService(int nowMs) {
    // Wave 2 (section 8.5) step 1 of the switch-off return order,
    // hoisted to the tick entry and run for BOTH guides on any
    // family tick (separation): the record's pending-restoration
    // component is re-armed in its section 6.4.8 position -
    // ahead of the cascade, the stage reserved - and consumed at
    // the handoff. It is page-blind by the W6(o)/(s) pins: the
    // flip lives on Settings, the restoration may belong to the
    // Graphics guide, and the re-arm lands on the Settings tick;
    // the retry itself still waits for the owning guide's own
    // service on its home page. It precedes everything: it
    // completes a dismissal the player already made.
    for (int gi = 0; gi < 2; gi++) {
        PawnGuideRt& R = gi == 0 ? g_GuideRtS : g_GuideRtG;
        if (R.interrupt.hasRestore && !R.pendingRestore) {
            PawnGuideArmPendingRestore(R, R.interrupt.restoreKind, R.interrupt.restoreId, R.interrupt.restoreStop);
            R.interrupt.hasRestore = false; PawnGuideInterruptSyncActive(R);
        }
    }
    if (ui == UI_SETTINGS) {
        PawnGuideServiceFor(kGuideS, g_GuideRtS, nowMs, false);
    } else if (ui == UI_GRAPHICS) {
        PawnGuideServiceFor(kGuideS, g_GuideRtS, nowMs, true);
        PawnGuideServiceFor(kGuideG, g_GuideRtG, nowMs, false);
    }
}

// ------------------- §5.3 (v1.97.0): the crossroads -------------------
// The choice node where the running tour and the guide collide on a
// family page. It is a DEDICATED state in the family machinery - not
// a guide show (the guide is not running) and not a §9.6 reaction (no
// budget discards it). Triggered on the family ENTRY edge (see
// PawnCrossroadsNoteEntry, called from the tick's visit edge) while
// the tour runs unsuspended and the guide does not; hopping inside
// the family never re-triggers it. Its home is the page that asked,
// and both acknowledgements inherit that home (§8.9): while a
// crossroads presentation owns the stage, its home predicate ALONE
// decides showHere - PawnGuideShowAtHome() is never OR-ed in for it.
enum { XSHOW_NONE = 0, XSHOW_QUESTION, XSHOW_STAY, XSHOW_TOGUIDE };
static int g_XRoadShow = XSHOW_NONE;          // what the crossroads currently has on screen
static const char* g_XRoadShowId = nullptr;   // its line id - a dismissal is matched against the live dialogue
static bool g_XRoadShowSeen = false;          // the shown line was observed active; its disappearance is a dismissal
static bool g_XRoadSuspended = false;         // the show was up when the player hopped to the other family page; it resumes at home
static bool g_XRoadSuspendedMid = false;      // ... and its line was still delivering (re-speak, not reshow)
static int g_XRoadHome = 0;                   // the page that asked (UI_SETTINGS / UI_GRAPHICS); the acknowledgements inherit it
static bool g_XRoadPending = false;           // the question is owed presentation at home (the entry edge fired; the stage has not freed yet)
static bool g_XRoadStayOwed = false;          // the stay acknowledgement is owed presentation at home
static bool g_XRoadToGuideOwed = false;      // the to-guide acknowledgement is owed presentation at home (Graphics only)
static const char* g_XRoadToGuideId = "crossroads_to_guide_gfx"; // which acknowledgement line is owed (§7.2: the resolved and unresolved Graphics answers speak different lines; the answer stores its line here and the owed retry speaks the same one)
static int g_XRoadDeclinedVisit = -1;         // the family visit whose stay/question dismissal ended his presence for the rest of that visit (§5.3.1), keyed to g_FamilyVisit in the fiddle counter's pattern

static void PawnCrossroadsClearShow() {
    g_XRoadShow = XSHOW_NONE; g_XRoadShowId = nullptr; g_XRoadShowSeen = false;
    g_XRoadSuspended = false; g_XRoadSuspendedMid = false;
}
static bool PawnCrossroadsSpeakAs(int kind, const char* id, int nowMs) {
    if (!PawnSpeak(id, PRIO_TOUR, nowMs)) return false;
    g_XRoadShow = kind; g_XRoadShowId = id; g_XRoadShowSeen = true;
    return true;
}
static bool PawnCrossroadsReshowAs(int kind, const char* id, int nowMs) {
    if (!PawnReshowCompleted(id, PRIO_TOUR, nowMs)) return false;
    g_XRoadShow = kind; g_XRoadShowId = id; g_XRoadShowSeen = true;
    return true;
}
static bool PawnCrossroadsAtHome() { return g_XRoadShow != XSHOW_NONE && g_XRoadHome == ui; } // §8.9's own home predicate
static bool PawnCrossroadsStageFree() { return !g_Dlg.active && g_Flow == FLOW_NONE && g_GuideRtS.show == GSHOW_NONE && g_GuideRtG.show == GSHOW_NONE && !g_FamReact.active && g_XRoadShow == XSHOW_NONE; }
// §6.4.8's reservation, re-keyed: a family presentation on a page
// waits while THAT page's guide holds a pending restoration (the
// reaction rule's shape - the reservation reads the home page's
// guide, never the other page's).
static bool PawnGuideRestorePends() { return g_GuideRtS.pendingRestore || g_GuideRtG.pendingRestore; } // section 6.4.8's reservation is a STAGE reservation, stage-wide and page-blind exactly as at baseline (one shared stage; the brief splits the pending-restore STATE per guide but names no change to the reservation's scope - the T9 pending svc chapter pins the cross-page case: an acknowledgement owed on Graphics refused while a restoration pends on Settings)

// Silence and Reset stop the crossroads' PRESENTATION by its own
// state; the tour record (SUSPENDED included) is untouched (§5.3.2.7:
// PawnSilence behaves as today and SUSPENDED stands).
static void PawnCrossroadsStopPresentation() {
    if (g_Dlg.active && g_Dlg.line && g_XRoadShowId && strcmp(g_Dlg.line->id, g_XRoadShowId) == 0) PawnDialogueStop();
    PawnCrossroadsClearShow();
    g_XRoadPending = false; g_XRoadStayOwed = false; g_XRoadToGuideOwed = false;
}

// The entry edge (the tick's family-visit increment): every trigger
// condition of §5.3 stands here - consent Accepted, enabled, the tour
// In progress and NOT suspended (the effective predicate), the guide
// not In progress, the family layout viable for this page, and no
// onboarding flow active. The question itself is presented by the
// service below, into a free stage at home.
static void PawnCrossroadsNoteEntry() {
    if (g_XRoadDeclinedVisit == g_FamilyVisit) return; // this visit already declined him (defensive: the edge fires once per visit)
    if (g_XRoadShow != XSHOW_NONE || g_XRoadPending) return;
    if (g_Pawn.consent != 1 || !g_Pawn.enabled) return;
    if (!PawnTourStateOn()) return; // running and unsuspended - StateOn IS that predicate now
    if (PawnGuideDefState(PawnGuideForPage(ui)) == 1) return; // Separation §7.2: the trigger gates on the CURRENT page's guide only - the other page's guide running is no bar (and no trigger either)
    if (g_Flow != FLOW_NONE) return; // no onboarding flow
    if (!PawnFamilyLayoutViable(winW, winH, ui == UI_GRAPHICS ? 1 : 0)) return;
    g_XRoadHome = ui;
    g_XRoadPending = true;
}

// The crossroads' answers. Chip 8 ("Finish the tour first", §5.3.1):
// the stay acknowledgement replaces the question on the same page;
// its dismissal (processed by the service) ends his family presence
// for the rest of the visit. Chip 9 ("Guide me here", §5.3.2): ONE
// checked transaction - set SUSPENDED, clear the tour row's End-tour
// arm (on success only; a failure leaves the arm exactly as it stood),
// and start the guide exactly as the guide row's Start does - or, if
// the offer is unresolved, SUSPENDED + arm-clear only and the offer
// presents next under its own rules. On failure BOTH records roll
// back and the question stays up, nothing changed.
static void PawnAnswerCrossroads(bool guideHere, int nowMs) {
    if (g_XRoadShow != XSHOW_QUESTION) return;
    if (!guideHere) {
        PawnCrossroadsClearShow();
        PawnDismissLine(nowMs); // the question goes; the acknowledgement follows into the freed stage
        g_XRoadStayOwed = true;
        if (!PawnGuideRestorePends() && PawnCrossroadsStageFree() && PawnFamilyPresentationFits(g_XRoadHome, "crossroads_stay", PCHIPS_NONE) && PawnCrossroadsSpeakAs(XSHOW_STAY, "crossroads_stay", nowMs)) g_XRoadStayOwed = false; // §6.4.7: an unfit acknowledgement is not spoken - it stays owed and the service retries it; fix round: §6.4.8's reservation also refuses this immediate attempt - it stays owed the same way
        return;
    }
    // Separation §7.2: the answer PARKS the tour in its own
    // transaction - SUSPENDED sets and the owner is written with
    // it: the page's guide, when the offer stands resolved and
    // that guide starts in this same transaction; PENDING, when
    // the offer is unresolved (the offer then presents under its
    // own rules, and its Now answer - or the guide row's Start -
    // binds the owner to the guide that actually starts).
    const PawnGuideDef& G = PawnGuideForPage(g_XRoadHome);
    PawnGuideRt& R = PawnGuideRtFor(G);
    int prevGuide = g_Pawn.guide, prevGuideGfx = g_Pawn.guidegfx, prevBeat = g_Pawn.beat;
    bool offerUnresolved = (PawnGuideOffer() == 0);
    g_Pawn.beat |= PAWN_BEAT_FLAG_SUSPENDED;
    PawnBeatSetOwner(offerUnresolved ? PAWN_OWNER_PENDING : G.owner);
    if (!offerUnresolved) PawnGuideFreshStartWrite(G); // the guide row's Start write: fresh run at stop 0, accident/done flags reset; offer, joke flags and natural history preserved
    if (!SaveSettings()) { g_Pawn.guide = prevGuide; g_Pawn.guidegfx = prevGuideGfx; g_Pawn.beat = prevBeat; return; } // rollback of every record the answer touched; the arm was never cleared, so it stands as it stood - and the question stays up
    g_TourRowEndArmed = false; // the arm is cleared by the SUSPENSION, on success only - on both successful shapes (guide started, or offer still to come)
    if (!offerUnresolved) PawnGuideFreshStartRuntime(G, R); // the new run's session resets, the guide row Start's mirrored
    int home = g_XRoadHome;
    PawnCrossroadsClearShow();
    PawnDismissLine(nowMs);
    if (home == UI_GRAPHICS) {
        // §5.3.2.4/§7.2: on Graphics he acknowledges - a plain
        // comment, click-to-dismiss, discarded if the player
        // leaves the family first, never re-presented. The line
        // splits by the offer's state: resolved, the Graphics
        // guide has just begun behind the suspension
        // (crossroads_to_guide_gfx); unresolved, the suspension
        // stands with its question still to come
        // (crossroads_to_guide_gfx_offer). On Settings there is
        // no acknowledgement: the offer or joke_bubble follows.
        g_XRoadHome = home;
        g_XRoadToGuideId = offerUnresolved ? "crossroads_to_guide_gfx_offer" : "crossroads_to_guide_gfx";
        g_XRoadToGuideOwed = true;
        if (!PawnGuideRestorePends() && PawnCrossroadsStageFree() && PawnFamilyPresentationFits(home, g_XRoadToGuideId, PCHIPS_NONE) && PawnCrossroadsSpeakAs(XSHOW_TOGUIDE, g_XRoadToGuideId, nowMs)) g_XRoadToGuideOwed = false; // §6.4.7: an unfit acknowledgement is not spoken - it stays owed and the service retries it; fix round: §6.4.8's reservation also refuses this immediate attempt - it stays owed the same way
    }
}

// The crossroads service: runs on family ticks, ahead of the guide
// service (the question must win the stage over the guide's offer -
// once it is up, the guide service's own stage checks keep it out).
// Dismissal processing mirrors the guide's: home-bound, with the
// guide's suspension discipline for intra-family hops.
static void PawnCrossroadsService(int nowMs) {
    if (g_XRoadShow != XSHOW_NONE) {
        if (g_XRoadSuspended) {
            if (g_XRoadHome != ui) return; // still away from home: the show waits
            if (PawnGuideRestorePends()) return; // fix round (diff review P2): §6.4.8's reservation binds this service too - while a dismissal restoration pends, no crossroads presentation takes the stage; the show stays suspended and retries on a later tick
            if (!PawnFamilyPresentationFits(g_XRoadHome, g_XRoadShowId, g_XRoadShow == XSHOW_QUESTION ? PCHIPS_CROSSROADS : PCHIPS_NONE)) return; // fix round (diff review P2): the resume is a NEW presentation at the current layout and is fit-gated like one (the question with its chip set) - a resize during the suspension can make it unfit; unfit, the show stays suspended and retries on a later tick, nothing consumed
            bool mid = g_XRoadSuspendedMid;
            int kind = g_XRoadShow; const char* id = g_XRoadShowId;
            g_XRoadSuspended = false; g_XRoadSuspendedMid = false;
            bool ok = mid ? PawnCrossroadsSpeakAs(kind, id, nowMs) : PawnCrossroadsReshowAs(kind, id, nowMs);
            if (!ok) g_XRoadSuspended = true; // a higher line holds the stage: stay suspended and retry
            return;
        }
        if (g_Dlg.active && g_Dlg.line && g_XRoadShowId && strcmp(g_Dlg.line->id, g_XRoadShowId) == 0) {
            if (g_XRoadHome != ui) { // hopped inside the family: suspend with the guide's discipline, resume at home
                g_XRoadSuspendedMid = !g_Dlg.complete;
                g_XRoadSuspended = true;
                PawnDialogueStop();
                return;
            }
            g_XRoadShowSeen = true;
            return;
        }
        if (g_Dlg.active) return; // a different line holds the stage: wait
        if (g_XRoadHome != ui) return; // a dismissal is processed at home only (the guide's rule)
        int kind = g_XRoadShow; bool seen = g_XRoadShowSeen;
        PawnCrossroadsClearShow();
        if (seen && (kind == XSHOW_QUESTION || kind == XSHOW_STAY)) {
            // §5.3.1.2/.3: the stay acknowledgement's dismissal -
            // and the question's own bubble dismissal, which is the
            // same answer minus the line - end his family presence
            // for the rest of this visit. Nothing is recorded beyond
            // the visit: the choice re-offers next visit, never a
            // permanent suppression.
            g_XRoadDeclinedVisit = g_FamilyVisit;
        }
        return; // the to-guide acknowledgement's dismissal is a plain comment dismissal: nothing follows it
    }
    // owed acknowledgements (their answer path already attempted an
    // immediate presentation; this retries into a freed stage)
    if (g_XRoadStayOwed) {
        if (PawnGuideRestorePends()) return; // fix round (diff review P2): §6.4.8's reservation - the owed acknowledgement waits while a dismissal restoration pends; it stays owed
        if (ui != g_XRoadHome || !PawnCrossroadsStageFree()) return;
        if (!PawnFamilyPresentationFits(g_XRoadHome, "crossroads_stay", PCHIPS_NONE)) return; // §6.4.7 fit gate: unfit, the acknowledgement stays owed and is re-attempted on later ticks
        if (PawnCrossroadsSpeakAs(XSHOW_STAY, "crossroads_stay", nowMs)) g_XRoadStayOwed = false;
        return;
    }
    if (g_XRoadToGuideOwed) {
        if (PawnGuideRestorePends()) return; // fix round (diff review P2): §6.4.8's reservation - the owed acknowledgement waits while a dismissal restoration pends on the acknowledgement's own page; it stays owed
        if (ui != g_XRoadHome || !PawnCrossroadsStageFree()) return;
        if (!PawnFamilyPresentationFits(g_XRoadHome, g_XRoadToGuideId, PCHIPS_NONE)) return; // §6.4.7 fit gate: unfit, the acknowledgement stays owed and is re-attempted on later ticks
        if (PawnCrossroadsSpeakAs(XSHOW_TOGUIDE, g_XRoadToGuideId, nowMs)) g_XRoadToGuideOwed = false;
        return;
    }
    if (g_XRoadPending) {
        if (PawnGuideRestorePends()) return; // fix round (diff review P2): §6.4.8's reservation - the question waits while a dismissal restoration pends; it stays pending for the visit
        if (ui != g_XRoadHome) return; // the question presents only on the page that asked
        if (!PawnTourStateOn() || PawnGuideDefState(PawnGuideForPage(g_XRoadHome)) == 1 || g_Flow != FLOW_NONE) { g_XRoadPending = false; return; } // the trigger state dissolved before the stage freed (the asking page's guide started meanwhile - §7.2's per-page gate)
        if (!PawnCrossroadsStageFree()) return; // a busy stage retries on later ticks within the visit
        if (!PawnFamilyPresentationFits(g_XRoadHome, "crossroads_tour", PCHIPS_CROSSROADS)) return; // §6.4.7 fit gate: the question WITH its chips - unfit, it stays owed for the visit and is re-attempted on later ticks
        if (PawnCrossroadsSpeakAs(XSHOW_QUESTION, "crossroads_tour", nowMs)) g_XRoadPending = false;
        return;
    }
}

// ------------------- §5.4 (v1.97.0): tut_ended's service -------------------
// While the owed flag stands, the family service on Settings attempts
// the presentation each tick - at TOUR priority into a free stage,
// click-to-dismiss; a busy stage retries on later ticks within the
// visit, and dismissal clears the flag. (Its presence ground is in
// PawnFamilyPresent, beside the g_GuideLaterOwed precedent.)
static bool g_TutEndedShow = false;     // tut_ended is currently on screen through this service
static bool g_TutEndedShowSeen = false; // ... and was observed active; its disappearance is its dismissal

// (The Step 5 fix round's ownership predicate stood here: it
// audited every dismissal consumer on the stage to bound the
// transition's orphan-clear. The 8 Dec redesign removed the
// pending transition - and with it the clear - whole; the
// audit's conclusion is what makes the removal safe: no
// machinery in the current design force-clears another
// system's line. The audit itself is recorded in
// Arabic_Expansion_Step5_Fix_Round_Report.md.)

static void PawnTutEndedService(int nowMs) {
    if (g_TutEndedShow) {
        if (g_Dlg.active && g_Dlg.line && strcmp(g_Dlg.line->id, "tut_ended") == 0) { g_TutEndedShowSeen = true; return; }
        if (g_Dlg.active) return; // a different line holds the stage: wait
        g_TutEndedShow = false;
        if (g_TutEndedShowSeen) g_TutEndedOwed = false; // dismissal clears the owed flag
        g_TutEndedShowSeen = false;
        return;
    }
    if (!g_TutEndedOwed) return;
    if (PawnGuideRestorePends()) return; // fix round (diff review P2): §6.4.8's reservation binds this service too (it runs ahead of the guide service, where the retry lives) - tut_ended waits while a dismissal restoration pends in EITHER guide (the stage is one, the reservation stage-wide); it stays owed within the visit
    if (ui != UI_SETTINGS) return; // it lands on Settings only; Graphics neither presents it nor gains presence from it
    if (!PawnCrossroadsStageFree()) return; // a busy stage retries on later ticks within the visit
    if (!PawnFamilyPresentationFits(UI_SETTINGS, "tut_ended", PCHIPS_NONE)) return; // §6.4.7 fit gate: unfit, tut_ended stays owed within the visit and is retried on later ticks (§5.4's discipline)
    if (PawnSpeak("tut_ended", PRIO_TOUR, nowMs)) { g_TutEndedShow = true; g_TutEndedShowSeen = true; }
}

// Leaving the family ends the crossroads' visit and drops an
// unpresented tut_ended (a dropped moment is not owed across visits);
// intra-family hops reach neither - they are not exits. A crossroads
// line or tut_ended still up dies with the page.
static void PawnFamilyExitPresentations() {
    if (g_XRoadShow != XSHOW_NONE) PawnCrossroadsStopPresentation();
    g_XRoadPending = false; g_XRoadStayOwed = false; g_XRoadToGuideOwed = false;
    if (g_TutEndedShow && g_Dlg.active && g_Dlg.line && strcmp(g_Dlg.line->id, "tut_ended") == 0) PawnDialogueStop();
    g_TutEndedShow = false; g_TutEndedShowSeen = false;
    g_TutEndedOwed = false; // §5.4.2: dropped, unpresented or not, at family exit
    g_GuideRtS.backOwed = false; // §8.3: the walk_guider_back reaction dies unpresented at family exit
}

// ----------------------------- presence + the frame tick -----------------------------
// (g_WasOnMain is declared with g_Visit above - the music note reads it.)
static int g_MainSinceMs = 0;
static int g_LastInputMs = 0;
static bool g_OffBackPending = false;
static int g_PokeIdx = 0;
static int g_LastPokeMs = -100000;

bool PawnPresent() {
    if (g_Pawn.consent == 1) return g_Pawn.enabled != 0;
    if (g_Pawn.consent == 0) return g_Flow != FLOW_NONE;
    return g_Flow == FLOW_NO; // Declined: he stays only until optin_no has been delivered
}

void PawnNoteInput(int nowMs) { g_LastInputMs = nowMs; }

// The Quit dwell's reset is an EVENT, not a sample (fix round,
// P2): ui.cpp calls this at the actual selection-change paths -
// the menu arrow keys, hover and clicks - at the moment the
// Main selection changes, so a move away from Quit and back
// BETWEEN two ticks still restarts the dwell (decision D4: the
// dwell resets on selection changes). The tick's own sampling
// remains only as the dwell's start and as a backstop.
void PawnNoteMainSelectionChanged() { g_QuitSinceMs = -1; }

// Silence everything, immediately: dialogue stopped (blips via
// the safe release), duck released smoothly. Presence itself is
// the caller's business (the state gate already covers it).
// Wave 2 (§8.5): the switch-off capture. Runs as the FIRST
// destructive-state operation of PawnSilence() - before the
// silence path's own permitted stops - and reads the guide's
// live presentation state exactly as the switch-off finds it.
// Per-component: a component this silence actually interrupts is
// (re)captured; a component it does not touch is retained
// verbatim (a second switch-off can never overwrite a held show
// with an empty stage, because while a show component is held no
// new guide show begins). The record itself is runtime-only and
// is never written by anything but this capture and the
// service's consumption.
static void PawnGuideCaptureInterrupt(int nowMs) {
    // the reaction's (re)arming reads the same moment (§8.3): a
    // switch-off after the ask has been presented in this run
    // arms a fresh instance - recomputed at every capture, so a
    // spent or never-armed instance is exactly as the rule reads
    // (the Settings guide's - the ask is its line)
    g_GuideRtS.backOwed = g_GuideRtS.askPresented && PawnGuideState() == 1;
    PawnGuideCaptureInterruptFor(kGuideS, g_GuideRtS, nowMs);
    PawnGuideCaptureInterruptFor(kGuideG, g_GuideRtG, nowMs);
}

static void PawnSilence(int nowMs) {
    PawnGuideCaptureInterrupt(nowMs); // Wave 2 (§8.5): the capture precedes every destructive step below - it is the silence path's first operation
    PawnFamilyReactionStop(); // a presenting family reaction is presentation too, stopped by its own state first (§9.6 rule 2's permitted stops) - before the generic stop below, so no line-ID test ever has to judge it
    PawnCrossroadsStopPresentation(); // §5.3: the crossroads' presentation dies with the rest of him - by its own state, before the generic stop; SUSPENDED stands in the record (§5.3.2.7)
    g_TutEndedOwed = false; g_TutEndedShow = false; g_TutEndedShowSeen = false; // §5.4.2: switch-off clears the owed moment - it dies with the visit's stage rather than surviving into a later enable
    PawnLangNoteClear(); // an owed language note dies with his voice - no note is delivered under a switch-off
    PawnDialogueStop();
    PawnTourOnSilence();
    PawnGuideStopPresentation(); // the guide's presentation dies with the rest of him; its PROGRESS is untouched (the brief's family rule) - the stop helper also sees the joke lines the old flag clear could not
    g_GuideRtS.rowEndArmed = false; g_GuideRtG.rowEndArmed = false; // the guide rows' armed Ends are presentation too (fix round, P2): PawnRuntimeClear already cleared them - silence must not leave a stale End armed for his return
    PawnDuckForceRelease(nowMs);
}

// Processing for one consumed Main ambient event (Stage 3 §2
// item 2): the cooldown decides the timestamp - a permitted
// processing advances it immediately, delivery or not - and
// delivery is attempted only into a free stage, on a visit the
// game-end result does not own, while he is present.
// deliverable=false is the off-Main processing (§3's deferred
// switch rule): the cooldown step still runs, delivery never does.
// Returns true only when a line was actually presented - §3.8's
// idle rotation counts deliveries, never blocked or refused
// observations.
static bool PawnAmbientProcess(const char* lineId, int nowMs, bool deliverable) {
    if (nowMs - g_AmbientLastMs < PAWN_AMBIENT_COOLDOWN_MS) return false; // blocked: consumed, the timestamp unmoved
    g_AmbientLastMs = nowMs;
    if (!deliverable) return false;
    if (!PawnPresent()) return false;
    if (g_ResultVetoVisit == g_Visit) return false; // the result owns this visit (§5.3 step 5's veto, applied after the cooldown decision)
    if (g_Dlg.active || g_Flow != FLOW_NONE) return false; // stage busy (§2 items 4/7): discarded, the timestamp stands
    bool spoken = PawnSpeak(lineId, PRIO_IDLE, nowMs);
    // §4.1's delivery seam - the second half of the exception
    // named at the arrival latch: dev_bugs_chapters spends HERE,
    // at the moment it is actually presented, and only here. The
    // bit is set in the runtime mirror (g_Pawn.guide); it persists
    // with the next checked save - the crash window the Stage 3
    // brief already accepted for this flag applies unchanged. A
    // processing refused above (cooldown-blocked, stage-busy, or
    // vetoed by a result-owned visit) never reaches this line, so
    // the node stays unspent for a later arrival. Every other
    // line through this path is unaffected: they spent at
    // observation, as before.
    if (spoken && strcmp(lineId, "dev_bugs_chapters") == 0) g_Pawn.guide |= PAWN_GUIDE_FLAG_BUGS_SPENT;
    return spoken;
}

void PawnTick(int nowMs) {
    g_LastTickMs = nowMs;
    if (!g_HeardInit) PawnHeardSeed(); // the heard-set is created at session start, seeded with the then-active track, before any rotation can be observed (§3); Reset reseeds it instead
    if (ui != UI_GAME && g_TourWasInGamePage) {
        // leaving the game page (the pause menu's exits, above
        // all) ends the tour's on-screen game context: a
        // game-context line dies with its page - it is re-offered
        // in the next context, never carried into the menus.
        // tut_done is the exception: context-free, it stays for
        // its dismissal wherever presence resumes
        if (g_TourShow != TSHOW_NONE && g_TourShow != TSHOW_DONE && g_Dlg.active && g_Dlg.line && g_TourShowId && strcmp(g_Dlg.line->id, g_TourShowId) == 0) {
            PawnDialogueStop();
            PawnTourClearShow();
        }
    }
    if (ui == UI_GAME && !g_TourWasInGamePage && g_TourInGame) g_TourContextId++; // returning to the tour game (a pause trip and back) is a fresh context: the pending beat is offered again
    g_TourWasInGamePage = (ui == UI_GAME);
    bool onMain = (ui == UI_MENU && menuPage == MenuPage::Main);
    bool mainArrival = onMain && !g_WasOnMain;
    if (mainArrival) {
        g_Visit++;
        g_MainSinceMs = nowMs;
        g_LastInputMs = nowMs;
        g_TourContextId++; // a new Main visit is a new tour context (offers refresh)
        PawnTourDeparture(); // arriving at Main ends the tour-game context, if there was one
        // §5.3 step 2, internally ordered: the day stamp and the
        // two arrival observations. (a) the previous stamp is
        // read and the gap computed from it alone; (b) the
        // return event is latched under the gate; (c) the stamp
        // itself is bookkeeping - it advances silently whenever
        // consent is accepted (either enablement, decision D7),
        // through a checked save whose failure rolls the runtime
        // value back so the same gap is re-evaluated next
        // arrival, and it never moves backwards; (d) the bug-
        // chapters joke is observed under the gate - observed
        // only, NOT consumed: §4.1's exception spends it at
        // delivery, not here (see the latch below).
        {
            int prevStamp = g_Pawn.stats;
            int today = PawnTodayStamp();
            int gap = (prevStamp != 0 && today != 0) ? PawnStampOrdinal(today) - PawnStampOrdinal(prevStamp) : 0;
            if (gap < 0) gap = 0; // a backwards clock yields no gap and no update
            if (gap >= 2 && PawnAmbientGate()) g_PendReturn = true; // latched now, processed at step 5 - it survives even a failed stamp write below
            if (g_Pawn.consent == 1 && today != 0 && (prevStamp == 0 || PawnStampOrdinal(today) > PawnStampOrdinal(prevStamp))) {
                int prev = g_Pawn.stats;
                g_Pawn.stats = today;
                if (!SaveSettings()) g_Pawn.stats = prev; // rollback: the old stamp stands (§7)
            }
            if (PawnAmbientGate() && !(g_Pawn.guide & PAWN_GUIDE_FLAG_BUGS_SPENT) && PawnTourNaturalEver() && PawnGuideNaturalEver()) {
                // §4.1 exception: the observation latches the joke
                // ONLY - it does NOT set PAWN_GUIDE_FLAG_BUGS_SPENT.
                // Every other ambient event spends at observation,
                // but this is a once-ever, non-repeatable line, and
                // a rule built for repeatable events must not spend
                // it unheard: processing below can still refuse
                // delivery (cooldown, busy stage, result-owned
                // visit), so the flag is set at successful delivery
                // in PawnAmbientProcess instead. If delivery is
                // refused, the flag stays unset and a later Main
                // arrival re-latches it here. Do not "fix" this
                // back to spend-at-observation.
                g_PendJoke = true;
            }
        }
    }
    if (!onMain && g_WasOnMain) {
        // a beat-0 detour (owner's addition, 2 Dec): he asked
        // for a new game and the player went somewhere else
        // instead - each destination earns its own comment,
        // delivered on the return to Main. Session-only, once
        // per destination per tour run; the New Game page is
        // compliance, not a detour, and the pause menu's pages
        // never pass through this edge
        if (PawnTourStateOn() && PawnBeatCursor() == 0) {
            int bit = ui == UI_SETTINGS ? 1 : ui == UI_GRAPHICS ? 2 : ui == UI_CONTROLS ? 4 : 0;
            if (bit && !(g_TourDetourSeen & bit) && !g_TourDetourLine) {
                g_TourDetourSeen |= bit;
                g_TourDetourLine = bit == 1 ? "tut_detour_settings" : bit == 2 ? "tut_detour_graphics" : "tut_detour_controls";
            }
        }
        // leaving the Main page ends any delivery where it stands
        // - with one exception: tut_done, the tour's one
        // context-free line, is left standing when it is up, so
        // its dismissal (and the completion record that rides on
        // it) survives the page change in either direction
        bool tourDoneUp = (g_TourShow == TSHOW_DONE && g_Dlg.active && g_Dlg.line && g_TourShowId && strcmp(g_Dlg.line->id, g_TourShowId) == 0);
        if (!tourDoneUp) {
            if (g_Dlg.active) {
                bool wasComplete = g_Dlg.complete;
                PawnDialogueStop();
                if (g_Flow != FLOW_NONE) {
                    // the no-repeat rule: only a line cut MID-delivery
                    // counts as interrupted and may be spoken again on
                    // return. A line that had completed delivery is
                    // restored as a finished bubble instead
                    // (PawnFlowService), never re-delivered.
                    g_StepInterrupted = !wasComplete;
                    g_StepWasComplete = wasComplete;
                    g_FlowLineUp = false;
                }
                if (g_TourShow != TSHOW_NONE) PawnTourClearShow(); // a tour line is context-bound: it is re-offered in the next context, never carried over
            }
            // The active-play boundary, stated narrowly: no new Pawn
            // delivery or duck may begin during active play. An
            // already-active duck may only complete its short
            // restoration to the player's normal music volume after
            // leaving the Main menu - which is what this force
            // release starts, and why PawnDuckService (below) keeps
            // running off-Main until the gain is back at 1.
            PawnDuckForceRelease(nowMs);
        }
    }
    g_WasOnMain = onMain;

    // v1.98.2: the Reset row's quick-confirmation window is a
    // Settings-page, here-and-now STATE, and the tick owns its
    // lifetime: the window dies when it lapses unconsumed, and
    // it dies when the player is anywhere but Settings. Under
    // Separation §10 the arm's TEXT is no longer stored or
    // policed anywhere: it is the status footer's top derived
    // condition, read live from this very state - the window
    // standing on the Settings page IS the text, and the moment
    // the state lapses or the page changes the derivation falls
    // through on its own. (The v1.98.2/v1.98.3 per-string
    // policing blocks that stood here - the reset arm's and the
    // tour row's suspended note - are deleted with the seam:
    // both strings were conditions wearing a transient's
    // clothes, and §10 derives conditions instead of storing
    // them. The suspended note's condition is SUSPENDED itself,
    // derived by PawnStatusPausedCell.)
    if (g_ResetConfirmUntilMs != 0 && (ui != UI_SETTINGS || nowMs >= g_ResetConfirmUntilMs)) {
        g_ResetConfirmUntilMs = 0;
    }
    PawnStatusTick(nowMs); // §10: the transient store's own lifetime - page-visit generation + the 6000 ms expiry

    // the family visit counter (Phase 3): a continuous presence
    // inside Settings/Graphics is one visit - moving between the
    // two pages continues it, leaving the family ends it. The
    // guide's service and Stage 3's focus budgets key off it
    bool inFamily = (ui == UI_SETTINGS || ui == UI_GRAPHICS);
    if (inFamily && !g_WasInFamily) {
        g_FamilyVisit++;
        PawnCrossroadsNoteEntry(); // §5.3: the crossroads triggers on the family ENTRY edge only - arriving from outside the family; intra-family hops never reach this edge
        // the fiddle chain folds the visit that just ended into
        // its carrier (decision D2) before the new visit counts:
        // the carrier remembers whether the immediately preceding
        // visit reached the threshold
        g_FiddlePrevQualified = g_FiddleThisQualified;
        g_FiddleThisQualified = false;
        g_FiddleCount = 0;
        g_FiddleVisitSeen = g_FamilyVisit;
    }
    // a Stage 3 family reaction's page discipline (§9.6 rule 1):
    // any tick that finds it away from its home page - the other
    // family page, Main, anywhere - stops and discards it, and a
    // layout collapse under it discards it the same way; the
    // budget stays spent either way. A reaction whose line has
    // ended on its home page is simply over.
    if (g_FamReact.active) {
        if (!inFamily || g_FamReact.homePage != ui) PawnFamilyReactionStop();
        else if (!PawnFamilyLayoutViable(winW, winH, ui == UI_GRAPHICS ? 1 : 0)) PawnFamilyReactionStop();
        else if (!g_Dlg.active || !g_Dlg.line || g_Dlg.line->id != g_FamReact.lineId) g_FamReact = PawnFamilyReactionState();
    }
    // Separation §3.3: the coordinator. Two boundary events,
    // one operation (PawnGuideSuspendLiveShow): an intra-family
    // hop suspends the DEPARTED page's guide's live show; leaving
    // the family suspends BOTH guides' live shows. The hold is
    // banked at the suspension, the mid-delivery verdict is
    // recorded, and the owning service resumes the show on the
    // return to its home page - re-spoken if it was cut
    // mid-delivery, restored finished if it had completed (the
    // no-repeat rule, on the family pages). A show whose line
    // was already dismissed is not suspended: its dismissal is
    // simply processed on the return to its home page (fix
    // round 3). The switch-off's capture is the third boundary
    // event and lives in PawnSilence (§8.5, unchanged in shape).
    if (inFamily && g_WasInFamily && g_PrevFamilyPage != 0 && g_PrevFamilyPage != ui) {
        const PawnGuideDef& DG = PawnGuideForPage(g_PrevFamilyPage);
        PawnGuideSuspendLiveShow(DG, PawnGuideRtFor(DG), nowMs);
    }
    if (!inFamily && g_WasInFamily) {
        PawnGuideSuspendLiveShow(kGuideS, g_GuideRtS, nowMs);
        PawnGuideSuspendLiveShow(kGuideG, g_GuideRtG, nowMs);
    }
    g_PrevFamilyPage = inFamily ? ui : 0;
    if (!inFamily && g_WasInFamily) PawnFamilyExitPresentations(); // §5.3/§5.4: leaving the family ends the crossroads' visit and drops an unpresented tut_ended
    g_WasInFamily = inFamily;
    if (inFamily) { PawnCrossroadsService(nowMs); PawnTutEndedService(nowMs); PawnGuideService(nowMs); } // the crossroads first: its question must win the stage over the guide's offer, and tut_ended's moment is attempted before the guide's presentations

    if (onMain) {
        if (g_Pawn.consent == 0 && g_Flow == FLOW_NONE) {
            // a safe Main-menu visit with consent Unasked starts
            // (or resumes) onboarding; a saved language resumes at
            // the question, never a replayed greeting
            PawnFlowSetStep(g_Pawn.lang == 0 ? FLOW_OPTIN : FLOW_GREET);
        }
        if (g_Pawn.consent == 1 && g_Pawn.defer == 0 && g_Pawn.enabled && g_Flow == FLOW_NONE) {
            // the defer question, for a player who accepted
            // before it existed (or who closed the app with it
            // unanswered): it opens at the next safe Main visit
            // and resumes here until it is answered - dismissal
            // is not an answer. While he is switched off the
            // question waits with the rest of him
            PawnFlowSetStep(FLOW_DEFER);
        }
        PawnFlowService(nowMs);
        PawnTourService(nowMs, true);
        // §5.3 step 4: a pending game-end result is arbitrated on
        // the arrival tick, after onboarding and the tour have
        // had the stage. It is the visit's first-class event: on
        // a free stage it is presented (and owns the visit
        // against ambient delivery); a protected stage or a
        // disabled arrival spends it, undelivered.
        if (mainArrival && g_ResultSlotPending) {
            g_ResultSlotPending = false;
            const char* id = g_ResultSlotLine;
            g_ResultSlotLine = nullptr;
            bool protectedStage = g_Flow != FLOW_NONE || g_Dlg.active || g_TourShow != TSHOW_NONE;
            if (PawnAmbientGate() && !protectedStage && id && PawnSpeak(id, PRIO_TOUR, nowMs)) g_ResultVetoVisit = g_Visit;
        }
        // §5.3 step 5: the already-observed ambient events are
        // processed in §2 item 8's fixed order - return, the
        // joke, the Quit dwell, the idle, then the audio poll's
        // outcomes (the switch before the loop). The order
        // applies on EVERY Main tick, not just the arrival tick
        // (the approval's binding implementation note).
        // Observations taken here (quit, idle) require the §2
        // item 9 gate; latched events were gated when they
        // latched. The remaining greeting (off_back) follows.
        if (g_PendReturn) { g_PendReturn = false; PawnAmbientProcess("menu_return", nowMs, true); }
        if (g_PendJoke) { g_PendJoke = false; PawnAmbientProcess("dev_bugs_chapters", nowMs, true); }
        if (mainMenuSel == MAIN_QUIT_STOP) { if (g_QuitSinceMs < 0) g_QuitSinceMs = nowMs; } // the Quit dwell's START, sampled from the live selection; its RESET is an event at the selection-change paths (PawnNoteMainSelectionChanged) - this sample is only the backstop
        else g_QuitSinceMs = -1; // not on Quit at the sample: no dwell (the event reset above normally lands first)
        if (PawnAmbientGate() && g_QuitSinceMs >= 0 && nowMs - g_QuitSinceMs >= PAWN_QUIT_DWELL_MS && g_MainAmbientVisit[AMBK_QUIT] != g_Visit) {
            g_MainAmbientVisit[AMBK_QUIT] = g_Visit; // observed: consumed, delivered or not
            PawnAmbientProcess("menu_quit_hover", nowMs, true);
        }
        if (PawnAmbientGate() && g_MainAmbientVisit[AMBK_IDLE] != g_Visit) {
            int idleSince = g_LastInputMs > g_MainSinceMs ? g_LastInputMs : g_MainSinceMs;
            if (g_LastLineEndMs > idleSince) idleSince = g_LastLineEndMs;
            if (nowMs - idleSince >= PAWN_IDLE_SPEAK_MS) {
                g_MainAmbientVisit[AMBK_IDLE] = g_Visit; // observed at the threshold even on a busy stage (§2 item 4): consumed, and it does not fire later in the visit
                // §3.8's rotation: delivery 1 is the protected
                // verbatim line; deliveries then alternate the
                // two variants (_2, _3, _2, _3 ...). The counter
                // advances only on an actual presentation - a
                // cooldown-blocked or delivery-refused observation
                // leaves the rotation where it stands.
                const char* idleId = g_IdleLongDeliveries == 0 ? "menu_idle_long"
                                   : (g_IdleLongDeliveries % 2 == 1) ? "menu_idle_long_2" : "menu_idle_long_3";
                if (PawnAmbientProcess(idleId, nowMs, true)) g_IdleLongDeliveries++;
            }
        }
        if (g_PendSwitch) { g_PendSwitch = false; PawnAmbientProcess("menu_music_switch", nowMs, true); }
        if (g_PendLoop) { g_PendLoop = false; PawnAmbientProcess("menu_music_loop", nowMs, true); }
        if (g_OffBackPending && g_Flow == FLOW_NONE && !g_Dlg.active && PawnPresent()) {
            if (PawnPostReaction(TRIG_OFF_BACK, PAWN_SRC_SYSTEM, nowMs, g_Visit)) g_OffBackPending = false;
        }
    }
    if (!onMain) {
        g_QuitSinceMs = -1; // leaving Main resets the Quit dwell
        if (g_PendSwitch) {
            // §3's off-Main deferred-switch rule: an event that
            // completed away from Main is processed at the first
            // tick after its completion (the cooldown step runs)
            // but never presented, and never replayed on arrival
            g_PendSwitch = false;
            PawnAmbientProcess("menu_music_switch", nowMs, false);
        }
    }

    if (ui == UI_GAME) {
        // the tour's game-over edges. Presence itself cuts the
        // moment the game ends (the gate reads gameOver
        // directly); these edges handle the bookkeeping: an
        // undelivered one-shot belonged to the game that just
        // ended, a game-context line dies with its game, and a
        // fresh game begun in place renews the context so the
        // pending beat is offered again. tut_done is the one
        // exception - context-free, it is left for its dismissal
        // wherever presence resumes
        if (gameOver && !g_PrevGameOverTour) {
            if (g_TourInGame) g_TourGameEnded = true;
            PawnOneShotQueueClear(); // §4.2 req 4 at the game-over edge: the game has ended first, so the owed FIFO and mask are discarded here (the departure seam clears them again on arrival, harmlessly) - their persisted bits were never set, so a fresh game begun in place can earn the lines again
            if (g_TourShow != TSHOW_NONE && g_TourShow != TSHOW_DONE && g_Dlg.active && g_Dlg.line && g_TourShowId && strcmp(g_Dlg.line->id, g_TourShowId) == 0) {
                PawnDialogueStop();
                PawnTourClearShow();
            }
        }
        if (!gameOver && g_PrevGameOverTour && g_TourInGame) {
            g_TourGameEnded = false;
            g_TourContextId++;
        }
        g_PrevGameOverTour = gameOver;
        PawnTourService(nowMs, false);
    }

    // v1.98.2: with UI animations off, text appears whole -
    // PawnSpeak already births lines complete while animations
    // are off, but nothing covered a line caught IN FLIGHT by
    // the flip, and the typewriter below only advances while
    // animations are on: the in-flight line froze mid-delivery
    // forever. Stop 5's own request IS the flip, so its line
    // froze, its completion never stood, and the walk's
    // carry-on (which waits for completion) died at that stop
    // alone. The snap: revealed in full, complete, the line-end
    // stamped - natural completion's own bookkeeping, so the
    // duck follows g_LastLineEndMs exactly as it does there.
    // No blip storm and no extra blip: an in-flight blip
    // finishes on its own, as at natural completion.
    if (g_Dlg.active && !g_Dlg.complete && !settings.uianim) {
        g_Dlg.revealed = g_Dlg.totalChars;
        g_Dlg.complete = true;
        g_LastLineEndMs = nowMs;
        PawnArmLangDwell(nowMs); // the snap completes the line: the sample's pause arms here too
    }

    // the typewriter: elapsed time, advancing by decoded
    // characters - and the delivery blips that follow it
    if (g_Dlg.active && !g_Dlg.complete && settings.uianim) {
        int want = (nowMs - g_Dlg.startMs) / PAWN_TYPE_MS;
        if (want > g_Dlg.totalChars) want = g_Dlg.totalChars;
        if (want > g_Dlg.revealed) {
            g_Dlg.revealed = want;
            int targetBlips = want / PAWN_BLIP_EVERY;
            while (g_Dlg.blipsFired < targetBlips) {
                PawnFireBlip(g_Dlg.line->mood, g_Dlg.blipsFired);
                g_Dlg.blipsFired++;
            }
        }
        if (want >= g_Dlg.totalChars) {
            g_Dlg.complete = true;
            g_LastLineEndMs = nowMs;
            PawnArmLangDwell(nowMs); // natural completion arms the sample's pause in the same instant
            // natural completion is not an interruption: the
            // final blip is left to finish on its own. Forced
            // stops are for interruption (a click completing the
            // line early), disable, reset and menu exit.
        }
    }
    // The language note's tick half: the visit edges read this
    // tick's page, and the service delivers an owed note when
    // the stage is free.
    PawnLangVisitEdges(ui);
    PawnLangNoteService(nowMs);
    PawnDuckService(nowMs);
}

// ----------------------------- the reset -----------------------------
// Bench-style one-shot: the Settings action arms pawnreset with a
// checked save, then the shared consumer runs immediately - no
// restart. Startup consumes an armed flag the same way. The
// consumer restores the one state object to its initial value,
// clears the runtime, then saves + verifies the COMPLETE reset
// state in the file; if that save fails, the file still holds
// pawnreset=1 and startup consumes it again (the reset is
// idempotent). The request reports which stage failed - arm,
// save or verify - because "nothing was changed" is true only
// of the first. Player settings are never touched: the save
// writes back the loaded values with only the pawn keys changed.
static void PawnRuntimeClear() {
    PawnFamilyReactionStop(); // a presenting reaction dies with the rest of him, by its own state (§9.6)
    PawnLangNoteClear(); // an owed language note is runtime like the rest of him - the Reset's restore speaks for itself
    PawnDialogueStop();
    g_Flow = FLOW_NONE;
    g_FlowLineUp = false;
    g_StepSpoken = false;
    g_StepInterrupted = false;
    g_StepWasComplete = false;
    g_OffBackPending = false;
    g_GuideRtS.rowEndArmed = false; g_GuideRtG.rowEndArmed = false; // both guide rows' End arms are the guides' runtime (cleared per guide by PawnGuideRuntimeReset above; stated here for the record)
    PawnCrossroadsStopPresentation(); // §5.3: the crossroads' session state clears with the rest of him (Reset restores the whole state object - SUSPENDED goes with everything else)
    g_TutEndedOwed = false; g_TutEndedShow = false; g_TutEndedShowSeen = false; // §5.4: the owed moment is runtime; Reset clears it
    PawnGuideRuntimeReset(); // the guide's whole session runtime clears with the rest of him (show, suspension, focus, accident bookkeeping)
    g_PokeIdx = 0;
    g_LastPokeMs = -100000;
    for (int i = 0; i < 4; i++) { g_LastReactionMs[i] = -100000; g_ReactionVisit[i] = -1; }
    PawnTourRuntimeReset(); // the tour's session runtime clears with the rest of him
    g_PrevGameOverTour = false;
    g_TourWasInGamePage = false;
    // Stage 3's runtime clears with the rest of him (§9 constraint
    // 2): the ambient timestamp and every visit budget, the
    // pending observations, the fiddle counter and its chain
    // carrier, the session counters and latches, the heard-set
    // (cleared and reseeded), the recorder and the result slot.
    g_AmbientLastMs = -1000000;
    for (int i = 0; i < 3; i++) { g_MainAmbientVisit[i] = -1; g_FamilyAmbientVisit[i] = -1; }
    g_PendReturn = g_PendJoke = g_PendSwitch = g_PendLoop = false;
    g_QuitSinceMs = -1;
    g_ResultVetoVisit = -1;
    g_FiddleCount = 0;
    g_FiddleVisitSeen = 0;
    g_FiddleThisQualified = false;
    g_FiddlePrevQualified = false;
    g_PotatoSeen = false;
    g_RichSeen = false;
    // (g_OffReactSeen / g_ResetReactSeen are NOT cleared here:
    // launch-lifetime - see their declaration. This function
    // is on the Guider Reset path (PawnResetConsumeRun), and
    // a Reset must not re-arm them; only a fresh process's
    // zeroed statics do.)
    g_MusSwitchCount = 0;
    g_MusSwitchSpent = false;
    PawnHeardSeed(); // the heard-set is cleared and reseeded with the then-active track (§3)
    g_RecArmed = false;
    g_RecQueenLost = false;
    g_RecLatched = false;
    g_RecSuppress = false;
    g_RecWinCount = 0;  // §3.7's cadence counters are session runtime: they clear with the rest of him
    g_RecLoseCount = 0;
    g_IdleLongDeliveries = 0; // §3.8's rotation counter likewise
    g_ResultSlotPending = false;
    g_ResultSlotLine = nullptr;
}

// Verify the saved file holds the complete reset state: every
// pawn key present, at its initial value. A key that is missing
// is a failed verification, never a pass.
static bool PawnResetVerifySaved() {
    static const struct { const char* key; int want; } kWant[16] = {
        { "pawnconsent", 0 }, { "pawnenabled", 1 }, { "pawndefer", 0 }, { "pawnlang", -1 },
        { "pawntour", 0 }, { "pawnbeat", 0 }, { "pawnreset", 0 },
        { "pawnguide", 0 }, { "pawnstats", 0 }, // Phase 3: Reset covers the new records too - it cannot report success while guide or stats state survives
        { "pawncovered", 0 }, { "guideacc", 0 }, // Wave 2 (§7.1): the covered record and the disposition are Reset-covered too - a missing or nonzero value for either fails verification like any other key
        { "pawnguidegfx", 0 }, { "pawncoveredgfx", 0 }, // Separation (§8.2): the Graphics guide's two records are Reset-covered the same way
        { "pawnfmt", 3 }, { "pawnlanghome", -1 }, { "pawnqualityowed", -1 }, // Batch 2A transaction records reset too
    };
    FILE* f = fopen("settings.txt", "r");
    if (!f) return false;
    bool found[16] = {};
    char line[64];
    while (fgets(line, sizeof(line), f)) {
        for (int i = 0; i < 16; i++) {
            char pat[24];
            snprintf(pat, sizeof(pat), "%s=%%d", kWant[i].key);
            int v;
            if (sscanf(line, pat, &v) == 1) found[i] = (v == kWant[i].want); // the last occurrence rules, as in the loader
        }
    }
    // a readback counts only on a completed, error-free read:
    // a read error mid-file or a failed close can leave matching
    // lines seen but the file's true contents unknown
    bool readErr = ferror(f) != 0;
    bool closeErr = fclose(f) != 0;
    if (readErr || closeErr) return false;
    for (int i = 0; i < 16; i++) if (!found[i]) return false;
    return true;
}

// Recovery for a verification failure, factored out so the suite
// can exercise it directly (no save-path seam can make a
// successful save produce a non-verifying file end to end). The
// consume run has just saved pawnreset=0, so a genuinely bad file
// may hold NO armed request: restore the request to armed and
// make a checked attempt to persist it. Returns 3 when the
// re-armed request was persisted (startup will retry the reset),
// 4 when even that save failed (persistence is uncertain; the
// in-memory flag stays armed, so a later successful ordinary
// save still carries the request into the file).
static int PawnResetVerifyFailureRecovery() {
    g_Pawn.resetArmed = 1;
    return SaveSettings() ? 3 : 4;
}

// The consumer's work, with its failure stage reported:
// 0 = saved + verified; 1 = the clear save failed (the file
// still holds pawnreset=1, so startup retries); 3 = saved, but
// the readback did not verify - the request was re-armed and
// persisted, so startup retries; 4 = the readback did not
// verify and the re-arm could not be persisted either.
static int PawnResetConsumeRun() {
    g_Pawn = PawnState(); // the initial value, resetArmed included (0)
    PawnRuntimeClear();
    PawnDuckForceRelease(g_LastTickMs);
    if (!SaveSettings()) { g_Pawn.resetArmed = 1; return 1; } // the file still holds pawnreset=1: keep the request armed in memory too, so a later ordinary save cannot erase the pending reset
    if (PawnResetVerifySaved()) return 0;
    return PawnResetVerifyFailureRecovery();
}

bool PawnResetConsume() {
    if (!g_Pawn.resetArmed) return false;
    return PawnResetConsumeRun() == 0;
}

int PawnRequestReset() {
    int prevArmed = g_Pawn.resetArmed;
    g_Pawn.resetArmed = 1;
    if (!SaveSettings()) { g_Pawn.resetArmed = prevArmed; return PAWN_RESET_ARM_FAILED; } // a failed arm: the reset does not begin, and a request armed earlier (e.g. by a recovery) is preserved, not erased
    int r = PawnResetConsumeRun();
    if (r == 1) return PAWN_RESET_SAVE_FAILED;
    if (r == 3) return PAWN_RESET_VERIFY_REARMED;
    if (r == 4) return PAWN_RESET_VERIFY_UNCERTAIN;
    return PAWN_RESET_DONE;
}

void PawnResetConsumeAtStartup() {
    if (g_Pawn.resetArmed) PawnResetConsume();
}

// ----------------------------- the Settings rows -----------------------------
// Rows 6..10 of the Settings page (ui.cpp's SETTINGS_ROWS counts
// Back after them). They are NOT left/right values
// through SettingsAdjust: the Guider row is a consent-gated
// toggle, Reset is a momentary action with a quick confirmation,
// and the tour row is the tour's home - Start / Resume / End
// tour / Replay by state, each behind its checked save, and
// subordinate to the consent/toggle row like everything of his.
// (g_ResetConfirmUntilMs is declared with the session state
// above - PawnTick polices its lifetime, v1.98.2.)

string PawnSettingsRowLabel(int i) {
    // (full-game Arabic, Step 1: label and value route through
    // the UI string table like every other row - the composed
    // string is in the committed language; the payloads are the
    // frozen Step 0 census SET-07..10 / LANG-02)
    if (i == 6) {
        // the language row (Arabic chapter, Step 3): a plain value
        // row in the family - it reads and writes the same
        // pawnlang the first-launch chips write. The expansion's
        // Step 3 moved it ahead of the Guider rows (row 10 -> 6)
        // and renamed it "Language" (brief S2; the census LANG-02
        // pair carried the Arabic label from that rename).
        return string(UiString(UIS_LBL_LANGUAGE_ROW)) + ": " +
               UiString(g_Pawn.lang == 1 ? UIS_VAL_ARABIC : g_Pawn.lang == 0 ? UIS_VAL_ENGLISH : UIS_VAL_NOT_CHOSEN);
    }
    if (i == 7) {
        if (g_Pawn.consent == 1) return string(UiString(UIS_LBL_GUIDER)) + ": " + (g_Pawn.enabled ? UiString(UIS_VAL_ON_M) : UiString(UIS_VAL_OFF_M));
        if (g_Pawn.consent == 2) return UiString(UIS_GUIDER_DECLINED);
        return UiString(UIS_GUIDER_NOT_SETUP);
    }
    if (i == 8) {
        if (g_LastTickMs < g_ResetConfirmUntilMs) return UiString(UIS_RESET_CONFIRM);
        return UiString(UIS_LBL_RESET_GUIDER);
    }
    if (i == 9) {
        const string tour = string(UiString(UIS_LBL_TOUR)) + ": ";
        if (g_Pawn.consent == 0) return tour + UiString(UIS_VAL_NOT_SETUP);
        if (g_Pawn.consent == 2) return tour + UiString(UIS_VAL_DECLINED_F);
        if (!g_Pawn.enabled) return tour + UiString(UIS_VAL_SWITCHED_OFF);
        if (g_Pawn.defer == 0) return tour + UiString(UIS_VAL_TOUR_ANSWER_MAIN);
        if (g_Pawn.tour == 0 || g_Pawn.tour == 3) return tour + UiString(UIS_VAL_START); // Not started, or Ended: a fresh run is what the row offers (Phase 3 - Ended no longer borrows Completed's Replay)
        if (g_Pawn.tour == 1) {
            if (PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED)) return tour + UiString(UIS_VAL_TOUR_PAUSED_GUIDE); // §8.8: the label READS THE RAW record, with the suspended arm outranking every In-progress arm while SUSPENDED stands (§5.3.2.5)
            if (g_TourRowEndArmed) return tour + UiString(UIS_VAL_END_TOUR); // the armed action outranks the state word: the label must name what Activate will do (ChatGPT's v1.93.3 catch - at beat 0 the old order still showed Start while End was armed)
            if (PawnBeatCursor() == 0) return tour + UiString(UIS_VAL_START); // armed but not yet begun: nothing exists to resume (owner's catch, 2 Dec - the row called it Resume from the first second)
            return tour + UiString(UIS_PAUSE_RESUME);
        }
        return tour + UiString(UIS_VAL_TOUR_COMPLETED_REPLAY);
    }
    if (i == 10) {
        const string guide = string(UiString(UIS_LBL_GUIDE)) + ": ";
        if (g_Pawn.consent == 0) return guide + UiString(UIS_VAL_NOT_SETUP);
        if (g_Pawn.consent == 2) return guide + UiString(UIS_VAL_DECLINED_M);
        if (!g_Pawn.enabled) return guide + UiString(UIS_VAL_SWITCHED_OFF);
        if (PawnGuideOffer() == 0) return guide + UiString(UIS_VAL_GUIDE_ASK_HERE);
        int gs = PawnGuideState();
        if (gs == 1) {
            if (g_GuideRtS.rowEndArmed) return guide + UiString(UIS_VAL_END_GUIDE);
            if (PawnGuideCursor() == 0) return guide + UiString(UIS_VAL_START);
            return guide + UiString(UIS_PAUSE_RESUME);
        }
        if (gs == 2) return guide + UiString(UIS_VAL_GUIDE_COMPLETED_REPLAY);
        return guide + UiString(UIS_VAL_START); // Not started (offer answered), or Ended: a fresh run
    }
    return "";
}

const char* PawnSettingsRowDesc(int i) {
    // Step 2 (D4): the descriptions live in the string table.
    // Row 6's text is the D-SET-10 sentence (the whole game's
    // language, the transition line first) - the old Guider-only
    // sentence was replaced by it in Step 2, in both languages;
    // the expansion's Step 3 carried it to the row's new home.
    if (i == 6) return UiString(UIS_D_SET_LANGUAGE);
    if (i == 7) return UiString(UIS_D_SET_GUIDER);
    if (i == 9) return UiString(UIS_D_SET_TOUR);
    if (i == 10) return UiString(UIS_D_SET_GUIDE); // Separation §4.1 (DRAFT - the owner's copy veto at re-play stands)
    return "";
}

bool PawnSettingsRowAdjustable(int i) {
    if (i == 6) return true; // the language row is never locked (redesign, 8 Dec): a flip lands at the click, so there is no pending state to protect - usable mid-guide as ever (§6B)
    if (i == 7) return g_Pawn.consent == 1; // subordinate to consent: Unasked non-interactive, Declined locked
    if (i == 9) return g_Pawn.consent == 1 && g_Pawn.enabled != 0 && g_Pawn.defer == 1 && g_Pawn.tour == 1 && !PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED); // in progress only: the arrows flip the presented Resume/End choice (§8.8: the tour limb reads EFFECTIVE - not adjustable while suspended, so no End-tour arm can be set across a suspension)
    if (i == 10) return g_Pawn.consent == 1 && g_Pawn.enabled != 0 && PawnGuideState() == 1; // the guide row's arrows flip Resume/End guide the same way
    return false; // Reset is an action row - it never draws as a value
}

void PawnSettingsRowAdjust(int i, int dir) {
    if (i == 6) {
        // The language row flips the language itself, at the
        // click (redesign, 8 Dec): the checked, staged write
        // lands in the same instant, and the Pawn's note about
        // it plays when the player leaves the Settings page.
        // The toggle's target rule is unchanged: from unset,
        // the first press targets English, the game's default.
        // §6B stands: the flip reads and writes nothing of
        // either guide beyond the beat's own flip hook, the
        // active line keeps its captured language (§6A), and
        // the cut-off lock is untouched.
        if (dir == 0) return;
        int target = (g_Pawn.lang == 0) ? 1 : 0;
        PawnLangFlip(target, g_LastTickMs);
        return;
    }
    if (i == 9) {
        // the tour row's arrows flip which action it presents -
        // Resume or End tour - a presentation choice only: no
        // state changes, nothing is saved, until Activate runs it
        if (dir != 0 && PawnSettingsRowAdjustable(9)) g_TourRowEndArmed = !g_TourRowEndArmed;
        return;
    }
    if (i == 10) {
        if (dir != 0 && PawnSettingsRowAdjustable(10)) g_GuideRtS.rowEndArmed = !g_GuideRtS.rowEndArmed;
        return;
    }
    if (i != 7 || dir == 0) return;
    if (g_Pawn.consent != 1) return; // an enable attempt after Declined (or before asking) changes nothing
    bool was = g_Pawn.enabled != 0;
    if (was) {
        // v1.98.5: the cut-off lock - switching him off while a
        // guide is explaining does not work; he finishes first.
        // The Settings guide answers with its own line on this
        // page; a Graphics guide running elsewhere is answered
        // by status (its stage is not this page). Switching him
        // back ON is never locked: it revives a silenced guide,
        // it does not cut one off.
        if (PawnGuideState() == 1) { PawnGuideLockedReact(kGuideS, g_GuideRtS, "guide_locked_off"); return; }
        if (PawnGuideGfxState() == 1) { PawnStatusPost(POST_GUIDE_GFX_IN_PROGRESS); return; }
    }
    int prevBeat = g_Pawn.beat;
    g_Pawn.enabled = was ? 0 : 1;
    if (was) {
        // switching OFF abandons an owed payoff, and the
        // abandonment belongs to this checked transaction: the
        // bits clear BEFORE the save, so the record on disk
        // matches the silence that follows - a payoff abandoned
        // only in memory would survive on disk and reappear
        // when he is switched back on
        g_Pawn.beat &= ~(PAWN_BEAT_FLAG_PAYOFF | PAWN_BEAT_FLAG_PAYOFF_REMUTE | PAWN_BEAT_FLAG_PAYOFF_SEEN);
    }
    if (!SaveSettings()) {
        // the music-volume row's rule: a failed save reverts the
        // value - what the player sees stays what is in effect -
        // and the status line says so. The beat record reverts
        // with it: a failed switch-off keeps its payoff owed
        g_Pawn.enabled = was ? 1 : 0;
        g_Pawn.beat = prevBeat;
        PawnStatusPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_GUIDER));
        return;
    }
    PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_GUIDER)); // a later success clears this row's own note, never an unrelated one (§10: own-note semantics, by identity)
    if (!g_Pawn.enabled) {
        PawnSilence(g_LastTickMs); // off means total, immediate disappearance - no goodbye line, no final blip
    } else if (!was) {
        g_OffBackPending = true; // delivered at the next safe Main-menu visit, never over the Settings screen
    }
}

// The tour row's guide refusal, shared by its Start, Resume and
// Replay arms (Separation §7.3): the tour's transitions read BOTH
// guides - the only both-guides readers besides the closing
// recommendation and the coordinator. v1.98.5: while the
// Settings guide runs, the refusal is SPOKEN - the tour's start
// is one of the cut-off lock's vectors, answered with its own
// line on this page; a Graphics guide running alone refuses by
// status, and neither wording promises an ending any more (the
// lock took End away: he finishes first).
static bool PawnTourGuideRefusal() {
    if (PawnGuideState() == 1) {
        // Fix round (review P2-3): when the lock declines - the
        // Pawn is off, and the lock binds a speaking guide, not
        // a silenced record - the refusal still explains itself,
        // by status, in the no-ending wording. (The tour row
        // itself is inert while he is off - its arm's consent/
        // toggle gate stands above every call site of this
        // function - so this is the seam's own discipline, kept
        // total for any caller, present or future.)
        if (!PawnGuideLockedReact(kGuideS, g_GuideRtS, "guide_locked_tour")) PawnStatusPost(POST_GUIDE_SET_IN_PROGRESS);
        return true;
    }
    if (PawnGuideGfxState() == 1) { PawnStatusPost(POST_GUIDE_GFX_IN_PROGRESS); return true; }
    return false;
}

void PawnSettingsRowActivate(int i) {
    if (i == 10) {
        // the guide row's actions, with the tour row's exact
        // discipline: state-gated, behind the checked save with
        // a full rollback, subordinate to consent and the
        // toggle - and the offer comes first: there is no
        // bypass around his question (it is asked on this page)
        if (g_Pawn.consent != 1 || !g_Pawn.enabled) return; // Unasked / Declined / off: inert
        if (PawnGuideOffer() == 0) { PawnStatusPost(POST_QUESTION_THIS_PAGE); return; }
        int gs = PawnGuideState();
        if (gs == 1) {
            if (!g_GuideRtS.rowEndArmed) { PawnStatusPost(POST_GUIDE_CONTINUES_HERE); return; } // Resume: the guide lives on this page; there is nowhere to go back TO
            // v1.98.5: the cut-off lock - End does not work
            // while he is explaining; he finishes first, and
            // the press is answered with the End vector's own
            // line. The row's End transaction (the Ended write,
            // §7.1's Release, the interrupt clear) is gone from
            // this arm: the Ended state is still fully served
            // by the record machinery - labels, fresh starts
            // from Ended, the STA-F12 family - but no press of
            // this row reaches it while a run stands.
            PawnGuideLockedReact(kGuideS, g_GuideRtS, "guide_locked_end");
            return;
        }
        // Start (Not started with the offer answered, or Ended)
        // and Replay (naturally Completed) both begin a fresh
        // run at stop 0 - and both respect the exclusion: a guide
        // start refuses an unsuspended running tour (§7.3 - the
        // one-way exclusion, at the transition). §7.1's Bind
        // rides in the start's own transaction: a PENDING
        // parking owner rebinds to this guide as it starts -
        // including from a one-guide-running row-12 state, where
        // the OTHER guide keeps running untouched (carry item
        // P2-1: the start does not stop it first).
        if (PawnTourStateOn()) { PawnStatusPost(POST_TOUR_IN_PROGRESS); return; } // §8.8/§5.3.3: the refusal reads EFFECTIVE - it is the UNSUSPENDED collision's answer; while suspended the row's own guide semantics apply
        int prevGuide = g_Pawn.guide;
        int prevBeat = g_Pawn.beat;
        PawnGuideFreshStartWrite(kGuideS); // a fresh run: accident and done flags reset; the offer, the joke flags and natural_ever are history and stay - and Bind rides in the same write
        if (!SaveSettings()) { g_Pawn.guide = prevGuide; g_Pawn.beat = prevBeat; PawnStatusPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_GUIDE)); return; }
        PawnGuideFreshStartRuntime(kGuideS, g_GuideRtS); // the new run's per-stop bookkeeping starts clean, the accident's session bookkeeping with it
        PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_GUIDE));
        { PawnPostPayload bp; bp.page = 0; bp.again = (gs == 2); PawnStatusPost(POST_GUIDE_BEGIN_HERE, bp); }
        return;
    }
    if (i == 9) {
        // the tour row's actions, each state-gated and each
        // behind the checked save with a full rollback - the
        // row is subordinate to consent and the toggle, and the
        // defer question comes first: there is no Settings
        // bypass around it
        if (g_Pawn.consent != 1 || !g_Pawn.enabled) return; // Unasked / Declined / off: inert
        if (g_Pawn.defer == 0) { PawnStatusPost(POST_QUESTION_AT_MAIN); return; }
        if (g_Pawn.tour == 1 && PawnBeatFlag(PAWN_BEAT_FLAG_SUSPENDED)) return; // §8.8/§5.3.2.5: the suspended arm FIRST - changes nothing and posts NOTHING: under §10 the paused text is a derived condition, read live from SUSPENDED + owner while they stand; the arms below apply only unsuspended
        if (g_Pawn.tour == 0 || g_Pawn.tour == 3) { // Start - fresh, or after an End: the tour begins at the next Main-menu visit
            if (PawnTourGuideRefusal()) return; // §7.3: the tour's transitions refuse while EITHER guide runs - the refusal enforced at the transition itself, not just the row
            int prevTour = g_Pawn.tour, prevBeat = g_Pawn.beat;
            g_Pawn.tour = 1; g_Pawn.beat = prevBeat & PAWN_BEAT_FLAG_NATURAL; // a fresh run resets the record - except the history bit, which is not the run's to clear
            if (!SaveSettings()) { g_Pawn.tour = prevTour; g_Pawn.beat = prevBeat; PawnStatusPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_TOUR)); return; }
            PawnTourRuntimeReset();
            PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_TOUR));
            { PawnPostPayload bp; bp.again = false; PawnStatusPost(POST_TOUR_BEGIN_MAIN, bp); }
            return;
        }
        if (g_Pawn.tour == 1) {
            if (!g_TourRowEndArmed) { // Resume: back to wherever Settings was opened from - the tour continues from the persisted beat
                if (PawnTourGuideRefusal()) return; // mutual exclusion on Resume too (fix round): Start and Replay checked the guides; a restored pair of In-progress records must not let Resume walk past it - §7.3: EITHER guide refuses it now
                SettingsBack(); return;
            }
            // End tour: a quiet ending - no tut_done, no
            // ceremony - and presence ends at once, even under a
            // game paused behind this page. The state is Ended
            // (3), never Completed: the distinction is the row's
            // whole vocabulary now (Phase 3)
            int prevTour = g_Pawn.tour;
            g_Pawn.tour = 3;
            if (!SaveSettings()) { g_Pawn.tour = prevTour; PawnStatusPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_TOUR)); return; }
            g_TutEndedOwed = true; // §5.4: the End-tour action completed and the tour was not suspended (the suspended arm above never reaches here) - tut_ended is owed; the family service presents it on Settings within this visit
            if (g_Dlg.active && g_Dlg.line && strncmp(g_Dlg.line->id, "tut_", 4) == 0) PawnDialogueStop();
            PawnTourClearShow();
            g_ResumeDebtDayOrdinal = 0; // §3.5: the tour's End clears the RESUME debt's day latch with the debt itself
            // §4.2 req 7: the End transaction clears the owed
            // one-shot FIFO and owed mask explicitly - the run is
            // over and its unpresented one-shots die with it
            // (their persisted bits were never set)
            g_AccidentOut = false; PawnOneShotQueueClear(); g_TourPayoffLine = nullptr; g_TourDetourLine = nullptr; g_TourRowEndArmed = false;
            g_Pawn.beat &= ~(PAWN_BEAT_FLAG_PAYOFF | PAWN_BEAT_FLAG_PAYOFF_REMUTE | PAWN_BEAT_FLAG_PAYOFF_SEEN); // the tour is over: its owed payoff dies with it - the history bit is NOT among these; ending a run does not rewrite history
            PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_TOUR));
            PawnStatusPost(POST_TOUR_ENDED);
            return;
        }
        // Completed: Replay - an immediate restart of the whole
        // tour. Consent, language and the defer answer are
        // preserved; the beat record returns to its start -
        // except the history bit, which Replay never clears
        if (PawnTourGuideRefusal()) return; // §7.3: either guide refuses it
        int prevTour = g_Pawn.tour, prevBeat = g_Pawn.beat;
        g_Pawn.tour = 1; g_Pawn.beat = prevBeat & PAWN_BEAT_FLAG_NATURAL;
        if (!SaveSettings()) { g_Pawn.tour = prevTour; g_Pawn.beat = prevBeat; PawnStatusPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_TOUR)); return; }
        PawnTourRuntimeReset();
        PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_TOUR));
        { PawnPostPayload bp; bp.again = true; PawnStatusPost(POST_TOUR_BEGIN_MAIN, bp); }
        return;
    }
    if (i != 8) return;
    // v1.98.2: the walk's Reset stop is a safe try-press - the
    // gate stands ahead of the arm logic, so a guided press
    // never arms, never resets and never writes a status (the
    // handler's own comment carries the contract)
    if (PawnGuideResetTriedPress()) return;
    // v1.98.5: the cut-off lock - at any other stop (or at S8
    // before its line has presented), a Reset press while the
    // Settings guide explains is intercepted the same way, with
    // the tried line as its answer, and never arms either. The
    // reaction declining (he is off: TRYPRESS-OFF's world) lets
    // the press fall through to the ordinary flow below. A
    // Graphics guide running elsewhere refuses by status.
    if (PawnGuideState() == 1) { if (PawnGuideLockedReact(kGuideS, g_GuideRtS, "walk_reset_tried")) return; }
    else if (PawnGuideGfxState() == 1) { PawnStatusPost(POST_GUIDE_GFX_IN_PROGRESS); return; }
    int now = g_LastTickMs;
    if (now < g_ResetConfirmUntilMs) {
        g_ResetConfirmUntilMs = 0;
        switch (PawnRequestReset()) {
            case PAWN_RESET_DONE:
                PawnStatusPost(POST_GUIDER_RESET);
                break;
            case PAWN_RESET_ARM_FAILED:
                PawnStatusPost(POST_RESET_SAVE_FAILED); // true of this stage only: the reset never began
                break;
            case PAWN_RESET_SAVE_FAILED:
                PawnStatusPost(POST_RESET_SAVE_RETRY);
                break;
            case PAWN_RESET_VERIFY_REARMED:
                // the re-armed request is persisted, so the
                // retry promise is true of this case
                PawnStatusPost(POST_RESET_VERIFY_RETRY);
                break;
            default: // PAWN_RESET_VERIFY_UNCERTAIN
                // no retry promise here: whether any reset
                // request survived is genuinely unknown
                PawnStatusPost(POST_RESET_VERIFY_NO_RETRY);
                break;
        }
    } else {
        g_ResetConfirmUntilMs = now + PAWN_RESET_CONFIRM_MS; // the arm is STATE only under §10: its text is the derived condition the footer reads from this window - no post is made
    }
}

// ------------------- the Graphics guide row (Separation §4.2) -------------------
// The Graphics page's own guide row (its last content row): the
// Settings guide row's exact discipline, mirrored onto the
// Graphics guide - state-gated labels, the Resume/End arrow flip,
// checked transactions with full rollback, §7.1 Bind on Start and
// Release on End, and the one asymmetry the separation demands:
// the offer lives on Settings, so an unanswered offer refuses
// from here with a pointer across the pages instead of a question
// that could be answered in place.
string PawnGraphicsRowLabel() {
    // (full-game Arabic, Step 1: routed through the UI string
    // table like the Settings guide row - census GFX-19)
    const string guide = string(UiString(UIS_LBL_GUIDE)) + ": ";
    if (g_Pawn.consent == 0) return guide + UiString(UIS_VAL_NOT_SETUP);
    if (g_Pawn.consent == 2) return guide + UiString(UIS_VAL_DECLINED_M);
    if (!g_Pawn.enabled) return guide + UiString(UIS_VAL_SWITCHED_OFF);
    if (PawnGuideOffer() == 0) return guide + UiString(UIS_VAL_GUIDE_ASK_SETTINGS);
    int gs = PawnGuideGfxState();
    if (gs == 1) {
        if (g_GuideRtG.rowEndArmed) return guide + UiString(UIS_VAL_END_GUIDE);
        if (PawnGuideGfxCursor() == 0) return guide + UiString(UIS_VAL_START);
        return guide + UiString(UIS_PAUSE_RESUME);
    }
    if (gs == 2) return guide + UiString(UIS_VAL_GUIDE_COMPLETED_REPLAY);
    return guide + UiString(UIS_VAL_START); // Not started (offer answered), or Ended: a fresh run
}

const char* PawnGraphicsRowDesc() {
    return UiString(UIS_D_GFX_18); // Separation §4.2 (DRAFT - the owner's copy veto at re-play stands)
}

bool PawnGraphicsRowAdjustable() {
    return g_Pawn.consent == 1 && g_Pawn.enabled != 0 && PawnGuideGfxState() == 1; // the guide row's arrows flip Resume/End guide, as on Settings
}

void PawnGraphicsRowAdjust(int dir) {
    if (dir != 0 && PawnGraphicsRowAdjustable()) g_GuideRtG.rowEndArmed = !g_GuideRtG.rowEndArmed;
}

void PawnGraphicsRowActivate() {
    if (g_Pawn.consent != 1 || !g_Pawn.enabled) return; // Unasked / Declined / off: inert
    if (PawnGuideOffer() == 0) { PawnStatusPost(POST_QUESTION_ON_SETTINGS); return; } // §4.2: the offer is Settings' - the refusal points across the pages, and nothing else happens
    int gs = PawnGuideGfxState();
    if (gs == 1) {
        if (!g_GuideRtG.rowEndArmed) { PawnStatusPost(POST_GUIDE_CONTINUES_HERE); return; } // Resume: the guide lives on this page; there is nowhere to go back TO (the Settings row's text, mirrored)
        // v1.98.5: the cut-off lock - End does not work while
        // he is explaining; he finishes first, and the press is
        // answered with the End vector's own line. The row's End
        // transaction is gone from this arm, as on Settings:
        // the Ended state remains fully served by the record
        // machinery, but no press of this row reaches it while
        // a run stands.
        PawnGuideLockedReact(kGuideG, g_GuideRtG, "guide_locked_end");
        return;
    }
    // Start / Replay, with the one-way exclusion and §7.1's Bind
    // in the start's own transaction - exactly as the Settings
    // row's Start (the Graphics-first route of §3.2 lands here:
    // Later at the offer, then this row's Start binds GRAPHICS).
    if (PawnTourStateOn()) { PawnStatusPost(POST_TOUR_IN_PROGRESS); return; }
    int prevGuide = g_Pawn.guidegfx;
    int prevBeat = g_Pawn.beat;
    PawnGuideFreshStartWrite(kGuideG);
    if (!SaveSettings()) { g_Pawn.guidegfx = prevGuide; g_Pawn.beat = prevBeat; PawnStatusPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_GUIDE)); return; }
    PawnGuideFreshStartRuntime(kGuideG, g_GuideRtG);
    PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, ChoiceSaveFailedPayload(PCHOICE_GUIDE));
    { PawnPostPayload bp; bp.page = 1; bp.again = (gs == 2); PawnStatusPost(POST_GUIDE_BEGIN_HERE, bp); } // the Settings identity with the page payload changed (§4.2)
}

// ----------------------------- layout -----------------------------
// Pure geometry in the codebase's layout idiom: the draw, the hit
// tests and the suite's overlap checks all consume this record.
// He lives in the strip below the menu panel: the pawn at the
// bottom-right, the bubble to his left, the music switcher at the
// bottom-left - three tenants, no shared walls.
// The game-page layout: the same corner geometry, raised by a
// fixed offset. The game HUD's status plate sits bottom-centre
// at y 26s..58s (ComputeHUDLayout), and at the reference sizes
// its span reaches into the menu bubble's strip - a mid-length
// status ("White to move - Check!") would slide under his
// bubble exactly when a tour line is up. Raising the whole
// layout by 54s puts the bubble's maximum rect (bottom 62s)
// clear of the plate's top (58s) with the pawn's cell directly
// above it; everything else the HUD draws at the bottom (the
// side plate, the clock plates, the promotion picker) sits far
// above the raised strip. pawn_tests asserts the clearance
// against the real HUD layouts, worst-case contents included.
static const float PAWN_GAME_RAISE_S = 54.0f;
PawnLayout ComputePawnLayoutGame(int w, int h) {
    PawnLayout L = ComputePawnLayout(w, h);
    L.pawnStandsLeft = false; // Wave 2 (W-A): the game layout's fact, stated in its own constructor - he stands at the bubble's right (the fact is ComputePawnLayout's, carried explicitly)
    float off = PAWN_GAME_RAISE_S * L.s;
    L.cellY0 += off; L.cellY1 += off;
    L.bubY0 += off; L.bubY1 += off;
    return L;
}

PawnLayout ComputePawnLayout(int w, int h) {
    PawnLayout L;
    float s = UiLayoutScaleFor(w, h);
    L.s = s;
    float cell = 104.0f * s;
    L.cellX1 = w - 24.0f * s;
    L.cellX0 = L.cellX1 - cell;
    L.cellY0 = 6.0f * s;
    L.cellY1 = L.cellY0 + cell;
    L.bubY0 = 8.0f * s;
    L.bubY1 = 118.0f * s; // below the panel's footer lines (version at 124s, hint at 144s)
    L.bubX1 = L.cellX0 - 10.0f * s;
    // the bubble's left edge stays clear of the music switcher:
    // the switcher's right edge, recomputed from the shell
    // layout's own inputs (its margins plus the longest track
    // name, measured as drawn). pawn_tests checks this span
    // against the real ComputeShellLayout so the two cannot drift.
    float wArrow = UITextWidth("<", 13, 0);
    float wName = 0;
    for (int i = 0; i < MusicTrackCount(); i++) {
        float wn = UITextWidth(MusicTrackName(i), 13, 1);
        if (wn > wName) wName = wn;
    }
    float musRight = 112.0f * s + wArrow + wName + 8.0f * s; // musX1 plus the switcher plate's padding
    float x0 = L.bubX1 - 340.0f * s;
    if (x0 < musRight + 8.0f * s) x0 = musRight + 8.0f * s;
    L.bubX0 = x0;
    L.bubTextW = (L.bubX1 - L.bubX0) - 24.0f * s;
    L.pawnStandsLeft = false; // Wave 2 (W-A): on Main (and, through it, the game page) he stands at the bubble's RIGHT - the fact the bubble's anchor and tail both read
    return L;
}

// The silhouette's edges inside the 104s cell, from the figure
// pass: the camera centres the pawn model in the cell, and the
// model is only ~0.45 world units wide, so unshifted his
// silhouette spans roughly [36s, 67s] of the cell; the draw shifts
// the viewport left by (PAWN_SIL_LEFT_S - PAWN_FIG_LEFT_S), standing
// his left edge at PAWN_FIG_LEFT_S. PAWN_FIG_RIGHT_S is his right
// edge after the same shift, DERIVED from those constants (§6.5):
// the family bubble anchors to it, so if the figure constants
// move, the anchor moves with them.
static const float PAWN_SIL_LEFT_S = 36.0f;  // the centred silhouette's left edge, s-units from cellX0
static const float PAWN_SIL_RIGHT_S = 67.0f; // ... and its right edge
static const float PAWN_FIG_LEFT_S = 8.0f;   // where his left edge stands after the shift
static const float PAWN_FIG_RIGHT_S = PAWN_SIL_RIGHT_S - (PAWN_SIL_LEFT_S - PAWN_FIG_LEFT_S); // 67 - (36 - 8) = 39: where his right edge stands after the shift

// The family pages' layout (Phase 3, placement settled in
// Stage 2 under ChatGPT's P1 gate): the Stage 1 corner was
// measured against the SHELL plate, but the Settings/Graphics
// pages carry their own content - row labels whose ink runs
// nearly the full plate width, descriptions under the rows, the
// Graphics inspector card - and at the 700x700 reference size
// the shell margin is 16px: no corner placement exists there
// that clears the pages' own content. The placement is
// therefore measured against each page's OWN layout
// (ComputeSettingsLayout's plate, recomputed here from its own
// inputs, the anti-drift discipline) and takes one home:
//
// - TOP (the strip above the page title): the one band both
//   pages keep empty at every size is the strip between the
//   window's top edge and the title's ink (~153s on Settings,
//   ~89s on Graphics, measured against the real layouts). Cell
//   at the strip's left, sized to the strip; bubble beside it,
//   anchored to his silhouette (§6.5), its floor above the
//   title's cap height.
//
// §6.3 (v1.97.0): the MARGIN placement (bottom-left cell, bubble
// above it - Settings at wide aspect ratios only) is RETIRED on
// the owner's playthrough evidence (his items 3, 9 and 10): it
// floated over the 3D room in the wrong spot, and the two pages
// placed him differently from each other. The family layout is
// TOP-only, on both pages, at every size - the same home on
// Settings and Graphics, beside the title, never over the room.
// Nothing in this file branches on a margin placement any more.
//
// Where even the top bubble would collapse (w below ~234s -
// widths at which the pages' own 668s/844s plates have long
// overflowed the window; the game enforces no minimum size and
// 700x700 is its reference size), the layout collapses to zero
// extents and the family presence reports false: no placement
// at all, rather than one that touches the page.
PawnLayout ComputePawnLayoutFamily(int w, int h, int kind) {
    PawnLayout L;
    float s = UiLayoutScaleFor(w, h);
    L.s = s;
    // TOP mode: the strip above the title. titleBase is the
    // page layout's own (Settings h-168s, Graphics h-104s); the
    // cell keeps 6s off the top edge and ends 4s above the
    // title's cap height (~16s at the pages' 30px title), the
    // bubble's floor sits 21s above the baseline - above the
    // ink, clear of it at every width, the title being centred
    // and the bubble spanning the full remaining width.
    float titleBase = (float)h - (kind == 0 ? 168.0f : 104.0f) * s;
    float cellH = 104.0f * s;
    float stripCell = ((float)h - 6.0f * s) - (titleBase + 20.0f * s); // the cell the strip can hold
    if (cellH > stripCell) cellH = stripCell;
    L.cellX0 = 24.0f * s;
    L.cellX1 = L.cellX0 + cellH;
    L.cellY1 = (float)h - 6.0f * s;
    L.cellY0 = L.cellY1 - cellH;
    // §6.5: the bubble anchors to his SILHOUETTE, not his cell -
    // its left edge starts at his body's right edge (the derived
    // PAWN_FIG_RIGHT_S of the cell, in 104-cell units) plus 18s,
    // the same bubble-to-body distance the Main layout produces
    // (10s cell gap + 8s figure-left offset); the tail, drawn on
    // the bubble's left edge with its 12s tip unchanged, lands
    // ~6s short of his body - the Main tail's exact relationship.
    L.bubX0 = L.cellX0 + (L.cellX1 - L.cellX0) * (PAWN_FIG_RIGHT_S / 104.0f) + 18.0f * s;
    L.bubX1 = (float)w - 24.0f * s;
    L.bubY0 = titleBase + 21.0f * s;
    L.bubY1 = (float)h - 6.0f * s;
    L.bubTextW = (L.bubX1 - L.bubX0) - 24.0f * s;
    L.pawnStandsLeft = true; // Wave 2 (W-A): on the family pages he stands at the bubble's LEFT - the fact is the family layout's defining trait, stated here and nowhere else
    if (L.bubX1 - L.bubX0 < 72.0f * s || cellH <= 0.0f) {
        // the collapse fallback: no honest placement exists at
        // this width - zero extents, and PawnFamilyPresent
        // reports false on the viability check below
        L.cellX0 = L.cellX1 = L.cellY0 = L.cellY1 = 0.0f;
        L.bubX0 = L.bubX1 = L.bubY0 = L.bubY1 = 0.0f;
        L.bubTextW = 0.0f;
    }
    return L;
}

// A family layout is viable when it actually placed him: the
// collapse fallback above is the only non-viable outcome.
static bool PawnFamilyLayoutViable(int w, int h, int kind) {
    PawnLayout L = ComputePawnLayoutFamily(w, h, kind);
    return L.cellX1 > L.cellX0 && L.bubX1 > L.bubX0 && L.bubTextW > 0.0f;
}

// ---------------- Stage 3: the family reactions (§9.6) ----------------
// The six Settings/Graphics reactions present through a
// TRANSIENT path of their own, deliberately NOT the guide-show
// machinery: a reaction is never suspended, resumed or
// dismissal-processed - leaving its home page (or the layout
// collapsing under it) stops it and discards it, and the
// recorded budget stays spent. Its identity is this STATE, not
// its line ID: one reaction still reuses a guide chapter line
// ID (guide_potato, the one remaining shared ID), and no guide consumer may
// ever mistake one for a chapter. (The audit behind that claim:
// guide suspension, resumption and dismissal processing all key
// off the per-guide show state (g_GuideRtS / g_GuideRtG) -
// state, never line IDs. Since the separation, the presentation
// stop is by a guide's OWN show state too (PawnGuideStopPresentationFor
// matches the live dialogue against that guide's showId only),
// so no line-ID test judges a reaction anywhere - and every
// call path into the stop still runs PawnFamilyReactionStop()
// FIRST, so a reaction is always stopped by its own state
// before anything else can see its line: silence (PawnSilence),
// the guide rows' End (the state-first call there is the Stage
// 3 fix round's addition; the original build reached the
// generic stop directly), and Reset (PawnRuntimeClear).)
static void PawnFamilyReactionStop() {
    if (!g_FamReact.active) return;
    if (g_Dlg.active && g_Dlg.line && g_Dlg.line->id == g_FamReact.lineId) PawnDialogueStop(); // stop only the line this state owns
    g_FamReact = PawnFamilyReactionState();
}
// The family stage is busy while anything else owns it: a line,
// a flow, a guide show, or another reaction.
static bool PawnFamilyStageBusy() {
    return g_Dlg.active || g_Flow != FLOW_NONE || g_GuideRtS.show != GSHOW_NONE || g_GuideRtG.show != GSHOW_NONE || g_FamReact.active;
}
// Present a consumed family event. Delivery only: viability and
// the free stage decide, and a failed delivery is discarded with
// the budget already spent (the caller consumed it).
static void PawnFamilyReactionPresent(const char* lineId, int homePage, int nowMs) {
    if (!PawnFamilyLayoutViable(winW, winH, homePage == UI_GRAPHICS ? 1 : 0)) return; // collapsed: consumed, never delivered (§9 constraint 4's discipline)
    if (PawnGuideRestorePends()) return; // §6.4.7 (v7) / §6.4.8 stage reservation: while a pending restoration stands in EITHER guide, the stage is reserved for it against transient reactions - an explicit pendency check HERE, in the presenter, as part of the stage-ownership sequence, BEFORE the fit predicate (ownership before geometry), and page-blind (the baseline's own word). The brief splits the pending-restore state per guide but names no change to the reservation's scope, so the stage-wide reading stands (section 11's fence; the T9 pending (6.4.8 v7) chapter pins the cross-page refusal). The refused reaction is discarded with its budget spent, never queued or retried; the pending restoration is untouched. (Decision §11 item 24: pendency is a reservation policy of this path, NOT a fifth PawnFamilyStageBusy condition.)
    if (PawnFamilyStageBusy()) return;
    if (!PawnFamilyPresentationFits(homePage, lineId, PCHIPS_NONE)) return; // §6.4.7 fit gate: reactions are chipless - an unfit reaction is discarded with its budget spent, never queued, never retried (the opposite semantics from the crossroads/guide/tut_ended obligations)
    if (!PawnSpeak(lineId, PRIO_IDLE, nowMs)) return;
    g_FamReact.active = true;
    g_FamReact.lineId = g_Dlg.line ? g_Dlg.line->id : nullptr;
    g_FamReact.homePage = homePage;
}
// Fiddle/again delivery: an AMBIENT event, so the global cooldown
// processing runs first (timestamp discipline identical to the
// Main reactions'), then the family delivery rules above.
static void PawnFamilyAmbientPresent(const char* lineId, int homePage, int nowMs) {
    if (nowMs - g_AmbientLastMs < PAWN_AMBIENT_COOLDOWN_MS) return; // blocked: consumed, timestamp unmoved
    g_AmbientLastMs = nowMs; // permitted: the timestamp advances even if the stage or the layout then refuses delivery
    PawnFamilyReactionPresent(lineId, homePage, nowMs);
}

// His presence on the family pages: the guide's - he is there
// while the guide runs, while its offer question is up, or (on
// the Settings page) while the offer is due, so the first
// presentation has a page to land on. A Stage 3 family reaction
// presenting on its home page is presence too (§9.6 rule 3),
// behind the same standing gates. Consent and the switch gate
// him exactly as everywhere else, and a collapsed layout gates
// him too: no placement, no presence.
static bool PawnFamilyPresent() {
    if (UiWindowBelowFloor(winW, winH) && !g_Dlg.active) return false; // 3B-scale below-floor: no new presence; an existing bubble stays drawn/clickable so dismissal remains possible
    if (g_Pawn.consent != 1 || !g_Pawn.enabled) return false;
    if (!PawnFamilyLayoutViable(winW, winH, ui == UI_GRAPHICS ? 1 : 0)) return false;
    if (g_XRoadShow != XSHOW_NONE && g_XRoadHome == ui) return true; // §5.3/§8.8: the CROSSROADS EXCEPTION, ahead of the tour gate - while one of the three crossroads presentations (question, stay acknowledgement, to-guide acknowledgement) is active on its home page, presence holds even while the tour runs unsuspended. It grants nothing else, and the moment no crossroads presentation is active the refusal below applies in full
    if ((g_XRoadStayOwed || g_XRoadToGuideOwed) && g_XRoadHome == ui) return true; // an owed crossroads acknowledgement holds its home page's presence until it lands (the to-guide acknowledgement's only ground on Graphics in the unresolved-offer window)
    if (PawnTourStateOn()) return false; // the exclusion contract, stated for presence as for dialogue (fix round, P2; §8.8: EFFECTIVE): while the tour RUNS, the family pages are not his at all - a suspended tour refuses nothing here, and the guide-side grounds below decide
    // Separation: the guide grounds keep the baseline's
    // one-family shape - EITHER guide running, and either guide's
    // live (unsuspended) show, grant presence on both family
    // pages: the figure is his, and the brief names no presence
    // change (section 11's fence). The Settings-only grounds
    // below stay on the Settings page, as baseline pinned them.
    const PawnGuideDef& G = PawnGuideForPage(ui);
    const PawnGuideRt& R = PawnGuideRtFor(G);
    if (PawnGuideState() == 1 || PawnGuideGfxState() == 1) return true; // a guide is running
    if ((g_GuideRtS.show != GSHOW_NONE && !g_GuideRtS.suspended) || (g_GuideRtG.show != GSHOW_NONE && !g_GuideRtG.suspended)) return true; // a guide has a live show up (an owed acknowledgement's line above all: the answer cleared the offer flag, but its line still needs his page to be drawn and clicked on)
    if (G.isSettings) {
        if (R.laterOwed) return true; // owing his Later acknowledgement
        if (g_TutEndedOwed) return true; // (§5.4) owing tut_ended, whose presence ground is Settings only
        if (R.offerUp && !R.suspended) return true; // the offer's presence is its own page's, and only while the question is actually up: a suspended offer waiting out a trip to Graphics is present nowhere (fix round, P2)
        if (PawnGuideState() != 1 && PawnGuideOffer() == 0) return true; // the offer is due here (the tour gate above has already deferred it while the tour runs; fix round: due at any not-In-Progress state, matching the presentation gate - review P2-3)
    }
    if (g_FamReact.active && g_FamReact.homePage == ui) return true; // a Stage 3 reaction presenting on its home page (§9.6 rule 3)
    return false;
}

// The bubble's word wrap: greedy, at most four lines, measured
// through the same explicit-height helper the other layouts use.
// The width is the CALLER's layout's - the family pages wrap at
// their own bubble width, not the Main page's (Stage 2: the
// Stage 1 draw wrapped family lines at the Main width, which
// overflowed the narrow family bubble it drew them into).
static int PawnWrapTextLangV(const char* text, float maxW, int winW, int h, vector<string>& out, bool arabic) {
    int lines = 0;
    string cur;
    const char* p = text;
    string all = text ? text : "";
    size_t i = 0;
    while (i <= all.size()) {
        size_t j = all.find(' ', i);
        string word = all.substr(i, j == string::npos ? string::npos : j - i);
        // Arabic (§4.2): the candidate is measured SHAPED - shaping
        // changes widths (ligatures narrow), so the wrap must judge
        // the string the bubble will actually draw. The lines the
        // wrap returns stay LOGICAL; the draw shapes them.
        string cand = cur.empty() ? word : cur + " " + word;
        float candW = arabic ? UITextWidthAtSize(PawnShapeVisual(cand).c_str(), 14, 0, winW, h)
                             : UITextWidthAtSize(cand.c_str(), 14, 0, winW, h);
        if (!cur.empty() && candW > maxW) {
            out.push_back(cur);
            lines++; cur = word;
        } else {
            cur = cur.empty() ? word : cur + " " + word;
        }
        if (j == string::npos) break;
        i = j + 1;
    }
    if (!cur.empty()) { out.push_back(cur); lines++; }
    (void)p;
    return lines;
}

static int PawnWrapTextLang(const char* text, float maxW, int winW, int h, string out[4], bool arabic) {
    vector<string> v; int n = PawnWrapTextLangV(text, maxW, winW, h, v, arabic);
    for (int i = 0; i < n && i < 4; i++) out[i] = v[i];
    return n;
}
static int PawnWrapText(const char* text, float maxW, int winW, int h, string out[4]) {
    return PawnWrapTextLang(text, maxW, winW, h, out, false);
}

// The Main layout's wrap, kept as the named entry the suite and
// the Main draw have always used.
int PawnWrapLine(const char* text, int w, int h, string out[4]) {
    PawnLayout L = ComputePawnLayout(w, h);
    return PawnWrapText(text, L.bubTextW, w, h, out);
}
int PawnWrapLineLang(const char* text, int w, int h, int lang, int layout) {
    PawnLayout L = layout >= 0 ? ComputePawnLayoutFamily(w, h, layout) : ComputePawnLayout(w, h);
    vector<string> v;
    return PawnWrapTextLangV(text, L.bubTextW, w, h, v, lang == 1);
}

// ---------------- §6.4.7: the fit gate's shared machinery ----------------
// The ONE chip table: the draw's chip defs and the fit gate's
// chip widths/stacking decision both come from here, so what
// fits and what is drawn can never drift apart. A pill's drawn
// width is its label's text width + 22s; pills sit 8s apart.
static int PawnChipDefsFor(int chipSet, int lang, const char* labels[2], int ids[2], bool enabled[2]) {
    // Step 2 (D2): the labels come from the string table in the
    // given language - the fit gate passes its gate language, the
    // draw the speaking line's. Under Arabic the returned labels
    // are SHAPED (visual order), so the gate's measurement and the
    // draw consume the very strings that will be drawn; English
    // passes through byte-identical.
    static string shaped[2];
    UiStrId textIds[2] = { UIS_COUNT, UIS_COUNT };
    switch (chipSet) {
        case PCHIPS_LANGUAGE:   textIds[0] = UIS_VAL_ENGLISH;      textIds[1] = UIS_VAL_ARABIC;      ids[0] = 0; ids[1] = 1; enabled[0] = true;  enabled[1] = true;  break;
        case PCHIPS_DEFER:      textIds[0] = UIS_CHIP_NOW;         textIds[1] = UIS_CHIP_LATER;      ids[0] = 4; ids[1] = 5; enabled[0] = true;  enabled[1] = true;  break;
        case PCHIPS_CROSSROADS: textIds[0] = UIS_CHIP_FINISH_TOUR; textIds[1] = UIS_CHIP_GUIDE_HERE; ids[0] = 8; ids[1] = 9; enabled[0] = true;  enabled[1] = true;  break;
        case PCHIPS_OFFER:      textIds[0] = UIS_CHIP_NOW;         textIds[1] = UIS_CHIP_LATER;      ids[0] = 6; ids[1] = 7; enabled[0] = true;  enabled[1] = true;  break;
        case PCHIPS_OPTIN:      textIds[0] = UIS_CHIP_YES;         textIds[1] = UIS_CHIP_NO;         ids[0] = 2; ids[1] = 3; enabled[0] = true;  enabled[1] = true;  break;
        default: return 0;
    }
    for (int i = 0; i < 2; i++) {
        if (lang == 1) { shaped[i] = PawnShapeVisual(UiStringIn(textIds[i], 1)); labels[i] = shaped[i].c_str(); }
        else labels[i] = UiStringIn(textIds[i], 0);
    }
    return 2;
}
// The chip set the CURRENT bubble state carries, in the draw's
// own precedence - the draw consumes this, the gate's callers
// name their set explicitly (PCHIPS_CROSSROADS for the question,
// PCHIPS_OFFER for the guide's offer, PCHIPS_NONE otherwise).
static int PawnCurrentChipSet() {
    if (g_Flow == FLOW_LANGUAGE) return PCHIPS_LANGUAGE;
    if (g_Flow == FLOW_DEFER) return PCHIPS_DEFER;
    if (g_XRoadShow == XSHOW_QUESTION) return PCHIPS_CROSSROADS;
    if (g_GuideRtS.show == GSHOW_OFFER) return PCHIPS_OFFER;
    return PCHIPS_OPTIN;
}
// The chips' geometry against one layout span (§6.4.1/§6.4.5):
// the unstacked total (pills + gaps, as drawn), the widest single
// pill, the stacking decision (the unstacked chips floor - total
// + 24s - exceeds the span), the chip-row count after stacking,
// and the applicable floor: 140s, or the chips floor when chips
// are up (after stacking, the widest single pill + 24s), whichever
// is larger. One computation for the gate and the draw.
struct PawnChipFit { int rows = 0; bool stacked = false; float totalW = 0, widestW = 0, floor = 0; };
static PawnChipFit PawnChipFitForLang(int chipSet, float span, float s, int lang, int winW, int h) {
    PawnChipFit F;
    F.floor = 140.0f * s;
    const char* labels[2]; int ids[2]; bool enabled[2];
    int n = PawnChipDefsFor(chipSet, lang, labels, ids, enabled); // explicit language: gate passes speaking lang, tests pass each arm
    if (n <= 0) return F;
    for (int i = 0; i < n; i++) {
        float pw = UITextWidthAtSize(labels[i], 13, 0, winW, h) + 22.0f * s;
        F.totalW += pw;
        if (pw > F.widestW) F.widestW = pw;
    }
    F.totalW += 8.0f * s * (float)(n - 1);
    F.stacked = (F.totalW + 24.0f * s > span); // §6.4.5: chips stack first, before any collapse is judged
    F.rows = F.stacked ? n : 1;
    float chipsFloor = (F.stacked ? F.widestW : F.totalW) + 24.0f * s;
    if (chipsFloor > F.floor) F.floor = chipsFloor;
    return F;
}

static PawnChipFit PawnChipFitFor(int chipSet, float span, float s) {
    return PawnChipFitForLang(chipSet, span, s, PawnEffectiveLang(), winW, winH);
}
// §6.4.7: the shared fit predicate. Inputs: the presentation's
// home page (which fixes the family layout via
// ComputePawnLayoutFamily), the line's text, and its chip set.
// All three checks must pass: the §6.4.1 wrap at that layout's
// bubTextW, §6.4.5's applicable floor vs the layout span (after
// stacking), and §6.4.6's required height (10s + 16s x lines +
// 32s x chip rows after stacking + 8s, exactly as the draw
// computes it) vs the page's bubY1 - bubY0. It decides SPEAKING
// only: a presentation already admitted keeps the baseline
// lifecycle, including the draw's clamp if the window shrinks
// under it.
bool PawnFamilyLineFitsAt(const char* lineId, int homePage, int chipSet, int w, int h, int lang) {
    if (UiWindowBelowFloor(w, h)) return false; // 3B-scale below-floor contract: guide presentation defers, never delivers at unreadable scale
    const PawnLineDef* def = PawnFindLine(lineId);
    if (!def) return false;
    PawnLayout L = ComputePawnLayoutFamily(w, h, homePage == UI_GRAPHICS ? 1 : 0);
    if (!(L.cellX1 > L.cellX0 && L.bubX1 > L.bubX0 && L.bubTextW > 0.0f)) return false; // a collapsed layout fits nothing
    float s = L.s;
    string lines[4];
    int gateLang = lang;
    int nLines = PawnWrapTextLang(PawnLineTextFor(def, gateLang), L.bubTextW, w, h, lines, gateLang == 1);
    if (nLines > 4) return false; // Batch 3A: a family presentation that needs >4 lines does not fit - reject, never truncate
    float span = L.bubX1 - L.bubX0;
    PawnChipFit F = PawnChipFitForLang(chipSet, span, s, gateLang, w, h);
    if (span < F.floor) return false; // §6.4.5: below the applicable floor, the presentation collapses (defers, never consumes)
    float reqH = 10.0f * s + 16.0f * s * (float)nLines + 32.0f * s * (float)F.rows + 8.0f * s;
    if (reqH > L.bubY1 - L.bubY0) return false; // §6.4.6: vertical fit - exceeds the page's span, the presentation defers
    return true;
}
static bool PawnFamilyPresentationFits(int homePage, const char* lineId, int chipSet) {
    return PawnFamilyLineFitsAt(lineId, homePage, chipSet, winW, winH, PawnEffectiveLang());
}

// ----------------------------- bubble drawing -----------------------------
// The plate recipe mirrors the UI's own (UIRoundPlate in ui.cpp):
// the same gradient fill, ivory border and top hairline, so the
// bubble reads as a member of the menu's family.
static void PawnRoundPath(float x0, float y0, float x1, float y1, float r) {
    float w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (r < 0.0f) r = 0.0f;
    float maxR = (w < h ? w : h) * 0.5f;
    if (r > maxR) r = maxR;
    if (r < 0.5f) {
        glVertex2f(x0, y0); glVertex2f(x1, y0); glVertex2f(x1, y1); glVertex2f(x0, y1);
        return;
    }
    const float kPi2 = 1.5707963f;
    const float cx[4] = { x1 - r, x1 - r, x0 + r, x0 + r };
    const float cy[4] = { y0 + r, y1 - r, y1 - r, y0 + r };
    const float a0[4] = { -kPi2, 0.0f, kPi2, 2.0f * kPi2 };
    for (int c = 0; c < 4; c++)
        for (int i = 0; i <= 6; i++) {
            float a = a0[c] + kPi2 * ((float)i / 6);
            glVertex2f(cx[c] + cosf(a) * r, cy[c] + sinf(a) * r);
        }
}
static void PawnRoundFill(float x0, float y0, float x1, float y1, float r, float cr, float cg, float cb, float ca) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(cr, cg, cb, ca);
    glBegin(GL_POLYGON);
        PawnRoundPath(x0, y0, x1, y1, r);
    glEnd();
    glDisable(GL_BLEND);
}
static void PawnRoundBorder(float x0, float y0, float x1, float y1, float r, float cr, float cg, float cb, float ca) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(cr, cg, cb, ca);
    glBegin(GL_LINE_LOOP);
        PawnRoundPath(x0, y0, x1, y1, r);
    glEnd();
    glDisable(GL_BLEND);
}
static void PawnPlate(float x0, float y0, float x1, float y1, float r, float s) {
    PawnRoundFill(x0 - 1 * s, y0 - 2.5f * s, x1 + 1 * s, y1 + 0.5f * s, r + 1 * s, 0.0f, 0.0f, 0.0f, 0.22f);
    PawnRoundFill(x0, y0, x1, y1, r, 0.055f, 0.060f, 0.055f, 0.88f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(1.0f, 0.98f, 0.92f, 0.08f);
    glBegin(GL_LINES);
        glVertex2f(x0 + r, y1 - 1.0f); glVertex2f(x1 - r, y1 - 1.0f);
    glEnd();
    glDisable(GL_BLEND);
    PawnRoundBorder(x0, y0, x1, y1, r, 0.90f, 0.86f, 0.75f, 0.16f);
}

// The drawn bubble's rect and the chips inside it - the hit test
// consumes exactly what was drawn.
static float g_BubShown[4] = { 0, 0, 0, 0 };

// Wave 2 (§11): the drawn tail record - the tip vertex the most
// recent PawnDrawBubble actually emitted, written at the
// emission itself (never recomputed from the layout after the
// fact), cleared at the very head of PawnDrawPass() before any
// early return. Tests read it; the game never branches on it.
static struct { float tipX = 0, tipY = 0; bool valid = false; } g_BubTail;

// Wave 2 (§11): the drawn ring record (declared in Staunton.h) -
// written by the real ring draws (ui.cpp's anchor marker and the
// beat-0 ring below), cleared by PawnRingRecordClear() at the
// head of every frame's pawn draw composition.
PawnRingShown g_RingShown;
void PawnRingRecordClear() { g_RingShown.valid = false; g_RingShown.page = 0; g_RingShown.row = -1; }
static bool g_BubShownValid = false;
struct PawnChipRect { float x0 = 0, y0 = 0, x1 = 0, y1 = 0; int id = -1; bool enabled = false; };
static PawnChipRect g_Chips[4];
static int g_ChipCount = 0;

bool PawnChipsVisible() { return g_Flow == FLOW_LANGUAGE || g_Flow == FLOW_OPTIN || g_Flow == FLOW_DEFER || (g_GuideRtS.show == GSHOW_OFFER && !g_GuideRtS.suspended) || (g_XRoadShow == XSHOW_QUESTION && !g_XRoadSuspended); } // the guide's offer question carries its own Now/Later chips (Phase 3) - but not while the show is suspended off its page: a suspended offer shows nothing, on Main least of all. §8.9: the crossroads question likewise carries its chips only while it is up and unanswered

// A chip label's baseline, chosen so the label's INK box - not
// its line box - sits centred in the 24s pill. Manrope's cap
// height is 0.5271 of the em and its deepest descender ('g' in
// "English" / "coming") 0.1867, both measured from the shipped
// faces. The old flat cy0 + 5s baseline left every label's ink
// ~5 s-units below the pill's centre (pixel-measured on captures
// at 700x700, 1280x720, 1536x864 and 1920x1080); centring the
// cap box (plus the descender depth for labels that have one)
// puts the ink centre on the pill's centre.
static float PawnChipBaseline(float cy0, float s, const char* label) {
    float capH = 0.5271f * 13.0f * s;
    bool descends = false;
    for (const char* p = label; *p; p++) if (strchr("gjpqy", *p)) descends = true;
    float descH = descends ? 0.1867f * 13.0f * s : 0.0f;
    return cy0 + 12.0f * s - (capH - descH) * 0.5f;
}

static void PawnDrawBubble(const PawnLayout& L, bool chipsStep) {
    float s = L.s;
    vector<string> lines;
    int nLines = 0;
    vector<int> lineChars;
    if (g_Dlg.active) {
        // Batch 3A: complete presentation - every wrapped line is
        // drawn (the bubble grows); nothing is clamped away.
        nLines = PawnWrapTextLangV(g_Dlg.text, L.bubTextW, winW, winH, lines, g_Dlg.lang == 1);
        for (int i = 0; i < nLines; i++) lineChars.push_back(PawnCountChars(lines[i].c_str()));
    }
    // §6.4 (v1.97.0): the bubble FITS its text. The wrap above ran
    // once at the layout's maximum text width (bubTextW) - the
    // line breaks never change; the fitted width is the widest
    // wrapped line, measured through the same helper the wrap
    // uses, with the chips' total width (pills + gaps, as drawn -
    // or, stacked, the widest single pill) as a second candidate
    // when chips are up. The drawn width is clamp(fit + 24s,
    // floor, span), the floor being §6.4.5's applicable floor
    // (PawnChipFitFor - one computation for the gate and the
    // draw). The edge nearest him is the anchor and does not
    // move: Main/game (he stands right) keep the right edge at
    // bubX1; family TOP (he stands left) keeps the left edge at
    // the §6.5 bubX0. g_BubShown below records the FITTED rect.
    // (The Main layout's music-switcher clearance was computed
    // against the maximum span in ComputePawnLayout, as before -
    // fitting only ever shrinks the bubble away from him.)
    float span = L.bubX1 - L.bubX0;
    PawnChipFit CF = PawnChipFitFor(chipsStep ? PawnCurrentChipSet() : PCHIPS_NONE, span, s);
    float fitW = 0.0f;
    for (int i = 0; i < nLines; i++) {
        float lw = (g_Dlg.active && g_Dlg.lang == 1)
            ? UITextWidthAtSize(PawnShapeVisual(lines[i]).c_str(), 14, 0, winW, winH) // the fitted width is the SHAPED line's, as drawn
            : UITextWidthAtSize(lines[i].c_str(), 14, 0, winW, winH);
        if (lw > fitW) fitW = lw;
    }
    if (chipsStep) {
        float cand = CF.stacked ? CF.widestW : CF.totalW;
        if (cand > fitW) fitW = cand;
    }
    float drawnW = fitW + 24.0f * s;
    if (drawnW < CF.floor) drawnW = CF.floor;
    if (drawnW > span) drawnW = span;
    float x0, x1;
    // Wave 2 (W-A): the anchor reads the layout's stands-left
    // FACT - never a coordinate comparison. The v1.97.0 test
    // (cellX1 <= bubX0 + 0.5f) was true in 0 of 32,861 viable
    // layouts: the family's left edge fell back to the Main
    // branch and every family bubble pinned itself to the
    // screen's right edge, wide and detached from him.
    if (L.pawnStandsLeft) { x0 = L.bubX0; x1 = x0 + drawnW; } // he stands left of the bubble (family TOP): the left edge is anchored
    else { x1 = L.bubX1; x0 = x1 - drawnW; }                  // he stands right of it (Main, game): the right edge is anchored
    float hgt = 10.0f * s + nLines * 16.0f * s + (float)CF.rows * 32.0f * s + 8.0f * s; // §6.4.6's formula: the chips contribute one 32s row per row after §6.4.5's stacking decision
    // Batch 3A: height is NOT clamped to the layout span - a long
    // line grows the bubble (clamped only to the window below) so
    // the final lines are always presented.
    // the bubble is centred on the pawn's cell, not anchored to
    // the strip's floor: he stands centred in his cell, so the
    // floor-anchored bubble sat well below him (owner's v1.92.1
    // screenshot - the pawn visibly higher than his bubble, its
    // tail pointing at his feet). Centring puts the bubble, and
    // the tail with it, beside him at every line count; the
    // clamps keep it inside its layout span.
    float y0 = (L.cellY0 + L.cellY1) * 0.5f - hgt * 0.5f;
    if (hgt <= L.bubY1 - L.bubY0) {
        if (y0 < L.bubY0) y0 = L.bubY0;
        if (y0 + hgt > L.bubY1) y0 = L.bubY1 - hgt;
    } else { // grown bubble: keep it inside the window
        if (y0 < 4.0f) y0 = 4.0f;
        if (y0 + hgt > winH - 4.0f) y0 = winH - 4.0f - hgt;
        if (y0 < 4.0f) y0 = 4.0f;
    }
    float y1 = y0 + hgt;
    g_BubShown[0] = x0; g_BubShown[1] = y0; g_BubShown[2] = x1; g_BubShown[3] = y1;
    g_BubShownValid = true;
    g_ChipCount = 0;

    // the same state discipline as the figure pass: the overlay
    // pair manages matrix stacks and assumes lighting/depth come
    // back on, so the bubble saves and restores the attribute
    // groups it draws through - blend state above all - plus the
    // entry matrix mode, and leaves the renderer as it found it
    GLint entryMode = GL_MODELVIEW;
    glGetIntegerv(GL_MATRIX_MODE, &entryMode);
    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_ENABLE_BIT | GL_CURRENT_BIT | GL_VIEWPORT_BIT |
                 GL_SCISSOR_BIT | GL_TEXTURE_BIT | GL_DEPTH_BUFFER_BIT | GL_LIGHTING_BIT);
    BeginOverlay();
    PawnPlate(x0, y0, x1, y1, 10.0f * s, s);
    // the tail: a small triangle on the bubble's edge nearest
    // the pawn, pointing at him. Which edge that is belongs to
    // the layout: on Main and in game he stands to the bubble's
    // right (the original edge); in the family's TOP mode - the
    // only family mode since §6.3 retired MARGIN - he stands to
    // its LEFT.
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.055f, 0.060f, 0.055f, 0.88f);
    float tailCy = y0 + hgt * 0.5f;
    glBegin(GL_TRIANGLES);
    // Wave 2 (W-A): the tail reads the SAME fact as the anchor
    // above - the two can never disagree. (The v1.97.0 tail test
    // read the drawn x0, which under the corrected anchor would
    // itself have become the dead predicate.) §11: the tip
    // vertex is recorded as drawn, at the emission below.
    if (L.pawnStandsLeft) { // the pawn is left of the bubble (family top mode): tail on the left edge
        glVertex2f(x0 + 1.0f, tailCy + 8.0f * s);
        glVertex2f(x0 + 1.0f, tailCy - 8.0f * s);
        glVertex2f(x0 - 12.0f * s, tailCy);
        g_BubTail.tipX = x0 - 12.0f * s; g_BubTail.tipY = tailCy; g_BubTail.valid = true;
    } else { // the pawn is right of the bubble (Main, game): tail on the right edge, centred on the bubble's mid-height, which is the pawn's own centre height
        glVertex2f(x1 - 1.0f, tailCy + 8.0f * s);
        glVertex2f(x1 - 1.0f, tailCy - 8.0f * s);
        glVertex2f(x1 + 12.0f * s, tailCy);
        g_BubTail.tipX = x1 + 12.0f * s; g_BubTail.tipY = tailCy; g_BubTail.valid = true;
    }
    glEnd();
    glDisable(GL_BLEND);

    // the revealed text, line by line - the reveal counts decoded
    // characters across the wrapped lines
    int remaining = g_Dlg.active ? g_Dlg.revealed : 0;
    for (int i = 0; i < nLines; i++) {
        float base = y1 - 22.0f * s - i * 16.0f * s;
        int take = remaining < 0 ? 0 : remaining > lineChars[i] ? lineChars[i] : remaining;
        remaining -= lineChars[i];
        if (take <= 0) continue;
        int bytes = PawnByteLenForChars(lines[i].c_str(), take);
        string part = lines[i].substr(0, (size_t)bytes);
        if (g_Dlg.lang == 1) {
            // Arabic: shape the revealed logical prefix (joining is
            // correct at every reveal step) and draw it right-aligned
            // - the text's right edge sits at the bubble's right
            // margin, mirroring the English left margin.
            string vis = PawnShapeVisual(part);
            float tw = UITextWidthAtSize(vis.c_str(), 14, 0, winW, winH);
            UITextDraw(x1 - 12.0f * s - tw, base, 14, 0, 0.94f, 0.93f, 0.88f, 1.0f, vis.c_str());
        } else {
            UITextDraw(x0 + 12.0f * s, base, 14, 0, 0.94f, 0.93f, 0.88f, 1.0f, part.c_str());
        }
    }

    if (chipsStep) {
        // the choice chips: independently available answers -
        // dismissing the bubble never dismisses them. The defs
        // come from the ONE chip table (PawnChipDefsFor) the
        // §6.4.7 gate also reads. §6.4.5: when the unstacked
        // chips floor exceeds the span the chips draw STACKED -
        // one pill per row in the chips area, in the same pill
        // idiom, and g_Chips records the stacked geometry so the
        // hit test consumes exactly what was drawn.
        const char* labels[2]; int ids[2]; bool enabled[2];
        int n = PawnChipDefsFor(PawnCurrentChipSet(), g_Dlg.lang, labels, ids, enabled); // the chips speak the language of the line they answer
        float cxp = x0 + 12.0f * s;
        float cy0 = y0 + 8.0f * s;
        for (int i = 0; i < n; i++) {
            float tw = UITextWidth(labels[i], 13, 0);
            float cw = tw + 22.0f * s;
            float px = CF.stacked ? x0 + 12.0f * s : cxp;
            float py0 = CF.stacked ? cy0 + (float)i * 32.0f * s : cy0; // one chip row (24s pill + 8s gap) per pill when stacked
            float py1 = py0 + 24.0f * s;
            PawnChipRect& R = g_Chips[g_ChipCount];
            R.x0 = px; R.x1 = px + cw; R.y0 = py0; R.y1 = py1; R.id = ids[i]; R.enabled = enabled[i];
            g_ChipCount++;
            if (enabled[i]) {
                PawnRoundFill(px, py0, px + cw, py1, 6.0f * s, 0.85f, 0.68f, 0.35f, 0.20f);
                PawnRoundBorder(px, py0, px + cw, py1, 6.0f * s, 0.85f, 0.68f, 0.35f, 0.55f);
                UITextDraw(px + 11.0f * s, PawnChipBaseline(py0, s, labels[i]), 13, 0, 0.94f, 0.78f, 0.44f, 1.0f, labels[i]);
            } else {
                PawnRoundFill(px, py0, px + cw, py1, 6.0f * s, 0.20f, 0.21f, 0.20f, 0.50f);
                PawnRoundBorder(px, py0, px + cw, py1, 6.0f * s, 0.75f, 0.74f, 0.68f, 0.16f);
                UITextDraw(px + 11.0f * s, PawnChipBaseline(py0, s, labels[i]), 13, 0, 0.58f, 0.60f, 0.55f, 1.0f, labels[i]);
            }
            cxp += cw + 8.0f * s;
        }
    }
    EndOverlay();
    glMatrixMode((GLenum)entryMode);
    glPopAttrib();
}

// ----------------------------- the presence pass -----------------------------
// His own small 3D pass, after DrawMenu, in the promotion
// picker's idiom: a scissored viewport cell with its own
// projection, the real pawn geometry (models or fallback), full
// state save/restore, no shadows, and the piece-marker
// instrumentation explicitly blind to him.
//
// Where he stands inside the cell: the camera below centres the
// pawn model in the 104s cell, and the model is only ~0.45 world
// units wide, so unshifted his silhouette would span roughly
// [36s, 67s] of the cell - while the bubble's tail tip ends at
// cellX0 + 2s. That left ~34 s-units of empty floor between the
// tail and the pawn at every window size (pixel-measured on
// captures at 700x700, 1280x720, 1536x864 and 1920x1080: gaps of
// 36 / 36 / 43 / 55 px). The draw therefore shifts the viewport
// left by the difference, standing his left edge at
// PAWN_FIG_LEFT_S - immediately beside the tail - while the
// scissor stays on the cell, so nothing can spill past it and
// the cell remains his hit region exactly as laid out.
// (the silhouette constants PAWN_SIL_LEFT_S / PAWN_SIL_RIGHT_S /
// PAWN_FIG_LEFT_S and the derived PAWN_FIG_RIGHT_S live above
// ComputePawnLayoutFamily: the family layout's bubble anchor
// derives from them, §6.5)
static void PawnDrawFigure(const PawnLayout& L) {
    int now = glutGet(GLUT_ELAPSED_TIME);
    float bob = 0, tilt = 0;
    if (settings.uianim) {
        int idleBase = g_LastInputMs > g_MainSinceMs ? g_LastInputMs : g_MainSinceMs;
        bool dozing = g_WasOnMain && !g_Dlg.active && (now - idleBase) > PAWN_DOZE_MS;
        if (dozing) {
            bob = sinf(now * 0.0011f) * 0.012f;
            tilt = 5.0f + sinf(now * 0.0011f) * 2.0f; // the slow nod
        } else {
            bob = sinf(now * 0.0022f) * 0.018f;
            int cyc = now % 6500;
            if (cyc < 340) { float t = cyc / 340.0f; bob += sinf(t * 3.14159f) * 0.10f; } // the occasional hop
        }
    }
    int vx = (int)(L.cellX0 + 0.5f), vy = (int)(L.cellY0 + 0.5f);
    int vw = (int)(L.cellX1 - L.cellX0 + 0.5f), vh = (int)(L.cellY1 - L.cellY0 + 0.5f);
    // the state boundary: every attribute group this pass (or
    // the geometry drawn under it) can touch - viewport, scissor,
    // enables, depth, texture, current colour, lighting, blend -
    // is saved and restored, and the entry matrix mode is saved
    // separately (attributes do not cover it) and put back. The
    // renderer is left in exactly the state the pass found,
    // whatever the caller had set up: no assumed full-window
    // viewport, no unconditional texture disable.
    GLint entryMode = GL_MODELVIEW;
    glGetIntegerv(GL_MATRIX_MODE, &entryMode);
    glPushAttrib(GL_VIEWPORT_BIT | GL_SCISSOR_BIT | GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT |
                 GL_TEXTURE_BIT | GL_CURRENT_BIT | GL_LIGHTING_BIT | GL_COLOR_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glEnable(GL_SCISSOR_TEST);
    // the placement shift (see the constants above): the viewport
    // moves left, the scissor does not - he stands beside the
    // bubble's tail instead of in the middle of his cell. The
    // shift is proportional to the cell's width (the constants
    // are stated for the 104s cell): a smaller cell - the family
    // top mode's - renders him proportionally smaller, so the
    // same fraction keeps his left edge at the same relative
    // stand. For the 104s cell the value is exactly the old one.
    int shiftPx = (int)((L.cellX1 - L.cellX0) * ((PAWN_SIL_LEFT_S - PAWN_FIG_LEFT_S) / 104.0f) + 0.5f);
    glViewport(vx - shiftPx, vy, vw, vh);
    glScissor(vx, vy, vw, vh);
    glClear(GL_DEPTH_BUFFER_BIT);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(38.0, 1.0, 0.1, 20.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    gluLookAt(0.0, 0.80, 2.05, 0.0, 0.38, 0.0, 0.0, 1.0, 0.0);
    float lightPos[4] = { 5.0f, 10.0f, 5.0f, 1.0f };
    glLightfv(GL_LIGHT0, GL_POSITION, lightPos);
    float amb[4] = { 0.25f, 0.25f, 0.25f, 1.0f };
    glLightfv(GL_LIGHT0, GL_AMBIENT, amb);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glPushMatrix();
        glTranslatef(0.0f, bob, 0.0f);
        if (tilt != 0.0f) glRotatef(tilt, 1, 0, 0);
        glRotatef(-22.0f, 0, 1, 0); // turned a little toward the room
        DrawShapeOnly(PAWN); // the Pawn himself (the marker-recording guard that used to wrap this call was removed with the record machinery in the 9 Dec 2026 rework - the draw itself is the character and stays)
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode((GLenum)entryMode);
    glPopAttrib();
}

void PawnDrawPass() {
    g_BubTail.valid = false; // §11: the drawn tail record clears at the very head of the pass, before any early return - a frame that draws no bubble leaves no stale tip behind
    if (ui == UI_GAME) {
        PawnRingRecordClear(); // §11: game frames run no page draw in the frame's composition, so the ring record clears here - neither ring can draw on this page
        // the tour's in-game presence: the game's one exception
        // the tour's in-game presence: the game's one exception
        // to menus-only, drawn in the raised corner layout under
        // the strict gate - the moment any of its conditions
        // drops (pause, game over, review, the tour ending) he
        // is simply not there
        if (!PawnTourGate()) { g_BubShownValid = false; g_ChipCount = 0; return; }
        PawnLayout L = ComputePawnLayoutGame(winW, winH);
        PawnDrawFigure(L);
        if (g_Dlg.active) PawnDrawBubble(L, false); // no chips in game - the questions live in the menus
        else { g_BubShownValid = false; g_ChipCount = 0; }
        return;
    }
    if (ui == UI_SETTINGS || ui == UI_GRAPHICS) {
        // the family pages (Phase 3): he presents there only
        // for the guide - its offer, its chapters - under the
        // guide's own eligibility, in the family layout for THIS
        // page (the two pages place him differently)
        if (!PawnFamilyPresent()) { g_BubShownValid = false; g_ChipCount = 0; return; }
        PawnLayout L = ComputePawnLayoutFamily(winW, winH, ui == UI_GRAPHICS ? 1 : 0);
        PawnDrawFigure(L);
        // the show-home boundary (fix round 2): a show carried
        // to the wrong page by a hop no tick has seen yet draws
        // no bubble and no chips here - the figure stands, the
        // show waits for its page (or for the tick that
        // suspends it). A Stage 3 reaction off its home page
        // (§9.6 rule 1) gets the same treatment: no bubble drawn
        // here, and the draw itself clears the shown state so no
        // stale geometry can be clicked - the tick discards it.
        bool showHere = (g_XRoadShow != XSHOW_NONE) ? PawnCrossroadsAtHome()
                      : (PawnGuideShowAtHome() && (!g_FamReact.active || g_FamReact.homePage == ui)); // §8.9 precedence: while a crossroads presentation owns the stage, ITS home predicate ALONE decides showHere - never OR-ed with the guide's (whose no-show default is true and would leak the bubble to the wrong page)
        bool chipsStep = PawnChipsVisible() && showHere; // the offer's Now/Later chips, when the offer is the show - and this page is its home
        if ((g_Dlg.active && showHere) || chipsStep) PawnDrawBubble(L, chipsStep);
        else { g_BubShownValid = false; g_ChipCount = 0; }
        return;
    }
    if (ui != UI_MENU || menuPage != MenuPage::Main) return;
    PawnLayout L = ComputePawnLayout(winW, winH);
    {   // print-only measured geometry, once per window size (the
        // suite asserts the overlaps against the real shell layout)
        static int doneW = -1, doneH = -1;
        if (doneW != winW || doneH != winH) {
            doneW = winW; doneH = winH;
            printf("[pawn-layout] %dx%d cell [%.0f,%.0f]-[%.0f,%.0f] bubble max [%.0f,%.0f]-[%.0f,%.0f] text width %.0f\n",
                   winW, winH, L.cellX0, L.cellY0, L.cellX1, L.cellY1, L.bubX0, L.bubY0, L.bubX1, L.bubY1, L.bubTextW);
            fflush(stdout);
        }
    }
    if (!PawnPresent()) { g_BubShownValid = false; g_ChipCount = 0; return; }
    // the start marker (owner's addition, 2 Dec): while the
    // tour's first beat is owed, the New Game row wears a gold
    // ring - he points at the button without ever touching it,
    // and the choice stays entirely the player's. The pulse is
    // UI motion, so it freezes with animations off
    if (PawnTourStateOn() && PawnBeatCursor() == 0) {
        float bx0, by0, bx1, by1;
        if (MainMenuNewGameBand(bx0, by0, bx1, by1)) {
            int now = glutGet(GLUT_ELAPSED_TIME);
            float pulse = settings.uianim ? 0.70f + 0.30f * (0.5f + 0.5f * sinf(now * 0.005f)) : 1.0f;
            // §5.2 Use 2: the ring takes the anchor mechanism's
            // three concentric passes (outsets 3s / 4.2s / 5.4s,
            // radius 8s) and its alpha rule - 1.0 while
            // tut_start_game is the active dialogue (the shipped
            // 0.90 factor is gone), the pulse otherwise, steady
            // 1.0 with animations off. Conditions otherwise unchanged.
            float alpha = (g_Dlg.active && g_Dlg.line && strcmp(g_Dlg.line->id, "tut_start_game") == 0) ? 1.0f : pulse;
            static const float kOutsets[3] = { 3.0f, 4.2f, 5.4f };
            // Wave 2 (W-G): the ring draws inside the standard
            // 2D overlay, with the bubble's attribute discipline.
            // It was the one draw in this pass with no transform
            // of its own: on every entry path it inherited the 3D
            // scene's projection and viewport, and its
            // pixel-space vertices were clipped to nothing - the
            // ring never rendered in any shipped version. The
            // gate, the band, the passes, the outsets, the colour
            // and the alpha are exactly as they were; only the
            // transform context is new.
            GLint entryMode = GL_MODELVIEW;
            glGetIntegerv(GL_MATRIX_MODE, &entryMode);
            glPushAttrib(GL_COLOR_BUFFER_BIT | GL_ENABLE_BIT | GL_CURRENT_BIT | GL_VIEWPORT_BIT |
                         GL_SCISSOR_BIT | GL_TEXTURE_BIT | GL_DEPTH_BUFFER_BIT | GL_LIGHTING_BIT);
            BeginOverlay();
            for (int p = 0; p < 3; p++) {
                float o = kOutsets[p] * L.s;
                PawnRoundBorder(bx0 - o, by0 - o, bx1 + o, by1 + o, 8.0f * L.s, 0.85f, 0.68f, 0.35f, alpha);
            }
            // §11: the drawn ring record, written by the draw itself
            g_RingShown.valid = true; g_RingShown.page = UI_MENU; g_RingShown.row = -1;
            g_RingShown.x0 = bx0; g_RingShown.y0 = by0; g_RingShown.x1 = bx1; g_RingShown.y1 = by1;
            EndOverlay();
            glMatrixMode((GLenum)entryMode);
            glPopAttrib();
        }
    }
    PawnDrawFigure(L);
    bool chipsStep = PawnChipsVisible();
    if (g_Dlg.active || chipsStep) PawnDrawBubble(L, chipsStep);
    else { g_BubShownValid = false; g_ChipCount = 0; }
}

// ----------------------------- his hit regions -----------------------------
// The bubble and the pawn only (plus the onboarding chips, which
// live inside the bubble). Menu targets are never inside them -
// the layout keeps the regions disjoint, so testing him first
// cannot shadow a menu control.
bool PawnClickAt(float mx, float gy) {
    if (ui == UI_GAME) {
        // his game-page regions during the tour: the bubble and
        // the pawn's cell, in the raised layout the draw pass
        // used (the hit test consumes exactly what was drawn).
        // The two-click rule works here; pokes do not - in game
        // he is working, not performing
        if (!PawnTourGate()) return false;
        int now = glutGet(GLUT_ELAPSED_TIME);
        PawnNoteInput(now);
        PawnLayout L = ComputePawnLayoutGame(winW, winH);
        bool onBubble = g_BubShownValid && mx >= g_BubShown[0] && mx <= g_BubShown[2] && gy >= g_BubShown[1] && gy <= g_BubShown[3];
        bool onPawn = mx >= L.cellX0 && mx <= L.cellX1 && gy >= L.cellY0 && gy <= L.cellY1;
        if (!onBubble && !onPawn) return false;
        if (g_Dlg.active) {
            if (!g_Dlg.complete) PawnCompleteLine(now);
            else if (g_TourShow == TSHOW_BEAT && g_TourShowId && g_Dlg.line && strcmp(g_Dlg.line->id, g_TourShowId) == 0
                     && PawnBeatCursor() == g_TourShowBeat && PawnTourNudgeFor(g_TourShowBeat)) {
                // an instruction whose action is still owed is
                // never click-dismissed (owner's playtest
                // ruling, 2 Dec - a click before acting used to
                // lose the instruction for good): the poke earns
                // the nudge instead - he comments, repeats the
                // key, and the instruction returns after it
                g_TourNudgeId = PawnTourNudgeFor(g_TourShowBeat);
                PawnDismissLine(now);
            }
            else PawnDismissLine(now);
        }
        return true; // his region: consumed either way, so a click on him never falls through to the board
    }
    if (ui == UI_SETTINGS || ui == UI_GRAPHICS) {
        // his family-page regions (Phase 3): the bubble and the
        // pawn's cell, in the family layout the draw pass used.
        // ui.cpp's mouse paths consult him BEFORE row
        // hit-testing, so a click on him never reaches a row.
        // Dismissal only - no pokes here; on these pages he is
        // working, not performing
        if (!PawnFamilyPresent()) return false;
        int nowF = glutGet(GLUT_ELAPSED_TIME);
        PawnNoteInput(nowF);
        // the show-home boundary (fix round 2): the chips and
        // the bubble a previous page drew may still be standing
        // in g_Chips/g_BubShown - stale geometry from the show's
        // home page. While this page is not the show's home,
        // none of it answers: no chip transaction, no completing
        // or dismissing his line. His cell on THIS page is still
        // his region (consumed below), it just cannot reach the
        // show from here. A Stage 3 reaction off its home page
        // (§9.6 rule 1) is bounded identically: not completable
        // or dismissible from the wrong page, ever.
        bool showHere = (g_XRoadShow != XSHOW_NONE) ? PawnCrossroadsAtHome()
                      : (PawnGuideShowAtHome() && (!g_FamReact.active || g_FamReact.homePage == ui)); // §8.9 precedence, as in the draw pass: the crossroads home predicate alone while its presentation owns the stage
        // the offer's chips first (they live inside the bubble):
        // an answer is a transaction, not a dismissal
        if (showHere) {
            for (int i = 0; i < g_ChipCount; i++) {
                if (mx >= g_Chips[i].x0 && mx <= g_Chips[i].x1 && gy >= g_Chips[i].y0 && gy <= g_Chips[i].y1) {
                    if (g_Chips[i].enabled) {
                        if (g_Chips[i].id == 6) PawnAnswerGuideOffer(true, nowF);
                        else if (g_Chips[i].id == 7) PawnAnswerGuideOffer(false, nowF);
                        else if (g_Chips[i].id == 8) PawnAnswerCrossroads(false, nowF); // §8.9: the crossroads pair dispatches the same way, behind showHere
                        else if (g_Chips[i].id == 9) PawnAnswerCrossroads(true, nowF);
                    }
                    return true; // his chip: consumed either way
                }
            }
        }
        PawnLayout LF = ComputePawnLayoutFamily(winW, winH, ui == UI_GRAPHICS ? 1 : 0);
        bool onBubbleF = showHere && g_BubShownValid && mx >= g_BubShown[0] && mx <= g_BubShown[2] && gy >= g_BubShown[1] && gy <= g_BubShown[3];
        bool onPawnF = mx >= LF.cellX0 && mx <= LF.cellX1 && gy >= LF.cellY0 && gy <= LF.cellY1;
        if (!onBubbleF && !onPawnF) return false;
        if (showHere && g_Dlg.active) {
            PawnArmLangDwell(nowF); // a completed sample's pause stands armed before any click branch reads the deadline
            if (!g_Dlg.complete) PawnCompleteLine(nowF);
            else if (g_GuideRtS.show == GSHOW_LANG_SAMPLE && g_LastTickMs < g_GuideRtS.langDwellUntilMs) { // the deadline and the ticks share one monotonic clock - the deadline may have been written from a completing click's nowF or from a tick's nowMs - and comparing it against the last tick can only hold the sample a little longer, never release it early
                // Step 3B: the sample's reading pause (the fused
                // pair's unfit wait is the model): the finished
                // sample is NOT dismissed or consumed by a click
                // on the bubble or on him while the pause runs -
                // the player is reading a new language, and the
                // pause is the point. The click is still his
                // region's: consumed, and nothing else happens.
            }
            else if (g_GuideRtG.show == GSHOW_CHAPTER && g_GuideRtG.showStop == PAWN_STOP_G_ACCIDENT
                     && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_ACCIDENT) && (g_Pawn.guidegfx & PAWN_GUIDE_FLAG_OWED)
                     && !PawnFamilyPresentationFits(UI_GRAPHICS, "guide_potato_chapter", PCHIPS_NONE)) {
                // Wave 2 (§9.1.2): the fused pair's unfit wait is
                // click-proof - while the potato line is owed but
                // cannot fit, the finished instruction is NOT
                // dismissed or consumed by a click on the bubble
                // or on him (this family's generic seam would
                // otherwise eat the instruction and strand the
                // joke behind a dismissal that reads as though
                // the pair had completed). The click is still his
                // region's: consumed, and nothing else happens.
                // A resize to a fitting layout fires the fused
                // presentation with no further click (§9.1).
            }
            else PawnDismissLine(nowF);
        }
        return true; // his region: consumed either way
    }
    if (ui != UI_MENU || menuPage != MenuPage::Main) return false;
    if (!PawnPresent()) return false;
    int now = glutGet(GLUT_ELAPSED_TIME);
    PawnNoteInput(now);
    for (int i = 0; i < g_ChipCount; i++) {
        if (mx >= g_Chips[i].x0 && mx <= g_Chips[i].x1 && gy >= g_Chips[i].y0 && gy <= g_Chips[i].y1) {
            if (g_Chips[i].enabled) {
                if (g_Chips[i].id == 0) PawnAnswerLanguage(0, now);
                else if (g_Chips[i].id == 1) PawnAnswerLanguage(1, now);
                else if (g_Chips[i].id == 2) PawnAnswerOptIn(true, now);
                else if (g_Chips[i].id == 3) PawnAnswerOptIn(false, now);
                else if (g_Chips[i].id == 4) PawnAnswerDefer(true, now);
                else if (g_Chips[i].id == 5) PawnAnswerDefer(false, now);
            }
            return true; // even the greyed chip is his region - the click is his, it just does nothing
        }
    }
    PawnLayout L = ComputePawnLayout(winW, winH);
    bool onBubble = g_BubShownValid && mx >= g_BubShown[0] && mx <= g_BubShown[2] && gy >= g_BubShown[1] && gy <= g_BubShown[3];
    bool onPawn = mx >= L.cellX0 && mx <= L.cellX1 && gy >= L.cellY0 && gy <= L.cellY1;
    if (!onBubble && !onPawn) return false;
    if (g_Dlg.active) {
        if (!g_Dlg.complete) PawnCompleteLine(now);
        else PawnDismissLine(now);
        return true;
    }
    if (onPawn && g_Flow == FLOW_NONE && g_Pawn.consent == 1) {
        if (now - g_LastPokeMs >= PAWN_POKE_COOLDOWN_MS) {
            static const char* const pokeIds[3] = { "poke_1", "poke_2", "poke_3" };
            g_LastEventSource = PAWN_SRC_PLAYER;
            if (PawnSpeak(pokeIds[g_PokeIdx % 3], PRIO_POKE, now)) {
                g_PokeIdx++;
                g_LastPokeMs = now;
                g_LastReactionMs[TRIG_POKE] = now;
            }
        }
        return true;
    }
    return true; // his region (the pawn during onboarding, the waiting bubble): consumed, no action
}
