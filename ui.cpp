// Staunton - ui.cpp
#include "Staunton.h"
#include "online_game.h"
#include "online_crypto.h" // CryptoBurn for UI secret wipes
#include "online_proto.h"
#include <cctype> // tolower for RecommendTier's renderer-string matching

// ----------------------------- HUD -----------------------------
void Text(float x, float y, const string& s, void* font, float r, float g, float b) {
    glColor3f(r, g, b);
    glRasterPos2f(x, y);
    for (size_t i = 0; i < s.size(); i++) glutBitmapCharacter(font, s[i]);
}

int TextWidth(const string& s, void* font) {
    int w = 0;
    for (size_t i = 0; i < s.size(); i++) w += glutBitmapWidth(font, s[i]);
    return w;
}

void TextCentered(float cx, float y, const string& s, void* font, float r, float g, float b) {
    Text(cx - TextWidth(s, font) / 2.0f, y, s, font, r, g, b);
}

string ClockText(float seconds) {
    if (seconds < 0) seconds = 0;
    int t = (int)seconds;
    string s = to_string(t / 60) + ":";
    if (t % 60 < 10) s += "0";
    s += to_string(t % 60);
    return s;
}

// ---------------- the HUD ----------------
// Content is gathered by DrawHUD first; ComputeHUDLayout only
// measures (through UITextWidthAtSize, at the layout's own
// height) and computes geometry - no GL, no glutGet, no state.
// Text sizes are NOMINAL reference sizes; the text module
// scales them by window height itself. Geometry scales by
// s = UiLayoutScale(), unclamped, as the menu shell does.
const float kSidePlateRefW = 252.0f; // reference width; the validator below proves the widest content fits it

static string RowVisual(const string& logical); // defined with the row machinery below; the HUD gather composes shaped content fields through it
static string RowVisualIn(const string& logical, int lang);
static vector<string> WrapTextLinesIn(const string& textIn, float maxW, float size, int weight, int w, int h, int lang);
static float FitTextSizeIn(const string& logical, float size, float floorSize, float maxW, int weight, int w, int h, int lang);
struct HudRowPresentation { float size; vector<string> lines; };
static HudRowPresentation HudRowPresent(const string& logical, float inner, int w, int h, int lang);
static const char* TcDisplayName(int idx); // likewise defined below
static void DrawFittedCentered(float cx, float baseline, float size, float floorSize, float maxW, float pitch, int weight, float r, float g, float b, const string& logical);
static const char* TcDisplayNameIn(int idx, int lang) {
    return TC_LIST[idx].id == TC_NO_CLOCK ? UiStringIn(UIS_VAL_NO_CLOCK, lang) : TC_LIST[idx].name;
}

struct HUDContent {
    string nameW, nameB, clockW, clockB;
    string nameWLogical, nameBLogical; // unshaped names: fitting/wrapping packs logical order (fix round C6)
    string status;             // empty = no status plate
    string evalLine, matLine, matLogical, clockThemeLine, clockThemeLogical;
    vector<string> moveRows;   // oldest first; the last is the newest displayed row
    bool expanded = false;
};

struct HUDLayout {
    float s = 1;
    float plateH = 0, marginX = 0, topMargin = 0;
    float wX0 = 0, wW = 0, bX0 = 0, bW = 0, plateTop = 0, nameBase = 0, clockBase = 0;
    float statusW = 0, statusBot = 0, statusBase = 0;
    float sideX0 = 0, sideX1 = 0, sideTop = 0, sideBot = 0, sideInnerW = 0;
    float firstRowBase = 0, rowPitch = 0;
    float collapsedH = 0;
};


// Batch 3A fix round (C6): the clock-plate name presentation.
// Size comes from the shared FitTextSizeIn with an 11px readable
// floor - never below it. If the name still cannot fit one line
// at the floor (or avail is zero/negative), the defined fallback
// wraps it complete at the floor: two lines inside the plate
// when avail allows, otherwise a plate-backed block below the
// clock plate at a clamped span. Never shrunk, never truncated,
// never overflowing its span.
struct HudNamePresentation {
    float size = 13.0f;
    vector<string> lines; // shaped, ready to draw
    float spanW = 0;      // width the lines are contained in
    bool fallback = false; // plate-backed block below the plate
};
static HudNamePresentation HudNamePresent(const string& logical, float avail, int w, int h, int lang) {
    HudNamePresentation P;
    float s = UiLayoutScaleFor(w, h);
    if (avail > 0) {
        P.size = FitTextSizeIn(logical, 13.0f, 11.0f, avail, 0, w, h, lang);
        if (UITextWidthAtSize(RowVisualIn(logical, lang).c_str(), P.size, 0, w, h) <= avail + 0.6f) {
            P.lines.push_back(RowVisualIn(logical, lang));
            P.spanW = avail;
            return P;
        }
        if (avail >= 72.0f * s) { // wrap inside the plate span, two lines max
            P.size = 11.0f;
            P.lines = WrapTextLinesIn(logical, avail, P.size, 0, w, h, lang);
            if (P.lines.size() <= 2) { P.spanW = avail; return P; }
            // >2 lines: the clock plate cannot hold it - take the
            // real fallback below, wrapped against its inner width
            // (span - 16s), not the plate avail (fix round 2 C6).
        }
    }
    // fallback: plate-backed complete block, span clamped to window
    P.fallback = true;
    P.size = 11.0f;
    float span = 220.0f * s;
    float maxSpan = (float)w - 20.0f * s;
    if (span > maxSpan) span = maxSpan;
    if (span < 40.0f) span = 40.0f;
    P.spanW = span;
    P.lines = WrapTextLinesIn(logical, span - 16.0f * s, P.size, 0, w, h, lang);
    return P;
}
static float HUDClockPlateW(const string& name, const string& clk, int w, int h, float s) {
    float need = UITextWidthAtSize(name.c_str(), 13, 0, w, h) + 18 * s
               + UITextWidthAtSize(clk.c_str(), 21, 1, w, h) + 28 * s;
    float minW = 176 * s;
    return need > minW ? need : minW;
}

static HUDLayout ComputeHUDLayout(int w, int h, const HUDContent& c, int lang) {
    HUDLayout L;
    float s = UiLayoutScaleFor(w, h);
    L.s = s;
    L.plateH = 38 * s; L.marginX = 10 * s; L.topMargin = 12 * s;
    L.plateTop = h - L.topMargin;
    L.nameBase = L.plateTop - L.plateH + 15 * s;
    L.clockBase = L.nameBase;
    L.wW = HUDClockPlateW(c.nameW, c.clockW, w, h, s);
    L.bW = HUDClockPlateW(c.nameB, c.clockB, w, h, s);
    // C6: plates never collide - each caps at half the window
    // (name text auto-fits inside its plate at draw time).
    float plateCap = w / 2.0f - L.marginX - 4 * s;
    if (plateCap > 0) { if (L.wW > plateCap) L.wW = plateCap; if (L.bW > plateCap) L.bW = plateCap; }
    L.wX0 = L.marginX;
    L.bX0 = w - L.marginX - L.bW;
    // status plate: bottom edge 26 ref, height 32 ref, baseline +11
    L.statusBot = 26 * s;
    L.statusBase = L.statusBot + 11 * s;
    L.statusW = c.status.empty() ? 0 : UITextWidthAtSize(c.status.c_str(), 16, 0, w, h) + 32 * s;
    // side plate
    L.sideTop = h - 62 * s;
    L.sideX1 = w - 10 * s;
    L.sideX0 = L.sideX1 - kSidePlateRefW * s;
    L.sideInnerW = kSidePlateRefW * s - 28 * s;
    L.rowPitch = 18 * s;
    L.firstRowBase = L.sideTop - 24 * s;
    L.collapsedH = (c.matLine.empty() ? 34 : 52) * s;
    if (!c.matLogical.empty())
        L.collapsedH += (float)((int)HudRowPresent(c.matLogical, L.sideInnerW, w, h, lang).lines.size() - 1) * L.rowPitch;
    float height;
    if (!c.expanded) height = L.collapsedH;
    else {
        int rows = 1 + (c.matLine.empty() ? 0 : 1) + 1 + (int)c.moveRows.size();
        // wrapped side rows (clock/theme, material) add lines
        if (!c.clockThemeLogical.empty())
            rows += (int)HudRowPresent(c.clockThemeLogical, L.sideInnerW, w, h, lang).lines.size() - 1;
        if (!c.matLogical.empty())
            rows += (int)HudRowPresent(c.matLogical, L.sideInnerW, w, h, lang).lines.size() - 1;
        height = (16 + 20) * s + rows * L.rowPitch + (c.moveRows.empty() ? 0 : 8 * s);
    }
    L.sideBot = L.sideTop - height;
    if (L.sideBot < 8 * s) L.sideBot = 8 * s;
    return L;
}

// Print-only, like the shell validator. It builds worst-case
// HUDContent and calls the REAL ComputeHUDLayout, then asserts
// against the returned geometry - so the test proves the layout
// function itself, not a re-derivation of its formulas. Content
// widths are measured through UITextWidthAtSize and compared
// with the layout's own inner width. Never fatal.
static void ValidateHUDLayout() {
    // Batch 3A: cache identity = language + dimensions + scale;
    // a language switch at the same size revalidates.
    static int seenLang = -1, seenW = 0, seenH = 0; static float seenScale = -1;
    int lang = UiCommittedLang(); float sc = UiLayoutScale();
    if (seenLang == lang && seenW == winW && seenH == winH && seenScale == sc) return;
    seenLang = lang; seenW = winW; seenH = winH; seenScale = sc;
  for (int vlang = 0; vlang < 2; vlang++) {
    const int sizes[5][2] = {{700, 700}, {1280, 720}, {1536, 864}, {640, 480}, {640, 1000}}; // 3B-scale: floor + tall/narrow
    for (int i = 0; i < 5; i++) {
        int w = sizes[i][0], h = sizes[i][1];
        float s = UiLayoutScaleFor(w, h);
        char why[220] = "";
        // worst-case content: longest names, the longest clocks
        // the 15+10 control can show (15:00 at start, 15:10
        // after an increment), the widest material line, the
        // promotion status, and a full panel of long SAN rows
        HUDContent c;
        // worst-case peer names: 24 scalars (the accepted cap) -
        // wide Latin, Arabic, and 4-byte emoji, both plates
        static const char* worstNames[3] = {"WWWWWWWWWWWWWWWWWWWWWWWW",
            "\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4\xd8\xb4",
            "\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80\xf0\x9f\x98\x80"};
        c.nameW = RowVisualIn(worstNames[i % 3], vlang); c.nameB = RowVisualIn(worstNames[(i + 1) % 3], vlang);
        c.clockW = "15:10"; c.clockB = "15:00";
        c.status = RowVisualIn(UiStringIn(UIS_HUD_PROMO, vlang), vlang);
        { char eb[64]; if (vlang==1) snprintf(eb, sizeof(eb), UiStringIn(UIS_FMT_HUD_EVAL, 1), 12.3); else snprintf(eb, sizeof(eb), "Eval  %+.1f", 12.3); c.evalLine = RowVisualIn(eb, vlang); }
        { char mb[128]; if (vlang==1) snprintf(mb, sizeof(mb), UiStringIn(UIS_FMT_HUD_MATERIAL, 1), 40.0); else snprintf(mb, sizeof(mb), "Material  %s %+.1f", "White", 40.0); c.matLogical = mb; c.matLine = RowVisualIn(mb, vlang); }
        { char cb[192]; snprintf(cb, sizeof(cb), UiStringIn(UIS_FMT_HUD_CLOCK_THEME, vlang), TcDisplayNameIn(0, vlang), THEMES[0].name); c.clockThemeLogical = cb; c.clockThemeLine = RowVisualIn(cb, vlang); }
        const char* stress[2] = {"128. exd8=Q#    Qhxd5+", "88. Nbxd5+    exd8=Q#"};
        for (int r = 0; r < 8; r++) c.moveRows.push_back(stress[r % 2]);
        c.expanded = true;
        HUDLayout L = ComputeHUDLayout(w, h, c, vlang);
        // clock plates: on-screen and not colliding
        if (!why[0] && (L.wX0 < 0 || L.bX0 + L.bW > w || L.wX0 + L.wW > L.bX0))
            snprintf(why, sizeof(why), "clock plates collide or off-screen (W %.0f..%.0f, B %.0f..%.0f)", L.wX0, L.wX0 + L.wW, L.bX0, L.bX0 + L.bW);
        // the --:-- clock (no-clock games) fits the same plates
        if (!why[0]) {
            HUDContent c2 = c; c2.clockW = "--:--"; c2.clockB = "--:--";
            HUDLayout L2 = ComputeHUDLayout(w, h, c2, vlang);
            if (L2.wX0 + L2.wW > L2.bX0) snprintf(why, sizeof(why), "clock plates collide on --:--");
        }
        // status plate fits the window
        if (!why[0] && L.statusW > w)
            snprintf(why, sizeof(why), "status plate %.0f wider than the window", L.statusW);
        // the full panel's natural bottom clears the clamp floor
        if (!why[0] && L.sideBot <= 8 * s + 1)
            snprintf(why, sizeof(why), "expanded panel hits the bottom clamp");
        // side rows fit the layout's inner width
        float inner = L.sideInnerW;
        for (int tc = 0; tc < 6 && !why[0]; tc++)
            for (int th = 0; th < 4 && !why[0]; th++) {
                char cb[192]; snprintf(cb, sizeof(cb), UiStringIn(UIS_FMT_HUD_CLOCK_THEME, vlang), TcDisplayNameIn(tc, vlang), THEMES[th].name);
                HudRowPresentation RP = HudRowPresent(cb, inner, w, h, vlang);
                if (RP.size < 11.0f || RP.lines.empty() || RP.lines.size() > 2) snprintf(why, sizeof(why), "Clock/Theme row lang %d tc %d th %d presentation invalid", vlang, tc, th);
                for (auto& ln : RP.lines) if (UITextWidthAtSize(ln.c_str(), RP.size, 0, w, h) > inner + 0.6f)
                    snprintf(why, sizeof(why), "Clock/Theme row lang %d tc %d th %d line exceeds inner", vlang, tc, th);
            }
        const char* rows[2] = {"128. exd8=Q#    Qhxd5+", "88. Nbxd5+    exd8=Q#"};
        for (int r = 0; r < 2 && !why[0]; r++) {
            float rw = UITextWidthAtSize(rows[r], FitTextSizeIn(rows[r], 14.0f, 9.0f, inner, 0, w, h, vlang), 0, w, h);
            if (rw > inner) snprintf(why, sizeof(why), "side row '%s' %.0f > inner %.0f", rows[r], rw, inner);
        }
        if (!why[0]) { HudRowPresentation RP = HudRowPresent(c.clockThemeLogical, inner, w, h, vlang);
            for (auto& ln : RP.lines) if (UITextWidthAtSize(ln.c_str(), RP.size, 0, w, h) > inner + 0.6f)
                snprintf(why, sizeof(why), "actual clock/theme line lang %d exceeds inner", vlang); }
        if (!why[0]) { HudRowPresentation RP = HudRowPresent(c.matLogical, inner, w, h, vlang);
            for (auto& ln : RP.lines) if (UITextWidthAtSize(ln.c_str(), RP.size, 0, w, h) > inner + 0.6f)
                snprintf(why, sizeof(why), "actual material line lang %d exceeds inner", vlang); }
        if (!why[0]) {
            float ew = UITextWidthAtSize(c.evalLine.c_str(), 14, 1, w, h);
            if (ew > inner - 82 * s - 8 * s) snprintf(why, sizeof(why), "Eval row lang %d %.0f reaches eval bar (inner %.0f)", vlang, ew, inner);
        }
        // C6: drawn name size floor + fallback containment, actual worst names
        if (!why[0]) {
            const string logicals[2] = {worstNames[i % 3], worstNames[(i + 1) % 3]};
            const float plateWs[2] = {L.wW, L.bW};
            const char* clks[2] = {c.clockW.c_str(), c.clockB.c_str()};
            for (int side = 0; side < 2 && !why[0]; side++) {
                float cw = UITextWidthAtSize(clks[side], 21, 1, w, h);
                float avail = plateWs[side] - 14 * s - cw - 18 * s;
                HudNamePresentation P = HudNamePresent(logicals[side], avail, w, h, vlang);
                if (P.size < 11.0f) snprintf(why, sizeof(why), "HUD name size %.1f below floor lang %d", P.size, vlang);
                if (!P.fallback && P.lines.size() > 2) snprintf(why, sizeof(why), "HUD name in-plate presentation %d lines > 2 lang %d", (int)P.lines.size(), vlang);
                float lim = P.fallback ? P.spanW - 16 * s : P.spanW;
                for (auto& ln : P.lines)
                    if (UITextWidthAtSize(ln.c_str(), P.size, 0, w, h) > lim + 0.6f)
                        snprintf(why, sizeof(why), "HUD name line exceeds span lang %d", vlang);
            }
        }
        // collapsed: Eval and Tab share one line - combined width
        if (!why[0]) {
            HUDContent cc = c; cc.expanded = false;
            HUDLayout LC = ComputeHUDLayout(w, h, cc, vlang);
            float ew = UITextWidthAtSize(cc.evalLine.c_str(), 14, 1, w, h);
            float tw = UITextWidthAtSize(RowVisualIn(UiStringIn(UIS_HUD_TAB, vlang), vlang).c_str(), 12, 0, w, h);
            if (ew + 8 * s + tw > LC.sideInnerW)
                snprintf(why, sizeof(why), "collapsed Eval+Tab %.0f + %.0f > inner %.0f", ew, tw, LC.sideInnerW);
            HudRowPresentation RP = HudRowPresent(cc.matLogical, LC.sideInnerW, w, h, vlang);
            float mw = 0; for (auto& ln : RP.lines) { float lw = UITextWidthAtSize(ln.c_str(), RP.size, 0, w, h); if (lw > mw) mw = lw; }
            if (mw > LC.sideInnerW + 0.6f)
                snprintf(why, sizeof(why), "collapsed Material row %.0f > inner %.0f", mw, LC.sideInnerW);
        }
        printf("[hud-layout] lang=%d %dx%d %s%s\n", vlang, w, h, why[0] ? "FAIL: " : "OK", why);
        fflush(stdout);
    }
  }
}

// -------------------- pass-local UI opacity --------------------
// The entrance fades share one opacity per surface, applied to
// text (through the text module's scoped multiplier, which
// multiplies the caller's alpha) and to the surfaces' own
// geometry via OpA at the fill sites (Veil, ShellPanel,
// ShellWash, the Look cards, DrawPageRow's wash, DrawMeter).
// The overlay itself animates - never the scene behind it.
// FadeScope push/restore is balanced by construction, so a fade
// cannot leak into ordinary HUD text or the frozen
// resolution-confirmation overlay (which never opens a scope).
static float g_uiOpacity = 1.0f;
static float OpA(float a) { return a * g_uiOpacity; }
struct FadeScope {
    float prevOp;
    FadeScope(float op) { prevOp = g_uiOpacity; g_uiOpacity = op; UITextSetAlphaMul(op); }
    ~FadeScope() { g_uiOpacity = prevOp; UITextSetAlphaMul(prevOp); }
};

static void UIRoundRectPath(float x0, float y0, float x1, float y1, float r, int segs = 6) {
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
    for (int c = 0; c < 4; c++) {
        for (int i = 0; i <= segs; i++) {
            float a = a0[c] + kPi2 * ((float)i / segs);
            glVertex2f(cx[c] + cosf(a) * r, cy[c] + sinf(a) * r);
        }
    }
}

static void UIRoundRectFill(float x0, float y0, float x1, float y1, float r, float cr, float cg, float cb, float ca) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(cr, cg, cb, OpA(ca));
    glBegin(GL_POLYGON);
        UIRoundRectPath(x0, y0, x1, y1, r);
    glEnd();
    glDisable(GL_BLEND);
}

static void UIRoundRectGradV(float x0, float y0, float x1, float y1, float r,
                             float tr, float tg, float tb, float ta,
                             float br, float bg, float bb, float ba) {
    float w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (r < 0.0f) r = 0.0f;
    float maxR = (w < h ? w : h) * 0.5f;
    if (r > maxR) r = maxR;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    auto emitGrad = [&](float vx, float vy) {
        float t = (vy - y0) / h;
        if (t < 0.0f) t = 0.0f; else if (t > 1.0f) t = 1.0f;
        glColor4f(br + (tr - br) * t, bg + (tg - bg) * t, bb + (tb - bb) * t, OpA(ba + (ta - ba) * t));
        glVertex2f(vx, vy);
    };
    glBegin(GL_POLYGON);
    if (r < 0.5f) {
        emitGrad(x0, y0); emitGrad(x1, y0); emitGrad(x1, y1); emitGrad(x0, y1);
    } else {
        const float kPi2 = 1.5707963f;
        const float cx[4] = { x1 - r, x1 - r, x0 + r, x0 + r };
        const float cy[4] = { y0 + r, y1 - r, y1 - r, y0 + r };
        const float a0[4] = { -kPi2, 0.0f, kPi2, 2.0f * kPi2 };
        for (int c = 0; c < 4; c++) {
            for (int i = 0; i <= 6; i++) {
                float a = a0[c] + kPi2 * ((float)i / 6);
                emitGrad(cx[c] + cosf(a) * r, cy[c] + sinf(a) * r);
            }
        }
    }
    glEnd();
    glDisable(GL_BLEND);
}

static void UIRoundRectBorder(float x0, float y0, float x1, float y1, float r, float cr, float cg, float cb, float ca) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(cr, cg, cb, OpA(ca));
    glBegin(GL_LINE_LOOP);
        UIRoundRectPath(x0, y0, x1, y1, r);
    glEnd();
    glDisable(GL_BLEND);
}

static void UIRoundPlate(float x0, float y0, float x1, float y1, float r, float fillA = 0.80f, float borderA = 0.16f, float s = 1.0f) {
    UIRoundRectFill(x0 - 3 * s, y0 - 6 * s, x1 + 3 * s, y1 + 1 * s, r + 3 * s, 0.0f, 0.0f, 0.0f, 0.12f);
    UIRoundRectFill(x0 - 1 * s, y0 - 2.5f * s, x1 + 1 * s, y1 + 0.5f * s, r + 1 * s, 0.0f, 0.0f, 0.0f, 0.22f);
    float botA = fillA + 0.06f;
    if (botA > 0.94f) botA = 0.94f;
    UIRoundRectGradV(x0, y0, x1, y1, r,
                     0.068f, 0.074f, 0.068f, fillA,
                     0.032f, 0.036f, 0.033f, botA);
    if (x1 - x0 > 2 * r + 4 * s) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(1.0f, 0.98f, 0.92f, OpA(0.08f));
        glBegin(GL_LINES);
            glVertex2f(x0 + r, y1 - 1.0f);
            glVertex2f(x1 - r, y1 - 1.0f);
        glEnd();
        glDisable(GL_BLEND);
    }
    UIRoundRectBorder(x0, y0, x1, y1, r, 0.90f, 0.86f, 0.75f, borderA);
}

static void UIRoundWash(float x0, float y0, float x1, float y1, float r, float s = 1.0f) {
    UIRoundRectGradV(x0, y0, x1, y1, r,
                     0.76f, 0.59f, 0.27f, 0.32f,
                     0.64f, 0.48f, 0.20f, 0.22f);
    UIRoundRectBorder(x0, y0, x1, y1, r, 0.92f, 0.74f, 0.40f, 0.26f);
    float pad = 3.0f * s;
    if (y1 - y0 > pad * 2 + 2.0f) {
        UIRoundRectFill(x0 + 3 * s, y0 + pad, x0 + 6.5f * s, y1 - pad, 1.5f * s, 0.96f, 0.78f, 0.36f, 0.92f);
    }
}

// -------------------- game-over panel layout --------------------
// Content-first: GameOverParts yields the title and subtitle,
// the subtitle wraps against the panel's inner width, and the
// pure layout takes the wrapped line count (a layout that grows
// with content cannot be computed from window dimensions
// alone). Base 460x128 ref px reserving two subtitle lines;
// beyond two, the panel grows vertically instead of clipping.
struct GameOverLayout {
    float s = 1;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float titleBase = 0, subBase0 = 0, subPitch = 0, hintBase = 0;
    float innerW = 0;
    int lines = 0;
};

static int WrapSubtitleLines(const string& textIn, int w, int h, vector<string>& out) {
    float s = UiLayoutScaleFor(w, h);
    float maxW = 412 * s; // the panel's inner width (460 - 2x24 padding)
    // Step 2 fix round: the wrap packs LOGICAL-order words and
    // shapes each candidate line for measurement; the stored line
    // is the shaped form of exactly the words it holds, and the
    // draw sites render the stored lines verbatim. The Step 2
    // build shaped the WHOLE paragraph first and packed the
    // visual-order string as if it were logical - a wrapped
    // Arabic paragraph then read backwards across its lines (the
    // sentence's ending on line 1, its beginning on line 2).
    // English: RowVisual is the identity, so every measured and
    // stored string is byte-identical to the stock wrap.
    out.clear();
    string cur; // the logical-order candidate line
    size_t i = 0;
    while (i <= textIn.size()) {
        size_t j = textIn.find(' ', i);
        string word = textIn.substr(i, j == string::npos ? string::npos : j - i);
        if (!cur.empty() && UITextWidthAtSize(RowVisual(cur + " " + word).c_str(), 14, 0, w, h) > maxW) {
            out.push_back(RowVisual(cur)); cur = word;
        } else cur = cur.empty() ? word : cur + " " + word;
        if (j == string::npos) break;
        i = j + 1;
    }
    if (!cur.empty() || out.empty()) out.push_back(RowVisual(cur));
    return (int)out.size();
}

// -------------------- promotion picker layout --------------------
// One pure layout for the picker: the cells scale with s
// (cell 64, pitch 72, strip 280, padding 12 - all ref px), and
// the SAME rounded integer cell rectangles feed the GL
// viewports, the scissor rectangles and the mouse hit boxes,
// so the three can never drift apart by rounding.
struct PromoLayout {
    float s = 1;
    int cell = 0, pitch = 0, stripW = 0, pad = 0;
    int x0 = 0;   // first cell's left edge (window px)
    int cellY = 0; // cell bottom in GL coordinates (viewport/scissor)
    int topY = 0;  // cell top in top-origin screen coordinates (mouse)
    int backX0 = 0, backY0 = 0, backX1 = 0, backY1 = 0; // backdrop, GL coords
    int CellX(int i) const { return x0 + i * pitch; }
};

static PromoLayout ComputePromoLayout(int w, int h) {
    PromoLayout L;
    float s = UiLayoutScaleFor(w, h);
    L.s = s;
    L.cell = (int)lroundf(64 * s);
    L.pitch = (int)lroundf(72 * s);
    L.stripW = (int)lroundf(280 * s);
    L.pad = (int)lroundf(12 * s);
    L.x0 = (w - L.stripW) / 2;
    L.topY = (int)lroundf(48 * s);
    L.cellY = h - L.topY - L.cell;
    L.backX0 = L.x0 - L.pad;
    L.backX1 = L.CellX(3) + L.cell + L.pad; // derived from the cells themselves
    L.backY0 = L.cellY - L.pad;
    L.backY1 = L.cellY + L.cell + L.pad;
    return L;
}

static GameOverLayout ComputeGameOverLayout(int w, int h, int subtitleLines) {
    GameOverLayout L;
    float s = UiLayoutScaleFor(w, h);
    L.s = s;
    L.lines = subtitleLines;
    float pw = 460 * s;
    float ph = 128 * s + (subtitleLines > 2 ? (subtitleLines - 2) * 17 * s : 0);
    float cx = w / 2.0f, cy = h / 2.0f;
    L.x0 = cx - pw / 2; L.x1 = cx + pw / 2;
    L.y0 = cy - ph / 2; L.y1 = cy + ph / 2;
    L.titleBase = L.y1 - 40 * s;       // the old panel's title sat 40 below its top
    L.subBase0 = L.titleBase - 28 * s; // its subtitle 28 below the title
    L.subPitch = 17 * s;
    L.hintBase = L.y0 + 24 * s;        // anchored to the bottom: growth lifts the title side
    L.innerW = pw - 48 * s;
    return L;
}

// Batch 2B (D1): HUD move rows number from the set-up origin -
// a Black-first FEN game opens "23... Nf3", then "24. ...".
// Extracted so the ui suite asserts the rows directly.
static vector<string> HudMoveRows() {
    vector<string> rows;
    for (size_t ply = 0; ply < moveLog.size(); ply++) {
        bool whiteMove = gameSetup.initial.wt == (ply % 2 == 0);
        int fullmove = gameSetup.initial.wt
            ? gameSetup.fullmove + (int)ply / 2
            : gameSetup.fullmove + ((int)ply + 1) / 2;
        if (whiteMove) rows.push_back(to_string(fullmove) + ".  " + moveLog[ply]);
        else if (ply == 0) rows.push_back(to_string(fullmove) + "...  " + moveLog[ply]);
        else rows.back() += "    " + moveLog[ply];
    }
    size_t firstRow = rows.size() > 8 ? rows.size() - 8 : 0; // the last 8 full moves
    return vector<string>(rows.begin() + firstRow, rows.end());
}

void DrawHUD() {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    gluOrtho2D(0, winW, 0, winH);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);

    void* small = GLUT_BITMAP_HELVETICA_12;

    // HUD arrangement (Chess Ultra): two slim plates in the top
    // corners carry name + clock; the game record lives in one
    // side plate; a single status line speaks only when there is
    // news. The board is the interface. Manrope text, the shell's
    // plate language, the reference scale, and content gathered
    // before layout.
    ValidateHUDLayout();
    HUDContent hc;
    int eval = EvalBoard(state);
    {
        auto sideName = [&](bool whiteSide) -> string {
            if (OnlineActive()) {
                if (whiteSide == gOnline.localIsWhite) return string(UiString(UIS_HUD_YOU));
                return gOnline.peerName.empty() ? string(UiString(UIS_ON_OPPONENT)) : gOnline.peerName;
            }
            // Step 2 (HUD-N1/N2/N3): the plate names come from the
            // table; the composed forms are stored SHAPED (the HUD
            // draws its content fields verbatim), as are all the
            // content fields below.
            if (aiEnabled) {
                if (whiteSide == aiPlaysWhite) {
                    return string(UiString(UIS_HUD_COMPUTER)) + " - " + UiString(aiLevel == 0 ? UIS_VAL_EASY : aiLevel == 1 ? UIS_VAL_MEDIUM : UIS_VAL_HARD);
                }
                return string(UiString(UIS_HUD_YOU));
            }
            return string(UiString(whiteSide ? UIS_HUD_WHITE : UIS_HUD_BLACK));
        };
        hc.nameWLogical = sideName(true);
        hc.nameBLogical = sideName(false);
        hc.nameW = RowVisual(hc.nameWLogical);
        hc.nameB = RowVisual(hc.nameBLogical);
        hc.clockW = clocksOn ? ClockText(state.wc) : string("--:--");
        hc.clockB = clocksOn ? ClockText(state.bc) : string("--:--");
        if (promoPending) hc.status = UiString(UIS_HUD_PROMO); // GS_PROMO_CHOICE: the identity lives at this draw site (spec F3)
        else if (!hintSan.empty() && glutGet(GLUT_ELAPSED_TIME) < hintUntilMs) { // GS_HINT: the translated prefix + the SAN (notation)
            char hb[128];
            snprintf(hb, sizeof(hb), UiString(UIS_ST_40), hintSan.c_str());
            hc.status = hb;
        }
        else if (!gameOver && !(gameStatus.code == GS_SIDE_TO_MOVE && !gameStatus.payload.inCheck)) hc.status = GameStatusDisplay(gameStatus, gameEnd); // the suppression is a CODE comparison (spec §4 site 3): a bare side-to-move stays silent, its check variant does not
        if ((OnlineActive() || gOnline.remoteRetired) &&
            gOnline.peerGone)
            hc.status = OnlinePeerGoneHudText(
                uint64_t(glutGet(GLUT_ELAPSED_TIME)));
        else if (OnlineActive() &&
                 gOnline.phase == OnlinePhase::Finished)
            hc.status = UiString(UIS_ON_FINISHED_LEAVE);  // 1D
        else if (OnlineActive() && gOnline.fwdLost)
            hc.status = UiString(UIS_ON_FWD_LOST); // forwarding unverified mid-match: warn without interrupting play (1A round 3)
        if (hc.status.empty() && PersistenceSaveFailed()) hc.status = UiString(UIS_POST_43); // fallback only: never displace stronger game/online status (fix L6)
        hc.status = RowVisual(hc.status);
        const int val[7] = {0, 100, 320, 330, 500, 900, 0};
        int curW[7] = {0}, curB[7] = {0};
        for (int i = 0; i < 64; i++) {
            int p = state.b[i];
            if (p > 0) curW[p]++; else if (p < 0) curB[-p]++;
        }
        int matDiff = 0; // current-material difference; any baseline cancels (Batch 2B: set-up-safe)
        for (int t = PAWN; t <= QUEEN; t++)
            matDiff += (curW[t] - curB[t]) * val[t];
        // the eval/material formats: the census's EN payloads
        // normalize the code's double-space composition, so
        // English keeps the legacy composition byte-for-byte and
        // Arabic composes through the table (Step 2 report, D-3).
        // The Arabic material form carries the fixed
        // "(White/Black)" label - the sign of the value says which
        // side leads, exactly as the frozen fit audit measured it.
        char eb[96];
        if (UiCommittedLang() == 1) snprintf(eb, sizeof(eb), UiStringIn(UIS_FMT_HUD_EVAL, 1), eval / 100.0);
        else snprintf(eb, sizeof(eb), "Eval  %+.1f", eval / 100.0);
        hc.evalLine = RowVisual(eb);
        if (matDiff != 0) {
            char mb[128];
            if (UiCommittedLang() == 1) snprintf(mb, sizeof(mb), UiStringIn(UIS_FMT_HUD_MATERIAL, 1), matDiff / 100.0);
            else snprintf(mb, sizeof(mb), "Material  %s %+.1f", matDiff > 0 ? "White" : "Black", matDiff / 100.0);
            hc.matLogical = mb; hc.matLine = RowVisual(mb);
        }
        { char cb[160]; snprintf(cb, sizeof(cb), UiString(UIS_FMT_HUD_CLOCK_THEME), TcDisplayName(activeTc), THEMES[themeIndex].name); hc.clockThemeLogical = cb; hc.clockThemeLine = RowVisual(cb); } // the table's EN format is the legacy composition verbatim ("Clock  %s    Theme  %s")
        hc.moveRows = HudMoveRows();
        hc.expanded = settings.panel;
    }
    HUDLayout HL = ComputeHUDLayout(winW, winH, hc, UiCommittedLang());
    float s = HL.s;
    auto hudPlate = [&](float x0, float y0, float x1, float y1) {
        UIRoundPlate(x0, y0, x1, y1, 8.0f * s, 0.76f, 0.16f, s);
    };
    auto clockPlate = [&](float x0, float pw, const string& nameLogical, const string& clk, bool whiteSide) {
        float y1 = HL.plateTop, y0 = y1 - HL.plateH;
        hudPlate(x0, y0, x0 + pw, y1);
        double secs = whiteSide ? state.wc : state.bc;
        bool low = clocksOn && secs < 30.0 && !gameOver;
        bool active = (state.wt == whiteSide) && !gameOver;
        if (low) {
            float pulse = settings.uianim ? (0.14f + 0.08f * sinf(glutGet(GLUT_ELAPSED_TIME) * 0.008f)) : 0.18f;
            UIRoundRectFill(x0 + 1.5f * s, y0 + 1.5f * s, x0 + pw - 1.5f * s, y1 - 1.5f * s, 7.0f * s, 0.75f, 0.14f, 0.12f, pulse);
        }
        if (active) { // the gold bar, inset rounded on the inner board-facing edge
            float bx0 = whiteSide ? x0 + pw - 5.0f * s : x0 + 2.0f * s;
            UIRoundRectFill(bx0, y0 + 5.0f * s, bx0 + 3.0f * s, y1 - 5.0f * s, 1.5f * s, 1.0f, 0.78f, 0.30f, 0.95f);
        }
        { // subtle piece-colour pip to the left of the player name
            float py0 = (y0 + y1) * 0.5f - 6.0f * s, py1 = (y0 + y1) * 0.5f + 6.0f * s;
            float px0 = x0 + 7.5f * s, px1 = px0 + 3.0f * s;
            if (whiteSide) {
                UIRoundRectFill(px0, py0, px1, py1, 1.5f * s, 0.96f, 0.94f, 0.88f, 0.92f);
            } else {
                UIRoundRectFill(px0, py0, px1, py1, 1.5f * s, 0.14f, 0.15f, 0.14f, 0.95f);
                UIRoundRectBorder(px0, py0, px1, py1, 1.5f * s, 0.72f, 0.70f, 0.64f, 0.50f);
            }
        }
        float r = low ? 0.95f : (active ? 0.98f : 0.72f);
        float g = low ? 0.34f : (active ? 0.95f : 0.72f);
        float b = low ? 0.28f : (active ? 0.88f : 0.72f);
        float cw = UITextWidth(clk.c_str(), 21, 1);
        float nameAvail = pw - 14 * s - cw - 18 * s;
        HudNamePresentation NP = HudNamePresent(nameLogical, nameAvail, winW, winH, UiCommittedLang());
        if (!NP.fallback && NP.lines.size() <= 2) {
            float pitch = 13.0f * s;
            float topBase = HL.nameBase + pitch * 0.5f * (float)(NP.lines.size() - 1);
            for (size_t li = 0; li < NP.lines.size(); li++)
                UITextDraw(x0 + 14 * s, topBase - pitch * (float)li, NP.size, 0, 0.82f, 0.82f, 0.78f, 1.0f, NP.lines[li].c_str());
        } else {
            // plate-backed complete name below the clock plate
            float pitch = 14.0f * s;
            float bx0 = x0; if (bx0 + NP.spanW > winW - 10 * s) bx0 = winW - 10 * s - NP.spanW; if (bx0 < 10 * s) bx0 = 10 * s;
            float by1 = y0 - 4 * s;
            float by0 = by1 - (18.0f * s + pitch * (float)NP.lines.size());
            UIRoundPlate(bx0, by0, bx0 + NP.spanW, by1, 8.0f * s, 0.88f, 0.20f, s);
            for (size_t li = 0; li < NP.lines.size(); li++)
                UITextDraw(bx0 + 8 * s, by1 - 16.0f * s - pitch * (float)li, NP.size, 0, 0.90f, 0.90f, 0.86f, 1.0f, NP.lines[li].c_str());
        }
        UITextDraw(x0 + pw - 14 * s - cw, HL.clockBase, 21, 1, r, g, b, 1.0f, clk.c_str());
    };
    clockPlate(HL.wX0, HL.wW, hc.nameWLogical, hc.clockW, true);
    clockPlate(HL.bX0, HL.bW, hc.nameBLogical, hc.clockB, false);


    if (promoPending) { // the picker's backdrop, from the shared layout, in the plate family
        PromoLayout P = ComputePromoLayout(winW, winH);
        UIRoundPlate(P.backX0, P.backY0, P.backX1, P.backY1, 10.0f * P.s, 0.82f, 0.18f, P.s);
    }
    // one status line, bottom centre, only when there is something
    // to say - a bare "White to move" stays silent. The text was
    // chosen during content gathering above; hint text stays
    // ivory like every other status message (settled ruling: the
    // cool hint colour belongs to the in-scene markers only).
    if (!hc.status.empty()) {
        float cx = winW / 2.0f;
        hudPlate(cx - HL.statusW / 2, HL.statusBot, cx + HL.statusW / 2, HL.statusBot + 32 * s);
        UITextDrawCentered(cx, HL.statusBase, 16, 0, 0.95f, 0.93f, 0.88f, 1.0f, hc.status.c_str());
    }

    // one side plate on the right edge carries the record of the
    // game - eval, material, clock/theme, and the last moves - as
    // a single designed object. Tab collapses it to the minimal
    // lines (eval + material) and back.
    {
        float tx = HL.sideX0 + 14 * s;
        hudPlate(HL.sideX0, HL.sideBot, HL.sideX1, HL.sideTop);
        if (!hc.expanded) {
            UITextDraw(tx, HL.sideTop - 22 * s, 14, 1, 0.92f, 0.92f, 0.88f, 1.0f, hc.evalLine.c_str());
            float tw = UITextWidth(UiString(UIS_HUD_TAB), 12, 0);
            UITextDraw(HL.sideX1 - 14 * s - tw, HL.sideTop - 22 * s, 12, 0, 0.55f, 0.57f, 0.52f, 1.0f, UiString(UIS_HUD_TAB));
            if (!hc.matLine.empty()) { HudRowPresentation RP = HudRowPresent(hc.matLogical, HL.sideInnerW, winW, winH, UiCommittedLang());
                for (size_t li = 0; li < RP.lines.size(); li++)
                    UITextDraw(tx, HL.sideTop - 40 * s - HL.rowPitch * (float)li, RP.size, 0, 0.78f, 0.78f, 0.74f, 1.0f, RP.lines[li].c_str()); }
        } else {
            // rows in order: Eval (semibold ivory), Material and
            // Clock/Theme (muted), then the moves - the newest
            // displayed row in full ivory, older rows muted
            struct Row { string text; int kind; }; // 0 eval, 1 muted, 2 older move, 3 newest move
            vector<Row> rows;
            rows.push_back({hc.evalLine, 0});
            if (!hc.matLine.empty()) rows.push_back({hc.matLine, 1});
            rows.push_back({hc.clockThemeLine, 4}); // kind 4 = the clock/theme row (the divider below keys on the KIND, not on the text's "Clock" prefix - that prefix test was a sixth text-keyed consumer, invisible under Arabic)
            for (size_t i = 0; i < hc.moveRows.size(); i++)
                rows.push_back({hc.moveRows[i], i + 1 == hc.moveRows.size() ? 3 : 2});
            float ty = HL.firstRowBase;
            for (size_t i = 0; i < rows.size(); i++) {
                const Row& row = rows[i];
                if (row.kind == 0) {
                    UITextDraw(tx, ty, 14, 1, 0.92f, 0.92f, 0.88f, 1.0f, row.text.c_str());
                    float barX0 = HL.sideX1 - 14 * s - 82 * s, barX1 = HL.sideX1 - 14 * s;
                    float barY0 = ty + 2 * s, barY1 = ty + 7 * s;
                    float wFrac = 0.5f + 0.5f * tanhf(eval / 400.0f);
                    UIRoundRectFill(barX0, barY0, barX1, barY1, 2.0f * s, 0.16f, 0.17f, 0.16f, 0.95f);
                    if (wFrac > 0.02f) {
                        float fillX1 = barX0 + (barX1 - barX0) * wFrac;
                        UIRoundRectFill(barX0, barY0, fillX1, barY1, 2.0f * s, 0.92f, 0.89f, 0.80f, 0.92f);
                    }
                    UIRoundRectBorder(barX0, barY0, barX1, barY1, 2.0f * s, 0.90f, 0.86f, 0.75f, 0.18f);
                }
                else if (row.kind == 1 || row.kind == 4) {
                    HudRowPresentation RP = HudRowPresent(row.kind == 1 ? hc.matLogical : hc.clockThemeLogical, HL.sideInnerW, winW, winH, UiCommittedLang());
                    for (size_t li = 0; li < RP.lines.size(); li++) {
                        UITextDraw(tx, ty, RP.size, 0, row.kind == 1 ? 0.78f : 0.66f, row.kind == 1 ? 0.78f : 0.65f, row.kind == 1 ? 0.74f : 0.60f, 1.0f, RP.lines[li].c_str());
                        if (li + 1 < RP.lines.size()) ty -= HL.rowPitch;
                    }
                }
                else { float ms = FitTextSizeIn(row.text, 14.0f, 9.0f, HL.sideInnerW, 0, winW, winH, UiCommittedLang()); // 3B-scale narrow fit
                    if (row.kind == 3) UITextDraw(tx, ty, ms, 0, 0.95f, 0.93f, 0.88f, 1.0f, row.text.c_str());
                    else UITextDraw(tx, ty, ms, 0, 0.66f, 0.65f, 0.60f, 1.0f, row.text.c_str()); }
                ty -= HL.rowPitch;
                if (row.kind == 4) {
                    if (!hc.moveRows.empty()) {
                        glEnable(GL_BLEND);
                        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
                        glColor4f(0.90f, 0.86f, 0.75f, 0.10f);
                        glBegin(GL_LINES);
                            glVertex2f(tx, ty + 11 * s); glVertex2f(HL.sideX1 - 14 * s, ty + 11 * s);
                        glEnd();
                        glDisable(GL_BLEND);
                    }
                    ty -= 8 * s; // gap before the moves
                }
            }
            UITextDraw(tx, HL.sideBot + 8 * s, 12, 0, 0.55f, 0.57f, 0.52f, 1.0f, RowVisual(UiString(UIS_HUD_TAB_COLLAPSE)).c_str());
        }
    }

    if (settings.perf && !reviewing) {
        char pb[192];
        static const char* renderer = (const char*)glGetString(GL_RENDERER); // name the GPU the game actually got, so a wrong-card launch is visible at a glance
        if (aiThinkMs >= 0) snprintf(pb, sizeof(pb), "FPS %.0f - worst frame %d ms - AI think %.2f s - %s", perfFps, perfWorstShown, aiThinkMs / 1000.0f, renderer ? renderer : "?");
        else snprintf(pb, sizeof(pb), "FPS %.0f - worst frame %d ms - %s", perfFps, perfWorstShown, renderer ? renderer : "?");
        int tw = (int)glutBitmapLength(small, (const unsigned char*)pb);
        Text(winW - tw - 12, 46, pb, small, 0.35f, 0.85f, 0.45f);
        if (settings.scene == 0) { // the cache readout, live under the FPS line - the play test is watched here, not in a log file; the cache is always on in scene 0, so the readout always shows its counters
            char cb[128];
            static const char* why[6] = {"first", "board", "anim", "config", "overwritten", "resource"};
            if (g_c0LastMiss >= 0) snprintf(cb, sizeof(cb), "scene0 cache: hits %llu - miss %llu - last miss: %s", g_c0HitsTotal, g_c0MissTotal, why[g_c0LastMiss]);
            else snprintf(cb, sizeof(cb), "scene0 cache: hits %llu - miss %llu", g_c0HitsTotal, g_c0MissTotal);
            int tw2 = (int)glutBitmapLength(small, (const unsigned char*)cb);
            Text(winW - tw2 - 12, 28, cb, small, 0.35f, 0.85f, 0.45f);
        }
    }
    { // the game-over panel - plate family, Manrope, its own
      // visibility edge and opacity scope (the rest of the HUD
      // never fades with it); returning from review counts as a
      // new appearance and re-arms the fade + rise
        static bool goWasVisible = false;
        static int goStartMs = 0;
        bool goVis = gameOver && !reviewing;
        int nowMs = glutGet(GLUT_ELAPSED_TIME);
        if (goVis && !goWasVisible) goStartMs = nowMs;
        goWasVisible = goVis;
        if (goVis) {
            float p;
            if (!settings.uianim) { goStartMs = nowMs - 150; p = 1.0f; } // completed permanently, as with the surfaces
            else { p = (nowMs - goStartMs) / 150.0f; if (p > 1) p = 1; }
            FadeScope fade(p);
            string title, sub;
            GameOverParts(title, sub);
            vector<string> subLines;
            WrapSubtitleLines(sub, winW, winH, subLines);
            GameOverLayout G = ComputeGameOverLayout(winW, winH, (int)subLines.size());
            float rise = (1.0f - p) * -12.0f * G.s; // starts a touch low, rises into place
            UIRoundPlate(G.x0, G.y0 + rise, G.x1, G.y1 + rise, 10.0f * G.s, 0.84f, 0.20f, G.s);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(0.85f, 0.68f, 0.35f, OpA(0.28f));
            glBegin(GL_LINES);
                glVertex2f(G.x0 + 28 * G.s, G.titleBase - 10 * G.s + rise);
                glVertex2f(G.x1 - 28 * G.s, G.titleBase - 10 * G.s + rise);
            glEnd();
            glDisable(GL_BLEND);
            float cx = winW / 2.0f;
            UITextDrawCentered(cx, G.titleBase + rise, 28, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(title).c_str());
            for (size_t i = 0; i < subLines.size(); i++)
                UITextDrawCentered(cx, G.subBase0 - (float)i * G.subPitch + rise, 14, 0, 0.85f, 0.85f, 0.80f, 1.0f, subLines[i].c_str());
            // GO-H1: the census EN payload normalizes the drawn
            // literal's triple spaces, so English keeps the legacy
            // literal byte-for-byte and Arabic takes the table
            // (Step 2 report, D-3)
            // 1D: while a session owns the finished game the
            // hint must not advertise N (refused by the 1B
            // firewall); review/save/pause-to-leave are real.
            { string hint = OnlineSessionActive() ? string(UiString(UIS_GO_HINT_ONLINE)) : UiCommittedLang() == 1 ? string(UiString(UIS_GO_HINT)) : string("N: new game   -   arrows: review   -   P: save PGN");
              // 3B-scale fix: a wrapped (two-line) hint sits 4s
              // lower so its plate top clears the subtitle block
              // at the 640x480 floor (validator-proven crowding).
              float hs = FitTextSizeIn(hint, 12.0f, 11.0f, G.innerW, 0, winW, winH, UiCommittedLang());
              bool hintWraps = UITextWidth(RowVisual(hint).c_str(), hs, 0) > G.innerW + 0.6f;
              DrawFittedCentered(cx, G.hintBase + rise - (hintWraps ? 4.0f * G.s : 0.0f), 12.0f, 11.0f, G.innerW, 14.0f * UiLayoutScale(), 0, 0.55f, 0.57f, 0.53f, hint); }
        }
    }

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

// The ONE promotion mapping - cell order and keys.
// DrawPromoPicker, the click handler and the key handler all
// consume these, and the validator asserts them, so the Q/R/B/N
// order cannot drift between the three.
static int PromoPieceCode(int i) { const int codes[4] = {QUEEN, ROOK, BISHOP, KNIGHT}; return (i >= 0 && i < 4) ? codes[i] : 0; }
static int PromoPieceForKey(char k) { return k == 'q' ? QUEEN : k == 'r' ? ROOK : k == 'b' ? BISHOP : k == 'n' ? KNIGHT : 0; } // k is already lowercased by the caller

// The picker's hover state - the cell under the pointer and
// each cell's eased raise amount (the frame tick eases them;
// animations off snaps them)
static int promoHover = -1;
static float promoHoverAmt[4] = {0, 0, 0, 0};

void DrawPromoPicker() {
    if (!promoPending) return;
    PromoLayout P = ComputePromoLayout(winW, winH);
    glPushAttrib(GL_LIGHTING_BIT);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glEnable(GL_SCISSOR_TEST);
    for (int i = 0; i < 4; i++) {
        int vx = P.CellX(i);
        int vy = P.cellY;
        glViewport(vx, vy, P.cell, P.cell);
        glScissor(vx, vy, P.cell, P.cell);
        glClear(GL_DEPTH_BUFFER_BIT);
        glMatrixMode(GL_PROJECTION);
        glLoadIdentity();
        gluPerspective(38.0, 1.0, 0.1, 20.0);
        glMatrixMode(GL_MODELVIEW);
        glLoadIdentity();
        gluLookAt(0.0, 0.80, 2.05, 0.0, 0.38, 0.0, 0.0, 1.0, 0.0);
        float lightPos[4] = {5.0f, 10.0f, 5.0f, 1.0f};
        glLightfv(GL_LIGHT0, GL_POSITION, lightPos);
        float amb[4] = {0.25f, 0.25f, 0.25f, 1.0f};
        glLightfv(GL_LIGHT0, GL_AMBIENT, amb);
        glEnable(GL_DEPTH_TEST);
        glEnable(GL_LIGHTING);
        glPushMatrix();
            if (promoHoverAmt[i] > 0.001f) glTranslatef(0.0f, 0.10f * promoHoverAmt[i], 0.0f); // the hover raise
            glRotatef(settings.uianim ? promoSpin + i * 15.0f : i * 15.0f, 0, 1, 0); // animations off = the fixed per-piece angles
            DrawShapeOnly(state.wt ? PromoPieceCode(i) : -PromoPieceCode(i));
        glPopMatrix();
    }
    glDisable(GL_SCISSOR_TEST);
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopAttrib();
    glViewport(0, 0, winW, winH);
    glDisable(GL_TEXTURE_2D);
}

// ----------------------------- menu, controls, pause -----------------------------
// The menu is two pages inside UI_MENU. Every stop is named
// (Batch 4A, M11/D5) and the counts derive from the last stop,
// so inserting a row without naming it - or naming it without
// the dispatch following - cannot silently renumber the rest.
// Main page stops: the Look group (the Classic/Rich cards),
// New Game, Online, Load PGN, Settings, Graphics, Controls,
// Quit (MAIN_QUIT_STOP, Staunton.h - the Pawn's quit dwell
// keys on it). New Game page stops: Play vs AI, Two Players,
// the five setting rows, Back. Everything dispatches on
// (page, stop) through these helpers.
constexpr int MAIN_LOOK_STOP = 0;
constexpr int MAIN_NEW_GAME_STOP = 1;
constexpr int MAIN_ONLINE_STOP = 2;
constexpr int MAIN_LOAD_PGN_STOP = 3;
constexpr int MAIN_SETTINGS_STOP = 4;
constexpr int MAIN_GRAPHICS_STOP = 5;
constexpr int MAIN_CONTROLS_STOP = 6;
static_assert(MAIN_QUIT_STOP == MAIN_CONTROLS_STOP + 1,
              "Main stops must stay consecutive through Quit");
constexpr int MAIN_STOPS = MAIN_QUIT_STOP + 1;
// The Main page's music switcher is a focus stop of its own,
// below the rows - MAIN_STOPS stays the row count, and the
// keyboard count adds the music stop.
constexpr int MAIN_MUSIC_STOP = MAIN_STOPS;
constexpr int NG_PLAY_AI_STOP = 0;
constexpr int NG_TWO_PLAYERS_STOP = 1;
constexpr int NG_DIFFICULTY_STOP = 2;
constexpr int NG_PLAY_AS_STOP = 3;
constexpr int NG_TIME_CONTROL_STOP = 4;
constexpr int NG_THEME_STOP = 5;
constexpr int NG_SCENE_STOP = 6;
constexpr int NG_BACK_STOP = 7;
constexpr int NEWGAME_STOPS = NG_BACK_STOP + 1;
// Pause rows, named the same way; PAUSE_ROWS (Staunton.h) is
// the shared extent and must agree with the last named row.
constexpr int PAUSE_RESUME_ROW = 0;
constexpr int PAUSE_SETTINGS_ROW = 1;
constexpr int PAUSE_GRAPHICS_ROW = 2;
constexpr int PAUSE_CONTROLS_ROW = 3;
constexpr int PAUSE_RESTART_ROW = 4;
constexpr int PAUSE_MAIN_MENU_ROW = 5;
constexpr int PAUSE_QUIT_ROW = 6;
static_assert(PAUSE_QUIT_ROW + 1 == PAUSE_ROWS,
              "named Pause rows must exactly fill PAUSE_ROWS");
static int musPopDir = 0, musPopStartMs = 0; // the switcher's arrow pop (the setting rows have their own)

static int onlineSel = 0;
// Batch 3B-interaction (C9): centre-click arming for setting /
// edit rows. The FIRST centre click on a row only focuses it
// (even when it was already selected - arming starts empty on
// every page/state entry); the SECOND centre click on the same
// row identity adjusts/activates. Arrow-zone clicks adjust at
// once and disarm. Any keyboard navigation/activation, hover
// onto a different row, page change or phase/row-set change
// disarms, so a stale arm can never turn a later unrelated
// click into an adjustment.
static int gCentreArmSurface = -1; // 0 main 1 newgame 2 online 3 settings 4 graphics
static int gCentreArmId = -1;      // stop / OnRow / row identity
static bool gCentreGateApproved = false; // a gate-approved centre click is acting: repeated centre clicks keep adjusting
static void CentreArmReset() {
    if (gCentreGateApproved) return;
    gCentreArmSurface = -1; gCentreArmId = -1;
}
// A page/phase/row-set transition disarms even when the
// transition was caused by the gate-approved click itself
// (centre-clicking Online Mode switches the row set): the
// ordinary reset above is suppressed during the gate so
// repeated adjustments on an unchanged row keep working, but
// a transition must never inherit the old arm (C9 fix round).
static void CentreArmResetForced() {
    gCentreArmSurface = -1; gCentreArmId = -1;
}
static bool CentreClickGate(int surface, int id) {
    if (gCentreArmSurface == surface && gCentreArmId == id) return true;
    gCentreArmSurface = surface; gCentreArmId = id;
    return false;
}
int OnlineStopCount();
void OnlineSyncSelection();
void PauseSyncSelection();
static void OnlineSelectionReset();
bool MenuStopActionable(int stop);
bool PauseRowActionable(int i);
string OnlineRowLabel(int i);
bool OnlineRowIsSetting(int i);
void OnlineAdjust(int dir);
void OnlineActivate();

int MenuStopCount() {
    if (menuPage == MenuPage::Main) return MAIN_STOPS + 1;
    if (menuPage == MenuPage::Online) return OnlineStopCount();
    return NEWGAME_STOPS;
}
int& MenuSelRef() {
    if (menuPage == MenuPage::Main) return mainMenuSel;
    if (menuPage == MenuPage::Online) return onlineSel;
    return newGameSel;
}

bool MenuRowIsSetting(int i) {
    if (menuPage == MenuPage::Online) return OnlineRowIsSetting(i);
    return menuPage == MenuPage::NewGame && i >= NG_DIFFICULTY_STOP && i <= NG_SCENE_STOP;
}

// The time-control value as a row shows it (full-game Arabic,
// Step 1): the notations are names and stay; "No clock" is a
// plain phrase and flips (Step 0 census, NG-05).
static const char* TcDisplayName(int idx) { return TcDisplayNameIn(idx, UiCommittedLang()); }

string MenuRowLabel(int i) {
    // (full-game Arabic, Step 1: every label and value routes
    // through the UI string table; proper names stay)
    if (menuPage == MenuPage::Online) return OnlineRowLabel(i);
    if (menuPage == MenuPage::Main) {
        switch (i) {
            case MAIN_NEW_GAME_STOP: return UiString(UIS_MENU_NEW_GAME);
            case MAIN_ONLINE_STOP: return UiString(UIS_MENU_ONLINE);
            case MAIN_LOAD_PGN_STOP: return UiString(UIS_MENU_LOAD_PGN);
            case MAIN_SETTINGS_STOP: return UiString(UIS_MENU_SETTINGS);
            case MAIN_GRAPHICS_STOP: return UiString(UIS_MENU_GRAPHICS);
            case MAIN_CONTROLS_STOP: return UiString(UIS_MENU_CONTROLS);
            case MAIN_QUIT_STOP: return UiString(UIS_MENU_QUIT);
        }
        return ""; // stop 0 is the Look group - drawn as cards, not a text row
    }
    switch (i) {
        case NG_PLAY_AI_STOP: return UiString(UIS_NG_PLAY_AI);
        case NG_TWO_PLAYERS_STOP: return UiString(UIS_NG_TWO_PLAYERS);
        case NG_DIFFICULTY_STOP: return string(UiString(UIS_NG_DIFFICULTY)) + ": " + UiString(aiLevel == 0 ? UIS_VAL_EASY : aiLevel == 1 ? UIS_VAL_MEDIUM : UIS_VAL_HARD);
        case NG_PLAY_AS_STOP: return string(UiString(UIS_NG_PLAY_AS)) + ": " + UiString(playAsBlack ? UIS_VAL_BLACK : UIS_VAL_WHITE);
        case NG_TIME_CONTROL_STOP: return string(UiString(UIS_NG_TIME_CONTROL)) + ": " + TcDisplayName(tcIndex);
        case NG_THEME_STOP: return string(UiString(UIS_NG_THEME)) + ": " + THEMES[themeIndex].name;
        case NG_SCENE_STOP: return string(UiString(UIS_NG_SCENE)) + ": " + SCENES[settings.scene].name;
        case NG_BACK_STOP: return UiString(UIS_BACK);
    }
    return "";
}

// The Look cards' one action. Inert toward Rich when Rich
// failed to initialise (keyboard and mouse obey the same rule);
// RichActive() follows settings.rich on the next frame, so the
// scene behind the menu changes look at once.
void MenuSetLook(bool wantRich) {
    if (wantRich && !RichReady()) return;
    if (settings.rich == wantRich) return;
    settings.rich = wantRich; RichOverrideClear(); // explicit Look choice clears only rich override
    SaveSettingsOrStatus();
    glutPostRedisplay();
}

// Step the menu music switcher. A successful switch persists
// through the checked SaveSettings; a save failure keeps the new
// track for the session and says so, rather than claiming the
// choice was saved. Every other outcome names itself on the
// status line.
static PawnPostPayload UiChoiceSaveFailedPayload(PawnChoiceId choice) {
    PawnPostPayload p; p.choice = choice; return p;
}

void MusicStepTrack(int dir) {
    if (dir == 0) return;
    musPopDir = dir; musPopStartMs = glutGet(GLUT_ELAPSED_TIME);
    // rapid stepping continues from a deferred switch's target,
    // so two quick presses still land two tracks away
    int base = MusicPendingTrack() >= 0 ? MusicPendingTrack() : MusicActiveTrack();
    int next = (base + dir + MusicTrackCount()) % MusicTrackCount();
    MusSwitchResult r = MusicSwitchTrack(next);
    switch (r) {
        case MusSwitchResult::Switched:
            PawnNoteManualSwitch(next); // the switch completed HERE (Stage 3's music counting keys off completions); a Deferred lands later and is credited by the poll's note instead
            // a successful switch + save clears any stale error an
            // earlier attempt left on the line
            if (!SaveSettings()) PawnStatusPost(POST_CHOICE_SAVE_FAILED, UiChoiceSaveFailedPayload(PCHOICE_MUSIC));
            else PawnStatusDismiss();
            break;
        case MusSwitchResult::Deferred:
            // accepted: the stream-age guard holds it for a few
            // hundred ms; the poll executes and persists it there
            PawnStatusDismiss();
            break;
        case MusSwitchResult::AbortedParse: PawnStatusPost(POST_TRACK_UNREADABLE); break;
        case MusSwitchResult::AbortedBlocked: PawnStatusPost(POST_MUSIC_OUTPUT_STUCK); break;
        case MusSwitchResult::FailedRestored: PawnStatusPost(POST_MUSIC_SWITCH_RESTORED); break;
        case MusSwitchResult::FailedSilent: PawnStatusPost(POST_MUSIC_SWITCH_STOPPED); break;
    }
    glutPostRedisplay();
}

// The auto-play toggle (the switcher's caption row, or the A
// key while the music stop is focused). Persisted like the track
// choice; the caption itself shows the new state, so the only
// status text is a save failure.
void MusicAutoToggle() {
    settings.musicAuto = !settings.musicAuto;
    MusicAutoRearm(); // the toggle itself restarts the interval - enabling never fires late
    if (!SaveSettings()) PawnStatusPost(POST_CHOICE_SAVE_FAILED, UiChoiceSaveFailedPayload(PCHOICE_AUTOPLAY));
    else PawnStatusDismissIfPost(POST_CHOICE_SAVE_FAILED, UiChoiceSaveFailedPayload(PCHOICE_AUTOPLAY));
    glutPostRedisplay();
}

void MenuAdjust(int dir) {
    if (menuPage == MenuPage::Online) { OnlineAdjust(dir); return; }
    if (menuPage == MenuPage::Main) {
        if (mainMenuSel == MAIN_LOOK_STOP) MenuSetLook(dir > 0); // the Look group: Left = Classic, Right = Rich
        else if (mainMenuSel == MAIN_MUSIC_STOP) MusicStepTrack(dir); // Left/Right step tracks
        return;
    }
    if (OnlineSessionActive()) return; // unreachable while a session owns the game; boundary guard (1B)
    arrowPopRow = newGameSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
    switch (newGameSel) {
        case NG_DIFFICULTY_STOP: aiLevel = (aiLevel + dir + 3) % 3; break;
        case NG_PLAY_AS_STOP: playAsBlack = !playAsBlack; break;
        case NG_TIME_CONTROL_STOP: tcIndex = (tcIndex + dir + TC_COUNT) % TC_COUNT; break;
        case NG_THEME_STOP: themeIndex = (themeIndex + dir + THEME_COUNT) % THEME_COUNT; break;
        case NG_SCENE_STOP: settings.scene = (settings.scene + dir + SCENE_COUNT) % SCENE_COUNT; SceneOverrideClear(); SaveSettingsOrStatus(); break;
    }
    glutPostRedisplay();
}

void StartGame(bool vsAI) {
    // A live online session owns the game (Batch 1A contract):
    // a local game never starts under it. Unreachable through
    // the menus since Back/Esc cannot hide a session; this is
    // the boundary guard behind that structure.
    if (OnlineSessionActive()) { SetGameStatus(GS_ONLINE_LOCKED); glutPostRedisplay(); return; }
    aiEnabled = vsAI;
    if (vsAI) aiPlaysWhite = playAsBlack;
    boardFromOnline = false;  // 1D: a genuine local game owns
                              // the board again; AI may play
    paused = false;
    PawnStatusDismiss();
    Restart();
    ui = UI_GAME;
    PawnNoteGameStarted(); // the Guider's tutorial seam: a fresh game through here is the tour's "start a game" event - the Load-PGN path (MenuActivate) deliberately never calls this
    glutPostRedisplay();
}

void MenuActivate() {
    CentreArmReset();
    if (menuPage == MenuPage::Online) { OnlineActivate(); glutPostRedisplay(); return; }
    if (menuPage == MenuPage::Main) {
        switch (mainMenuSel) {
            case MAIN_LOOK_STOP: MenuSetLook(!RichActive()); break; // Enter on the Look group toggles it (the setting rows' Enter = adjust precedent)
            case MAIN_NEW_GAME_STOP: menuPage = MenuPage::NewGame; break;
            case MAIN_ONLINE_STOP: menuPage = MenuPage::Online; OnlineSelectionReset(); break;
            case MAIN_LOAD_PGN_STOP: {
                if (OnlineSessionActive()) { SetGameStatus(GS_ONLINE_LOCKED); break; } // session owns the game (1A/1B)
                // Batch 2B (L3/D6): AI turns off only AFTER a
                // successful menu load; a failure changes nothing
                // (aiEnabled/aiPending exactly as before, so a kept
                // AI-to-move game still gets its move), and the
                // pawn post names the actual failure family
                PgnLoadResult loadResult = LoadPGN();
                if (loadResult == PgnLoadResult::Loaded) {
                    aiEnabled = false;
                    aiPending = false;
                    aiAfterAnim = false;
                    aiWait = 0.0f;
                    paused = false; PawnStatusDismiss(); ui = UI_GAME;
                } else if (loadResult == PgnLoadResult::NotFound) {
                    PawnStatusPost(POST_PGN_NOT_FOUND);
                } else if (loadResult != PgnLoadResult::OnlineLocked) {
                    PawnStatusPost(POST_PGN_LOAD_FAILED);
                }
                break;
            }
            case MAIN_SETTINGS_STOP: settingsReturn = 0; settingsSel = 0; ui = UI_SETTINGS; PawnNoteSettingsFocus(UI_SETTINGS, 0); break; // the page opens on row 0: the initial focus is a focus event (the guide's seam)
            case MAIN_GRAPHICS_STOP: graphicsReturn = 0; graphicsSel = 0; ui = UI_GRAPHICS; PawnNoteSettingsFocus(UI_GRAPHICS, 0); break;
            case MAIN_CONTROLS_STOP: controlsReturn = 0; ui = UI_CONTROLS; break;
            case MAIN_QUIT_STOP: OnlineShutdown(); ShutdownGame(); exit(0); break; // the central shutdown (display restoration + AI) runs on every quit path
            case MAIN_MUSIC_STOP: MusicStepTrack(1); break; // Enter advances to the next track, like the setting rows
        }
    } else {
        switch (newGameSel) {
            case NG_PLAY_AI_STOP: StartGame(true); PawnNoteFreshGame(); break; // the recorder's arming note rides the ACTION (Stage 3): StartGame itself stays note-free, so the test driver starting through it never arms
            case NG_TWO_PLAYERS_STOP: StartGame(false); PawnNoteFreshGame(); break;
            case NG_DIFFICULTY_STOP: case NG_PLAY_AS_STOP: case NG_TIME_CONTROL_STOP: case NG_THEME_STOP: case NG_SCENE_STOP: MenuAdjust(1); break;
            case NG_BACK_STOP: menuPage = MenuPage::Main; break;
        }
    }
    glutPostRedisplay();
}

// Batch 1D two-step Leave confirmation (unfinished game
// only): first activation arms the row with the consequence,
// second leaves. Esc, a focus change, or any session-state
// change disarms - a stale confirmation must never turn an
// unrelated later activation into a Leave. Keyboard and mouse
// share PauseActivate/OnlineActivate, so neither bypasses it.
// Finished/Hosting/Connecting/WaitingStart/Failed leave
// immediately (no active game to abandon).
static bool gLeaveArmed = false;
static bool gLeaveArmViaMode = false;  // armed from Mode row (1D fix)
static int gLeaveArmSig = -1;
static int LeaveStateSig() {
    if (!OnlineSessionActive()) return -1;
    return (int(gOnline.role) * 100000) +
           (int(gOnline.phase) * 10000) +
           (int(gOnline.status) * 100) +
           (int(gOnline.peerState) * 10) +
           (gOnline.reconnecting ? 2 : 0) +
           (gOnline.peerGone ? 1 : 0) +
           (gameOver ? 500000 : 0);
}
static bool LeaveConfirmArmed() {
    if (!gLeaveArmed) return false;
    if (LeaveStateSig() != gLeaveArmSig) {
        gLeaveArmed = false; gLeaveArmViaMode = false;  // disarm
        return false;
    }
    return true;
}
static void LeaveDisarm() { gLeaveArmed = false; gLeaveArmViaMode = false; }
// True when the session was actually left. Callers finish
// their own navigation (pause -> menu, online page -> rows).
static bool OnlineLeaveActivate() {
    bool unfinished = OnlineActive() && !gameOver &&
        (gOnline.phase == OnlinePhase::InGame ||
         gOnline.phase == OnlinePhase::PeerGone);
    if (unfinished && !LeaveConfirmArmed()) {
        gLeaveArmed = true;
        gLeaveArmSig = LeaveStateSig();
        glutPostRedisplay();
        return false;
    }
    LeaveDisarm();
    OnlineShutdown();  // restores preferences (1D), burns secret
    return true;
}
static string OnlineLeaveLabel() {
    return UiString(LeaveConfirmArmed() ? UIS_ON_LEAVE_CONFIRM
                                        : UIS_ON_LEAVE);
}

// Role-specific PeerGone HUD status (1C): the joiner is told
// where Reconnect lives; the host - who has no Reconnect
// action - sees the wait and how long it has lasted. Every
// status follows the role, Desync included (1C fix round:
// the host was previously told to choose Reconnect). The
// elapsed buffer is sized for the Arabic payload (byte-length
// audit: format + "59:59" << 256).
string OnlinePeerGoneHudText(uint64_t nowMs) {
    auto waitingElapsed = [&]() -> string {
        uint64_t goneMs = gOnline.peerGoneSinceMs
            ? nowMs - gOnline.peerGoneSinceMs : 0;
        char eb[256], tb[32];
        snprintf(tb, sizeof(tb), "%llu:%02llu",
                 (unsigned long long)(goneMs / 60000),
                 (unsigned long long)((goneMs / 1000) % 60));
        snprintf(eb, sizeof(eb), UiString(UIS_ON_WAITING_ELAPSED), tb);
        return eb;
    };
    if (gOnline.status == OnlineStatus::Syncing)
        return UiString(UIS_ON_SYNCING);
    if (gOnline.status == OnlineStatus::Reconnecting)
        return UiString(UIS_ON_RECONNECTING);
    if (gOnline.status == OnlineStatus::LegacySession)
        return UiString(UIS_ON_LEGACY);
    if (gOnline.status == OnlineStatus::HostEnded)
        return UiString(UIS_ON_HOST_ENDED);  // final (1D D4b):
                                             // no Reconnect lie
    if (gOnline.status == OnlineStatus::PeerLeft)
        return UiString(UIS_ON_PEER_LEFT);
    bool finished = gOnline.phase == OnlinePhase::Finished;
    string finPrefix = finished
        ? string(UiString(UIS_ON_GAME_FINISHED)) + " - " : "";
    if (gOnline.status == OnlineStatus::Desync) {
        if (gOnline.role == OnlineRole::Joiner)
            return finPrefix + UiString(UIS_ON_DESYNC) + " - " +
                   UiString(UIS_ON_PEER_GONE_JOINER);
        return finPrefix + UiString(UIS_ON_DESYNC) + " - " +
               waitingElapsed();
    }
    if (gOnline.role == OnlineRole::Joiner) {
        // Surface the last attempt's failure reason (1C note,
        // 1D): AuthFailed/ConnectFailed/Rejected prepended to
        // the Reconnect instruction; a clean disconnect keeps
        // the generic text.
        const char* reason = nullptr;
        if (gOnline.status == OnlineStatus::AuthFailed)
            reason = UiString(UIS_ON_AUTH_FAILED);
        else if (gOnline.status == OnlineStatus::ConnectFailed)
            reason = UiString(UIS_ON_CONNECT_FAILED);
        else if (gOnline.status == OnlineStatus::Rejected)
            reason = UiString(UIS_ON_REJECTED);
        if (reason)
            return finPrefix + reason + " - " +
                   UiString(UIS_ON_PEER_GONE_JOINER);
        return finPrefix + UiString(UIS_ON_PEER_GONE_JOINER);
    }
    return finPrefix + waitingElapsed();
}

// A disconnected joiner who may still Reconnect - live or
// terminal (1D: connection recovery outranks the terminal
// label; the host may still owe a terminal SYNC/ack). Never
// after an intentional final Leave.
static bool JoinerReconnectOffered() {
    return OnlineActive() && gOnline.role == OnlineRole::Joiner &&
           gOnline.peerGone &&
           gOnline.status != OnlineStatus::HostEnded &&
           gOnline.status != OnlineStatus::LegacySession &&
           (gOnline.phase == OnlinePhase::PeerGone ||
            gOnline.phase == OnlinePhase::Finished);
}

// Batch 3B-interaction (C5/C10): pause selection is tracked by
// row IDENTITY, not index. Row 4 changes identity between
// Restart / Reconnect / Reconnecting / information variants and
// row 5 between Main Menu / Leave; when the selected identity
// disappears the selection falls back to the first actionable
// row - it never silently becomes the new action in that slot,
// and information rows are never selectable (no dead Enter).
enum PauseRowId { PR_RESUME, PR_SETTINGS, PR_GRAPHICS, PR_CONTROLS,
                  PR_RESTART, PR_RECONNECT, PR_RECONNECTING,
                  PR_INFO_FINISHED, PR_INFO_LEGACY, PR_INFO_RETIRED,
                  PR_MAIN_MENU, PR_LEAVE, PR_QUIT };
static int PauseRowIdentity(int i) {
    if (i == PAUSE_RESTART_ROW) {
        if (JoinerReconnectOffered())
            return gOnline.reconnecting ? PR_RECONNECTING : PR_RECONNECT;
        if (OnlineActive() && gOnline.phase == OnlinePhase::Finished) return PR_INFO_FINISHED;
        if (OnlineActive() && gOnline.status == OnlineStatus::LegacySession) return PR_INFO_LEGACY;
        if (gOnline.remoteRetired && gOnline.phase == OnlinePhase::Failed) return PR_INFO_RETIRED;
        return PR_RESTART;
    }
    if (i == PAUSE_MAIN_MENU_ROW) return OnlineSessionActive() ? PR_LEAVE : PR_MAIN_MENU;
    return i == PAUSE_RESUME_ROW ? PR_RESUME : i == PAUSE_SETTINGS_ROW ? PR_SETTINGS : i == PAUSE_GRAPHICS_ROW ? PR_GRAPHICS
         : i == PAUSE_CONTROLS_ROW ? PR_CONTROLS : PR_QUIT;
}
bool PauseRowActionable(int i) {
    if (i < 0 || i >= PAUSE_ROWS) return false;
    int id = PauseRowIdentity(i);
    return id != PR_INFO_FINISHED && id != PR_INFO_LEGACY &&
           id != PR_INFO_RETIRED && id != PR_RECONNECTING;
}
static std::vector<int> gPauseLastIds;
static int gPauseSelId = -1;
void PauseSyncSelection() {
    std::vector<int>& lastIds = gPauseLastIds;
    int& selId = gPauseSelId;
    std::vector<int> ids;
    for (int i = 0; i < PAUSE_ROWS; i++) ids.push_back(PauseRowIdentity(i));
    if (ids == lastIds) {
        // No phase change: adopt the index (handlers/tests move
        // it directly), unless it sits on an information row.
        if (PauseRowActionable(pauseSel)) { selId = ids[pauseSel]; return; }
    } else {
        CentreArmResetForced(); // state change disarms centre-click (C9), even mid-gate
        for (int i = 0; i < PAUSE_ROWS; i++)
            if (ids[i] == selId && PauseRowActionable(i)) {
                pauseSel = i; lastIds = ids; return;
            }
    }
    for (int i = 0; i < PAUSE_ROWS; i++)
        if (PauseRowActionable(i)) { pauseSel = i; selId = ids[i]; break; }
    lastIds = ids;
}

string PauseRowLabel(int i) {
    // Unsized on purpose (Batch 4A, M11/D3): a [PAUSE_ROWS]
    // array would silently value-initialise a missing label
    // to UIS_PAUSE_RESUME; the assert makes a grown PAUSE_ROWS
    // without a new label a compile error instead.
    static const UiStrId L[] = {UIS_PAUSE_RESUME, UIS_MENU_SETTINGS, UIS_MENU_GRAPHICS, UIS_MENU_CONTROLS, UIS_PAUSE_RESTART, UIS_PAUSE_MAIN_MENU, UIS_MENU_QUIT};
    static_assert(sizeof(L) / sizeof(L[0]) == PAUSE_ROWS,
                  "Pause label table must have exactly PAUSE_ROWS entries");
    if (i < 0 || i >= PAUSE_ROWS) return "";
    // The connected-game exit says what it does (Batch 1A
    // contract): leaving the session, not just "Main Menu".
    // Row 5 is the SINGLE Leave action (1D D2); while armed
    // it carries the confirmation consequence instead.
    if (i == PAUSE_MAIN_MENU_ROW && OnlineSessionActive()) return OnlineLeaveLabel();
    // Batch 1C (H2) + 1D: the Restart row becomes Reconnect
    // for a disconnected joiner - even when terminal. During
    // an attempt it reports progress; the host never gets it.
    if (i == PAUSE_RESTART_ROW && JoinerReconnectOffered())
        return UiString(gOnline.reconnecting ? UIS_ON_RECONNECTING
                                             : UIS_ON_RECONNECT);
    // Finished (connected, or host awaiting): row 4 is a
    // non-interactive information row, never a second Leave
    // and never a Restart the firewall would refuse (1D).
    if (i == PAUSE_RESTART_ROW && OnlineActive() &&
        gOnline.phase == OnlinePhase::Finished)
        return UiString(UIS_ON_GAME_FINISHED);
    // LegacySession (PeerGone): explanation, never Reconnect
    // or a Restart the firewall would refuse (1D fix).
    if (i == PAUSE_RESTART_ROW && OnlineActive() &&
        gOnline.status == OnlineStatus::LegacySession)
        return UiString(UIS_ON_LEGACY);
    // Remotely retired unfinished game (Failed+remoteRetired):
    // final-departure information row, not Restart (1D fix).
    if (i == PAUSE_RESTART_ROW && gOnline.remoteRetired &&
        gOnline.phase == OnlinePhase::Failed)
        return UiString(gOnline.status == OnlineStatus::PeerLeft
                            ? UIS_ON_PEER_LEFT
                            : UIS_ON_HOST_ENDED);
    return UiString(L[i]);
}

void PauseActivate() {
    PauseSyncSelection(); // late Enter reconciles identity first (C10)
    CentreArmReset();
    if (!PauseRowActionable(pauseSel)) return;
    if (pauseSel != PAUSE_MAIN_MENU_ROW) LeaveDisarm();  // acting elsewhere disarms
    switch (pauseSel) {
        case PAUSE_RESUME_ROW: paused = false; break;
        case PAUSE_SETTINGS_ROW: settingsReturn = 1; settingsSel = 0; ui = UI_SETTINGS; PawnNoteSettingsFocus(UI_SETTINGS, 0); break; // the initial focus, from the Pause route too
        case PAUSE_GRAPHICS_ROW: graphicsReturn = 1; graphicsSel = 0; ui = UI_GRAPHICS; PawnNoteSettingsFocus(UI_GRAPHICS, 0); break;
        case PAUSE_CONTROLS_ROW: controlsReturn = 1; ui = UI_CONTROLS; break;
        case PAUSE_RESTART_ROW:
            if (JoinerReconnectOffered()) {
                if (!gOnline.reconnecting) { OnlineReconnect(); paused = false; }
                break;  // attempt in progress: no duplicate (D2)
            }
            if (OnlineActive() &&
                gOnline.phase == OnlinePhase::Finished)
                break;  // information row: does nothing (1D)
            if (OnlineActive() &&
                gOnline.status == OnlineStatus::LegacySession)
                break;  // legacy explanation row (1D fix)
            if (gOnline.remoteRetired &&
                gOnline.phase == OnlinePhase::Failed)
                break;  // final-departure info row (1D fix)
            if (OnlineSessionActive()) { paused = false; Restart(); break; } // refused at the boundary; the locked status shows in game (1B)
            Restart(); PawnNoteFreshGame(); paused = false; break; // Restart keeps the current mode: the note re-snapshots it (Stage 3's caller audit)
        case PAUSE_MAIN_MENU_ROW:
            if (OnlineSessionActive()) {
                if (!OnlineLeaveActivate()) break;  // armed; stay
            }
            paused = false; menuPage = MenuPage::Main; ui = UI_MENU;
            break; // the main menu always reopens on its Main page; any live session (not only InGame) ends explicitly here
        case PAUSE_QUIT_ROW: OnlineShutdown(); ShutdownGame(); exit(0); break; // the central shutdown (display restoration + AI) runs on every quit path
    }
    glutPostRedisplay();
}

// ---------------- Online page (Phase B) ----------------
// One page, two modes (Host / Join), its rows driven entirely by
// the manager's state (online_game.h). Text entry is a small
// modal state on the Name / Code / Port rows: Enter opens it,
// Enter commits, Esc cancels, Ctrl+V pastes.
static int onlineMode = 0;        // 0 host, 1 join
static int onlineColour = 0;      // 0 white, 1 black, 2 random
static int onlineTcChoice = 1;    // kOnlineTcNames index
static int onlinePort = 51820;
static int onlinePublic = 1;      // host: 1 internet, 0 same network
static string onlineManualIp;     // host: manual public IP ("" = auto)
static string joinName = "Player";
static string joinCodeText;
static int editField = -1;        // 0 name, 1 code, 2 port, 3 public IP
static string editBuf;

// The UI's copies of the connect code carry the session
// secret in text form; they die with the session, burned
// over their full capacity (backspaced tails included), not
// merely cleared (Batch 1A, audit M4).
static void BurnUiString(string& s) {
    // Expand over the full capacity (backspaced tails
    // included), burn with the project's secure wipe, then
    // release. Defence in depth, not a portable guarantee.
    if (s.capacity() > 0) {
        s.assign(s.capacity(), '\0');
        CryptoBurn(s.data(), s.size());
    }
    s.clear();
    s.shrink_to_fit();
}
static void OnlineUiWipeSecrets() {
    BurnUiString(joinCodeText);
    BurnUiString(editBuf);
    editField = -1;
}
// Central-shutdown entry point (Batch 1A fix round, M4):
// ShutdownGame calls this so the UI-owned secret copies are
// burned on the window-close path too, not only on the
// Online page's own exits.
void OnlineUiShutdown() { OnlineUiWipeSecrets(); }
static string onlineFlash;
static int onlineFlashUntilMs = 0;

// Mode switch is a Leave route while a session owns an
// unfinished game (1D fix): it shares the two-step
// confirmation, and the mode flips only after the second
// activation actually leaves. Finished/Failed/hosting/
// connecting keep immediate exit. Arming via Mode shows the
// consequence on the Mode row itself.
static bool ModeSwitchActivate() {
    bool unfinished = OnlineActive() && !gameOver &&
        (gOnline.phase == OnlinePhase::InGame ||
         gOnline.phase == OnlinePhase::PeerGone);
    if (unfinished && !OnlineLeaveActivate()) {
        gLeaveArmViaMode = true;
        return false;  // armed; session and mode unchanged
    }
    if (!unfinished) OnlineShutdown();
    OnlineUiWipeSecrets();
    onlineMode = onlineMode == 0 ? 1 : 0;
    OnlineSelectionReset();
    return true;
}

enum OnRow { ON_MODE, ON_COLOUR, ON_TC, ON_PORT, ON_CONN, ON_PUBIP,
             ON_START_HOSTING, ON_CODE,
             ON_STATUS, ON_PEER, ON_START_GAME, ON_REJECT, ON_CANCEL,
             ON_NAME, ON_CODE_EDIT, ON_CONNECT, ON_RECONNECT, ON_LEAVE, ON_BACK,
             ON_COUNT }; // Batch 4C (L18): enumeration sentinel - not a row

// Batch 4A (H7/D4): the row lists are named compile-time
// tables and OnlineRows() returns copies of them, so the
// shell capacity below derives from the SAME definitions the
// page actually shows - never a detached literal. Adding a
// row to any list grows ONLINE_MAX_ROWS (and the shell
// capacity) with it; the phase x role test enumerates every
// combination against the capacity.
static constexpr OnRow kOnlineHostHostingRows[] = {ON_MODE, ON_CODE, ON_STATUS, ON_CANCEL};
static constexpr OnRow kOnlineHostPeerWaitingRows[] = {ON_MODE, ON_CODE, ON_PEER, ON_START_GAME, ON_REJECT, ON_CANCEL};
static constexpr OnRow kOnlineModeStatusCancelRows[] = {ON_MODE, ON_STATUS, ON_CANCEL};
static constexpr OnRow kOnlineModeStatusLeaveRows[] = {ON_MODE, ON_STATUS, ON_LEAVE};
static constexpr OnRow kOnlineModeStatusReconnectLeaveRows[] = {ON_MODE, ON_STATUS, ON_RECONNECT, ON_LEAVE};
static constexpr OnRow kOnlineHostSetupPublicRows[] = {ON_MODE, ON_COLOUR, ON_TC, ON_PORT, ON_CONN, ON_PUBIP, ON_START_HOSTING, ON_BACK};
static constexpr OnRow kOnlineHostSetupLanRows[] = {ON_MODE, ON_COLOUR, ON_TC, ON_PORT, ON_CONN, ON_START_HOSTING, ON_BACK};
static constexpr OnRow kOnlineJoinSetupRows[] = {ON_MODE, ON_NAME, ON_CODE_EDIT, ON_CONNECT, ON_STATUS, ON_BACK};

template <size_t N>
static std::vector<OnRow> OnlineRowList(const OnRow (&rows)[N]) {
    return std::vector<OnRow>(rows, rows + N);
}

constexpr int OnlineMaxOf(int a, int b) { return a > b ? a : b; }
constexpr int ONLINE_MAX_ROWS = OnlineMaxOf(
    OnlineMaxOf((int)(sizeof(kOnlineHostHostingRows) / sizeof(OnRow)),
                (int)(sizeof(kOnlineHostPeerWaitingRows) / sizeof(OnRow))),
    OnlineMaxOf(
        OnlineMaxOf((int)(sizeof(kOnlineModeStatusCancelRows) / sizeof(OnRow)),
                    (int)(sizeof(kOnlineModeStatusLeaveRows) / sizeof(OnRow))),
        OnlineMaxOf(
            OnlineMaxOf((int)(sizeof(kOnlineModeStatusReconnectLeaveRows) / sizeof(OnRow)),
                        (int)(sizeof(kOnlineHostSetupPublicRows) / sizeof(OnRow))),
            OnlineMaxOf((int)(sizeof(kOnlineHostSetupLanRows) / sizeof(OnRow)),
                        (int)(sizeof(kOnlineJoinSetupRows) / sizeof(OnRow))))));

static std::vector<OnRow> OnlineRows() {
    // Session ownership (Batch 1A contract): while a session
    // is live there is no Back row - Back must never return
    // to the main menu with a session running invisibly under
    // it (audit H4). The way out is the explicit Cancel/Leave
    // row (or the Mode switch, which tears down first).
    using P = OnlinePhase;
    if (onlineMode == 0) {
        if (gOnline.role == OnlineRole::Host) {
            switch (gOnline.phase) {
                case P::Hosting: return OnlineRowList(kOnlineHostHostingRows);
                case P::PeerWaiting: return OnlineRowList(kOnlineHostPeerWaitingRows);
                case P::PeerGone: return OnlineRowList(kOnlineModeStatusCancelRows);
                case P::InGame: return OnlineRowList(kOnlineModeStatusLeaveRows);
                case P::Finished: return OnlineRowList(kOnlineModeStatusLeaveRows);
                case P::Failed: return OnlineRowList(kOnlineModeStatusLeaveRows);
                default: break;
            }
        }
        if (onlinePublic) return OnlineRowList(kOnlineHostSetupPublicRows);
        return OnlineRowList(kOnlineHostSetupLanRows);
    }
    if (gOnline.role == OnlineRole::Joiner) {
        switch (gOnline.phase) {
            case P::Connecting: case P::WaitingStart: return OnlineRowList(kOnlineModeStatusLeaveRows);
            case P::PeerGone:
                // LegacySession is final: explanation + Leave,
                // no Reconnect (1C code 6, 1D fix).
                if (gOnline.status == OnlineStatus::LegacySession)
                    return OnlineRowList(kOnlineModeStatusLeaveRows);
                return OnlineRowList(kOnlineModeStatusReconnectLeaveRows);
            case P::InGame: return OnlineRowList(kOnlineModeStatusLeaveRows);
            case P::Finished:
                // Reconnect only while recovery is still owed;
                // after HostEnded/Legacy it would be a lie.
                if (gOnline.peerGone &&
                    gOnline.status != OnlineStatus::HostEnded &&
                    gOnline.status != OnlineStatus::LegacySession)
                    return OnlineRowList(kOnlineModeStatusReconnectLeaveRows);
                return OnlineRowList(kOnlineModeStatusLeaveRows);
            case P::Failed: return OnlineRowList(kOnlineModeStatusLeaveRows);
            default: break;
        }
    }
    return OnlineRowList(kOnlineJoinSetupRows);
}

// Batch 3B-interaction (C5/C10): information rows (status,
// peer) and an in-progress Reconnect are visible but never
// selectable - hover, click and keyboard all skip them, so
// Enter can never land on a dead row. Selection is tracked by
// OnRow identity across phase changes: if the selected row
// disappears (Connect -> Connecting rows, Start hosting ->
// Hosting rows, PeerWaiting -> InGame, ...), the selection
// falls back to the FIRST actionable row, never clamping onto
// whatever action inherited the old index (Connect must never
// silently become Leave).
static bool OnlineRowActionable(OnRow r) {
    if (r == ON_STATUS || r == ON_PEER) return false;
    if (r == ON_RECONNECT && gOnline.reconnecting) return false;
    return true;
}
static int OnlineEditRowId() {
    return editField == 0 ? (int)ON_NAME : editField == 1 ? (int)ON_CODE_EDIT
         : editField == 2 ? (int)ON_PORT : editField == 3 ? (int)ON_PUBIP : -1;
}
static std::vector<int> gOnlineLastRows;
static int gOnlineSelId = -1;
static void OnlineSelectionReset() {
    onlineSel = 0; gOnlineSelId = -1; gOnlineLastRows.clear(); CentreArmResetForced();
}
void OnlineSyncSelection() {
    std::vector<int>& lastRows = gOnlineLastRows;
    int& selId = gOnlineSelId;
    std::vector<OnRow> rows = OnlineRows();
    std::vector<int> ids;
    // Actionability rides in the signature: Reconnect turning
    // into in-progress progress changes no row list, but the
    // selected identity still vanishes (C10).
    for (OnRow r : rows) ids.push_back((int)r * 2 + (OnlineRowActionable(r) ? 1 : 0));
    if (ids == lastRows) {
        if (onlineSel >= 0 && onlineSel < (int)rows.size() &&
            OnlineRowActionable(rows[onlineSel])) { selId = (int)rows[onlineSel]; return; }
    } else {
        CentreArmResetForced(); // phase/row-set change disarms (C9), even when the gate click caused it
        // An edit whose row vanished in the transition cancels
        // without committing (the value it edited is gone).
        int er = OnlineEditRowId();
        if (er >= 0) {
            bool present = false;
            for (OnRow r : rows) if ((int)r == er) present = true;
            if (!present) { BurnUiString(editBuf); editField = -1; }
        }
        for (int i = 0; i < (int)rows.size(); i++)
            if ((int)rows[i] == selId && OnlineRowActionable(rows[i])) {
                onlineSel = i; lastRows = ids; return;
            }
    }
    for (int i = 0; i < (int)rows.size(); i++)
        if (OnlineRowActionable(rows[i])) { onlineSel = i; selId = (int)rows[i]; break; }
    lastRows = ids;
}
bool MenuStopActionable(int stop) {
    if (menuPage == MenuPage::Main) return stop >= 0 && stop <= MAIN_MUSIC_STOP;
    if (menuPage == MenuPage::NewGame) return stop >= 0 && stop < NEWGAME_STOPS;
    std::vector<OnRow> rows = OnlineRows();
    return stop >= 0 && stop < (int)rows.size() && OnlineRowActionable(rows[stop]);
}
static int OnlineRowIdAt(int stop) {
    std::vector<OnRow> rows = OnlineRows();
    return (stop >= 0 && stop < (int)rows.size()) ? (int)rows[stop] : -1;
}

int OnlineStopCount() {
    OnlineSyncSelection();
    return (int)OnlineRows().size();
}

static string OnlineStatusText() {
    using S = OnlineStatus;
    switch (gOnline.status) {
        case S::HostingWait: return UiString(UIS_ON_WAITING_PEER);
        case S::UpnpFailed: return UiString(UIS_ON_UPNP_FAIL);
        case S::ManualForward: return UiString(UIS_ON_MANUAL_FWD);
        case S::AddrMismatch: return UiString(UIS_ON_ADDR_MISMATCH);
        case S::CgnatWarning: return UiString(UIS_ON_CGNAT);
        case S::PeerWaiting: return UiString(UIS_ON_WAITING_PEER);
        case S::Connecting: case S::WaitingStart: return UiString(UIS_ON_WAITING_START);
        case S::Connected: return UiString(UIS_ON_CONNECTED);
        case S::PeerGone: return UiString(UIS_ON_PEER_GONE);
        case S::Reconnecting: return UiString(UIS_ON_RECONNECTING);
        case S::Syncing: return UiString(UIS_ON_SYNCING);
        case S::LegacySession: return UiString(UIS_ON_LEGACY);
        case S::BadCode: return UiString(UIS_ON_BAD_CODE);
        case S::ConnectFailed: return UiString(UIS_ON_CONNECT_FAILED);
        case S::AuthFailed: return UiString(UIS_ON_AUTH_FAILED);
        case S::Rejected: return UiString(UIS_ON_REJECTED);
        case S::PeerLeft: return UiString(UIS_ON_PEER_LEFT);
        case S::GameFinished: return UiString(UIS_ON_FINISHED_LEAVE);
        case S::Desync: return UiString(UIS_ON_DESYNC);
        case S::HostEnded: return UiString(UIS_ON_HOST_ENDED);
        case S::Clear: return ""; // the one legitimately empty status
        case S::Count: return ""; // sentinel, never a status
        default: return "";
    }
}

// Batch 4C (L18): label by row IDENTITY, so the enumeration test
// can sweep every OnRow value - including rows no current phase
// shows - and a new row without a label fails the suite.
static string OnlineRowLabelFor(OnRow row) {
    switch (row) {
        case ON_MODE:
            if (gLeaveArmViaMode && LeaveConfirmArmed())
                return string(UiString(UIS_ON_LEAVE_CONFIRM));
            return string(UiString(UIS_ON_MODE)) + ": " + UiString(onlineMode == 0 ? UIS_ON_HOST : UIS_ON_JOIN);
        case ON_COLOUR: return string(UiString(UIS_NG_PLAY_AS)) + ": " + UiString(onlineColour == 0 ? UIS_VAL_WHITE : onlineColour == 1 ? UIS_VAL_BLACK : UIS_ON_RANDOM);
        case ON_TC: return string(UiString(UIS_NG_TIME_CONTROL)) + ": " + (onlineTcChoice == 0 ? string(UiString(UIS_VAL_NO_CLOCK)) : string(kOnlineTcNames[onlineTcChoice]));
        case ON_PORT: return string(UiString(UIS_ON_PORT)) + ": " + (editField == 2 ? editBuf + "_" : std::to_string(onlinePort));
        case ON_CONN: return string(UiString(UIS_ON_CONNECTION)) + ": " + UiString(onlinePublic ? UIS_ON_PUBLIC : UIS_ON_LAN);
        case ON_PUBIP: return string(UiString(UIS_ON_PUBLIC_IP)) + ": " + (editField == 3 ? editBuf + "_" : onlineManualIp.empty() ? string(UiString(UIS_ON_AUTOMATIC)) : onlineManualIp);
        case ON_START_HOSTING: return UiString(UIS_ON_START_HOSTING);
        case ON_CODE: return string(UiString(UIS_ON_CODE)) + ": " + gOnline.connectCode;
        case ON_STATUS: return OnlineStatusText();
        case ON_PEER: return string(UiString(UIS_ON_OPPONENT)) + ": " + gOnline.peerName;
        case ON_START_GAME: return UiString(UIS_ON_START_GAME);
        case ON_REJECT: return UiString(UIS_ON_REJECT);
        case ON_CANCEL: return LeaveConfirmArmed()
            ? string(UiString(UIS_ON_LEAVE_CONFIRM))
            : string(UiString(UIS_ON_CANCEL_HOSTING));
        case ON_NAME: return string(UiString(UIS_ON_NAME)) + ": " + (editField == 0 ? editBuf + "_" : joinName);
        case ON_CODE_EDIT: return string(UiString(UIS_ON_CODE)) + ": " + (editField == 1 ? editBuf + "_" : joinCodeText);
        case ON_CONNECT: return UiString(UIS_ON_CONNECT);
        case ON_RECONNECT: return UiString(gOnline.reconnecting ? UIS_ON_RECONNECTING : UIS_ON_RECONNECT);
        case ON_LEAVE: return OnlineLeaveLabel();
        case ON_BACK: return UiString(UIS_BACK);
        case ON_COUNT: return ""; // sentinel, never a row
    }
    return "";
}

string OnlineRowLabel(int i) {
    std::vector<OnRow> rows = OnlineRows();
    if (i < 0 || i >= (int)rows.size()) return "";
    return OnlineRowLabelFor(rows[i]);
}

bool OnlineRowIsSetting(int i) {
    std::vector<OnRow> rows = OnlineRows();
    if (i < 0 || i >= (int)rows.size()) return false;
    OnRow r = rows[i];
    return r == ON_MODE || r == ON_COLOUR || r == ON_TC || r == ON_PORT || r == ON_CONN;
}

static bool OnlineCommitEdit(); // defined with the edit machinery below
void OnlineAdjust(int dir) {
    OnlineSyncSelection();
    // Mouse arrow-zone adjustment while an edit is open follows
    // the same commit-first policy as activating another row
    // (C8 fix round): a valid edit commits, then the adjustment
    // happens; a rejected edit stays open with its reason flash
    // and the setting is unchanged. Keyboard arrows never reach
    // here while editing (OnSpecial swallows them), and
    // OnlineActivate has already committed before adjusting.
    if (editField >= 0 && !OnlineCommitEdit()) return;
    std::vector<OnRow> rows = OnlineRows();
    if (onlineSel < 0 || onlineSel >= (int)rows.size()) return;
    if (!OnlineRowActionable(rows[onlineSel])) return;
    arrowPopRow = onlineSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
    switch (rows[onlineSel]) {
        case ON_MODE: ModeSwitchActivate(); break;
        case ON_COLOUR: onlineColour = (onlineColour + dir + 3) % 3; break;
        case ON_TC: onlineTcChoice = (onlineTcChoice + dir + ONLINE_TC_COUNT) % ONLINE_TC_COUNT; break;
        case ON_PORT: onlinePort += dir; if (onlinePort < 1024) onlinePort = 1024; if (onlinePort > 65535) onlinePort = 65535; break;
        case ON_CONN: onlinePublic = onlinePublic ? 0 : 1; break;
        default: break;
    }
    glutPostRedisplay();
}

// Batch 3B-interaction (C8): text editing is scalar-aware.
// Caps are Unicode scalar counts (name 24, the wire validator's
// limit) with a byte ceiling beside them (name 96 = 24 four-byte
// scalars, plus the terminator the std::string carries) - never
// a byte cap masquerading as a character cap, which made a
// legal 24-scalar Arabic name untypeable. Backspace removes a
// whole scalar. Paste is validated and trimmed to the same
// caps. A rejected commit keeps the edit open with the text
// intact and flashes the reason; nothing silently reverts.
static string gEditPending; // incomplete UTF-8 sequence from byte-wise key delivery
static void OnlineFlash(UiStrId id) {
    onlineFlash = UiString(id);
    onlineFlashUntilMs = glutGet(GLUT_ELAPSED_TIME) + 2500;
    glutPostRedisplay();
}
static bool Utf8DecodeAt(const string& s, size_t pos, uint32_t& cp, size_t& len) {
    unsigned char c = (unsigned char)s[pos];
    if (c < 0x80) { cp = c; len = 1; return true; }
    int need; uint32_t minv;
    if ((c & 0xE0) == 0xC0) { need = 2; cp = c & 0x1F; minv = 0x80; }
    else if ((c & 0xF0) == 0xE0) { need = 3; cp = c & 0x0F; minv = 0x800; }
    else if ((c & 0xF8) == 0xF0) { need = 4; cp = c & 0x07; minv = 0x10000; }
    else return false;
    if (pos + (size_t)need > s.size()) return false;
    for (int i = 1; i < need; i++) {
        unsigned char cc = (unsigned char)s[pos + i];
        if ((cc & 0xC0) != 0x80) return false;
        cp = (cp << 6) | (cc & 0x3F);
    }
    if (cp < minv || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
    len = (size_t)need;
    return true;
}
static int Utf8ScalarCount(const string& s, bool* validOut = nullptr) {
    int n = 0; size_t pos = 0;
    while (pos < s.size()) {
        uint32_t cp; size_t len;
        if (!Utf8DecodeAt(s, pos, cp, len)) { if (validOut) *validOut = false; return n; }
        pos += len; n++;
    }
    if (validOut) *validOut = true;
    return n;
}
// Longest valid prefix within both caps. valid=false when the
// input itself is not strict UTF-8 (caller rejects it whole).
static string Utf8TrimToCaps(const string& s, int maxScalars, size_t maxBytes,
                             bool& trimmed, bool& valid) {
    trimmed = false; valid = true;
    size_t pos = 0; int n = 0;
    while (pos < s.size()) {
        uint32_t cp; size_t len;
        if (!Utf8DecodeAt(s, pos, cp, len)) { valid = false; return s.substr(0, pos); }
        if (n >= maxScalars || pos + len > maxBytes) { trimmed = true; break; }
        pos += len; n++;
    }
    if (pos < s.size() && valid) trimmed = true;
    return s.substr(0, pos);
}
static void Utf8PopScalar(string& s) {
    if (s.empty()) return;
    size_t pos = s.size() - 1;
    while (pos > 0 && ((unsigned char)s[pos] & 0xC0) == 0x80) pos--;
    uint32_t cp; size_t len;
    if (Utf8DecodeAt(s, pos, cp, len) && pos + len == s.size()) s.erase(pos);
    else s.pop_back(); // defensive: never leave a partial tail
}
static void EditCaps(int field, int& maxScalars, size_t& maxBytes) {
    maxScalars = field == 0 ? 24 : field == 1 ? 90 : field == 3 ? 15 : 5;
    maxBytes   = field == 0 ? 96 : field == 1 ? 90 : field == 3 ? 15 : 5;
}
static void OnlineOpenEdit(int field, const string& seed) {
    editField = field;
    editBuf = seed;
    // Byte-audited capacity: the largest legal value (24
    // four-byte scalars = 96 bytes) plus terminator headroom,
    // reserved up front so editing never reallocates mid-type.
    if (editBuf.capacity() < 97) editBuf.reserve(97);
    gEditPending.clear();
}
static void OnlineCancelEdit() {
    BurnUiString(editBuf); // the code field carries the secret
    editField = -1;
    gEditPending.clear();
}

// Commits the active text edit, exactly as Enter does. Shared
// by Enter, by paste (a pasted name/code applies directly -
// the owner's direction after his first live test), and by any
// row activation, so Connect / Start hosting can never act on
// a stale uncommitted value. Returns false on rejection: the
// edit stays open, the old value stands, and the flash names
// the reason (C8 - no silent revert).
static bool OnlineCommitEdit() {
    if (editField < 0) return true;
    bool ok = false;
    UiStrId why = UIS_ON_EDIT_INVALID_CHARS;
    if (editField == 0) {
        ok = OnlineValidateName(editBuf);
        why = UIS_ON_EDIT_NAME_INVALID;
        if (ok) joinName = editBuf;
    } else if (editField == 1) {
        string t;
        for (char c : editBuf) if (!isspace((unsigned char)c)) t += c;
        ok = !t.empty() && t.size() <= 90;
        for (char c : t) if ((unsigned char)c < 33 || (unsigned char)c > 126) ok = false;
        why = UIS_ON_EDIT_CODE_INVALID;
        if (ok) joinCodeText = t;
    } else if (editField == 2) {
        ok = !editBuf.empty();
        long v = 0;
        for (char c : editBuf) {
            if (c < '0' || c > '9') { ok = false; break; }
            v = v * 10 + (c - '0');
            if (v > 65535) { ok = false; break; }
        }
        if (ok && v < 1024) ok = false;
        why = UIS_ON_EDIT_PORT_INVALID;
        if (ok) onlinePort = (int)v;
    } else if (editField == 3) {
        ok = editBuf.empty() || OnlineValidIpv4(editBuf);
        why = UIS_ON_EDIT_IP_INVALID;
        if (ok) onlineManualIp = editBuf;
    }
    if (!ok) { OnlineFlash(why); return false; }
    BurnUiString(editBuf);
    editField = -1;
    gEditPending.clear();
    return true;
}

void OnlineActivate() {
    OnlineSyncSelection(); // late Enter reconciles identity first (C10)
    std::vector<OnRow> rows = OnlineRows();
    if (onlineSel < 0 || onlineSel >= (int)rows.size()) return;
    if (!OnlineRowActionable(rows[onlineSel])) return;
    CentreArmReset(); // activation is a state change for C9 arming
    if (editField >= 0) {
        // Activating the row being edited commits and closes;
        // activating any other row commits first and aborts on
        // rejection, so Connect/Start never use a stale value.
        bool sameRow = OnlineEditRowId() == (int)rows[onlineSel];
        if (!OnlineCommitEdit()) return;
        if (sameRow) { glutPostRedisplay(); return; }
        rows = OnlineRows();
        if (onlineSel >= (int)rows.size() || !OnlineRowActionable(rows[onlineSel])) return;
    }
    switch (rows[onlineSel]) {
        case ON_MODE: case ON_COLOUR: case ON_TC: case ON_CONN: OnlineAdjust(1); break;
        case ON_PORT: OnlineOpenEdit(2, std::to_string(onlinePort)); break;
        case ON_PUBIP: OnlineOpenEdit(3, onlineManualIp); break;
        case ON_NAME: OnlineOpenEdit(0, joinName); break;
        case ON_CODE_EDIT: OnlineOpenEdit(1, joinCodeText); break;
        case ON_START_HOSTING: OnlineHostBegin(onlineColour, onlineTcChoice, onlinePort, onlinePublic != 0, onlineManualIp); OnlineSelectionReset(); break;
        case ON_CODE:
            if (OnlineClipboardSet(gOnline.connectCode)) {
                onlineFlash = UiString(UIS_ON_COPIED);
                onlineFlashUntilMs = glutGet(GLUT_ELAPSED_TIME) + 2500;
            }
            break;
        case ON_START_GAME: OnlineHostStartGame(); break;
        case ON_REJECT: OnlineHostRejectPeer(); break;
        case ON_CANCEL:
            // Cancelling a live unfinished game is a Leave and
            // confirms like one (1D); hosting/peer-waiting is
            // immediate. Label stays Stop hosting until armed,
            // then the row label carries the consequence.
            if (OnlineActive() && !gameOver) {
                if (!OnlineLeaveActivate()) break;
            } else OnlineShutdown();
            OnlineUiWipeSecrets(); break;
        case ON_CONNECT:
            // On success the manager owns the secret; the UI
            // copy is burned at once (M4). On failure the typed
            // code stays so the player can correct it.
            if (OnlineJoinBegin(joinCodeText, joinName))
                OnlineUiWipeSecrets();
            break;
        case ON_RECONNECT: OnlineReconnect(); break;
        case ON_LEAVE:
            if (!OnlineLeaveActivate()) break;  // armed; stay
            OnlineUiWipeSecrets(); break;
        case ON_STATUS: case ON_PEER: break;
        case ON_COUNT: break; // sentinel, never a row
        case ON_BACK: menuPage = MenuPage::Main; break;
    }
    OnlineSyncSelection(); // the activation may have changed the phase/rows
    glutPostRedisplay();
}

// Returns true when the key was consumed by text entry. While
// editing, EVERY keyboard key is consumed here (OnSpecial
// swallows arrows/F11 separately): Enter commits, Esc cancels
// back to the committed value, backspace removes one scalar,
// Ctrl+V pastes within the caps, typing appends whole scalars
// (byte-wise UTF-8 delivery is reassembled, never stored raw).
static bool OnlineEditKey(unsigned char key) {
    if (editField < 0) return false;
    int maxScalars; size_t maxBytes;
    EditCaps(editField, maxScalars, maxBytes);
    if (key == 13 || key == '\r') {
        // Keyboard commit/cancel ends the edit the mouse arm
        // opened: disarm, or the next centre click would reopen
        // the editor on the stale arm (C9 fix round). Disarm
        // even on a rejected commit - the keyboard acted.
        CentreArmResetForced();
        OnlineCommitEdit();
    } else if (key == 27) {
        CentreArmResetForced();
        OnlineCancelEdit();
    } else if (key == 8 || key == 127) {
        if (!gEditPending.empty()) gEditPending.clear();
        else Utf8PopScalar(editBuf);
    } else if (key == 22) {  // Ctrl+V
        string clip;
        if (OnlineClipboardGet(clip)) {
            string add;
            for (char c : clip) {
                if (c == '\r' || c == '\n') continue;
                if (editField == 1 && isspace((unsigned char)c)) continue; // codes carry no spaces
                add += c;
            }
            bool trimmed = false, valid = true;
            string cand = Utf8TrimToCaps(editBuf + add, maxScalars, maxBytes, trimmed, valid);
            if (!valid) {
                OnlineFlash(UIS_ON_EDIT_INVALID_CHARS); // rejected whole, buffer untouched
            } else {
                editBuf = cand;
                if (editBuf.capacity() < 97) editBuf.reserve(97);
                // A pasted name/code applies directly - no Enter
                // needed before Connect (the owner's direction).
                if (editField == 0 || editField == 1) {
                    // A paste-commit closes the edit from the
                    // keyboard, so it disarms like Enter does.
                    if (OnlineCommitEdit()) {
                        CentreArmResetForced();
                        if (trimmed) OnlineFlash(UIS_ON_EDIT_TRIMMED);
                    }
                } else if (trimmed) OnlineFlash(UIS_ON_EDIT_TRIMMED);
            }
        }
    } else if (key >= 32 && key < 127) {
        gEditPending.clear();
        bool charsetOk = true;
        if (editField == 2) charsetOk = key >= '0' && key <= '9';
        else if (editField == 3) charsetOk = (key >= '0' && key <= '9') || key == '.';
        else if (editField == 1) charsetOk = key > 32;
        if (!charsetOk) OnlineFlash(UIS_ON_EDIT_INVALID_CHARS);
        else if (Utf8ScalarCount(editBuf) >= maxScalars || editBuf.size() + 1 > maxBytes)
            OnlineFlash(UIS_ON_EDIT_TRIMMED);
        else editBuf += char(key);
    } else if (key >= 128) {
        // Reassemble a multi-byte scalar delivered byte by byte.
        gEditPending += char(key);
        uint32_t cp; size_t len;
        if (Utf8DecodeAt(gEditPending, 0, cp, len)) {
            if (editField != 0) OnlineFlash(UIS_ON_EDIT_INVALID_CHARS);
            else if (Utf8ScalarCount(editBuf) >= maxScalars ||
                     editBuf.size() + gEditPending.size() > maxBytes)
                OnlineFlash(UIS_ON_EDIT_TRIMMED);
            else editBuf += gEditPending;
            gEditPending.clear();
        } else if (gEditPending.size() >= 4 ||
                   ((unsigned char)gEditPending[0] & 0xC0) == 0x80 ||
                   (unsigned char)gEditPending[0] >= 0xF8) {
            gEditPending.clear();
            OnlineFlash(UIS_ON_EDIT_INVALID_CHARS);
        }
        // else: incomplete sequence - wait for its remaining bytes
    }
    glutPostRedisplay();
    return true;
}

// SETTINGS_ROWS is the shared compile-time extent in Staunton.h (Batch 4A, D2).

string SettingsRowLabel(int i) {
    char buf[64];
    switch (i) {
        case 0: snprintf(buf, sizeof(buf), "%d%%", settings.musicVol); return string(UiString(UIS_LBL_MUSIC_VOLUME)) + ": " + buf;
        case 1: snprintf(buf, sizeof(buf), "%d%%", settings.sfxVol); return string(UiString(UIS_LBL_EFFECTS_VOLUME)) + ": " + buf;
        case 2: return string(UiString(UIS_LBL_CAMERA_SPEED)) + ": " + UiString(settings.camSpeed == 0 ? UIS_VAL_SLOW : settings.camSpeed == 1 ? UIS_VAL_NORMAL : UIS_VAL_FAST);
        case 3: return string(UiString(UIS_NG_SCENE)) + ": " + SCENES[settings.scene].name;
        case 4: return string(UiString(UIS_LBL_BOARD_THEME)) + ": " + THEMES[themeIndex].name;
        case 5: return string(UiString(UIS_LBL_UI_ANIMATIONS)) + ": " + UiString(settings.uianim ? UIS_VAL_ON_F : UIS_VAL_OFF_F);
        case 6: case 7: case 8: case 9: case 10: return PawnSettingsRowLabel(i); // the Guider rows are the Pawn's own (pawn.cpp)
        case 11: return UiString(UIS_BACK);
    }
    return "";
}

void SettingsAdjust(int dir) {
    // the Guider rows are not left/right values: the toggle is
    // consent-gated, Reset is a momentary action (Enter/click
    // only), the tour row's arrows only flip its presented
    // Resume/End choice - none of them pass through the value
    // path below
    if (settingsSel >= 6 && settingsSel <= 10) {
        if (settingsSel == 6 && PawnSettingsRowAdjustable(6)) {
            arrowPopRow = settingsSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
            PawnSettingsRowAdjust(6, dir);
        }
        if (settingsSel == 7 && PawnSettingsRowAdjustable(7)) {
            arrowPopRow = settingsSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
            PawnSettingsRowAdjust(7, dir);
        }
        if (settingsSel == 9 && PawnSettingsRowAdjustable(9)) {
            arrowPopRow = settingsSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
            PawnSettingsRowAdjust(9, dir);
        }
        if (settingsSel == 10 && PawnSettingsRowAdjustable(10)) {
            arrowPopRow = settingsSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
            PawnSettingsRowAdjust(10, dir);
        }
        glutPostRedisplay();
        return;
    }
    arrowPopRow = settingsSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
    // Stage 3's fiddle counting reads a before/after fingerprint
    // of the value fields: success is a real in-memory change
    // (decision D5), so a clamped no-op and the volume row's
    // refusal (which reverts inside case 0) never reach the note
    int fpMusic = settings.musicVol, fpSfx = settings.sfxVol, fpCam = settings.camSpeed;
    int fpScene = settings.scene, fpTheme = themeIndex; bool fpAnim = settings.uianim;
    switch (settingsSel) {
        case 0: { // a refused volume reverts the row - displayed and saved stay what the device plays; DrawSettings renders the note, and a later accepted adjustment clears it
            int prevVol = settings.musicVol;
            settings.musicVol = max(0, min(100, settings.musicVol + dir * 5));
            if (!MusicApplyVolume()) { settings.musicVol = prevVol; PawnStatusPost(POST_MUSIC_VOLUME_REFUSED); }
            else PawnStatusDismissIfPost(POST_MUSIC_VOLUME_REFUSED);
            break; }
        case 1: settings.sfxVol = max(0, min(100, settings.sfxVol + dir * 5)); break;
        case 2: settings.camSpeed = (settings.camSpeed + dir + 3) % 3; break;
        case 3: settings.scene = (settings.scene + dir + SCENE_COUNT) % SCENE_COUNT; break;
        case 4: themeIndex = (themeIndex + dir + THEME_COUNT) % THEME_COUNT; break;
        case 5: if (dir != 0) settings.uianim = !settings.uianim; break; // the Graphics bool-row pattern
    }
    if (settings.scene != fpScene) SceneOverrideClear();
    SaveSettingsOrStatus();
    if (settings.musicVol != fpMusic || settings.sfxVol != fpSfx || settings.camSpeed != fpCam
        || settings.scene != fpScene || themeIndex != fpTheme || settings.uianim != fpAnim) {
        PawnNoteFamilyAdjusted();
        PawnNoteGuideChanged(UI_SETTINGS, settingsSel); // §5.1: the guide's change note shadows the fiddle note at exactly its call sites (it is a no-op unless the guide runs)
    }
    glutPostRedisplay();
}

void SettingsBack() {
    CentreArmReset();
    if (PawnGuideLockedLeave(UI_SETTINGS)) return; // v1.98.5: the cut-off lock - leaving while he explains does not work; he finishes first
    ui = (settingsReturn == 1) ? UI_GAME : UI_MENU;
    glutPostRedisplay();
}

// ----------------------------- graphics tab -----------------------------
// GRAPHICS_ROWS is the shared compile-time extent in Staunton.h (Batch 4A, D2); the row pitch is computed by ComputeSettingsLayout so all rows clear the explanation text at the default window height, and draw and hit-testing share that pitch.

// The preset architecture: a preset is a named bundle of the
// NINE graphics options under it - every quality option the page
// has, the way modern games define a preset. The label is
// computed live from the REQUESTED values (never
// hardware-effective ones, so a driver cap cannot make a valid
// preset read Custom): the moment any bundled option diverges
// from every bundle, the preset reads Custom. Field order,
// shared by apply and detect so they cannot drift apart:
// {shadows, sceneshadow, detail, mapsize index, HDR MSAA, post,
// fxaa, aniso, board detail}.
// Design notes (from the settings audit + two measured
// incidents): the two shadow switches, post and fxaa are ON in
// every bundle - removing them never read as "lower quality", it
// changed the scene's grade (Blob + scene-shadows-off at Low
// removed the shadow map's attenuation of the direct light and
// Rich read bright and shining; the board grain gated off below
// Medium left tiles at white albedo, +43% luminance). Their
// measured costs are small (post ~4.5%, fxaa ~2.5%, scene
// shadows ~1-7%). The ladder differentiates on the five real
// levers in visual-impact order: detail, map size, MSAA, aniso,
// board detail. Very High is the 4096 map step (the steepest
// single step, +85/+54/+32% of frame over 2048) on top of High.
// Blob stays available as a manual Shadows-row choice.
// Batch 4A (M15/D5): unsized tables, counts derived from the
// tables themselves. A tier added here grows PRESET_TIERS and
// the cycle with it; a field added to one row only breaks the
// rectangular array type at compile time.
// Fix round: the bundle schema is named. PF_COUNT is the
// sentinel the table width is asserted against below, so
// widening PRESET_VALS without extending the schema (or
// extending the schema without widening every row) is a
// compile error - PresetFields()/ApplyPreset() can never
// silently leave a field unpopulated or unapplied.
enum PresetField {
    PF_SHADOWS = 0, PF_SCENESHADOW, PF_QUALITY, PF_MAPSIZE_IDX,
    PF_HDRMSAA, PF_POST, PF_FXAA, PF_ANISO, PF_BOARDDETAIL,
    PF_COUNT
};
static constexpr int PRESET_VALS[][9] = {
    {2, 1, 0, 0, 0, 1, 1, 1, 0}, // Low
    {2, 1, 1, 1, 2, 1, 1, 4, 1}, // Medium
    {2, 1, 2, 2, 4, 1, 1, 8, 1}, // High
    {2, 1, 2, 3, 4, 1, 1, 8, 1}  // Very High: High with the 4096 map
};
static constexpr int PRESET_MAPSIZE[] = {512, 1024, 2048, 4096}; // the row cycles all four; Very High claims index 3
constexpr int PRESET_TIERS = (int)(sizeof(PRESET_VALS) / sizeof(PRESET_VALS[0]));
constexpr int PRESET_FIELDS = (int)(sizeof(PRESET_VALS[0]) / sizeof(PRESET_VALS[0][0]));
constexpr int PRESET_MAP_SIZES = (int)(sizeof(PRESET_MAPSIZE) / sizeof(PRESET_MAPSIZE[0]));
static_assert(PRESET_FIELDS == PF_COUNT,
              "PRESET_VALS width must match the PresetField schema (PF_COUNT)");
// The Recommended choice is a fifth cycle state, distinct
// from the four tiers and from an invalid/Custom value.
constexpr int PRESET_RECOMMENDED_STATE = PRESET_TIERS;
constexpr int PRESET_STATES = PRESET_TIERS + 1;
constexpr bool PresetMapIndicesValid() {
    for (int p = 0; p < PRESET_TIERS; p++)
        if (PRESET_VALS[p][PF_MAPSIZE_IDX] < 0 || PRESET_VALS[p][PF_MAPSIZE_IDX] >= PRESET_MAP_SIZES) return false;
    return true;
}
static_assert(PresetMapIndicesValid(),
              "every preset map-size index must name a PRESET_MAPSIZE entry");

static int MapSizeIdx() { return settings.mapsize <= 512 ? 0 : settings.mapsize <= 1024 ? 1 : settings.mapsize <= 2048 ? 2 : 3; }

static void PresetFields(int out[PRESET_FIELDS]) { // the current settings in bundle order
    out[PF_SHADOWS] = settings.shadows; out[PF_SCENESHADOW] = settings.sceneshadow;
    out[PF_QUALITY] = settings.quality; out[PF_MAPSIZE_IDX] = MapSizeIdx();
    out[PF_HDRMSAA] = settings.hdrmsaa; out[PF_POST] = settings.post;
    out[PF_FXAA] = settings.fxaa; out[PF_ANISO] = settings.aniso;
    out[PF_BOARDDETAIL] = settings.boarddetail;
}

static int CurrentPreset() { // 0 Low, 1 Medium, 2 High, 3 Very High, -1 Custom
    int cur[PRESET_FIELDS]; PresetFields(cur);
    for (int p = 0; p < PRESET_TIERS; p++) {
        bool match = true;
        for (int k = 0; k < PRESET_FIELDS; k++) if (cur[k] != PRESET_VALS[p][k]) match = false;
        if (match) return p;
    }
    return -1;
}

// The Recommended state is its own concept, separate from the
// bundle match - autopreset says the user (or the first run)
// deferred to the hardware guess, rectier remembers what it
// resolved to, and the state holds only while the live values
// still match that bundle.
static bool IsRecommended() {
    return settings.autopreset && settings.rectier >= 0 && settings.rectier < PRESET_TIERS && CurrentPreset() == settings.rectier;
}



void ApplyPreset(int p) { // non-static: the first run applies Recommended from LoadSettings
    // Guarded API (Batch 4A, M15/D5): anything outside the
    // actual tiers - including the Recommended sentinel, which
    // callers resolve to a tier first - is a no-op BEFORE any
    // setting, override or live re-apply is touched. A bad
    // persisted rectier must not destroy a working setup.
    if (p < 0 || p >= PRESET_TIERS) return;
    int oldAniso = settings.aniso;
    settings.shadows = PRESET_VALS[p][PF_SHADOWS];
    settings.sceneshadow = PRESET_VALS[p][PF_SCENESHADOW];
    settings.quality = PRESET_VALS[p][PF_QUALITY];
    settings.mapsize = PRESET_MAPSIZE[PRESET_VALS[p][PF_MAPSIZE_IDX]]; MapSizeOverrideClear(); // an explicit preset choice ends any session override
    settings.hdrmsaa = PRESET_VALS[p][PF_HDRMSAA];
    settings.post = PRESET_VALS[p][PF_POST];
    settings.fxaa = PRESET_VALS[p][PF_FXAA];
    settings.aniso = PRESET_VALS[p][PF_ANISO];
    settings.boarddetail = PRESET_VALS[p][PF_BOARDDETAIL];
    if (settings.aniso != oldAniso) AnisoApplyAll(); // the aniso row's live re-apply, owed by any path that changes the value
}

// The Recommended guess - deliberately simple, deliberately
// conservative ("rather too low than too high"). Inputs: the
// renderer string the driver reports, and the display size GLUT
// reports. NOT the aniso machinery: AnisoEffective() is derived
// from the requested setting, so it cannot describe the hardware
// (with aniso Off it reports 1 on a 16x card). Matching is
// ordered: software renderers first (a software string must win
// over any family name), then tiers from the top down, and
// inside the table longer, more specific identifiers before
// broader ones - an
// "RX 560" test would also match an RX 5600, and a generic Intel
// fallback would swallow an Arc, so the fallback is the last test of
// all. Unknown hardware lands on Medium, the safe middle.
int RecommendTier() {
    const char* rs = (const char*)glGetString(GL_RENDERER);
    const char* vs = (const char*)glGetString(GL_VENDOR);
    string r = rs ? rs : "", v = vs ? vs : "";
    for (size_t i = 0; i < r.size(); i++) r[i] = (char)tolower((unsigned char)r[i]);
    for (size_t i = 0; i < v.size(); i++) v[i] = (char)tolower((unsigned char)v[i]);
    string s = r + " | " + v;
    auto has = [&](const char* t) { return s.find(t) != string::npos; };
    int tier;
    if (has("llvmpipe") || has("softpipe") || has("swiftshader") || has("software") || has("microsoft basic render") || has("gdi generic")) tier = 0;
    else if (has("rtx 3070") || has("rtx 3080") || has("rtx 3090") || has("rtx 4070") || has("rtx 4080") || has("rtx 4090") || has("rtx 5070") || has("rtx 5080") || has("rtx 5090") || has("rx 6800") || has("rx 6900") || has("rx 6950") || has("rx 7700") || has("rx 7800") || has("rx 7900") || has("rtx a4000") || has("rtx a5000") || has("arc a7")) tier = 3;
    else if (has("rtx 2060") || has("rtx 2070") || has("rtx 2080") || has("rtx 3050") || has("rtx 3060") || has("rtx 4060") || has("gtx 1660") || has("gtx 1070") || has("gtx 1080") || has("rx 5600") || has("rx 5700") || has("rx 6600") || has("quadro rtx") || has("p2200") || has("t1000") || has("t2000") || has("arc a5")) tier = 2;
    else if (has("gtx 1050") || has("gtx 1060") || has("gtx 1650") || has("mx450") || has("mx550") || has("rx 5500") || has("rx 560") || has("rx 550") || has("iris xe") || has("iris plus") || has("vega 8") || has("vega 11") || has("680m") || has("780m")) tier = 1;
    else if (has("uhd graphics") || has("hd graphics") || has("vega 3") || has("vega 6") || has("intel")) tier = 0;
    else tier = 1; // unknown: Medium
    // A very large display drops the guess one tier: MSAA and post costs
    // scale with pixels. The dimensions are the ones captured at startup
    // BEFORE any display-mode change - a resolution the user picked
    // since can never feed back into this guess. Zero (not captured)
    // skips the adjustment entirely - never the window size.
    int sw = gNativeDispW, sh = gNativeDispH;
    if (sw > 0 && sh > 0 && (long long)sw * (long long)sh >= 8294400LL && tier > 0) tier--;
    return tier;
}

// The preset tier names as the row shows them (full-game
// Arabic, Step 1): plain quality words - they flip.
// Fix round: the name mapping is a table whose entry count
// is asserted against PRESET_TIERS, so a tier added to
// PRESET_VALS without a name is a compile error, not a
// silent "Custom" label on a valid tier.
static constexpr UiStrId PRESET_TIER_NAMES[] = {
    UIS_VAL_TIER_LOW, UIS_VAL_MEDIUM, UIS_VAL_TIER_HIGH, UIS_VAL_TIER_VERY_HIGH
};
static_assert((int)(sizeof(PRESET_TIER_NAMES) / sizeof(PRESET_TIER_NAMES[0])) == PRESET_TIERS,
              "every preset tier must have a name in PRESET_TIER_NAMES");
static const char* PresetTierName(int p) {
    // Valid tiers name themselves; the Recommended sentinel is
    // handled by the row's Recommended display path, never
    // here. Anything else is the existing Custom presentation
    // - never silently Very High (Batch 4A, D5).
    return UiString(p >= 0 && p < PRESET_TIERS ? PRESET_TIER_NAMES[p] : UIS_VAL_CUSTOM);
}

// Localized compositions are built as std::string, never
// snprintf into a fixed buffer (Step 1 fix round): a fixed
// buffer limits UTF-8 BYTES, not shaped glyph width, so a
// payload can pass every fit check and still truncate.
// UiFormatInt sizes its output from the format itself - no
// byte ceiling at any payload length.
static string UiFormatInt(UiStrId id, int v) {
    const char* f = UiString(id);
    int n = snprintf(nullptr, 0, f, v);
    if (n <= 0) return "";
    string out((size_t)n, '\0');
    snprintf(&out[0], (size_t)n + 1, f, v);
    return out;
}

// The resolution transaction's value text (Graphics row 8
// while a confirmation is open). The qualifier payloads
// carry their own parentheses - the frozen census text -
// so the value joins with a single space: exactly the
// pre-Step-1 English ("Native (checking...)", "1920x1080
// (confirming...)") and the census Arabic.
static string ResConfirmValueText(int pw, int ph, int phase) {
    const char* q = UiString(phase == 1 ? UIS_VAL_CHECKING : UIS_VAL_CONFIRMING);
    if (pw <= 0) return string(UiString(UIS_VAL_NATIVE)) + " " + q;
    return to_string(pw) + "x" + to_string(ph) + " " + q;
}

string GraphicsRowLabel(int i) {
    // (full-game Arabic, Step 1: every label and value routes
    // through the UI string table, incl. the gendered On/Off
    // pairs and the qualifier fragments; the composed English
    // output is byte-identical to the literals it replaces)
    switch (i) {
        case 0: { if (IsRecommended()) return string(UiString(UIS_LBL_PRESET)) + ": " + UiString(UIS_VAL_RECOMMENDED) + " (" + PresetTierName(settings.rectier) + ")"; int p = CurrentPreset(); return string(UiString(UIS_LBL_PRESET)) + ": " + (p >= 0 ? PresetTierName(p) : UiString(UIS_VAL_CUSTOM)); }
        case 1: return string(UiString(UIS_LBL_PIECE_SHADOWS)) + ": " + UiString(settings.shadows == 0 ? UIS_VAL_OFF_F : settings.shadows == 1 ? UIS_VAL_BLOB : UIS_VAL_PROJECTED);
        case 2: return string(UiString(UIS_LBL_SCENE_SHADOWS)) + ": " + UiString(settings.sceneshadow ? UIS_VAL_ON_F : UIS_VAL_OFF_F);
        case 3: return string(UiString(UIS_LBL_SCENE_DETAIL)) + ": " + UiString(settings.quality == 0 ? UIS_VAL_LOW_F : settings.quality == 1 ? UIS_VAL_MEDIUM_F : UIS_VAL_HIGH_F);
        case 4: return string(UiString(UIS_LBL_SHADOW_MAP)) + ": " + to_string(settings.mapsize);
        case 5: return string(UiString(UIS_LBL_PIECE_ANIMATION)) + ": " + UiString(settings.anim ? UIS_VAL_ON_F : UIS_VAL_OFF_F);
        case 6: return string(UiString(UIS_LBL_PERF_OVERLAY)) + ": " + UiString(settings.perf ? UIS_VAL_ON_M : UIS_VAL_OFF_M);
        case 7: return string(UiString(UIS_LBL_FULLSCREEN)) + ": " + UiString(fullscreenOn ? UIS_VAL_ON_M : UIS_VAL_OFF_M);
        case 8: { // while a resolution transaction is open the row shows the ATTEMPTED size and its stage - the saved preference underneath stays untouched until a commit
            if (ResConfirmActive()) { int pw, ph; ResConfirmPendingSize(pw, ph);
                return string(UiString(UIS_LBL_RESOLUTION)) + ": " + ResConfirmValueText(pw, ph, ResConfirmPhase()); }
            if (settings.resw <= 0) return string(UiString(UIS_LBL_RESOLUTION)) + ": " + UiString(UIS_VAL_NATIVE); char rb[40]; snprintf(rb, sizeof(rb), "%dx%d", settings.resw, settings.resh); return string(UiString(UIS_LBL_RESOLUTION)) + ": " + rb; }
        case 9: return string(UiString(UIS_LBL_CINEMATIC_CAMERA)) + ": " + UiString(settings.cine ? UIS_VAL_ON_F : UIS_VAL_OFF_F);
        case 10: return string(UiString(UIS_LBL_RENDERER)) + ": " + (settings.rich ? (RichReady() ? UiString(UIS_VAL_RICH_BETA) : UiString(UIS_VAL_RICH_UNAVAILABLE)) : UiString(UIS_VAL_CLASSIC)); // the label follows the renderer actually in use, not just the setting
        case 11: return string(UiString(UIS_LBL_TIGHT_CULLING)) + ": " + UiString(settings.culltight ? UIS_VAL_ON_M : UIS_VAL_OFF_M);
        case 12: return string(UiString(UIS_LBL_FRAME_RATE)) + ": " + (settings.fpscap == 0 ? "60" : settings.fpscap == 1 ? "120" : UiString(UIS_VAL_UNLIMITED));
        case 13: return string(UiString(UIS_LBL_POST_PROCESSING)) + ": " + (settings.post ? (PostReady() ? UiString(UIS_VAL_ON_F) : UiString(UIS_VAL_ON_UNAVAILABLE_F)) : UiString(UIS_VAL_OFF_F)); // the label follows the pipeline actually in use, like the Renderer row - On with failed resources would be a lie
        case 14: { // the label follows the EFFECTIVE state, like the Post row - the bare request would lie after a step-down or a session latch
            string s = string(UiString(UIS_LBL_HDR_MSAA)) + ": " + (settings.hdrmsaa == 0 ? string(UiString(UIS_VAL_OFF_M)) : to_string(settings.hdrmsaa) + "x");
            if (settings.hdrmsaa > 0) {
                if (PostHdrMsaaActive()) { if (PostHdrMsaaEffective() != settings.hdrmsaa) { s += " "; s += UiFormatInt(UIS_FMT_MSAA_ACTIVE, PostHdrMsaaEffective()); } }
                else if (PostHdrMsaaFallback()) { s += " "; s += UiString(UIS_SUFFIX_UNAVAILABLE_M); }
                else { s += " "; s += UiString(UIS_SUFFIX_INACTIVE); }
            }
            return s;
        }
        case 15: return string(UiString(UIS_LBL_FXAA)) + ": " + (settings.fxaa ? ((settings.post && RichActive()) ? UiString(UIS_VAL_ON_M) : UiString(UIS_VAL_ON_INACTIVE_M)) : UiString(UIS_VAL_OFF_M)); // the label follows the effective state, like the rows above it
        case 16: { // the requested value, honestly qualified by the effective state; 1 is displayed as Off, never as a filtering level
            string base = string(UiString(UIS_LBL_ANISO)) + ": ";
            if (settings.aniso <= 1) return base + UiString(UIS_VAL_OFF_F);
            string v = to_string(settings.aniso) + "x";
            if (!AnisoSupported()) return base + v + " " + UiString(UIS_SUFFIX_UNAVAILABLE_F);
            if (AnisoEffective() < settings.aniso) { return base + v + " " + UiFormatInt(UIS_FMT_ANISO_MAX, AnisoEffective()); }
            return base + v;
        }
        case 17: return string(UiString(UIS_LBL_BOARD_DETAIL)) + ": " + UiString(settings.boarddetail ? UIS_VAL_ON_F : UIS_VAL_OFF_F); // the generated wood relief on the board only (Rich only; the frame keeps the ARM grain, which this switch does not toggle)
        case 18: return PawnGraphicsRowLabel(); // the Guider's guide row is the Pawn's own (pawn.cpp), like the Settings Guider rows
        case 19: return UiString(UIS_BACK);
    }
    return "";
}

// Every option explains itself the way modern games do - one
// plain sentence for the value actually selected, plus Visual
// impact and Performance cost as five-block meters. The levels
// are relative and machine-independent on purpose (one GPU's
// percentages would say nothing on any other machine): they are
// grounded in the 27 Nov measurements - frozen-frame pixel diffs
// for the visual side, pass accounting + clean profiler splits +
// the owner's Quadro readings for the cost side
// (experiments/impact/results.md).
// vis/cost run 0..5 and describe what the CURRENT value delivers
// and costs; vis = -1 hides the meters (a Custom preset is a mix
// of the options below and cannot be rated as one thing). note
// qualifies a zero or flat cost where a bare "none" would
// mislead.
// The calibration: Visual impact = how much the value influences
// the game's appearance, from 0 (no change) to 5 (the whole
// picture). Performance cost = the estimated relative rendering
// workload the value adds, from 0 (none) to 5 (the heaviest
// single option) - an estimate from the pass accounting, not a
// promised frame time or GPU percentage on any particular
// machine.
// Descriptions follow the EFFECTIVE renderer (RichActive()), not
// just the requested setting - the tight cascade, the raw map
// twins and PCSS softness are Rich-only; the cinematic camera is
// a gameplay camera (lower, closer view; V key), not a menu
// drift; and tight culling's note does not promise it can only
// help - its checks cost CPU and no GPU gain was measured.
static void GraphicsRowDesc(int i, string& text, int& vis, int& cost, string& note) {
    // Step 2 (D4): every text and note comes from the string table
    // in the committed language; the %dx%d branches compose through
    // their table formats. The old static char rbuf[220] is gone:
    // the longest localized composition (the Arabic RES-B02 status
    // passthrough and the 08f format) measures within a few bytes
    // of 220 in UTF-8, so the fixed buffer was a live truncation
    // risk under Arabic - the byte audit is in the Step 2 report.
    // std::string removes the class entirely.
    text = ""; note = ""; vis = -1; cost = 0;
    auto fmt2 = [](UiStrId id, int a, int b) {
        char b_[512]; // sized from the byte audit, not the eye: the longest localized 08-branch composition (Arabic 08f with two 5-digit sizes) measures ~210 UTF-8 bytes
        snprintf(b_, sizeof(b_), UiString(id), a, b);
        return string(b_);
    };
    switch (i) {
        case 0: { // the preset owns all nine graphics options; Recommended is described as what it is, with the RESOLVED tier's meters - it must not fall through to the tier's own text just because the values match it
            if (IsRecommended()) { int p = settings.rectier; text = UiString(UIS_D_GFX_00A); if (p == 3) { vis = 5; cost = 5; } else if (p == 2) { vis = 4; cost = RichActive() ? 5 : 3; } else if (p == 1) { vis = 3; cost = 3; } else { vis = 2; cost = 1; } break; } // the guess uses the display size as well as the renderer, and only the nine bundled options hand control back; kept short so it fits the description row
            int p = CurrentPreset();
            if (p < 0) { text = UiString(UIS_D_GFX_00B); break; }
            text = UiString(UIS_D_GFX_00C);
            if (p == 3) { vis = 5; cost = 5; } else if (p == 2) { vis = 4; cost = RichActive() ? 5 : 3; } else if (p == 1) { vis = 3; cost = 3; } else { vis = 2; cost = 1; }
            break; }
        case 1:
            if (settings.shadows == 2) { text = UiString(RichActive() ? UIS_D_GFX_01A : UIS_D_GFX_01B); vis = 2; cost = 2; }
            else if (settings.shadows == 1) { text = UiString(UIS_D_GFX_01C); vis = 1; cost = 1; }
            else { text = UiString(UIS_D_GFX_01D); vis = 0; cost = 0; note = UiString(UIS_MNT_NONE); }
            break;
        case 2:
            if (settings.sceneshadow) { text = UiString(UIS_D_GFX_02A); vis = 2; cost = RichActive() ? 3 : 2; }
            else if (settings.shadows == 0) { text = UiString(UIS_D_GFX_02B); vis = 0; cost = 0; note = UiString(UIS_MNT_NONE); } // with piece shadows also Off, nothing casts at all
            else { text = UiString(UIS_D_GFX_02C); vis = 0; cost = 0; note = UiString(settings.shadows == 2 ? UIS_MNT_PIECE_MAP : UIS_MNT_NONE); } // while piece shadows are Projected the shared map still runs for them - the note says so instead of claiming None
            break;
        case 3:
            if (RichActive()) {
                if (settings.quality == 2) { text = UiString(UIS_D_GFX_03A); vis = 4; cost = 5; }
                else if (settings.quality == 1) { text = UiString(UIS_D_GFX_03B); vis = 3; cost = 2; }
                else { text = UiString(UIS_D_GFX_03C); vis = 2; cost = 1; }
            } else {
                if (settings.quality == 2) { text = UiString(UIS_D_GFX_03D); vis = 3; cost = 3; }
                else if (settings.quality == 1) { text = UiString(UIS_D_GFX_03E); vis = 3; cost = 2; }
                else { text = UiString(UIS_D_GFX_03F); vis = 2; cost = 1; }
            }
            break;
        case 4:
            if (settings.mapsize >= 4096) { text = UiString(UIS_D_GFX_04A); vis = 3; cost = 3; }
            else if (settings.mapsize >= 2048) { text = UiString(UIS_D_GFX_04B); vis = 2; cost = 2; }
            else if (settings.mapsize >= 1024) { text = UiString(UIS_D_GFX_04C); vis = 2; cost = 2; }
            else { text = UiString(UIS_D_GFX_04D); vis = 1; cost = 2; }
            break;
        case 5:
            if (settings.anim) { text = UiString(UIS_D_GFX_05A); vis = 2; cost = 0; note = UiString(UIS_MNT_NONE); }
            else { text = UiString(UIS_D_GFX_05B); vis = 0; cost = 0; note = UiString(UIS_MNT_NONE); }
            break;
        case 6:
            if (settings.perf) { text = UiString(UIS_D_GFX_06A); vis = 0; cost = 0; note = UiString(UIS_MNT_NEGLIGIBLE); }
            else { text = UiString(UIS_D_GFX_06B); vis = 0; cost = 0; note = UiString(UIS_MNT_NEGLIGIBLE); }
            break;
        case 7:
            if (fullscreenOn) { text = UiString(UIS_D_GFX_07A); vis = 0; cost = 0; note = UiString(UIS_MNT_FOLLOWS_SCREEN); }
            else { text = UiString(UIS_D_GFX_07B); vis = 0; cost = 0; note = UiString(UIS_MNT_FOLLOWS_SCREEN); }
            break;
        case 8: { // the honest states outrank the generic sentence - a live transaction, a stored problem, the windowed cap, an over-ceiling or unoffered size (named, never a surprise), a confirmed size (no countdown), then the generic sentence
            string st = ResStatusText();
            if (ResConfirmActive()) { text = UiString(ResConfirmPhase() == 1 ? UIS_D_GFX_08A : UIS_D_GFX_08B); vis = 4; cost = 3; note = UiString(UIS_MNT_DISPLAY); }
            else if (!st.empty()) { text = st; vis = 4; cost = 3; note = UiString(UIS_MNT_DISPLAY); }
            else if (ResWindowedCapped()) { text = UiString(UIS_D_GFX_08C); vis = 4; cost = 3; note = UiString(UIS_MNT_DISPLAY); }
            else if (settings.resw <= 0) { text = UiString(UIS_D_GFX_08D); vis = 4; cost = 3; note = UiString(UIS_MNT_DISPLAY); }
            else { int cw = 0, ch = 0;
                if (ResAboveCeiling(settings.resw, settings.resh, cw, ch)) { text = fmt2(UIS_D_GFX_08E, cw, ch); }
                else if (ResIsConfirmed(settings.resw, settings.resh)) { text = fmt2(UIS_D_GFX_08F, settings.resw, settings.resh); }
                else if (!ResModeOffered(settings.resw, settings.resh)) { text = fmt2(UIS_D_GFX_08G, settings.resw, settings.resh); }
                else { text = fmt2(UIS_D_GFX_08H, settings.resw, settings.resh); }
                vis = 4; cost = 3; note = UiString(UIS_MNT_DISPLAY); }
            break; }
        case 9:
            if (settings.cine) { text = UiString(UIS_D_GFX_09A); vis = 3; cost = 0; note = UiString(UIS_MNT_NONE); }
            else { text = UiString(UIS_D_GFX_09B); vis = 0; cost = 0; note = UiString(UIS_MNT_NONE); }
            break;
        case 10:
            if (RichActive()) { text = UiString(UIS_D_GFX_10A); vis = 5; cost = 4; } // a rendering mode, not a quality tier - no "full modern look"
            else if (settings.rich) { text = UiString(UIS_D_GFX_10B); vis = 5; cost = 1; }
            else { text = UiString(UIS_D_GFX_10C); vis = 5; cost = 1; }
            break;
        case 11: // culling only arms inside the tight cascade's render, and the tight cascade exists only under Rich + High detail (and never in scene 0, whose cascades are one) - so the row says whether it is doing anything under the current settings, and an active culling rates Cost 1: its per-object checks are real CPU work even though no GPU gain was measured
            if (settings.culltight) {
                if (RichActive() && settings.quality == 2) { text = UiString(UIS_D_GFX_11A); vis = 0; cost = 1; note = UiString(UIS_MNT_NO_GPU_GAIN); } // the qualification is load-bearing - scene 0's two cascades are the same frustum, so it has no close-up map and culling never runs there even at Rich + High. Kept short on purpose: a centred string wider than the window puts its raster position off-screen and GL draws none of it
                else { text = UiString(UIS_D_GFX_11B); vis = 0; cost = 0; }
            }
            else { text = UiString(UIS_D_GFX_11C); vis = 0; cost = 0; }
            break;
        case 12: // the cap gates DRAWING only - the game's logic timer still ticks every 16 ms at every value, so animation and clocks never change pace; what changes is how much GPU work a fast mouse (or a high-refresh screen) can demand
            if (settings.fpscap == 0) { text = UiString(UIS_D_GFX_12A); vis = 0; cost = 0; note = UiString(UIS_MNT_LEAST_GPU); }
            else if (settings.fpscap == 1) { text = UiString(UIS_D_GFX_12B); vis = 1; cost = 0; note = UiString(UIS_MNT_MORE_GPU); } // camera easing runs on the 16 ms logic timer at every cap, so 120 adds draws, not camera updates; the text names the timer instead of a rate
            else { text = UiString(UIS_D_GFX_12C); vis = 1; cost = 0; note = UiString(UIS_MNT_MOST_GPU); }
            break;
        case 13: // Post is Rich-only finishing - under Classic (or with Rich unavailable) it does nothing, and the row says so rather than rating a picture it is not producing (the effective-renderer rule)
            if (!settings.post) { if (RichActive()) { text = UiString(UIS_D_GFX_13A); } else { text = UiString(UIS_D_GFX_13B); } vis = 0; cost = 0; } // the Off text follows the renderer actually running - under Classic there is no finishing pass to skip
            else if (RichActive()) { text = UiString(UIS_D_GFX_13C); vis = 2; cost = 2; note = UiString(UIS_MNT_RICH_ONLY); }
            else { text = UiString(UIS_D_GFX_13D); vis = 0; cost = 0; }
            break;
        case 14: // HDR MSAA smooths the HDR picture's edges before the tone map, inside the Rich + Post path only - under anything else the row says so (the effective-renderer rule, the Post row's pattern). The meters rate the count actually in use
            if (settings.hdrmsaa == 0) { // the Off text is conditional - outside Rich + Post there is no HDR picture to describe
                if (!settings.post || !RichActive()) { text = UiString(UIS_D_GFX_14A); }
                else if (settings.fxaa) { text = UiString(UIS_D_GFX_14B); }
                else { text = UiString(UIS_D_GFX_14C); }
                vis = 0; cost = 0; }
            else if (!settings.post || !RichActive()) { text = UiString(UIS_D_GFX_14D); vis = 0; cost = 0; }
            else if (PostHdrMsaaFallback() && PostHdrMsaaEffective() == 0) { text = UiString(UIS_D_GFX_14E); vis = 0; cost = 0; }
            else if (PostHdrMsaaEffective() > 0 && PostHdrMsaaEffective() < settings.hdrmsaa) { text = UiString(UIS_D_GFX_14F); vis = 2; cost = 1; note = UiString(UIS_MNT_RICH_POST_ONLY); }
            else if (settings.hdrmsaa == 2) { text = UiString(UIS_D_GFX_14G); vis = 2; cost = 1; note = UiString(UIS_MNT_RICH_POST_ONLY); }
            else { text = UiString(UIS_D_GFX_14H); vis = 3; cost = 2; note = UiString(UIS_MNT_RICH_POST_ONLY); }
            break;
        case 15: // FXAA - with HDR MSAA on, MSAA does most of the edge work and the row says so; the meters rate the pass as it runs
            if (!settings.fxaa) { // the tone-map sentence only where a tone map runs (Rich + Post)
                if (settings.post && RichActive()) { text = UiString(UIS_D_GFX_15A); }
                else { text = UiString(UIS_D_GFX_15B); }
                vis = 0; cost = 0; }
            else if (!settings.post || !RichActive()) { text = UiString(UIS_D_GFX_15C); vis = 0; cost = 0; }
            else if (PostHdrMsaaEffective() > 0) { text = UiString(UIS_D_GFX_15D); vis = 1; cost = 1; note = UiString(UIS_MNT_RICH_POST_ONLY); }
            else { text = UiString(UIS_D_GFX_15E); vis = 2; cost = 1; note = UiString(UIS_MNT_RICH_POST_ONLY); }
            break;
        case 16: // anisotropic filtering - the meters rate the EFFECTIVE level (what the hardware actually runs), and the row is the one filtering option that works in both renderers
            if (settings.aniso <= 1) { text = UiString(UIS_D_GFX_16A); vis = 0; cost = 0; }
            else if (!AnisoSupported()) { text = UiString(UIS_D_GFX_16B); vis = 0; cost = 0; }
            else if (AnisoEffective() < settings.aniso) { text = UiString(UIS_D_GFX_16C); vis = AnisoEffective() >= 4 ? 2 : 1; cost = 1; note = UiString(UIS_MNT_CLASSIC_RICH); }
            else { text = UiString(UIS_D_GFX_16D); vis = settings.aniso >= 8 ? 3 : settings.aniso >= 4 ? 2 : 1; cost = settings.aniso >= 8 ? 2 : 1; note = UiString(UIS_MNT_CLASSIC_RICH); }
            break;
        case 17: // the board detail relief - a generated relief from the game's own grain; Rich only, and deliberately losable
            if (!RichActive()) { text = UiString(UIS_D_GFX_17A); vis = 0; cost = 0; note = UiString(UIS_MNT_RICH_ONLY); }
            else if (settings.boarddetail) { text = UiString(UIS_D_GFX_17B); vis = 1; cost = 1; note = UiString(UIS_MNT_BOARD_ONLY); } // cost 1 - enabling it binds the board normal texture and enables the Rich surface path; no measurement ever proved zero
            else { text = UiString(UIS_D_GFX_17C); vis = 0; cost = 0; note = UiString(UIS_MNT_RICH_ONLY); }
            break;
        case 18: // the Guider's guide row: its description is the Pawn's own text (pawn.cpp), with no meters to rate
            text = PawnGraphicsRowDesc();
            break;
        case 19: // the Back row carries the meters' legend - the one row with nothing of its own to rate
            text = UiString(UIS_D_GFX_19);
            break;
    }
}

// ---------------- Settings + Graphics ----------------
// One pure layout per page (kind 0 = Settings, 1 = Graphics),
// computed from the window size alone; draw, hit-testing and the
// validator all consume it. Rows are split into a left-anchored
// label and a value in a FIXED right-hand column: the arrow
// centres come from the layout, never from the value string's
// width, so cycling a value moves nothing but the value text
// (measuring arrows off the whole combined string made both
// arrows jump sideways on every change). Hit bands are pitch
// tiles: adjacent bands meet exactly and never overlap (taller
// bands at a tighter pitch would make a click in the overlap
// select the wrong row). Text is Manrope via the text module at
// nominal sizes; geometry scales by s = UiLayoutScale(), unclamped.
// Batch 4A (H6/D3): ONE Graphics display order, shared by the
// single-column layout, the two-column placement (featured
// pair, then the two side columns, then guide, then Back -
// the same sequence), the validator and keyboard navigation.
// Unsized + permutation assert: bumping GRAPHICS_ROWS without
// extending this table, or duplicating/dropping a row in it,
// is a compile error, never a row written past the layout
// arrays or left unplaced.
static constexpr int GFX_ORDER[] = {10, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12, 13, 14, 15, 16, 17, 18, 19};
constexpr int GFX_ORDER_COUNT = (int)(sizeof(GFX_ORDER) / sizeof(GFX_ORDER[0]));
constexpr bool GfxOrderIsPermutation() {
    if (GFX_ORDER_COUNT != GRAPHICS_ROWS) return false;
    for (int i = 0; i < GFX_ORDER_COUNT; i++) {
        if (GFX_ORDER[i] < 0 || GFX_ORDER[i] >= GRAPHICS_ROWS) return false;
        for (int j = i + 1; j < GFX_ORDER_COUNT; j++)
            if (GFX_ORDER[j] == GFX_ORDER[i]) return false;
    }
    return true;
}
static_assert(GfxOrderIsPermutation(),
              "GFX_ORDER must contain every Graphics row exactly once");
// Two-column slices of the same order: [0..1] featured,
// [2..9] left column, [10..17] right column, [18] guide,
// [19] Back. The side-column length derives from the row
// count; the geometry numbers themselves are unchanged.
constexpr int GFX_FEATURED_ROWS = 2;
constexpr int GFX_TAIL_ROWS = 2; // guide + Back
constexpr int GFX_SIDE_ROWS = (GRAPHICS_ROWS - GFX_FEATURED_ROWS - GFX_TAIL_ROWS) / 2;
static_assert(GFX_FEATURED_ROWS + 2 * GFX_SIDE_ROWS + GFX_TAIL_ROWS == GRAPHICS_ROWS,
              "two-column Graphics slices must exactly partition GRAPHICS_ROWS");
constexpr int GFX_GUIDE_ROW = GRAPHICS_ROWS - 2;
constexpr int GFX_BACK_ROW = GRAPHICS_ROWS - 1;
static_assert(GFX_ORDER[GFX_ORDER_COUNT - 2] == GFX_GUIDE_ROW &&
              GFX_ORDER[GFX_ORDER_COUNT - 1] == GFX_BACK_ROW,
              "guide and Back close the Graphics display order");
// Layout storage covers the larger of the two pages it serves,
// derived - a grown page grows the arrays with it.
constexpr int SETTINGS_LAYOUT_ROWS =
    SETTINGS_ROWS > GRAPHICS_ROWS ? SETTINGS_ROWS : GRAPHICS_ROWS;

struct SettingsLayout {
    int kind = 0;
    int mode = 0; // Graphics only - 0 = single column, 1 = two columns (w >= 848*s, 3B-scale)
    float s = 1;
    int rows = 0;
    float titleBase = 0, pitch = 0;
    float textSize = 19; // 17 in two-column Graphics, 19 elsewhere
    float rowBase[SETTINGS_LAYOUT_ROWS] = { 0 };
    // the complete per-row record - baseline, hit band, hit
    // x-range, label/arrow/value anchors and the explicit arrow
    // action rects. Draw and hit-testing consume the record only;
    // neither reconstructs column placement from the row index.
    float rowHitX0[SETTINGS_LAYOUT_ROWS] = { 0 }, rowHitX1[SETTINGS_LAYOUT_ROWS] = { 0 };
    float rowBandBot[SETTINGS_LAYOUT_ROWS] = { 0 }, rowBandTop[SETTINGS_LAYOUT_ROWS] = { 0 };
    float rowLabelX[SETTINGS_LAYOUT_ROWS] = { 0 }, rowArrowL[SETTINGS_LAYOUT_ROWS] = { 0 }, rowArrowR[SETTINGS_LAYOUT_ROWS] = { 0 }, rowValueCx[SETTINGS_LAYOUT_ROWS] = { 0 };
    float rowActL0[SETTINGS_LAYOUT_ROWS] = { 0 }, rowActL1[SETTINGS_LAYOUT_ROWS] = { 0 }, rowActR0[SETTINGS_LAYOUT_ROWS] = { 0 }, rowActR1[SETTINGS_LAYOUT_ROWS] = { 0 };
    float descBase = 0, descLineH = 0;
    float regionBottom = 0, bandOff = 0, washH = 0; // hit bands centre on bandOff (the wash centre), washes clamp to the pitch
    float meterLabelBase = 0, meterBlockY = 0, meterBlockW = 0, meterBlockH = 0, meterBlockPitch = 0, meterNoteBase = 0, meterOff = 0;
    float foot1Base = 0, foot2Base = 0;
};

static SettingsLayout ComputeSettingsLayout(int w, int h, int kind) {
    SettingsLayout L;
    L.kind = kind;
    float s = UiLayoutScaleFor(w, h);
    L.s = s;
    float cx = w / 2.0f;
    L.rows = kind == 0 ? SETTINGS_ROWS : GRAPHICS_ROWS;
    L.titleBase = kind == 0 ? (h - 168 * s) : (h - 104 * s);
    L.descBase = 114 * s; L.descLineH = 16 * s;
    L.meterLabelBase = 76 * s; L.meterBlockY = 54 * s;
    L.meterBlockW = 18 * s; L.meterBlockH = 9 * s; L.meterBlockPitch = 22 * s;
    L.meterNoteBase = 54 * s;
    L.foot1Base = 22 * s; L.foot2Base = 8 * s;
    float firstRow, regionBottom;
    if (kind == 0) { firstRow = h - 266 * s; regionBottom = 44 * s; }
    else { firstRow = h - 148 * s; regionBottom = 156 * s; }
    L.regionBottom = regionBottom;
    L.mode = (kind == 1 && w >= 848 * s) ? 1 : 0;
    L.meterOff = (L.mode == 1) ? 185 * s : 135 * s;
    if (L.mode == 1) {
        L.textSize = 17;
        L.bandOff = 0.32f * L.textSize * s;
        L.pitch = 36 * s;
        L.washH = 30 * s;
        float colW = 384 * s;
        float colX0[2] = { cx - 14 * s - colW, cx + 14 * s };
        float gridTop = firstRow - 50 * s;
        auto setColRow = [&](int i, int col, float y) {
            float x0 = colX0[col];
            L.rowBase[i] = y;
            L.rowHitX0[i] = x0; L.rowHitX1[i] = x0 + colW;
            L.rowLabelX[i] = x0 + 14 * s;
            L.rowArrowL[i] = x0 + 172 * s; L.rowArrowR[i] = x0 + 356 * s;
            L.rowValueCx[i] = x0 + 264 * s;
            L.rowActL0[i] = x0 + 146 * s; L.rowActL1[i] = x0 + 181 * s;
            L.rowActR0[i] = x0 + 347 * s; L.rowActR1[i] = x0 + 382 * s;
        };
        // Top featured header: Renderer (left) and Preset (right) above all other settings
        setColRow(GFX_ORDER[0], 0, firstRow);
        setColRow(GFX_ORDER[1], 1, firstRow);
        // Left column: the next GFX_SIDE_ROWS of the order (1..8)
        for (int r = 0; r < GFX_SIDE_ROWS; r++)
            setColRow(GFX_ORDER[GFX_FEATURED_ROWS + r], 0, gridTop - r * L.pitch);
        // Right column: the following GFX_SIDE_ROWS (9, 11..17)
        for (int r = 0; r < GFX_SIDE_ROWS; r++)
            setColRow(GFX_ORDER[GFX_FEATURED_ROWS + GFX_SIDE_ROWS + r], 1, gridTop - r * L.pitch);
        // The guide row: full-span centred target below both
        // columns - Back's old slot (Separation §4.2)
        int grow = GFX_GUIDE_ROW;
        L.rowBase[grow] = gridTop - GFX_SIDE_ROWS * L.pitch - 12 * s;
        L.rowHitX0[grow] = colX0[0]; L.rowHitX1[grow] = colX0[1] + colW;
        L.rowLabelX[grow] = colX0[0] + 14 * s; L.rowArrowL[grow] = cx - 132 * s; L.rowArrowR[grow] = cx + 132 * s; L.rowValueCx[grow] = cx; // v1.98.5: the label anchor sits at the span's left margin, as at the column rows - it stood at cx, the value's own centre, so the adjustable draw (the guide In Progress) wrote the label over the value
        L.rowActL0[grow] = cx - 158 * s; L.rowActL1[grow] = cx - 106 * s;
        L.rowActR0[grow] = cx + 106 * s; L.rowActR1[grow] = cx + 158 * s;
        // Back: full-span centred target below the guide row
        int back = GFX_BACK_ROW;
        L.rowBase[back] = gridTop - (GFX_SIDE_ROWS + 1) * L.pitch - 12 * s;
        L.rowHitX0[back] = colX0[0]; L.rowHitX1[back] = colX0[1] + colW;
        L.rowLabelX[back] = cx; L.rowArrowL[back] = cx; L.rowArrowR[back] = cx; L.rowValueCx[back] = cx;
        L.rowActL0[back] = L.rowActL1[back] = L.rowActR0[back] = L.rowActR1[back] = cx;
        for (int i = 0; i < L.rows; i++) {
            float c = L.rowBase[i] + L.bandOff;
            L.rowBandBot[i] = c - L.pitch / 2; L.rowBandTop[i] = c + L.pitch / 2;
        }
        return L;
    }
    // single column: Settings always; Graphics below the breakpoint
    L.textSize = 19;
    L.bandOff = 0.32f * L.textSize * s;
    float maxPitch = kind == 0 ? 32 * s : 30 * s; // Settings: 32s since the language row joined (Arabic chapter, Step 3) - at 34s twelve rows pushed the reserved description band into the footer (the T7 contract)
    float p = (firstRow - regionBottom) / (L.rows - 0.5f);
    float minPitch = 20 * s;
    L.pitch = p < minPitch ? minPitch : p > maxPitch ? maxPitch : p;
    L.washH = 30 * s < L.pitch - 4 * s ? 30 * s : L.pitch - 4 * s;
    float hx0 = cx - 310 * s, hx1 = cx + 310 * s;
    float lx = cx - 296 * s, al = cx - 40 * s, ar = cx + 276 * s, vcx = (al + ar) / 2;
    float tol = 26 * s;
    for (int slot = 0; slot < L.rows; slot++) {
        int i = (kind == 1) ? GFX_ORDER[slot] : slot;
        L.rowBase[i] = firstRow - slot * L.pitch;
        L.rowHitX0[i] = hx0; L.rowHitX1[i] = hx1;
        L.rowLabelX[i] = lx; L.rowArrowL[i] = al; L.rowArrowR[i] = ar; L.rowValueCx[i] = vcx;
        L.rowActL0[i] = al - tol; L.rowActL1[i] = al + tol;
        L.rowActR0[i] = ar - tol; L.rowActR1[i] = ar + tol;
        float c = L.rowBase[i] + L.bandOff;
        L.rowBandBot[i] = c - L.pitch / 2; L.rowBandTop[i] = c + L.pitch / 2;
    }
    if (kind == 0) L.descBase = L.rowBandBot[SETTINGS_ROWS - 1] - 2 * s; // §6.1 (v1.97.0): the Settings description band is RESERVED, not floating - it hangs below the Back row's band with a 2s gap, derived from the row record just computed, at every window size. (Kind 1 keeps the shared 114s: Graphics' descriptions live in the inspector-card detail area, a different mechanism.)
    return L;
}

// The composed "Label: value" strings stay the single source
// (SettingsRowLabel / GraphicsRowLabel); the split happens here.
static void SplitRowLabel(const string& full, string& label, string& value) {
    size_t p = full.find(": ");
    if (p == string::npos) { label = full; value = ""; }
    else { label = full.substr(0, p); value = full.substr(p + 2); }
}

// The drawn form of a row string (full-game Arabic, Step 1).
// The label functions return logical-order text from the UI
// string table; UITextDraw itself does not shape - the Pawn's
// lines are shaped by their draw path, and the rows now follow
// the same rule: when the committed language is Arabic, every
// row string is drawn (and measured, wherever the layout
// measures a row) in the shaped visual order of the one
// pipeline, exported by pawn.cpp. Split rows shape label and
// value separately, exactly as they are drawn; centred rows
// shape the composed string, as it is drawn. English passes
// through untouched, so the English surfaces render exactly
// as before.
static string RowVisual(const string& logical) {
    if (UiCommittedLang() != 1) return logical;
    return PawnShapeVisualShared(logical);
}
// Batch 3A: explicit-language visual form for validators - no
// committed-language mutation to measure the other language.
static string RowVisualIn(const string& logical, int lang) {
    return lang == 1 ? PawnShapeVisualShared(logical) : logical;
}

// ---- Batch 3A shared text fitting ----
// One wrap + auto-fit mechanism for dynamic/localised text.
// Wrap packs LOGICAL-order words, shapes each candidate line
// for measurement (Arabic lines read in correct order), and
// returns shaped lines ready to draw verbatim. A single word
// wider than the line is broken at UTF-8 scalar boundaries so
// no line can exceed maxW and no content is ever omitted.
static vector<string> WrapTextLinesIn(const string& textIn, float maxW, float size, int weight, int w, int h, int lang) {
    vector<string> out;
    if (maxW <= 0) maxW = 1;
    auto fits = [&](const string& logical) {
        return UITextWidthAtSize(RowVisualIn(logical, lang).c_str(), size, weight, w, h) <= maxW + 0.6f;
    };
    string cur;
    size_t i = 0;
    while (i <= textIn.size()) {
        size_t j = textIn.find(' ', i);
        string word = textIn.substr(i, j == string::npos ? string::npos : j - i);
        if (!word.empty()) {
            if (!cur.empty() && !fits(cur + " " + word)) { out.push_back(RowVisualIn(cur, lang)); cur.clear(); }
            if (cur.empty() && !fits(word)) {
                // break the over-wide word at scalar boundaries
                string chunk;
                const char* p = word.c_str();
                while (*p) {
                    const char* q = p; NextChar(q);
                    string scalar(p, q - p);
                    if (!chunk.empty() && !fits(chunk + scalar)) { out.push_back(RowVisualIn(chunk, lang)); chunk.clear(); }
                    chunk += scalar; p = q;
                }
                cur = chunk;
            } else cur = cur.empty() ? word : cur + " " + word;
        }
        if (j == string::npos) break;
        i = j + 1;
    }
    if (!cur.empty() || out.empty()) out.push_back(RowVisualIn(cur, lang));
    return out;
}
static vector<string> WrapTextLines(const string& textIn, float maxW, float size, int weight) {
    return WrapTextLinesIn(textIn, maxW, size, weight, winW, winH, UiCommittedLang());
}
// Auto-fit size: shrink toward, never below, the readable
// floor. Returns floor even if still wide - callers that must
// guarantee containment wrap instead (status/posts).
static float FitTextSizeIn(const string& logical, float size, float floorSize, float maxW, int weight, int w, int h, int lang) {
    float tw = UITextWidthAtSize(RowVisualIn(logical, lang).c_str(), size, weight, w, h);
    if (tw <= maxW || tw <= 0) return size;
    float fitted = size * maxW / tw;
    if (fitted < floorSize) fitted = floorSize;
    // bitmap advances are quantized by atlas size, so the linear
    // estimate can still measure wide - iterate down to the floor
    for (int i = 0; i < 24 && fitted > floorSize &&
         UITextWidthAtSize(RowVisualIn(logical, lang).c_str(), fitted, weight, w, h) > maxW + 0.6f; i++)
        fitted *= 0.97f;
    if (fitted < floorSize) fitted = floorSize;
    return fitted;
}

// HUD side-row presentation: fit toward floor 11, else wrap
// complete at the floor (panel height accounts extra lines).
static HudRowPresentation HudRowPresent(const string& logical, float inner, int w, int h, int lang) {
    HudRowPresentation P;
    P.size = FitTextSizeIn(logical, 14.0f, 11.0f, inner, 0, w, h, lang);
    if (UITextWidthAtSize(RowVisualIn(logical, lang).c_str(), P.size, 0, w, h) <= inner + 0.6f) {
        P.lines.push_back(RowVisualIn(logical, lang));
        return P;
    }
    P.size = 11.0f;
    P.lines = WrapTextLinesIn(logical, inner, P.size, 0, w, h, lang);
    return P;
}
// Draw centred text complete inside maxW: auto-fit if it fits
// above the floor, else wrap at the floor (extra lines extend
// symmetrically around baseline, plate-backed when >1 line so
// guidance stays readable over neighbours - never truncated).
static void DrawFittedCentered(float cx, float baseline, float size, float floorSize,
                               float maxW, float pitch, int weight,
                               float r, float g, float b, const string& logical) {
    float fitted = FitTextSizeIn(logical, size, floorSize, maxW, weight, winW, winH, UiCommittedLang());
    string vis = RowVisual(logical);
    if (UITextWidth(vis.c_str(), fitted, weight) <= maxW + 0.6f) {
        UITextDrawCentered(cx, baseline, fitted, weight, r, g, b, 1.0f, vis.c_str());
        return;
    }
    vector<string> lines = WrapTextLines(logical, maxW, floorSize, weight);
    float s = UiLayoutScale();
    float top = baseline + pitch * 0.5f * (float)(lines.size() - 1) + 10.0f * s;
    float bot = baseline - pitch * 0.5f * (float)(lines.size() - 1) - 5.0f * s;
    UIRoundPlate(cx - maxW / 2, bot, cx + maxW / 2, top, 8.0f * s, 0.88f, 0.20f, s);
    for (size_t i = 0; i < lines.size(); i++) {
        float y = baseline + pitch * 0.5f * (float)(lines.size() - 1) - pitch * (float)i;
        UITextDrawCentered(cx, y, floorSize, weight, r, g, b, 1.0f, lines[i].c_str());
    }
}
// C11: one shared Pawn-status draw for every site. The post
// text arrives display-ready (shaped under Arabic), so it is
// measured/drawn as-is; wrapping splits on spaces of the
// visual string, which preserves each line's internal order.
// Width is the site's own available span.
static void DrawPawnStatusLine(float cx, float baseline, float maxW) {
    const char* post = PawnStatusLogical();
    if (!post[0]) return;
    float s = UiLayoutScale();
    bool wraps = UITextWidth(RowVisual(post).c_str(), 11.0f, 0) > maxW + 0.6f;
    DrawFittedCentered(cx, wraps ? baseline - 6.0f * s : baseline, 12.0f, 11.0f, maxW, 12.0f * s, 0,
                       0.95f, 0.55f, 0.45f, post);
}

// Greedy word wrap for the detail-area description: at most two
// lines inside the AREA's margins, measured through the same
// explicit-height helper the layout uses. The width passed is
// the area the lines must live in - since v1.98.3 that is the
// PLATE's width at both draw sites (and in the validators that
// prove the fit), not the window's: wrapped at the window's
// width, the longest descriptions fit the window but spilled
// past the narrower plate on both sides (the owner's
// screenshot). Returns the true line count (the validator
// asserts it never exceeds two for any description the game can
// produce); drawing uses the first two.
static int WrapDescLines(const string& textIn, int w, int winW, int h, string out[2]) { // w=plate width, winW=window width (3B-scale: scale is width-aware)
    // Step 2 (D4 hazard) + fix round: descriptions wrap on
    // LOGICAL-order words, each candidate line shaped for
    // measurement (the stock wrap measured the unshaped logical
    // string, whose widths differ under Arabic - census §7.3), and
    // the stored line is the shaped form of the words it holds,
    // which the draw sites render verbatim. Shaping the whole
    // paragraph first and packing its visual-order string (the
    // Step 2 build) reversed a wrapped Arabic description across
    // its lines. English: RowVisual is the identity - measured
    // and stored strings are byte-identical to the stock wrap.
    float maxW = w - 64.0f * (UiLayoutScaleFor(winW, h));
    int lines = 0;
    string cur; // the logical-order candidate line
    size_t i = 0;
    while (i <= textIn.size()) {
        size_t j = textIn.find(' ', i);
        string word = textIn.substr(i, j == string::npos ? string::npos : j - i);
        if (!cur.empty() && UITextWidthAtSize(RowVisual(cur + " " + word).c_str(), 14, 0, winW, h) > maxW) {
            if (lines < 2) out[lines] = RowVisual(cur);
            lines++; cur = word;
        } else {
            cur = cur.empty() ? word : cur + " " + word;
        }
        if (j == string::npos) break;
        i = j + 1;
    }
    if (!cur.empty()) { if (lines < 2) out[lines] = RowVisual(cur); lines++; }
    return lines;
}

static int PageRowAt(const SettingsLayout& L, float mx, float gy) {
    // consumes the per-row record - hit x-range and band bounds
    // (bands centre on the visual centre)
    for (int i = 0; i < L.rows; i++)
        if (mx >= L.rowHitX0[i] && mx <= L.rowHitX1[i] && gy >= L.rowBandBot[i] && gy < L.rowBandTop[i]) return i;
    return -1;
}

// One settings/graphics row: the label at the layout's left
// anchor, the value centred between the layout's fixed arrow
// centres, the arrows at those centres with the nudge/pop.
// Back is a non-adjustable centred item.
static void DrawPageRow(const SettingsLayout& L, const string& label, const string& value, bool adjustable, bool selected, int rowIdx) {
    float y = L.rowBase[rowIdx];
    float hx0 = L.rowHitX0[rowIdx], hx1 = L.rowHitX1[rowIdx];
    float cx = (hx0 + hx1) / 2;
    float ts = L.textSize;
    int now = glutGet(GLUT_ELAPSED_TIME);
    float nudge = 0, popL = 0, popR = 0;
    if (selected && settings.uianim) { // the nudge/pop are UI motion - gated; the wash below is a state, not motion, and stays a snap
        nudge = sinf(now * 0.006f) * 1.6f;
        if (rowIdx == arrowPopRow && now - arrowPopStartMs < 220) {
            float k = 1.0f - (now - arrowPopStartMs) / 220.0f;
            if (arrowPopDir < 0) popL = -5.0f * k;
            else if (arrowPopDir > 0) popR = 5.0f * k;
        }
    }
    if (selected) {
        float wc = y + L.bandOff, wh = L.washH / 2; // centred on the band centre, height clamped to the pitch
        UIRoundWash(hx0, wc - wh, hx1, wc + wh, 6.0f * L.s, L.s);
    }
    float tr = selected ? 1.0f : 0.80f, tg = selected ? 0.98f : 0.80f, tb = selected ? 0.92f : 0.74f;
    if (!adjustable) {
        // §6.2 (v1.97.0): the recomposed string - label + ": " +
        // value when a value exists - so a non-adjustable row's
        // state word is never silently dropped (the Guider rows'
        // non-adjustable states above all). Rows with no value
        // (Back, Reset, Graphics' Back) render byte-identically
        // to before: the recomposition is the label alone.
        string full = value.empty() ? label : label + ": " + value;
        UITextDrawCentered(cx, y, ts, 0, tr, tg, tb, 1.0f, RowVisual(full).c_str());
        return;
    }
    float ar = selected ? 0.92f : 0.72f, ag = selected ? 0.74f : 0.74f, ab = selected ? 0.42f : 0.70f;
    float wArrow = UITextWidth("<", ts, 0);
    { float avail = L.rowArrowL[rowIdx] - 14 * L.s - L.rowLabelX[rowIdx];
      float fs = FitTextSizeIn(label, ts, 12.0f, avail, 0, winW, winH, UiCommittedLang());
      UITextDraw(L.rowLabelX[rowIdx], y, fs, 0, tr, tg, tb, 1.0f, RowVisual(label).c_str()); }
    UITextDraw(L.rowArrowL[rowIdx] - wArrow / 2 - nudge + popL, y, ts, 0, ar, ag, ab, 1.0f, "<");
    { float avail = (L.rowArrowR[rowIdx] - L.rowArrowL[rowIdx]) - 28 * L.s;
      float fs = FitTextSizeIn(value, ts, 12.0f, avail, 0, winW, winH, UiCommittedLang());
      UITextDrawCentered(L.rowValueCx[rowIdx], y, fs, 0, tr, tg, tb, 1.0f, RowVisual(value).c_str()); }
    UITextDraw(L.rowArrowR[rowIdx] - wArrow / 2 + nudge + popR, y, ts, 0, ar, ag, ab, 1.0f, ">");
}

// Print-only: exercises the REAL layout functions and the REAL
// GraphicsRowDesc under controlled settings fixtures - every
// conditional branch of the ruled descriptions (not just the
// startup state), the longest labels and values against the
// fixed columns, non-overlapping hit bands, and every
// description wrapped into the detail area. Never fatal; the
// fixtures restore the player's settings.
static void ValidateSettingsLayoutIn(int vlang);
static void ValidateSettingsLayout() {
    static int seenLang = -1, seenW = 0, seenH = 0; static float seenScale = -1;
    int lang = UiCommittedLang(); float sc = UiLayoutScale();
    if (seenLang == lang && seenW == winW && seenH == winH && seenScale == sc) return;
    seenLang = lang; seenW = winW; seenH = winH; seenScale = sc;
    // Both languages, state snapshot/restore around each arm.
    Settings savedSettings = settings; int savedTheme = themeIndex; PawnState savedPawn = PawnStateRef();
    for (int vlang = 0; vlang < 2; vlang++) {
        settings = savedSettings; themeIndex = savedTheme; PawnStateRef() = savedPawn;
        PawnStateRef().lang = vlang;
        ValidateSettingsLayoutIn(vlang);
        settings = savedSettings; themeIndex = savedTheme; PawnStateRef() = savedPawn;
    }
}
static void ValidateSettingsLayoutIn(int vlang) {
    Settings savedSettings = settings;
    int savedTheme = themeIndex;
    char why[260] = "";
    auto expectDesc = [&](int row, const char* wantText, int wantVis, int wantCost, const char* wantNote) {
        if (why[0]) return;
        string t, n; int v, c;
        GraphicsRowDesc(row, t, v, c, n);
        if (vlang == 1) { // Arabic: branch identity via vis/cost + non-empty text (exact payload is the table's)
            if (t.empty() || v != wantVis || c != wantCost)
                snprintf(why, sizeof(why), "row %d branch (ar): got '%s' %d/%d, want vis/cost %d/%d", row, t.c_str(), v, c, wantVis, wantCost);
            return;
        }
        if (t != wantText || v != wantVis || c != wantCost || n != wantNote)
            snprintf(why, sizeof(why), "row %d branch: got '%s' %d/%d '%s', want '%s' %d/%d '%s'", row, t.c_str(), v, c, n.c_str(), wantText, wantVis, wantCost, wantNote);
    };
    // --- the ruled conditional branches ---
    settings.sceneshadow = 0;
    settings.shadows = 0; expectDesc(2, "Nothing casts shadows - neither the room nor the pieces.", 0, 0, "None");
    settings.shadows = 1; expectDesc(2, "Only the pieces cast shadows - the room stays unshadowed.", 0, 0, "None");
    settings.shadows = 2; expectDesc(2, "Only the pieces cast shadows - the room stays unshadowed.", 0, 0, "Piece map remains");
    settings.rich = 0; expectDesc(10, "The original flat look - simple shading, no soft shadows.", 5, 1, "");
    settings.rich = 1;
    if (RichActive()) expectDesc(10, "Per-pixel lighting and the Rich material-rendering path.", 5, 4, "");
    else expectDesc(10, "Rich could not start on this machine, so the game is using Classic.", 5, 1, "");
    settings.post = 0;
    if (RichActive()) expectDesc(13, "Rich draws directly to the screen without the finishing pass.", 0, 0, "");
    settings.rich = 0; expectDesc(13, "Post processing is a Rich-only path - inactive with Classic.", 0, 0, "");
    settings.hdrmsaa = 0; settings.post = 1; settings.rich = 1;
    if (RichActive()) {
        settings.fxaa = 1; expectDesc(14, "Single-sample HDR rendering - FXAA provides the finishing edge smoothing.", 0, 0, "");
        settings.fxaa = 0; expectDesc(14, "Single-sample HDR rendering, with no FXAA finishing pass.", 0, 0, "");
        settings.fxaa = 0; expectDesc(15, "The finished picture is shown exactly as the tone map leaves it - no softening pass.", 0, 0, "");
    }
    settings.post = 0; settings.fxaa = 1; expectDesc(14, "HDR MSAA is used only with Rich + Post processing - inactive under the current settings.", 0, 0, "");
    settings.fxaa = 0; expectDesc(15, "FXAA applies only to Rich + Post processing - inactive under the current settings.", 0, 0, "");
    settings.rich = 0; settings.post = 1; settings.hdrmsaa = 0;
    expectDesc(14, "HDR MSAA is used only with Rich + Post processing - inactive under the current settings.", 0, 0, "");
    settings.rich = 1;
    if (RichActive()) {
        settings.boarddetail = 1; expectDesc(17, "A faint wood relief on the board, made from the game's own grain - it catches the light as the camera moves.", 1, 1, "Board only");
        settings.boarddetail = 0; expectDesc(17, "The board shades from flat normals - no relief.", 0, 0, "Rich only");
    }
    settings.rich = 0; settings.boarddetail = 1;
    expectDesc(17, "A faint wood relief on the board, made from the game's own grain. Rich renderer only.", 0, 0, "Rich only");
    // --- hit-test round-trips. The centre of every row's hit
    // band must map back to that row through PageRowAt - the
    // same function the mouse handlers call - for Settings
    // (rows 0-6) and Graphics (rows 0-18, Back included) in both
    // modes; the sizes below produce single-column AND
    // two-column Graphics, so the coverage does not depend on
    // the geometry loop.
    if (!why[0]) {
        const int hw[3] = {700, 1280, 1536};
        const int hh[3] = {700, 720, 864};
        for (int t = 0; t < 3 && !why[0]; t++)
            for (int kind = 0; kind < 2 && !why[0]; kind++) {
                SettingsLayout L = ComputeSettingsLayout(hw[t], hh[t], kind);
                for (int i = 0; i < L.rows; i++) {
                    float mx = (L.rowHitX0[i] + L.rowHitX1[i]) / 2;
                    float gy = (L.rowBandBot[i] + L.rowBandTop[i]) / 2;
                    int got = PageRowAt(L, mx, gy);
                    if (got != i) {
                        snprintf(why, sizeof(why), "hit round-trip: %s row %d centre at %dx%d mapped to %d", kind == 0 ? "Settings" : "Graphics", i, hw[t], hh[t], got);
                        break;
                    }
                }
            }
        if (!why[0]) { // the two-column 8 -> 9 column seam, explicitly
            SettingsLayout L = ComputeSettingsLayout(1536, 864, 1);
            if (L.mode != 1) snprintf(why, sizeof(why), "hit round-trip: 1536x864 Graphics is not two-column");
            else {
                float mx8 = (L.rowHitX0[8] + L.rowHitX1[8]) / 2, gy8 = (L.rowBandBot[8] + L.rowBandTop[8]) / 2;
                float mx9 = (L.rowHitX0[9] + L.rowHitX1[9]) / 2, gy9 = (L.rowBandBot[9] + L.rowBandTop[9]) / 2;
                if (PageRowAt(L, mx8, gy8) != 8 || PageRowAt(L, mx9, gy9) != 9)
                    snprintf(why, sizeof(why), "hit round-trip: the two-column 8/9 seam does not map back");
            }
        }
    }
    if (why[0]) printf("[settings-layout] branches FAIL: %s\n", why);

    // --- worst-case content under fixtures ---
    vector<pair<string, string>> parts;
    vector<string> descs;
    vector<string> notes;
    auto addParts = [&](const string& full) { string a, b; SplitRowLabel(full, a, b); parts.push_back({RowVisual(a), RowVisual(b)}); }; // measures the drawn (shaped) forms under Arabic - Step 1
    auto addDesc = [&](int row) { string t, n; int v, c; GraphicsRowDesc(row, t, v, c, n); if (!t.empty()) descs.push_back(t); if (!n.empty()) notes.push_back(n); };
    settings = savedSettings;
    settings.musicVol = 100; settings.sfxVol = 100;
    for (int sc = 0; sc < SCENE_COUNT; sc++) { settings.scene = sc;
        for (int th = 0; th < THEME_COUNT; th++) { themeIndex = th;
            for (int cs = 0; cs < 3; cs++) { settings.camSpeed = cs;
                for (int i = 0; i < SETTINGS_ROWS; i++) addParts(SettingsRowLabel(i)); } } }
    for (int p = 0; p < PRESET_TIERS; p++) { // the preset row's tier states (+ Recommended/Custom below)
        settings.shadows = PRESET_VALS[p][PF_SHADOWS]; settings.sceneshadow = PRESET_VALS[p][PF_SCENESHADOW]; settings.quality = PRESET_VALS[p][PF_QUALITY];
        settings.mapsize = PRESET_MAPSIZE[PRESET_VALS[p][PF_MAPSIZE_IDX]]; settings.hdrmsaa = PRESET_VALS[p][PF_HDRMSAA]; settings.post = PRESET_VALS[p][PF_POST];
        settings.fxaa = PRESET_VALS[p][PF_FXAA]; settings.aniso = PRESET_VALS[p][PF_ANISO]; settings.boarddetail = PRESET_VALS[p][PF_BOARDDETAIL];
        settings.autopreset = 1; settings.rectier = p; addParts(GraphicsRowLabel(0));
        settings.autopreset = 0; addParts(GraphicsRowLabel(0));
    }
    settings.autopreset = 0; settings.quality = (settings.quality + 1) % 3; addParts(GraphicsRowLabel(0)); // Custom
    int iter = 0;
    for (int rich = 0; rich < 2; rich++) for (int post = 0; post < 2; post++) for (int fx = 0; fx < 2; fx++)
    for (int ms = 0; ms < 3; ms++) for (int sh = 0; sh < 3; sh++) for (int ss = 0; ss < 2; ss++)
    for (int bd = 0; bd < 2; bd++) for (int an = 0; an < 4; an++, iter++) {
        static const int msv[3] = {0, 2, 4}, anv[4] = {1, 2, 4, 8}, qv[3] = {0, 1, 2}, szv[4] = {512, 1024, 2048, 4096};
        settings.rich = rich; settings.post = post; settings.fxaa = fx; settings.hdrmsaa = msv[ms];
        settings.shadows = sh; settings.sceneshadow = ss; settings.boarddetail = bd; settings.aniso = anv[an];
        settings.quality = qv[iter % 3]; settings.mapsize = szv[iter % 4]; settings.fpscap = iter % 3;
        settings.anim = iter % 2; settings.perf = (iter / 2) % 2; settings.cine = (iter / 4) % 2;
        for (int i = 0; i < GRAPHICS_ROWS; i++) {
            if (i == 8) continue; // Resolution depends only on (resw, resh), tested once per size below
            addParts(GraphicsRowLabel(i)); addDesc(i);
        }
    }
    for (int ri = 0; ri < 3; ri++) {
        settings.resw = ri == 0 ? 0 : ri == 1 ? 1280 : 1536;
        settings.resh = ri == 0 ? 0 : ri == 1 ? 720 : 864;
        addParts(GraphicsRowLabel(8));
        addDesc(8);
    }
    sort(parts.begin(), parts.end());
    parts.erase(unique(parts.begin(), parts.end()), parts.end());
    // the resolution transaction's descriptions cannot be fixtured
    // (they need a live mode switch) - their texts are measured as
    // literals, in the sizes the ladder can produce
    if (vlang == 0) descs.push_back("The new mode is on screen. Enter keeps it; Esc or the countdown running out reverts it.");
    if (vlang == 0) descs.push_back("Switching the display - the new mode is being checked before you are asked.");
    if (vlang == 0) descs.push_back("Larger than your display's 1536x864 - windowed use only; fullscreen will refuse it by name.");
    if (vlang == 0) descs.push_back("Windowed mode uses 1536x864; fullscreen switches the display to it directly - already confirmed on this monitor.");
    sort(descs.begin(), descs.end());
    descs.erase(unique(descs.begin(), descs.end()), descs.end());
    const char* noteLiterals[12] = {"No measured GPU gain", "Follows your screen size", "Piece map remains", "Rich + Post only", "Classic + Rich", "Board only", "Least GPU work", "Most GPU work", "Rich only", "Negligible", "Display", "None"};
    if (vlang == 0) for (int i = 0; i < 12; i++) notes.push_back(noteLiterals[i]);
    sort(notes.begin(), notes.end());
    notes.erase(unique(notes.begin(), notes.end()), notes.end());

    // the exact responsive breakpoint - 847 single, 848
    // two-column (3B-scale: 844s plate + 2px margins)
    if (!why[0]) {
        const int probes[5] = {830, 847, 848, 849, 850};
        const int wantMode[5] = {0, 0, 1, 1, 1};
        for (int i = 0; i < 5; i++) {
            SettingsLayout P = ComputeSettingsLayout(probes[i], 700, 1);
            if (P.mode != wantMode[i]) { snprintf(why, sizeof(why), "breakpoint probe %dx700 gave mode %d, expected %d", probes[i], P.mode, wantMode[i]); break; }
        }
    }

    const int sizes[5][2] = {{700, 700}, {1280, 720}, {1536, 864}, {640, 480}, {640, 1000}}; // 3B-scale: floor + tall/narrow
    for (int si = 0; si < 5; si++) {
        int w = sizes[si][0], h = sizes[si][1];
        float s = UiLayoutScaleFor(w, h);
        char fail[260] = "";
        if (why[0]) snprintf(fail, sizeof(fail), "%s", why);
        for (int kind = 0; kind < 2 && !fail[0]; kind++) {
            SettingsLayout L = ComputeSettingsLayout(w, h, kind);
            // mode expectations - Settings is never two-column;
            // Graphics is at the owner's sizes
            int wantMode = (kind == 1 && w >= 848 * s) ? 1 : 0;
            if (L.mode != wantMode) snprintf(fail, sizeof(fail), "kind %d mode %d, expected %d at %dx%d", kind, L.mode, wantMode, w, h);
            if (!fail[0]) {
                if (L.mode == 1) { if (fabsf(L.pitch - 36 * s) > 0.01f || L.textSize != 17) snprintf(fail, sizeof(fail), "two-column pitch/text %.1f/%.0f, expected 36/17", L.pitch, L.textSize); }
                else if (L.pitch < 20 * s - 0.01f || L.pitch > (kind == 0 ? 34.0f : 30.0f) * s + 0.01f || L.textSize != 19)
                    snprintf(fail, sizeof(fail), "kind %d pitch %.1f or text %.0f outside its single-column bounds", kind, L.pitch, L.textSize);
            }
            if (!fail[0] && (L.titleBase > h || L.foot2Base < 0))
                snprintf(fail, sizeof(fail), "kind %d fixed lines escape the window", kind);
            for (int i = 0; i < L.rows && !fail[0]; i++)
                if (L.rowHitX0[i] < 0 || L.rowHitX1[i] > w) snprintf(fail, sizeof(fail), "kind %d row %d hit range escapes the window", kind, i);
            // band tiling from the stored per-row bounds:
            // consecutive rows within one stack share an edge
            if (!fail[0]) {
                if (L.mode == 1) {
                    for (int i = 2; i <= 8 && !fail[0]; i++)
                        if (fabsf(L.rowBandBot[i - 1] - L.rowBandTop[i]) > 0.6f) snprintf(fail, sizeof(fail), "kind %d bands do not tile at row %d", kind, i);
                    const int rIds[8] = {9, 11, 12, 13, 14, 15, 16, 17};
                    for (int k = 1; k < 8 && !fail[0]; k++)
                        if (fabsf(L.rowBandBot[rIds[k - 1]] - L.rowBandTop[rIds[k]]) > 0.6f) snprintf(fail, sizeof(fail), "kind %d bands do not tile at row %d", kind, rIds[k]);
                    if (!fail[0]) {
                        float gapL = L.rowBandBot[8] - L.rowBandTop[L.rows - 1], gapR = L.rowBandBot[17] - L.rowBandTop[L.rows - 1];
                        if (gapL < 12 * s - 0.6f || gapR < 12 * s - 0.6f) snprintf(fail, sizeof(fail), "Back band crowds a column (gaps %.1f/%.1f)", gapL, gapR);
                    }
                } else if (kind == 0) {
                    for (int i = 1; i < L.rows && !fail[0]; i++)
                        if (fabsf(L.rowBandBot[i - 1] - L.rowBandTop[i]) > 0.6f) snprintf(fail, sizeof(fail), "kind %d hit bands do not tile exactly at row %d", kind, i);
                } else {
                    const int* gfxOrder = GFX_ORDER; // the one shared order (Batch 4A)
                    for (int k = 1; k < L.rows && !fail[0]; k++)
                        if (fabsf(L.rowBandBot[gfxOrder[k - 1]] - L.rowBandTop[gfxOrder[k]]) > 0.6f) snprintf(fail, sizeof(fail), "kind %d hit bands do not tile exactly at slot %d", kind, k);
                }
            }
            if (!fail[0] && kind == 1 && L.mode == 1) {
                float cx = w / 2.0f;
                for (int i = 0; i < L.rows - 1 && !fail[0]; i++) {
                    if (i == 18) continue; // the guide row is a full-span row by design (Separation §4.2), span-checked with Back below - not a column row (the validator's table predates it; its column expectation never matched the span the layout builds)
                    bool isLeft = (i == 10) || (i >= 1 && i <= 8);
                    float wantX0 = isLeft ? cx - 398 * s : cx + 14 * s;
                    float wantY;
                    if (i == 10 || i == 0) wantY = h - 148 * s;
                    else {
                        int slot = (i <= 8) ? (i - 1) : (i == 9 ? 0 : i - 10);
                        wantY = h - 198 * s - slot * L.pitch;
                    }
                    if (fabsf(L.rowHitX0[i] - wantX0) > 0.6f || fabsf(L.rowHitX1[i] - (wantX0 + 384 * s)) > 0.6f)
                        snprintf(fail, sizeof(fail), "row %d column [%.1f, %.1f], expected [%.1f, %.1f]", i, L.rowHitX0[i], L.rowHitX1[i], wantX0, wantX0 + 384 * s);
                    else if (fabsf(L.rowBase[i] - wantY) > 0.6f)
                        snprintf(fail, sizeof(fail), "row %d baseline %.1f off the column stack (expected %.1f)", i, L.rowBase[i], wantY);
                }
                if (!fail[0] && (fabsf(L.rowHitX0[18] - (cx - 398 * s)) > 0.6f || fabsf(L.rowHitX1[18] - (cx + 398 * s)) > 0.6f))
                    snprintf(fail, sizeof(fail), "guide row hit range is not the full two-column span");
                if (!fail[0] && (fabsf(L.rowHitX0[L.rows - 1] - (cx - 398 * s)) > 0.6f || fabsf(L.rowHitX1[L.rows - 1] - (cx + 398 * s)) > 0.6f))
                    snprintf(fail, sizeof(fail), "Back hit range is not the full two-column span");
                else if (!fail[0] && fabsf(L.rowBase[L.rows - 1] - (h - 534 * s)) > 0.6f)
                    snprintf(fail, sizeof(fail), "Back baseline %.1f, expected %.1f", L.rowBase[L.rows - 1], h - 534 * s); // h - 534s: the guide row took Back's old slot in §4.2 and pushed Back one pitch lower - the h - 498s expectation predates it (masked until now by the row-18 column failure short-circuiting this section)
            }
            // the explicit action rects: inside the hit range,
            // arrow centres inside them, mutually disjoint
            for (int i = 0; i < L.rows - 1 && !fail[0]; i++) {
                if (L.rowActL0[i] < L.rowHitX0[i] || L.rowActR1[i] > L.rowHitX1[i] || L.rowActL1[i] >= L.rowActR0[i])
                    snprintf(fail, sizeof(fail), "kind %d row %d action rects escape or overlap", kind, i);
                else if (L.rowArrowL[i] < L.rowActL0[i] || L.rowArrowL[i] > L.rowActL1[i] || L.rowArrowR[i] < L.rowActR0[i] || L.rowArrowR[i] > L.rowActR1[i])
                    snprintf(fail, sizeof(fail), "kind %d row %d arrow centre outside its action rect", kind, i);
            }
            if (!fail[0] && kind == 1) {
                float minBand = 1e9f, minWash = 1e9f;
                for (int i = 0; i < L.rows; i++) {
                    if (L.rowBandBot[i] < minBand) minBand = L.rowBandBot[i];
                    float wb = L.rowBase[i] + L.bandOff - L.washH / 2;
                    if (wb < minWash) minWash = wb;
                }
                float bandFloor = (L.mode == 1) ? 153 * s : L.regionBottom; // the two-column stack is fixed-pitch: Back's band bottom sits at 153.4s by construction since §4.2 added the guide row above it - the 156s reserve is the single-column floor (where the pitch is derived from it); the description itself stays guarded by the wash check below, at both modes
                if (minBand < bandFloor - 0.6f) snprintf(fail, sizeof(fail), "lowest band bottom %.0f above the detail reserve %.0f", minBand, bandFloor);
                else if (minWash < L.descBase + 12 * s - 0.6f) snprintf(fail, sizeof(fail), "lowest wash crowds the description");
            }
        }
        SettingsLayout L = ComputeSettingsLayout(w, h, 1);
        float ts = L.textSize;
        float glyphW = UITextWidthAtSize("<", ts, 0, w, h);
        const char* worstValues[6] = {"Recommended (Very High)", "Rich (unavailable - Classic)", "1536x864 (confirming...)", "Native (confirming...)", "8x (unavailable)", "4x (2x active)"};
        const char* worstLabels[5] = {"Performance overlay", "Cinematic camera", "Aniso filtering", "Post processing", "Effects volume"};
        float worstValW = 0;
        for (size_t i = 0; i < parts.size(); i++) { float vw = UITextWidthAtSize(parts[i].second.c_str(), ts, 0, w, h); if (vw > worstValW) worstValW = vw; }
        for (int i = 0; i < 6; i++) { float vw = UITextWidthAtSize(worstValues[i], ts, 0, w, h); if (vw > worstValW) worstValW = vw; }
        // representative rows: row 0 single-column; rows 0 and 9
        // two-column. EVERY label/value fixture (the full parts
        // sweep plus the worst-case literals) is measured against
        // each representative row's geometry - the horizontal
        // geometry is shared within a column, so one row per
        // column carries the whole fixture set; testing only the
        // text that belongs to rows 0/9 would miss the worst
        // cases (e.g. "Performance overlay" lives on row 6)
        int repRows[2] = {0, L.mode == 1 ? 9 : 0};
        int repCount = L.mode == 1 ? 2 : 1;
        for (int ri = 0; ri < repCount && !fail[0]; ri++) {
            int r = repRows[ri];
            float labelColW = L.rowActL0[r] - L.rowLabelX[r] - 6 * s;
            float valueColW = (L.rowArrowR[r] - L.rowArrowL[r]) - glyphW - 16 * s;
            for (size_t i = 0; i < parts.size() && !fail[0]; i++) {
                if (!parts[i].first.empty() && [&]{ float lw = UITextWidthAtSize(parts[i].first.c_str(), ts, 0, w, h);
                        float fs = lw > labelColW ? ts * labelColW / lw : ts; if (fs < 12.0f) fs = 12.0f;
                        return UITextWidthAtSize(parts[i].first.c_str(), fs, 0, w, h) > labelColW + 0.6f; }())
                    snprintf(fail, sizeof(fail), "label '%s' wider than its column", parts[i].first.c_str());
                else if (!parts[i].second.empty() && UITextWidthAtSize(parts[i].second.c_str(), ts, 0, w, h) > valueColW)
                    snprintf(fail, sizeof(fail), "value '%s' wider than its column", parts[i].second.c_str());
            }
            for (int i = 0; i < 6 && !fail[0]; i++)
                if (UITextWidthAtSize(worstValues[i], ts, 0, w, h) > valueColW)
                    snprintf(fail, sizeof(fail), "worst-case value '%s' wider than its column", worstValues[i]);
            for (int i = 0; i < 5 && !fail[0]; i++)
                if (UITextWidthAtSize(worstLabels[i], ts, 0, w, h) > labelColW)
                    snprintf(fail, sizeof(fail), "worst-case label '%s' wider than its column", worstLabels[i]);
        }
        // the action-rect property: no action rect overlaps the
        // worst-case value bounds, in either mode
        if (!fail[0]) {
            float hw = worstValW / 2;
            for (int i = 0; i < L.rows - 1 && !fail[0]; i++) {
                float v0 = L.rowValueCx[i] - hw, v1 = L.rowValueCx[i] + hw;
                if (L.rowActL1[i] > v0 + 0.6f || L.rowActR0[i] < v1 - 0.6f)
                    snprintf(fail, sizeof(fail), "row %d action rect overlaps the worst-case value bounds", i);
            }
        }
        for (size_t i = 0; i < descs.size() && !fail[0]; i++) {
            string lines[2];
            // v1.98.3: the fit is proven against the inspector
            // card's own width - the plate span the DrawGraphics
            // draw wraps to - not the window's (see WrapDescLines)
            float plateW = (L.rowHitX1[L.rows - 1] + 24.0f * s) - (L.rowHitX0[L.rows - 1] - 24.0f * s);
            int n = WrapDescLines(descs[i], (int)plateW, w, h, lines);
            if (n > 2) snprintf(fail, sizeof(fail), "description wraps to %d lines: '%s'", n, descs[i].c_str());
            // prove the wrapped lines themselves fit - a single
            // word wider than the line bypasses the wrap condition
            // when the current line is empty
            float maxW = plateW - 64.0f * s;
            for (int li = 0; li < n && li < 2 && !fail[0]; li++)
                if (UITextWidthAtSize(lines[li].c_str(), 14, 0, w, h) > maxW + 0.6f)
                    snprintf(fail, sizeof(fail), "description line wider than the detail area: '%s'", lines[li].c_str());
        }
        if (!fail[0]) {
            // BOTH meter labels, and every distinct note the
            // fixtures actually produced - each note must start
            // after the cost meter's final block and end inside
            // the window
            if (UITextWidthAtSize(RowVisual(UiString(UIS_METER_VISUAL)).c_str(), 11, 0, w, h) > 170 * s ||
                UITextWidthAtSize(RowVisual(UiString(UIS_METER_COST)).c_str(), 11, 0, w, h) > 170 * s)
                snprintf(fail, sizeof(fail), "a meter label is wider than its span");
            float meterCx = w / 2.0f + L.meterOff;
            float blocksEnd = meterCx - 50 * s + 4 * L.meterBlockPitch + L.meterBlockW;
            float noteStart = meterCx + 60 * s;
            if (!fail[0] && noteStart < blocksEnd)
                snprintf(fail, sizeof(fail), "meter note starts before the final block ends");
            for (size_t i = 0; i < notes.size() && !fail[0]; i++) {
                float end = noteStart + UITextWidthAtSize(notes[i].c_str(), 12, 0, w, h);
                if (end > w - 8 * s) snprintf(fail, sizeof(fail), "meter note '%s' runs off the window", notes[i].c_str());
            }
        }
        printf("[settings-layout] %dx%d %s%s\n", w, h, fail[0] ? "FAIL: " : "OK", fail);
        fflush(stdout);
    }
    settings = savedSettings;
    themeIndex = savedTheme;
}

// -------------------- Controls page + layout validator --------------------
// The 22 bindings - file-scope so the validator measures the
// REAL pairs the page draws.
struct ControlsRow { const char* key; UiStrId act; }; // D5: the key names stay; the action descriptions flip through the table
static const ControlsRow CONTROLS_LEFT[] = {
    {"Click", UIS_CTL_L1}, {"Drag", UIS_CTL_L2},
    {"Wheel", UIS_CTL_L3}, {"Left / Right", UIS_CTL_L4},
    {"U", UIS_CTL_L5}, {"F", UIS_CTL_L6},
    {"H", UIS_CTL_L7}, {"Tab", UIS_CTL_L8},
    {"V", UIS_CTL_L9}, {"Esc", UIS_CTL_L10}
};
static const ControlsRow CONTROLS_RIGHT[] = {
    {"A", UIS_CTL_R1}, {"C", UIS_CTL_R2},
    {"1 / 2 / 3", UIS_CTL_R3}, {"K", UIS_CTL_R4}, {"T", UIS_CTL_R5},
    {"D", UIS_CTL_R6}, {"X", UIS_CTL_R7},
    {"P / L", UIS_CTL_R8}, {"M", UIS_CTL_R9}, {"N / R", UIS_CTL_R10},
    {"B", UIS_CTL_R11}, {"F11", UIS_CTL_R12}
};
// Batch 4A (L17-controls): counts derived from the tables and
// shared by draw and validator - the duplicated 10/12 literals
// could drift from the tables they described.
constexpr int CONTROLS_LEFT_COUNT = (int)(sizeof(CONTROLS_LEFT) / sizeof(CONTROLS_LEFT[0]));
constexpr int CONTROLS_RIGHT_COUNT = (int)(sizeof(CONTROLS_RIGHT) / sizeof(CONTROLS_RIGHT[0]));
constexpr int CONTROLS_MAX_ROWS =
    CONTROLS_LEFT_COUNT > CONTROLS_RIGHT_COUNT ? CONTROLS_LEFT_COUNT : CONTROLS_RIGHT_COUNT;
static const ControlsRow* ControlsColumnRows(int c) { return c == 0 ? CONTROLS_LEFT : CONTROLS_RIGHT; }
static int ControlsColumnCount(int c) { return c == 0 ? CONTROLS_LEFT_COUNT : CONTROLS_RIGHT_COUNT; }

struct ControlsLayout {
    float s = 1;
    float titleBase = 0, footBase = 0;
    float keyX[2] = {0, 0}, actX[2] = {0, 0};
    float rowY0 = 0, pitch = 0;
};

static ControlsLayout ComputeControlsLayout(int w, int h) {
    ControlsLayout L;
    float s = UiLayoutScaleFor(w, h);
    L.s = s;
    float cx = w / 2.0f;
    L.titleBase = h - 140 * s; // title at 0.80h
    L.rowY0 = h - 210 * s;     // first row at 0.70h
    L.pitch = 27 * s;          // row pitch, scaled with the window
    L.keyX[0] = cx - 320 * s; L.actX[0] = L.keyX[0] + 105 * s;
    L.keyX[1] = cx + 15 * s;  L.actX[1] = L.keyX[1] + 105 * s;
    L.footBase = 70 * s;       // footer at 0.10h
    return L;
}

#ifdef _WIN32
#include <direct.h>
#define P4_GETCWD _getcwd
#define P4_CHDIR _chdir
#define P4_MKDIR(p) _mkdir(p)
#define P4_RMDIR _rmdir
#else
#include <unistd.h>
#include <sys/stat.h>
#define P4_GETCWD getcwd
#define P4_CHDIR chdir
#define P4_MKDIR(p) mkdir(p, 0777)
#define P4_RMDIR rmdir
#endif

// The uianim persistence checks, run ONCE inside a private
// temp directory so the player's settings.txt is never
// touched: a file without uianim= keeps the default On, and
// both On and Off survive a save/load round trip. State
// audit: the settings struct, the Pawn state and the working
// directory are saved and restored, and the temp files are
// removed - this check writes only inside its own temp dir.
// The Pawn state rides along because LoadSettings is not a
// pure settings read: its post-parse normalization runs
// against the live Pawn state, and this check's test file
// carries no pawn keys and no schema marker, so the legacy
// migrations would rewrite a real guide record (an
// in-progress guide back to its first stop, its covered
// record wiped) and the damage would persist at the next
// ordinary save. The snapshot below is the whole defence:
// nothing this check loads or saves may outlive it.
static void ValidateUianimPersistence() {
#ifdef STAUNTON_VALIDATE_PHASE4 // L11: body exists only in opt-in test/diagnostic build
    static bool done = false;
    if (done) return;
    done = true;
    Settings savedSettings = settings;
    PawnState savedPawn = PawnStateRef();
    const char* fail = NULL;
    char cwd[1024];
    if (!P4_GETCWD(cwd, sizeof(cwd))) { printf("[phase4-persist] uianim persistence FAIL: could not read the working directory\n"); fflush(stdout); return; }
    // a UNIQUE directory, created exclusively for this run -
    // never a fixed or shared path, and never entered if it
    // already existed, so the check cannot overwrite or delete
    // files it did not create. Setup failures are test
    // failures, not skips.
    char dir[1200] = "";
    bool dirCreated = false; // cleanup may only ever touch a directory THIS run created
#ifdef _WIN32
    char root[MAX_PATH];
    DWORD tn = GetTempPathA(MAX_PATH, root);
    if (!tn || tn >= MAX_PATH) fail = "no temp path available";
    else {
        snprintf(dir, sizeof(dir), "%sstaunton_persist_%lu_%lu", root, (unsigned long)GetCurrentProcessId(), (unsigned long)GetTickCount());
        if (!CreateDirectoryA(dir, NULL)) fail = "could not create a unique temp directory";
        else dirCreated = true;
    }
#else
    {
        char tmpl[] = "/tmp/staunton_persist_XXXXXX";
        if (!mkdtemp(tmpl)) fail = "could not create a unique temp directory";
        else { snprintf(dir, sizeof(dir), "%s", tmpl); dirCreated = true; }
    }
#endif
    bool entered = false;
    if (!fail) { entered = (P4_CHDIR(dir) == 0); if (!entered) fail = "could not enter the temp directory"; }
    if (!fail) {
        FILE* f = fopen("settings.txt", "w");
        if (!f) fail = "could not create the test settings file"; // a failed create must not let the default value pass the test untested
        else { fputs("music=35\npanel=1\n", f); if (fclose(f) != 0) fail = "could not write the test settings file"; }
    }
    if (!fail) {
        settings = Settings();
        LoadSettings();
        if (!settings.uianim) fail = "a missing uianim key did not keep the default On";
    }
    if (!fail) {
        settings = savedSettings; settings.uianim = false;
        if (!SaveSettings()) fail = "SaveSettings failed in the temp dir";
        else { settings = Settings(); LoadSettings(); if (settings.uianim) fail = "uianim Off did not survive the round trip"; }
    }
    if (!fail) {
        settings = savedSettings; settings.uianim = true;
        if (!SaveSettings()) fail = "SaveSettings failed in the temp dir";
        else { settings = Settings(); LoadSettings(); if (!settings.uianim) fail = "uianim On did not survive the round trip"; }
    }
    // cleanup and the trip back are checked too: a failure
    // here is a test failure, not a silent side effect
    if (entered) { remove("settings.txt"); remove(SettingsTmpPath().c_str()); }
    bool backOk = (P4_CHDIR(cwd) == 0);
    if (backOk) { char now[1024]; backOk = P4_GETCWD(now, sizeof(now)) && strcmp(now, cwd) == 0; }
    if (!backOk && !fail) fail = "the working directory was not restored";
    // removal only for a directory this run created, and only
    // once we are verifiably back outside it - if the restore
    // failed we may still be inside, so the directory is
    // preserved and the failure above stands
    if (dirCreated && backOk && P4_RMDIR(dir) != 0 && !fail) fail = "could not remove the temp directory";
    settings = savedSettings;
    PawnStateRef() = savedPawn; // the check's loads ran the post-parse normalization against the live state - none of it stands
    printf("[phase4-persist] uianim persistence %s%s\n", fail ? "FAIL: " : "OK", fail ? fail : "");
    fflush(stdout);
#endif // STAUNTON_VALIDATE_PHASE4
}

// Print-only: the three animated-surface layouts at the three
// sizes, the REAL GameOverParts under status fixtures
// (the status identity + gameEnd saved and restored - the live game is untouched),
// the promotion rect identity, and all 22 Controls pairs
// measured for real.
static void ValidatePhase4In(int vlang);
static void ValidatePhase4() {
#ifdef STAUNTON_VALIDATE_PHASE4
    static int seenLang = -1, seenW = 0, seenH = 0; static float seenScale = -1;
    int lang = UiCommittedLang(); float sc = UiLayoutScale();
    if (seenLang == lang && seenW == winW && seenH == winH && seenScale == sc) return;
    seenLang = lang; seenW = winW; seenH = winH; seenScale = sc;
    Settings savedSettings = settings; int savedTheme = themeIndex; PawnState savedPawn = PawnStateRef();
    GameStatus savedStatus = gameStatus; GameEndState savedEnd = gameEnd;
    for (int vlang = 0; vlang < 2; vlang++) {
        settings = savedSettings; themeIndex = savedTheme; PawnStateRef() = savedPawn;
        gameStatus = savedStatus; gameEnd = savedEnd;
        PawnStateRef().lang = vlang;
        ValidatePhase4In(vlang);
        settings = savedSettings; themeIndex = savedTheme; PawnStateRef() = savedPawn;
        gameStatus = savedStatus; gameEnd = savedEnd;
    }
#endif
}
static void ValidatePhase4In(int vlang) {
#ifdef STAUNTON_VALIDATE_PHASE4 // L11: body exists only in opt-in test/diagnostic build
    (void)vlang;
    ValidateUianimPersistence();

    // the ten-row Settings wiring (the Guider rows landed with
    // the Pawn: 6 toggle, 7 reset action, 8 tour; Back stays last)
    {
        bool savedAnim = settings.uianim;
        char sfail[160] = "";
        if (SETTINGS_ROWS != 12) snprintf(sfail, sizeof(sfail), "SETTINGS_ROWS is %d, expected 12", SETTINGS_ROWS);
        settings.uianim = true;
        if (!sfail[0] && vlang == 0 && SettingsRowLabel(5) != "UI animations: On") snprintf(sfail, sizeof(sfail), "row 5 reads '%s' with animations on", SettingsRowLabel(5).c_str());
        settings.uianim = false;
        if (!sfail[0] && vlang == 0 && SettingsRowLabel(5) != "UI animations: Off") snprintf(sfail, sizeof(sfail), "row 5 reads '%s' with animations off", SettingsRowLabel(5).c_str());
        if (!sfail[0] && vlang == 0 && SettingsRowLabel(11) != "Back") snprintf(sfail, sizeof(sfail), "row 11 is '%s', expected Back", SettingsRowLabel(11).c_str());
        for (int r = 6; r <= 10 && !sfail[0]; r++)
            if (SettingsRowLabel(r).empty()) snprintf(sfail, sizeof(sfail), "Guider row %d has no label", r);
        if (!sfail[0]) { // every Guider-row description must fit its two-line help area at the reference size
            // v1.98.3: wrapped at the PLATE's width, as DrawSettings
            // now draws them - the tour row's text is the longest,
            // and at the window's width it fit the window while
            // spilling past the plate (the owner's screenshot)
            SettingsLayout L7 = ComputeSettingsLayout(700, 700, 0);
            float plateW7 = (L7.rowHitX1[0] + 24.0f * L7.s) - (L7.rowHitX0[0] - 24.0f * L7.s);
            for (int r = 6; r <= 10 && !sfail[0]; r++) {
                string dlines[2];
                int dn = WrapDescLines(PawnSettingsRowDesc(r), (int)plateW7, 700, 700, dlines);
                if (dn < 1 && PawnSettingsRowDesc(r)[0]) snprintf(sfail, sizeof(sfail), "the row %d description wraps to %d lines at the plate width", r, dn); // 3A: >2 lines present completely plate-backed; empty desc is 0 lines
            }
        }
        settings.uianim = savedAnim;
        printf("[phase4-layout] settings rows %s%s\n", sfail[0] ? "FAIL: " : "OK", sfail);
        fflush(stdout);
    }

    // ---- game over: every GameOverParts branch, for real ----
    // Step 2: the fixtures are (status, gameEnd) identities now -
    // the same eleven branches the string fixtures covered, plus
    // the agreed-draw reason that used to be a parse remainder.
    GameStatus savedStatus = gameStatus;
    GameEndState savedEnd = gameEnd;
    struct Fixture { GameStatus st; GameEndState end; const char* title; const char* sub; };
    auto mkStatus = [](GameStatusId code, Side side) { GameStatus g; g.code = code; g.payload.side = side; return g; };
    auto mkLoaded = [](int moves, PgnLoadedEndingKind ending) { GameStatus g; g.code = GS_PGN_LOADED; g.payload.pgn.moveCount = moves; g.payload.pgn.ending = ending; return g; };
    auto mkEnd = [](GameEndKind kind, Side side) { GameEndState e; e.kind = kind; e.side = side; return e; };
    auto mkImported = [](PgnLoadedEndingKind ending) { GameEndState e; e.kind = GameEndKind::ImportedResult; e.imported = ending; return e; }; // the result kind rides gameEnd now (Step 2 fix round), not the loaded payload
    const Fixture fixtures[11] = {
        { mkStatus(GS_CHECKMATE, Side::White), mkEnd(GameEndKind::Checkmate, Side::White), "White wins", "by checkmate" },
        { mkStatus(GS_CHECKMATE, Side::Black), mkEnd(GameEndKind::Checkmate, Side::Black), "Black wins", "by checkmate" },
        { mkStatus(GS_STALEMATE, Side::White), mkEnd(GameEndKind::Stalemate, Side::White), "Draw", "by stalemate" },
        { mkStatus(GS_FLAG_FALL, Side::White), mkEnd(GameEndKind::FlagFall, Side::White), "White wins", "on time" },
        { mkStatus(GS_FLAG_FALL, Side::Black), mkEnd(GameEndKind::FlagFall, Side::Black), "Black wins", "on time" },
        { mkStatus(GS_RESIGNED, Side::Black), mkEnd(GameEndKind::Resignation, Side::Black), "White wins", "by resignation" },
        { mkStatus(GS_DRAW_FIFTY, Side::White), mkEnd(GameEndKind::FiftyMove, Side::White), "Draw", "fifty-move rule" },
        { mkStatus(GS_DRAW_MATERIAL, Side::White), mkEnd(GameEndKind::InsufficientMaterial, Side::White), "Draw", "insufficient material" },
        { mkLoaded(23, PgnLoadedEndingKind::BlackWins), mkEnd(GameEndKind::Checkmate, Side::Black), "Black wins", "by checkmate" }, // a board-ended import keeps its real reason (the §3 recursion)
        { mkLoaded(9, PgnLoadedEndingKind::WhiteWins), mkImported(PgnLoadedEndingKind::WhiteWins), "White wins", "final result imported from PGN" },
        { mkStatus(GS_DRAW_AGREED, Side::White), mkEnd(GameEndKind::DrawAgreement, Side::White), "Draw", "agreed" }, // the F4 reason entry (was a substr remainder)
    };
    // the end-priority fixtures (Step 2 fix round): a status with
    // no game-over branch of its own standing while an end stands
    // (a failed load attempt after a finished game reaches exactly
    // this shape in real play) - the panel renders the END, not
    // the standing status; the failure remains the HUD status
    // line's news. The GO-S9 fallback (title T4 + the status's
    // complete own display text) survives only for a status
    // standing with NO end behind it, asserted second.
    char gfail[200] = "";
    for (int i = 0; i < 11 && !gfail[0]; i++) {
        gameStatus = fixtures[i].st; gameEnd = fixtures[i].end;
        string t, sb;
        GameOverParts(t, sb);
        if (vlang == 0 ? (t != fixtures[i].title || sb != fixtures[i].sub) : (t.empty() || sb.empty()))
            snprintf(gfail, sizeof(gfail), "fixture %d gave '%s' / '%s'", i, t.c_str(), sb.c_str());
    }
    if (!gfail[0]) {
        gameStatus = mkStatus(GS_PGN_MALFORMED, Side::White); gameEnd = mkEnd(GameEndKind::Checkmate, Side::White);
        string t, sb;
        GameOverParts(t, sb);
        if (vlang == 0 ? (t != "White wins" || sb != "by checkmate") : (t.empty() || sb.empty())) snprintf(gfail, sizeof(gfail), "the end-priority fixture gave '%s' / '%s'", t.c_str(), sb.c_str());
        else {
            gameStatus = mkStatus(GS_PGN_MALFORMED, Side::White); gameEnd = mkEnd(GameEndKind::NoEnd, Side::White);
            GameOverParts(t, sb);
            if (vlang == 0 ? (t != "Game over" || sb != GameStatusDisplayIn(gameStatus, gameEnd, 0)) : (t.empty() || sb != GameStatusDisplayIn(gameStatus, gameEnd, 1))) snprintf(gfail, sizeof(gfail), "the fallback fixture gave '%s'", t.c_str());
        }
    }
    gameStatus = savedStatus; gameEnd = savedEnd;
    // the two-line subtitle case is a property of the wrap, not
    // of any one status: a long synthetic subtitle must wrap to
    // exactly two lines and grow the panel (checked in the size
    // loop below via this string)
    const char* twoLineSub = "by mutual agreement after a very long and hard-fought endgame struggle with no progress and many attempts";
    // and the panel-growth case: a long synthetic subtitle (the
    // old fallback fixture's text, kept as a pure wrap input)
    const char* fallbackWrap = "Loaded 31 moves from PGN - The game ended in unusual circumstances after a long and complicated struggle across the whole board and neither side could find a way to break the balance despite many attempts";
    // 3B-scale fix2: hint fixtures stay LOGICAL, exactly as the
    // draw path hands them to DrawFittedCentered - FitTextSizeIn
    // and WrapTextLinesIn shape internally, so pre-shaping here
    // double-shaped the Arabic arm and validated a presentation
    // the game never draws.
    string hintStr = vlang == 1 ? string(UiStringIn(UIS_GO_HINT, 1)) : string("N: new game   -   arrows: review   -   P: save PGN");
    const char* hintText = hintStr.c_str();

    const int sizes[5][2] = {{700, 700}, {1280, 720}, {1536, 864}, {640, 480}, {640, 1000}}; // 3B-scale: floor + tall/narrow
    for (int si = 0; si < 5; si++) {
        int w = sizes[si][0], h = sizes[si][1];
        float s = UiLayoutScaleFor(w, h);
        char fail[220] = "";
        if (gfail[0]) snprintf(fail, sizeof(fail), "%s", gfail);

        // ---- game over at this size ----
        if (!fail[0]) {
            GameOverLayout G2 = ComputeGameOverLayout(w, h, 2);
            if (fabsf((G2.y1 - G2.y0) - 128 * s) > 0.6f) snprintf(fail, sizeof(fail), "base panel height %.1f, expected %.1f", G2.y1 - G2.y0, 128 * s);
            else { // 3B-scale fix: BOTH hint variants (ordinary +
                // online), horizontal fit AND vertical clearance:
                // a wrapped hint's plate top (DrawFittedCentered
                // geometry: baseline + pitch/2*(lines-1) + 10s)
                // must stay clear of the subtitle block (worst
                // two-line subtitle bottom baseline - descent)
                // and inside the panel.
                string hints[2] = { hintStr, string(UiStringIn(UIS_GO_HINT_ONLINE, vlang)) }; // logical, as drawn (fix2)
                for (int hi = 0; hi < 2 && !fail[0]; hi++) {
                    float hs = FitTextSizeIn(hints[hi], 12.0f, 11.0f, G2.innerW, 0, w, h, vlang);
                    int hlines = 1;
                    // mirror DrawFittedCentered: the fit decision
                    // measures the SHAPED string at the fitted size
                    if (UITextWidthAtSize(RowVisualIn(hints[hi], vlang).c_str(), hs, 0, w, h) > G2.innerW + 0.6f) {
                        vector<string> wl = WrapTextLinesIn(hints[hi], G2.innerW, 11.0f, 0, w, h, vlang);
                        hlines = (int)wl.size();
                        for (auto& ln : wl)
                            if (UITextWidthAtSize(ln.c_str(), 11.0f, 0, w, h) > G2.innerW + 0.6f)
                                snprintf(fail, sizeof(fail), "hint variant %d wider than panel inner width", hi);
                    }
                    // exact DrawFittedCentered plate geometry
                    // (fix2): baseline is hintBase, or 4s lower
                    // when wrapped (draw); pitch is 14s, so the
                    // plate extends pitch/2*(lines-1) both ways
                    // from the baseline, +10s top / -5s bottom.
                    float hintBaseline = G2.hintBase - (hlines > 1 ? 4.0f * s : 0.0f);
                    float hintTop = hintBaseline + 14.0f * s * 0.5f * (float)(hlines - 1) + 10.0f * s;
                    float hintBottom = hintBaseline - 14.0f * s * 0.5f * (float)(hlines - 1) - 5.0f * s;
                    float subBot = G2.subBase0 - G2.subPitch - 3.0f * s; // two-line subtitle descent
                    if (!fail[0] && hlines > 1 && hintTop > subBot - 2.0f * s)
                        snprintf(fail, sizeof(fail), "hint variant %d wrapped plate crowds subtitle (top %.1f subBot %.1f)", hi, hintTop, subBot);
                    if (!fail[0] && (hintTop > G2.y1 || hintBottom < G2.y0))
                        snprintf(fail, sizeof(fail), "hint variant %d escapes panel vertically (top %.1f bottom %.1f panel %.1f..%.1f)", hi, hintTop, hintBottom, G2.y0, G2.y1);
                }
                (void)hintText; }
            for (int i = 0; i < 11 && !fail[0]; i++) {
                vector<string> lines;
                int n = WrapSubtitleLines(fixtures[i].sub, w, h, lines);
                GameOverLayout G = ComputeGameOverLayout(w, h, n);
                if (G.x0 < 0 || G.x1 > w || G.y0 < 0 || G.y1 > h) snprintf(fail, sizeof(fail), "fixture %d panel escapes the window", i);
                else if (UITextWidthAtSize(fixtures[i].title, 28, 1, w, h) > G.innerW) snprintf(fail, sizeof(fail), "fixture %d title wider than the inner width", i);
                else if (i == 10) { // fixture 10's own subtitle is one line now; the two-line growth is proven on the synthetic wrap case
                    vector<string> tl; int tn = WrapSubtitleLines(twoLineSub, w, h, tl);
                    if (tn < 2) snprintf(fail, sizeof(fail), "the two-line wrap case wrapped to %d lines", tn); // growth case: >=2 lines, panel grows
                }
                else {
                    for (int li = 0; li < n && !fail[0]; li++)
                        if (UITextWidthAtSize(lines[li].c_str(), 14, 0, w, h) > G.innerW + 0.6f)
                            snprintf(fail, sizeof(fail), "fixture %d wrapped line wider than the inner width", i);
                    // the clearance is the layout's own
                    // arithmetic, measured - 36*s with one
                    // subtitle line, 19*s with two or more
                    // (growth adds exactly one pitch per extra
                    // line while the hint stays anchored).
                    // Against the text bounds (the 14px
                    // subtitle's descent ~3*s plus the 12px
                    // hint's ascent ~9*s, rounded up to 12*s)
                    // the 19*s case still leaves ~7*s clear.
                    float gap = (G.subBase0 - (n - 1) * G.subPitch) - G.hintBase;
                    float want = (n == 1) ? 36 * s : 19 * s;
                    if (!fail[0] && fabsf(gap - want) > 0.6f) snprintf(fail, sizeof(fail), "fixture %d subtitle/hint gap %.1f, expected %.1f", i, gap, want);
                    else if (!fail[0] && gap - 12 * s < 6 * s) snprintf(fail, sizeof(fail), "fixture %d subtitle text crowds the hint text", i);
                }
            }
            if (!fail[0]) { // the fallback grows the panel at this size too - and every one of its lines is measured, with the same clearance rule
                vector<string> lines;
                int n = WrapSubtitleLines(fallbackWrap, w, h, lines);
                GameOverLayout G = ComputeGameOverLayout(w, h, n);
                if (n < 3) snprintf(fail, sizeof(fail), "the fallback wrapped to %d lines at %dx%d, expected >= 3", n, w, h);
                else if (G.y1 - G.y0 <= G2.y1 - G2.y0) snprintf(fail, sizeof(fail), "the panel did not grow for the %d-line fallback", n);
                else if (G.y0 < 0 || G.y1 > h) snprintf(fail, sizeof(fail), "the grown panel escapes the window");
                else {
                    for (int li = 0; li < n && !fail[0]; li++)
                        if (UITextWidthAtSize(lines[li].c_str(), 14, 0, w, h) > G.innerW + 0.6f)
                            snprintf(fail, sizeof(fail), "fallback line %d wider than the inner width", li);
                    float gap = (G.subBase0 - (n - 1) * G.subPitch) - G.hintBase;
                    if (!fail[0] && fabsf(gap - 19 * s) > 0.6f) snprintf(fail, sizeof(fail), "fallback subtitle/hint gap %.1f, expected %.1f", gap, 19 * s);
                    else if (!fail[0] && gap - 12 * s < 6 * s) snprintf(fail, sizeof(fail), "fallback subtitle text crowds the hint text");
                }
            }
        }

        // ---- promotion at this size ----
        if (!fail[0]) {
            PromoLayout P = ComputePromoLayout(w, h);
            if (P.pitch < P.cell) snprintf(fail, sizeof(fail), "promo cells overlap (pitch %d < cell %d)", P.pitch, P.cell);
            else if (P.cellY != h - P.topY - P.cell) snprintf(fail, sizeof(fail), "promo GL/screen rect mismatch (cellY %d, topY %d)", P.cellY, P.topY);
            else if (P.backX0 > P.CellX(0) || P.backX1 < P.CellX(3) + P.cell || P.backY0 > P.cellY || P.backY1 < P.cellY + P.cell)
                snprintf(fail, sizeof(fail), "promo backdrop does not contain the cells");
            else if (P.backX0 < 0 || P.backX1 > w || P.backY0 < 0 || P.backY1 > h)
                snprintf(fail, sizeof(fail), "promo backdrop escapes the window");
            else if (abs(P.x0 - (w - (P.CellX(3) + P.cell))) > 1)
                snprintf(fail, sizeof(fail), "promo strip is not centred (margins %d / %d)", P.x0, w - (P.CellX(3) + P.cell));
            else if (PromoPieceCode(0) != QUEEN || PromoPieceCode(1) != ROOK || PromoPieceCode(2) != BISHOP || PromoPieceCode(3) != KNIGHT)
                snprintf(fail, sizeof(fail), "promo cell order is not Q/R/B/N");
            else if (PromoPieceForKey('q') != QUEEN || PromoPieceForKey('r') != ROOK || PromoPieceForKey('b') != BISHOP || PromoPieceForKey('n') != KNIGHT || PromoPieceForKey('x') != 0)
                snprintf(fail, sizeof(fail), "promo key mapping is not Q/R/B/N");
        }

        // ---- controls at this size ----
        if (!fail[0]) {
            ControlsLayout C = ComputeControlsLayout(w, h);
            if (fabsf(C.pitch - 27 * s) > 0.6f) snprintf(fail, sizeof(fail), "controls pitch %.1f, expected %.1f", C.pitch, 27 * s);
            for (int c = 0; c < 2 && !fail[0]; c++) {
                const ControlsRow* rows = ControlsColumnRows(c);
                int n = ControlsColumnCount(c);
                float maxKey = 0, maxAct = 0;
                for (int i = 0; i < n; i++) {
                    float kw = UITextWidthAtSize(rows[i].key, 13, 1, w, h);
                    float avail = (c == 0 ? C.keyX[1] - 12 * s : w / 2.0f + 348 * s - 14 * s) - C.actX[c];
                    float fs = FitTextSizeIn(UiStringIn(rows[i].act, vlang), 13, 11.0f, avail, 0, w, h, vlang);
                    float aw = 0;
                    for (auto& ln : WrapTextLinesIn(UiStringIn(rows[i].act, vlang), avail, fs, 0, w, h, vlang))
                        aw = fmaxf(aw, UITextWidthAtSize(ln.c_str(), fs, 0, w, h));
                    if (kw > maxKey) maxKey = kw;
                    if (aw > maxAct) maxAct = aw;
                }
                if (C.keyX[c] + maxKey > C.actX[c] - 8 * s) snprintf(fail, sizeof(fail), "controls column %d keys crowd their actions", c);
                else if (c == 0 && C.actX[0] + maxAct > C.keyX[1] - 12 * s) snprintf(fail, sizeof(fail), "controls columns collide (left actions reach %.0f, right keys start %.0f)", C.actX[0] + maxAct, C.keyX[1]);
                else if (c == 1 && C.actX[1] + maxAct > w - 8 * s) snprintf(fail, sizeof(fail), "controls right column runs off the window");
            }
            if (!fail[0] && C.keyX[0] < 8 * s) snprintf(fail, sizeof(fail), "controls left column starts off the window");
            if (!fail[0] && C.titleBase + 21 * s > h) snprintf(fail, sizeof(fail), "controls title escapes the top");
            if (!fail[0] && C.titleBase - C.rowY0 < 40 * s) snprintf(fail, sizeof(fail), "controls title crowds the first row");
            if (!fail[0]) {
                float lastRow = C.rowY0 - (CONTROLS_MAX_ROWS - 1) * C.pitch; // the taller column's last row
                if (lastRow < C.footBase + 24 * s) snprintf(fail, sizeof(fail), "controls last row crowds the footer");
            }
            if (!fail[0]) { // the footer's own edges - width and bottom text bounds
                if (UITextWidthAtSize("Esc or click to go back", 12, 0, w, h) > w - 16 * s) snprintf(fail, sizeof(fail), "controls footer is wider than the window");
                else if (C.footBase - 4 * s < 0) snprintf(fail, sizeof(fail), "controls footer text escapes the bottom"); // the 12px descent is ~3*s, rounded up
            }
            if (!fail[0] && w == 700 && h == 700 && C.pitch < 24 * s) snprintf(fail, sizeof(fail), "controls pitch %.1f is below the comfortable floor at 700x700", C.pitch);
        }

        printf("[phase4-layout] %dx%d %s%s\n", w, h, fail[0] ? "FAIL: " : "OK", fail);
        fflush(stdout);
    }
#endif // STAUNTON_VALIDATE_PHASE4
}

// One impact meter - a label over five blocks, filled per
// level, in the menu's gold. note (when given) sits beside the
// blocks. The text is UIText and all geometry comes from the
// layout.
static void DrawMeter(const SettingsLayout& L, float cx, const string& labelIn, int level, const string& noteIn, bool isCost = false) {
    float s = L.s;
    // Step 2: level words from the table; label, level and note
    // are measured and drawn in their shaped forms under Arabic
    // (RowVisual is the identity in English).
    static const UiStrId lvlIds[6] = { UIS_MLV_NONE, UIS_MLV_MINIMAL, UIS_MLV_LOW, UIS_MLV_MEDIUM, UIS_MLV_HIGH, UIS_MLV_HEAVY };
    int li = level < 0 ? 0 : level > 5 ? 5 : level;
    string label = RowVisual(labelIn);
    string lvlText = RowVisual(UiString(lvlIds[li]));
    string note = RowVisual(noteIn);
    float labelW = UITextWidth(label.c_str(), 11, 1);
    float lw = UITextWidth(lvlText.c_str(), 11, 1);
    float blocksW = 4 * L.meterBlockPitch + L.meterBlockW;
    float rowW = labelW + 14 * s + lw;
    if (blocksW > rowW) rowW = blocksW;
    float x0 = cx - rowW * 0.5f;
    UITextDraw(x0, L.meterLabelBase, 11, 1, 0.68f, 0.70f, 0.64f, 1.0f, label.c_str());
    float tr = 0.88f, tg = 0.72f, tb = 0.38f;
    if (isCost) {
        if (li <= 1) { tr = 0.42f; tg = 0.82f; tb = 0.54f; }
        else if (li <= 3) { tr = 0.92f; tg = 0.70f; tb = 0.32f; }
        else { tr = 0.92f; tg = 0.40f; tb = 0.34f; }
    }
    UITextDraw(x0 + rowW - lw, L.meterLabelBase, 11, 1, tr, tg, tb, 1.0f, lvlText.c_str());
    for (int b = 0; b < 5; b++) {
        float bx = x0 + b * L.meterBlockPitch;
        if (b < level) UIRoundRectFill(bx, L.meterBlockY, bx + L.meterBlockW, L.meterBlockY + L.meterBlockH, 3.0f * s, tr, tg, tb, 0.95f);
        else UIRoundRectFill(bx, L.meterBlockY, bx + L.meterBlockW, L.meterBlockY + L.meterBlockH, 3.0f * s, 0.28f, 0.30f, 0.28f, 0.55f);
    }
    if (!note.empty()) {
        float nw = UITextWidth(note.c_str(), 11, 0);
        float px0 = x0 + blocksW + 10 * s, px1 = px0 + nw + 12 * s;
        float py0 = L.meterBlockY - 3 * s, py1 = L.meterBlockY + L.meterBlockH + 3 * s;
        UIRoundRectFill(px0, py0, px1, py1, 4.0f * s, 0.16f, 0.17f, 0.16f, 0.85f);
        UIRoundRectBorder(px0, py0, px1, py1, 4.0f * s, 0.90f, 0.86f, 0.75f, 0.16f);
        UITextDraw(px0 + 6 * s, L.meterBlockY - 0.5f * s, 11, 0, 0.74f, 0.76f, 0.70f, 1.0f, note.c_str());
    }
}

void GraphicsBack() {
    CentreArmReset();
    if (PawnGuideLockedLeave(UI_GRAPHICS)) return; // v1.98.5: the cut-off lock - leaving while he explains does not work; he finishes first
    ui = (graphicsReturn == 1) ? UI_GAME : UI_MENU;
    glutPostRedisplay();
}

void GraphicsAdjust(int dir) {
    if (graphicsSel == 18) {
        // Separation §4.2: the guide row is not a value - its
        // arrows flip the presented Resume/End choice through
        // pawn.cpp's row API, with the arrow-pop bookkeeping the
        // value rows get, and it never enters the value path
        // below: no settings mutation, no save, no observer notes
        if (PawnGraphicsRowAdjustable()) {
            arrowPopRow = graphicsSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
            PawnGraphicsRowAdjust(dir);
        }
        glutPostRedisplay();
        return;
    }
    int qualityBefore = settings.quality; // the guide's observer (below) judges the completed adjustment by value: a preset change counts when it moves quality
    bool richBefore = settings.rich; // Stage 3's Rich reaction reads the same before/after pair at the same call site
    // Wave 2 (§9.4): the forestall's whole-settings snapshot -
    // the complete pre-adjustment state (every settings field,
    // the autopreset/rectier pair included, plus the session
    // map-size override state, which lives outside the struct).
    // Taken before any mutation; restored WHOLE if the guide's
    // unified commit fails, so a refused forestall leaves the
    // game exactly as the adjustment found it.
    Settings settingsBeforeAll = settings;
    bool overrideBefore = MapSizeOverrideActive();
    int overrideFileBefore = MapSizeOverrideFileValue();
    bool sceneOvBefore=SceneOverrideActive(); int sceneFileBefore=SceneOverrideFileValue();
    bool richOvBefore=RichOverrideActive(); bool richFileBefore=RichOverrideFileValue();
    int qualityOwedBefore=-2; // set only when explicit quality change supersedes owed
    // Stage 3's fiddle fingerprint: every bundled value field
    // EXCEPT the resolution pair - resolution counts only through
    // its confirmation transaction's commit note (main.cpp), so
    // an unconfirmed or rolled-back change never reaches the
    // counter from here. A preset step moves several fields and
    // still counts ONCE: the fingerprint differs, or it does not.
    int fpA[PRESET_FIELDS]; PresetFields(fpA);
    int fpShadows = settings.shadows, fpSceneSh = settings.sceneshadow, fpMap = settings.mapsize;
    bool fpAnim = settings.anim, fpPerf = settings.perf, fpFull = settings.fullscreen, fpCine = settings.cine;
    int fpCull = settings.culltight, fpFps = settings.fpscap, fpPost = settings.post, fpMsaa = settings.hdrmsaa;
    int fpFxaa = settings.fxaa, fpAniso = settings.aniso, fpBoard = settings.boarddetail, fpTier = settings.rectier;
    arrowPopRow = graphicsSel; arrowPopDir = dir; arrowPopStartMs = glutGet(GLUT_ELAPSED_TIME);
    int presetBefore[PRESET_FIELDS]; PresetFields(presetBefore); // for the Recommended clear below - compared after the switch
    switch (graphicsSel) {
        case 0: { // five states - the four tiers plus Recommended (state 4); from Custom, Right enters at Low and Left at Recommended
            int s = IsRecommended() ? PRESET_RECOMMENDED_STATE : CurrentPreset();
            int ns = (s < 0) ? (dir > 0 ? 0 : PRESET_RECOMMENDED_STATE)
                             : (s + dir + PRESET_STATES) % PRESET_STATES;
            if (ns == PRESET_RECOMMENDED_STATE) { settings.autopreset = 1; settings.rectier = RecommendTier(); ApplyPreset(settings.rectier); }
            else { settings.autopreset = 0; ApplyPreset(ns); }
            break; }
        case 1: settings.shadows = (settings.shadows + dir + 3) % 3; break;
        case 2: if (dir != 0) settings.sceneshadow = settings.sceneshadow ? 0 : 1; break;
        case 3: settings.quality = (settings.quality + dir + 3) % 3; break;
        case 4: settings.mapsize = PRESET_MAPSIZE[(MapSizeIdx() + dir + PRESET_MAP_SIZES) % PRESET_MAP_SIZES]; MapSizeOverrideClear(); break; // the cycle covers all four sizes; an explicit row change ends any session override
        case 5: if (dir != 0) settings.anim = !settings.anim; break;
        case 6: if (dir != 0) settings.perf = !settings.perf; break;
        case 7: if (dir != 0) ToggleFullscreen(); break;
        case 8: { // cycle the ladder (Native first, then ascending); main.cpp's ResApplyChoice owns what applying means per mode - this row never saves a pending value itself (see the save guard at the end of this function)
            int idx = 0;
            for (int i = 1; i < RES_LADDER_COUNT; i++) if (RES_LADDER[i][0] == settings.resw && RES_LADDER[i][1] == settings.resh) idx = i;
            int ni = (idx + dir + RES_LADDER_COUNT) % RES_LADDER_COUNT;
            ResApplyChoice(RES_LADDER[ni][0], RES_LADDER[ni][1]);
            break; }
        case 9: if (dir != 0) { settings.cine = !settings.cine; ApplyCinematic(); } break;
        case 10: if (dir != 0) settings.rich = !settings.rich; break;
        case 11: if (dir != 0) settings.culltight = settings.culltight ? 0 : 1; break;
        case 12: settings.fpscap = (settings.fpscap + dir + 3) % 3; break;
        case 13: if (dir != 0) settings.post = settings.post ? 0 : 1; break;
        case 14: { static const int mv[3] = {0, 2, 4}; int mi = settings.hdrmsaa >= 4 ? 2 : settings.hdrmsaa == 2 ? 1 : 0; settings.hdrmsaa = mv[(mi + dir + 3) % 3]; break; }
        case 15: if (dir != 0) settings.fxaa = settings.fxaa ? 0 : 1; break;
        case 16: { static const int av[4] = {1, 2, 4, 8}; int ai = settings.aniso >= 8 ? 3 : settings.aniso >= 4 ? 2 : settings.aniso >= 2 ? 1 : 0; if (dir != 0) { settings.aniso = av[(ai + dir + 4) % 4]; AnisoApplyAll(); } break; } // re-applies live through the texture registry
        case 17: if (dir != 0) settings.boarddetail = settings.boarddetail ? 0 : 1; break; // read live by the board block every frame - no apply step needed
    }
    // Leaving Recommended is a consequence of CHANGING a bundled
    // value, not of touching its row - a no-op adjust (a toggle
    // pressed with dir 0, a cycle that lands where it started)
    // leaves the state alone. The preset row manages autopreset
    // itself and is excluded; non-bundled rows (renderer,
    // culltight, frame cap, the display and gameplay rows) never
    // reach this check because their fields are not in the bundle
    // signature.
    if (graphicsSel != 0 && settings.autopreset) {
        int presetAfter[PRESET_FIELDS]; PresetFields(presetAfter);
        for (int k = 0; k < PRESET_FIELDS; k++) if (presetAfter[k] != presetBefore[k]) { settings.autopreset = 0; break; }
    }
    // Wave 2 (§9.4): the forestall join. When stop 7 is pending,
    // its disposition Eligible, the accident not yet performed,
    // and THIS adjustment moves quality, the guide's stop
    // completes on the change - and the change and the guide's
    // outcome commit in ONE checked save (pawn.cpp's
    // PawnGuideForestallCommit), never independently of each
    // other. The consult runs here, after the mutation (so the
    // quality move is a fact) and before any save; it also
    // performs the legacy disposition initialization from
    // qualityBefore where the record lacks one.
    if (settings.rich != richBefore) RichOverrideClear(); // explicit renderer choice only
    if (settings.quality != qualityBefore) qualityOwedBefore=PawnQualityOwedClearForExplicitChoice(); // D3 supersede, same save below
    int anisoAfterMutation = settings.aniso;
    bool forestall = settings.quality != qualityBefore && PawnGuideStop7Case(qualityBefore) == 1;
    if (forestall) {
        if (!PawnGuideForestallCommit()) {
            // the unified save failed: the adjustment is refused
            // WHOLE - the complete pre-adjustment settings state
            // is restored (memory AND file hold the old quality:
            // the plain save below never ran), the override state
            // returns to its pre-adjustment shape, the aniso side
            // effect is re-applied from the restored value, and
            // no observer note fires for a change that did not
            // land (§W7(h)/(l)).
            settings = settingsBeforeAll;
            MapSizeOverrideRestore(overrideBefore, overrideFileBefore);
            SceneRichOverrideRestore(sceneOvBefore,sceneFileBefore,richOvBefore,richFileBefore);
            if (qualityOwedBefore!=-2) PawnQualityOwedRestore(qualityOwedBefore);
            { PawnPostPayload pp; pp.choice=PCHOICE_SETTINGS; PawnStatusPost(POST_CHOICE_SAVE_FAILED,pp); }
            if (anisoAfterMutation != settings.aniso) AnisoApplyAll();
            return;
        }
        // committed: the unified save IS this adjustment's save;
        // the notes below proceed in their ordinary order (the
        // guide's own branches in them are inert - the stop has
        // already advanced)
    } else if (!(graphicsSel == 8 && (ResConfirmActive() || settings.fullscreen == 0))) {
        // Fix D3/D4: plain save failure leaves explicit quality AND
        // cleared debt live for session (value stands); disk retains
        // old transaction, restart recovers it. Restoring owed here
        // would let G1 overwrite the player's explicit selection.
        SaveSettingsOrStatus();
    }
    // (the guard on the plain save is the standing one: while a
    // fullscreen resolution confirmation is pending, this
    // function's unconditional save must not run for the
    // Resolution row - the transaction commits through its own
    // checked save on Enter, and only then. The pending values
    // never enter settings early, so any OTHER row's save remains
    // safe.)
    EnsureTiersForSettings();
    PawnNoteGraphicsAdjusted(PAWN_SRC_PLAYER, qualityBefore, settings.quality); // after the save and the tier pass: a completed player adjustment only; quality-neutral rows reach it with equal values and the observer ignores them
    PawnNoteGraphicsRich(PAWN_SRC_PLAYER, richBefore, settings.rich); // Stage 3's Rich reaction, from the same call site
    {   // Stage 3's fiddle count for this page: the fingerprint
        // moved (the preset bundle's fields included, via fpA)
        int fpB[PRESET_FIELDS]; PresetFields(fpB);
        bool moved = settings.shadows != fpShadows || settings.sceneshadow != fpSceneSh || settings.mapsize != fpMap
            || settings.anim != fpAnim || settings.perf != fpPerf || settings.fullscreen != fpFull || settings.cine != fpCine
            || settings.rich != richBefore || settings.culltight != fpCull || settings.fpscap != fpFps || settings.post != fpPost
            || settings.hdrmsaa != fpMsaa || settings.fxaa != fpFxaa || settings.aniso != fpAniso || settings.boarddetail != fpBoard
            || settings.rectier != fpTier;
        for (int k = 0; k < PRESET_FIELDS && !moved; k++) if (fpB[k] != fpA[k]) moved = true;
        if (moved) { PawnNoteFamilyAdjusted(); PawnNoteGuideChanged(UI_GRAPHICS, graphicsSel); } // §5.1: the guide's change note shadows the fiddle note at exactly its call sites
    }
    glutPostRedisplay();
}

void GraphicsActivate() {
    CentreArmReset();
    if (graphicsSel == 18) { PawnGraphicsRowActivate(); glutPostRedisplay(); } // the guide row: Start / Resume / End guide / Replay (each state-gated inside pawn.cpp)
    else if (graphicsSel == GRAPHICS_ROWS - 1) GraphicsBack();
    else GraphicsAdjust(1);
}

void SettingsActivate() {
    CentreArmReset();
    if (settingsSel == SETTINGS_ROWS - 1) SettingsBack();
    else if (settingsSel == 8) PawnSettingsRowActivate(8); // Reset: the momentary action (quick confirmation inside)
    else if (settingsSel == 7) { if (PawnSettingsRowAdjustable(7)) PawnSettingsRowAdjust(7, 1); glutPostRedisplay(); }
    else if (settingsSel == 9) PawnSettingsRowActivate(9); // the tour row: Start / Resume / End tour / Replay (each state-gated inside pawn.cpp)
    else if (settingsSel == 10) PawnSettingsRowActivate(10); // the guide row: Start / Resume / End guide / Replay (each state-gated inside pawn.cpp)
    else if (settingsSel == 6) { if (PawnSettingsRowAdjustable(6)) PawnSettingsRowAdjust(6, 1); glutPostRedisplay(); } // the language row: Enter toggles, like the Guider toggle
    else SettingsAdjust(1);
}

// The Settings guide's semantic targets (Phase 3): chapters
// name concepts, never raw rows, and this translation - living
// beside the row labels it mirrors - is the only place that
// knows which row a concept is. A future row expansion then
// retargets a chapter only by editing this one table. The
// multi-row groups are the brief's pinned ones: a group fires
// on the first focus of ANY of its rows.
// Wave 2 (§5.3.1/§6.2): the walk no longer consults this map for
// its marker or its completion judging (both read the stop
// table's (page, row) directly, by row equality). What remains
// here serves the Stage 3 focus reactions: the off-switch
// reaction still rides the primary map (Settings row 7 ->
// PGT_GUIDE_OFFSWITCH) and the Reset reaction the secondary map
// below. The his-rows case (Settings 7/8) and the screen case
// (Graphics 7/8 - the cut fullscreen chapter, §6.2) are REMOVED:
// those rows now map PGT_NONE, and with no consumer left in the
// tree, PGT_GUIDE_HIS_ROWS and PGT_GRAPHICS_SCREEN themselves
// are gone (§12 seam 9's sweep).
int PawnTargetForRow(int page, int row) {
    if (page == UI_SETTINGS) {
        switch (row) {
            case 0: case 1: return PGT_SETTINGS_MUSIC;    // Music volume, Effects volume
            case 2: case 3: case 4: return PGT_SETTINGS_CAMERA; // Camera speed, Scene, Board theme
            case 5: return PGT_SETTINGS_UIANIM;           // UI animations
            case 7: return PGT_GUIDE_OFFSWITCH;           // the Guider On/Off row itself
        }
        return PGT_NONE;
    }
    if (page == UI_GRAPHICS) {
        switch (row) {
            case 0: return PGT_GRAPHICS_PRESET;           // Preset
            case 3: return PGT_GRAPHICS_QUALITY;          // Scene detail
            case 10: return PGT_GRAPHICS_RENDERER;        // Renderer (the two Looks)
            case 1: case 2: return PGT_GRAPHICS_SHADOWS;  // Piece shadows, Scene shadows
        }
        return PGT_NONE;
    }
    return PGT_NONE;
}

// A row's SECOND semantic target (Stage 3): only the Settings
// Reset row has one, carrying the Reset focus reaction's target
// alongside its (now PGT_NONE) primary.
int PawnTarget2ForRow(int page, int row) {
    if (page == UI_SETTINGS && row == 8) return PGT_GUIDE_RESET;
    return PGT_NONE;
}

// Settings/Graphics geometry comes from ComputeSettingsLayout
// above - including the pitch (bounded 20-30 reference px for
// Graphics, capped 34 for Settings) and the non-overlapping hit
// bands PageRowAt tests.

void BeginOverlay() {
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    gluOrtho2D(0, winW, 0, winH);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    glDisable(GL_LIGHTING);
    glDisable(GL_DEPTH_TEST);
}

void EndOverlay() {
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_LIGHTING);
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
}

void Veil(float a) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.04f, 0.05f, 0.04f, OpA(a));
    glBegin(GL_QUADS);
        glVertex2f(0, 0); glVertex2f((float)winW, 0); glVertex2f((float)winW, (float)winH); glVertex2f(0, (float)winH);
    glEnd();
    glDisable(GL_BLEND);
}

void RowBar(float cx, float baselineY) {
    UIRoundWash(cx - 185, baselineY - 8.5f, cx + 185, baselineY + 20.5f, 6.0f, 1.0f);
}

void StrokeTextCentered(float cx, float y, const char* s, float scale, float r, float g, float b, float width) {
    float w = 0;
    for (const char* p = s; *p; p++) w += (float)glutStrokeWidth(GLUT_STROKE_ROMAN, *p);
    w *= scale;
    glColor3f(r, g, b);
    glLineWidth(width);
    glPushMatrix();
    glTranslatef(cx - w / 2, y, 0);
    glScalef(scale, scale, 1);
    for (const char* p = s; *p; p++) glutStrokeCharacter(GLUT_STROKE_ROMAN, *p);
    glPopMatrix();
    glLineWidth(1);
}

// Split label/value rows are drawn by DrawPageRow above, with
// the layout's fixed arrow centres.

// ---------------- the menu on the UIText backend ----------------
// The menu has its OWN row renderer and arrow metrics on the
// UIText API. Draw and hit-testing must agree, so the mouse
// handler's menu branch uses MenuArrowCentres too.
// This one constant feeds the draw path AND the hit-test metrics.
static const float MENU_TEXT_SIZE = 19.0f;

static void MenuArrowCentres(float cx, const string& label, float& leftCx, float& rightCx) {
    float wLabel = UITextWidth(RowVisual(label).c_str(), MENU_TEXT_SIZE, 0);
    float wL = UITextWidth("<", MENU_TEXT_SIZE, 0), wR = UITextWidth(">", MENU_TEXT_SIZE, 0);
    float gap = UITextWidth("  ", MENU_TEXT_SIZE, 0);
    float x0 = cx - (wL + gap + wLabel + gap + wR) / 2;
    leftCx = x0 + wL / 2;
    rightCx = x0 + wL + gap + wLabel + gap + wR / 2;
}

// ---------------- the menu shell ----------------
// One panel, one layout. ComputeShellLayout is a pure function
// of (winW, winH, kind); the draw code and every hit-test
// consume only its rects, so the two cannot drift. All geometry
// is specified at the 700 px reference height and scaled by
// s = UiLayoutScale(), exactly like the text module. Kinds: 0 = menu
// Main page, 1 = menu New Game page, 2 = pause, 3 = menu Online
// page (Batch 4A, H7/D4: Online no longer borrows New Game's
// kind - same geometry numbers, its own row contract).
struct ShellLayout {
    int kind = 0;
    float s = 1;
    float px0 = 0, py0 = 0, px1 = 0, py1 = 0, top = 0;
    float titleBase = 0, subBase = 0;
    float cardX[2] = { 0, 0 }, cardTop = 0, cardBot = 0;
    // Capacity derives from every page the shell serves
    // (Batch 4A, H7): a page growing past the old bare [8]
    // grows this storage with it, never writes past it.
    static constexpr int ROW_CAPACITY =
        MAIN_STOPS > NEWGAME_STOPS ? (MAIN_STOPS > PAUSE_ROWS ?
            (MAIN_STOPS > ONLINE_MAX_ROWS ? MAIN_STOPS : ONLINE_MAX_ROWS) :
            (PAUSE_ROWS > ONLINE_MAX_ROWS ? PAUSE_ROWS : ONLINE_MAX_ROWS)) :
        (NEWGAME_STOPS > PAUSE_ROWS ?
            (NEWGAME_STOPS > ONLINE_MAX_ROWS ? NEWGAME_STOPS : ONLINE_MAX_ROWS) :
            (PAUSE_ROWS > ONLINE_MAX_ROWS ? PAUSE_ROWS : ONLINE_MAX_ROWS));
    float rowBase[ROW_CAPACITY] = { 0 };
    int stops = 0;
    float hintBase = 0, verBase = 0;
    // (kind 0): the music control at the screen's bottom-left
    float musX0 = 0, musX1 = 0, musCapBase = 0, musNameBase = 0;
    float musLeftCx = 0, musRightCx = 0, musTop = 0, musBot = 0;
    float musNameL = 0, musNameR = 0; // the longest track name's drawn span (validator + draw share it)
    float musRX0 = 0, musRX1 = 0; // the bottom-right fallback's span (validated, not drawn)
};

static ShellLayout ComputeShellLayout(int w, int h, int kind) {
    ShellLayout L;
    L.kind = kind;
    L.s = UiLayoutScaleFor(w, h);
    float cx = w / 2.0f, cy = h / 2.0f, s = L.s;
    L.px0 = cx - 230 * s; L.px1 = cx + 230 * s;
    L.py0 = cy - 250 * s; L.py1 = cy + 250 * s;
    L.top = L.py1;
    L.titleBase = L.top - 62 * s;
    L.subBase = L.top - 88 * s;
    L.cardX[0] = L.px0 + 28 * s;
    L.cardX[1] = L.cardX[0] + (196 + 12) * s;
    L.cardTop = L.top - 112 * s;
    L.cardBot = L.cardTop - 76 * s;
    L.hintBase = L.py0 + 38 * s;
    L.verBase = L.py0 + 18 * s;
    if (kind == 0) {
        L.stops = MAIN_STOPS;
        // Rows start at 224 (was 240): the Online row pushed
        // Quit onto the footer hint's baseline - the owner's
        // screenshot. With the footer 6s lower, Quit clears
        // the hint by 22s and the first row tile still clears
        // the cards by 10.5s (the validator holds both).
        for (int stop = 1; stop < MAIN_STOPS; stop++) L.rowBase[stop] = L.top - (224 + (stop - 1) * 36) * s;
        // the music control lives at the screen's bottom-left,
        // BELOW the panel - the panel's own footer band is fully
        // occupied (Quit tile, hint/status at py0 + 38s, version
        // at py0 + 18s, all measured in ValidateShellLayout), so
        // the control takes the empty
        // strip under the panel, in the rhythm of the footer's
        // own baselines. Its width is set by the LONGEST stepper
        // line ("< name >"), measured with the live text backend
        // for every track name; the caption line
        // ("MUSIC (MUTED) - n / 5") is measured against that
        // width in the validator.
        L.musX0 = 28 * s;
        L.musCapBase = 24 * s;
        L.musNameBase = 56 * s; // raised 10s: the card grows upward so the arrow buttons clear the AUTO pill on the caption row
        L.musBot = L.musCapBase - 10 * s;
        L.musTop = L.musNameBase + 19 * s;
        float wArrow = UITextWidth("<", 13, 0);
        float wName = 0;
        for (int i = 0; i < MusicTrackCount(); i++) {
            float wn = UITextWidth(MusicTrackName(i), 13, 1); // measured as drawn (bold) so the reserved span is the drawn span
            if (wn > wName) wName = wn;
        }
        // the rect carries a 26s margin inside each end, so the
        // arrows' hit zones (MusHitTol, measured by the
        // validator) sit inside the control, never on its edge;
        // the name sits 16s clear of each arrow glyph, which
        // keeps the 14s hit zones off the name's characters
        // (at a 10s gap the zones reached ~6s into the name).
        // The position indicator rides the caption line, not the
        // stepper line.
        L.musLeftCx = L.musX0 + 26 * s;
        L.musNameL = L.musLeftCx + wArrow / 2 + 16 * s;
        L.musNameR = L.musNameL + wName;
        L.musRightCx = L.musNameR + 16 * s + wArrow / 2;
        L.musX1 = L.musRightCx + 26 * s;
        // fix round: caption + AUTO pill (both languages/forms)
        // set a floor on the control width too - the stepper
        // alone was narrower than the Arabic caption row
        for (int lg = 0; lg < 2; lg++) for (int form = 0; form < 2; form++) {
            char cb[160]; snprintf(cb, sizeof(cb), UiStringIn(form ? UIS_FMT_TRACK : UIS_FMT_MUTED, lg), MusicTrackCount(), MusicTrackCount());
            float pillW = UITextWidth(RowVisualIn(UiStringIn(UIS_MUSIC_AUTO_ON, lg), lg).c_str(), 10, 0);
            float pillOffW = UITextWidth(RowVisualIn(UiStringIn(UIS_MUSIC_AUTO_OFF, lg), lg).c_str(), 10, 0);
            if (pillOffW > pillW) pillW = pillOffW;
            float need = L.musX0 + 15.0f * s + UITextWidth(RowVisualIn(cb, lg).c_str(), 11, 0) + 8.0f * s + pillW + 12.0f * s;
            if (need > L.musX1) L.musX1 = need;
        }
        L.musRX1 = w - 28 * s; // the bottom-right fallback: same width, mirrored
        L.musRX0 = L.musRX1 - (L.musX1 - L.musX0);
    } else if (kind == 1) {
        L.stops = NEWGAME_STOPS;
        for (int stop = 0; stop < NEWGAME_STOPS; stop++) L.rowBase[stop] = L.top - (168 + stop * 36) * s;
    } else if (kind == 3) {
        // Online: New Game's geometry, Online's own row count.
        // Defensive clamp (D4): production never writes past
        // capacity; ValidateShellLayout FAILs loudly if the
        // row list ever exceeds it, and the excess rows are
        // neither drawn nor hittable - never silently shown.
        int rows = (int)OnlineRows().size();
        L.stops = rows < ShellLayout::ROW_CAPACITY ? rows : ShellLayout::ROW_CAPACITY;
        for (int stop = 0; stop < L.stops; stop++) L.rowBase[stop] = L.top - (168 + stop * 36) * s;
    } else {
        L.stops = PAUSE_ROWS;
        for (int i = 0; i < PAUSE_ROWS; i++) L.rowBase[i] = L.top - (168 + i * 36) * s;
    }
    return L;
}

// The shell kind for the current menu page - one mapping,
// consumed by draw, click and hover alike (Batch 4A, D4).
static int MenuShellKind() {
    return menuPage == MenuPage::Main ? 0 :
           menuPage == MenuPage::Online ? 3 : 1;
}

// A stop's hit region: the full pitch tile around its baseline
// ([base-13s, base+23s) - adjacent tiles touch but never
// overlap), the panel's inner width across. The Main page's
// stop 0 is the Look group, tested through the cards instead.
static int ShellStopAt(const ShellLayout& L, float mx, float gy) {
    if (mx < L.px0 + 28 * L.s || mx > L.px1 - 28 * L.s) return -1;
    int stops = L.stops < ShellLayout::ROW_CAPACITY ? L.stops : ShellLayout::ROW_CAPACITY;
    for (int stop = 0; stop < stops; stop++) {
        if (L.kind == 0 && stop == 0) continue;
        float c = L.rowBase[stop] + 6.0f * L.s; // centred on the visual text midpoint
        if (gy >= c - 18 * L.s && gy < c + 18 * L.s) return stop;
    }
    return -1;
}

// Batch 3B-interaction (C5): ONE shared hit test for hover and
// click. The shell layout always carries 8 tiles, but the
// Online page may show as few as 3 rows - tiles past the row
// list and information rows hit nothing, for hover exactly as
// for click (hover previously clamped nothing and could park
// the selection past the rows with Enter dead).
static int MenuStopAt(const ShellLayout& L, float mx, float gy) {
    int stop = ShellStopAt(L, mx, gy);
    if (stop < 0) return -1;
    if (menuPage == MenuPage::Online) OnlineSyncSelection();
    return MenuStopActionable(stop) ? stop : -1;
}
static int PauseStopAt(const ShellLayout& L, float mx, float gy) {
    PauseSyncSelection();
    int stop = ShellStopAt(L, mx, gy);
    return (stop >= 0 && PauseRowActionable(stop)) ? stop : -1;
}

// Main page only: 0/1 = a card, -2 = the gap between them
// (focus-only), -1 = outside the card group.
static int ShellCardAt(const ShellLayout& L, float mx, float gy) {
    if (gy < L.cardBot || gy > L.cardTop) return -1;
    if (mx >= L.cardX[0] && mx < L.cardX[0] + 196 * L.s) return 0;
    if (mx >= L.cardX[1] && mx < L.cardX[1] + 196 * L.s) return 1;
    if (mx > L.cardX[0] && mx < L.cardX[1] + 196 * L.s) return -2;
    return -1;
}

// The layout probe: runs once per (kind, window size) from the
// draw path and reports on stdout like the [ui-text] boot
// lines. Asserts the geometry contract - everything on-panel,
// row tiles non-overlapping, arrow click zones inside their row
// and mutually exclusive, and every card string within the
// cards' 172 px usable width, measured with the live text
// backend.
// The music arrows' hit-zone half-width, shared by the hit test
// and the layout validator so the two can never drift apart.
// 14s against the layout's 16s name gap (plus half the arrow
// glyph) keeps a click on the name's first or last character
// from stepping the track.
static float MusHitTol(float s) { return 14 * s; }


// Batch 3A online-content validator: worst-case statuses both
// languages, maximum accepted peer name (24 scalars incl. Arabic
// and 4-byte UTF-8), full connect code and IP - all must present
// completely inside the wash span at the three sizes.
static void ValidateOnlineContent() {
    static int seenLang = -1, seenW = 0, seenH = 0; static float seenScale = -1;
    int lang = UiCommittedLang(); float sc = UiLayoutScale();
    if (seenLang == lang && seenW == winW && seenH == winH && seenScale == sc) return;
    seenLang = lang; seenW = winW; seenH = winH; seenScale = sc;
    const UiStrId statuses[] = { UIS_ON_UPNP_FAIL, UIS_ON_ADDR_MISMATCH, UIS_ON_LEGACY,
        UIS_ON_MANUAL_FWD, UIS_ON_CGNAT, UIS_ON_CONNECT_FAILED, UIS_ON_AUTH_FAILED,
        UIS_ON_DESYNC, UIS_ON_PEER_GONE, UIS_ON_RECONNECT_FIRST, UIS_ON_BAD_CODE,
        UIS_ON_HOST_ENDED, UIS_ON_FWD_LOST, UIS_ON_LOCKED, UIS_ON_REJECTED };
    const int sizes[5][2] = {{700,700},{1280,720},{1536,864},{640,480},{640,1000}}; // 3B-scale
    for (int si = 0; si < 5; si++) {
        int w = sizes[si][0], h = sizes[si][1]; float s = UiLayoutScaleFor(w, h);
        float washW = 404.0f * s;
        char fail[200] = "";
        for (int lg = 0; lg < 2 && !fail[0]; lg++) {
            for (UiStrId id : statuses) {
                string logical = UiStringIn(id, lg);
                float size = FitTextSizeIn(logical, 19, 13, washW, 0, w, h, lg);
                vector<string> lines = WrapTextLinesIn(logical, washW, size, 0, w, h, lg);
                for (auto& ln : lines)
                    if (UITextWidthAtSize(ln.c_str(), size, 0, w, h) > washW + 0.6f)
                        snprintf(fail, sizeof(fail), "status id %d lang %d line exceeds wash", (int)id, lg);
                if (lines.empty()) snprintf(fail, sizeof(fail), "status id %d lang %d empty", (int)id, lg);
            }
            // name / code / IP rows: auto-fit must reach containment
            string names[3] = { string(24, 'W'), "", "" };
            for (int i = 0; i < 24; i++) names[1] += "\xd8\xb4";
            for (int i = 0; i < 24; i++) names[2] += "\xf0\x9f\x98\x80";
            for (auto& nm : names) {
                string row = string(UiStringIn(UIS_ON_NAME, lg)) + nm;
                float size = FitTextSizeIn(row, 19, 11, washW, 0, w, h, lg);
                vector<string> lines = WrapTextLinesIn(row, washW, size, 0, w, h, lg);
                for (auto& ln : lines)
                    if (UITextWidthAtSize(ln.c_str(), size, 0, w, h) > washW + 0.6f)
                        snprintf(fail, sizeof(fail), "worst name lang %d exceeds wash", lg);
            }
            const char* code = "255.255.255.255:51820#0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
            float cs = FitTextSizeIn(code, 19, 11, washW, 0, w, h, lg);
            vector<string> cl = WrapTextLinesIn(code, washW, cs, 0, w, h, lg);
            for (auto& ln : cl)
                if (UITextWidthAtSize(ln.c_str(), cs, 0, w, h) > washW + 0.6f)
                    snprintf(fail, sizeof(fail), "full code exceeds wash");
        }
        printf("[online-content] %dx%d %s%s\n", w, h, fail[0] ? "FAIL: " : "OK", fail);
        fflush(stdout);
    }
}

static void ValidateShellLayout(int kind, const ShellLayout& L) {
    // Each kind is one page with its own row contract (Online
    // is kind 3 since Batch 4A); the once-per-size cache keys
    // on the kind.
    int slot = kind;
    static int seenKind[4] = { 0, 0, 0, 0 }, seenW[4] = { 0, 0, 0, 0 }, seenH[4] = { 0, 0, 0, 0 }, seenLang[4] = { -1, -1, -1, -1 };
    static float seenScale[4] = { -1, -1, -1, -1 };
    int vlang = UiCommittedLang(); float vscale = UiLayoutScale();
    if (seenKind[slot] && seenW[slot] == winW && seenH[slot] == winH && seenLang[slot] == vlang && seenScale[slot] == vscale) return;
    seenKind[slot] = 1; seenW[slot] = winW; seenH[slot] = winH; seenLang[slot] = vlang; seenScale[slot] = vscale;
    const char* fail = nullptr;
    float s = L.s;
    // Capacity contract (Batch 4A, D4): an Online row list past
    // the shell capacity is a loud validator failure, never a
    // silently clipped or out-of-bounds page.
    if (kind == 3 && (int)OnlineRows().size() > ShellLayout::ROW_CAPACITY)
        fail = "online row list exceeds shell row capacity";
    if (!fail && L.stops > ShellLayout::ROW_CAPACITY)
        fail = "shell stops exceed row capacity";
    if (!fail && (L.px0 < 0 || L.px1 > winW || L.py0 < 0 || L.py1 > winH)) fail = "panel outside window";
    if (!fail && (L.titleBase <= L.py0 || L.titleBase >= L.py1 || L.subBase <= L.py0 || L.hintBase <= L.py0 || L.verBase <= L.py0)) fail = "a fixed line sits outside the panel";
    for (int stop = 0; stop < L.stops && !fail; stop++) {
        if (L.kind == 0 && stop == 0) continue;
        float b = L.rowBase[stop];
        if (b - 10.5f * s < L.py0 || b + 25.5f * s > L.py1) fail = "a row tile escapes the panel";
    }
    for (int stop = 1; stop < L.stops && !fail; stop++) {
        if (L.kind == 0 && stop == 1) continue; // Main's stop 1 tile starts below the cards, not below stop 0
        float prevBottom = L.rowBase[stop - 1] - 10.5f * s, thisTop = L.rowBase[stop] + 25.5f * s;
        if (fabsf(prevBottom - thisTop) > 0.6f) fail = "row tiles do not tile exactly (overlap or gap)";
    }
    // The footer hint must clear the last row: when the Online
    // row joined the Main page, Quit landed exactly on the
    // hint's baseline and no check here noticed (the owner's
    // screenshot). 20s below the last baseline keeps the
    // hint's ascent clear of the row tile's bottom edge.
    if (!fail && L.hintBase > L.rowBase[L.stops - 1] - 20 * s) fail = "footer hint crowds the last row";
    if (!fail && kind == 0) {
        if (L.cardBot < L.py0 || L.cardTop > L.py1) fail = "cards escape the panel";
        else if (L.cardBot <= L.rowBase[1] + 25.5f * s) fail = "cards overlap the first row tile";
        else {
            const UiStrId lineIds[6] = { UIS_CARD_CLASSIC_LINE1, UIS_CARD_CLASSIC_LINE2,
                                         UIS_CARD_RICH_LINE1, UIS_CARD_RICH_LINE2,
                                         UIS_CARD_NOT_AVAILABLE, UIS_CARD_CLASSIC_RUNNING };
            for (int lg = 0; lg < 2 && !fail; lg++)
            for (int i = 0; i < 6 && !fail; i++)
                { float fs = FitTextSizeIn(UiStringIn(lineIds[i], lg), 12.0f, 10.0f, 182 * s, 0, winW, winH, lg);
                  if (fs < 10.0f || UITextWidthAtSize(RowVisualIn(UiStringIn(lineIds[i], lg), lg).c_str(), fs, 0, winW, winH) > 182 * s + 0.5f) { fail = "a card line exceeds the usable card width at fitted size"; printf("[menu-layout] card line id %d lang %d fitted %.1f width %.0f usable %.0f\n", (int)lineIds[i], lg, fs, UITextWidthAtSize(RowVisualIn(UiStringIn(lineIds[i], lg), lg).c_str(), fs, 0, winW, winH), 182*s); } }
            for (int lg = 0; lg < 2 && !fail; lg++) {
                const char* titles[2] = {"CLASSIC", "RICH"};
                for (int ti = 0; ti < 2 && !fail; ti++)
                    if (12 * s + UITextWidthAtSize(titles[ti], 20, 1, winW, winH) + 8 * s + UITextWidthAtSize(RowVisualIn(UiStringIn(UIS_CARD_ACTIVE, lg), lg).c_str(), 12, 0, winW, winH) + 12 * s + 10 * s > 196 * s + 0.5f)
                        fail = "card title + Active marker exceed the usable width (explicit lang)";
            }
        }
    }
    if (!fail && kind == 0) {
        // the music control, measured like everything else here
        // - inside the window; clear of the panel (whose
        // lowest occupants, the hint/status and version lines,
        // sit at py0 + 38s and py0 + 18s, so a control top at
        // least 12s below py0 clears them, the cards and every
        // row at once); arrow zones inside the control, mutually
        // exclusive, and clear of the track name's drawn span
        // (the bottom-right fallback's mirrored geometry is held
        // to the same three checks); the caption inside the
        // width the longest track name set; and the bottom-right
        // fallback held to the same window bounds.
        float mtol = MusHitTol(s);
        if (L.musX0 < 0 || L.musX1 > winW || L.musBot < 0 || L.musTop > winH) fail = "music control escapes the window";
        else if (L.musTop + 12 * s > L.py0) fail = "music control crowds the panel";
        else if (L.musLeftCx - mtol < L.musX0 || L.musRightCx + mtol > L.musX1) fail = "a music arrow zone escapes the control";
        else if (L.musLeftCx + mtol >= L.musRightCx - mtol) fail = "music arrow zones overlap";
        else if (L.musLeftCx + mtol >= L.musNameL || L.musRightCx - mtol <= L.musNameR) fail = "a music arrow zone reaches the track name";
        else if ([&]{ // actual caption + AUTO pill, both languages, both caption forms
            for (int lg = 0; lg < 2; lg++) for (int form = 0; form < 2; form++) {
                char cb[160]; snprintf(cb, sizeof(cb), UiStringIn(form ? UIS_FMT_TRACK : UIS_FMT_MUTED, lg), MusicTrackCount(), MusicTrackCount());
                float capW = 15.0f * s + UITextWidth(RowVisualIn(cb, lg).c_str(), 11, 0);
                float pillW = UITextWidth(RowVisualIn(UiStringIn(UIS_MUSIC_AUTO_ON, lg), lg).c_str(), 10, 0) + 12.0f * s;
                float pillOffW = UITextWidth(RowVisualIn(UiStringIn(UIS_MUSIC_AUTO_OFF, lg), lg).c_str(), 10, 0) + 12.0f * s;
                if (pillOffW > pillW) pillW = pillOffW;
                if (capW + 8.0f * s + pillW > L.musX1 - L.musX0) return true;
            }
            return false; }()) fail = "music caption + AUTO pill exceed the control width (explicit lang)";
        else if (L.musNameBase - 10 * s <= L.musBot || L.musNameBase - 10 * s >= L.musTop) fail = "music caption band is degenerate"; // the hit test splits the control at that line
        else if (L.musRX0 < 0 || L.musRX1 > winW) fail = "music bottom-right fallback escapes the window";
        else {
            // the fallback is the same control mirrored: run its
            // arrow/name geometry through the same checks
            float fbL = L.musRX0 + (L.musLeftCx - L.musX0), fbR = L.musRX1 - (L.musX1 - L.musRightCx);
            float fbNL = L.musRX0 + (L.musNameL - L.musX0), fbNR = L.musRX1 - (L.musX1 - L.musNameR);
            if (fbL - mtol < L.musRX0 || fbR + mtol > L.musRX1) fail = "a fallback arrow zone escapes its control";
            else if (fbL + mtol >= fbR - mtol) fail = "fallback arrow zones overlap";
            else if (fbL + mtol >= fbNL || fbR - mtol <= fbNR) fail = "a fallback arrow zone reaches the track name";
        }
    }
    if (!fail && kind == 1) {
        // The arrow-zone contract, per page: kind 1 geometry
        // serves both New Game and Online, but their setting
        // rows differ - checking stops 2..6 unconditionally
        // read past the Online page's shorter row list and
        // false-failed on the empty label (found in the first
        // live online test's boot log).
        float tol = 26 * s; // the historical 52-ref-px-wide arrow target, scaled with the layout (not a fixed 26 screen px)
        int first = 2, last = 6;
        if (menuPage == MenuPage::Online) {
            first = 0;
            last = OnlineStopCount() - 1;
        }
        for (int stop = first; stop <= last && !fail; stop++) {
            if (menuPage == MenuPage::Online && !OnlineRowIsSetting(stop)) continue;
            float lc, rc;
            MenuArrowCentres(winW / 2.0f, MenuRowLabel(stop), lc, rc);
            if (lc - tol < L.px0 + 28 * s || rc + tol > L.px1 - 28 * s) fail = "an arrow click zone escapes the row region";
            else if (lc + tol >= rc - tol) fail = "arrow click zones overlap";
            else if (lc + tol >= winW / 2.0f || rc - tol <= winW / 2.0f) fail = "an arrow click zone reaches the label centre";
        }
    }
    printf("[menu-layout] %s %dx%d %s%s\n",
           kind == 0 ? "Main" : kind == 2 ? "Pause" :
           menuPage == MenuPage::Online ? "Online" : "NewGame",
           winW, winH, fail ? "FAIL: " : "OK", fail ? fail : "");
    fflush(stdout);
}

static void ShellPanel(const ShellLayout& L) {
    UIRoundPlate(L.px0, L.py0, L.px1, L.py1, 12.0f * L.s, 0.82f, 0.18f, L.s);
    if (L.subBase > 0) {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(0.90f, 0.86f, 0.75f, OpA(0.10f));
        glBegin(GL_LINES);
            glVertex2f(L.px0 + 36 * L.s, L.subBase - 12 * L.s);
            glVertex2f(L.px1 - 36 * L.s, L.subBase - 12 * L.s);
        glEnd();
        glDisable(GL_BLEND);
    }
}

// RowBar's colours and vertical shape at the panel's inner
// width (the shared RowBar stays for Settings and Graphics;
// the shell has its own wash).
// A shell row's band: the one geometry both the row's own
// wash and the Guider's start marker consume, so the marker
// rings the actual row by construction, not by a copied
// formula that could drift from it.
static void ShellRowBand(const ShellLayout& L, float baseline, float& x0, float& y0, float& x1, float& y1) {
    x0 = L.px0 + 28 * L.s; x1 = L.px1 - 28 * L.s;
    y0 = baseline - 8.5f * L.s; y1 = baseline + 20.5f * L.s;
}

static void ShellWash(const ShellLayout& L, float baseline) {
    float x0, y0, x1, y1;
    ShellRowBand(L, baseline, x0, y0, x1, y1);
    UIRoundWash(x0, y0, x1, y1, 6.0f * L.s, L.s);
}

// The Main page's New Game row band, from the shared geometry
// above - exported for the Guider's start marker.
bool MainMenuNewGameBand(float& x0, float& y0, float& x1, float& y1) {
    if (ui != UI_MENU || menuPage != MenuPage::Main) return false;
    ShellLayout L = ComputeShellLayout(winW, winH, 0);
    ShellRowBand(L, L.rowBase[1], x0, y0, x1, y1);
    return true;
}

// The menu's setting row: same colours, same arrow
// breathing/pop as the settings rows - only the text calls and
// the wash differ.
static void DrawMenuSettingRow(const ShellLayout& L, float y, const string& label, bool selected, int rowIdx) {
    float cx = winW / 2.0f;
    float leftCx, rightCx;
    MenuArrowCentres(cx, label, leftCx, rightCx);
    float wL = UITextWidth("<", MENU_TEXT_SIZE, 0);
    int now = glutGet(GLUT_ELAPSED_TIME);
    float nudge = 0, popL = 0, popR = 0;
    if (selected && settings.uianim) { // motion gated, wash not
        nudge = sinf(now * 0.006f) * 1.6f;
        if (rowIdx == arrowPopRow && now - arrowPopStartMs < 220) {
            float k = 1.0f - (now - arrowPopStartMs) / 220.0f;
            if (arrowPopDir < 0) popL = -5.0f * k;
            else if (arrowPopDir > 0) popR = 5.0f * k;
        }
    }
    if (selected) ShellWash(L, y);
    float tr = selected ? 1.0f : 0.80f, tg = selected ? 0.98f : 0.80f, tb = selected ? 0.92f : 0.74f;
    float ar = selected ? 0.92f : 0.72f, ag = selected ? 0.74f : 0.74f, ab = selected ? 0.42f : 0.70f;
    UITextDraw(leftCx - wL / 2 - nudge + popL, y, MENU_TEXT_SIZE, 0, ar, ag, ab, 1.0f, "<");
    UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, tr, tg, tb, 1.0f, RowVisual(label).c_str());
    UITextDraw(rightCx - wL / 2 + nudge + popR, y, MENU_TEXT_SIZE, 0, ar, ag, ab, 1.0f, ">");
}

// The Look cards: two radio cards. The gold border and the
// Active marker follow RichActive() - the renderer actually
// running; the group wash follows keyboard / mouse focus.
// They are related, not the same thing.
static void DrawLookCards(const ShellLayout& L, bool focused) {
    float s = L.s;
    bool avail = RichReady(), richOn = RichActive();
    if (focused) {
        UIRoundRectFill(L.cardX[0] - 6 * s, L.cardBot - 6 * s, L.cardX[1] + 196 * s + 6 * s, L.cardTop + 6 * s, 11.0f * s, 0.72f, 0.55f, 0.25f, 0.16f);
        UIRoundRectBorder(L.cardX[0] - 6 * s, L.cardBot - 6 * s, L.cardX[1] + 196 * s + 6 * s, L.cardTop + 6 * s, 11.0f * s, 0.85f, 0.68f, 0.35f, 0.22f);
    }
    for (int i = 0; i < 2; i++) {
        float x0 = L.cardX[i], x1 = x0 + 196 * s;
        bool isRich = i == 1;
        bool active = isRich ? richOn : !richOn;
        if (active) {
            UIRoundRectGradV(x0, L.cardBot, x1, L.cardTop, 8.0f * s,
                             0.105f, 0.102f, 0.082f, 0.94f,
                             0.055f, 0.058f, 0.052f, 0.94f);
            UIRoundRectBorder(x0, L.cardBot, x1, L.cardTop, 8.0f * s, 0.85f, 0.68f, 0.35f, 0.95f);
        } else {
            UIRoundRectGradV(x0, L.cardBot, x1, L.cardTop, 8.0f * s,
                             0.075f, 0.080f, 0.075f, 0.90f,
                             0.045f, 0.048f, 0.045f, 0.90f);
            UIRoundRectBorder(x0, L.cardBot, x1, L.cardTop, 8.0f * s, 0.90f, 0.86f, 0.75f, 0.16f);
        }
    }
    for (int i = 0; i < 2; i++) {
        float x0 = L.cardX[i], x1 = x0 + 196 * s;
        bool isRich = i == 1;
        bool active = isRich ? richOn : !richOn;
        bool unavail = isRich && !avail;
        UITextDraw(x0 + 12 * s, L.cardTop - 26 * s, 20, 1, 0.96f, 0.94f, 0.88f, 1.0f, isRich ? "RICH" : "CLASSIC");
        if (active) {
            string activeLbl = RowVisual(UiString(UIS_CARD_ACTIVE));
            float aw = UITextWidth(activeLbl.c_str(), 12, 0);
            float bx1 = x1 - 10 * s, bx0 = bx1 - aw - 12 * s;
            float by0 = L.cardTop - 30 * s, by1 = L.cardTop - 13 * s;
            UIRoundRectFill(bx0, by0, bx1, by1, 4.0f * s, 0.85f, 0.68f, 0.35f, 0.20f);
            UIRoundRectBorder(bx0, by0, bx1, by1, 4.0f * s, 0.85f, 0.68f, 0.35f, 0.55f);
            UITextDraw(bx0 + 6 * s, L.cardTop - 25 * s, 12, 0, 0.92f, 0.76f, 0.42f, 1.0f, activeLbl.c_str());
        }
        if (unavail) {
            UITextDraw(x0 + 12 * s, L.cardTop - 46 * s, FitTextSizeIn(UiString(UIS_CARD_NOT_AVAILABLE), 12.0f, 10.0f, 180 * s, 0, winW, winH, UiCommittedLang()), 0, 0.62f, 0.60f, 0.55f, 1.0f, RowVisual(UiString(UIS_CARD_NOT_AVAILABLE)).c_str());
            UITextDraw(x0 + 12 * s, L.cardTop - 62 * s, FitTextSizeIn(UiString(UIS_CARD_CLASSIC_RUNNING), 12.0f, 10.0f, 180 * s, 0, winW, winH, UiCommittedLang()), 0, 0.62f, 0.60f, 0.55f, 1.0f, RowVisual(UiString(UIS_CARD_CLASSIC_RUNNING)).c_str());
        } else if (isRich) {
            UITextDraw(x0 + 12 * s, L.cardTop - 46 * s, FitTextSizeIn(UiString(UIS_CARD_RICH_LINE1), 12.0f, 10.0f, 180 * s, 0, winW, winH, UiCommittedLang()), 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(UiString(UIS_CARD_RICH_LINE1)).c_str());
            UITextDraw(x0 + 12 * s, L.cardTop - 62 * s, FitTextSizeIn(UiString(UIS_CARD_RICH_LINE2), 12.0f, 10.0f, 180 * s, 0, winW, winH, UiCommittedLang()), 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(UiString(UIS_CARD_RICH_LINE2)).c_str());
        } else {
            UITextDraw(x0 + 12 * s, L.cardTop - 46 * s, FitTextSizeIn(UiString(UIS_CARD_CLASSIC_LINE1), 12.0f, 10.0f, 180 * s, 0, winW, winH, UiCommittedLang()), 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(UiString(UIS_CARD_CLASSIC_LINE1)).c_str());
            UITextDraw(x0 + 12 * s, L.cardTop - 62 * s, FitTextSizeIn(UiString(UIS_CARD_CLASSIC_LINE2), 12.0f, 10.0f, 180 * s, 0, winW, winH, UiCommittedLang()), 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(UiString(UIS_CARD_CLASSIC_LINE2)).c_str());
        }
    }
}

// The surface-identity tracker: the complete visible
// surface - UI state, menu subpage, pause flag. A
// change starts that surface's 150 ms entrance fade; the
// frame tick also notes the identity (below in OnTimer), so
// leaving to the bare game resets it and re-entry restarts.
// Animations off: opacity is 1 - any running fade snaps to
// done; turning them back on does not replay the current
// surface, whose identity never changed while it was shown.
static int g_fadeSurface = -1;
static int g_fadeStartMs = 0;
static int CurrentSurfaceId() {
    if (ui == UI_MENU) return menuPage == MenuPage::Main ? 1 : 2;
    if (ui == UI_GAME && paused) return 3;
    if (ui == UI_SETTINGS) return 4;
    if (ui == UI_GRAPHICS) return 5;
    if (ui == UI_CONTROLS) return 6;
    return 0;
}
static float FadeOpacityFor(int id) {
    int now = glutGet(GLUT_ELAPSED_TIME);
    if (id != g_fadeSurface) { g_fadeSurface = id; g_fadeStartMs = now; }
    if (!settings.uianim) { g_fadeStartMs = now - 150; return 1.0f; } // the entrance is COMPLETED, not masked - re-enabling must not resume a half-finished fade
    float p = (now - g_fadeStartMs) / 150.0f;
    return p < 0 ? 0 : p > 1 ? 1 : p;
}

// The music switcher control (Main page only). Drawn from the
// same ShellLayout rects the hit tests consume. Colours and
// motion follow DrawMenuSettingRow: warm gold arrows, a
// breathing nudge and a click pop while focused, the name in
// warm white.
static void DrawMusicControl(const ShellLayout& L) {
    float s = L.s;
    bool focused = mainMenuSel == MAIN_MUSIC_STOP;
    int now = glutGet(GLUT_ELAPSED_TIME);
    float nudge = 0, popL = 0, popR = 0;
    if (focused && settings.uianim) { // motion gated, wash not
        nudge = sinf(now * 0.006f) * 1.6f;
        if (now - musPopStartMs < 220) {
            float k = 1.0f - (now - musPopStartMs) / 220.0f;
            if (musPopDir < 0) popL = -5.0f * k;
            else if (musPopDir > 0) popR = 5.0f * k;
        }
    }
    float padX = 8.0f * s, cardX0 = L.musX0 - padX, cardX1 = L.musX1 + padX;
    float cardY0 = L.musBot - 2.0f * s, cardY1 = L.musTop + 4.0f * s;
    UIRoundPlate(cardX0, cardY0, cardX1, cardY1, 10.0f * s, focused ? 0.86f : 0.76f, focused ? 0.48f : 0.16f, s);
    if (focused) {
        UIRoundRectFill(cardX0 + 1 * s, cardY0 + 1 * s, cardX1 - 1 * s, cardY1 - 1 * s, 9.0f * s, 0.72f, 0.55f, 0.25f, 0.10f);
        UIRoundRectBorder(cardX0, cardY0, cardX1, cardY1, 10.0f * s, 0.85f, 0.68f, 0.35f, 0.65f);
    }
    // subtle divider between the transport row and the caption row
    float divY = L.musNameBase - 10.0f * s;
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.90f, 0.86f, 0.75f, OpA(0.08f));
    glBegin(GL_LINES);
        glVertex2f(cardX0 + 10 * s, divY); glVertex2f(cardX1 - 10 * s, divY);
    glEnd();
    glDisable(GL_BLEND);

    float ar = focused ? 0.96f : 0.78f, ag = focused ? 0.80f : 0.78f, ab = focused ? 0.45f : 0.72f;
    float tr = focused ? 1.0f : 0.86f, tg = focused ? 0.98f : 0.85f, tb = focused ? 0.92f : 0.80f;
    float wArrow = UITextWidth("<", 13, 0);
    // circular/pill transport buttons around < and >
    float btnR = 11.0f * s, btnCy = L.musNameBase + 4.5f * s;
    auto drawBtn = [&](float cx, float dx, const char* glyph) {
        UIRoundRectFill(cx - btnR + dx, btnCy - btnR, cx + btnR + dx, btnCy + btnR, 6.0f * s,
                        focused ? 0.72f : 0.18f, focused ? 0.55f : 0.19f, focused ? 0.25f : 0.18f, focused ? 0.24f : 0.55f);
        UIRoundRectBorder(cx - btnR + dx, btnCy - btnR, cx + btnR + dx, btnCy + btnR, 6.0f * s,
                          focused ? 0.85f : 0.90f, focused ? 0.68f : 0.86f, focused ? 0.35f : 0.75f, focused ? 0.45f : 0.14f);
        UITextDraw(cx - wArrow / 2 + dx, L.musNameBase, 13, 0, ar, ag, ab, 1.0f, glyph);
    };
    drawBtn(L.musLeftCx, -nudge + popL, "<");
    const char* trackName = MusicTrackName(MusicActiveTrack());
    float nameCx = (L.musNameL + L.musNameR) * 0.5f; // the name sits in the middle of the stepper, not against the left arrow
    UITextDraw(nameCx - UITextWidth(trackName, 13, 1) * 0.5f, L.musNameBase, 13, 1, tr, tg, tb, 1.0f, trackName);
    drawBtn(L.musRightCx, nudge + popR, ">");

    // bottom caption row: equalizer bars + status + track dots + AUTO pill
    float eqX = L.musX0;
    for (int b = 0; b < 3; b++) {
        float hFrac = musicOn ? (settings.uianim ? (0.45f + 0.45f * fabsf(sinf(now * 0.0055f + b * 1.3f))) : 0.75f) : 0.25f;
        float bh = (3.0f + 7.0f * hFrac) * s;
        float bx = eqX + b * 3.8f * s;
        if (musicOn) UIRoundRectFill(bx, L.musCapBase, bx + 2.4f * s, L.musCapBase + bh, 1.0f * s, 0.88f, 0.70f, 0.36f, 0.90f);
        else UIRoundRectFill(bx, L.musCapBase, bx + 2.4f * s, L.musCapBase + bh, 1.0f * s, 0.45f, 0.46f, 0.43f, 0.55f);
    }
    char cap[64];
    snprintf(cap, sizeof(cap), UiString(musicOn ? UIS_FMT_TRACK : UIS_FMT_MUTED), MusicActiveTrack() + 1, MusicTrackCount());
    string capVis = RowVisual(cap);
    float cr = focused ? 0.82f : 0.62f, cg = focused ? 0.82f : 0.63f, cb = focused ? 0.76f : 0.58f;
    UITextDraw(eqX + 15.0f * s, L.musCapBase, 11, 0, cr, cg, cb, 1.0f, capVis.c_str());

    // AUTO pill badge on the right side of the caption row
    string autoLbl = RowVisual(UiString(settings.musicAuto ? UIS_MUSIC_AUTO_ON : UIS_MUSIC_AUTO_OFF));
    float aw = UITextWidth(autoLbl.c_str(), 10, 0);
    float px1 = L.musX1, px0 = px1 - aw - 12.0f * s;
    float py0 = L.musCapBase - 3.0f * s, py1 = L.musCapBase + 11.5f * s;
    if (settings.musicAuto) {
        UIRoundRectFill(px0, py0, px1, py1, 4.0f * s, 0.85f, 0.68f, 0.35f, 0.20f);
        UIRoundRectBorder(px0, py0, px1, py1, 4.0f * s, 0.85f, 0.68f, 0.35f, 0.50f);
        UITextDraw(px0 + 6.0f * s, L.musCapBase, 10, 0, 0.94f, 0.78f, 0.44f, 1.0f, autoLbl.c_str());
    } else {
        UIRoundRectFill(px0, py0, px1, py1, 4.0f * s, 0.20f, 0.21f, 0.20f, 0.50f);
        UIRoundRectBorder(px0, py0, px1, py1, 4.0f * s, 0.75f, 0.74f, 0.68f, 0.16f);
        UITextDraw(px0 + 6.0f * s, L.musCapBase, 10, 0, 0.58f, 0.60f, 0.55f, 1.0f, autoLbl.c_str());
    }
}

// The switcher's hit zones: 0 = left arrow, 1 = right arrow,
// 2 = anywhere else in the NAME row (a click advances, like
// Enter), 3 = the caption row (the auto-play toggle), -1 =
// outside. Tested BEFORE the cards and rows. The arrow zones
// live only in the name row's band: classifying by X across the
// whole control would make a click on the caption's left end -
// which starts at musX0, inside the left arrow's X span - step
// to the previous track instead of doing what the caption row
// is for.
static int MusicControlAt(const ShellLayout& L, float mx, float gy) {
    if (mx < L.musX0 || mx > L.musX1 || gy < L.musBot || gy > L.musTop) return -1;
    if (gy < L.musNameBase - 10 * L.s) return 3; // the caption row, clear of the name band
    float tol = MusHitTol(L.s);
    if (fabsf(mx - L.musLeftCx) <= tol) return 0;
    if (fabsf(mx - L.musRightCx) <= tol) return 1;
    return 2;
}

void DrawMenu() {
    PawnRingRecordClear(); // §11: the frame's pawn draw composition starts here - last frame's ring record never survives into this one
    BeginOverlay();
    FadeScope fade(FadeOpacityFor(menuPage == MenuPage::Main ? 1 : 2));
    Veil(0.55f);
    int kind = MenuShellKind();
    ShellLayout L = ComputeShellLayout(winW, winH, kind);
    ValidateShellLayout(kind, L);
    if (menuPage == MenuPage::Online) ValidateOnlineContent();
    ShellPanel(L);
    float cx = winW / 2.0f;
    if (menuPage == MenuPage::Main) {
        UITextDrawCentered(cx, L.titleBase, 46, 1, 0.98f, 0.95f, 0.85f, 1.0f, "STAUNTON");
        UITextDrawCentered(cx, L.subBase, 13, 0, 0.78f, 0.80f, 0.74f, 1.0f, RowVisual(UiString(UIS_MENU_SUBTITLE)).c_str());
        DrawLookCards(L, mainMenuSel == 0);
        for (int stop = 1; stop < MAIN_STOPS; stop++) {
            float y = L.rowBase[stop];
            string label = MenuRowLabel(stop);
            if (stop == mainMenuSel) {
                ShellWash(L, y);
                UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 1.0f, 0.98f, 0.92f, 1.0f, RowVisual(label).c_str());
            } else {
                UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(label).c_str());
            }
        }
    } else if (menuPage == MenuPage::Online) {
        OnlineSyncSelection(); // phase may have flipped since last frame (C10)
        UITextDrawCentered(cx, L.titleBase, 28, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_ON_TITLE)).c_str());
        const char* sub = (onlineFlashUntilMs > glutGet(GLUT_ELAPSED_TIME)) ? onlineFlash.c_str() : UiString(UIS_ON_SUBTITLE);
        UITextDrawCentered(cx, L.subBase, 13, 0, 0.78f, 0.80f, 0.74f, 1.0f, RowVisual(sub).c_str());
        std::vector<OnRow> rows = OnlineRows();
        int drawStops = (int)rows.size() < L.stops ? (int)rows.size() : L.stops;
        for (int stop = 0; stop < drawStops; stop++) {
            float y = L.rowBase[stop];
            string label = OnlineRowLabel(stop);
            if (OnlineRowIsSetting(stop)) {
                DrawMenuSettingRow(L, y, label, stop == onlineSel, stop);
            } else if (rows[stop] == ON_STATUS) {
                // C1: prose guidance wraps in the reserved
                // two-line slot inside its row tile; longer
                // still plate-backs extra lines - complete,
                // never truncated, never below 13px nominal.
                if (stop == onlineSel) ShellWash(L, y);
                float usable = (L.px1 - L.px0) - 56 * L.s;
                DrawFittedCentered(cx, y + 5.0f * L.s, MENU_TEXT_SIZE, 13.0f, usable,
                                   17.0f * L.s, 0,
                                   stop == onlineSel ? 1.0f : 0.80f,
                                   stop == onlineSel ? 0.98f : 0.80f,
                                   stop == onlineSel ? 0.92f : 0.74f, label);
            } else if (rows[stop] == ON_CODE || rows[stop] == ON_CODE_EDIT ||
                       rows[stop] == ON_PEER || rows[stop] == ON_NAME || rows[stop] == ON_PUBIP) {
                // The connect code is longer than the panel at
                // menu size (the owner's first live test: it
                // spilled past both edges, host and guest
                // alike). Fit the whole line inside the wash
                // span by scaling the text down, measured as
                // drawn - shaped under Arabic, like every row.
                float usable = (L.px1 - L.px0) - 56 * L.s;
                if (stop == onlineSel) ShellWash(L, y);
                // fix round: floor 11 + wrap, never shrink below readable
                DrawFittedCentered(cx, y, MENU_TEXT_SIZE, 11.0f, usable, 14.0f * L.s, 0,
                                   stop == onlineSel ? 1.0f : 0.80f,
                                   stop == onlineSel ? 0.98f : 0.80f,
                                   stop == onlineSel ? 0.92f : 0.74f, label);
            } else if (stop == onlineSel) {
                ShellWash(L, y);
                UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 1.0f, 0.98f, 0.92f, 1.0f, RowVisual(label).c_str());
            } else {
                UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(label).c_str());
            }
        }
    } else {
        UITextDrawCentered(cx, L.titleBase, 28, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_NG_TITLE)).c_str());
        UITextDrawCentered(cx, L.subBase, 13, 0, 0.78f, 0.80f, 0.74f, 1.0f, RowVisual(UiString(UIS_NG_SUBTITLE)).c_str());
        for (int stop = 0; stop < NEWGAME_STOPS; stop++) {
            float y = L.rowBase[stop];
            string label = MenuRowLabel(stop);
            if (MenuRowIsSetting(stop)) {
                DrawMenuSettingRow(L, y, label, stop == newGameSel, stop);
            } else if (stop == newGameSel) {
                ShellWash(L, y);
                UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 1.0f, 0.98f, 0.92f, 1.0f, RowVisual(label).c_str());
            } else {
                UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(label).c_str());
            }
        }
    }
    // the fixed footer slot: the status line replaces the hint
    // in the same slot; the panel never resizes
    if (PawnStatusView()[0])
        DrawPawnStatusLine(cx, L.hintBase, (L.px1 - L.px0) - 56 * L.s);
    else
        UITextDrawCentered(cx, L.hintBase, 12, 0, 0.55f, 0.57f, 0.53f, 1.0f, RowVisual(UiString(UIS_MENU_FOOTER_HINT)).c_str());
    if (!UiWindowBelowFloor(winW, winH) && !(PawnStatusView()[0] && UITextWidth(RowVisual(PawnStatusLogical()).c_str(), 11.0f, 0) > (L.px1 - L.px0) - 56 * L.s + 0.6f))
        UITextDrawCentered(cx, L.verBase, 12, 0, 0.52f, 0.54f, 0.50f, 1.0f, "Staunton " STAUNTON_VERSION); // decorative: hidden below floor (3B-scale contract)
    if (menuPage == MenuPage::Main) DrawMusicControl(L); // Main page only
    EndOverlay();
}

void DrawControls() {
    BeginOverlay();
    FadeScope fade(FadeOpacityFor(6));
    Veil(0.72f);
    ControlsLayout L = ComputeControlsLayout(winW, winH);
    ValidatePhase4();
    float cx = winW / 2.0f;
    UIRoundPlate(cx - 348 * L.s, L.footBase - (PawnStatusView()[0] ? 36 : 20) * L.s, cx + 348 * L.s, L.titleBase + 48 * L.s, 12.0f * L.s, 0.80f, 0.18f, L.s);
    UITextDrawCentered(cx, L.titleBase, 28, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_CONTROLS_TITLE)).c_str());
    for (int c = 0; c < 2; c++) {
        const ControlsRow* rows = ControlsColumnRows(c);
        int n = ControlsColumnCount(c);
        for (int i = 0; i < n; i++) {
            float y = L.rowY0 - i * L.pitch;
            UIRoundRectFill(L.keyX[c] - 6 * L.s, y - 5 * L.s, L.keyX[c] + 92 * L.s, y + 15 * L.s, 4.0f * L.s, 0.14f, 0.15f, 0.14f, 0.85f);
            UIRoundRectBorder(L.keyX[c] - 6 * L.s, y - 5 * L.s, L.keyX[c] + 92 * L.s, y + 15 * L.s, 4.0f * L.s, 0.85f, 0.68f, 0.35f, 0.22f);
            UITextDraw(L.keyX[c], y, 13, 1, 0.92f, 0.76f, 0.44f, 1.0f, rows[i].key);
            { float avail = (c == 0 ? L.keyX[1] - 12 * L.s : cx + 348 * L.s - 14 * L.s) - L.actX[c];
              float fs = FitTextSizeIn(UiString(rows[i].act), 13, 11.0f, avail, 0, winW, winH, UiCommittedLang());
              vector<string> alines = WrapTextLines(UiString(rows[i].act), avail, fs, 0);
              for (size_t li = 0; li < alines.size(); li++)
                  UITextDraw(L.actX[c], y + (alines.size() > 1 ? 6 * L.s : 0) - (float)li * 13 * L.s, fs, 0, 0.92f, 0.92f, 0.88f, 1.0f, alines[li].c_str()); }
        }
    }
    UITextDrawCentered(winW / 2.0f, L.footBase, 12, 0, 0.60f, 0.62f, 0.58f, 1.0f, RowVisual(UiString(UIS_CONTROLS_FOOTER)).c_str());
    if (PawnStatusView()[0]) // the shared status line shows on every menu page (the auto-play poll can set it while this page is open)
        DrawPawnStatusLine(winW / 2.0f, L.footBase - 24 * L.s, 696 * L.s - 32 * L.s);
    EndOverlay();
}

// §5.2 Use 1 - the guide's anchor marker: while the guide runs,
// the pending stop's row - exactly one row - wears a gold
// rounded-rect ring around its band, drawn in three concentric passes
// (outsets 3s / 4.2s / 5.4s, radius 8s) so it reads as one thick ring.
// Alpha is 1.0 while the stop's line is the active dialogue, else
// the shipped pulse (frozen at 1.0 with UI animations off). pawn.cpp
// exports only the pending target and the full-alpha condition; the
// row->target translation is this file's own PawnTargetForRow.
static void DrawPawnAnchorMarkers(const SettingsLayout& L, int page, int rows) {
    // Wave 2 (§5.3): the marker rings exactly ONE row - the
    // pending stop's own row, on its home page, and only once the
    // stop's line has been presented in this run (pawn.cpp's
    // export carries the presented latch, the suspension and the
    // state). The group ring is gone: the row IS the stop.
    int row = PawnGuidePendingRow();
    if (row < 0 || PawnGuidePendingRowPage() != page) return;
    if (row >= rows) return;
    float alpha = PawnGuidePendingLineActive() ? 1.0f
        : (settings.uianim ? 0.70f + 0.30f * (0.5f + 0.5f * sinf(glutGet(GLUT_ELAPSED_TIME) * 0.005f)) : 1.0f);
    static const float kOutsets[3] = { 3.0f, 4.2f, 5.4f };
    for (int p = 0; p < 3; p++) {
        float o = kOutsets[p] * L.s;
        UIRoundRectBorder(L.rowHitX0[row] - o, L.rowBandBot[row] - o, L.rowHitX1[row] + o, L.rowBandTop[row] + o,
                          8.0f * L.s, 0.85f, 0.68f, 0.35f, alpha);
    }
    // §11: the drawn ring record, written by the draw itself -
    // the ringed band, exactly as ringed
    g_RingShown.valid = true; g_RingShown.page = page; g_RingShown.row = row;
    g_RingShown.x0 = L.rowHitX0[row]; g_RingShown.y0 = L.rowBandBot[row];
    g_RingShown.x1 = L.rowHitX1[row]; g_RingShown.y1 = L.rowBandTop[row];
}

// Batch 3B-interaction (C13): the Settings/Graphics footer
// lines sit OUTSIDE the page plate, over veil+scene. At 0.52
// over the brightest scene (Classic white) that composites to
// ~1.6:1 - raising brightness alone cannot fix it. A backing
// plate behind both footer lines guarantees the contrast on
// every scene while keeping the 0.55/0.52 hierarchy.
static void DrawPageFooter(const SettingsLayout& L) {
    string a = RowVisual(UiString(UIS_PAGE_FOOTER_CHANGE));
    string b = RowVisual(UiString(UIS_PAGE_FOOTER_BACK));
    float w = UITextWidth(a.c_str(), 12, 0);
    float wb = UITextWidth(b.c_str(), 12, 0);
    if (wb > w) w = wb;
    w += 36.0f * L.s;
    if (w > winW - 16.0f * L.s) w = winW - 16.0f * L.s;
    UIRoundPlate(winW / 2.0f - w / 2, L.foot2Base - 6.0f * L.s,
                 winW / 2.0f + w / 2, L.foot1Base + 16.0f * L.s,
                 8.0f * L.s, 0.82f, 0.18f, L.s);
    UITextDrawCentered(winW / 2.0f, L.foot1Base, 12, 0, 0.55f, 0.57f, 0.53f, 1.0f, a.c_str());
    UITextDrawCentered(winW / 2.0f, L.foot2Base, 12, 0, 0.52f, 0.54f, 0.50f, 1.0f, b.c_str());
}

void DrawSettings() {
    PawnRingRecordClear(); // §11: the frame's pawn draw composition starts here - last frame's ring record never survives into this one
    BeginOverlay();
    FadeScope fade(FadeOpacityFor(4));
    Veil(0.62f);
    SettingsLayout L = ComputeSettingsLayout(winW, winH, 0);
    ValidateSettingsLayout();
    ValidatePhase4();
    float plateBot = L.rowBase[SETTINGS_ROWS - 1] - 22 * L.s; // §6.1 (v1.97.0): the plate always extends to contain the reserved description band (two lines at 16s pitch plus margins), whether or not a description is currently drawn
    float bandBot = L.descBase - 32 * L.s;
    if (bandBot < plateBot) plateBot = bandBot;
    UIRoundPlate(L.rowHitX0[0] - 24 * L.s, plateBot, L.rowHitX1[0] + 24 * L.s, L.titleBase + 46 * L.s, 12.0f * L.s, 0.78f, 0.16f, L.s);
    UITextDrawCentered(winW / 2.0f, L.titleBase, 28, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_SETTINGS_TITLE)).c_str());
    for (int i = 0; i < SETTINGS_ROWS; i++) {
        string label, value;
        SplitRowLabel(SettingsRowLabel(i), label, value);
        bool adjustable = i < SETTINGS_ROWS - 1;
        if (i >= 6 && i <= 10) adjustable = PawnSettingsRowAdjustable(i); // the Guider rows draw as values only when they truly adjust
        DrawPageRow(L, label, value, adjustable, i == settingsSel, i);
    }
    DrawPawnAnchorMarkers(L, UI_SETTINGS, SETTINGS_ROWS); // §5.2 Use 1: after the row loop, the pending chapter's rows wear the anchor marker
    { // the selected Guider row's description, in the free band
      // below the rows - the same wrapped, centred treatment the
      // Graphics descriptions get in their detail area
      // v1.98.3: wrapped to the PLATE's inner width (the plate
      // span drawn above), not the window's - at the window's
      // width the long tour description fit the window and
      // spilled past the plate on both sides
        const char* desc = (settingsSel >= 6 && settingsSel <= 10) ? PawnSettingsRowDesc(settingsSel) : "";
        if (desc[0]) {
            float plateW = (L.rowHitX1[0] + 24 * L.s) - (L.rowHitX0[0] - 24 * L.s);
            // Batch 3A: complete description, wrapped plate-backed
            // if it needs more than the reserved band - never clipped.
            DrawFittedCentered(winW / 2.0f, L.descBase - 14 * L.s, 14, 12.0f,
                               plateW - 64 * L.s, L.descLineH, 0, 0.86f, 0.86f, 0.80f, desc);
        }
    }
    if (PawnStatusView()[0]) // the page carries its own feedback (a refused music volume) - DrawMenu's status line is not on this screen
        DrawPawnStatusLine(winW / 2.0f, L.foot1Base + 26 * L.s, (L.rowHitX1[0] - L.rowHitX0[0]) + 16 * L.s);
    DrawPageFooter(L); // C13: plate-backed footer, contrast on every scene
    EndOverlay();
}

struct ResConfirmLayout {
    float s = 1;
    float x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    float btnX0[2] = {0, 0}, btnX1[2] = {0, 0}, btnY0 = 0, btnY1 = 0;
};

static ResConfirmLayout ComputeResConfirmLayout(int w, int h) {
    ResConfirmLayout L;
    L.s = UiLayoutScaleFor(w, h);
    float s = L.s, cx = w / 2.0f, cy = h / 2.0f;
    float pw = 460.0f * s, ph = 216.0f * s;
    L.x0 = cx - pw / 2; L.x1 = cx + pw / 2;
    L.y0 = cy - ph / 2; L.y1 = cy + ph / 2;
    float btnW = 166.0f * s, btnH = 38.0f * s, gap = 18.0f * s;
    L.btnY0 = L.y0 + 24.0f * s;
    L.btnY1 = L.btnY0 + btnH;
    L.btnX0[0] = cx - gap / 2 - btnW; L.btnX1[0] = cx - gap / 2;
    L.btnX0[1] = cx + gap / 2;        L.btnX1[1] = cx + gap / 2 + btnW;
    return L;
}

static int ResConfirmHit(const ResConfirmLayout& L, float mx, float gy) {
    if (gy < L.btnY0 || gy > L.btnY1) return -1;
    if (mx >= L.btnX0[0] && mx <= L.btnX1[0]) return 0;
    if (mx >= L.btnX0[1] && mx <= L.btnX1[1]) return 1;
    return -1;
}

static int resConfirmHover = -1;

static bool ResNoticeOkHit(float mx, float gy, int lineCount) {
    float cx = winW / 2.0f, cy = winH / 2.0f, s = UiLayoutScale();
    float ph = 156.0f * s + (lineCount > 1 ? (float)(lineCount - 1) * 18.0f * s : 0.0f);
    float y0 = cy - ph / 2, btnW = 166.0f * s, btnH = 36.0f * s;
    float bx0 = cx - btnW / 2, bx1 = cx + btnW / 2, by0 = y0 + 22.0f * s, by1 = by0 + btnH;
    return mx >= bx0 && mx <= bx1 && gy >= by0 && gy <= by1;
}

void DrawResConfirmOverlay() {
    // the modal fullscreen-resolution confirmation, drawn over
    // everything (DisplayAll calls it last, right before the swap; the
    // countdown starts only once a frame carrying this has been swapped).
    int phase = ResConfirmPhase();
    if (!phase) {
        if (!ResNoticeActive()) { resConfirmHover = -1; return; }
        BeginOverlay();
        Veil(0.72f);
        float cx = winW / 2.0f, cy = winH / 2.0f, s = UiLayoutScale();
        vector<string> lines;
        WrapSubtitleLines(ResNoticeText(), winW, winH, lines);
        if (lines.empty()) lines.push_back(ResNoticeText());
        float pw = 460.0f * s, ph = 156.0f * s + (lines.size() > 1 ? (float)(lines.size() - 1) * 18.0f * s : 0.0f);
        float x0 = cx - pw / 2, x1 = cx + pw / 2, y0 = cy - ph / 2, y1 = cy + ph / 2;
        UIRoundPlate(x0, y0, x1, y1, 12.0f * s, 0.90f, 0.24f, s);
        UITextDrawCentered(cx, y1 - 38.0f * s, 22, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_RES_01)).c_str());
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(0.85f, 0.68f, 0.35f, 0.22f);
        glBegin(GL_LINES);
            glVertex2f(x0 + 28 * s, y1 - 52 * s); glVertex2f(x1 - 28 * s, y1 - 52 * s);
        glEnd();
        glDisable(GL_BLEND);
        for (size_t i = 0; i < lines.size(); i++)
            UITextDrawCentered(cx, y1 - 78.0f * s - (float)i * 18.0f * s, 14, 0, 0.90f, 0.88f, 0.82f, 1.0f, lines[i].c_str());
        float btnW = 166.0f * s, btnH = 36.0f * s;
        float bx0 = cx - btnW / 2, bx1 = cx + btnW / 2, by0 = y0 + 22.0f * s, by1 = by0 + btnH;
        bool hov = (resConfirmHover == 0);
        UIRoundRectGradV(bx0, by0, bx1, by1, 7.0f * s,
                         hov ? 0.86f : 0.74f, hov ? 0.68f : 0.56f, hov ? 0.34f : 0.26f, hov ? 0.55f : 0.40f,
                         hov ? 0.72f : 0.60f, hov ? 0.54f : 0.44f, hov ? 0.24f : 0.18f, hov ? 0.48f : 0.32f);
        UIRoundRectBorder(bx0, by0, bx1, by1, 7.0f * s, 0.95f, 0.78f, 0.40f, hov ? 0.95f : 0.65f);
        UITextDrawCentered(cx, by0 + 12.0f * s, 15, 1, 0.98f, 0.96f, 0.90f, 1.0f, RowVisual(UiString(UIS_RES_02)).c_str());
        EndOverlay();
        return;
    }
    BeginOverlay();
    Veil(0.72f);
    float cx = winW / 2.0f, cy = winH / 2.0f, s = UiLayoutScale();
    if (phase == 1) {
        float pw = 360.0f * s, ph = 96.0f * s;
        UIRoundPlate(cx - pw / 2, cy - ph / 2, cx + pw / 2, cy + ph / 2, 12.0f * s, 0.88f, 0.22f, s);
        UITextDrawCentered(cx, cy - 6.0f * s, 18, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_RES_03)).c_str());
        EndOverlay();
        return;
    }
    ResConfirmLayout L = ComputeResConfirmLayout(winW, winH);
    UIRoundPlate(L.x0, L.y0, L.x1, L.y1, 12.0f * s, 0.90f, 0.24f, s);
    UITextDrawCentered(cx, L.y1 - 42.0f * s, 24, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_RES_04)).c_str());
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glColor4f(0.85f, 0.68f, 0.35f, 0.22f);
    glBegin(GL_LINES);
        glVertex2f(L.x0 + 28 * s, L.y1 - 56 * s); glVertex2f(L.x1 - 28 * s, L.y1 - 56 * s);
    glEnd();
    glDisable(GL_BLEND);

    int w, h; ResConfirmPendingSize(w, h);
    char buf[96];
    snprintf(buf, sizeof(buf), "%d x %d", w, h);
    float rw = UITextWidth(buf, 19, 1);
    float pillW = rw + 28.0f * s;
    UIRoundRectFill(cx - pillW / 2, L.y1 - 96.0f * s, cx + pillW / 2, L.y1 - 68.0f * s, 6.0f * s, 0.14f, 0.15f, 0.14f, 0.90f);
    UIRoundRectBorder(cx - pillW / 2, L.y1 - 96.0f * s, cx + pillW / 2, L.y1 - 68.0f * s, 6.0f * s, 0.85f, 0.68f, 0.35f, 0.35f);
    UITextDrawCentered(cx, L.y1 - 88.0f * s, 19, 1, 0.95f, 0.78f, 0.42f, 1.0f, buf);

    int secs = ResConfirmSecondsLeft();
    string countdown = RowVisual(ResCountdownDisplayIn(secs, UiCommittedLang())); // RES-05, count-formatted (addendum §2)
    UITextDrawCentered(cx, L.y1 - 118.0f * s, 13, 0, 0.78f, 0.80f, 0.74f, 1.0f, countdown.c_str());

    float barX0 = cx - 140.0f * s, barX1 = cx + 140.0f * s;
    float barY0 = L.y1 - 135.0f * s, barY1 = L.y1 - 130.0f * s;
    float frac = secs / 15.0f;
    if (frac < 0.0f) frac = 0.0f; else if (frac > 1.0f) frac = 1.0f;
    UIRoundRectFill(barX0, barY0, barX1, barY1, 2.5f * s, 0.18f, 0.19f, 0.18f, 0.90f);
    if (frac > 0.01f) {
        UIRoundRectFill(barX0, barY0, barX0 + (barX1 - barX0) * frac, barY1, 2.5f * s, 0.88f, 0.70f, 0.34f, 0.92f);
    }

    // Apply (primary gold) & Revert (secondary slate) mouse buttons
    bool hov0 = (resConfirmHover == 0);
    UIRoundRectGradV(L.btnX0[0], L.btnY0, L.btnX1[0], L.btnY1, 7.0f * s,
                     hov0 ? 0.86f : 0.74f, hov0 ? 0.68f : 0.56f, hov0 ? 0.34f : 0.26f, hov0 ? 0.55f : 0.40f,
                     hov0 ? 0.72f : 0.60f, hov0 ? 0.54f : 0.44f, hov0 ? 0.24f : 0.18f, hov0 ? 0.48f : 0.32f);
    UIRoundRectBorder(L.btnX0[0], L.btnY0, L.btnX1[0], L.btnY1, 7.0f * s, 0.95f, 0.78f, 0.40f, hov0 ? 0.95f : 0.65f);
    UITextDrawCentered((L.btnX0[0] + L.btnX1[0]) / 2, L.btnY0 + 13.0f * s, 15, 1, 0.98f, 0.96f, 0.90f, 1.0f, RowVisual(UiString(UIS_RES_06)).c_str());

    bool hov1 = (resConfirmHover == 1);
    UIRoundRectGradV(L.btnX0[1], L.btnY0, L.btnX1[1], L.btnY1, 7.0f * s,
                     hov1 ? 0.24f : 0.14f, hov1 ? 0.25f : 0.15f, hov1 ? 0.24f : 0.14f, 0.88f,
                     hov1 ? 0.16f : 0.09f, hov1 ? 0.17f : 0.10f, hov1 ? 0.16f : 0.09f, 0.92f);
    UIRoundRectBorder(L.btnX0[1], L.btnY0, L.btnX1[1], L.btnY1, 7.0f * s, 0.90f, 0.86f, 0.75f, hov1 ? 0.55f : 0.24f);
    UITextDrawCentered((L.btnX0[1] + L.btnX1[1]) / 2, L.btnY0 + 13.0f * s, 15, 0, hov1 ? 0.98f : 0.84f, hov1 ? 0.96f : 0.84f, hov1 ? 0.90f : 0.78f, 1.0f, RowVisual(UiString(UIS_RES_07)).c_str());

    EndOverlay();
}

void DrawGraphics() {
    PawnRingRecordClear(); // §11: the frame's pawn draw composition starts here - last frame's ring record never survives into this one
    BeginOverlay();
    FadeScope fade(FadeOpacityFor(5));
    Veil(0.62f);
    SettingsLayout L = ComputeSettingsLayout(winW, winH, 1);
    ValidateSettingsLayout();
    float px0 = L.rowHitX0[GRAPHICS_ROWS - 1] - 24 * L.s, px1 = L.rowHitX1[GRAPHICS_ROWS - 1] + 24 * L.s;
    UIRoundPlate(px0, L.rowBase[GRAPHICS_ROWS - 1] - 20 * L.s, px1, L.titleBase + 42 * L.s, 12.0f * L.s, 0.78f, 0.16f, L.s);
    UITextDrawCentered(winW / 2.0f, L.titleBase, 28, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_GRAPHICS_TITLE)).c_str());
    if (L.mode == 1) {
        float fy0 = L.rowBase[GFX_ORDER[0]] - 11 * L.s, fy1 = L.rowBase[GFX_ORDER[0]] + 22 * L.s; // featured Renderer row
        UIRoundRectFill(L.rowHitX0[GFX_ORDER[0]] - 6 * L.s, fy0, L.rowHitX1[GFX_ORDER[1]] + 6 * L.s, fy1, 8.0f * L.s, 0.11f, 0.12f, 0.11f, 0.65f);
        UIRoundRectBorder(L.rowHitX0[GFX_ORDER[0]] - 6 * L.s, fy0, L.rowHitX1[GFX_ORDER[1]] + 6 * L.s, fy1, 8.0f * L.s, 0.85f, 0.68f, 0.35f, 0.20f);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(0.90f, 0.86f, 0.75f, OpA(0.10f));
        glBegin(GL_LINES);
            glVertex2f(px0 + 24 * L.s, fy0 - 8 * L.s); glVertex2f(px1 - 24 * L.s, fy0 - 8 * L.s);
        glEnd();
        glDisable(GL_BLEND);
    }
    for (int i = 0; i < GRAPHICS_ROWS; i++) {
        string label, value;
        SplitRowLabel(GraphicsRowLabel(i), label, value);
        bool adjustable = i < GRAPHICS_ROWS - 1;
        if (i == 18) adjustable = PawnGraphicsRowAdjustable(); // v1.98.5: the guide row draws as a value only when it truly adjusts, as the Settings Guider rows do - drawn adjustable in every state, its label and its value landed on each other in the wide layout's centred anchors (the owner's screenshot)
        DrawPageRow(L, label, value, adjustable, i == graphicsSel, i);
    }
    DrawPawnAnchorMarkers(L, UI_GRAPHICS, GRAPHICS_ROWS); // §5.2 Use 1: after the row loop (chapter 6 marks BOTH shadow rows through the extended map)
    { // Inspector card: selected option description + visual/cost meters
        string dt, dnote;
        int dvis, dcost;
        GraphicsRowDesc(graphicsSel, dt, dvis, dcost, dnote);
        UIRoundPlate(px0, 40 * L.s, px1, 146 * L.s, 10.0f * L.s, 0.80f, 0.16f, L.s);
        if (!dt.empty()) {
            float base = dvis >= 0 ? 118 * L.s : 93 * L.s;
            DrawFittedCentered(winW / 2.0f, base, 14, 12.0f,
                               (px1 - px0) - 64 * L.s, L.descLineH, 0, 0.86f, 0.86f, 0.80f, dt);
        }
        if (dvis >= 0) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            glColor4f(0.90f, 0.86f, 0.75f, OpA(0.08f));
            glBegin(GL_LINES);
                glVertex2f(px0 + 24 * L.s, 92 * L.s); glVertex2f(px1 - 24 * L.s, 92 * L.s);
            glEnd();
            glDisable(GL_BLEND);
            DrawMeter(L, winW / 2.0f - L.meterOff, UiString(UIS_METER_VISUAL), dvis, "", false);
            DrawMeter(L, winW / 2.0f + L.meterOff, UiString(UIS_METER_COST), dcost, dnote, true);
        }
    }
    if (PawnStatusView()[0]) // the shared status line shows on every menu page (the auto-play poll can set it while this page is open)
        DrawPawnStatusLine(winW / 2.0f, L.foot1Base + 26 * L.s, (L.rowHitX1[0] - L.rowHitX0[0]) + 16 * L.s);
    DrawPageFooter(L); // C13: plate-backed footer, contrast on every scene
    EndOverlay();
}

// ----------------------------- Tests screen + self-test driver -----------------------------
// The game tests itself: the driver plays real moves through
// the engine's own DoMove/Undo in a scratch game (the owner's
// game is snapshotted first and restored at the end), watches
// the shadow cache's cumulative counters, and puts a PASS/FAIL
// per check on this screen. Future systems add their checks to
// the same script instead of inventing a new ritual.

struct TestResult { string name; int verdict; string detail; }; // verdict: 1 pass, 2 fail, 3 skip
static vector<TestResult> g_testResults;
static bool g_testRunning = false;
static bool g_testFileOk = false;
static string g_testNow; // the step in flight, shown live

static float TestsRunY() { return winH * 0.66f; }
static float TestsBackY() { return TestsRunY() - 365.0f; } // the results area reserves a fixed eleven lines, so draw and mouse always agree

static int TestsRowAt(int mx, int my) {
    int hy = winH - my;
    if (mx < winW / 2 - 190 || mx > winW / 2 + 190) return -1;
    float runY = TestsRunY();
    if (hy >= runY - 9 && hy <= runY + 24) return 0;
    float intY = runY - 38;
    if (hy >= intY - 9 && hy <= intY + 24) return 1;
    float backY = TestsBackY();
    if (hy >= backY - 9 && hy <= backY + 24) return 2;
    return -1;
}

static void TestRecord(const string& name, int verdict, const string& detail) {
    TestResult r; r.name = name; r.verdict = verdict; r.detail = detail;
    g_testResults.push_back(r);
}

// --- the driver ---
enum TdPhase { TD_NONE, TD_WAIT_SETTLE, TD_AWAY, TD_CAMERA, TD_DONE };
static TdPhase g_tdPhase = TD_NONE;
static int g_tdStep = -1;
static int g_tdSuite = 0; // 0 = the shadow-cache core, 1 = integration
static float g_tdT = 0;
static int g_tdFrames = 0;
static int g_tdSettleQuota = 8; // rendered decisions to wait for after settling - verdict steps want 8, silent setup moves 2
static bool g_settleSeen = false;
static unsigned long long g_baseHits = 0, g_baseMiss = 0, g_baseViol = 0, g_settleHits = 0, g_settleDecisions = 0, g_baseWhy[6] = {0, 0, 0, 0, 0, 0};
static int g_savedScene = 0, g_savedShadows = 2, g_savedSceneShadow = 1; // no saved cache flag - the scene-0 cache is always on, there is nothing to save or force
static bool g_savedAnim = true, g_savedAi = false, g_savedPaused = false;
static float g_savedCam[6] = {0, 0, 0, 0, 0, 0}; // theta/phi/dist, current + target - the integration suite's camera step moves the view, and the owner's angle must come back exactly
static string g_testFileName = "test-results.txt"; // per-suite - the two runs never overwrite each other
static unsigned long long g_baseWrites = 0;
static bool g_pgnOk = false, g_reviewBoardOk = false;

static bool TestSettled() { return !anim.active && !capFlight.active; }

static bool TestPlayMove(int from, int to, int promo = 0) {
    vector<Move> legal = LegalMoves(state, state.wt);
    for (size_t i = 0; i < legal.size(); i++)
        if (legal[i].from == from && legal[i].to == to && (promo == 0 || legal[i].promo == promo)) { DoMove(legal[i], false); return true; }
    return false;
}

// The shared evidence for any move that flies a piece: the flight
// invalidated the cache (anim), no hit was served at the decision point
// while it flew (the scenes.cpp counter - a timer-sampled check
// could miss a flight's last frame), and hits resumed once the
// piece landed.
static void TestVerdictFlight(const string& name) {
    if (g_c0FlightHitViolations != g_baseViol) TestRecord(name, 2, "a hit was served mid-flight (decision-point counter)");
    else if (g_c0MissWhy[2] <= g_baseWhy[2]) TestRecord(name, 2, "no anim invalidation during the move");
    else if (g_c0HitsTotal <= g_settleHits + 3) TestRecord(name, 2, "no hits served after the move");
    else TestRecord(name, 1, "");
}

static void TestFinish() { // the single exit for every run - completion, timeout and abort all land here, so every restore lives here too
    settings.scene = g_savedScene; settings.shadows = g_savedShadows;
    settings.anim = g_savedAnim; settings.sceneshadow = g_savedSceneShadow;
    SaveSettingsOrStatus();
    GameSnapshotRestore();
    aiEnabled = g_savedAi; paused = g_savedPaused;
    camTheta = g_savedCam[0]; camPhi = g_savedCam[1]; camDist = g_savedCam[2];
    camThetaT = g_savedCam[3]; camPhiT = g_savedCam[4]; camDistT = g_savedCam[5];
    g_testFileName = (g_tdSuite == 1) ? "test-results-integration.txt" : "test-results.txt";
    FILE* f = fopen(g_testFileName.c_str(), "w"); // the file to paste back if a check ever fails - one per suite
    g_testFileOk = (f != NULL);
    if (f) {
        int passed = 0;
        for (size_t i = 0; i < g_testResults.size(); i++) if (g_testResults[i].verdict == 1) passed++;
        fprintf(f, "%s - %d of %d checks passed\n", g_tdSuite == 1 ? "Staunton integration tests" : "Staunton shadow-cache tests", passed, (int)g_testResults.size());
        for (size_t i = 0; i < g_testResults.size(); i++) {
            const TestResult& r = g_testResults[i];
            fprintf(f, "%s  %s%s%s\n", r.verdict == 1 ? "PASS" : r.verdict == 2 ? "FAIL" : "SKIP", r.name.c_str(),
                    r.detail.empty() ? "" : " - ", r.detail.c_str());
        }
        fclose(f);
    }
    g_testRunning = false; g_tdPhase = TD_DONE; g_testNow.clear();
    glutPostRedisplay();
}

static void TestBeginStep(int step);

// --- the integration suite ---
// The core script proves the cache's basic paths. This suite
// covers the rest by runtime, not by reasoning: a composed line
// containing an en-passant capture, a castle and a promotion,
// then Restart, a PGN load, review navigation, and a camera
// swing (which must NOT invalidate - the negative check).
struct TdLineMove { int from, to, promo, kind; }; // kind: 0 silent, 1 en passant, 2 castling, 3 promotion
static const TdLineMove TD_LINE[15] = {
    {52, 36, 0, 0},      // 1. e4
    {8, 16, 0, 0},       // 1... a6
    {36, 28, 0, 0},      // 2. e5
    {11, 27, 0, 0},      // 2... d5
    {28, 19, 0, 1},      // 3. exd6 en passant
    {12, 20, 0, 0},      // 3... e6
    {62, 45, 0, 0},      // 4. Nf3
    {9, 17, 0, 0},       // 4... b6
    {61, 34, 0, 0},      // 5. Bc4
    {17, 25, 0, 0},      // 5... b5
    {60, 62, 0, 2},      // 6. O-O
    {16, 24, 0, 0},      // 6... a5
    {19, 11, 0, 0},      // 7. d7 - which gives check: the pawn attacks e8
    {4, 12, 0, 0},       // 7... Ke7 - so Black's reply must answer the check before the pawn can promote
    {11, 2, QUEEN, 3},   // 8. dxc8=Q
};

static void TestBeginInteg(int step) {
    if (step == 100) { g_testNow = "Cache engages in scene 0"; g_tdPhase = TD_WAIT_SETTLE; return; }
    if (step >= 101 && step <= 115) {
        const TdLineMove& lm = TD_LINE[step - 101];
        g_testNow = "The special-moves line";
        g_tdSettleQuota = lm.kind ? 8 : 2;
        if (!TestPlayMove(lm.from, lm.to, lm.promo)) {
            if (lm.kind == 1) TestRecord("En passant invalidates the cache", 2, "the line broke before the capture");
            else if (lm.kind == 2) TestRecord("Castling invalidates the cache", 2, "the line broke before castling");
            else if (lm.kind == 3) TestRecord("Promotion invalidates the cache", 2, "the line broke before the promotion");
            else TestRecord("Special-moves line", 2, "a setup move was not legal");
            TestBeginStep(116); return;
        }
        g_tdPhase = TD_WAIT_SETTLE; return;
    }
    switch (step) {
        case 116: g_testNow = "Restart invalidates the cache"; Restart(); g_tdPhase = TD_WAIT_SETTLE; break;
        case 117: g_testNow = "PGN load invalidates the cache";
            g_pgnOk = ParsePGN("1. e4 e5 2. Nf3 Nc6 3. Bb5 a6") == PgnLoadResult::Loaded;
            g_tdPhase = TD_WAIT_SETTLE; break;
        case 118: g_testNow = "Review navigation invalidates the cache"; ReviewStep(-1); g_tdPhase = TD_WAIT_SETTLE; break;
        case 119: g_testNow = "Review navigation invalidates the cache";
            for (int i = 0; i < 24 && reviewing; i++) ReviewStep(1); // step forward until the engine exits review
            g_tdPhase = TD_WAIT_SETTLE; break;
        case 120: g_testNow = "Camera movement does not invalidate the cache";
            g_settleDecisions = g_c0HitsTotal + g_c0MissTotal;
            camThetaT += 50.0f; // a real swing through the game's own camera easing
            g_tdPhase = TD_CAMERA; break;
        default: TestFinish(); break;
    }
}

static void TestEvaluateInteg(int step) {
    bool hitsGrew = g_c0HitsTotal > g_settleHits + 3;
    if (step == 100) { TestBeginStep(101); return; }
    if (step >= 101 && step <= 115) {
        const TdLineMove& lm = TD_LINE[step - 101];
        if (lm.kind == 1) TestVerdictFlight("En passant invalidates the cache");
        else if (lm.kind == 2) TestVerdictFlight("Castling invalidates the cache");
        else if (lm.kind == 3) TestVerdictFlight("Promotion invalidates the cache");
        TestBeginStep(step + 1); return;
    }
    switch (step) {
        case 116:
            if (g_c0MissWhy[1] <= g_baseWhy[1]) TestRecord("Restart invalidates the cache", 2, "no board invalidation after restart");
            else if (!hitsGrew) TestRecord("Restart invalidates the cache", 2, "no hits served after restart");
            else TestRecord("Restart invalidates the cache", 1, "");
            TestBeginStep(117); break;
        case 117:
            if (!g_pgnOk) TestRecord("PGN load invalidates the cache", 2, "the prepared PGN did not load");
            else if ((int)moveLog.size() != 6) TestRecord("PGN load invalidates the cache", 2, "the loaded game has the wrong length");
            else if (g_c0MissWhy[1] <= g_baseWhy[1]) TestRecord("PGN load invalidates the cache", 2, "no board invalidation after the load");
            else if (!hitsGrew) TestRecord("PGN load invalidates the cache", 2, "no hits served after the load");
            else TestRecord("PGN load invalidates the cache", 1, "");
            TestBeginStep(118); break;
        case 118:
            g_reviewBoardOk = g_c0MissWhy[1] > g_baseWhy[1]; // stepping back showed an earlier board - the miss must have fired here; returning to live is judged at 119
            TestBeginStep(119); break;
        case 119:
            if (!g_reviewBoardOk) TestRecord("Review navigation invalidates the cache", 2, "no board invalidation when stepping back");
            else if (!hitsGrew) TestRecord("Review navigation invalidates the cache", 2, "no hits served after returning to live");
            else TestRecord("Review navigation invalidates the cache", 1, "");
            TestBeginStep(120); break;
    }
}

static void TestEvaluate(int step) {
    if (g_tdSuite == 1) { TestEvaluateInteg(step); return; }
    bool hitsGrew = g_c0HitsTotal > g_settleHits + 3; // the cache is serving again, not merely re-rendered once
    switch (step) {
        case 0:
            if (g_c0HitsTotal >= g_baseHits + 5 && g_c0MissTotal > 0) TestRecord("Cache engages in scene 0 and serves hits", 1, "");
            else TestRecord("Cache engages in scene 0 and serves hits", 2, "hits did not accumulate");
            TestBeginStep(1); break;
        case 1:
            TestVerdictFlight("A move invalidates the cache");
            TestBeginStep(2); break;
        case 2:
            TestBeginStep(3); break; // the silent setup move carries no verdict
        case 3:
            TestVerdictFlight("No cached frame is served while a capture flies");
            TestBeginStep(4); break;
        case 4:
            if (g_c0MissWhy[1] <= g_baseWhy[1]) TestRecord("Undo invalidates the cache", 2, "no board invalidation after undo");
            else if (!hitsGrew) TestRecord("Undo invalidates the cache", 2, "no hits served after undo");
            else TestRecord("Undo invalidates the cache", 1, "");
            TestBeginStep(5); break;
        case 5:
            if (g_c0MissWhy[4] <= g_baseWhy[4]) TestRecord("A scene switch overwrites the cache", 2, "no overwrite after the round-trip");
            else if (!hitsGrew) TestRecord("A scene switch overwrites the cache", 2, "no hits served after returning");
            else TestRecord("A scene switch overwrites the cache", 1, "");
            TestFinish(); break;
    }
}

static void TestBeginStep(int step) {
    g_tdStep = step; g_tdT = 0; g_tdFrames = 0; g_settleSeen = false;
    g_baseHits = g_c0HitsTotal; g_baseMiss = g_c0MissTotal; g_baseViol = g_c0FlightHitViolations;
    for (int i = 0; i < 6; i++) g_baseWhy[i] = g_c0MissWhy[i];
    g_tdSettleQuota = 8;
    if (g_tdSuite == 1) { TestBeginInteg(step); return; }
    switch (step) {
        case 0: g_testNow = "Cache engages in scene 0"; g_tdPhase = TD_WAIT_SETTLE; break;
        case 1: g_testNow = "A move invalidates the cache";
            if (!TestPlayMove(52, 36)) { TestRecord("A move invalidates the cache", 2, "e2-e4 was not legal"); TestBeginStep(2); return; } // e2 -> e4 (squares: row 0 is rank 8, so e2 = 6*8+4)
            g_tdPhase = TD_WAIT_SETTLE; break;
        case 2: g_testNow = "Setting up a capture";
            if (!TestPlayMove(11, 27)) { TestRecord("Capture setup", 2, "d7-d5 was not legal"); TestFinish(); return; } // d7 -> d5
            g_tdPhase = TD_WAIT_SETTLE; break;
        case 3: g_testNow = "A capture flies to the tray";
            if (!TestPlayMove(36, 27)) { TestRecord("No cached frame is served while a capture flies", 2, "e4xd5 was not legal"); TestBeginStep(4); return; } // e4 captures on d5
            g_tdPhase = TD_WAIT_SETTLE; break;
        case 4: g_testNow = "Undo invalidates the cache";
            Undo(); Undo(); // the capture and d5, back to just after e4 - instant, so the board reason is the one that must fire
            g_tdPhase = TD_WAIT_SETTLE; break;
        case 5: g_testNow = "A scene switch overwrites the cache";
            g_baseWrites = g_smWritesTotal;
            settings.scene = 1; // the Study renders into the same shared textures
            g_tdPhase = TD_AWAY; break;
        default: TestFinish(); break;
    }
}

static void TestDriverStart(int suite) {
    if (g_testRunning) return;
    g_testResults.clear(); g_testFileOk = false;
    g_tdSuite = suite;
    if (!settings.rich || !RichReady()) {
        TestRecord(suite == 1 ? "Integration tests" : "Shadow-cache tests", 3, "need the Rich renderer - switch it on in Graphics");
        glutPostRedisplay();
        return;
    }
    g_savedScene = settings.scene; g_savedShadows = settings.shadows;
    g_savedSceneShadow = settings.sceneshadow;
    g_savedAnim = settings.anim; g_savedAi = aiEnabled; g_savedPaused = paused;
    g_savedCam[0] = camTheta; g_savedCam[1] = camPhi; g_savedCam[2] = camDist;
    g_savedCam[3] = camThetaT; g_savedCam[4] = camPhiT; g_savedCam[5] = camDistT;
    GameSnapshotSave();
    settings.scene = 0; settings.shadows = 2; settings.anim = true; settings.sceneshadow = 1; // sceneshadow on so the Study really renders its map during the scene-switch step (the scene-0 cache needs no arming - it is always on)
    StartGame(false); // a fresh two-player scratch game - sets ui = UI_GAME...
    ui = UI_TESTS;    // ...but the sequence is watched from this screen
    g_testRunning = true;
    TestBeginStep(suite == 1 ? 100 : 0);
    glutPostRedisplay();
}

static void TestDriverTick(float dt) {
    if (!g_testRunning) return;
    // the flight invariant is not sampled here - it is counted
    // at the cache decision itself (g_c0FlightHitViolations in
    // scenes.cpp), because a tick sample can miss a flight's
    // last frame.
    g_tdT += dt; g_tdFrames++;
    if (g_tdT > 25.0f) { // no step may hang the screen: fail it and hand the game back
        TestRecord(g_testNow, 2, "timed out");
        TestFinish();
        return;
    }
    switch (g_tdPhase) {
        case TD_WAIT_SETTLE:
            if (TestSettled()) {
                // The settle window is counted in rendered frames (cache
                // decisions), not ticks - on a slow renderer ticks run far
                // ahead of frames, and the checks below are about frames.
                if (!g_settleSeen) { g_settleSeen = true; g_settleHits = g_c0HitsTotal; g_settleDecisions = g_c0HitsTotal + g_c0MissTotal; }
                else if ((g_c0HitsTotal + g_c0MissTotal) - g_settleDecisions >= (unsigned long long)g_tdSettleQuota) TestEvaluate(g_tdStep);
            }
            break;
        case TD_AWAY:
            if (g_smWritesTotal > g_baseWrites + 1) { // the Study has really rendered into the shared textures at least twice - counted in writes, not ticks, so a slow renderer cannot fake it
                settings.scene = 0;
                g_settleSeen = false; g_tdFrames = 0;
                g_tdPhase = TD_WAIT_SETTLE;
            }
            break;
        case TD_CAMERA:
            if ((g_c0HitsTotal + g_c0MissTotal) - g_settleDecisions >= 10) { // ten rendered frames of pure camera motion
                if (g_c0MissTotal != g_baseMiss) TestRecord("Camera movement does not invalidate the cache", 2, "a miss fired while the camera moved");
                else if (g_c0HitsTotal < g_baseHits + 5) TestRecord("Camera movement does not invalidate the cache", 2, "hits did not accumulate while the camera moved");
                else TestRecord("Camera movement does not invalidate the cache", 1, "");
                TestFinish();
            }
            break;
        default: break;
    }
}

void TestsBack() {
    if (g_testRunning) return; // a run is short and takes over the board - it always finishes first
    ui = (testsReturn == 1) ? UI_GAME : UI_MENU;
    glutPostRedisplay();
}

void TestsActivate() {
    if (g_testRunning) return;
    if (testsSel == 0) TestDriverStart(0);
    else if (testsSel == 1) TestDriverStart(1);
    else TestsBack();
}

void DrawTests() {
    void* big = GLUT_BITMAP_HELVETICA_18;
    void* small = GLUT_BITMAP_HELVETICA_12;
    BeginOverlay();
    Veil(0.62f);
    StrokeTextCentered(winW / 2.0f, winH * 0.76f, "TESTS", 0.34f, 0.98f, 0.95f, 0.85f, 2.0f);
    float runY = TestsRunY();
    string runLabel = g_testRunning ? "Running tests..." : (g_testResults.empty() ? "Run shadow-cache tests" : "Run shadow-cache tests again");
    if (!g_testRunning && testsSel == 0) { RowBar(winW / 2.0f, runY); TextCentered(winW / 2.0f, runY, runLabel, big, 1.0f, 0.98f, 0.92f); }
    else TextCentered(winW / 2.0f, runY, runLabel, big, 0.72f, 0.74f, 0.70f);
    float intY = runY - 38;
    if (!g_testRunning && testsSel == 1) { RowBar(winW / 2.0f, intY); TextCentered(winW / 2.0f, intY, "Run integration tests", big, 1.0f, 0.98f, 0.92f); }
    else TextCentered(winW / 2.0f, intY, "Run integration tests", big, 0.72f, 0.74f, 0.70f);
    char buf[224];
    static const char* why[6] = {"first", "board", "anim", "config", "overwritten", "resource"};
    snprintf(buf, sizeof(buf), "Scene-0 cache: on - hits %llu - misses %llu%s%s", g_c0HitsTotal, g_c0MissTotal,
             g_c0LastMiss >= 0 ? " - last miss: " : "", g_c0LastMiss >= 0 ? why[g_c0LastMiss] : ""); // always on - no switch exists
    TextCentered(winW / 2.0f, runY - 82, buf, small, 0.62f, 0.66f, 0.60f);
    if (settings.culltight == 1)
        snprintf(buf, sizeof(buf), "Tight culling: on - tested %llu - skipped %llu (%d%%)", g_cullTestedTotal, g_cullSkippedTotal,
                 g_cullTestedTotal ? (int)(100 * g_cullSkippedTotal / g_cullTestedTotal) : 0);
    else snprintf(buf, sizeof(buf), "Tight culling: off (switch it on in Graphics)");
    TextCentered(winW / 2.0f, runY - 100, buf, small, 0.62f, 0.66f, 0.60f);
    float y = runY - 136;
    if (g_testRunning) { TextCentered(winW / 2.0f, y, string("Now: ") + g_testNow + " ...", small, 0.88f, 0.88f, 0.84f); y -= 19; }
    for (size_t i = 0; i < g_testResults.size(); i++) {
        const TestResult& r = g_testResults[i];
        string line = string(r.verdict == 1 ? "PASS  " : r.verdict == 2 ? "FAIL  " : "SKIP  ") + r.name;
        if (!r.detail.empty()) line += " - " + r.detail;
        if (r.verdict == 1) TextCentered(winW / 2.0f, y, line, small, 0.45f, 0.90f, 0.50f);
        else if (r.verdict == 2) TextCentered(winW / 2.0f, y, line, small, 0.95f, 0.50f, 0.45f);
        else TextCentered(winW / 2.0f, y, line, small, 0.62f, 0.66f, 0.60f);
        y -= 19;
    }
    if (!g_testRunning && !g_testResults.empty()) {
        int passed = 0;
        for (size_t i = 0; i < g_testResults.size(); i++) if (g_testResults[i].verdict == 1) passed++;
        snprintf(buf, sizeof(buf), "%d of %d checks passed%s%s", passed, (int)g_testResults.size(), g_testFileOk ? " - saved to " : "", g_testFileOk ? g_testFileName.c_str() : "");
        TextCentered(winW / 2.0f, y - 6, buf, small, 0.88f, 0.88f, 0.84f);
    }
    float backY = TestsBackY();
    if (!g_testRunning && testsSel == 2) { RowBar(winW / 2.0f, backY); TextCentered(winW / 2.0f, backY, "Back", big, 1.0f, 0.98f, 0.92f); }
    else TextCentered(winW / 2.0f, backY, "Back", big, 0.72f, 0.74f, 0.70f);
    if (PawnStatusView()[0])
        DrawPawnStatusLine(winW / 2.0f, 58, winW - 32 * UiLayoutScale()); // the auto-save report shows here too (the poll runs behind this page); 58 sits between the footer (28) and the Back row
    TextCentered(winW / 2.0f, 28, g_testRunning ? "The game is playing itself behind this panel - please wait" : "Enter to choose - Esc to go back", small, 0.55f, 0.57f, 0.53f);
    EndOverlay();
}

void DrawPause() {
    PauseSyncSelection(); // identity may have flipped since last frame (C10)
    FadeScope fade(FadeOpacityFor(3));
    // pause uses the shell - same panel, same layout discipline;
    // the veil keeps its own 0.45. Heading and rows use the text
    // backend.
    BeginOverlay();
    Veil(0.45f);
    ShellLayout L = ComputeShellLayout(winW, winH, 2);
    ValidateShellLayout(2, L);
    ShellPanel(L);
    float cx = winW / 2.0f;
    UITextDrawCentered(cx, L.titleBase, 28, 1, 0.98f, 0.95f, 0.85f, 1.0f, RowVisual(UiString(UIS_PAUSE_TITLE)).c_str());
    for (int i = 0; i < PAUSE_ROWS; i++) {
        float y = L.rowBase[i];
        if (i == pauseSel && PauseRowActionable(i)) {
            ShellWash(L, y);
            UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 1.0f, 0.98f, 0.92f, 1.0f, RowVisual(PauseRowLabel(i)).c_str());
        } else if (!PauseRowActionable(i)) {
            // Information row: visibly not a button (C5).
            UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 0.58f, 0.58f, 0.54f, 1.0f, RowVisual(PauseRowLabel(i)).c_str());
        } else {
            UITextDrawCentered(cx, y, MENU_TEXT_SIZE, 0, 0.80f, 0.80f, 0.74f, 1.0f, RowVisual(PauseRowLabel(i)).c_str());
        }
    }
    EndOverlay();
}

// ----------------------------- input -----------------------------
// the board square under a pixel, or -1 (shared by clicks and hover)
int SquareAtPixel(int x, int y) {
    double modelview[16], projection[16];
    int viewport[4];
    if (!MarkersGetCapturedMatrices(modelview, projection, viewport)) {
        glGetDoublev(GL_MODELVIEW_MATRIX, modelview);
        glGetDoublev(GL_PROJECTION_MATRIX, projection);
        glGetIntegerv(GL_VIEWPORT, viewport);
    }
    double winY = viewport[3] - y;
    double x0, y0, z0, x1, y1, z1;
    gluUnProject(x, winY, 0.0, modelview, projection, viewport, &x0, &y0, &z0);
    gluUnProject(x, winY, 1.0, modelview, projection, viewport, &x1, &y1, &z1);
    if (y1 == y0) return -1;
    double t = -y0 / (y1 - y0);
    double hx = x0 + t * (x1 - x0);
    double hz = z0 + t * (z1 - z0);
    int col = (int)floor(hx + 4.0);
    int row = (int)floor(hz + 4.0);
    if (row < 0 || row > 7 || col < 0 || col > 7) return -1;
    return row * 8 + col;
}

void PickSquare(int x, int y) {
    if (ui != UI_GAME || paused) return;
    if (reviewing) return;
    if (gameOver || promoPending || anim.active) return;
    if (OnlineActive() && !OnlineHumanTurn()) return; // online: only the local player's own turn takes board input
    if (aiEnabled && state.wt == aiPlaysWhite) return;
    int sq = SquareAtPixel(x, y);
    if (sq < 0) return;

    if (selectedFrom == -1) {
        if (state.b[sq] != 0 && (state.b[sq] > 0) == state.wt) {
            for (size_t i = 0; i < currentLegal.size(); i++)
                if (currentLegal[i].from == sq) { selectedFrom = sq; break; }
        }
    } else if (sq == selectedFrom) {
        selectedFrom = -1;
    } else {
        bool has = false, isPromo = false;
        Move found = Mk(0, 0);
        for (size_t i = 0; i < currentLegal.size(); i++) {
            if (currentLegal[i].from == selectedFrom && currentLegal[i].to == sq) {
                has = true; found = currentLegal[i];
                if (currentLegal[i].promo != 0) isPromo = true;
                break;
            }
        }
        if (has) {
            if (isPromo) { promoPending = true; promoFrom = selectedFrom; promoTo = sq; }
            else if (OnlineActive()) OnlineLocalMove(found.from, found.to, found.promo); // online: host commits it, joiner proposes it
            else DoMove(found, false, PAWN_SRC_PLAYER); // the live input path: the player's own move (the Guider's notes tag it so)
        } else if (state.b[sq] != 0 && (state.b[sq] > 0) == state.wt) {
            for (size_t i = 0; i < currentLegal.size(); i++)
                if (currentLegal[i].from == sq) { selectedFrom = sq; break; }
        }
    }
    glutPostRedisplay();
}

void OnMouse(int button, int state_, int x, int y) {
    if (ResConfirmActive()) {
        leftDown = false; dragging = false;
        if (ResConfirmPhase() == 2 && button == GLUT_LEFT_BUTTON && state_ == GLUT_UP) {
            ResConfirmLayout L = ComputeResConfirmLayout(winW, winH);
            int hit = ResConfirmHit(L, (float)x, (float)(winH - y));
            if (hit == 0) { resConfirmHover = -1; ResConfirmAnswer(true); }
            else if (hit == 1) { resConfirmHover = -1; ResConfirmAnswer(false); }
        }
        return;
    }
    if (ResNoticeActive()) {
        leftDown = false; dragging = false;
        if (button == GLUT_LEFT_BUTTON && state_ == GLUT_UP) {
            vector<string> lines;
            WrapSubtitleLines(ResNoticeText(), winW, winH, lines);
            if (ResNoticeOkHit((float)x, (float)(winH - y), (int)lines.size())) {
                resConfirmHover = -1;
                ResNoticeDismiss();
            }
        }
        return;
    }
    KickTimer();
    PawnNoteInput(glutGet(GLUT_ELAPSED_TIME)); // any real input resets the Pawn's long-idle clock
    if (button == 3 && state_ == GLUT_DOWN) {
        camDistT -= 1.0f * CamFactor(); if (camDistT < 6.0f) camDistT = 6.0f;
        glutPostRedisplay(); return;
    }
    if (button == 4 && state_ == GLUT_DOWN) {
        camDistT += 1.0f * CamFactor(); if (camDistT > 25.0f) camDistT = 25.0f;
        glutPostRedisplay(); return;
    }
    if (button != GLUT_LEFT_BUTTON) return;
    if (state_ == GLUT_DOWN) {
        leftDown = true; dragging = false;
        pressX = x; pressY = y; lastX = x; lastY = y;
    } else if (state_ == GLUT_UP) {
        if (leftDown && !dragging) {
            if (ui == UI_MENU) {
                // hit-testing consumes the shell layout - the
                // same rects DrawMenu draws from
                float gy = (float)(winH - y);
                ShellLayout L = ComputeShellLayout(winW, winH, MenuShellKind());
                if (menuPage == MenuPage::Main && PawnClickAt((float)x, gy)) { leftDown = false; dragging = false; return; } // the Pawn's own regions first - they never overlap a menu target
                if (menuPage == MenuPage::Main) {
                    // the music control is hit-tested before the cards and rows
                    int mz = MusicControlAt(L, (float)x, gy);
                    if (mz >= 0) {
                        CentreArmReset();
                        if (mainMenuSel != MAIN_MUSIC_STOP) { mainMenuSel = MAIN_MUSIC_STOP; PawnNoteMainSelectionChanged(); } // a click that moves the selection restarts the Quit dwell at the change (Stage 3 fix round)
                        if (mz == 3) MusicAutoToggle(); // the caption row toggles auto-play
                        else MusicStepTrack(mz == 0 ? -1 : 1);
                        leftDown = false; dragging = false;
                        return;
                    }
                    int card = ShellCardAt(L, (float)x, gy);
                    if (card >= 0) { CentreArmReset(); if (mainMenuSel != 0) PawnNoteMainSelectionChanged(); mainMenuSel = 0; MenuSetLook(card == 1); leftDown = false; dragging = false; return; }
                    if (card == -2) { CentreArmReset(); if (mainMenuSel != 0) PawnNoteMainSelectionChanged(); mainMenuSel = 0; leftDown = false; dragging = false; return; } // the gap: focus only
                }
                int stop = MenuStopAt(L, (float)x, gy); // shared hover/click hit (C5)
                if (stop >= 0) {
                    if (MenuSelRef() != stop) { LeaveDisarm(); PawnNoteMainSelectionChanged(); } // a click that moves the selection restarts the Quit dwell at the change (Stage 3 fix round)
                    MenuSelRef() = stop;
                    if (menuPage == MenuPage::Online) OnlineSyncSelection();
                    // Setting/edit rows: arrow zones adjust at
                    // once; the centre needs the C9 two-step
                    // (first click focuses - even if already
                    // selected - second adjusts/opens).
                    bool centreRow = MenuRowIsSetting(stop) ||
                        (menuPage == MenuPage::Online &&
                         (OnlineRowIdAt(stop) == ON_NAME || OnlineRowIdAt(stop) == ON_CODE_EDIT ||
                          OnlineRowIdAt(stop) == ON_PUBIP));
                    if (centreRow) {
                        float lc, rc;
                        MenuArrowCentres(winW / 2.0f, MenuRowLabel(stop), lc, rc); // the menu's arrows are hit-tested on the menu text metrics, matching DrawMenuSettingRow
                        float tol = 26.0f * (UiLayoutScale()); // the historical 52-ref-px-wide target, scaled with the layout
                        if (MenuRowIsSetting(stop) && fabsf((float)x - lc) <= tol) { CentreArmReset(); MenuAdjust(-1); }
                        else if (MenuRowIsSetting(stop) && fabsf((float)x - rc) <= tol) { CentreArmReset(); MenuAdjust(1); }
                        else {
                            int surface = menuPage == MenuPage::Online ? 2 : 1;
                            int id = menuPage == MenuPage::Online ? OnlineRowIdAt(stop) : stop;
                            if (CentreClickGate(surface, id)) {
                                gCentreGateApproved = true;
                                if (menuPage == MenuPage::Online) OnlineActivate();
                                else MenuAdjust(1);
                                gCentreGateApproved = false;
                            }
                        }
                    } else { CentreArmReset(); MenuActivate(); }
                } else CentreArmReset();
                leftDown = false; dragging = false;
                return;
            }
            if (ui == UI_CONTROLS) {
                CentreArmReset();
                ui = (controlsReturn == 1) ? UI_GAME : UI_MENU;
                glutPostRedisplay();
                leftDown = false; dragging = false;
                return;
            }
            if (ui == UI_SETTINGS) {
                if (PawnClickAt((float)x, (float)(winH - y))) { leftDown = false; dragging = false; return; } // the Guider's own regions on the family pages first (Phase 3) - a click on him never reaches a row
                SettingsLayout L = ComputeSettingsLayout(winW, winH, 0);
                int r = PageRowAt(L, (float)x, (float)(winH - y));
                if (r >= 0) {
                    settingsSel = r;
                    PawnNoteSettingsFocus(UI_SETTINGS, r); // a click selects before it acts: the focus lands first
                    if (r == SETTINGS_ROWS - 1) { CentreArmReset(); SettingsBack(); }
                    else if (r == 8) { CentreArmReset(); PawnSettingsRowActivate(8); } // the Reset row is a button: a click anywhere on it invokes the action
                    else if (r == 9) {
                        // the tour row is a button too (Start / Resume / End tour / Replay), with one twist: while a tour is in progress its arrows flip the presented Resume/End choice instead of running it
                        CentreArmReset(); // button row: immediate, never centre-armed
                        if (PawnSettingsRowAdjustable(9) && (float)x >= L.rowActL0[r] && (float)x <= L.rowActL1[r]) SettingsAdjust(-1);
                        else if (PawnSettingsRowAdjustable(9) && (float)x >= L.rowActR0[r] && (float)x <= L.rowActR1[r]) SettingsAdjust(1);
                        else PawnSettingsRowActivate(9);
                    }
                    else if (r == 10) {
                        // the guide row is the same kind of button (Start / Resume / End guide / Replay), with the same arrow twist while a guide is in progress
                        CentreArmReset();
                        if (PawnSettingsRowAdjustable(10) && (float)x >= L.rowActL0[r] && (float)x <= L.rowActL1[r]) SettingsAdjust(-1);
                        else if (PawnSettingsRowAdjustable(10) && (float)x >= L.rowActR0[r] && (float)x <= L.rowActR1[r]) SettingsAdjust(1);
                        else PawnSettingsRowActivate(10);
                    }
                    else {
                        // Arrow rects adjust at once; the centre
                        // is the C9 two-step (focus, then adjust).
                        if ((float)x >= L.rowActL0[r] && (float)x <= L.rowActL1[r]) { CentreArmReset(); SettingsAdjust(-1); }
                        else if ((float)x >= L.rowActR0[r] && (float)x <= L.rowActR1[r]) { CentreArmReset(); SettingsAdjust(1); }
                        else if (CentreClickGate(3, r)) {
                            gCentreGateApproved = true; SettingsAdjust(1); gCentreGateApproved = false;
                        }
                    }
                }
                leftDown = false; dragging = false;
                return;
            }
            if (ui == UI_GRAPHICS) {
                if (PawnClickAt((float)x, (float)(winH - y))) { leftDown = false; dragging = false; return; } // the Guider's own regions on the family pages first (Phase 3)
                SettingsLayout L = ComputeSettingsLayout(winW, winH, 1);
                int r = PageRowAt(L, (float)x, (float)(winH - y));
                if (r >= 0) {
                    graphicsSel = r;
                    PawnNoteSettingsFocus(UI_GRAPHICS, r); // a click selects before it acts: the focus lands first
                    if (r == GRAPHICS_ROWS - 1) { CentreArmReset(); GraphicsBack(); }
                    else if (r == 18) {
                        // the guide row is a button (Start / Resume / End guide / Replay), with the Settings guide row's arrow twist while a guide is in progress
                        CentreArmReset(); // button row: immediate
                        if (PawnGraphicsRowAdjustable() && (float)x >= L.rowActL0[r] && (float)x <= L.rowActL1[r]) GraphicsAdjust(-1);
                        else if (PawnGraphicsRowAdjustable() && (float)x >= L.rowActR0[r] && (float)x <= L.rowActR1[r]) GraphicsAdjust(1);
                        else PawnGraphicsRowActivate();
                    }
                    else {
                        if ((float)x >= L.rowActL0[r] && (float)x <= L.rowActL1[r]) { CentreArmReset(); GraphicsAdjust(-1); }
                        else if ((float)x >= L.rowActR0[r] && (float)x <= L.rowActR1[r]) { CentreArmReset(); GraphicsAdjust(1); }
                        else if (CentreClickGate(4, r)) {
                            gCentreGateApproved = true; GraphicsAdjust(1); gCentreGateApproved = false;
                        }
                    }
                }
                leftDown = false; dragging = false;
                return;
            }
            if (ui == UI_TESTS) {
                int r = TestsRowAt(x, y);
                if (r >= 0) { testsSel = r; TestsActivate(); }
                leftDown = false; dragging = false;
                return;
            }
            if (PawnClickAt((float)x, (float)(winH - y))) { leftDown = false; dragging = false; return; } // the Guider's own regions on the game page during the tour (his bubble, his corner): consumed ahead of the pause menu and the board; his gate inside pawn.cpp keeps every other game click untouched
            if (paused) {
                ShellLayout L = ComputeShellLayout(winW, winH, 2);
                int stop = PauseStopAt(L, (float)x, (float)(winH - y)); // shared hover/click hit (C5)
                if (stop >= 0) {
                    if (stop != pauseSel) LeaveDisarm();  // focus move
                    pauseSel = stop; PauseSyncSelection(); PauseActivate();
                }
                leftDown = false; dragging = false;
                return;
            }
            if (promoPending) {
                PromoLayout P = ComputePromoLayout(winW, winH);
                for (int i = 0; i < 4; i++) {
                    int bx = P.CellX(i);
                    if (x >= bx && x < bx + P.cell && y >= P.topY && y < P.topY + P.cell) {
                        for (size_t j = 0; j < currentLegal.size(); j++) {
                            if (currentLegal[j].from == promoFrom && currentLegal[j].to == promoTo
                                && currentLegal[j].promo == PromoPieceCode(i)) {
                                if (OnlineActive()) OnlineLocalMove(currentLegal[j].from, currentLegal[j].to, currentLegal[j].promo);
                                else DoMove(currentLegal[j], false, PAWN_SRC_PLAYER); // the player's own move, promotion picker included
                                break;
                            }
                        }
                        break;
                    }
                }
            } else {
                PickSquare(x, y);
            }
        }
        leftDown = false; dragging = false;
    }
}

void OnPassiveMotion(int x, int y) {
    KickTimer();
    PawnNoteInput(glutGet(GLUT_ELAPSED_TIME));
    if (ResConfirmActive()) {
        if (ResConfirmPhase() == 2) {
            ResConfirmLayout L = ComputeResConfirmLayout(winW, winH);
            int hov = ResConfirmHit(L, (float)x, (float)(winH - y));
            if (hov != resConfirmHover) { resConfirmHover = hov; glutPostRedisplay(); }
        }
        return;
    }
    if (ResNoticeActive()) {
        vector<string> lines;
        WrapSubtitleLines(ResNoticeText(), winW, winH, lines);
        int hov = ResNoticeOkHit((float)x, (float)(winH - y), (int)lines.size()) ? 0 : -1;
        if (hov != resConfirmHover) { resConfirmHover = hov; glutPostRedisplay(); }
        return;
    }
    if (ui == UI_MENU) {
        float gy = (float)(winH - y);
        ShellLayout L = ComputeShellLayout(winW, winH, MenuShellKind());
        int target = -1;
        if (menuPage == MenuPage::Main && MusicControlAt(L, (float)x, gy) >= 0) target = MAIN_MUSIC_STOP; // hover focuses the switcher
        else if (menuPage == MenuPage::Main && ShellCardAt(L, (float)x, gy) != -1) target = 0;
        else { int st = MenuStopAt(L, (float)x, gy); if (st >= 0) target = st; } // shared hover/click hit (C5): empty/info tiles focus nothing
        if (target != MenuSelRef()) CentreArmReset(); // hover onto a different row (or off rows) disarms C9
        if (target >= 0 && target != MenuSelRef()) { MenuSelRef() = target; if (menuPage == MenuPage::Online) OnlineSyncSelection(); LeaveDisarm(); PawnNoteMainSelectionChanged(); glutPostRedisplay(); } // hover changed the selection: the Quit dwell restarts at the change (Stage 3 fix round)
    } else if (ui == UI_GAME && paused) {
        ShellLayout L = ComputeShellLayout(winW, winH, 2);
        int st = PauseStopAt(L, (float)x, (float)(winH - y));
        if (st >= 0 && st != pauseSel) { pauseSel = st; PauseSyncSelection(); LeaveDisarm(); glutPostRedisplay(); }
    } else if (ui == UI_SETTINGS) {
        SettingsLayout L = ComputeSettingsLayout(winW, winH, 0);
        int r = PageRowAt(L, (float)x, (float)(winH - y));
        if (r != settingsSel) CentreArmReset();
        if (r >= 0 && r != settingsSel) { settingsSel = r; PawnNoteSettingsFocus(UI_SETTINGS, r); glutPostRedisplay(); } // hover is a focus path too
    } else if (ui == UI_GRAPHICS) {
        SettingsLayout L = ComputeSettingsLayout(winW, winH, 1);
        int r = PageRowAt(L, (float)x, (float)(winH - y));
        if (r != graphicsSel) CentreArmReset();
        if (r >= 0 && r != graphicsSel) { graphicsSel = r; PawnNoteSettingsFocus(UI_GRAPHICS, r); glutPostRedisplay(); } // hover is a focus path too
    } else if (ui == UI_TESTS) {
        int r = TestsRowAt(x, y);
        if (r >= 0 && r != testsSel) { testsSel = r; glutPostRedisplay(); }
    }
    if (ui == UI_GAME && !paused) {
        if (promoPending) { // the picker owns the pointer - the board's hover square must not move under it; picker hover clears when the pointer leaves
            PromoLayout P = ComputePromoLayout(winW, winH);
            int hov = -1;
            for (int i = 0; i < 4; i++) { int bx = P.CellX(i); if (x >= bx && x < bx + P.cell && y >= P.topY && y < P.topY + P.cell) hov = i; }
            if (hov != promoHover) { promoHover = hov; glutPostRedisplay(); }
        } else {
            int sq = SquareAtPixel(x, y);
            if (sq != hoverSq) { hoverSq = sq; glutPostRedisplay(); }
        }
    }
}

void OnMotion(int x, int y) {
    KickTimer();
    PawnNoteInput(glutGet(GLUT_ELAPSED_TIME));
    if (!leftDown) return;
    if (!dragging && (abs(x - pressX) > 5 || abs(y - pressY) > 5)) dragging = true;
    if (dragging) {
        camThetaT -= (x - lastX) * 0.4f * CamFactor();
        camPhiT -= (y - lastY) * 0.4f * CamFactor();
        if (camPhiT < 10.0f) camPhiT = 10.0f;
        float phiMax = settings.cine ? 40.0f : 85.0f; // cinematic stays low
        if (camPhiT > phiMax) camPhiT = phiMax;
        glutPostRedisplay();
    }
    lastX = x; lastY = y;
}

void OnKeyboard(unsigned char key, int, int) {
    if (ResConfirmActive()) { // the confirmation is modal from the moment the transaction opens (verification included) - only Enter and Esc exist until it resolves
        if (key == 13 || key == '\r') ResConfirmAnswer(true);
        else if (key == 27) ResConfirmAnswer(false);
        return;
    }
    if (ResNoticeActive()) {
        if (key == 13 || key == '\r' || key == 27 || key == ' ') { resConfirmHover = -1; ResNoticeDismiss(); }
        return;
    }
    KickTimer();
    PawnNoteInput(glutGet(GLUT_ELAPSED_TIME));
    if (ui == UI_CONTROLS) {
        // 3B-interaction: only Esc/Enter/Space close Controls;
        // any other key (a stray letter, M, an arrow's companion)
        // is ignored instead of dismissing the page unread.
        if (key == 27 || key == 13 || key == '\r' || key == ' ') {
            CentreArmReset();
            ui = (controlsReturn == 1) ? UI_GAME : UI_MENU;
            glutPostRedisplay();
        }
        return;
    }
    if (ui == UI_MENU) {
        if (menuPage == MenuPage::Online && OnlineEditKey(key)) return;
        // Esc-to-main, except while an online session is live:
        // Esc must never hide a session under the main menu
        // (Batch 1A, audit H4) - Cancel/Leave is the way out.
        if (key == 27 && menuPage == MenuPage::Online && LeaveConfirmArmed()) { LeaveDisarm(); glutPostRedisplay(); }
        else if (key == 27 && (menuPage == MenuPage::NewGame ||
                          (menuPage == MenuPage::Online && !OnlineSessionActive()))) { CentreArmReset(); menuPage = MenuPage::Main; glutPostRedisplay(); }
        else if (key == 13 || key == ' ') MenuActivate();
        else if (tolower(key) == 'm') { if (!MusicToggle()) PawnStatusPost(POST_MUSIC_NO_RESPONSE); else { PawnStatusDismissIfPost(POST_MUSIC_NO_RESPONSE); PawnNoteMusicToggled(PAWN_SRC_PLAYER); } } // the note is reported here too, for one uniform seam - pawn.cpp itself decides that a menu toggle never completes the tour's music beat (that one is the in-game toggle only)
        else if (tolower(key) == 'a' && menuPage == MenuPage::Main && mainMenuSel == MAIN_MUSIC_STOP) MusicAutoToggle(); // A toggles auto-play while the switcher is focused
        return;
    }
    if (ui == UI_SETTINGS) {
        if (key == 27) SettingsBack();
        else if (key == 13 || key == ' ') SettingsActivate();
        return;
    }
    if (ui == UI_GRAPHICS) {
        if (key == 27) GraphicsBack();
        else if (key == 13 || key == ' ') GraphicsActivate();
        return;
    }
    if (ui == UI_TESTS) {
        if (key == 27) TestsBack();
        else if (key == 13 || key == ' ') TestsActivate();
        return;
    }
    if (key == 27) {
        if (paused && LeaveConfirmArmed()) {
            LeaveDisarm();  // Esc cancels the confirmation,
                            // pause stays up (1D D3)
        } else if (!promoPending) {
            LeaveDisarm();
            paused = !paused; pauseSel = 0;
        }
        glutPostRedisplay();
        return;
    }
    if (paused) {
        if (key == 13 || key == ' ') PauseActivate();
        return;
    }
    if (tolower(key) == 'm') { if (!MusicToggle()) SetGameStatus(GS_MUSIC_NO_RESPONSE); else PawnNoteMusicToggled(PAWN_SRC_PLAYER); return; } // the game status is the HUD's line - the menu status is never drawn in game; the Guider's note fires only on a toggle that actually happened
    if (key == '\t') { settings.panel = !settings.panel; SaveSettingsOrStatus(); glutPostRedisplay(); return; }
    if (tolower(key) == 'v') { settings.cine = !settings.cine; ApplyCinematic(); SaveSettingsOrStatus(); glutPostRedisplay(); return; }
    if (promoPending) {
        int promo = PromoPieceForKey(tolower(key));
        if (promo != 0) {
            for (size_t i = 0; i < currentLegal.size(); i++) {
                if (currentLegal[i].from == promoFrom && currentLegal[i].to == promoTo
                    && currentLegal[i].promo == promo) {
                    if (OnlineActive()) OnlineLocalMove(currentLegal[i].from, currentLegal[i].to, currentLegal[i].promo);
                    else DoMove(currentLegal[i], false, PAWN_SRC_PLAYER); // the player's own move, promotion key included
                    break;
                }
            }
        }
        return;
    }
    char k = tolower(key);
    if (k != 'x') resignArmed = false;
    if (reviewing) {
        if (k == 'u') Undo();
        else if (k == 't') { themeIndex = (themeIndex + 1) % THEME_COUNT; glutPostRedisplay(); }
    else if (k == 'b') { settings.scene = (settings.scene + 1) % SCENE_COUNT; SceneOverrideClear(); SaveSettingsOrStatus(); glutPostRedisplay(); }
        else if (k == 'f') { camThetaT += 180.0f; glutPostRedisplay(); }
        else if (k == 'n' && gameOver) { Restart(); PawnNoteFreshGame(); } // the recorder's note rides every user-facing fresh-game action (Stage 3's caller audit) - the review branch's N included
        return;
    }
    if (k == 'u') Undo();
    else if (k == 'x') Resign();
    else if (k == 'd') OfferDraw();
    else if (k == 'n') { if (gameOver) { Restart(); PawnNoteFreshGame(); } }
    else if (k == 'r') { Restart(); PawnNoteFreshGame(); }
    else if (k == 'f') { camThetaT += 180.0f; glutPostRedisplay(); }
    else if (k == 'h') ShowHint();
    else if (k == 'a') {
        if (OnlineSessionActive()) { SetGameStatus(GS_ONLINE_LOCKED); glutPostRedisplay(); return; }
        aiEnabled = !aiEnabled;
        if (aiEnabled && !gameOver && state.wt == aiPlaysWhite) { aiPending = true; aiWait = 0.0f; }
        glutPostRedisplay();
    }
    else if (k == 'c') {
        if (OnlineSessionActive()) { SetGameStatus(GS_ONLINE_LOCKED); glutPostRedisplay(); return; }
        aiPlaysWhite = !aiPlaysWhite;
        if (aiEnabled && !gameOver && state.wt == aiPlaysWhite) { aiPending = true; aiWait = 0.0f; }
        glutPostRedisplay();
    }
    else if (k == 't') { themeIndex = (themeIndex + 1) % THEME_COUNT; glutPostRedisplay(); }
    else if (k == 'b') { settings.scene = (settings.scene + 1) % SCENE_COUNT; SceneOverrideClear(); SaveSettingsOrStatus(); PawnNoteSceneChanged(); glutPostRedisplay(); } // the Guider's scene beat counts the in-game room change itself (review-mode B above never reaches this line)
    else if (k == 'k') {
        if (OnlineSessionActive()) { SetGameStatus(GS_ONLINE_LOCKED); glutPostRedisplay(); return; }
        tcIndex = (tcIndex + 1) % TC_COUNT;
        if (!started || gameOver) {
            Restart();
            PawnNoteFreshGame(); // only the restarting branch is a fresh game; the "next game" branch leaves the recorder on the current one
            SetGameStatus(GS_TC_SET); gameStatus.payload.tcIndex = tcIndex;
        } else {
            SetGameStatus(GS_TC_NEXT_GAME); gameStatus.payload.tcIndex = tcIndex;
        }
        glutPostRedisplay();
    }
    else if (k == 'p') SavePGN();
    else if (k == 'l') {
        if (OnlineSessionActive()) { SetGameStatus(GS_ONLINE_LOCKED); glutPostRedisplay(); }
        else {
            // Batch 2B (D6): keyboard load preserves the AI
            // setting (the menu contract differs); ParsePGN's
            // commit re-arms aiPending when the AI is to move in
            // the loaded game, and a failure changes nothing
            PgnLoadResult loadResult = LoadPGN();
            (void)loadResult; // the typed result's status already carries the news
        }
    }
    else if (key == '1' || key == '2' || key == '3') {
        if (OnlineSessionActive()) { SetGameStatus(GS_ONLINE_LOCKED); glutPostRedisplay(); return; }
        aiLevel = key - '1'; glutPostRedisplay();
    }
}

void OnSpecial(int key, int, int) {
    if (ResConfirmActive() || ResNoticeActive()) return; // modal - no special key (F11 included) acts during a confirmation/notice
    KickTimer();
    PawnNoteInput(glutGet(GLUT_ELAPSED_TIME));
    // C8: while a text edit is open, every special key is
    // swallowed - arrows must not navigate/adjust under the
    // edit and F11 must not toggle fullscreen mid-type.
    if (ui == UI_MENU && menuPage == MenuPage::Online && editField >= 0) return;
    if (key == GLUT_KEY_F11) { CentreArmReset(); ToggleFullscreen(); return; }
    if (ui == UI_MENU) {
        if (menuPage == MenuPage::Online) OnlineSyncSelection();
        int stops = MenuStopCount();
        int& sel = MenuSelRef();
        CentreArmReset(); // keyboard navigation/adjust disarms C9
        if (key == GLUT_KEY_UP || key == GLUT_KEY_DOWN) {
            int dir = key == GLUT_KEY_UP ? -1 : 1;
            // Cycle visible actionable stops only (C5): status/
            // peer rows and tiles past the Online row list are
            // skipped, never landed on.
            for (int step = 0; step < stops; step++) {
                sel = (sel + dir + stops) % stops;
                if (MenuStopActionable(sel)) break;
            }
            if (menuPage == MenuPage::Online) OnlineSyncSelection();
            LeaveDisarm(); PawnNoteMainSelectionChanged(); // the selection changed at the keypress itself: the Quit dwell restarts here, not at the next tick's sample (Stage 3 fix round)
        }
        else if (key == GLUT_KEY_LEFT) { if (menuPage == MenuPage::Main ? (sel == 0 || sel == MAIN_MUSIC_STOP) : MenuRowIsSetting(sel)) MenuAdjust(-1); }
        else if (key == GLUT_KEY_RIGHT) { if (menuPage == MenuPage::Main ? (sel == 0 || sel == MAIN_MUSIC_STOP) : MenuRowIsSetting(sel)) MenuAdjust(1); }
        glutPostRedisplay();
        return;
    }
    if (ui == UI_GAME && paused) {
        PauseSyncSelection();
        CentreArmReset();
        if (key == GLUT_KEY_UP || key == GLUT_KEY_DOWN) {
            int dir = key == GLUT_KEY_UP ? -1 : 1;
            for (int step = 0; step < PAUSE_ROWS; step++) {
                pauseSel = (pauseSel + dir + PAUSE_ROWS) % PAUSE_ROWS;
                if (PauseRowActionable(pauseSel)) break;
            }
            PauseSyncSelection();
            LeaveDisarm();
        }
        glutPostRedisplay();
        return;
    }
    if (ui == UI_SETTINGS) {
        CentreArmReset();
        if (key == GLUT_KEY_UP) { settingsSel = (settingsSel + SETTINGS_ROWS - 1) % SETTINGS_ROWS; PawnNoteSettingsFocus(UI_SETTINGS, settingsSel); }
        else if (key == GLUT_KEY_DOWN) { settingsSel = (settingsSel + 1) % SETTINGS_ROWS; PawnNoteSettingsFocus(UI_SETTINGS, settingsSel); }
        else if (key == GLUT_KEY_LEFT) SettingsAdjust(-1);
        else if (key == GLUT_KEY_RIGHT) SettingsAdjust(1);
        glutPostRedisplay();
        return;
    }
    if (ui == UI_GRAPHICS) {
        const int* gfxOrder = GFX_ORDER; // the one shared order (Batch 4A)
        CentreArmReset();
        int pos = 0;
        for (int k = 0; k < GRAPHICS_ROWS; k++) if (gfxOrder[k] == graphicsSel) { pos = k; break; }
        if (key == GLUT_KEY_UP) { graphicsSel = gfxOrder[(pos + GRAPHICS_ROWS - 1) % GRAPHICS_ROWS]; PawnNoteSettingsFocus(UI_GRAPHICS, graphicsSel); }
        else if (key == GLUT_KEY_DOWN) { graphicsSel = gfxOrder[(pos + 1) % GRAPHICS_ROWS]; PawnNoteSettingsFocus(UI_GRAPHICS, graphicsSel); }
        else if (key == GLUT_KEY_LEFT) GraphicsAdjust(-1);
        else if (key == GLUT_KEY_RIGHT) GraphicsAdjust(1);
        glutPostRedisplay();
        return;
    }
    if (ui == UI_TESTS) { // the selectable rows - arrows cycle them (three)
        if (key == GLUT_KEY_UP) testsSel = (testsSel + 2) % 3;
        else if (key == GLUT_KEY_DOWN) testsSel = (testsSel + 1) % 3;
        glutPostRedisplay();
        return;
    }
    if (ui != UI_GAME) return;
    if (key == GLUT_KEY_LEFT) ReviewStep(-1);
    else if (key == GLUT_KEY_RIGHT) ReviewStep(1);
}

void OnTimer(int);
void OnWindowStatus(int status) {
    if (status == GLUT_FULLY_RETAINED || status == GLUT_PARTIALLY_RETAINED) {
        KickTimer();
        glutPostRedisplay();
    }
}

void OnEntry(int state_) {
    KickTimer();
    if (state_ == GLUT_ENTERED) glutPostRedisplay();
}

// If the one-shot timer chain ever dies (it can when the window
// loses focus to another app), any sign of life - a repaint, the
// mouse moving over the window, a key, regaining focus - restarts
// it. A healthy chain ticks every 16 ms, so this only fires when
// the chain is truly dead.
static int g_timerGen = 0;

void KickTimer() {
    int now = glutGet(GLUT_ELAPSED_TIME);
    if (lastTickMs != 0 && now - lastTickMs > 150) OnTimer(g_timerGen);
}

void OnIdle() {
    // Watchdog: if the timer chain ever stalls (the Alt-Tab freeze),
    // restart it. A healthy chain ticks every ~16 ms and never trips this.
    KickTimer();
    // Above the 60 cap, the 16 ms timer chain cannot post draws
    // fast enough for DisplayAll's frame gate to admit them - the
    // gate can only skip draws, never create them, so 120 and
    // Unlimited would sit at the chain's ~62 posts/s until input
    // events posted extras (the rate only moved while the camera
    // moved). Idle posts supply the missing draws: the gate still
    // thins them to the 120 cap, and Unlimited draws continuously
    // - the same pattern the benchmark's idle uses. Solo mode
    // steps its frames deliberately and is left alone; bench mode
    // never registers this callback at all.
    if (settings.fpscap != 0 && soloIdx < 0) glutPostRedisplay();
}

void OnTimer(int gen) {
    if (gen != g_timerGen) return; // stale callback from before a KickTimer restart
    ++g_timerGen;
    int now = glutGet(GLUT_ELAPSED_TIME);
    float realDt = (lastTickMs == 0) ? 0.016f : (now - lastTickMs) / 1000.0f;
    float dt = realDt;
    if (dt > 0.1f) dt = 0.1f; // animation and camera keep the capped step
    // The chess clocks are charged the REAL elapsed time.
    // Charging them the capped dt instead would let a 1.5 s AI
    // think (which froze the timer chain) cost the AI only
    // ~0.1 s of clock. A gap over ten seconds means the process
    // was suspended, not play - it is not charged.
    float clockDt = realDt > 10.0f ? 0.0f : realDt;
    lastTickMs = now;
    MusPollResult poll = MusicAutoPoll(now); // the music auto-play rotation (a no-op while muted, off, or not yet due)
    PawnNoteMusicPoll(poll); // the poll's completions reach the Pawn between the poll and the tick, so a deferred switch or rotation is processed the tick it lands (Stage 3)
    PawnTick(now); // the Pawn's frame tick: dialogue, duck envelope, idle life (menu-only inside; a near-no-op elsewhere)
    OnlinePoll((uint64_t)now); // the online manager's per-frame service (accepts, pumps, applies session events)
    OnlineSyncSelection(); PauseSyncSelection(); // reconcile identity the tick a phase flips (C10), before any late Enter can land

    {   // camera easing: glide to the target
        float k = 1.0f - expf(-dt * 16.0f);
        camTheta += (camThetaT - camTheta) * k;
        camPhi += (camPhiT - camPhi) * k;
        camDist += (camDistT - camDist) * k;
    }
    if (anim.active) {
        anim.t += dt / anim.dur;
        if (anim.t >= 1.0f) {
            anim.active = false;
            if (aiAfterAnim) { aiAfterAnim = false; aiPending = true; aiWait = 0.0f; }
        }
    }
    // With piece animation off, anim.active never runs - hand over
    // to the AI directly, or it would wait forever.
    if (!anim.active && aiAfterAnim) { aiAfterAnim = false; aiPending = true; aiWait = 0.0f; }
    { int sid = CurrentSurfaceId(); if (sid != g_fadeSurface) { g_fadeSurface = sid; g_fadeStartMs = glutGet(GLUT_ELAPSED_TIME); } } // the fade tracker notes the visible surface every tick
    if (ui == UI_MENU && settings.uianim) camThetaT += dt * 5.0f; // the menu's ambient drift is UI motion - frozen when animations are off
    if (capFlight.active) {
        capFlight.t += dt / capFlight.dur;
        if (capFlight.t >= 1.0f) capFlight.active = false;
        glutPostRedisplay();
    }
    TestDriverTick(dt); // the self-test driver observes the animation state this tick just settled
    { static bool prevUiAnim = true; if (prevUiAnim && !settings.uianim) promoSpin = 0.0f; prevUiAnim = settings.uianim; } // switching off zeroes the spin phase, so the fixed per-piece angles ARE the phase - re-enabling resumes from them with no jump
    if (settings.uianim) { promoSpin += dt * 50.0f; if (promoSpin > 360.0f) promoSpin -= 360.0f; } // spin is UI motion - frozen (not advanced) when off
    if (!promoPending) { promoHover = -1; promoHoverAmt[0] = promoHoverAmt[1] = promoHoverAmt[2] = promoHoverAmt[3] = 0; } // picker state never outlives the picker
    else for (int i = 0; i < 4; i++) { // the hover raise eases toward its target (snaps when animations are off)
        float target = (i == promoHover) ? 1.0f : 0.0f;
        if (!settings.uianim) promoHoverAmt[i] = target;
        else { float d = target - promoHoverAmt[i], step = dt * 6.0f; promoHoverAmt[i] += d < -step ? -step : d > step ? step : d; }
    }

    if (started && !gameOver && !promoPending && !reviewing && clocksOn && ui == UI_GAME && !paused) {
        if (OnlineActive() && gOnline.role == OnlineRole::Joiner) {
            // Joiner: display extrapolation only. The host's
            // snapshots and commits carry the authoritative
            // values; a flag is never declared on this side, and
            // a dropped connection freezes the display.
            if (!gOnline.peerGone) {
                if (state.wt) state.wc = state.wc > clockDt ? state.wc - clockDt : 0.0f;
                else state.bc = state.bc > clockDt ? state.bc - clockDt : 0.0f;
            }
        } else if (!OnlineActive() || !gOnline.peerGone) {
        if (state.wt) state.wc -= clockDt; else state.bc -= clockDt;
        if (state.wc <= 0.0f) { gameOver = true; gameResult = "0-1"; HintInvalidate(); SetGameStatus(GS_FLAG_FALL); gameStatus.payload.side = Side::Black; gameEnd.kind = GameEndKind::FlagFall; gameEnd.side = Side::Black; Snd(2); }
        if (state.bc <= 0.0f) { gameOver = true; gameResult = "1-0"; HintInvalidate(); SetGameStatus(GS_FLAG_FALL); gameStatus.payload.side = Side::White; gameEnd.kind = GameEndKind::FlagFall; gameEnd.side = Side::White; Snd(2); }
        if (gameOver) PawnNoteGameFinished(); // the recorder's clock-path note (Stage 3): after BOTH flag checks, so a tick where both run records the final settled result, once - a flag-fall is neither a resignation nor a queen capture
        }
    }
    // The AI thinks on its worker thread (engine.cpp). Thinking
    // starts the moment the turn is owed - overlapping the move
    // animation and the customary half-second pause - and the
    // finished move is applied here, on the main thread, once
    // both are done. The frame loop never blocks on the search.
    AIThinkService();
    HintService(); // a finished hint lands here, on the main thread, beside the AI's service
    // The think starts when the turn is OWED (aiAfterAnim counts),
    // so the search genuinely overlaps the opponent's move animation; only
    // the APPLICATION of the move waits for the animation and the pause
    if (!reviewing && ui == UI_GAME && !paused && aiEnabled && !boardFromOnline && !OnlineSessionActive() && !gameOver && state.wt == aiPlaysWhite
        && (aiPending || aiAfterAnim)) {  // 1D: restored aiEnabled is a preference, never permission on the online board
        Move pm; int pms = 0;
        if (!AIPendingMove(pm, pms) && !AIThinkBusy()) AIThinkStart();
    }
    if (aiPending && !reviewing && ui == UI_GAME && !paused) {
        aiWait += dt;
        Move pendingMove; int pendingMs = 0;
        bool haveMove = AIPendingMove(pendingMove, pendingMs);
        if (haveMove && aiWait >= 0.5f && aiEnabled && !boardFromOnline && !OnlineSessionActive() && !gameOver && state.wt == aiPlaysWhite) {
            AIPendingConsume();
            aiPending = false;
            aiThinkMs = pendingMs;
            DoMove(pendingMove, false, PAWN_SRC_SYSTEM); // the engine's move, never the player's - the Guider's notes must not credit it to the player
        }
    }
    glutPostRedisplay();
    glutTimerFunc(16, OnTimer, g_timerGen);
}

void OnReshape(int w, int h) {
    // a minimised window can report a zero height on some window
    // systems - never let a zero reach the projection's aspect
    // division (SetTransformations also guards, defence in depth)
    UpdateUiScale(false);
    winW = w < 1 ? 1 : w;
    winH = h < 1 ? 1 : h;
    glViewport(0, 0, winW, winH);
}

