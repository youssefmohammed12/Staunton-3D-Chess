// Staunton - arabic_pipeline.h: the Pawn's Arabic text pipeline
// (Arabic chapter, Step 2). Logical-order UTF-8 in, visual-order
// UTF-8 out: the joining-table shaper substitutes presentation
// forms in logical order, then SheenBidi (vendored, Apache-2.0,
// sheenbidi/) applies UAX #9 reordering, with the L4 mirroring of
// bracket pairs in odd-level runs applied as runs are emitted.
// The translation table always stores logical-order text; shaped
// strings exist only as this function's return value.
// Verified against the independently-fixed golden corpus in the
// Step 0b trial (19/19 functional, 164/164 joining sweep) - the
// same cases run in the pawn suite.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
extern "C" {
#include <SheenBidi/SheenBidi.h>
}

using std::string;
using std::vector;

// Arabic joining table for the fallback shaper. Generated from
// arabic_reshaper letter data; every entry machine-verified against
// unicodedata decompositions (see corpus/gen_table.py). Isolated
// positions emit the BASE codepoint in the shaper (Cairo omits some
// isolated Forms-B glyphs); isoForm is kept here for reference.
struct ArLetter { uint32_t base; uint32_t isoForm; uint32_t finForm; uint32_t iniForm; uint32_t medForm; uint8_t jtype; }; // jtype: 0=non-joining 1=right 2=dual
static const ArLetter kArLetters[] = {
    { 0x0621, 0xFE80, 0x0000, 0x0000, 0x0000, 0 },
    { 0x0622, 0xFE81, 0xFE82, 0x0000, 0x0000, 1 },
    { 0x0623, 0xFE83, 0xFE84, 0x0000, 0x0000, 1 },
    { 0x0624, 0xFE85, 0xFE86, 0x0000, 0x0000, 1 },
    { 0x0625, 0xFE87, 0xFE88, 0x0000, 0x0000, 1 },
    { 0x0626, 0xFE89, 0xFE8A, 0xFE8B, 0xFE8C, 2 },
    { 0x0627, 0xFE8D, 0xFE8E, 0x0000, 0x0000, 1 },
    { 0x0628, 0xFE8F, 0xFE90, 0xFE91, 0xFE92, 2 },
    { 0x0629, 0xFE93, 0xFE94, 0x0000, 0x0000, 1 },
    { 0x062A, 0xFE95, 0xFE96, 0xFE97, 0xFE98, 2 },
    { 0x062B, 0xFE99, 0xFE9A, 0xFE9B, 0xFE9C, 2 },
    { 0x062C, 0xFE9D, 0xFE9E, 0xFE9F, 0xFEA0, 2 },
    { 0x062D, 0xFEA1, 0xFEA2, 0xFEA3, 0xFEA4, 2 },
    { 0x062E, 0xFEA5, 0xFEA6, 0xFEA7, 0xFEA8, 2 },
    { 0x062F, 0xFEA9, 0xFEAA, 0x0000, 0x0000, 1 },
    { 0x0630, 0xFEAB, 0xFEAC, 0x0000, 0x0000, 1 },
    { 0x0631, 0xFEAD, 0xFEAE, 0x0000, 0x0000, 1 },
    { 0x0632, 0xFEAF, 0xFEB0, 0x0000, 0x0000, 1 },
    { 0x0633, 0xFEB1, 0xFEB2, 0xFEB3, 0xFEB4, 2 },
    { 0x0634, 0xFEB5, 0xFEB6, 0xFEB7, 0xFEB8, 2 },
    { 0x0635, 0xFEB9, 0xFEBA, 0xFEBB, 0xFEBC, 2 },
    { 0x0636, 0xFEBD, 0xFEBE, 0xFEBF, 0xFEC0, 2 },
    { 0x0637, 0xFEC1, 0xFEC2, 0xFEC3, 0xFEC4, 2 },
    { 0x0638, 0xFEC5, 0xFEC6, 0xFEC7, 0xFEC8, 2 },
    { 0x0639, 0xFEC9, 0xFECA, 0xFECB, 0xFECC, 2 },
    { 0x063A, 0xFECD, 0xFECE, 0xFECF, 0xFED0, 2 },
    { 0x0640, 0x0640, 0x0640, 0x0640, 0x0640, 2 },
    { 0x0641, 0xFED1, 0xFED2, 0xFED3, 0xFED4, 2 },
    { 0x0642, 0xFED5, 0xFED6, 0xFED7, 0xFED8, 2 },
    { 0x0643, 0xFED9, 0xFEDA, 0xFEDB, 0xFEDC, 2 },
    { 0x0644, 0xFEDD, 0xFEDE, 0xFEDF, 0xFEE0, 2 },
    { 0x0645, 0xFEE1, 0xFEE2, 0xFEE3, 0xFEE4, 2 },
    { 0x0646, 0xFEE5, 0xFEE6, 0xFEE7, 0xFEE8, 2 },
    { 0x0647, 0xFEE9, 0xFEEA, 0xFEEB, 0xFEEC, 2 },
    { 0x0648, 0xFEED, 0xFEEE, 0x0000, 0x0000, 1 },
    { 0x0649, 0xFEEF, 0xFEF0, 0xFBE8, 0xFBE9, 2 },
    { 0x064A, 0xFEF1, 0xFEF2, 0xFEF3, 0xFEF4, 2 },
    { 0x0671, 0xFB50, 0xFB51, 0x0000, 0x0000, 1 },
};
// lam-alef ligatures: { alef, isolatedForm, finalForm }
static const uint32_t kLamAlef[][3] = {
    { 0x0622, 0xFEF5, 0xFEF6 },
    { 0x0623, 0xFEF7, 0xFEF8 },
    { 0x0625, 0xFEF9, 0xFEFA },
    { 0x0627, 0xFEFB, 0xFEFC },
};

static inline const ArLetter* ArFind(uint32_t cp) {
    for (const ArLetter& L : kArLetters) if (L.base == cp) return &L;
    return nullptr;
}
static inline bool ArIsMark(uint32_t cp) { // transparent for joining
    return (cp >= 0x064B && cp <= 0x0652) || cp == 0x0670 || cp == 0x0654 || cp == 0x0655;
}
static inline bool ArJoinsBack(uint32_t cp) { // this char connects to its predecessor
    if (cp == 0x0640) return true;
    const ArLetter* L = ArFind(cp);
    return L && L->jtype != 0;
}
static inline bool ArJoinsFwd(uint32_t cp) { // this char connects to its successor
    if (cp == 0x0640) return true;
    const ArLetter* L = ArFind(cp);
    return L && L->jtype == 2;
}

static inline std::vector<uint32_t> ArabicShape(const std::vector<uint32_t>& in) {
    int n = (int)in.size();
    std::vector<uint32_t> out = in;
    std::vector<char> consumed(n, 0); // alefs absorbed into a lam-alef ligature
    auto prevJoin = [&](int i) { // previous char that counts for joining (skip marks only;
        // an absorbed alef still counts: the ligature, like its alef, does NOT
        // join forward, so the letter after a lam-alef starts fresh)
        for (int j = i - 1; j >= 0; j--) if (!ArIsMark(in[j])) return j;
        return -1;
    };
    auto nextSolid = [&](int i) { for (int j = i + 1; j < n; j++) if (!ArIsMark(in[j])) return j; return -1; };
    for (int i = 0; i < n; i++) {
        uint32_t cp = in[i];
        if (ArIsMark(cp) || consumed[i]) continue;
        // lam-alef composition: lam + (marks)* + alef-variant.
        if (cp == 0x0644) {
            int j = nextSolid(i);
            if (j > i && (in[j] == 0x0627 || in[j] == 0x0623 || in[j] == 0x0625 || in[j] == 0x0622)) {
                int p = prevJoin(i);
                bool joined = p >= 0 && ArJoinsFwd(in[p]) && ArJoinsBack(cp);
                for (int k = 0; k < 4; k++) if (kLamAlef[k][0] == in[j]) {
                    out[i] = joined ? kLamAlef[k][2] : kLamAlef[k][1];
                    break;
                }
                consumed[j] = 1;
                out[j] = 0; // tombstone, removed below
                continue;
            }
        }
        const ArLetter* L = ArFind(cp);
        if (!L) continue;
        int p = prevJoin(i), q = nextSolid(i);
        bool jb = p >= 0 && ArJoinsFwd(in[p]) && ArJoinsBack(cp);
        bool jf = q >= 0 && ArJoinsFwd(cp) && ArJoinsBack(in[q]);
        if (jb && jf) out[i] = L->medForm ? L->medForm : cp;
        else if (jb)  out[i] = L->finForm ? L->finForm : cp;
        else if (jf)  out[i] = L->iniForm ? L->iniForm : cp;
        else          out[i] = cp; // isolated: base codepoint by the production rule
    }
    std::vector<uint32_t> res;
    for (uint32_t cp : out) if (cp != 0) res.push_back(cp);
    return res;
}

// Decode one UTF-8 string through the game's one iterator
// (ui_text's NextChar), so the pipeline reads exactly what the
// renderer reads.
static inline vector<uint32_t> PawnDecodeUtf8(const string& s) {
    vector<uint32_t> out;
    const char* p = s.c_str();
    const char* end = p + s.size();
    while (p < end && *p) out.push_back((uint32_t)NextChar(p));
    return out;
}

static inline void PawnEncodeUtf8(vector<uint32_t> cps, string& out) {
    for (uint32_t cp : cps) {
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
        else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    }
}

// The pipeline: logical Arabic (possibly with embedded Latin,
// digits and punctuation) -> the visual-order string the renderer
// draws left-to-right. Non-Arabic input passes through SheenBidi
// unchanged in practice (a pure-LTR line is its own visual order).
static string PawnShapeVisual(const string& logical) {
    vector<uint32_t> shaped = ArabicShape(PawnDecodeUtf8(logical));
    if (shaped.empty()) return string();
    SBCodepointSequence seq = { SBStringEncodingUTF32, (void*)shaped.data(), shaped.size() };
    SBAlgorithmRef algo = SBAlgorithmCreate(&seq);
    SBParagraphRef para = SBAlgorithmCreateParagraph(algo, 0, shaped.size(), SBLevelDefaultLTR);
    SBLineRef line = SBParagraphCreateLine(para, 0, shaped.size());
    const SBRun* runs = SBLineGetRunsPtr(line);
    SBUInteger count = SBLineGetRunCount(line);
    vector<uint32_t> visual;
    for (SBUInteger r = 0; r < count; r++) {
        const uint32_t* seg = shaped.data() + runs[r].offset;
        bool odd = (runs[r].level % 2 == 1);
        auto emit = [&](uint32_t cp) {
            if (odd) switch (cp) { // UAX #9 L4 mirroring
                case 0x28: cp = 0x29; break; case 0x29: cp = 0x28; break;
                case 0x5B: cp = 0x5D; break; case 0x5D: cp = 0x5B; break;
                case 0x7B: cp = 0x7D; break; case 0x7D: cp = 0x7B; break;
                case 0x3C: cp = 0x3E; break; case 0x3E: cp = 0x3C; break;
            }
            visual.push_back(cp);
        };
        if (odd) for (SBUInteger k = runs[r].length; k-- > 0;) emit(seg[k]);
        else for (SBUInteger k = 0; k < runs[r].length; k++) emit(seg[k]);
    }
    SBLineRelease(line); SBParagraphRelease(para); SBAlgorithmRelease(algo);
    string out;
    PawnEncodeUtf8(visual, out);
    return out;
}
