// Staunton - ui_text.cpp: the UI text backend.
//
// One module owns fonts so the screens never do: it loads the two
// bundled Manrope weights (plus the two Cairo weights for Arabic
// codepoints, baked from the inventory below), bakes them into
// texture atlases and draws UI text through one of three explicitly
// reported backends -
//   UI_TEXT_SDF     signed-distance-field atlas + a small GLSL 120
//                   shader (the preferred path, capability-gated and
//                   independent of the Rich renderer),
//   UI_TEXT_BITMAP  baked antialiased atlases at 16/24/48 px, drawn
//                   with plain fixed-function textured quads,
//   UI_TEXT_GLUT    the original GLUT bitmap behaviour, reproduced
//                   here so the game always has text.
// A shader failure with a working bitmap bake is BITMAP, not GLUT.
// Nothing in this file knows about menus, rows or screens; drawing
// and UITextWidth share the same metrics in every backend, which is
// the property the screens' layout math relies on.
#include "Staunton.h"
#define STB_TRUETYPE_IMPLEMENTATION
#include "stb_truetype.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <vector>
#include <algorithm>
#include <unordered_map>

using std::vector;
using std::unordered_map;

// GL tokens beyond the 1.1 baseline this project builds against -
// values supplied locally, functions only ever called through the
// loaded pointers below.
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
#ifndef GL_CURRENT_PROGRAM
#define GL_CURRENT_PROGRAM 0x8B8D
#endif
#ifndef GL_ACTIVE_TEXTURE
#define GL_ACTIVE_TEXTURE 0x84E0
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif

namespace {

// ---------------- configuration -----------------------------------
const int   kFirstChar    = 32;
const int   kNumChars     = 95;              // printable ASCII 32..126
const float kSdfHeight    = 48.0f;           // SDF reference bake height
const int   kSdfPadding   = 6;
const unsigned char kSdfEdge = 128;
const float kSdfDistScale = 127.0f / 6.0f;   // ~21.17
const int   kAtlasSize    = 1024;
const int   kArAtlasH     = 2048;            // the Arabic bitmap atlas is twice as tall as the shared square: the pre-scaled bake's segment stack outgrows 1024 (measured worst tier 1,351 px) - width stays kAtlasSize
const int   kBitmapSizes[3] = { 16, 24, 48 };
const char* kFontPaths[2] = { "fonts/Manrope-Regular.ttf", "fonts/Manrope-SemiBold.ttf" };
const int   kWeights = 2;

// Arabic companion faces (the Pawn's Arabic chapter): Cairo at the
// same two weights. Arabic codepoints route to these faces; Latin
// never does. Cairo statics instanced from the google/fonts variable
// font (wght 400/600, slnt 0) - provenance and hashes in the chapter
// brief; licence at fonts/OFL-Cairo.txt.
const char* kArFontPaths[2] = { "fonts/Cairo-Regular.ttf", "fonts/Cairo-SemiBold.ttf" };

// The Arabic bake inventory: exactly the codepoints the chapter's
// shaping pipeline can emit - the base letters, their final/initial/
// medial presentation forms, the lam-alef ligatures, the harakat
// marks and Arabic punctuation - generated from the Unicode-verified
// joining table plus the Step 0 corpus emissions, and checked
// complete against both Cairo cmaps (144 codepoints, none missing).
// Isolated positions emit base codepoints, so isolated presentation
// forms are deliberately absent. The definitive audit against the
// finished translation table runs after Step 4 of the chapter.
const int kArabicInventory[] = {
    0x060C, 0x061B, 0x061F, 0x0621, 0x0622, 0x0623, 0x0624, 0x0625,
    0x0626, 0x0627, 0x0628, 0x0629, 0x062A, 0x062B, 0x062C, 0x062D,
    0x062E, 0x062F, 0x0630, 0x0631, 0x0632, 0x0633, 0x0634, 0x0635,
    0x0636, 0x0637, 0x0638, 0x0639, 0x063A, 0x0640, 0x0641, 0x0642,
    0x0643, 0x0644, 0x0645, 0x0646, 0x0647, 0x0648, 0x0649, 0x064A,
    0x064B, 0x064C, 0x064D, 0x064E, 0x064F, 0x0650, 0x0651, 0x0652,
    0x0654, 0x0655, 0x0670, 0x0671, 0xFB51, 0xFBE8, 0xFBE9, 0xFE82,
    0xFE84, 0xFE86, 0xFE88, 0xFE8A, 0xFE8B, 0xFE8C, 0xFE8E, 0xFE90,
    0xFE91, 0xFE92, 0xFE94, 0xFE96, 0xFE97, 0xFE98, 0xFE9A, 0xFE9B,
    0xFE9C, 0xFE9E, 0xFE9F, 0xFEA0, 0xFEA2, 0xFEA3, 0xFEA4, 0xFEA6,
    0xFEA7, 0xFEA8, 0xFEAA, 0xFEAC, 0xFEAE, 0xFEB0, 0xFEB2, 0xFEB3,
    0xFEB4, 0xFEB6, 0xFEB7, 0xFEB8, 0xFEBA, 0xFEBB, 0xFEBC, 0xFEBE,
    0xFEBF, 0xFEC0, 0xFEC2, 0xFEC3, 0xFEC4, 0xFEC6, 0xFEC7, 0xFEC8,
    0xFECA, 0xFECB, 0xFECC, 0xFECE, 0xFECF, 0xFED0, 0xFED2, 0xFED3,
    0xFED4, 0xFED6, 0xFED7, 0xFED8, 0xFEDA, 0xFEDB, 0xFEDC, 0xFEDE,
    0xFEDF, 0xFEE0, 0xFEE2, 0xFEE3, 0xFEE4, 0xFEE6, 0xFEE7, 0xFEE8,
    0xFEEA, 0xFEEB, 0xFEEC, 0xFEEE, 0xFEF0, 0xFEF2, 0xFEF3, 0xFEF4,
    0xFEF5, 0xFEF6, 0xFEF7, 0xFEF8, 0xFEF9, 0xFEFA, 0xFEFB, 0xFEFC,
};
const int kArabicInventoryCount = (int)(sizeof(kArabicInventory) / sizeof(kArabicInventory[0]));

bool IsArabicCp(int cp) {
    return (cp >= 0x0600 && cp <= 0x06FF) || (cp >= 0xFB50 && cp <= 0xFDFF) ||
           (cp >= 0xFE70 && cp <= 0xFEFF);
}

// ---------------- shader entry points (loaded, never direct) ------
typedef GLuint (*PFNCREATESHADER)(GLenum);
typedef void   (*PFNSHADERSOURCE)(GLuint, GLsizei, const char* const*, const GLint*);
typedef void   (*PFNCOMPILESHADER)(GLuint);
typedef void   (*PFNGETSHADERIV)(GLuint, GLenum, GLint*);
typedef void   (*PFNGETSHADERINFOLOG)(GLuint, GLsizei, GLsizei*, char*);
typedef GLuint (*PFNCREATEPROGRAM)(void);
typedef void   (*PFNATTACHSHADER)(GLuint, GLuint);
typedef void   (*PFNLINKPROGRAM)(GLuint);
typedef void   (*PFNGETPROGRAMIV)(GLuint, GLenum, GLint*);
typedef void   (*PFNGETPROGRAMINFOLOG)(GLuint, GLsizei, GLsizei*, char*);
typedef void   (*PFNUSEPROGRAM)(GLuint);
typedef GLint  (*PFNGETUNIFORMLOCATION)(GLuint, const char*);
typedef void   (*PFNUNIFORM1I)(GLint, GLint);
typedef void   (*PFNUNIFORM1F)(GLint, float);
typedef void   (*PFNUNIFORM4F)(GLint, float, float, float, float);
typedef void   (*PFNDELETESHADER)(GLuint);
typedef void   (*PFNDELETEPROGRAM)(GLuint);
typedef void   (*PFNUIACTIVETEXTURE)(GLenum);

PFNCREATESHADER        pCreateShader = nullptr;
PFNSHADERSOURCE        pShaderSource = nullptr;
PFNCOMPILESHADER       pCompileShader = nullptr;
PFNGETSHADERIV         pGetShaderiv = nullptr;
PFNGETSHADERINFOLOG    pGetShaderInfoLog = nullptr;
PFNCREATEPROGRAM       pCreateProgram = nullptr;
PFNATTACHSHADER        pAttachShader = nullptr;
PFNLINKPROGRAM         pLinkProgram = nullptr;
PFNGETPROGRAMIV        pGetProgramiv = nullptr;
PFNGETPROGRAMINFOLOG   pGetProgramInfoLog = nullptr;
PFNUSEPROGRAM          pUseProgram = nullptr;
PFNGETUNIFORMLOCATION  pGetUniformLocation = nullptr;
PFNUNIFORM1I           pUniform1i = nullptr;
PFNUNIFORM1F           pUniform1f = nullptr;
PFNUNIFORM4F           pUniform4f = nullptr;
PFNDELETESHADER        pDeleteShader = nullptr;
PFNDELETEPROGRAM       pDeleteProgram = nullptr;
// Module-private active-texture pointer: the project's shared
// pActiveTexture is loaded by Rich's loader, which does not reject
// the wgl sentinel values - a non-null check there does not prove
// the pointer callable. This module loads its own through the
// strict loader below and never touches Rich's.
PFNUIACTIVETEXTURE     uiTextActiveTexture = nullptr;

void* TextGetProc(const char* name) {
#ifdef _WIN32
    void* p = (void*)wglGetProcAddress(name);
    // wglGetProcAddress reports failure with sentinel values as
    // well as NULL - reject all.
    if (p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) return nullptr;
    return p;
#else
    return (void*)glXGetProcAddress((const GLubyte*)name);
#endif
}

bool LoadShaderProcs() {
    pCreateShader       = (PFNCREATESHADER)TextGetProc("glCreateShader");
    pShaderSource       = (PFNSHADERSOURCE)TextGetProc("glShaderSource");
    pCompileShader      = (PFNCOMPILESHADER)TextGetProc("glCompileShader");
    pGetShaderiv        = (PFNGETSHADERIV)TextGetProc("glGetShaderiv");
    pGetShaderInfoLog   = (PFNGETSHADERINFOLOG)TextGetProc("glGetShaderInfoLog");
    pCreateProgram      = (PFNCREATEPROGRAM)TextGetProc("glCreateProgram");
    pAttachShader       = (PFNATTACHSHADER)TextGetProc("glAttachShader");
    pLinkProgram        = (PFNLINKPROGRAM)TextGetProc("glLinkProgram");
    pGetProgramiv       = (PFNGETPROGRAMIV)TextGetProc("glGetProgramiv");
    pGetProgramInfoLog  = (PFNGETPROGRAMINFOLOG)TextGetProc("glGetProgramInfoLog");
    pUseProgram         = (PFNUSEPROGRAM)TextGetProc("glUseProgram");
    pGetUniformLocation = (PFNGETUNIFORMLOCATION)TextGetProc("glGetUniformLocation");
    pUniform1i          = (PFNUNIFORM1I)TextGetProc("glUniform1i");
    pUniform1f          = (PFNUNIFORM1F)TextGetProc("glUniform1f");
    pUniform4f          = (PFNUNIFORM4F)TextGetProc("glUniform4f");
    pDeleteShader       = (PFNDELETESHADER)TextGetProc("glDeleteShader");
    pDeleteProgram      = (PFNDELETEPROGRAM)TextGetProc("glDeleteProgram");
    uiTextActiveTexture = (PFNUIACTIVETEXTURE)TextGetProc("glActiveTexture");
    return pCreateShader && pShaderSource && pCompileShader && pGetShaderiv &&
           pCreateProgram && pAttachShader && pLinkProgram && pGetProgramiv &&
           pUseProgram && pGetUniformLocation && pUniform1i && pUniform1f &&
           pUniform4f && uiTextActiveTexture;
    // the info-log and delete entry points are used only when non-null;
    // a missing one degrades diagnostics and cleanup, not the path
}

// ---------------- font data ---------------------------------------
struct SdfGlyph {
    float u0 = 0, v0 = 0, u1 = 0, v1 = 0; // v0 is the glyph's TOP edge
    int w = 0, h = 0, xoff = 0, yoff = 0; // bake pixels (48 px reference)
    float adv = 0;                        // bake pixels
};
struct FontFace {
    SdfGlyph sdf[128];
    stbtt_bakedchar baked[3][kNumChars];  // [size index][codepoint - 32]
    unordered_map<int, float> kern48;     // (codepoint1 << 8) | codepoint2 -> advance at the 48 px reference
    // Arabic (Cairo) glyphs for this weight: sparse maps keyed by
    // codepoint, since the inventory is not a contiguous range. The
    // SDF entries live in the same shared atlas as the Latin glyphs;
    // the bitmap entries live in the per-weight Arabic atlases.
    unordered_map<int, SdfGlyph> sdfAr;
    unordered_map<int, stbtt_bakedchar> bakedAr[3];
};
FontFace g_faces[kWeights];

UITextBackend g_backend = UI_TEXT_GLUT;
bool g_bitmapReady = false; // in SDF mode the bitmap atlases may ALSO be built, as the small-text fallback (see UITextInit)
bool g_initDone = false;
bool g_shutdownDone = false;
GLuint g_sdfTex = 0;
GLuint g_bmpTex[kWeights][3] = {};
GLuint g_arBmpTex[kWeights][3] = {};
bool g_arabicSdf = false; // Cairo glyphs baked into the SDF atlas
bool g_arabicBmp = false; // Cairo glyphs baked into the bitmap atlases
GLuint g_program = 0;
GLint  g_locAtlas = -1, g_locEdge = -1, g_locColor = -1;

int MapChar(int cp) { return (cp >= kFirstChar && cp < kFirstChar + kNumChars) ? cp : '?'; }

float Kern48(const FontFace& face, int cp1, int cp2) {
    int key = (MapChar(cp1) << 8) | MapChar(cp2);
    auto it = face.kern48.find(key);
    return it == face.kern48.end() ? 0.0f : it->second;
}

unsigned char* ReadWholeFile(const char* path) {
    FILE* f = fopen(path, "rb");
    if (!f) return nullptr;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size <= 0) { fclose(f); return nullptr; }
    unsigned char* buf = (unsigned char*)malloc((size_t)size);
    if (!buf) { fclose(f); return nullptr; }
    if (fread(buf, 1, (size_t)size, f) != (size_t)size) { free(buf); fclose(f); return nullptr; }
    fclose(f);
    return buf;
}

// Kerning is extracted into the module's own table while the font
// data is alive; after init nothing references stbtt_fontinfo.
// The pairs are queried with stbtt_GetCodepointKernAdvance, which
// consults GPOS first and the legacy kern table second - the
// stbtt_GetKerningTable query exposes ONLY the legacy table (empty
// in these Manrope builds) and would report no kerning where 763
// GPOS pairs per weight actually exist.
int BuildKern(const stbtt_fontinfo& info, FontFace& face) {
    float scale = stbtt_ScaleForPixelHeight(&info, kSdfHeight);
    int count = 0;
    for (int a = kFirstChar; a < kFirstChar + kNumChars; a++) {
        for (int b = kFirstChar; b < kFirstChar + kNumChars; b++) {
            float k = stbtt_GetCodepointKernAdvance(&info, a, b) * scale;
            if (k != 0.0f) { face.kern48[(a << 8) | b] = k; count++; }
        }
    }
    return count;
}

GLuint UploadAtlasWH(const unsigned char* pixels, int w, int h, bool mipmaps);
GLuint UploadAtlas(const unsigned char* pixels, int size, bool mipmaps) {
    return UploadAtlasWH(pixels, size, size, mipmaps);
}

GLuint UploadAtlasWH(const unsigned char* pixels, int w, int h, bool mipmaps) {
    // the mip chain below halves a square: a rectangular caller
    // asking for mips is refused outright rather than handed a
    // silently wrong chain (Step 5 fix-round review note)
    if (mipmaps && w != h) { printf("[ui-text] UploadAtlasWH: mipmaps need a square atlas (%dx%d) - refused\n", w, h); return 0; }
    GLint prevAlign = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_ALPHA, w, h, 0, GL_ALPHA, GL_UNSIGNED_BYTE, pixels);
    if (mipmaps) {
        // the SDF atlas gets a CPU box-filtered mip chain (pure
        // GL 1.1 calls - no glGenerateMipmap anywhere). It improves
        // minified SDF at display sizes. It does NOT cure the
        // small-size breakup (12-19 px thin strokes under some
        // renderers) - that is what the hybrid bitmap path in
        // UITextDraw/UITextWidth is for; the two are separate, and
        // this one alone was measured insufficient. Averaging a
        // distance field is approximate but sound at these scales,
        // and the 6 px glyph padding keeps neighbours out of each
        // other until the deep levels.
        // (the mip chain serves the square SDF atlas only:
        // w == h on every call that passes mipmaps)
        std::vector<unsigned char> cur(pixels, pixels + (size_t)w * h), nxt;
        int level = 1, cw = w;
        while (cw > 1) {
            int nw = cw / 2;
            nxt.assign((size_t)nw * nw, 0);
            for (int y = 0; y < nw; y++)
                for (int x = 0; x < nw; x++) {
                    int sum = cur[(2 * y) * cw + 2 * x] + cur[(2 * y) * cw + 2 * x + 1]
                            + cur[(2 * y + 1) * cw + 2 * x] + cur[(2 * y + 1) * cw + 2 * x + 1];
                    nxt[y * nw + x] = (unsigned char)((sum + 2) / 4);
                }
            glTexImage2D(GL_TEXTURE_2D, level, GL_ALPHA, nw, nw, 0, GL_ALPHA, GL_UNSIGNED_BYTE, nxt.data());
            cur.swap(nxt);
            cw = nw; level++;
        }
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
    glBindTexture(GL_TEXTURE_2D, 0);
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    return tex;
}

// ---------------- SDF backend -------------------------------------
struct SdfItem {
    int face, cp, w, h, xoff, yoff;
    unsigned char* bmp;
    float adv;
    bool ar = false;
};

// Packs BOTH weights into the one shared 1024x1024 atlas in a single
// shelf pass (glyphs sorted by height, 2 px gutters). The packer is
// authoritative: any overflow fails the backend outright. When
// arInfos is given, the Arabic inventory from the Cairo faces packs
// into the same atlas alongside the Latin glyphs.
bool BakeSDF(const stbtt_fontinfo infos[kWeights], const stbtt_fontinfo* arInfos,
             int& glyphCount, int& usedPct, int& arGlyphCount) {
    vector<SdfItem> items;
    items.reserve(kWeights * (kNumChars + kArabicInventoryCount));
    arGlyphCount = 0;
    for (int f = 0; f < kWeights; f++) {
        float scale = stbtt_ScaleForPixelHeight(&infos[f], kSdfHeight);
        for (int cp = kFirstChar; cp < kFirstChar + kNumChars; cp++) {
            SdfItem it; it.face = f; it.cp = cp;
            int advW = 0, lsb = 0;
            stbtt_GetCodepointHMetrics(&infos[f], cp, &advW, &lsb);
            it.adv = advW * scale;
            it.bmp = stbtt_GetCodepointSDF(&infos[f], scale, cp, kSdfPadding, kSdfEdge,
                                           kSdfDistScale, &it.w, &it.h, &it.xoff, &it.yoff);
            if (!it.bmp) { it.w = 0; it.h = 0; it.xoff = 0; it.yoff = 0; } // e.g. the space glyph
            items.push_back(it);
        }
        if (arInfos) {
            float arScale = stbtt_ScaleForPixelHeight(&arInfos[f], kSdfHeight);
            for (int i = 0; i < kArabicInventoryCount; i++) {
                int cp = kArabicInventory[i];
                if (!stbtt_FindGlyphIndex(&arInfos[f], cp)) continue; // not in Cairo: never routed to
                SdfItem it; it.face = f; it.cp = cp; it.ar = true;
                int advW = 0, lsb = 0;
                stbtt_GetCodepointHMetrics(&arInfos[f], cp, &advW, &lsb);
                it.adv = advW * arScale;
                it.bmp = stbtt_GetCodepointSDF(&arInfos[f], arScale, cp, kSdfPadding, kSdfEdge,
                                               kSdfDistScale, &it.w, &it.h, &it.xoff, &it.yoff);
                if (!it.bmp) { it.w = 0; it.h = 0; it.xoff = 0; it.yoff = 0; }
                items.push_back(it);
            }
        }
    }
    vector<SdfItem*> order;
    for (auto& it : items) order.push_back(&it);
    std::sort(order.begin(), order.end(),
              [](const SdfItem* a, const SdfItem* b) { return a->h > b->h; });
    unsigned char* atlas = (unsigned char*)calloc((size_t)kAtlasSize * kAtlasSize, 1);
    bool ok = atlas != nullptr;
    const int GUT = 2;
    int x = 0, y = 0, rowH = 0;
    long used = 0;
    glyphCount = 0;
    if (ok) {
        for (SdfItem* it : order) {
            SdfGlyph& g = it->ar ? g_faces[it->face].sdfAr[it->cp] : g_faces[it->face].sdf[it->cp];
            g.adv = it->adv; g.xoff = it->xoff; g.yoff = it->yoff; g.w = it->w; g.h = it->h;
            if (it->ar) arGlyphCount++;
            if (it->w == 0 || it->h == 0) continue; // metrics only, no pixels
            if (x + it->w + GUT > kAtlasSize) { x = 0; y += rowH + GUT; rowH = 0; }
            if (y + it->h > kAtlasSize) { ok = false; break; }
            for (int row = 0; row < it->h; row++)
                memcpy(atlas + (size_t)(y + row) * kAtlasSize + (size_t)x,
                       it->bmp + (size_t)row * (size_t)it->w, (size_t)it->w);
            g.u0 = (float)x / kAtlasSize;           g.v0 = (float)y / kAtlasSize;
            g.u1 = (float)(x + it->w) / kAtlasSize; g.v1 = (float)(y + it->h) / kAtlasSize;
            used += (long)it->w * it->h;
            glyphCount++;
            x += it->w + GUT;
            if (it->h > rowH) rowH = it->h;
        }
    }
    for (auto& it : items) if (it.bmp) stbtt_FreeSDF(it.bmp, nullptr);
    if (!ok) { free(atlas); return false; }
    GLint maxTex = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    if (maxTex < kAtlasSize) { free(atlas); return false; }
    g_sdfTex = UploadAtlas(atlas, kAtlasSize, true);
    free(atlas);
    usedPct = (int)(100 * used / ((long)kAtlasSize * kAtlasSize));
    return g_sdfTex != 0;
}

GLuint CompileShaderSrc(GLenum type, const char* src) {
    GLuint sh = pCreateShader(type);
    if (!sh) return 0;
    pShaderSource(sh, 1, &src, nullptr);
    pCompileShader(sh);
    GLint status = 0;
    pGetShaderiv(sh, GL_COMPILE_STATUS, &status);
    if (status != GL_TRUE) {
        if (pDeleteShader) pDeleteShader(sh);
        return 0;
    }
    return sh;
}

bool TryInitSDF(const stbtt_fontinfo infos[kWeights], const stbtt_fontinfo* arInfos,
                int& glyphCount, int& usedPct, int& arGlyphCount) {
    if (!LoadShaderProcs()) return false;
    const char* vsrc =
        "varying vec2 vUv;\n"
        "void main() { vUv = gl_MultiTexCoord0.xy; gl_Position = gl_ModelViewProjectionMatrix * gl_Vertex; }\n";
    const char* fsrc =
        "uniform sampler2D uAtlas;\n"
        "uniform float uEdge;\n"
        "uniform vec4 uColor;\n"
        "varying vec2 vUv;\n"
        "void main() {\n"
        "    float d = texture2D(uAtlas, vUv).a;\n"
        "    float w = fwidth(d);\n"
        "    float a = smoothstep(uEdge - w, uEdge + w, d);\n"
        "    gl_FragColor = vec4(uColor.rgb, uColor.a * a);\n"
        "}\n";
    GLuint vs = CompileShaderSrc(GL_VERTEX_SHADER, vsrc);
    GLuint fs = vs ? CompileShaderSrc(GL_FRAGMENT_SHADER, fsrc) : 0;
    if (!vs || !fs) {
        if (vs && pDeleteShader) pDeleteShader(vs);
        if (fs && pDeleteShader) pDeleteShader(fs);
        return false;
    }
    GLuint prog = pCreateProgram();
    bool linked = false;
    if (prog) {
        pAttachShader(prog, vs);
        pAttachShader(prog, fs);
        pLinkProgram(prog);
        GLint status = 0;
        pGetProgramiv(prog, GL_LINK_STATUS, &status);
        linked = (status == GL_TRUE);
    }
    if (pDeleteShader) { pDeleteShader(vs); pDeleteShader(fs); }
    if (!linked) {
        if (prog && pDeleteProgram) pDeleteProgram(prog);
        return false;
    }
    g_locAtlas = pGetUniformLocation(prog, "uAtlas");
    g_locEdge  = pGetUniformLocation(prog, "uEdge");
    g_locColor = pGetUniformLocation(prog, "uColor");
    if (g_locAtlas < 0 || g_locEdge < 0 || g_locColor < 0) {
        if (pDeleteProgram) pDeleteProgram(prog);
        return false;
    }
    if (!BakeSDF(infos, arInfos, glyphCount, usedPct, arGlyphCount)) {
        if (pDeleteProgram) pDeleteProgram(prog);
        return false;
    }
    g_program = prog;
    return true;
}

// ---------------- bitmap backend ----------------------------------
// Arabic size compensation (owner's re-play finding, 7 Dec):
// Cairo's letterforms sit visibly smaller than Manrope's at
// the same nominal size - at dialogue size the Arabic was
// hard to read across the room. Arabic glyphs are therefore
// drawn and measured at this multiple of the Latin size, in
// both backends, so width and layout math stay honest: a
// string's measured advance is exactly what its draw emits.
// Step 5 fix (owner's re-play, 8 Dec): in the BITMAP backend
// the compensation used to be a draw-time upscale of the
// fixed-size bakes - the glyph texture was stretched past
// its rendered pixels and read soft at any size. The Arabic
// bake is now pre-scaled by this multiple instead, so bitmap
// Arabic draws at the same at-or-below-bake scale as Latin
// and never upscales. The SDF backend still applies the
// multiple at draw time - a distance field scales cleanly.
const float kArabicScale = 1.4f;

// Bakes the Arabic inventory from one Cairo face into one atlas:
// the inventory is sparse, so it bakes in consecutive-codepoint
// segments into a scratch buffer and blits each segment's rows into
// the atlas at a running y offset (the bakedchar y coordinates are
// adjusted to match). Every segment's bake return is checked - a
// segment that does not fit, or a total height past the atlas,
// fails Arabic for this backend (logged by the caller); nothing is
// silently truncated.
bool BakeArabicBitmap(const unsigned char* arData, const stbtt_fontinfo& arInfo, int f, int s,
                      unsigned char* pixels, int& glyphCount) {
    unsigned char* atlas = (unsigned char*)calloc((size_t)kAtlasSize * kArAtlasH, 1);
    if (!atlas) return false;
    int yOff = 0;
    bool ok = true;
    int i = 0;
    while (ok && i < kArabicInventoryCount) {
        int j = i;
        while (j + 1 < kArabicInventoryCount && kArabicInventory[j + 1] == kArabicInventory[j] + 1) j++;
        int first = kArabicInventory[i], count = j - i + 1;
        vector<stbtt_bakedchar> tmp((size_t)count);
        // Step 5 fix: bake at the compensated height - the
        // bakedchar metrics come out pre-scaled, so the bitmap
        // measure/draw use the plain tier scale (bs) for Arabic
        // exactly as for Latin, and the glyphs are never drawn
        // larger than their bake.
        int ret = stbtt_BakeFontBitmap(arData, 0, (float)kBitmapSizes[s] * kArabicScale, pixels,
                                       kAtlasSize, kAtlasSize, first, count, tmp.data());
        if (ret <= 0 || yOff + ret > kArAtlasH) { ok = false; break; }
        for (int row = 0; row < ret; row++)
            memcpy(atlas + (size_t)(yOff + row) * kAtlasSize, pixels + (size_t)row * kAtlasSize, kAtlasSize);
        for (int k = 0; k < count; k++) {
            int cp = first + k;
            if (!stbtt_FindGlyphIndex(&arInfo, cp)) continue; // not in Cairo: never routed to
            stbtt_bakedchar c = tmp[(size_t)k];
            c.y0 = (unsigned short)(c.y0 + yOff);
            c.y1 = (unsigned short)(c.y1 + yOff);
            g_faces[f].bakedAr[s][cp] = c;
            if (s == 0) glyphCount++;
        }
        yOff += ret;
        i = j + 1;
    }
    if (ok) {
        g_arBmpTex[f][s] = UploadAtlasWH(atlas, kAtlasSize, kArAtlasH, false);
        if (!g_arBmpTex[f][s]) ok = false;
    }
    free(atlas);
    return ok;
}

bool TryInitBitmap(const unsigned char* ttfData[kWeights], const unsigned char* arData[kWeights],
                   const stbtt_fontinfo* arInfos, int& arGlyphCount) {
    unsigned char* pixels = (unsigned char*)malloc((size_t)kAtlasSize * kAtlasSize);
    if (!pixels) return false;
    arGlyphCount = 0;
    bool ok = true;
    for (int f = 0; f < kWeights && ok; f++) {
        for (int s = 0; s < 3 && ok; s++) {
            int ret = stbtt_BakeFontBitmap(ttfData[f], 0, (float)kBitmapSizes[s], pixels,
                                           kAtlasSize, kAtlasSize, kFirstChar, kNumChars,
                                           g_faces[f].baked[s]);
            if (ret <= 0) { ok = false; break; } // did not fit: the backend fails whole
            g_bmpTex[f][s] = UploadAtlas(pixels, kAtlasSize, false);
            if (!g_bmpTex[f][s]) ok = false;
        }
    }
    // Arabic is an addition to this backend, never a reason to fail
    // it: a Cairo bake failure degrades Arabic to the replacement
    // glyph and is reported, while Latin keeps the backend.
    bool arOk = ok && arData && arInfos;
    for (int f = 0; f < kWeights && arOk; f++)
        for (int s = 0; s < 3 && arOk; s++)
            if (!BakeArabicBitmap(arData[f], arInfos[f], f, s, pixels, arGlyphCount)) arOk = false;
    if (!arOk) {
        for (int f = 0; f < kWeights; f++) {
            g_faces[f].bakedAr[0].clear(); g_faces[f].bakedAr[1].clear(); g_faces[f].bakedAr[2].clear();
            for (int s = 0; s < 3; s++)
                if (g_arBmpTex[f][s]) { glDeleteTextures(1, &g_arBmpTex[f][s]); g_arBmpTex[f][s] = 0; }
        }
        arGlyphCount = 0;
    }
    free(pixels);
    if (!ok) {
        for (int f = 0; f < kWeights; f++)
            for (int s = 0; s < 3; s++)
                if (g_bmpTex[f][s]) { glDeleteTextures(1, &g_bmpTex[f][s]); g_bmpTex[f][s] = 0; }
    }
    return ok;
}

// ---------------- shared layout -----------------------------------
// SDF text at small effective sizes breaks up on thin strokes
// on some renderers (reproduced under Mesa). The limit is
// empirical: at 18 px and below the bitmap path is clean, SDF
// torture strings are still broken at 19 px, and SDF headings
// at 28 px and up are clean - so text at or below 24 px
// effective (the largest near-native bitmap bake) goes through
// the bitmap path, and SDF serves display sizes. Measure and
// draw both consult this one predicate, so they cannot disagree.
const float kSmallTextBitmapMaxEff = 24.0f;

// (The Arabic size compensation, kArabicScale, is defined
// with the bitmap backend above: the Arabic bitmap bake is
// pre-scaled by it - see BakeArabicBitmap.)

bool SmallTextBitmap(float effSize) {
    return g_backend == UI_TEXT_SDF && g_bitmapReady && effSize <= kSmallTextBitmapMaxEff;
}

// The per-string half of the small-text decision (final
// assembled-diff review, P3): a string carrying Arabic may
// take the bitmap path only when the Arabic bitmap bake
// exists. If that bake failed while the SDF Arabic atlas is
// available, the string stays on SDF whole - Arabic on the
// Cairo SDF face, Latin on Manrope SDF - instead of its
// Arabic codepoints degrading to '?' in the bitmap path.
// Measure and draw both consult this, so they cannot
// disagree. (A pure-BITMAP backend has no SDF to fall back
// to and keeps its own behaviour.)
static bool BitmapPathFor(const char* text, float effSize) {
    if (g_backend == UI_TEXT_BITMAP) return true;
    if (!SmallTextBitmap(effSize)) return false;
    if (!g_arabicBmp && g_arabicSdf && text) {
        const char* p = text;
        while (*p) if (IsArabicCp(NextChar(p))) return false;
    }
    return true;
}

// Advances in DRAW pixels for one string under one backend. The kern
// contribution is always expressed at the 48 px reference and scaled
// by the effective size, so every backend tells the same width story
// for the same string.
float StringAdvance(const FontFace& face, int weight, const char* text, float effSize, bool useBitmap) {
    float total = 0.0f;
    if (!useBitmap) {
        float us = effSize / kSdfHeight;
        const char* p = text; int prevCp = 0;
        while (*p) {
            int raw = NextChar(p);
            // Arabic codepoints measure from the Cairo face of the
            // same weight, with no kerning (the shaped forms carry
            // their own advances). An Arabic codepoint the bake did
            // not cover falls through to the '?' replacement below.
            if (g_arabicSdf && IsArabicCp(raw)) {
                auto it = face.sdfAr.find(raw);
                if (it != face.sdfAr.end()) { total += it->second.adv * us * kArabicScale; prevCp = 0; continue; }
            }
            int cp = MapChar(raw);
            if (prevCp) total += Kern48(face, prevCp, cp) * us;
            total += face.sdf[cp].adv * us;
            prevCp = cp;
        }
    } else { // UI_TEXT_BITMAP (GLUT handled by its own caller)
        int s = 2;
        for (int i = 0; i < 3; i++) if (effSize <= (float)kBitmapSizes[i]) { s = i; break; }
        float bs = effSize / (float)kBitmapSizes[s];
        const char* p = text; int prevCp = 0;
        while (*p) {
            int raw = NextChar(p);
            if (g_arabicBmp && IsArabicCp(raw)) {
                auto it = face.bakedAr[s].find(raw);
                if (it != face.bakedAr[s].end()) { total += it->second.xadvance * bs; prevCp = 0; continue; } // the Arabic bake is pre-scaled (BakeArabicBitmap): no draw-time multiple here
            }
            int cp = MapChar(raw);
            if (prevCp) total += Kern48(face, prevCp, cp) * (effSize / kSdfHeight);
            total += face.baked[s][cp - kFirstChar].xadvance * bs;
            prevCp = cp;
        }
    }
    (void)weight;
    return total;
}

void* GlutFontFor(float effSize) {
    if (effSize <= 13.5f) return GLUT_BITMAP_HELVETICA_12;
    if (effSize <= 19.0f) return GLUT_BITMAP_HELVETICA_18;
    return GLUT_BITMAP_TIMES_ROMAN_24;
}

float EffectiveSize(float sizePx) { return sizePx * UiLayoutScale(); }

} // namespace

// The one UTF-8 iterator, exported (Staunton.h) so other units
// (the Pawn's typewriter) measure and reveal through the same
// decoding the renderer draws with.
// Decodes ONE character from a UTF-8 string and advances p past
// it. A valid multi-byte sequence yields its codepoint; MapChar
// then maps anything outside printable ASCII to a single '?', so
// one unsupported character costs exactly one replacement glyph
// in BOTH measuring and drawing - every consumer shares this one
// iterator, so the two cannot drift apart. A malformed or stray
// byte yields one out-of-range value and consumes 1 byte.
int NextChar(const char*& p) {
    unsigned char c = (unsigned char)*p;
    if (c < 0x80) { p++; return c; }
    int extra = (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
    if (extra < 0) { p++; return 0x110000; }
    int cp = c & (0x7F >> (extra + 1));
    for (int i = 1; i <= extra; i++) {
        unsigned char cc = (unsigned char)p[i];
        if ((cc & 0xC0) != 0x80) { p++; return 0x110000; }
        cp = (cp << 6) | (cc & 0x3F);
    }
    p += extra + 1;
    // Reject the well-formed but invalid decodings: overlong
    // forms (a value encoded in more bytes than it needs - C1 A1
    // would otherwise decode to a real 'a' and PRINT as one),
    // UTF-16 surrogates, and values past the Unicode range. All
    // become the single replacement '?'.
    int minCp = extra == 1 ? 0x80 : extra == 2 ? 0x800 : 0x10000;
    if (cp < minCp || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0x110000;
    return cp;
}

// ---------------- public API --------------------------------------
UITextBackend UITextInit() {
    if (g_initDone) return g_backend;
    g_initDone = true;
    unsigned char* data[kWeights] = { nullptr, nullptr };
    stbtt_fontinfo infos[kWeights];
    bool loaded = true;
    for (int f = 0; f < kWeights; f++) {
        data[f] = ReadWholeFile(kFontPaths[f]);
        if (!data[f] || !stbtt_InitFont(&infos[f], data[f], 0)) loaded = false;
    }
    if (!loaded) {
        for (int f = 0; f < kWeights; f++) free(data[f]);
        g_backend = UI_TEXT_GLUT;
        printf("[ui-text] font files unavailable - GLUT text backend\n");
        fflush(stdout);
        return g_backend;
    }
    int kernCounts[kWeights] = { 0, 0 };
    for (int f = 0; f < kWeights; f++) kernCounts[f] = BuildKern(infos[f], g_faces[f]);
    printf("[ui-text] kerning: %d pairs (Regular), %d pairs (SemiBold) via the GPOS-aware advance query\n",
           kernCounts[0], kernCounts[1]);
    // The Cairo faces load independently: a missing Cairo file
    // degrades Arabic to the replacement glyph, never the Latin
    // backends to GLUT.
    unsigned char* arData[kWeights] = { nullptr, nullptr };
    stbtt_fontinfo arInfos[kWeights];
    bool arLoaded = true;
    for (int f = 0; f < kWeights; f++) {
        arData[f] = ReadWholeFile(kArFontPaths[f]);
        if (!arData[f] || !stbtt_InitFont(&arInfos[f], arData[f], 0)) arLoaded = false;
    }
    if (!arLoaded) printf("[ui-text] Cairo fonts unavailable - Arabic codepoints fall back to '?'\n");
    const stbtt_fontinfo* arInfosPtr = arLoaded ? arInfos : nullptr;

    int glyphCount = 0, usedPct = 0, arGlyphCount = 0, arBmpGlyphCount = 0;
    bool forceBitmap = getenv("STAUNTON_UI_TEXT_FORCE_BITMAP") != nullptr;
    if (!forceBitmap && TryInitSDF(infos, arInfosPtr, glyphCount, usedPct, arGlyphCount)) {
        g_backend = UI_TEXT_SDF;
        g_arabicSdf = arGlyphCount > 0;
        printf("[ui-text] SDF backend: %d glyphs packed, atlas %d%% used (Manrope Regular + SemiBold)\n",
               glyphCount, usedPct);
        if (g_arabicSdf)
            printf("[ui-text] arabic (Cairo): %d glyph entries packed in the SDF atlas\n", arGlyphCount);
        // build the bitmap atlases too, as the small-text
        // fallback (SmallTextBitmap). Best-effort: if they fail,
        // small text simply stays on SDF.
        const unsigned char* raw[kWeights] = { data[0], data[1] };
        const unsigned char* arRaw[kWeights] = { arData[0], arData[1] };
        if (TryInitBitmap(raw, arLoaded ? arRaw : nullptr, arInfosPtr, arBmpGlyphCount)) {
            g_bitmapReady = true;
            g_arabicBmp = arBmpGlyphCount > 0;
            printf("[ui-text] + bitmap fallback for text <= %.0f px effective (small SDF text breaks up on some renderers)\n",
                   kSmallTextBitmapMaxEff);
        }
    } else {
        const unsigned char* raw[kWeights] = { data[0], data[1] };
        const unsigned char* arRaw[kWeights] = { arData[0], arData[1] };
        if (TryInitBitmap(raw, arLoaded ? arRaw : nullptr, arInfosPtr, arBmpGlyphCount)) {
            g_backend = UI_TEXT_BITMAP;
            g_arabicBmp = arBmpGlyphCount > 0;
            printf("[ui-text] bitmap backend: atlases at 16/24/48 px (Manrope Regular + SemiBold)%s\n",
                   forceBitmap ? " [forced by STAUNTON_UI_TEXT_FORCE_BITMAP]" : " [SDF unavailable]");
        } else {
            g_backend = UI_TEXT_GLUT;
            printf("[ui-text] TTF backends unavailable - GLUT text backend\n");
        }
    }
    if (g_arabicBmp)
        printf("[ui-text] arabic (Cairo): %d glyphs baked per weight in the bitmap atlases\n", arBmpGlyphCount / kWeights);
    fflush(stdout);
    // the bakes and tables are self-contained now - the TTF buffers
    // and the fontinfo views into them end their life here
    for (int f = 0; f < kWeights; f++) { free(data[f]); free(arData[f]); }
    return g_backend;
}

void UITextShutdown() {
    if (g_shutdownDone) return; // idempotent: several shutdown routes exist
    g_shutdownDone = true;
    if (g_sdfTex) { glDeleteTextures(1, &g_sdfTex); g_sdfTex = 0; }
    for (int f = 0; f < kWeights; f++)
        for (int s = 0; s < 3; s++) {
            if (g_bmpTex[f][s]) { glDeleteTextures(1, &g_bmpTex[f][s]); g_bmpTex[f][s] = 0; }
            if (g_arBmpTex[f][s]) { glDeleteTextures(1, &g_arBmpTex[f][s]); g_arBmpTex[f][s] = 0; }
        }
    if (g_program && pDeleteProgram) { pDeleteProgram(g_program); g_program = 0; }
    g_backend = UI_TEXT_GLUT; // any late draw degrades to GLUT, never to a dead texture
}

UITextBackend UITextActiveBackend() { return g_backend; }

static float WidthAtEff(const char* text, int weight, float eff) {
    if (g_backend == UI_TEXT_GLUT) {
        // measured through the SAME decoded sequence the draw loop
        // emits: glutBitmapLength on the raw string would price
        // non-ASCII bytes at GLUT's own widths while the draw loop
        // prints '?' for them, and centering would drift
        void* font = GlutFontFor(eff);
        float total = 0.0f;
        const char* p = text;
        while (*p) total += (float)glutBitmapWidth(font, MapChar(NextChar(p)));
        return total;
    }
    bool useBitmap = BitmapPathFor(text, eff);
    return StringAdvance(g_faces[weight], weight, text, eff, useBitmap);
}

float UITextWidth(const char* text, float sizePx, int weight) {
    if (!text) return 0.0f;
    if (weight < 0 || weight >= kWeights) weight = 0;
    return WidthAtEff(text, weight, EffectiveSize(sizePx));
}

// the same measurement with the effective size computed from an
// explicit window height instead of the live winH - for layout
// code that must measure for a size other than the running
// window (the HUD layout validator). Same advance path, same
// SmallTextBitmap predicate; only the height behind the
// effective size differs.
// Batch 3B-scale (C7): width-aware. Wmax=696 is the widest
// required layout at reference scale (Controls plate, cx+-348s,
// ui.cpp DrawControls); Settings single-column is 620s, shell
// panel 460s. Graphics two-column (796s) is optional: its
// breakpoint w>=840s keeps it inside the window, and below it
// the 620s single column is the required layout. g=2px margin
// each side. s=min(h/700,(w-4)/696): tall/narrow windows scale
// down instead of overflowing; 700x700 -> s=1 exactly,
// reference geometry unchanged. Below-floor contract: supported
// floor is 640x480; below it scale keeps shrinking (horizontal
// containment still holds, nothing clips off-window) and
// decorative version text is hidden (UiWindowBelowFloor) -
// essential controls/text remain presented, best-effort.
// Degenerate windows (fix round): there is NO positive scale
// floor - a floor would break containment exactly where the
// window is smallest (30px wide: (30-4)/696=0.037, plate 26px
// contained; a 0.05 floor made it 34.8px, overflowing). The
// formula shrinks without bound for every w>4, h>0. At w<=4
// or h<=0 there is no interior to contain anything in: scale
// is 0, layouts collapse to the window centre/edges, and the
// below-floor contract (no new pawn presence, decorative text
// hidden) is the whole presentation policy until a real size
// returns.
float UiLayoutScaleFor(int w, int h) {
    if (w <= 4 || h <= 0) return 0.0f;
    float hs = h / 700.0f;
    float ws = (w - 4.0f) / 696.0f;
    return hs < ws ? hs : ws;
}
bool UiWindowBelowFloor(int w, int h) { return w < 640 || h < 480; }
float UiLayoutScale() { return UiLayoutScaleFor(winW, winH); }
float UITextWidthAtSize(const char* text, float sizePx, int weight, int w, int h) {
    if (!text) return 0.0f;
    if (weight < 0 || weight >= kWeights) weight = 0;
    return WidthAtEff(text, weight, sizePx * UiLayoutScaleFor(w, h));
}

// the fade multiplier. One application point at the head of
// UITextDraw covers all three backends and both entry points
// (DrawCentered delegates here). It multiplies the caller's
// alpha - the caller's own transparency is preserved, never
// replaced.
static float g_alphaMul = 1.0f;
void UITextSetAlphaMul(float m) { g_alphaMul = m; }

void UITextDraw(float x, float baselineY, float sizePx, int weight,
                float r, float g, float b, float a, const char* text) {
    if (!text || !*text) return;
    a *= g_alphaMul;
    if (weight < 0 || weight >= kWeights) weight = 0;
    float eff = EffectiveSize(sizePx);
    const FontFace& face = g_faces[weight];

#ifdef STAUNTON_DEV_PROBE
    // Diagnostic (Arabic chapter, Step 1): with STAUNTON_UI_TEXT_PROBE
    // set, every draw first emits the Step 0 trial's two shaped sample
    // lines at the top-left - the pure-Arabic line at display size
    // (the SDF path) and the mixed line at Pawn dialogue size (the
    // small-text bitmap path) - so a boot capture verifies Arabic
    // through the real backends before any screen speaks it. The
    // samples are already in visual order and draw as-is.
    // Compile-gated (final assembled-diff review): the probe exists
    // only in development builds that define STAUNTON_DEV_PROBE;
    // release builds contain none of it.
    static bool probeArmed = getenv("STAUNTON_UI_TEXT_PROBE") != nullptr;
    static bool probing = false;
    if (probeArmed && !probing && g_backend != UI_TEXT_GLUT) {
        probing = true;
        UITextDraw(24, 676, 28, 0, 1, 1, 1, 1,
                   "\xef\xba\x9e\xef\xbb\xa7\xef\xba\xae\xef\xbb\x84\xef\xba\xb8\xef\xbb\x9f\xd8\xa7 \xef\xbb\xa2\xef\xbb\x9f\xef\xba\x8e\xef\xbb\x8b \xef\xbb\xb2\xef\xbb\x93 \xef\xbb\x9a\xef\xba\x91 \xd9\x8b\xef\xbb\xbc\xef\xbb\xab\xd8\xa3");
        UITextDraw(24, 636, 14, 0, 1, 1, 1, 1,
                   "\x65\x32 \xef\xbb\xb0\xef\xbb\x9f\xd8\xa5 \xd9\x82\xef\xba\xaa\xef\xba\xb4\xef\xba\x92\xef\xbb\x9f\xd8\xa7 \xef\xbb\x9e\xef\xbb\x98\xef\xbb\xa7\xd8\xa7");
        probing = false;
    }
#endif

    if (g_backend == UI_TEXT_GLUT) {
        void* font = GlutFontFor(eff);
        // blend like the other backends, and restore the state
        // afterwards. The menu's Veil() leaves GL_BLEND disabled,
        // so without this the caller's alpha would be dead.
        // GL_CURRENT_BIT covers the colour AND the raster position
        // the bitmap calls advance.
        glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glColor4f(r, g, b, a);
        glRasterPos2f(x, baselineY);
        const char* p = text;
        while (*p)
            glutBitmapCharacter(font, MapChar(NextChar(p)));
        glPopAttrib();
        return;
    }

    if (g_backend == UI_TEXT_SDF && !BitmapPathFor(text, eff)) {
        // explicit state save/restore (a bound program is not
        // covered by glPopAttrib). The unit-0 binding is saved
        // AFTER switching to unit 0 - saving it before would record
        // the previously active unit's binding and restore THAT
        // into unit 0, losing unit 0's own.
        GLint prevProgram = 0, prevActive = GL_TEXTURE0, prevBinding0 = 0;
        glGetIntegerv(GL_CURRENT_PROGRAM, &prevProgram);
        glGetIntegerv(GL_ACTIVE_TEXTURE, &prevActive);
        glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT); // CURRENT: the glyph loop writes glTexCoord2f, which lives in CURRENT state
        if (prevActive != GL_TEXTURE0) uiTextActiveTexture(GL_TEXTURE0);
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevBinding0);
        pUseProgram(g_program);
        pUniform1i(g_locAtlas, 0);
        pUniform1f(g_locEdge, (float)kSdfEdge / 255.0f);
        pUniform4f(g_locColor, r, g, b, a);
        glBindTexture(GL_TEXTURE_2D, g_sdfTex);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        float us = eff / kSdfHeight;
        float penX = x;
        glBegin(GL_QUADS);
        const char* p = text; int prevCp = 0;
        while (*p) {
            int raw = NextChar(p);
            const SdfGlyph* glp = nullptr;
            bool ar = false;
            if (g_arabicSdf && IsArabicCp(raw)) {
                auto it = face.sdfAr.find(raw);
                if (it != face.sdfAr.end()) { glp = &it->second; ar = true; }
            }
            int cp = 0;
            if (!glp) {
                cp = MapChar(raw);
                if (prevCp) penX += Kern48(face, prevCp, cp) * us;
                glp = &face.sdf[cp];
            }
            const SdfGlyph& gl = *glp;
            float gs = ar ? us * kArabicScale : us; // Arabic draws at the compensated size, anchored on the same baseline
            if (gl.w > 0 && gl.h > 0) {
                float x0 = penX + gl.xoff * gs, x1 = x0 + gl.w * gs;
                float yT = baselineY - gl.yoff * gs, yB = yT - gl.h * gs;
                glTexCoord2f(gl.u0, gl.v0); glVertex2f(x0, yT);
                glTexCoord2f(gl.u1, gl.v0); glVertex2f(x1, yT);
                glTexCoord2f(gl.u1, gl.v1); glVertex2f(x1, yB);
                glTexCoord2f(gl.u0, gl.v1); glVertex2f(x0, yB);
            }
            penX += gl.adv * gs;
            prevCp = ar ? 0 : cp;
        }
        glEnd();
        glBindTexture(GL_TEXTURE_2D, (GLuint)prevBinding0);
        if (prevActive != GL_TEXTURE0) uiTextActiveTexture((GLenum)prevActive);
        pUseProgram((GLuint)prevProgram);
        glPopAttrib();
        return;
    }

    // UI_TEXT_BITMAP: fixed-function textured quads. A GL_ALPHA
    // texture under the default MODULATE env modulates only the
    // alpha; the primary colour supplies the RGB.
    {
        int s = 2;
        for (int i = 0; i < 3; i++) if (eff <= (float)kBitmapSizes[i]) { s = i; break; }
        float bs = eff / (float)kBitmapSizes[s];
        GLint prevBinding = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevBinding);
        glPushAttrib(GL_ENABLE_BIT | GL_COLOR_BUFFER_BIT | GL_CURRENT_BIT); // CURRENT: this branch's glColor4f must be restored too
        glEnable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        GLuint curTex = g_bmpTex[weight][s];
        glBindTexture(GL_TEXTURE_2D, curTex);
        glColor4f(r, g, b, a);
        float penX = x;
        glBegin(GL_QUADS);
        const char* p = text; int prevCp = 0;
        while (*p) {
            int raw = NextChar(p);
            stbtt_bakedchar c;
            GLuint needTex = g_bmpTex[weight][s];
            bool ar = false;
            // Arabic glyphs live in their own atlas: the quad batch
            // rebinds when the source texture changes mid-string.
            if (g_arabicBmp && IsArabicCp(raw)) {
                auto it = face.bakedAr[s].find(raw);
                if (it != face.bakedAr[s].end()) { c = it->second; needTex = g_arBmpTex[weight][s]; ar = true; }
            }
            if (!ar) {
                int cp = MapChar(raw);
                if (prevCp) penX += Kern48(face, prevCp, cp) * (eff / kSdfHeight);
                c = face.baked[s][cp - kFirstChar];
                prevCp = cp;
            } else prevCp = 0;
            if (needTex != curTex) {
                glEnd();
                glBindTexture(GL_TEXTURE_2D, needTex);
                glBegin(GL_QUADS);
                curTex = needTex;
            }
            float gs = bs; // both scripts: the Arabic bake is pre-scaled by kArabicScale, so bitmap glyphs draw at the tier scale and never upscale (the SDF path above still applies the multiple at draw time)
            float x0 = penX + c.xoff * gs, x1 = x0 + (c.x1 - c.x0) * gs;
            float yT = baselineY - c.yoff * gs, yB = yT - (c.y1 - c.y0) * gs;
            float u0 = c.x0 / (float)kAtlasSize, u1 = c.x1 / (float)kAtlasSize;
            float vDiv = ar ? (float)kArAtlasH : (float)kAtlasSize; // the Arabic atlas is taller (kArAtlasH); its v coordinates divide by its own height
            float v0 = c.y0 / vDiv, v1 = c.y1 / vDiv;
            glTexCoord2f(u0, v0); glVertex2f(x0, yT);
            glTexCoord2f(u1, v0); glVertex2f(x1, yT);
            glTexCoord2f(u1, v1); glVertex2f(x1, yB);
            glTexCoord2f(u0, v1); glVertex2f(x0, yB);
            penX += c.xadvance * gs;
        }
        glEnd();
        glBindTexture(GL_TEXTURE_2D, (GLuint)prevBinding);
        glPopAttrib();
    }
}

void UITextDrawCentered(float cx, float baselineY, float sizePx, int weight,
                        float r, float g, float b, float a, const char* text) {
    if (!text) return;
    float w = UITextWidth(text, sizePx, weight);
    UITextDraw(cx - w / 2.0f, baselineY, sizePx, weight, r, g, b, a, text);
}

// ---------------- the UI string table ----------------
// Full-game Arabic, Step 1 (see Staunton.h for the contract).
// Payloads are the frozen Step 0 census, transcribed verbatim -
// logical order in both languages; the draw stack shapes Arabic
// at draw time (PawnShapeVisualShared), the table never stores a
// shaped string. Proper names and notation stay identical across
// the pair by design (Classic/Rich, the HDR MSAA / FXAA labels,
// key names, code-composed digits). ST-15/ST-16/ST-41 and RES-05
// are absent on purpose: the addendum resolves them through the
// context-aware count formatter in the status step, not as fixed
// table text.
namespace {
struct UiStrPair { UiStrId id; const char* en; const char* ar; };
// Batch 4C (L16): every entry carries its UiStrId; the
// constexpr check below fails compilation if enum and table
// drift in either direction (entry without enum, enum
// without entry, or a mid-table insert shifting payloads).
constexpr UiStrPair kUiStrings[] = {
    // Main menu rows (MENU-01..06)
    { UIS_MENU_NEW_GAME, "New Game", "لعبة جديدة" },
    { UIS_MENU_LOAD_PGN, "Load PGN", "تحميل PGN" },
    { UIS_MENU_SETTINGS, "Settings", "الإعدادات" },
    { UIS_MENU_GRAPHICS, "Graphics", "الرسوميات" },
    { UIS_MENU_CONTROLS, "Controls", "التحكم" },
    { UIS_MENU_QUIT, "Quit", "خروج" },
    // New Game page rows (NG-01..08)
    { UIS_NG_PLAY_AI, "Play vs AI", "العب ضد الحاسوب" },
    { UIS_NG_TWO_PLAYERS, "Two Players", "لاعبان" },
    { UIS_NG_DIFFICULTY, "Difficulty", "الصعوبة" },
    { UIS_NG_PLAY_AS, "Play as", "اللعب بـ" },
    { UIS_NG_TIME_CONTROL, "Time control", "ضبط الوقت" },
    { UIS_NG_THEME, "Theme", "المظهر" },
    { UIS_NG_SCENE, "Scene", "المشهد" },
    { UIS_BACK, "Back", "رجوع" },
    // shared plain values
    { UIS_VAL_EASY, "Easy", "سهل" },
    { UIS_VAL_MEDIUM, "Medium", "متوسط" },
    { UIS_VAL_HARD, "Hard", "صعب" },
    { UIS_VAL_WHITE, "White", "الأبيض" },
    { UIS_VAL_BLACK, "Black", "الأسود" },
    { UIS_VAL_NO_CLOCK, "No clock", "بدون ساعة" },
    // Pause rows (PAUSE-01..07; the rest reuse the menu entries)
    { UIS_PAUSE_RESUME, "Resume", "استئناف" },
    { UIS_PAUSE_RESTART, "Restart game", "إعادة اللعبة" },
    { UIS_PAUSE_MAIN_MENU, "Main menu", "القائمة الرئيسية" },
    // Settings rows (SET-01..12)
    { UIS_LBL_MUSIC_VOLUME, "Music volume", "مستوى صوت الموسيقى" },
    { UIS_LBL_EFFECTS_VOLUME, "Effects volume", "مستوى صوت المؤثرات" },
    { UIS_LBL_CAMERA_SPEED, "Camera speed", "سرعة الكاميرا" },
    { UIS_VAL_SLOW, "Slow", "بطيئة" },
    { UIS_VAL_NORMAL, "Normal", "عادية" },
    { UIS_VAL_FAST, "Fast", "سريعة" },
    { UIS_LBL_BOARD_THEME, "Board theme", "مظهر الرقعة" },
    { UIS_LBL_UI_ANIMATIONS, "UI animations", "حركات الواجهة" },
    { UIS_VAL_ON_F, "On", "مفعّلة" },
    { UIS_VAL_OFF_F, "Off", "معطّلة" },
    { UIS_VAL_ON_M, "On", "مفعّل" },
    { UIS_VAL_OFF_M, "Off", "معطّل" },
    { UIS_LBL_GUIDER, "Guider", "المرشد" },
    { UIS_GUIDER_DECLINED, "Guider - declined", "المرشد - تم رفضه" },
    { UIS_GUIDER_NOT_SETUP, "Guider - not set up yet", "المرشد - لم يُعدّ بعد" },
    { UIS_LBL_RESET_GUIDER, "Reset the Guider", "إعادة تعيين المرشد" },
    { UIS_RESET_CONFIRM, "Reset the Guider - press again to confirm", "إعادة تعيين المرشد - اضغط مرة أخرى للتأكيد" },
    { UIS_LBL_TOUR, "Guider's tour", "جولة المرشد" },
    { UIS_VAL_NOT_SETUP, "not set up yet", "لم تُعدّ بعد" },
    { UIS_VAL_DECLINED_F, "declined", "تم رفضها" },
    { UIS_VAL_DECLINED_M, "declined", "تم رفضه" },
    { UIS_VAL_SWITCHED_OFF, "he is switched off", "المرشد معطّل" },
    { UIS_VAL_TOUR_ANSWER_MAIN, "answer him at the Main menu", "أجب عنه في القائمة الرئيسية" },
    { UIS_VAL_START, "Start", "ابدأ" },
    { UIS_VAL_TOUR_PAUSED_GUIDE, "Paused for the guide", "متوقفة مؤقتًا أثناء الدليل" },
    { UIS_VAL_END_TOUR, "End tour", "إنهاء الجولة" },
    { UIS_VAL_TOUR_COMPLETED_REPLAY, "Completed - Replay", "اكتملت - إعادة" },
    { UIS_LBL_GUIDE, "Guider's guide", "دليل المرشد" },
    { UIS_VAL_GUIDE_ASK_HERE, "he will ask you here", "سيسألك هنا" },
    { UIS_VAL_END_GUIDE, "End guide", "إنهاء الدليل" },
    { UIS_VAL_GUIDE_COMPLETED_REPLAY, "Completed - Replay", "اكتمل - إعادة" },
    { UIS_LBL_LANGUAGE_ROW, "Language", "اللغة" },
    { UIS_VAL_ENGLISH, "English", "الإنجليزية" },
    { UIS_VAL_ARABIC, "Arabic", "العربية" },
    { UIS_VAL_NOT_CHOSEN, "not chosen yet", "لم تُختر بعد" },
    // Graphics rows (GFX-01..20)
    { UIS_LBL_PRESET, "Preset", "الإعداد المسبق" },
    { UIS_VAL_RECOMMENDED, "Recommended", "موصى به" },
    { UIS_VAL_TIER_LOW, "Low", "منخفض" },
    { UIS_VAL_TIER_HIGH, "High", "عالٍ" },
    { UIS_VAL_TIER_VERY_HIGH, "Very High", "عالٍ جدًا" },
    { UIS_VAL_CUSTOM, "Custom", "مخصص" },
    { UIS_LBL_PIECE_SHADOWS, "Piece shadows", "ظلال القطع" },
    { UIS_VAL_BLOB, "Blob", "بقعة" },
    { UIS_VAL_PROJECTED, "Projected", "مسقطة" },
    { UIS_LBL_SCENE_SHADOWS, "Scene shadows", "ظلال المشهد" },
    { UIS_LBL_SCENE_DETAIL, "Scene detail", "تفاصيل المشهد" },
    { UIS_VAL_LOW_F, "Low", "منخفضة" },
    { UIS_VAL_MEDIUM_F, "Medium", "متوسطة" },
    { UIS_VAL_HIGH_F, "High", "عالية" },
    { UIS_LBL_SHADOW_MAP, "Shadow map", "خريطة الظل" },
    { UIS_LBL_PIECE_ANIMATION, "Piece animation", "حركة القطع" },
    { UIS_LBL_PERF_OVERLAY, "Performance overlay", "عرض الأداء" },
    { UIS_LBL_FULLSCREEN, "Fullscreen", "ملء الشاشة" },
    { UIS_LBL_RESOLUTION, "Resolution", "الدقة" },
    { UIS_VAL_NATIVE, "Native", "الأصلية" },
    { UIS_VAL_CHECKING, "(checking...)", "(جارٍ التحقق...)" },
    { UIS_VAL_CONFIRMING, "(confirming...)", "(جارٍ التأكيد...)" },
    { UIS_LBL_CINEMATIC_CAMERA, "Cinematic camera", "الكاميرا السينمائية" },
    { UIS_LBL_RENDERER, "Renderer", "العرض" },
    { UIS_VAL_CLASSIC, "Classic", "Classic" },
    { UIS_VAL_RICH_BETA, "Rich (Beta)", "Rich (تجريبي)" },
    { UIS_VAL_RICH_UNAVAILABLE, "Rich (unavailable - Classic)", "Rich (غير متاح - Classic)" },
    { UIS_LBL_TIGHT_CULLING, "Tight culling", "الإخفاء المحكم" },
    { UIS_LBL_FRAME_RATE, "Frame rate", "معدل الإطارات" },
    { UIS_VAL_UNLIMITED, "Unlimited", "غير محدود" },
    { UIS_LBL_POST_PROCESSING, "Post processing", "المعالجة اللاحقة" },
    { UIS_VAL_ON_UNAVAILABLE_F, "On (unavailable)", "مفعّلة (غير متاحة)" },
    { UIS_LBL_HDR_MSAA, "HDR MSAA", "HDR MSAA" },
    { UIS_FMT_MSAA_ACTIVE, "(%dx active)", "(المفعّل %dx)" },
    { UIS_SUFFIX_UNAVAILABLE_M, "(unavailable)", "(غير متاح)" },
    { UIS_SUFFIX_INACTIVE, "(inactive)", "(غير نشط)" },
    { UIS_LBL_FXAA, "FXAA", "FXAA" },
    { UIS_VAL_ON_INACTIVE_M, "On (inactive)", "مفعّل (غير نشط)" },
    { UIS_LBL_ANISO, "Aniso filtering", "التصفية متباينة الخواص" },
    { UIS_SUFFIX_UNAVAILABLE_F, "(unavailable)", "(غير متاحة)" },
    { UIS_FMT_ANISO_MAX, "(max %dx)", "(الحد الأقصى %dx)" },
    { UIS_LBL_BOARD_DETAIL, "Board detail", "تفاصيل الرقعة" },
    { UIS_VAL_GUIDE_ASK_SETTINGS, "he has a question for you on Settings first", "لديه سؤال لك في الإعدادات أولًا" },
    // ---- data entries (wired in the brief's Step 2) ----
    // page furniture and titles (§2.6/2.7/2.8)
    { UIS_MENU_SUBTITLE, "a game of chess", "لعبة شطرنج" },
    { UIS_MENU_FOOTER_HINT, "Arrows + Enter, or the mouse  -  M: music on/off", "الأسهم + Enter، أو الفأرة - M: تشغيل/إيقاف الموسيقى" },
    { UIS_NG_TITLE, "NEW GAME", "لعبة جديدة" },
    { UIS_NG_SUBTITLE, "Set up your game", "جهّز لعبتك" },
    { UIS_PAUSE_TITLE, "PAUSED", "إيقاف مؤقت" },
    { UIS_SETTINGS_TITLE, "SETTINGS", "الإعدادات" },
    { UIS_GRAPHICS_TITLE, "GRAPHICS", "الرسوميات" },
    { UIS_CONTROLS_TITLE, "CONTROLS", "التحكم" },
    { UIS_PAGE_FOOTER_CHANGE, "Left / Right to change a setting - saved automatically", "السهم الأيسر / الأيمن لتغيير إعداد - يُحفظ تلقائيًا" },
    { UIS_PAGE_FOOTER_BACK, "Esc to go back", "Esc للرجوع" },
    { UIS_CONTROLS_FOOTER, "Esc or click to go back", "Esc أو انقر للرجوع" },
    // Look cards (CARD-01..07)
    { UIS_CARD_ACTIVE, "Active", "نشط" },
    { UIS_CARD_NOT_AVAILABLE, "Not available on this PC", "غير متاح على هذا الجهاز" },
    { UIS_CARD_CLASSIC_RUNNING, "Classic is running", "Classic قيد التشغيل" },
    { UIS_CARD_RICH_LINE1, "Rendered light, soft shadows,", "ضوء مُصيَّر وظلال ناعمة،" },
    { UIS_CARD_RICH_LINE2, "the full room", "والغرفة كاملة" },
    { UIS_CARD_CLASSIC_LINE1, "Deep colours, stencil shadows,", "ألوان عميقة وظلال استنسل،" },
    { UIS_CARD_CLASSIC_LINE2, "the original look", "المظهر الأصلي" },
    // music control (MUS-01..04)
    { UIS_FMT_TRACK, "TRACK %d/%d", "المقطع %d/%d" },
    { UIS_FMT_MUTED, "MUTED %d/%d", "مكتوم %d/%d" },
    { UIS_MUSIC_AUTO_ON, "AUTO ON", "تلقائي: يعمل" },
    { UIS_MUSIC_AUTO_OFF, "AUTO OFF", "تلقائي: متوقف" },
    // meters (MT-01/02, MT-LV, MT-NT)
    { UIS_METER_VISUAL, "VISUAL IMPACT", "التأثير البصري" },
    { UIS_METER_COST, "PERFORMANCE COST", "كلفة الأداء" },
    { UIS_MLV_NONE, "None", "لا شيء" },
    { UIS_MLV_MINIMAL, "Minimal", "ضئيل" },
    { UIS_MLV_LOW, "Low", "منخفض" },
    { UIS_MLV_MEDIUM, "Medium", "متوسط" },
    { UIS_MLV_HIGH, "High", "عالٍ" },
    { UIS_MLV_HEAVY, "Heavy", "ثقيل" },
    { UIS_MNT_NONE, "None", "لا شيء" },
    { UIS_MNT_NEGLIGIBLE, "Negligible", "ضئيلة" },
    { UIS_MNT_DISPLAY, "Display", "الشاشة" },
    { UIS_MNT_FOLLOWS_SCREEN, "Follows your screen size", "تتبع حجم شاشتك" },
    { UIS_MNT_PIECE_MAP, "Piece map remains", "خريطة القطع تبقى" },
    { UIS_MNT_NO_GPU_GAIN, "No measured GPU gain", "لا مكسب مقاس للرسوميات" },
    { UIS_MNT_LEAST_GPU, "Least GPU work", "أقل عمل للرسوميات" },
    { UIS_MNT_MORE_GPU, "More GPU work", "عمل أكثر للرسوميات" },
    { UIS_MNT_MOST_GPU, "Most GPU work", "أكثر عمل للرسوميات" },
    { UIS_MNT_RICH_ONLY, "Rich only", "Rich فقط" },
    { UIS_MNT_RICH_POST_ONLY, "Rich + Post only", "Rich + اللاحقة فقط" },
    { UIS_MNT_CLASSIC_RICH, "Classic + Rich", "Classic + Rich" },
    { UIS_MNT_BOARD_ONLY, "Board only", "الرقعة فقط" },
    // Settings descriptions (D-SET-06/08/09/10)
    { UIS_D_SET_GUIDER, "The Guider. When off, he disappears completely - no comments, no tutorial, no appearances - until you turn him back on. His progress and memory are kept.", "المرشد. حين يكون معطّلًا يختفي تمامًا - لا تعليقات، لا شرح، لا ظهور - حتى تعيد تفعيله. تقدّمه وذاكرته محفوظان." },
    { UIS_D_SET_TOUR, "His guided tour of the game: starting a game, your first move, and the keys that matter - M for the music, B for the room, H for a hint. It goes at your pace and resumes where you left it.", "جولته المصحوبة في اللعبة: بدء لعبة، ونقلتك الأولى، والمفاتيح المهمة - M للموسيقى، وB للغرفة، وH لتلميح. تسير على إيقاعك وتستأنف من حيث توقفت." },
    { UIS_D_SET_GUIDE, "His guided tour of these very settings: the sounds, the room, the board's clothes - and his own rows at the end. He talks, you drive.", "جولته المصحوبة في هذه الإعدادات نفسها: الأصوات، والغرفة، وملابس الرقعة - وصفوفه هو في النهاية. هو يتحدث، وأنت تقود." },
    { UIS_D_SET_LANGUAGE, "The language of the whole game - menus, buttons and the Guider. When you change it, the Guider speaks a line first; everything switches once he finishes.", "لغة اللعبة كلها: القوائم والأزرار والمرشد. عند تغييرها يقول المرشد جملة أولًا، ثم يتبدّل كل شيء بمجرد أن ينتهي." },
    // Graphics descriptions (D-GFX-00a..19)
    { UIS_D_GFX_00A, "Recommended for your hardware and display size. Change any of the nine quality options and it is yours.", "موصى به لجهازك وحجم شاشتك. غيّر أي خيار من خيارات الجودة التسعة ويصبح لك." },
    { UIS_D_GFX_00B, "Your own mix of the nine options below.", "مزيجك الخاص من الخيارات التسعة التالية." },
    { UIS_D_GFX_00C, "Sets all nine graphics options below in one go.", "يضبط خيارات الرسوميات التسعة التالية دفعة واحدة." },
    { UIS_D_GFX_01A, "Pieces cast real shadows from the light, soft at the edges.", "تلقي القطع ظلالًا حقيقية من الضوء، ناعمة عند الحواف." },
    { UIS_D_GFX_01B, "Pieces cast real shadows from the light, with sharp edges.", "تلقي القطع ظلالًا حقيقية من الضوء، ذات حواف حادة." },
    { UIS_D_GFX_01C, "A soft dark disc under each piece instead of a real shadow.", "قرص داكن ناعم تحت كل قطعة بدلًا من ظل حقيقي." },
    { UIS_D_GFX_01D, "Pieces cast no shadow on the board.", "لا تلقي القطع أي ظل على الرقعة." },
    { UIS_D_GFX_02A, "The room, furniture and scenery cast shadows too.", "الغرفة والأثاث والمنظر تلقي ظلالًا أيضًا." },
    { UIS_D_GFX_02B, "Nothing casts shadows - neither the room nor the pieces.", "لا شيء يلقي ظلًا - لا الغرفة ولا القطع." },
    { UIS_D_GFX_02C, "Only the pieces cast shadows - the room stays unshadowed.", "القطع وحدها تلقي الظلال - الغرفة تبقى بلا ظلال." },
    { UIS_D_GFX_03A, "Close-up shadows, high-detail pieces, full room dressing and the inlaid board.", "ظلال قريبة، وقطع عالية التفاصيل، وغرفة مكتملة التجهيز، ورقعة مرصّعة." },
    { UIS_D_GFX_03B, "No close-up shadow pass, simpler pieces and a plainer room.", "لا مرور ظلال قريبة، وقطع أبسط، وغرفة أخف." },
    { UIS_D_GFX_03C, "One shadow pass and the simplest models throughout.", "مرور ظل واحد وأبسط النماذج في كل شيء." },
    { UIS_D_GFX_03D, "High-detail pieces, full room dressing and the inlaid board.", "قطع عالية التفاصيل، وغرفة مكتملة التجهيز، ورقعة مرصّعة." },
    { UIS_D_GFX_03E, "Simpler pieces and a plainer room.", "قطع أبسط وغرفة أخف." },
    { UIS_D_GFX_03F, "The simplest models throughout.", "أبسط النماذج في كل شيء." },
    { UIS_D_GFX_04A, "The finest shadow edges - four times the shadow memory of 2048.", "أدق حواف للظلال - أربعة أضعاف ذاكرة ظلال 2048." },
    { UIS_D_GFX_04B, "The sharpest shadow edges.", "أحدّ حواف للظلال." },
    { UIS_D_GFX_04C, "Softer shadow edges.", "حواف ظلال أنعم." },
    { UIS_D_GFX_04D, "The softest shadow edges - shadows look faint and blurry.", "أنعم حواف للظلال - تبدو الظلال خافتة وضبابية." },
    { UIS_D_GFX_05A, "Pieces glide to their new square instead of jumping.", "تنزلق القطع إلى مربعها الجديد بدلًا من القفز." },
    { UIS_D_GFX_05B, "Pieces jump straight to their new square.", "تقفز القطع مباشرة إلى مربعها الجديد." },
    { UIS_D_GFX_06A, "Shows the frame rate and frame times on screen.", "يعرض معدل الإطارات وأزمنتها على الشاشة." },
    { UIS_D_GFX_06B, "The frame-rate readout is hidden.", "قراءة معدل الإطارات مخفية." },
    { UIS_D_GFX_07A, "Plays on the whole screen.", "تُلعب على الشاشة كاملة." },
    { UIS_D_GFX_07B, "Plays in a window.", "تُلعب في نافذة." },
    { UIS_D_GFX_08A, "Switching the display - the new mode is being checked before you are asked.", "جارٍ تبديل الشاشة - يُتحقق من الوضع الجديد قبل أن تُسأل." },
    { UIS_D_GFX_08B, "The new mode is on screen. Enter keeps it; Esc or the countdown running out reverts it.", "الوضع الجديد على الشاشة. Enter يُبقيه؛ وEsc أو انتهاء العد التنازلي يتراجع عنه." },
    { UIS_D_GFX_08C, "Windowed size is capped by your desktop - fullscreen can still use the full size.", "حجم النافذة محدود بسطح مكتبك - وملء الشاشة ما زال يستطيع استخدام الحجم الكامل." },
    { UIS_D_GFX_08D, "Native: the window is 700x700 and fullscreen uses your display's own resolution.", "الأصلية: النافذة 700x700 وملء الشاشة يستخدم دقة شاشتك نفسها." },
    { UIS_D_GFX_08E, "Larger than your display's %dx%d - windowed use only; fullscreen will refuse it by name.", "أكبر من شاشتك %dx%d - للاستخدام في نافذة فقط؛ وملء الشاشة سيرفضه صراحةً." },
    { UIS_D_GFX_08F, "Windowed mode uses %dx%d; fullscreen switches the display to it directly - already confirmed on this monitor.", "الوضع في نافذة يستخدم %dx%d؛ وملء الشاشة يبدّل الشاشة إليه مباشرة - وقد أُكّد على هذه الشاشة من قبل." },
    { UIS_D_GFX_08G, "Your display does not offer %dx%d - windowed use only; fullscreen will refuse it by name.", "شاشتك لا توفر %dx%d - للاستخدام في نافذة فقط؛ وملء الشاشة سيرفضه صراحةً." },
    { UIS_D_GFX_08H, "Windowed mode uses %dx%d; fullscreen switches the display to it, with a 15-second confirmation.", "الوضع في نافذة يستخدم %dx%d؛ وملء الشاشة يبدّل الشاشة إليه، مع تأكيد مدته 15 ثانية." },
    { UIS_D_GFX_09A, "Moves the gameplay camera to a lower, closer, table-level view.", "ينقل كاميرا اللعب إلى منظر أخفض وأقرب، بمستوى الطاولة." },
    { UIS_D_GFX_09B, "The gameplay camera sits at the standard higher, wider view.", "كاميرا اللعب في المنظر القياسي الأعلى والأوسع." },
    { UIS_D_GFX_10A, "Per-pixel lighting and the Rich material-rendering path.", "إضاءة لكل بكسل ومسار تصيير مواد Rich." },
    { UIS_D_GFX_10B, "Rich could not start on this machine, so the game is using Classic.", "تعذّر بدء Rich على هذا الجهاز، لذا تستخدم اللعبة Classic." },
    { UIS_D_GFX_10C, "The original flat look - simple shading, no soft shadows.", "المظهر المسطح الأصلي - تظليل بسيط، بلا ظلال ناعمة." },
    { UIS_D_GFX_11A, "In Rich + High scenes with a close-up map, skips objects outside it. It trades CPU checks for fewer draws.", "في مشاهد Rich + عالية مع خريطة قريبة، يتخطى الأجسام خارجها. يستبدل فحوصات المعالج برسم أقل." },
    { UIS_D_GFX_11B, "Only works with Rich + High detail - no effect under the current settings.", "يعمل فقط مع تفاصيل Rich + عالية - بلا تأثير مع الإعدادات الحالية." },
    { UIS_D_GFX_11C, "Everything is drawn into every shadow map, seen or not.", "كل شيء يُرسم في كل خريطة ظل، ظاهرًا كان أم لا." },
    { UIS_D_GFX_12A, "At most 60 frames a second, however fast you move the camera.", "60 إطارًا في الثانية كحد أقصى، مهما أسرعت في تحريك الكاميرا." },
    { UIS_D_GFX_12B, "At most 120 frames a second - extra draws during fast input; camera easing still updates on the 16 ms logic timer.", "120 إطارًا في الثانية كحد أقصى - رسم إضافي أثناء الإدخال السريع؛ وتخفيف الكاميرا ما زال يُحدّث على مؤقّت المنطق 16 مللي ثانية." },
    { UIS_D_GFX_12C, "No cap - frames render as fast as events and the screen allow.", "بلا حد - تُصيَّر الإطارات بأسرع ما تسمح به الأحداث والشاشة." },
    { UIS_D_GFX_13A, "Rich draws directly to the screen without the finishing pass.", "يرسم Rich مباشرة إلى الشاشة دون مرور الإنهاء." },
    { UIS_D_GFX_13B, "Post processing is a Rich-only path - inactive with Classic.", "المعالجة اللاحقة مسار خاص بـ Rich - غير نشطة مع Classic." },
    { UIS_D_GFX_13C, "Bloom on the brightest highlights, the tone curve and a soft vignette in one finishing pass, then FXAA smoothing.", "توهج على ألمع الإبرازات، ومنحنى الدرجات وتظليل خفيف للأطراف في مرور إنهاء واحد، ثم تنعيم FXAA." },
    { UIS_D_GFX_13D, "Only works with the Rich renderer - no effect under the current settings.", "يعمل فقط مع مُصيِّر Rich - بلا تأثير مع الإعدادات الحالية." },
    { UIS_D_GFX_14A, "HDR MSAA is used only with Rich + Post processing - inactive under the current settings.", "لا يُستخدم HDR MSAA إلا مع معالجة Rich + اللاحقة - غير نشط مع الإعدادات الحالية." },
    { UIS_D_GFX_14B, "Single-sample HDR rendering - FXAA provides the finishing edge smoothing.", "تصيير HDR بعينة واحدة - يوفر FXAA تنعيم الحواف الختامي." },
    { UIS_D_GFX_14C, "Single-sample HDR rendering, with no FXAA finishing pass.", "تصيير HDR بعينة واحدة، دون مرور إنهاء FXAA." },
    { UIS_D_GFX_14D, "Only works with Rich + Post processing - no effect under the current settings.", "يعمل فقط مع معالجة Rich + اللاحقة - بلا تأثير مع الإعدادات الحالية." },
    { UIS_D_GFX_14E, "This machine could not give the HDR picture a multisample target - single-sample this session.", "تعذّر على هذا الجهاز منح صورة HDR هدفًا متعدد العينات - عينة واحدة في هذه الجلسة." },
    { UIS_D_GFX_14F, "Running at 2x this session - the requested count could not be allocated here.", "يعمل بـ 2x في هذه الجلسة - تعذّر تخصيص العدد المطلوب هنا." },
    { UIS_D_GFX_14G, "The HDR picture is sampled twice per pixel - steadier edges on pieces, board and furniture.", "تُعايَن صورة HDR مرتين لكل بكسل - حواف أثبت على القطع والرقعة والأثاث." },
    { UIS_D_GFX_14H, "The HDR picture is sampled four times per pixel - the cleanest edges, above all in motion.", "تُعايَن صورة HDR أربع مرات لكل بكسل - أنظف الحواف، لا سيما أثناء الحركة." },
    { UIS_D_GFX_15A, "The finished picture is shown exactly as the tone map leaves it - no softening pass.", "تُعرض الصورة النهائية كما يتركها تعيين الدرجات تمامًا - دون مرور تنعيم." },
    { UIS_D_GFX_15B, "FXAA applies only to Rich + Post processing - inactive under the current settings.", "لا ينطبق FXAA إلا على معالجة Rich + اللاحقة - غير نشط مع الإعدادات الحالية." },
    { UIS_D_GFX_15C, "Only works with Rich + Post processing - no effect under the current settings.", "يعمل فقط مع معالجة Rich + اللاحقة - بلا تأثير مع الإعدادات الحالية." },
    { UIS_D_GFX_15D, "A final light pass tidies the edges HDR MSAA leaves behind - MSAA does most of this work now.", "مرور خفيف أخير يرتّب الحواف التي يتركها HDR MSAA - يقوم MSAA بمعظم هذا العمل الآن." },
    { UIS_D_GFX_15E, "A final light pass softens jagged edges in the finished picture.", "مرور خفيف أخير ينعّم الحواف المسننة في الصورة النهائية." },
    { UIS_D_GFX_16A, "Textures are sampled plain - distant and angled surfaces shimmer and smear as the camera moves.", "تُعايَن الخامات ببساطة - الأسطح البعيدة والمائلة تلمع وتتلطخ أثناء حركة الكاميرا." },
    { UIS_D_GFX_16B, "This graphics hardware cannot do anisotropic filtering - your setting is saved and returns on hardware that can.", "عتاد رسومياتك لا يستطيع التصفية متباينة الخواص - إعدادك محفوظ ويعود على عتاد يستطيع." },
    { UIS_D_GFX_16C, "Sharper sampling along angled surfaces, capped by this hardware at the level shown. Works in Classic and Rich.", "معاينة أحدّ على الأسطح المائلة، محدودة بهذا العتاد عند المستوى المعروض. تعمل في Classic وRich." },
    { UIS_D_GFX_16D, "Sharper sampling along angled surfaces keeps distant textures clear - the Garden grass and the far side of the board gain most. Works in Classic and Rich.", "معاينة أحدّ على الأسطح المائلة تُبقي الخامات البعيدة واضحة - عشب الحديقة والجانب البعيد من الرقعة يكسبان أكثر. تعمل في Classic وRich." },
    { UIS_D_GFX_17A, "A faint wood relief on the board, made from the game's own grain. Rich renderer only.", "نقش خشبي خافت على الرقعة، مصنوع من حبيبات اللعبة نفسها. مُصيِّر Rich فقط." },
    { UIS_D_GFX_17B, "A faint wood relief on the board, made from the game's own grain - it catches the light as the camera moves.", "نقش خشبي خافت على الرقعة، مصنوع من حبيبات اللعبة نفسها - يلتقط الضوء أثناء حركة الكاميرا." },
    { UIS_D_GFX_17C, "The board shades from flat normals - no relief.", "تُظلَّل الرقعة بأسطح مستوية - بلا نقش." },
    { UIS_D_GFX_18, "His guided tour of the graphics: the big lever, the detail, the shadows, the two wardrobes. He talks, you drive.", "جولته في الرسوميات: الرافعة الكبيرة، والتفاصيل، والظلال، والخزانتان. هو يتحدث وأنت تقود." },
    { UIS_D_GFX_19, "Meters: Visual impact is how much an option changes the picture; Performance cost is the rendering work it adds.", "المقياسان: التأثير البصري هو مدى تغيير الخيار للصورة؛ وكلفة الأداء هي عمل التصيير الذي يضيفه." },
    // Controls actions (CTL-L1..L10, CTL-R1..R12)
    { UIS_CTL_L1, "Select a piece / move it", "اختر قطعة / حرّكها" },
    { UIS_CTL_L2, "Orbit the camera", "أدر الكاميرا" },
    { UIS_CTL_L3, "Zoom", "التكبير والتصغير" },
    { UIS_CTL_L4, "Review the game", "مراجعة اللعبة" },
    { UIS_CTL_L5, "Undo (in review: back to live)", "التراجع (في المراجعة: عودة إلى اللعب)" },
    { UIS_CTL_L6, "Flip the board", "اقلب الرقعة" },
    { UIS_CTL_L7, "Hint", "تلميح" },
    { UIS_CTL_L8, "Info panel on / off", "لوحة المعلومات: تشغيل / إيقاف" },
    { UIS_CTL_L9, "Cinematic camera on / off", "الكاميرا السينمائية: تشغيل / إيقاف" },
    { UIS_CTL_L10, "Pause / back", "إيقاف مؤقت / رجوع" },
    { UIS_CTL_R1, "AI on / off", "الحاسوب: تشغيل / إيقاف" },
    { UIS_CTL_R2, "AI plays the other colour", "الحاسوب يلعب باللون الآخر" },
    { UIS_CTL_R3, "Difficulty", "الصعوبة" },
    { UIS_CTL_R4, "Time control", "ضبط الوقت" },
    { UIS_CTL_R5, "Theme", "المظهر" },
    { UIS_CTL_R6, "Offer a draw", "اعرض التعادل" },
    { UIS_CTL_R7, "Resign (press twice)", "استسلم (اضغط مرتين)" },
    { UIS_CTL_R8, "Save / load PGN", "حفظ / تحميل PGN" },
    { UIS_CTL_R9, "Music on / off", "الموسيقى: تشغيل / إيقاف" },
    { UIS_CTL_R10, "New game / restart", "لعبة جديدة / إعادة" },
    { UIS_CTL_R11, "Scene", "المشهد" },
    { UIS_CTL_R12, "Fullscreen", "ملء الشاشة" },
    // HUD (§2.10)
    { UIS_HUD_YOU, "YOU", "أنت" },
    { UIS_HUD_WHITE, "WHITE", "الأبيض" },
    { UIS_HUD_BLACK, "BLACK", "الأسود" },
    { UIS_HUD_COMPUTER, "COMPUTER", "الحاسوب" },
    { UIS_HUD_PROMO, "Choose your promotion piece", "اختر قطعة الترقية" },
    { UIS_FMT_HUD_EVAL, "Eval %+.1f", "التقييم %+.1f" },
    { UIS_FMT_HUD_MATERIAL, "Material White/Black %+.1f", "أفضلية المواد (الأبيض/الأسود) %+.1f" },
    { UIS_FMT_HUD_CLOCK_THEME, "Clock  %s    Theme  %s", "الوقت: %s  المظهر: %s" },
    { UIS_HUD_TAB, "Tab", "Tab" },
    { UIS_HUD_TAB_COLLAPSE, "Tab - collapse", "Tab - طيّ" },
    // status lines (§2.11; ST-15/ST-16/ST-41 count-formatted, absent)
    { UIS_ST_01, "White to move", "دور الأبيض" },
    { UIS_ST_02, "Black to move", "دور الأسود" },
    { UIS_ST_03_W, "White to move - Check!", "دور الأبيض - كش!" },
    { UIS_ST_03_B, "Black to move - Check!", "دور الأسود - كش!" },
    { UIS_ST_04, "Checkmate - White wins!", "كش مات - فاز الأبيض!" },
    { UIS_ST_05, "Checkmate - Black wins!", "كش مات - فاز الأسود!" },
    { UIS_ST_06, "Stalemate - Draw", "جمود - تعادل" },
    { UIS_ST_07, "Draw - fifty-move rule", "تعادل - قاعدة الخمسين نقلة" },
    { UIS_ST_08, "Draw - insufficient material", "تعادل - مادة غير كافية" },
    { UIS_ST_09, "Draw - threefold repetition", "تعادل - تكرار ثلاثي" },
    { UIS_ST_10, "Could not write game.pgn", "تعذّرت كتابة game.pgn" },
    { UIS_ST_11, "Saved to game.pgn", "حُفظت في game.pgn" },
    { UIS_ST_12, "PGN load failed - the file is malformed - your game was kept", "فشل تحميل PGN - الملف تالف - احتُفظ بلعبتك" },
    { UIS_ST_13, "PGN load failed - no moves found - your game was kept", "فشل تحميل PGN - لم يتم العثور على نقلات - احتُفظ بلعبتك" },
    { UIS_ST_14, "game.pgn not found", "لم يتم العثور على game.pgn" },
    { UIS_ST_17, "Reviewing move %d of %d - U for live", "مراجعة النقلة %d من %d - U للعودة إلى اللعب" },
    { UIS_ST_18, "White - press X again to resign", "الأبيض - اضغط X مرة أخرى للاستسلام" },
    { UIS_ST_19, "Black - press X again to resign", "الأسود - اضغط X مرة أخرى للاستسلام" },
    { UIS_ST_20, "White resigned - Black wins!", "استسلم الأبيض - فاز الأسود!" },
    { UIS_ST_21, "Black resigned - White wins!", "استسلم الأسود - فاز الأبيض!" },
    { UIS_ST_22, "The AI already declined - play a move first", "رفض الحاسوب من قبل - العب نقلة أولًا" },
    { UIS_ST_23, "Draw - agreed with the AI", "تعادل - باتفاق مع الحاسوب" },
    { UIS_ST_24, "The AI declines the draw", "الحاسوب يرفض التعادل" },
    { UIS_ST_25, "Draw - agreed", "تعادل - باتفاق" },
    { UIS_ST_26, "Draw already offered - waiting for the reply", "عُرض التعادل من قبل - في انتظار الرد" },
    { UIS_ST_27, "Draw offered - Black: D accepts, a move declines", "عُرض التعادل - الأسود: D للقبول، وأي نقلة للرفض" },
    { UIS_ST_28, "Draw offered - White: D accepts, a move declines", "عُرض التعادل - الأبيض: D للقبول، وأي نقلة للرفض" },
    { UIS_ST_29, "Music output did not respond", "لا يستجيب مخرج الموسيقى" },
    { UIS_ST_30, "Music choice could not be saved", "تعذّر حفظ اختيار الموسيقى" },
    { UIS_ST_31, "That track could not be read", "تعذّرت قراءة ذلك المقطع" },
    { UIS_ST_32, "Music output is stuck - restart the game", "مخرج الموسيقى عالق - أعد تشغيل اللعبة" },
    { UIS_ST_33, "Switch failed - previous track restored", "فشل التبديل - استُعيد المسار السابق" },
    { UIS_ST_34, "Switch failed - music stopped", "فشل التبديل - توقفت الموسيقى" },
    { UIS_ST_35, "Time control: %s", "ضبط الوقت: %s" },
    { UIS_ST_36, "Next game: %s - finish this one or press R", "اللعبة التالية: %s - أنهِ هذه أو اضغط R" },
    { UIS_ST_37, "Time - White wins on time", "الوقت - فاز الأبيض بانتهاء الوقت" },
    { UIS_ST_38, "Time - Black wins on time", "الوقت - فاز الأسود بانتهاء الوقت" },
    { UIS_ST_39, "Choose your promotion piece", "اختر قطعة الترقية" },
    { UIS_ST_40, "Hint: %s", "تلميح: %s" },
    // Pawn status posts (§2.12 + G2/G3 addendum, POST-01..42)
    { UIS_POST_01, "auto-play choice could not be saved", "تعذّر حفظ اختيار التشغيل التلقائي" },
    { UIS_POST_02, "game.pgn not found", "لم يتم العثور على game.pgn" },
    { UIS_POST_03, "he has a question for you first - it appears on this page", "لديه سؤال لك أولًا - يظهر في هذه الصفحة" },
    { UIS_POST_04, "he has a question for you first - it is on the Settings page", "لديه سؤال لك أولًا - إنه في صفحة الإعدادات" },
    { UIS_POST_05, "he is waiting with a question at the Main menu", "ينتظرك بسؤال في القائمة الرئيسية" },
    { UIS_POST_06, "his Graphics guide is in progress - finish it first", "دليله في الرسوميات جارٍ - أنهِه أولًا" },
    { UIS_POST_07, "his Settings guide is in progress - finish it first", "دليله في الإعدادات جارٍ - أنهِه أولًا" },
    { UIS_POST_08, "his tour is in progress - finish it or end it first", "جولته جارية - أكملها أو أنهِها أولًا" },
    { UIS_POST_09, "music choice could not be saved", "تعذّر حفظ اختيار الموسيقى" },
    { UIS_POST_10, "music output did not respond", "مخرج الموسيقى لا يستجيب" },
    { UIS_POST_11, "music output is stuck - restart the game", "مخرج الموسيقى عالق - أعد تشغيل اللعبة" },
    { UIS_POST_12, "music volume was refused by the device", "رفض الجهاز مستوى صوت الموسيقى" },
    { UIS_POST_13, "switch failed - music stopped", "فشل التبديل - توقفت الموسيقى" },
    { UIS_POST_14, "switch failed - previous track restored", "فشل التبديل - استُعيد المسار السابق" },
    { UIS_POST_15, "that track could not be read", "تعذّرت قراءة ذلك المقطع" },
    { UIS_POST_16, "the Guider choice could not be saved", "تعذّر حفظ اختيار المرشد" },
    { UIS_POST_17, "the Guider has been reset", "أُعيد تعيين المرشد" },
    { UIS_POST_18, "the Guider was reset, but the reset could not be saved - it will be retried at startup", "أُعيد تعيين المرشد، لكن تعذّر حفظ إعادة التعيين - ستُعاد المحاولة عند بدء التشغيل" },
    { UIS_POST_19, "the Guider was reset, but the saved settings could not be verified - the reset will be retried at startup", "أُعيد تعيين المرشد، لكن تعذّر التحقق من الإعدادات المحفوظة - ستُعاد محاولة إعادة التعيين عند بدء التشغيل" },
    { UIS_POST_20, "the Guider was reset, but the saved settings could not be verified and the retry could not be saved", "أُعيد تعيين المرشد، لكن تعذّر التحقق من الإعدادات المحفوظة وتعذّر حفظ إعادة المحاولة" },
    { UIS_POST_21, "the guide choice could not be saved", "تعذّر حفظ اختيار الدليل" },
    { UIS_POST_22, "the guide continues here - walk the rows and he will talk", "الدليل مستمر هنا - تنقّل بين الصفوف وسيتحدث" },
    { UIS_POST_23, "the language choice could not be saved", "تعذّر حفظ اختيار اللغة" },
    { UIS_POST_24, "the reset could not be saved - nothing was changed", "تعذّر حفظ إعادة التعيين - لم يتغيّر شيء" },
    { UIS_POST_25, "the tour choice could not be saved", "تعذّر حفظ اختيار الجولة" },
    { UIS_POST_26, "the tour has ended", "انتهت الجولة" },
    { UIS_POST_27, "the tour will begin again at the Main menu", "ستبدأ الجولة من جديد في القائمة الرئيسية" },
    { UIS_POST_28, "the tour will begin at the Main menu", "ستبدأ الجولة في القائمة الرئيسية" },
    { UIS_POST_29, "the guide will begin here in Settings", "سيبدأ الدليل هنا في الإعدادات" },
    { UIS_POST_30, "the guide will begin again here in Settings", "سيبدأ الدليل من جديد هنا في الإعدادات" },
    { UIS_POST_31, "the guide will begin here in Graphics", "سيبدأ الدليل هنا في الرسوميات" },
    { UIS_POST_32, "the guide will begin again here in Graphics", "سيبدأ الدليل من جديد هنا في الرسوميات" },
    { UIS_POST_33, "reset the Guider? activate again to confirm", "إعادة تعيين المرشد؟ اضغط مرة أخرى للتأكيد" },
    { UIS_POST_34, "the tour is parked for the Settings guide - finish that guide first", "الجولة متوقفة من أجل دليل الإعدادات - أنهِ ذلك الدليل أولًا" },
    { UIS_POST_35, "the tour is parked for the Settings guide - start that guide and finish it", "الجولة متوقفة من أجل دليل الإعدادات - ابدأ ذلك الدليل وأنهِه" },
    { UIS_POST_36, "the tour is parked for the Graphics guide - finish that guide first", "الجولة متوقفة من أجل دليل الرسوميات - أنهِ ذلك الدليل أولًا" },
    { UIS_POST_37, "the tour is parked for the Graphics guide - start that guide and finish it", "الجولة متوقفة من أجل دليل الرسوميات - ابدأ ذلك الدليل وأنهِه" },
    { UIS_POST_38, "the tour is paused - the running guide has not taken it over; when it stops, start a guide from its own row - if his question is still unanswered, answer it first", "الجولة متوقفة - الدليل الجاري لم يتولَّها؛ عندما يتوقف ابدأ دليلًا من صفه الخاص - وإن كان سؤاله ما زال بلا إجابة فأجب أولًا" },
    { UIS_POST_39, "the tour is paused - it waits on the Guider's question on the Settings page", "الجولة متوقفة - تنتظر سؤال المرشد في صفحة الإعدادات" },
    { UIS_POST_40, "the tour is paused - it waits on you to start a guide from its own row", "الجولة متوقفة - تنتظر أن تبدأ دليلًا من صفه الخاص" },
    { UIS_POST_41, "the tour is paused - it resumes when no guide is in progress", "الجولة متوقفة - تُستأنف عندما لا يكون أي دليل جاريًا" },
    { UIS_POST_42, "the tour is paused - it resumes once a guide has been started and finished", "الجولة متوقفة - تُستأنف بمجرد بدء دليل وإنهائه" },
    { UIS_POST_43, "settings could not be saved - they apply for this session only", "تعذّر حفظ الإعدادات - تُطبَّق في هذه الجلسة فقط" }, // POST-43 Batch 2A
    // game-over panel (§2.13)
    { UIS_GO_T1, "White wins", "فاز الأبيض" },
    { UIS_GO_T2, "Black wins", "فاز الأسود" },
    { UIS_GO_T3, "Draw", "تعادل" },
    { UIS_GO_T4, "Game over", "انتهت اللعبة" },
    { UIS_GO_S1, "by checkmate", "بكش مات" },
    { UIS_GO_S2, "by stalemate", "بالجمود" },
    { UIS_GO_S3, "on time", "بانتهاء الوقت" },
    { UIS_GO_S4, "by resignation", "بالاستسلام" },
    { UIS_GO_S5, "final result imported from PGN", "نتيجة نهائية مستوردة من PGN" },
    { UIS_GO_S6, "fifty-move rule", "قاعدة الخمسين نقلة" },
    { UIS_GO_S7, "insufficient material", "مادة غير كافية" },
    { UIS_GO_S8, "threefold repetition", "تكرار ثلاثي" },
    { UIS_GO_HINT, "N: new game - arrows: review - P: save PGN", "N: لعبة جديدة - الأسهم: مراجعة - P: حفظ PGN" },
    // resolution overlay + status bodies (§2.14; RES-05 count-formatted, absent)
    { UIS_RES_01, "Resolution Notice", "تنبيه الدقة" },
    { UIS_RES_02, "OK (Enter)", "موافق (Enter)" },
    { UIS_RES_03, "Applying Display Mode...", "جارٍ تطبيق وضع الشاشة..." },
    { UIS_RES_04, "Keep This Resolution?", "الاحتفاظ بهذه الدقة؟" },
    { UIS_RES_06, "Apply (Enter)", "تطبيق (Enter)" },
    { UIS_RES_07, "Revert (Esc)", "تراجع (Esc)" },
    { UIS_RES_B01, "Your display resolution has been restored.", "استُعيدت دقة شاشتك." },
    { UIS_RES_B02, "Your previous resolution could not be restored - still trying. Resolution changes are paused.", "تعذّرت استعادة دقتك السابقة - ما زالت المحاولة جارية. تغييرات الدقة متوقفة مؤقتًا." },
    { UIS_RES_B03, "Could not identify the display - resolution unchanged.", "تعذّر التعرف على الشاشة - الدقة لم تتغيّر." },
    { UIS_RES_B04, "Could not record your current resolution - unchanged.", "تعذّر تسجيل دقتك الحالية - لم يتغيّر شيء." },
    { UIS_RES_B05, "Could not save - resolution unchanged.", "تعذّر الحفظ - الدقة لم تتغيّر." },
    { UIS_RES_B06, "Could not restore your display's original resolution.", "تعذّرت استعادة الدقة الأصلية لشاشتك." },
    { UIS_RES_B07, "Could not save the resolution - reverted.", "تعذّر حفظ الدقة - تم التراجع." },
    { UIS_RES_B08, "Could not restore your display resolution - still fullscreen. Try again.", "تعذّرت استعادة دقة شاشتك - ما زالت الشاشة ممتلئة. حاول مرة أخرى." },
    { UIS_RES_B09, "The window did not fit %dx%d - reverted.", "النافذة لم تناسب %dx%d - تم التراجع." },
    { UIS_RES_B10, "%dx%d did not take effect - reverted.", "لم يُطبَّق %dx%d - تم التراجع." },
    { UIS_RES_B11, "%dx%d is larger than your display's %dx%d - not available.", "%dx%d أكبر من شاشتك %dx%d - غير متاح." },
    { UIS_RES_B12, "%dx%d is not offered by your display.", "شاشتك لا توفر %dx%d." },
    { UIS_RES_B13, "Your display refused %dx%d.", "رفضت شاشتك %dx%d." },
    { UIS_RES_B14, "Could not save the confirmation - reverted.", "تعذّر حفظ تأكيد دقة العرض؛ تم التراجع عن التغيير." }, // gap G5: the Arabic is the ratified wording (Step 2 review), not the builder's provisional line
    // chips (§2.15)
    { UIS_CHIP_NOW, "Now", "الآن" },
    { UIS_CHIP_LATER, "Later", "لاحقًا" },
    { UIS_CHIP_YES, "Yes", "نعم" },
    { UIS_CHIP_NO, "No", "لا" },
    { UIS_CHIP_FINISH_TOUR, "Finish the tour first", "أنهِ الجولة أولًا" },
    { UIS_CHIP_GUIDE_HERE, "Guide me here", "أرشدني هنا" },
    { UIS_GO_S_AGREED, "agreed", "باتفاق" },
    { UIS_GO_S_AGREED_AI, "agreed with the AI", "باتفاق مع الحاسوب" },
    // Online pages (Phase B)
    { UIS_MENU_ONLINE, "Online", "عبر الإنترنت" },
    { UIS_ON_TITLE, "Online", "اللعب عبر الإنترنت" },
    { UIS_ON_SUBTITLE, "Play with a friend over the internet", "العب مع صديق عبر الإنترنت" },
    { UIS_ON_MODE, "Mode", "الوضع" },
    { UIS_ON_HOST, "Host", "المضيف" },
    { UIS_ON_JOIN, "Join", "الضيف" },
    { UIS_ON_RANDOM, "Random", "عشوائي" },
    { UIS_ON_PORT, "Port", "المنفذ" },
    { UIS_ON_START_HOSTING, "Start hosting", "بدء الاستضافة" },
    { UIS_ON_CODE, "Connect code", "رمز الاتصال" },
    { UIS_ON_NAME, "Your name", "اسمك" },
    { UIS_ON_CONNECT, "Connect", "اتصال" },
    { UIS_ON_START_GAME, "Start game", "بدء اللعبة" },
    { UIS_ON_REJECT, "Reject", "رفض" },
    { UIS_ON_CANCEL_HOSTING, "Stop hosting", "إيقاف الاستضافة" },
    { UIS_ON_WAITING_PEER, "Waiting for a player...", "في انتظار لاعب..." },
    { UIS_ON_WAITING_START, "Waiting for the host to start...", "في انتظار بدء المضيف..." },
    { UIS_ON_COPIED, "Code copied", "تم نسخ الرمز" },
    { UIS_ON_UPNP_FAIL, "The router did not open the port - enter a public IP and forward the port by hand, or play on the same network", "لم يفتح الراوتر المنفذ - أدخل العنوان العام وحوّل المنفذ يدويًا، أو العب على نفس الشبكة" },
    { UIS_ON_CGNAT, "Shared internet address - internet hosting may not work", "عنوان إنترنت مشترك - قد لا تعمل الاستضافة عبر الإنترنت" },
    { UIS_ON_PEER_GONE, "Opponent disconnected - waiting...", "انقطع اتصال الخصم - في الانتظار..." },
    { UIS_ON_RECONNECT, "Reconnect", "إعادة الاتصال" },
    { UIS_ON_LEAVE, "Leave session", "مغادرة الجلسة" },
    { UIS_ON_BAD_CODE, "That code does not look right", "يبدو أن هذا الرمز غير صحيح" },
    { UIS_ON_CONNECT_FAILED, "Could not connect", "تعذر الاتصال" },
    { UIS_ON_DESYNC, "The game went out of sync", "خرجت اللعبة عن التزامن" },
    { UIS_ON_AUTH_FAILED, "The host did not accept the code", "لم يقبل المضيف الرمز" },
    { UIS_ON_HOST_ENDED, "The host ended the session", "أنهى المضيف الجلسة" },
    { UIS_ON_CONNECTED, "Connected", "متصل" },
    { UIS_ON_OPPONENT, "Opponent", "الخصم" },
    { UIS_ON_CONNECTION, "Connection", "الاتصال" },
    { UIS_ON_PUBLIC, "Over the internet", "عبر الإنترنت" },
    { UIS_ON_LAN, "Same network", "الشبكة المحلية" },
    { UIS_ON_PUBLIC_IP, "Public IP", "العنوان العام" },
    { UIS_ON_AUTOMATIC, "Automatic", "تلقائي" },
    { UIS_ON_MANUAL_FWD, "Public IP entered by hand - make sure the port is forwarded in your router", "تم إدخال العنوان العام يدويًا - تأكد من تحويل المنفذ في الراوتر" },
    { UIS_ON_ADDR_MISMATCH, "Address mismatch - the router reports a different public address than the one in the code, so the code may not be reachable", "عدم تطابق العنوان - يُبلغ الراوتر عن عنوان عام مختلف عن العنوان الموجود في الرمز، لذا قد لا يمكن الوصول إلى الرمز" },
    { UIS_ON_FWD_LOST, "Port forwarding lost - reconnect may fail", "فُقد تحويل المنفذ - قد تفشل إعادة الاتصال" },
    { UIS_ON_LOCKED, "Online game - local changes are locked", "مباراة عبر الإنترنت - التغييرات المحلية مقفلة" },
    // Batch 1C reconnect/recovery
    { UIS_ON_RECONNECTING, "Reconnecting...", "جارٍ إعادة الاتصال..." },
    { UIS_ON_SYNCING, "Syncing game...", "جارٍ مزامنة المباراة..." },
    { UIS_ON_PEER_GONE_JOINER, "Connection lost - pause and choose Reconnect", "فُقد الاتصال - أوقف مؤقتًا واختر إعادة الاتصال" },
    { UIS_ON_LEGACY, "The other copy is too old to restore this game - both players need the same version", "النسخة الأخرى قديمة جدًا لاستعادة هذه المباراة - يحتاج اللاعبان إلى نفس النسخة" },
    { UIS_ON_RECONNECT_FIRST, "Opponent disconnected - reconnect before resigning or offering a draw", "انقطع اتصال الخصم - أعد الاتصال قبل الاستسلام أو عرض التعادل" },
    { UIS_ON_WAITING_ELAPSED, "Opponent disconnected - waiting %s", "انقطع اتصال الخصم - في الانتظار %s" },
    // Batch 1D terminal/Leave
    { UIS_ON_PEER_LEFT, "Opponent left the session", "غادر الخصم الجلسة" },
    { UIS_ON_GAME_FINISHED, "Game finished", "انتهت المباراة" },
    { UIS_ON_LEAVE_CONFIRM, "Leave session? Code cleared, session ends", "مغادرة الجلسة؟ سيُمسح الرمز وتنتهي الجلسة" },
    { UIS_ON_FINISHED_LEAVE, "Game finished - pause to leave", "انتهت المباراة - أوقف مؤقتًا للمغادرة" },
    { UIS_GO_HINT_ONLINE, "Arrows: review   -   P: save PGN   -   Esc: pause to leave", "الأسهم: المراجعة   -   P: حفظ PGN   -   Esc: إيقاف مؤقت للمغادرة" },
    { UIS_ON_REJECTED, "The host rejected the reconnect", "رفض المضيف إعادة الاتصال" },
    // Batch 2B PGN refusals + generic load-failure post (appended last)
    { UIS_PGN_REFUSED_SETUP, "PGN load failed - the set-up position (FEN) is invalid - your game was kept", "فشل تحميل PGN - وضع البداية (FEN) غير صالح - احتُفظ بلعبتك" },
    { UIS_PGN_REFUSED_CONFLICT, "PGN load failed - the result contradicts the game - your game was kept", "فشل تحميل PGN - النتيجة تتعارض مع اللعبة - احتُفظ بلعبتك" },
    { UIS_PGN_REFUSED_MULTIPLE, "PGN load failed - the file holds more than one game - your game was kept", "فشل تحميل PGN - يحتوي الملف على أكثر من لعبة - احتُفظ بلعبتك" },
    { UIS_PGN_REFUSED_VARIANT, "PGN load failed - this chess variant is not supported - your game was kept", "فشل تحميل PGN - هذا النوع من الشطرنج غير مدعوم - احتُفظ بلعبتك" },
    { UIS_PGN_REFUSED_TOO_LARGE, "PGN load failed - the file is too large - your game was kept", "فشل تحميل PGN - الملف كبير جدًا - احتُفظ بلعبتك" },
    { UIS_PGN_REFUSED_READ, "PGN load failed - the file could not be read - your game was kept", "فشل تحميل PGN - تعذّرت قراءة الملف - احتُفظ بلعبتك" },
    { UIS_POST_PGN_LOAD_FAILED, "PGN load failed - your game was kept", "فشل تحميل PGN - احتُفظ بلعبتك" },
    // Batch 3B-interaction C8 edit-rejection flashes
    { UIS_ON_EDIT_NAME_INVALID, "Name not saved - use 1 to 24 characters", "لم يُحفظ الاسم - استخدم من 1 إلى 24 حرفًا" },
    { UIS_ON_EDIT_PORT_INVALID, "Port not saved - use 1024 to 65535", "لم يُحفظ المنفذ - استخدم من 1024 إلى 65535" },
    { UIS_ON_EDIT_IP_INVALID, "Public IP not saved - check the address", "لم يُحفظ العنوان العام - تحقق من العنوان" },
    { UIS_ON_EDIT_CODE_INVALID, "Code not saved - paste the full connect code", "لم يُحفظ الرمز - الصق رمز الاتصال كاملًا" },
    { UIS_ON_EDIT_TRIMMED, "Input trimmed to the limit", "تم تقصير الإدخال إلى الحد المسموح" },
    { UIS_ON_EDIT_INVALID_CHARS, "Those characters cannot be used here", "لا يمكن استخدام هذه الأحرف هنا" },
};
constexpr bool UiStringsKeyed() {
    if ((int)(sizeof(kUiStrings) / sizeof(kUiStrings[0])) != (int)UIS_COUNT) return false;
    for (int i = 0; i < (int)UIS_COUNT; i++)
        if (kUiStrings[i].id != (UiStrId)i) return false;
    return true;
}
static_assert(UiStringsKeyed(), "kUiStrings entries must be keyed by UiStrId in enum order, one per id");
} // namespace

int UiCommittedLang() {
    // the Pawn's persisted selector is the only source - the same
    // rule PawnEffectiveLang applies to new dialogue lines,
    // widened to the whole game: Arabic iff pawnlang == 1.
    return PawnStateRef().lang == 1 ? 1 : 0;
}

const char* UiStringIn(UiStrId id, int lang) {
    if (id < 0 || id >= UIS_COUNT) return "";
    const UiStrPair& p = kUiStrings[id];
    const char* s = (lang == 1) ? p.ar : p.en;
    return s ? s : "";
}

const char* UiString(UiStrId id) { return UiStringIn(id, UiCommittedLang()); }

// ---------------- Step 2: status renderers ----------------
// Display text for the language-independent status identities
// (Staunton.h; Arabic_Expansion_Status_Enum_Spec.md). Produced
// only at the point of display from (code, payload, language).
// English output is byte-identical to the strings the producers
// composed before the re-keying: fixed texts are the table's EN
// payloads (themselves those strings), and the composed families
// keep the legacy English composition for every value - the
// addendum §2 count grammar applies to Arabic only.

static string UiFormat1(UiStrId id, int lang, const string& a) {
    char buf[1024];
    snprintf(buf, sizeof(buf), UiStringIn(id, lang), a.c_str());
    return buf;
}

// The time-control name as displayed: the notations are names and
// stay; "No clock" is a value and localizes (ui.cpp's row rule).
static string TcNameIn(int idx, int lang) {
    if (idx < 0 || idx >= TC_COUNT) return "";
    if (TC_LIST[idx].id == TC_NO_CLOCK) return UiStringIn(UIS_VAL_NO_CLOCK, lang);
    return TC_LIST[idx].name;
}

// The PGN-load prefix (ST-15/16): English keeps the legacy %d
// composition; Arabic follows addendum §2 - the counted noun is
// the object of the loading verb, in the oblique forms.
static string PgnLoadedPrefix(int n, int lang) {
    if (lang != 1) {
        char b[64];
        snprintf(b, sizeof(b), "Loaded %d moves from PGN", n);
        return b;
    }
    if (n == 0) return "لم يتم تحميل أي نقلات من PGN"; // whole-sentence zero form
    if (n == 1) return "تم تحميل نقلة واحدة من PGN";
    if (n == 2) return "تم تحميل نقلتين من PGN"; // oblique dual
    char b[96];
    if (n <= 10) snprintf(b, sizeof(b), "تم تحميل %d نقلات من PGN", n);
    else snprintf(b, sizeof(b), "تم تحميل %d نقلة من PGN", n);
    return b;
}

static string PgnLoadedDisplay(const GameStatus& st, const GameEndState& end, int lang) {
    const PgnLoadedPayload& p = st.payload.pgn;
    string out = PgnLoadedPrefix(p.moveCount, lang);
    out += " - ";
    if (p.ending == PgnLoadedEndingKind::SideToMove) {
        // the plain side-to-move form - the shipped composition
        // (and census ST-15) carries no check suffix here; spec
        // Note C's derived-check sentence would change the English
        // bytes and has no census form, so it is not applied
        // (Step 2 report, deviation D-1).
        out += UiStringIn(p.sideToMove == Side::White ? UIS_ST_01 : UIS_ST_02, lang);
    } else if (end.kind == GameEndKind::Checkmate || end.kind == GameEndKind::Stalemate ||
               end.kind == GameEndKind::FiftyMove || end.kind == GameEndKind::InsufficientMaterial ||
               end.kind == GameEndKind::Threefold) {
        // board-ended: the position's own end identity's full
        // display, exactly the text ParsePGN used to append whole
        // (spec Note C) - read from gameEnd, never from the payload.
        GameStatus es;
        es.payload.side = end.side;
        es.code = end.kind == GameEndKind::Checkmate ? GS_CHECKMATE
                : end.kind == GameEndKind::Stalemate ? GS_STALEMATE
                : end.kind == GameEndKind::FiftyMove ? GS_DRAW_FIFTY
                : end.kind == GameEndKind::InsufficientMaterial ? GS_DRAW_MATERIAL
                : GS_DRAW_THREEFOLD;
        out += GameStatusDisplayIn(es, end, lang);
    } else {
        // token-ended: the ST-16 suffix forms (the GO title entries
        // carry the same texts).
        out += UiStringIn(p.ending == PgnLoadedEndingKind::WhiteWins ? UIS_GO_T1
                        : p.ending == PgnLoadedEndingKind::BlackWins ? UIS_GO_T2 : UIS_GO_T3, lang);
    }
    return out;
}

// ST-41 (gap G1): the failed-at message. English keeps the legacy
// snprintf for every count; Arabic uses addendum §2's frame with
// the بعد-governed count clause (the zero replaces the clause).
static string PgnFailedAtDisplay(const GameStatus& st, int lang) {
    const string& san = st.payload.san;
    int n = st.payload.count;
    if (lang != 1) {
        char b[512];
        snprintf(b, sizeof(b), "PGN load failed at '%s' after %d moves - your game was kept", san.c_str(), n);
        return b;
    }
    string clause;
    if (n == 0) clause = "قبل أي نقلة"; // whole-clause zero form
    else if (n == 1) clause = "بعد نقلة واحدة";
    else if (n == 2) clause = "بعد نقلتين"; // genitive dual
    else if (n <= 10) { char b[64]; snprintf(b, sizeof(b), "بعد %d نقلات", n); clause = b; }
    else { char b[64]; snprintf(b, sizeof(b), "بعد %d نقلة", n); clause = b; }
    return "فشل تحميل PGN عند '" + san + "' " + clause + " - احتُفظ بلعبتك";
}

string GameStatusDisplayIn(const GameStatus& st, const GameEndState& end, int lang) {
    const GameStatusPayload& p = st.payload;
    switch (st.code) {
        case GS_NONE: return "";
        case GS_SIDE_TO_MOVE:
            if (p.inCheck) return UiStringIn(p.side == Side::White ? UIS_ST_03_W : UIS_ST_03_B, lang);
            return UiStringIn(p.side == Side::White ? UIS_ST_01 : UIS_ST_02, lang);
        case GS_CHECKMATE: return UiStringIn(p.side == Side::White ? UIS_ST_04 : UIS_ST_05, lang);
        case GS_STALEMATE: return UiStringIn(UIS_ST_06, lang);
        case GS_DRAW_FIFTY: return UiStringIn(UIS_ST_07, lang);
        case GS_DRAW_MATERIAL: return UiStringIn(UIS_ST_08, lang);
        case GS_DRAW_THREEFOLD: return UiStringIn(UIS_ST_09, lang);
        case GS_PGN_WRITE_FAILED: return UiStringIn(UIS_ST_10, lang);
        case GS_PGN_SAVED: return UiStringIn(UIS_ST_11, lang);
        case GS_PGN_MALFORMED: return UiStringIn(UIS_ST_12, lang);
        case GS_PGN_NO_MOVES: return UiStringIn(UIS_ST_13, lang);
        case GS_PGN_FAILED_AT: return PgnFailedAtDisplay(st, lang);
        case GS_PGN_NOT_FOUND: return UiStringIn(UIS_ST_14, lang);
        case GS_PGN_REFUSED: // Batch 2B: the typed reason selects the named refusal
            switch (p.pgnReason) {
                case PgnRefusalReason::SetupInvalid: return UiStringIn(UIS_PGN_REFUSED_SETUP, lang);
                case PgnRefusalReason::ConflictingResult: return UiStringIn(UIS_PGN_REFUSED_CONFLICT, lang);
                case PgnRefusalReason::MultipleGames: return UiStringIn(UIS_PGN_REFUSED_MULTIPLE, lang);
                case PgnRefusalReason::Variant: return UiStringIn(UIS_PGN_REFUSED_VARIANT, lang);
                case PgnRefusalReason::TooLarge: return UiStringIn(UIS_PGN_REFUSED_TOO_LARGE, lang);
                case PgnRefusalReason::ReadFailed: return UiStringIn(UIS_PGN_REFUSED_READ, lang);
                case PgnRefusalReason::NoReason: break;
            }
            return UiStringIn(UIS_POST_PGN_LOAD_FAILED, lang);
        case GS_PGN_LOADED: return PgnLoadedDisplay(st, end, lang);
        case GS_REVIEWING: {
            char b[256];
            snprintf(b, sizeof(b), UiStringIn(UIS_ST_17, lang), p.ply, p.total);
            return b;
        }
        case GS_RESIGN_ARM: return UiStringIn(p.side == Side::White ? UIS_ST_18 : UIS_ST_19, lang);
        case GS_RESIGNED: return UiStringIn(p.side == Side::White ? UIS_ST_20 : UIS_ST_21, lang);
        case GS_DRAW_DECLINED_ONCE: return UiStringIn(UIS_ST_22, lang);
        case GS_DRAW_AGREED_AI: return UiStringIn(UIS_ST_23, lang);
        case GS_DRAW_DECLINED_AI: return UiStringIn(UIS_ST_24, lang);
        case GS_DRAW_AGREED: return UiStringIn(UIS_ST_25, lang);
        case GS_DRAW_OFFER_WAITING: return UiStringIn(UIS_ST_26, lang);
        case GS_DRAW_OFFER_OPEN: return UiStringIn(p.side == Side::Black ? UIS_ST_27 : UIS_ST_28, lang);
        case GS_MUSIC_NO_RESPONSE: return UiStringIn(UIS_ST_29, lang);
        case GS_MUSIC_SAVE_FAILED: return UiStringIn(UIS_ST_30, lang);
        case GS_MUSIC_TRACK_UNREADABLE: return UiStringIn(UIS_ST_31, lang);
        case GS_MUSIC_OUTPUT_STUCK: return UiStringIn(UIS_ST_32, lang);
        case GS_MUSIC_SWITCH_RESTORED: return UiStringIn(UIS_ST_33, lang);
        case GS_MUSIC_SWITCH_STOPPED: return UiStringIn(UIS_ST_34, lang);
        case GS_TC_SET: return UiFormat1(UIS_ST_35, lang, TcNameIn(p.tcIndex, lang));
        case GS_TC_NEXT_GAME: return UiFormat1(UIS_ST_36, lang, TcNameIn(p.tcIndex, lang));
        case GS_ONLINE_LOCKED: return UiStringIn(UIS_ON_LOCKED, lang);
        case GS_ONLINE_RECONNECT_FIRST: return UiStringIn(UIS_ON_RECONNECT_FIRST, lang);
        case GS_FLAG_FALL: return UiStringIn(p.side == Side::White ? UIS_ST_37 : UIS_ST_38, lang);
        case GS_COUNT: return ""; // sentinel, never a status
    }
    return "";
}

string GameStatusDisplay(const GameStatus& st, const GameEndState& end) {
    return GameStatusDisplayIn(st, end, UiCommittedLang());
}

string ResStatusDisplayIn(const ResStatus& rs, int lang) {
    char b[512];
    switch (rs.code) {
        case RS_NONE: return "";
        case RS_RESTORED: return UiStringIn(UIS_RES_B01, lang);
        case RS_RECOVERY: return UiStringIn(UIS_RES_B02, lang);
        case RS_NO_DISPLAY: return UiStringIn(UIS_RES_B03, lang);
        case RS_NO_CAPTURE: return UiStringIn(UIS_RES_B04, lang);
        case RS_SAVE_FAILED: return UiStringIn(UIS_RES_B05, lang);
        case RS_NO_ORIGINAL: return UiStringIn(UIS_RES_B06, lang);
        case RS_SAVE_REVERTED: return UiStringIn(UIS_RES_B07, lang);
        case RS_STILL_FULLSCREEN: return UiStringIn(UIS_RES_B08, lang);
        case RS_WINDOW_FIT: snprintf(b, sizeof(b), UiStringIn(UIS_RES_B09, lang), rs.w, rs.h); return b;
        case RS_NOT_APPLIED: snprintf(b, sizeof(b), UiStringIn(UIS_RES_B10, lang), rs.w, rs.h); return b;
        case RS_TOO_BIG: snprintf(b, sizeof(b), UiStringIn(UIS_RES_B11, lang), rs.w, rs.h, rs.cw, rs.ch); return b;
        case RS_NOT_OFFERED: snprintf(b, sizeof(b), UiStringIn(UIS_RES_B12, lang), rs.w, rs.h); return b;
        case RS_REFUSED: snprintf(b, sizeof(b), UiStringIn(UIS_RES_B13, lang), rs.w, rs.h); return b;
        case RS_CONFIRM_SAVE_REVERTED: return UiStringIn(UIS_RES_B14, lang);
        case RS_COUNT: return ""; // sentinel, never a status
    }
    return "";
}

// RES-05: the confirmation countdown. English keeps the legacy
// composition; Arabic follows addendum §2 (بعد + the genitive
// family; the zero is the whole-sentence form).
string ResCountdownDisplayIn(int secs, int lang) {
    if (lang != 1) {
        char b[64];
        snprintf(b, sizeof(b), "Reverting automatically in %d s", secs);
        return b;
    }
    if (secs == 0) return "التراجع تلقائيًا الآن";
    if (secs == 1) return "التراجع تلقائيًا بعد ثانية واحدة";
    if (secs == 2) return "التراجع تلقائيًا بعد ثانيتين"; // genitive dual
    char b[96];
    if (secs <= 10) snprintf(b, sizeof(b), "التراجع تلقائيًا بعد %d ثوانٍ", secs);
    else snprintf(b, sizeof(b), "التراجع تلقائيًا بعد %d ثانية", secs);
    return b;
}

string PawnPostDisplayIn(PawnPostId id, const PawnPostPayload& p, int lang) {
    switch (id) {
        case POST_NONE: return "";
        case POST_CHOICE_SAVE_FAILED:
            switch (p.choice) {
                case PCHOICE_AUTOPLAY: return UiStringIn(UIS_POST_01, lang);
                case PCHOICE_MUSIC: return UiStringIn(UIS_POST_09, lang);
                case PCHOICE_GUIDER: return UiStringIn(UIS_POST_16, lang);
                case PCHOICE_GUIDE: return UiStringIn(UIS_POST_21, lang);
                case PCHOICE_TOUR: return UiStringIn(UIS_POST_25, lang);
                case PCHOICE_LANGUAGE: return UiStringIn(UIS_POST_23, lang);
                case PCHOICE_SETTINGS: return UiStringIn(UIS_POST_43, lang);
                case PCHOICE_COUNT: return ""; // sentinel
            }
            return "";
        case POST_PGN_NOT_FOUND: return UiStringIn(UIS_POST_02, lang);
        case POST_PGN_LOAD_FAILED: return UiStringIn(UIS_POST_PGN_LOAD_FAILED, lang);
        case POST_QUESTION_THIS_PAGE: return UiStringIn(UIS_POST_03, lang);
        case POST_QUESTION_ON_SETTINGS: return UiStringIn(UIS_POST_04, lang);
        case POST_QUESTION_AT_MAIN: return UiStringIn(UIS_POST_05, lang);
        case POST_GUIDE_GFX_IN_PROGRESS: return UiStringIn(UIS_POST_06, lang);
        case POST_GUIDE_SET_IN_PROGRESS: return UiStringIn(UIS_POST_07, lang);
        case POST_TOUR_IN_PROGRESS: return UiStringIn(UIS_POST_08, lang);
        case POST_MUSIC_NO_RESPONSE: return UiStringIn(UIS_POST_10, lang);
        case POST_MUSIC_OUTPUT_STUCK: return UiStringIn(UIS_POST_11, lang);
        case POST_MUSIC_VOLUME_REFUSED: return UiStringIn(UIS_POST_12, lang);
        case POST_MUSIC_SWITCH_STOPPED: return UiStringIn(UIS_POST_13, lang);
        case POST_MUSIC_SWITCH_RESTORED: return UiStringIn(UIS_POST_14, lang);
        case POST_TRACK_UNREADABLE: return UiStringIn(UIS_POST_15, lang);
        case POST_GUIDER_RESET: return UiStringIn(UIS_POST_17, lang);
        case POST_RESET_SAVE_RETRY: return UiStringIn(UIS_POST_18, lang);
        case POST_RESET_VERIFY_RETRY: return UiStringIn(UIS_POST_19, lang);
        case POST_RESET_VERIFY_NO_RETRY: return UiStringIn(UIS_POST_20, lang);
        case POST_GUIDE_CONTINUES_HERE: return UiStringIn(UIS_POST_22, lang);
        case POST_RESET_SAVE_FAILED: return UiStringIn(UIS_POST_24, lang);
        case POST_TOUR_ENDED: return UiStringIn(UIS_POST_26, lang);
        case POST_TOUR_BEGIN_MAIN: return UiStringIn(p.again ? UIS_POST_27 : UIS_POST_28, lang);
        case POST_GUIDE_BEGIN_HERE:
            return UiStringIn(p.page == 1 ? (p.again ? UIS_POST_32 : UIS_POST_31)
                                          : (p.again ? UIS_POST_30 : UIS_POST_29), lang);
        case POST_COND_RESET_ARM: return UiStringIn(UIS_POST_33, lang);
        case POST_COND_TOUR_PAUSED: {
            // cells in PawnStatusPausedCell's order: (i-S), (iv-S),
            // (i-G), (iv-G), (iv-P), (iii-a), (iii-b), (ii), (iv)
            static const UiStrId kCells[9] = { UIS_POST_34, UIS_POST_35, UIS_POST_36, UIS_POST_37, UIS_POST_38,
                                               UIS_POST_39, UIS_POST_40, UIS_POST_41, UIS_POST_42 };
            int c = p.cell < 0 ? 0 : p.cell > 8 ? 8 : p.cell;
            return UiStringIn(kCells[c], lang);
        }
        case POST_COUNT: return ""; // sentinel, never a post
    }
    return "";
}
