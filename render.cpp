// Staunton - render.cpp
// All drawing: board, pieces, scenes, shadows and the marker pass.
#include "Staunton.h"

// ----------------------------- rendering -----------------------------
float camTheta = 0.0f;
float camPhi = 39.0f;
float camDist = 12.8f;
// camera targets: input moves the TARGET, the camera
// eases toward it every frame - bursty mouse events become a glide
float camThetaT = 0.0f;
float camPhiT = 39.0f;
float camDistT = 12.8f;
// cinematic camera: an OPTION, never the default — a low,
// close, table-level framing in the Chess Ultra mood. Toggling
// eases the camera to the preset; orbiting stays capped low
// while it is on
void ApplyCinematic() {
    if (settings.cine) { camPhiT = 24.0f; camDistT = 10.2f; }
    else { camPhiT = 39.0f; camDistT = 12.8f; }
}
bool leftDown = false;
bool dragging = false;
int pressX = 0, pressY = 0, lastX = 0, lastY = 0;
int winW = 700, winH = 700;
GLUquadric* gQuad;

void SetTransformations() {
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    gluPerspective(45.0, (double)winW / (double)(winH < 1 ? 1 : winH), 0.1, 100.0); //zero-height guard
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    float phi = camPhi * 3.14159f / 180.0f;
    float theta = camTheta * 3.14159f / 180.0f;
    float ex = camDist * cos(phi) * sin(theta);
    float ey = camDist * sin(phi);
    float ez = camDist * cos(phi) * cos(theta);
    gluLookAt(ex, ey, ez, 0.0, 0.0, 0.0, 0.0, 1.0, 0.0);
}

void Lathe(const float pts[][2], int n) {
    for (int i = 0; i < n - 1; i++) {
        float r1 = pts[i][0], y1 = pts[i][1];
        float r2 = pts[i + 1][0], y2 = pts[i + 1][1];
        float h = y2 - y1;
        if (h <= 0.0001f) continue;
        glPushMatrix();
            glTranslatef(0, y1, 0);
            glRotatef(-90.0f, 1, 0, 0);
            gluCylinder(gQuad, r1, r2, h, 36, 1);
        glPopMatrix();
    }
}

void PieceColor(int code) {
    // v1.99.0 (Contrast Brief v4 section 5, as amended by measurement),
    // v1.99.1 (C8 fix round): the flat finishes track the wood multiplier's
    // register - white up from the candidate at v1.99.0, then trimmed back
    // with it (1.15 -> 0.98) after the owner playthrough showed the whites
    // glowing at play angles; black held dark and warm-shifted.
    if (code > 0) glColor3f(0.98f, 0.95f, 0.90f);
    else          glColor3f(0.10f, 0.085f, 0.075f);
}

void SetPieceMaterial(int code) {
    PieceColor(code);
    bool hi = (settings.quality == 2); // High: a polished lacquer specular
    if (code > 0) {
        float s = hi ? 0.55f : 0.25f;
        float sp[4] = {s, s, s, 1.0f};
        glMaterialfv(GL_FRONT, GL_SPECULAR, sp);
        glMaterialf(GL_FRONT, GL_SHININESS, hi ? 70.0f : 35.0f);
    } else {
        float s = hi ? 0.95f : 0.65f;
        float sp[4] = {s, s, s, 1.0f};
        glMaterialfv(GL_FRONT, GL_SPECULAR, sp);
        glMaterialf(GL_FRONT, GL_SHININESS, hi ? 100.0f : 60.0f);
    }
}

//the fallback shapes' lathe profiles live here as shared
// constants - the shapes below AND the marker pass's hull point sets
// (the removed hull builder) read the same arrays, so the hull geometry could
// never drift from the rendered geometry.
static const float PAWN_PROF[][2] = {
    {0.315f, 0.00f}, {0.315f, 0.025f}, {0.29f, 0.045f}, {0.25f, 0.07f},
    {0.205f, 0.11f}, {0.165f, 0.20f}, {0.155f, 0.28f}, {0.175f, 0.315f},
    {0.20f, 0.34f}, {0.20f, 0.39f}, {0.16f, 0.40f}, {0.125f, 0.42f} // v1.99.0 (Contrast Brief v4 section 7.1): collar break sharpened to a 0.01-run crease (0.39 -> 0.40)
};
static const float ROOK_PROF[][2] = {
    {0.335f, 0.00f}, {0.335f, 0.03f}, {0.305f, 0.055f}, {0.26f, 0.085f},
    {0.215f, 0.14f}, {0.20f, 0.24f}, {0.205f, 0.36f}, {0.235f, 0.42f},
    {0.25f, 0.46f}, {0.25f, 0.69f}, {0.235f, 0.70f}, {0.10f, 0.715f}, {0.0f, 0.72f} // v1.99.0 (Contrast Brief v4 section 7.1): battlement rework - the wall rises with the cubes (centres 0.75 in RookShape), lathe top 0.62 -> 0.72, complete height 0.700 -> 0.800; the shoulder step is a 0.01-run crease (0.69 -> 0.70)
};
static const float KNIGHT_PROF[][2] = {
    {0.325f, 0.00f}, {0.325f, 0.03f}, {0.295f, 0.055f}, {0.25f, 0.085f},
    {0.205f, 0.14f}, {0.21f, 0.24f}, {0.235f, 0.30f}, {0.225f, 0.33f},
    {0.10f, 0.345f}, {0.0f, 0.35f}
};
static const float BISHOP_PROF[][2] = {
    {0.325f, 0.00f}, {0.325f, 0.03f}, {0.295f, 0.055f}, {0.25f, 0.085f},
    {0.20f, 0.15f}, {0.175f, 0.24f}, {0.165f, 0.30f}, {0.195f, 0.335f},
    {0.21f, 0.36f}, {0.205f, 0.385f}, {0.19f, 0.41f}, {0.215f, 0.46f},
    {0.22f, 0.47f}, {0.15f, 0.58f} // v1.99.0 (Contrast Brief v4 section 7.1): mitre shoulder a 0.01-run crease (0.46 -> 0.47); lathe top 0.52 -> 0.58 raises the collar under the mitre ball - silhouette only, the complete height stays the topper sphere's 0.893
};
static const float QUEEN_PROF[][2] = {
    {0.335f, 0.00f}, {0.335f, 0.03f}, {0.305f, 0.055f}, {0.26f, 0.085f},
    {0.21f, 0.15f}, {0.175f, 0.28f}, {0.17f, 0.38f}, {0.215f, 0.45f},
    {0.23f, 0.49f}, {0.225f, 0.58f}, {0.165f, 0.59f}, {0.175f, 0.66f}, // v1.99.0 (Contrast Brief v4 section 7.1): collar break sharpened to a 0.01-run crease (0.58 -> 0.59)
    {0.205f, 0.72f}, {0.215f, 0.78f}, {0.14f, 0.795f}, {0.0f, 0.80f}
};
static const float KING_PROF[][2] = {
    {0.345f, 0.00f}, {0.345f, 0.03f}, {0.315f, 0.055f}, {0.27f, 0.085f},
    {0.22f, 0.15f}, {0.185f, 0.30f}, {0.18f, 0.42f}, {0.225f, 0.49f},
    {0.24f, 0.53f}, {0.235f, 0.62f}, {0.175f, 0.63f}, {0.19f, 0.70f}, // v1.99.0 (Contrast Brief v4 section 7.1): collar break sharpened to a 0.01-run crease (0.62 -> 0.63)
    {0.215f, 0.76f}, {0.22f, 0.80f}, {0.12f, 0.815f}, {0.0f, 0.82f}
};
static const float KNIGHT_HEAD_PROF[][2] = {   // (z forward, y up)
    {-0.20f, 0.00f}, {-0.21f, 0.30f}, {-0.14f, 0.47f}, {0.02f, 0.47f},
    {0.14f, 0.33f}, {0.21f, 0.15f}, {0.18f, 0.05f}, {0.05f, 0.00f}
};

void PawnShape() {
    Lathe(PAWN_PROF, 12);
    glPushMatrix();
        glTranslatef(0, 0.505f, 0);
        glutSolidSphere(0.16, 28, 20);
    glPopMatrix();
}

void RookShape() {
    Lathe(ROOK_PROF, 13);
    for (int i = 0; i < 4; i++) {
        float sx = (i % 2 == 0) ? -0.155f : 0.155f;
        float sz = (i < 2) ? -0.155f : 0.155f;
        glPushMatrix();
            glTranslatef(sx, 0.75f, sz); // v1.99.0: cube centres 0.65 -> 0.75 with the raised wall (spans 0.70-0.80, embedded as before); BuildFallbackSamples' DenseBox carries the same constant
            glScalef(0.12f, 0.10f, 0.12f);
            glutSolidCube(1.0);
        glPopMatrix();
    }
}

// The knight's head: a horse-head silhouette in the (forward, up) plane,
// extruded sideways — the flat carved look of a real wooden knight.
void KnightHead() {
    static const float (*prof)[2] = KNIGHT_HEAD_PROF; //shared with the hull sets
    const float hx = 0.105f;
    glNormal3f(1, 0, 0);
    glBegin(GL_POLYGON);
    for (int i = 0; i < 8; i++) glVertex3f(hx, prof[i][1], prof[i][0]);
    glEnd();
    glNormal3f(-1, 0, 0);
    glBegin(GL_POLYGON);
    for (int i = 7; i >= 0; i--) glVertex3f(-hx, prof[i][1], prof[i][0]);
    glEnd();
    float cz = 0.0f, cy = 0.235f;
    for (int i = 0; i < 8; i++) {
        int j = (i + 1) % 8;
        float z1 = prof[i][0], y1 = prof[i][1], z2 = prof[j][0], y2 = prof[j][1];
        float ez = z2 - z1, ey = y2 - y1;
        float nz = ey, ny = -ez;
        float mz = (z1 + z2) / 2 - cz, my = (y1 + y2) / 2 - cy;
        if (nz * mz + ny * my < 0) { nz = -nz; ny = -ny; }
        float len = sqrt(nz * nz + ny * ny);
        if (len < 1e-6f) continue;
        glNormal3f(0, ny / len, nz / len);
        glBegin(GL_QUADS);
            glVertex3f(-hx, y1, z1);
            glVertex3f(hx, y1, z1);
            glVertex3f(hx, y2, z2);
            glVertex3f(-hx, y2, z2);
        glEnd();
    }
}

void KnightShape(bool white) {
    Lathe(KNIGHT_PROF, 10);
    glPushMatrix();
        glTranslatef(0, 0.30f, 0);
        if (white) glRotatef(180.0f, 0, 1, 0);   // profile faces +z; white faces -z
        glScalef(0.9f, 0.9f, 0.9f);
        KnightHead();
        // muzzle: a rounded snout so the head also reads from the front
        glPushMatrix();
            glTranslatef(0, 0.10f, 0.16f);
            glScalef(0.075f, 0.065f, 0.13f);
            glutSolidSphere(1.0, 16, 12);
        glPopMatrix();
        // ears
        glPushMatrix();
            glTranslatef(-0.045f, 0.46f, -0.10f);
            glRotatef(-15.0f, 1, 0, 0);
            glutSolidCone(0.032, 0.10, 10, 3);
        glPopMatrix();
        glPushMatrix();
            glTranslatef(0.045f, 0.46f, -0.10f);
            glRotatef(-15.0f, 1, 0, 0);
            glutSolidCone(0.032, 0.10, 10, 3);
        glPopMatrix();
        // eyes
        glColor3f(0.04f, 0.04f, 0.04f);
        glPushMatrix();
            glTranslatef(-0.108f, 0.36f, 0.04f);
            glutSolidSphere(0.018, 10, 8);
        glPopMatrix();
        glPushMatrix();
            glTranslatef(0.108f, 0.36f, 0.04f);
            glutSolidSphere(0.018, 10, 8);
        glPopMatrix();
        PieceColor(white ? 1 : -1);
    glPopMatrix();
}

void BishopShape(bool white) {
    float dir = white ? -1.0f : 1.0f;
    Lathe(BISHOP_PROF, 14);
    glPushMatrix();
        glTranslatef(0, 0.585f, 0);
        glScalef(0.88f, 1.32f, 0.88f);
        glutSolidSphere(0.15, 28, 20);
    glPopMatrix();
    if (white) glColor3f(0.78f, 0.75f, 0.68f);
    else       glColor3f(0.24f, 0.22f, 0.22f);
    glPushMatrix();
        glTranslatef(0, 0.585f, dir * 0.082f);
        glRotatef(-32.0f, 0, 0, 1);
        glScalef(0.26f, 0.05f, 0.12f);
        glutSolidCube(1.0);
    glPopMatrix();
    PieceColor(white ? 1 : -1);
    glPushMatrix();
        glTranslatef(0, 0.775f, 0);
        glutSolidCone(0.045, 0.07, 14, 3);
    glPopMatrix();
    glPushMatrix();
        glTranslatef(0, 0.855f, 0);
        glutSolidSphere(0.038, 14, 10);
    glPopMatrix();
}

void QueenShape() {
    Lathe(QUEEN_PROF, 16);
    for (int i = 0; i < 8; i++) {
        float a = i * 45.0f * 3.14159f / 180.0f;
        glPushMatrix();
            glTranslatef(0.185f * cos(a), 0.815f, 0.185f * sin(a));
            glutSolidSphere(0.035, 10, 8);
        glPopMatrix();
    }
    glPushMatrix();
        glTranslatef(0, 0.845f, 0);
        glutSolidSphere(0.058, 14, 10);
    glPopMatrix();
}

void KingShape() {
    Lathe(KING_PROF, 16);
    glPushMatrix();
        glTranslatef(0, 0.925f, 0);
        glScalef(0.075f, 0.25f, 0.075f);
        glutSolidCube(1.0);
    glPopMatrix();
    glPushMatrix();
        glTranslatef(0, 0.955f, 0);
        glScalef(0.20f, 0.075f, 0.075f);
        glutSolidCube(1.0);
    glPopMatrix();
}

// ----------------------------- 3D models -----------------------------
// Real Staunton meshes (Grab3D "Chess Pieces", CC0), one OBJ per piece
// in models/. Loaded once into display lists. Any missing file leaves
// that piece on the built-in lathe fallback below.
GLuint pieceLists[7] = {0, 0, 0, 0, 0, 0, 0};
const float MODEL_ROT[7] = {0, 0, 0, 0, 0, 0, 0};   // per-piece facing fix, degrees
// Blob-shadow radius per piece type, matched to each model's measured
// base (the old fixed 0.36 disc was sized for the wider lathe pieces
// and ringed the slimmer models). Lathe fallback keeps 0.36.
const float MODEL_SHADOW_R[7] = {0, 0.21f, 0.27f, 0.24f, 0.24f, 0.26f, 0.27f};

// -------------------- procedural wood --------------------
// No texture files: the grain is generated at startup - vertical
// streaks like lathe-turned wood. Maple for White, walnut for Black
// (and the board frame).
GLuint woodLightTex = 0, woodDarkTex = 0;
GLuint grainTex = 0, grassTex = 0; //neutral grain for squares/stone, mottled grass
GLuint boardArmTex = 0, frameArmTex = 0, boardNorTex = 0; //generated at startup (InitGraphics)

float WoodHash(float x, float y) {
    float v = sinf(x * 12.9898f + y * 78.233f) * 43758.5453f;
    return v - floorf(v);
}

// -------------------- mipmapped surface textures + anisotropy --------------------
// Every surface texture is uploaded with a full mip chain built on
// the CPU in FLOATING POINT: level 0 is decoded once, each next level
// is filtered from the previous float level with an area-weighted box
// filter over floor-halved dimensions (OpenGL's completeness rule),
// and a level is encoded to bytes (round-to-nearest) only at upload.
// The averaging follows the texture's semantic (TexSemantic): colour
// in linear light (the game's pow-2.2 convention), normals as vectors
// renormalized with a flat fallback, data raw. Hardware
// interpolation between stored mip levels still operates on
// encoded bytes, not linear-light values; full linear-light
// sampling needs a separate sRGB path. Anisotropy is
// capability-checked and applied through a registry of every surface texture created here:
// surface textures are created once at startup and never deleted
// (the deletion paths in this codebase are shadow/post/env only), so
// the registry never dangles, and a Graphics-row change re-applies
// live without re-uploading anything.
#ifndef GL_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_TEXTURE_MAX_ANISOTROPY_EXT 0x84FE
#endif
#ifndef GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT
#define GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT 0x84FF
#endif

static bool gAnisoInit = false, gAnisoOK = false;
static float gAnisoMax = 1.0f;
static int gAnisoEff = 1;
static vector<GLuint> gSurfaceTex; // creation order; audited by AnisoAuditRun

static int AnisoComputeEff() {
    if (!gAnisoOK) return 1;
    int eff = 1;
    while (eff * 2 <= settings.aniso && (float)(eff * 2) <= gAnisoMax) eff *= 2;
    return eff;
}

static void AnisoEnsureInit() {
    if (gAnisoInit) return;
    gAnisoInit = true;
    // Capability is established explicitly, never assumed from the
    // token definitions: GL 4.6 core, or the extension by name (ARB
    // and EXT share the token values used here). Lazy by design -
    // the first call happens inside the texture helper, when a GL
    // context exists by construction and settings are loaded.
    const char* ver = (const char*)glGetString(GL_VERSION);
    int major = 0, minor = 0;
    if (ver) sscanf(ver, "%d.%d", &major, &minor);
    bool core = major > 4 || (major == 4 && minor >= 6);
    bool ext = false;
    const char* exts = (const char*)glGetString(GL_EXTENSIONS);
    if (exts) ext = strstr(exts, "GL_ARB_texture_filter_anisotropic") != nullptr || strstr(exts, "GL_EXT_texture_filter_anisotropic") != nullptr;
    gAnisoOK = core || ext;
    if (gAnisoOK) {
        glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &gAnisoMax);
        if (gAnisoMax < 1.0f) gAnisoMax = 1.0f;
        if (getenv("STAUNTON_ANISO_FORCE_MAX4")) gAnisoMax = 4.0f; // diagnostic: exercise the clamp path on hardware whose max is higher
        gAnisoEff = AnisoComputeEff();
    }
    if (getenv("STAUNTON_ANISO_FORCE_OFF")) { gAnisoOK = false; gAnisoEff = 1; } // diagnostic: exercise the unsupported-hardware path anywhere
}

int AnisoEffective() { AnisoEnsureInit(); return gAnisoEff; }
bool AnisoSupported() { AnisoEnsureInit(); return gAnisoOK; }

void AnisoApplyAll() {
    AnisoEnsureInit();
    gAnisoEff = AnisoComputeEff();
    if (!gAnisoOK) return; // unsupported: the parameter is never touched (it may not exist)
// the whole walk stays on the caller's active texture unit - the
// binding is saved and restored, the unit is never switched.
// (Switching units would need glActiveTexture, which the owner's
// Windows GL headers - GL 1.1 - do not declare; rich.cpp loads that
// entry point for the same reason. Not switching units at all is
// simpler and makes unit preservation true by construction.)
    GLint prevBind = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevBind);
    for (GLuint t : gSurfaceTex) {
        glBindTexture(GL_TEXTURE_2D, t);
        glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, (float)gAnisoEff);
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevBind);
}

static void MipDecode(const unsigned char* rgb, size_t n, TexSemantic sem, vector<float>& out) {
    out.resize(n);
    if (sem == TEX_COLOUR) { for (size_t i = 0; i < n; i++) out[i] = powf(rgb[i] / 255.0f, 2.2f); }
    else if (sem == TEX_NORMAL) { for (size_t i = 0; i < n; i++) out[i] = rgb[i] / 255.0f * 2.0f - 1.0f; }
    else { for (size_t i = 0; i < n; i++) out[i] = rgb[i] / 255.0f; }
}

static void MipEncode(const vector<float>& in, TexSemantic sem, vector<unsigned char>& out) {
    out.resize(in.size());
    for (size_t i = 0; i < in.size(); i++) {
        float v = in[i], b;
        if (sem == TEX_COLOUR) { float c = v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; b = powf(c, 1.0f / 2.2f) * 255.0f; }
        else if (sem == TEX_NORMAL) b = (v * 0.5f + 0.5f) * 255.0f;
        else b = v * 255.0f;
        int iv = (int)floorf(b + 0.5f); // round-to-nearest in every mode (127.5 -> 128, never 127)
        out[i] = (unsigned char)(iv < 0 ? 0 : iv > 255 ? 255 : iv);
    }
}

static void MipDownsample(const vector<float>& src, int sw, int sh, TexSemantic sem, vector<float>& dst, int& dw, int& dh) {
    dw = sw / 2; if (dw < 1) dw = 1; // floor-halving: OpenGL's mip dimension rule
    dh = sh / 2; if (dh < 1) dh = 1;
    dst.assign((size_t)dw * dh * 3, 0.0f);
    for (int j = 0; j < dh; j++) {
        float y0 = (float)j * sh / dh, y1 = (float)(j + 1) * sh / dh;
        int sy0 = (int)floorf(y0), sy1 = (int)ceilf(y1);
        if (sy1 > sh) sy1 = sh;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int i = 0; i < dw; i++) {
            float x0 = (float)i * sw / dw, x1 = (float)(i + 1) * sw / dw;
            int sx0 = (int)floorf(x0), sx1 = (int)ceilf(x1);
            if (sx1 > sw) sx1 = sw;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            double acc[3] = {0.0, 0.0, 0.0}, wsum = 0.0;
            for (int sy = sy0; sy < sy1; sy++) {
                float wy = (y1 < (float)(sy + 1) ? y1 : (float)(sy + 1)) - (y0 > (float)sy ? y0 : (float)sy);
                if (wy <= 0.0f) continue;
                for (int sx = sx0; sx < sx1; sx++) {
                    float wx = (x1 < (float)(sx + 1) ? x1 : (float)(sx + 1)) - (x0 > (float)sx ? x0 : (float)sx);
                    if (wx <= 0.0f) continue;
                    double wgt = (double)(wx * wy);
                    wsum += wgt;
                    const float* p = &src[((size_t)sy * sw + sx) * 3];
                    acc[0] += p[0] * wgt; acc[1] += p[1] * wgt; acc[2] += p[2] * wgt;
                }
            }
            float* q = &dst[((size_t)j * dw + i) * 3];
            q[0] = (float)(acc[0] / wsum); q[1] = (float)(acc[1] / wsum); q[2] = (float)(acc[2] / wsum);
            if (sem == TEX_NORMAL) {
                float len = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
                if (len < 1e-6f) { q[0] = 0.0f; q[1] = 0.0f; q[2] = 1.0f; } // opposing normals cancelled: the flat normal, never a NaN
                else { q[0] /= len; q[1] /= len; q[2] /= len; }
            }
        }
    }
}

static bool gMipsOff = false, gMipsOffInit = false; // STAUNTON_MIPS_OFF diagnostic: reproduce the pre-stage upload (level 0, GL_LINEAR) for parity captures
static GLuint CreateSurfaceTexture(const unsigned char* rgb, int w, int h, TexSemantic sem) {
    AnisoEnsureInit();
    if (!gMipsOffInit) { gMipsOffInit = true; gMipsOff = getenv("STAUNTON_MIPS_OFF") != nullptr; }
    GLuint tex = 0;
    glGenTextures(1, &tex);
    if (!tex) return 0;
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, gMipsOff ? GL_LINEAR : GL_LINEAR_MIPMAP_LINEAR);
    GLint prevAlign = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1); // odd-width RGB rows are not 4-byte aligned
    if (gMipsOff) { // diagnostic parity path: exactly the pre-stage upload - the caller's own bytes, one level
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb);
        glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
        if (gAnisoOK) glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, (float)gAnisoEff);
        gSurfaceTex.push_back(tex);
        return tex;
    }
    vector<float> cur;
    MipDecode(rgb, (size_t)w * h * 3, sem, cur);
    vector<unsigned char> bytes;
    int cw = w, ch = h, level = 0;
    for (;;) { // stream the chain: only the current float level is held
        MipEncode(cur, sem, bytes);
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGB, cw, ch, 0, GL_RGB, GL_UNSIGNED_BYTE, bytes.data());
        if (cw == 1 && ch == 1) break;
        vector<float> nxt;
        int nw, nh;
        MipDownsample(cur, cw, ch, sem, nxt, nw, nh);
        cur.swap(nxt); cw = nw; ch = nh; level++;
    }
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    if (gAnisoOK) glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, (float)gAnisoEff); // applied at creation; the registry re-applies on change
    gSurfaceTex.push_back(tex);
    return tex;
}

// Magnification parity probe (run under STAUNTON_MIP_TEST): draws the
// board texture MAGNIFIED - a 256x256-texel region stretched over
// 600x600 pixels, about 2.3x - head-on through the fixed-function
// path, reads the pixels back and prints an FNV-1a hash. Run once
// with the mipmapped upload and once with STAUNTON_MIPS_OFF (the
// level-0-only upload): the hashes must be identical, because a
// magnified sample reads level 0 either way.
void MipRenderParityProbe() {
    extern GLuint boardTex;
    int winW = glutGet(GLUT_WINDOW_WIDTH), winH = glutGet(GLUT_WINDOW_HEIGHT);
    if (!boardTex || winW < 660 || winH < 660) { fprintf(stderr, "[mipprobe] skipped (window %dx%d)\n", winW, winH); return; }
    glPushAttrib(GL_ALL_ATTRIB_BITS);
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadIdentity(); glOrtho(0, winW, 0, winH, -1, 1);
    glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadIdentity();
    glDisable(GL_LIGHTING); glDisable(GL_DEPTH_TEST); glDisable(GL_FOG);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, boardTex);
    glColor3f(1, 1, 1);
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(50, 50);
    glTexCoord2f(0.25f, 0.0f); glVertex2f(650, 50);
    glTexCoord2f(0.25f, 0.25f); glVertex2f(650, 650);
    glTexCoord2f(0.0f, 0.25f); glVertex2f(50, 650);
    glEnd();
    glFlush();
    static unsigned char px[600 * 600 * 3];
    glReadPixels(50, 50, 600, 600, GL_RGB, GL_UNSIGNED_BYTE, px);
    unsigned long long hsh = 1469598103934665603ULL;
    for (size_t i = 0; i < sizeof(px); i++) { hsh ^= px[i]; hsh *= 1099511628211ULL; }
    fprintf(stderr, "[mipprobe] magnified board region hash: %llu\n", hsh);
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    glMatrixMode(GL_MODELVIEW); glPopMatrix();
    glPopAttrib();
}

// The numeric tests, run against the shipped functions
// (STAUNTON_MIP_TEST=1): colour checker -> 186 (linear average, not
// the byte average 128), data checker -> 128 (plain average, the
// discriminating test), normal uniform field exact, the opposing
// pair (255,127,127)/(0,128,128) cancelling to EXACTLY zero -> the
// flat fallback (128,128,255), and the NPOT chain 5x3 -> 2x1 -> 1x1
// conserving the total average exactly (float chain, round once).
bool MipSelfTest() {
    int fails = 0;
    auto check = [&fails](const char* name, bool ok, const char* detail) {
        fprintf(stderr, "[miptest] %s: %s (%s)\n", name, ok ? "PASS" : "FAIL", detail);
        if (!ok) fails++;
    };
    vector<float> f, g; vector<unsigned char> b; int dw, dh;
    const unsigned char checker[12] = {0,0,0, 255,255,255, 255,255,255, 0,0,0};
    MipDecode(checker, 12, TEX_COLOUR, f); MipDownsample(f, 2, 2, TEX_COLOUR, g, dw, dh); MipEncode(g, TEX_COLOUR, b);
    check("colour checker", dw == 1 && dh == 1 && b[0] == 186 && b[1] == 186 && b[2] == 186, "want 186");
    MipDecode(checker, 12, TEX_DATA, f); MipDownsample(f, 2, 2, TEX_DATA, g, dw, dh); MipEncode(g, TEX_DATA, b);
    check("data checker", b[0] == 128 && b[1] == 128 && b[2] == 128, "want 128");
    const unsigned char flat[12] = {128,128,255, 128,128,255, 128,128,255, 128,128,255};
    MipDecode(flat, 12, TEX_NORMAL, f); MipDownsample(f, 2, 2, TEX_NORMAL, g, dw, dh); MipEncode(g, TEX_NORMAL, b);
    check("normal uniform", b[0] == 128 && b[1] == 128 && b[2] == 255, "want (128,128,255)");
    const unsigned char opp[12] = {255,127,127, 0,128,128, 0,128,128, 255,127,127};
    MipDecode(opp, 12, TEX_NORMAL, f); MipDownsample(f, 2, 2, TEX_NORMAL, g, dw, dh); MipEncode(g, TEX_NORMAL, b);
    check("normal opposing -> fallback", b[0] == 128 && b[1] == 128 && b[2] == 255, "want flat (128,128,255)");
    unsigned char grad[45];
    for (int i = 0; i < 15; i++) { grad[i * 3] = grad[i * 3 + 1] = grad[i * 3 + 2] = (unsigned char)i; } // 5x3, values 0..14, mean exactly 7
    MipDecode(grad, 45, TEX_DATA, f); MipDownsample(f, 5, 3, TEX_DATA, g, dw, dh);
    bool dims = (dw == 2 && dh == 1);
    int w1 = dw, h1 = dh;
    MipDownsample(g, w1, h1, TEX_DATA, f, dw, dh); MipEncode(f, TEX_DATA, b);
    check("npot 5x3 -> 2x1 -> 1x1", dims && dw == 1 && dh == 1 && b[0] == 7, "want dims 2x1 then 1x1, mean 7");
    fprintf(stderr, "[miptest] %s (%d failures)\n", fails ? "FAILED" : "ALL PASS", fails);
    return fails == 0;
}

// STAUNTON_ANISO_AUDIT=1: prove every registered surface texture
// carries the effective value. On supported hardware the driver is
// asked per texture; on unsupported hardware the extension parameter
// is never queried or set - the assertion is effective == 1 and a
// clean error state instead.
void AnisoAuditRun() {
    AnisoEnsureInit();
    while (glGetError() != GL_NO_ERROR) {} // drain: the audit judges its own path only
// Direct state-preservation assertion: the current unit's 2D binding
// must be identical immediately before and after a registry
// re-apply. The active unit itself is preserved by construction -
// AnisoApplyAll never switches units.
    {
        GLint b0 = 0, b1 = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &b0);
        AnisoApplyAll();
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &b1);
        fprintf(stderr, "[anisoaudit] state preservation: binding %d->%d, %s\n",
                (int)b0, (int)b1, b0 == b1 ? "PRESERVED" : "CHANGED");
    }
    if (!gAnisoOK) {
        bool clean = glGetError() == GL_NO_ERROR;
        fprintf(stderr, "[anisoaudit] UNSUPPORTED path: effective=%d (want 1), errors clean=%s, registered=%d\n",
                gAnisoEff, clean ? "yes" : "NO", (int)gSurfaceTex.size());
        return;
    }
    GLint prevBind = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevBind);
    int bad = 0;
    for (GLuint t : gSurfaceTex) {
        glBindTexture(GL_TEXTURE_2D, t);
        GLfloat v = 0.0f;
        glGetTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, &v);
        if ((int)v != gAnisoEff) bad++;
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)prevBind);
    fprintf(stderr, "[anisoaudit] supported: %d textures, effective=%d, mismatches=%d, errors=%s\n",
            (int)gSurfaceTex.size(), gAnisoEff, bad, glGetError() == GL_NO_ERROR ? "none" : "PRESENT");
}

// ------------------------------------------------------------------
// grain-derived roughness + the wood detail normal.
// The board and frame stop using flat roughness overrides in Rich
// and instead sample generated ARM maps whose G channel is the
// game's own grain pattern, centred on the flat values they replace
// (board 0.85, frame 0.38), so the grazing sheen breaks up along the
// grain. A shared detail normal, derived from the same pattern, is
// the owner's experiment (settings.boarddetail). Classic never sees
// any of it.
// ------------------------------------------------------------------

// The grain ring computation, extracted from MakeWoodTexture
// (which now calls this; its output is unchanged).
static float GrainPattern(float u, float v) {
    float warp = 0.5f * WoodHash(u * 6, v * 6) + 0.25f * WoodHash(u * 24, v * 24);
    float rings = sinf(6.28318f * (u * 14.0f + warp * 1.2f + 0.3f * sinf(v * 18.8496f)));
    return powf(0.5f + 0.5f * rings, 1.6f);
}

// The pattern is not periodic (WoodHash), and the generated maps
// repeat, so the generators sample it through the standard four-
// corner wrap blend: tileable by construction. MakeWoodTexture keeps
// the RAW pattern - the blend exists only here.
static float BlendedGrainAt(float u, float v) {
    float w00 = (1.0f - u) * (1.0f - v), w10 = u * (1.0f - v);
    float w01 = (1.0f - u) * v,         w11 = u * v;
    return w00 * GrainPattern(u, v)         + w10 * GrainPattern(u - 1.0f, v)
         + w01 * GrainPattern(u, v - 1.0f)  + w11 * GrainPattern(u - 1.0f, v - 1.0f);
}

static const int ROUGH_S = 512;
static float gBlendField[ROUGH_S * ROUGH_S];       // the blended pattern, computed once
static bool  gBlendReady = false;
static float gBlendMean = 0.0f;
static float gBlurTmp[ROUGH_S * ROUGH_S];
static void BuildBlendField() {
    if (gBlendReady) return;
    for (int y = 0; y < ROUGH_S; y++)
        for (int x = 0; x < ROUGH_S; x++)
            gBlendField[y * ROUGH_S + x] = BlendedGrainAt(x / (float)ROUGH_S, y / (float)ROUGH_S);
// The raw pattern carries texel-scale hash noise (the warp terms) -
// measured at build time: interior adjacent steps in G up to ~50
// bytes and normal steps past 90 degrees, i.e. speckle, not relief.
// A wrap-aware separable box blur (radius 4, two passes) removes
// the texel noise and keeps the ring structure (period ~36 texels),
// so the generated maps vary at the grain's own scale. The seam
// criterion is relative - the wrap step no larger than the
// interior's own steps - because an absolute 2-byte bound is
// unsatisfiable for this pattern: its interior steps are larger.
    const int S = ROUGH_S, R = 4;
    for (int pass = 0; pass < 2; pass++) {
        for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
            float s = 0.0f; for (int k = -R; k <= R; k++) s += gBlendField[y * S + (x + k + S) % S];
            gBlurTmp[y * S + x] = s / (2 * R + 1);
        }
        for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
            float s = 0.0f; for (int k = -R; k <= R; k++) s += gBlurTmp[((y + k + S) % S) * S + x];
            gBlendField[y * S + x] = s / (2 * R + 1);
        }
    }
    double sum = 0.0;
    for (int i = 0; i < S * S; i++) sum += gBlendField[i];
    gBlendMean = (float)(sum / (S * S));
    gBlendReady = true;
}

// Kept after generation so STAUNTON_ROUGH_TEST can verify content
// without a GPU readback.
static unsigned char gArmBoardBytes[ROUGH_S * ROUGH_S * 3];
static unsigned char gArmFrameBytes[ROUGH_S * ROUGH_S * 3];
static unsigned char gNorBytes[ROUGH_S * ROUGH_S * 3];
static float         gNorGrad[ROUGH_S * ROUGH_S * 2]; // (dp/du, dp/dv) in normalized-UV units

static bool UvCheckEnv() { static int c = -1; if (c < 0) { const char* e = getenv("STAUNTON_UV_CHECK"); c = (e && e[0] == '1') ? 1 : 0; } return c == 1; }

void MakeGrainArmTexture(GLuint& tex, float base, float amp, bool boardMap) {
    BuildBlendField();
    unsigned char* img = boardMap ? gArmBoardBytes : gArmFrameBytes;
    bool uvCheck = boardMap && UvCheckEnv(); // diagnostic: G becomes a UV checkerboard
    for (int y = 0; y < ROUGH_S; y++) {
        for (int x = 0; x < ROUGH_S; x++) {
            int i = y * ROUGH_S + x;
            float g;
            if (uvCheck) g = (((x >> 5) + (y >> 5)) & 1) ? 235.0f / 255.0f : 20.0f / 255.0f;
            else {
                g = base + (gBlendField[i] - gBlendMean) * amp;
                if (g < 0.02f) g = 0.02f; if (g > 1.0f) g = 1.0f;
            }
            img[i * 3 + 0] = 255; // AO: neutral (the frame/board have no authored AO)
            img[i * 3 + 1] = (unsigned char)(g * 255.0f + 0.5f);
            img[i * 3 + 2] = 0;   // metal: none
        }
    }
    tex = CreateSurfaceTexture(img, ROUGH_S, ROUGH_S, TEX_DATA); // plain-average chain, never colour-decoded
}

void MakeGrainNormalTexture(GLuint& tex, float strength) {
    BuildBlendField();
    const int S = ROUGH_S;
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            int xm = (x + S - 1) % S, xp = (x + 1) % S;
            int ym = (y + S - 1) % S, yp = (y + 1) % S;
// The gradient in NORMALIZED UV units:
// dp/du ~ (p[i+1] - p[i-1]) * N/2, indices wrapping.
            float du = (gBlendField[y * S + xp] - gBlendField[y * S + xm]) * (S * 0.5f);
            float dv = (gBlendField[yp * S + x] - gBlendField[ym * S + x]) * (S * 0.5f);
            gNorGrad[(y * S + x) * 2 + 0] = du;
            gNorGrad[(y * S + x) * 2 + 1] = dv;
            float nx = -strength * du, ny = -strength * dv, nz = 1.0f;
            float il = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz);
            int i = (y * S + x) * 3;
            gNorBytes[i + 0] = (unsigned char)((nx * il * 0.5f + 0.5f) * 255.0f + 0.5f);
            gNorBytes[i + 1] = (unsigned char)((ny * il * 0.5f + 0.5f) * 255.0f + 0.5f);
            gNorBytes[i + 2] = (unsigned char)((nz * il * 0.5f + 0.5f) * 255.0f + 0.5f);
        }
    }
    tex = CreateSurfaceTexture(gNorBytes, S, S, TEX_NORMAL); // vector-average chain with renormalize + flat fallback
}

// STAUNTON_ROUGH_TEST: content, tileability, seam and tilt evidence
// for the generated maps, computed from the kept CPU buffers.
void RoughSelfTest() {
    const int S = ROUGH_S;
    struct ArmStat { const char* name; const unsigned char* b; float base; };
    const ArmStat arms[2] = {{"board", gArmBoardBytes, 0.85f}, {"frame", gArmFrameBytes, 0.38f}};
    for (int a = 0; a < 2; a++) {
        long sum = 0; int mn = 255, mx = 0, badRB = 0, seam = 0;
        for (int i = 0; i < S * S; i++) {
            int g = arms[a].b[i * 3 + 1];
            sum += g; if (g < mn) mn = g; if (g > mx) mx = g;
            if (arms[a].b[i * 3 + 0] != 255 || arms[a].b[i * 3 + 2] != 0) badRB++;
        }
        int interiorMax = 0;
        for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
            int g0 = arms[a].b[(y * S + x) * 3 + 1];
            int d1 = abs(g0 - arms[a].b[(y * S + (x + 1) % S) * 3 + 1]);
            int d2 = abs(g0 - arms[a].b[(((y + 1) % S) * S + x) * 3 + 1]);
            if (d1 > interiorMax) interiorMax = d1; if (d2 > interiorMax) interiorMax = d2;
        }
        for (int k = 0; k < S; k++) {
            int d1 = abs(arms[a].b[(k * S + 0) * 3 + 1] - arms[a].b[(k * S + S - 1) * 3 + 1]);
            int d2 = abs(arms[a].b[(0 * S + k) * 3 + 1] - arms[a].b[((S - 1) * S + k) * 3 + 1]);
            if (d1 > seam) seam = d1; if (d2 > seam) seam = d2;
        }
        fprintf(stderr, "[roughtest] ARM %s: mean G %.2f (target %.2f, tol 1.5), range [%d, %d], R/B violations %d, wrap-edge max delta %d, interior max step %d (relative seam criterion: wrap <= interior)\n",
                arms[a].name, sum / (double)(S * S), arms[a].base * 255.0, mn, mx, badRB, seam, interiorMax);
    }
    // Normal map: tilt distribution from the gradient field, the
    // strength table (tilt is monotone in s, so the calibration can
    // be read off one run), and seam continuity from the ENCODED
    // normals across the wrap vs the interior step distribution.
    {
        static float steps[ROUGH_S * ROUGH_S];
        int nSteps = 0;
        double tiltSum = 0.0; float tiltMax = 0.0f;
        for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
            int i = y * S + x;
            tiltSum += sqrtf(gNorGrad[i * 2] * gNorGrad[i * 2] + gNorGrad[i * 2 + 1] * gNorGrad[i * 2 + 1]);
        }
        double meanGrad = tiltSum / (S * S);
        fprintf(stderr, "[roughtest] normal gradient |dp/duv| mean %.3f; mean tilt by strength:", meanGrad);
        const float ss[7] = {0.004f, 0.006f, 0.008f, 0.010f, 0.012f, 0.016f, 0.020f};
        for (int k = 0; k < 7; k++) {
            double t = 0.0; int cnt = 0;
            for (int i = 0; i < S * S; i += 7) { // sampled: tilt stats do not need every texel
                float g = sqrtf(gNorGrad[i * 2] * gNorGrad[i * 2] + gNorGrad[i * 2 + 1] * gNorGrad[i * 2 + 1]);
                t += atanf(ss[k] * g) * 57.29578f; cnt++;
            }
            fprintf(stderr, " s=%.3f -> %.2f deg;", ss[k], t / cnt);
        }
        fprintf(stderr, "\n");
        // encoded-normal step angles: interior vs across the wrap
        auto nAt = [&](int x, int y, float& nx, float& ny, float& nz) {
            const unsigned char* p = &gNorBytes[(y * S + x) * 3];
            nx = p[0] / 255.0f * 2.0f - 1.0f; ny = p[1] / 255.0f * 2.0f - 1.0f; nz = p[2] / 255.0f * 2.0f - 1.0f;
            float il = 1.0f / sqrtf(nx * nx + ny * ny + nz * nz); nx *= il; ny *= il; nz *= il;
        };
        for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
            float ax, ay, az, bx, by, bz;
            nAt(x, y, ax, ay, az); nAt((x + 1) % S, y, bx, by, bz);
            float d = ax * bx + ay * by + az * bz; if (d > 1.0f) d = 1.0f;
            steps[nSteps++] = acosf(d) * 57.29578f;
        }
        // interior steps only in the array above includes wrap steps too
        // (they are S of S*S); percentiles over all steps are interior-
        // dominated, and the wrap maximum is extracted separately:
        float wrapMax = 0.0f;
        for (int k = 0; k < S; k++) {
            float ax, ay, az, bx, by, bz;
            nAt(S - 1, k, ax, ay, az); nAt(0, k, bx, by, bz);
            float d = ax * bx + ay * by + az * bz; if (d > 1.0f) d = 1.0f;
            float ang = acosf(d) * 57.29578f; if (ang > wrapMax) wrapMax = ang;
            nAt(k, S - 1, ax, ay, az); nAt(k, 0, bx, by, bz);
            d = ax * bx + ay * by + az * bz; if (d > 1.0f) d = 1.0f;
            ang = acosf(d) * 57.29578f; if (ang > wrapMax) wrapMax = ang;
        }
        // simple percentile via nth_element on a copy
        static float sorted[ROUGH_S * ROUGH_S];
        memcpy(sorted, steps, sizeof(float) * nSteps);
        std::nth_element(sorted, sorted + (int)(nSteps * 0.95), sorted + nSteps);
        float p95 = sorted[(int)(nSteps * 0.95)];
        std::nth_element(sorted, sorted + (int)(nSteps * 0.99), sorted + nSteps);
        float p99 = sorted[(int)(nSteps * 0.99)];
        fprintf(stderr, "[roughtest] normal steps: interior p95 %.3f deg, p99 %.3f deg, wrap max %.3f deg (acceptance: <= 2x p99 = %.3f)\n",
                p95, p99, wrapMax, 2.0f * p99);
        (void)tiltMax;
    }
}

// A unit cube with explicit per-face normals and texture coordinates
// (glutSolidCube emits no UVs). The top face maps 0..1 across the
// tile, matching DrawBoard's flat branch (u along +x, v along +z).
void TexturedCube() {
    static const float F[6][4][5] = {
        // +Y (top): u = x + .5, v = z + .5
        {{-0.5f, 0.5f, -0.5f, 0, 0}, {0.5f, 0.5f, -0.5f, 1, 0}, {0.5f, 0.5f, 0.5f, 1, 1}, {-0.5f, 0.5f, 0.5f, 0, 1}},
        // -Y
        {{-0.5f, -0.5f, 0.5f, 0, 0}, {0.5f, -0.5f, 0.5f, 1, 0}, {0.5f, -0.5f, -0.5f, 1, 1}, {-0.5f, -0.5f, -0.5f, 0, 1}},
        // +Z
        {{-0.5f, -0.5f, 0.5f, 0, 0}, {-0.5f, 0.5f, 0.5f, 0, 1}, {0.5f, 0.5f, 0.5f, 1, 1}, {0.5f, -0.5f, 0.5f, 1, 0}},
        // -Z
        {{0.5f, -0.5f, -0.5f, 0, 0}, {0.5f, 0.5f, -0.5f, 0, 1}, {-0.5f, 0.5f, -0.5f, 1, 1}, {-0.5f, -0.5f, -0.5f, 1, 0}},
        // +X
        {{0.5f, -0.5f, 0.5f, 0, 0}, {0.5f, 0.5f, 0.5f, 0, 1}, {0.5f, 0.5f, -0.5f, 1, 1}, {0.5f, -0.5f, -0.5f, 1, 0}},
        // -X
        {{-0.5f, -0.5f, -0.5f, 0, 0}, {-0.5f, 0.5f, -0.5f, 0, 1}, {-0.5f, 0.5f, 0.5f, 1, 1}, {-0.5f, -0.5f, 0.5f, 1, 0}},
    };
    static const float N[6][3] = {{0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}, {1, 0, 0}, {-1, 0, 0}};
    glBegin(GL_QUADS);
    for (int f = 0; f < 6; f++) {
        glNormal3f(N[f][0], N[f][1], N[f][2]);
        for (int vtx = 0; vtx < 4; vtx++) {
            glTexCoord2f(F[f][vtx][3], F[f][vtx][4]);
            glVertex3f(F[f][vtx][0], F[f][vtx][1], F[f][vtx][2]);
        }
    }
    glEnd();
}

// STAUNTON_ROUGH_FLAT in render.cpp's half: the geometry half of the
// diagnostic (the material half lives in main.cpp's board block).
static bool RoughFlatDiag() { static int c = -1; if (c < 0) { const char* e = getenv("STAUNTON_ROUGH_FLAT"); c = (e && e[0] == '1') ? 1 : 0; } return c == 1; }

void MakeWoodTexture(GLuint& tex, int S, float baseR, float baseG, float baseB, float darkR, float darkG, float darkB) {
    static unsigned char img[512 * 512 * 3]; //sized for the largest caller (grain at 512); the board woods still generate at 256
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            float u = x / (float)S, v = y / (float)S;
            float g = GrainPattern(u, v); // the ring computation, extracted from MakeWoodTexture
            float fine = 0.92f + 0.08f * WoodHash(u * 90, v * 90);
            int idx = (y * S + x) * 3;
            img[idx + 0] = (unsigned char)(255 * (darkR + (baseR - darkR) * g) * fine);
            img[idx + 1] = (unsigned char)(255 * (darkG + (baseG - darkG) * g) * fine);
            img[idx + 2] = (unsigned char)(255 * (darkB + (baseB - darkB) * g) * fine);
        }
    }
    tex = CreateSurfaceTexture(img, S, S, TEX_COLOUR); //mipmapped upload (was a bare level-0 GL_LINEAR upload)
}

// minimal 24-bit BMP reader (textures ship as .bmp - no decoder needed)
void MakeGrassTexture() {
    const int S = 512; //256 -> 512 (the worst minification case in the game gets the resolution with the mip chain)
    static unsigned char img[512 * 512 * 3];
    for (int y = 0; y < S; y++) {
        for (int x = 0; x < S; x++) {
            float u = x / (float)S, v = y / (float)S;
            float mottle = 0.55f * WoodHash(u * 10, v * 10) + 0.45f * WoodHash(u * 40, v * 40);
            float blade = 0.90f + 0.10f * WoodHash(u * 160, v * 160);
            int idx = (y * S + x) * 3;
            img[idx + 0] = (unsigned char)(255 * (0.25f + 0.13f * mottle) * blade);
            img[idx + 1] = (unsigned char)(255 * (0.55f + 0.06f * mottle) * blade);
            img[idx + 2] = (unsigned char)(255 * (0.23f + 0.02f * mottle) * blade);
        }
    }
    grassTex = CreateSurfaceTexture(img, S, S, TEX_COLOUR); //mipmapped upload
}

GLuint LoadBmpTexture(const char* path, TexSemantic sem) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    unsigned char hdr[54];
    if (fread(hdr, 1, 54, f) != 54) { fclose(f); return 0; }
    int dataOff = 0, w = 0, hRaw = 0;
    short bpp = 0;
    memcpy(&dataOff, hdr + 10, 4);
    memcpy(&w, hdr + 18, 4);
    memcpy(&hRaw, hdr + 22, 4);
    memcpy(&bpp, hdr + 28, 2);
    if (bpp != 24 || w <= 0 || hRaw == 0 || dataOff < 54) { fclose(f); return 0; }
    bool flip = hRaw > 0;
    long long hLL = hRaw < 0 ? -(long long)hRaw : (long long)hRaw;
    if (hLL > 16384 || w > 16384) { fclose(f); return 0; }
    int h = (int)hLL;
    int rowSize = ((w * 3 + 3) / 4) * 4;
    vector<unsigned char> data((size_t)rowSize * h);
    if (fseek(f, dataOff, SEEK_SET) != 0 || fread(data.data(), 1, data.size(), f) != data.size()) { fclose(f); return 0; }
    fclose(f);
    vector<unsigned char> rgb((size_t)w * h * 3);
    for (int y = 0; y < h; y++) {
        int sy = flip ? (h - 1 - y) : y;
        for (int x = 0; x < w; x++) {
            const unsigned char* px = &data[(size_t)sy * rowSize + x * 3];
            unsigned char* dst = &rgb[((size_t)y * w + x) * 3];
            dst[0] = px[2]; dst[1] = px[1]; dst[2] = px[0];
        }
    }
    return CreateSurfaceTexture(rgb.data(), w, h, sem); //mipmapped upload, semantic-aware (Kd colour / nor vectors / arm data)
}


// ---------------- OBJ loading: fast parse + binary cache ----------

const char* ScanFloat(const char* p, float& out) {
    while (*p == ' ' || *p == '\t') p++;
    out = strtof(p, (char**)&p);
    return p;
}
const char* ScanInt(const char* p, int& out) {
    while (*p == ' ' || *p == '\t') p++;
    out = (int)strtol(p, (char**)&p, 10);
    return p;
}

bool ParseObjFast(const char* path, vector<ObjCorner>& out) {
    out.clear(); // the parser owns the output - a caller recovering from a failed cache load must never see stale or partial entries appended
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return false; }
    vector<char> buf((size_t)sz + 1);
    if (sz > 0 && fread(buf.data(), 1, (size_t)sz, f) != (size_t)sz) { fclose(f); return false; }
    fclose(f);
    buf[(size_t)sz] = '\0';
    vector<array<float, 3> > vs, ns;
    vector<array<float, 2> > ts;
    struct Idx { int v, t, n; };
    vector<array<Idx, 3> > tris;
    vs.reserve(60000); ns.reserve(60000); tris.reserve(60000);
    const char* p = buf.data();
    const char* end = p + sz;
    while (p < end) {
        if (p[0] == 'v' && p + 1 < end && p[1] == ' ') {
            array<float, 3> a; p += 2;
            p = ScanFloat(p, a[0]); p = ScanFloat(p, a[1]); p = ScanFloat(p, a[2]);
            vs.push_back(a);
        } else if (p[0] == 'v' && p + 2 < end && p[1] == 't' && p[2] == ' ') {
            array<float, 2> a; p += 3;
            p = ScanFloat(p, a[0]); p = ScanFloat(p, a[1]);
            ts.push_back(a);
        } else if (p[0] == 'v' && p + 2 < end && p[1] == 'n' && p[2] == ' ') {
            array<float, 3> a; p += 3;
            p = ScanFloat(p, a[0]); p = ScanFloat(p, a[1]); p = ScanFloat(p, a[2]);
            ns.push_back(a);
        } else if (p[0] == 'f' && p + 1 < end && p[1] == ' ') {
            p += 2;
            Idx cs[16]; int nc = 0;
            while (p < end && *p != '\n' && nc < 16) {
                while (p < end && (*p == ' ' || *p == '\t')) p++;
                if (p >= end || *p == '\n' || *p == '\r') break;
                Idx c; c.t = -1; c.n = -1;
                p = ScanInt(p, c.v); c.v--;
                if (p < end && *p == '/') {
                    p++;
                    if (p < end && *p != '/') { p = ScanInt(p, c.t); c.t--; }
                    if (p < end && *p == '/') { p++; p = ScanInt(p, c.n); c.n--; }
                }
                cs[nc++] = c;
            }
            for (int i = 1; i + 1 < nc; i++) {
                array<Idx, 3> tri = {cs[0], cs[i], cs[i + 1]};
                tris.push_back(tri);
            }
        }
        while (p < end && *p != '\n') p++;
        if (p < end) p++;
    }
    if (vs.empty() || tris.empty()) return false;
    float maxY = 0.001f;
    for (size_t i = 0; i < vs.size(); i++) if (vs[i][1] > maxY) maxY = vs[i][1];
    out.reserve(tris.size() * 3);
    for (size_t i = 0; i < tris.size(); i++) {
        for (int k = 0; k < 3; k++) {
            const Idx& c = tris[i][k];
            if (c.v < 0 || c.v >= (int)vs.size()) continue;
            ObjCorner oc;
            oc.px = vs[c.v][0]; oc.py = vs[c.v][1]; oc.pz = vs[c.v][2];
            if (c.n >= 0 && c.n < (int)ns.size()) { oc.nx = ns[c.n][0]; oc.ny = ns[c.n][1]; oc.nz = ns[c.n][2]; }
            else { oc.nx = 0; oc.ny = 1; oc.nz = 0; }
            if (c.t >= 0 && c.t < (int)ts.size()) { oc.tu = ts[c.t][0]; oc.tv = ts[c.t][1]; }
            else { oc.tu = (atan2f(oc.pz, oc.px) / 6.28318f + 0.5f) * 3.0f; oc.tv = (oc.py / maxY) * 1.5f; }
            out.push_back(oc);
        }
    }
    return !out.empty();
}


bool LoadObjCache(const char* path, vector<ObjCorner>& out) {
// load into a temporary and publish only on a complete,
// size-validated read. (Resizing the caller's vector from the
// header before reading would leave partial entries behind on a
// truncated cache, and the fallback parse would then append valid
// geometry after them, corrupting the display list.)
    struct stat st;
    if (stat(path, &st) != 0) return false;
    string cp = string(path) + ".bin";
    struct stat cst;
    if (stat(cp.c_str(), &cst) != 0) return false;
    FILE* f = fopen(cp.c_str(), "rb");
    if (!f) return false;
    ObjCacheHdr h;
    bool ok = fread(&h, sizeof(h), 1, f) == 1 && memcmp(h.magic, "STNC", 4) == 0 && h.ver == 2
              && h.recSize == (unsigned)sizeof(ObjCorner)
              && h.objSize == (long long)st.st_size && h.objMtime == (long long)st.st_mtime && h.corners > 0
              && h.corners <= 4000000u //sanity cap before the resize - the largest shipped model is ~176k corners; a length-matched file claiming millions would otherwise force a huge allocation on a corrupt or hostile cache
              && (long long)cst.st_size == (long long)sizeof(h) + (long long)h.corners * (long long)sizeof(ObjCorner);
    vector<ObjCorner> tmp;
    if (ok) {
        tmp.resize(h.corners);
        ok = fread(tmp.data(), sizeof(ObjCorner), h.corners, f) == h.corners;
    }
    fclose(f);
    if (!ok) return false;
    out.swap(tmp);
    return true;
}

void SaveObjCache(const char* path, const vector<ObjCorner>& corners) {
    struct stat st;
    if (stat(path, &st) != 0 || corners.empty()) return;
    string cp = string(path) + ".bin";
    string tp = cp + ".tmp";
    FILE* f = fopen(tp.c_str(), "wb");
    if (!f) return;
    ObjCacheHdr h;
    memcpy(h.magic, "STNC", 4); h.ver = 2;
    h.objSize = (long long)st.st_size; h.objMtime = (long long)st.st_mtime;
    h.corners = (unsigned)corners.size();
    h.recSize = (unsigned)sizeof(ObjCorner);
    bool ok = fwrite(&h, sizeof(h), 1, f) == 1
              && fwrite(corners.data(), sizeof(ObjCorner), corners.size(), f) == corners.size();
    if (fclose(f) != 0) ok = false;
// publish atomically - a crash mid-write must leave the
// previous cache (or none), never a torn file at the final path.
// The publish is the checked FileReplace: removing the old cache
// before renaming would lose the good cache if the rename then
// failed.
    if (!ok) { remove(tp.c_str()); return; }
    if (!FileReplace(tp.c_str(), cp.c_str())) remove(tp.c_str());
}

static void CompileCornersAsList(const vector<ObjCorner>& corners, GLuint list) {
    glNewList(list, GL_COMPILE);
    glBegin(GL_TRIANGLES);
    for (size_t i = 0; i < corners.size(); i++) {
        const ObjCorner& c = corners[i];
        glNormal3f(c.nx, c.ny, c.nz);
        glTexCoord2f(c.tu, c.tv);
        glVertex3f(c.px, c.py, c.pz);
    }
    glEnd();
    glEndList();
}

bool LoadObjAsList(const char* path, GLuint list) {
    vector<ObjCorner> corners;
    if (!LoadObjCache(path, corners)) {
        if (!ParseObjFast(path, corners)) return false;
        SaveObjCache(path, corners);
    }
    CompileCornersAsList(corners, list);
    return true;
}


// -------------------- marker pass --------------------
// Every marker (last move, check, selection, hover, legal moves, hint)
// is drawn IN THE WORLD at the end of OnDisplay's world render - after
// the board, the dressing, the pieces and the coordinates, before
// PostComposite - lying on the board plane with the depth test ON and
// depth write OFF, unlit and fog-free, with plain GL 1.1 fixed
// function. Occlusion is not computed: the depth buffer the world
// already wrote cuts every marker per-pixel against whatever stands
// in front of it (pieces, gliding pieces, tray pieces, furniture,
// trees - anything depth-writing drawn earlier). This replaced the
// display-space hull/SAT pass (removed 9 Dec 2026, Marker Rework):
// its convex hulls approximated silhouettes, dropped primitives
// whole, and surrendered on near-camera furniture by design.
#include <chrono>
#include <algorithm>

bool gMarkersSuppress = false;

namespace {
GLdouble gCapMV[16], gCapProj[16];
GLint gCapVP[4] = {0, 0, 0, 0};
bool gCapValid = false;
int gPlanI[64], gPlanO[64]; // the last pass's composition plan (lane codes as in DrawMarkersPass), for the capture diagnostic
bool gPlanDisc[64], gPlanGlow[64], gPlanAccent[64];
float gSqX[64], gSqY[64]; // projected square centres of the last pass, display pixels (y up)
bool gPlanValid = false;
double gMarkerUsTotal = 0.0;
double gEmitUsTotal = 0.0, gDrawUsTotal = 0.0; // phase split for the cost diagnosis (generation+state vs the draw call itself)
long gMarkerUsFrames = 0;
long gPrimsTested = 0, gPrimsEmitted = 0; // pass diagnostics (read via MarkersPhaseAvgs)

bool NoMarkersEnv() {
    static int c = -1;
    if (c < 0) { const char* e = getenv("STAUNTON_NO_MARKERS"); c = (e && e[0] == '1') ? 1 : 0; }
    return c == 1;
}

} // namespace


bool LoadObjList(const char* path, GLuint list) {
    // the hull-free model load (9 Dec 2026): this function used to also
    // extract the pieces' hull point sets for the old marker pass
    // (LoadObjListAndHull / BuildHullFromCorners / LoadObjHull, all
    // removed with it) - the depth-tested marker pass needs no
    // outlines, and nothing else read the sets. Parse, cache and
    // list-compile are unchanged, as are the failure returns.
    vector<ObjCorner> corners;
    if (!LoadObjCache(path, corners)) {
        if (!ParseObjFast(path, corners)) return false;
        SaveObjCache(path, corners);
    }
    CompileCornersAsList(corners, list);
    return true;
}

// The fallback point sets: the exact tessellation vertices of the
// shapes above. The transform stacks below replay the shape
// functions' own calls; the profiles are the shared *_PROF constants.
// If a shape function changes, its block here must change with it - the
// dense-sample validation (BuildFallbackSamples) is the measured guard.
void MarkersCaptureWorld() {
    float mv[16], pj[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, mv);
    glGetFloatv(GL_PROJECTION_MATRIX, pj);
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    for (int i = 0; i < 16; i++) { gCapMV[i] = mv[i]; gCapProj[i] = pj[i]; }
    for (int i = 0; i < 4; i++) gCapVP[i] = vp[i];
    gCapValid = true;
}

bool MarkersGetCapturedMatrices(GLdouble mv[16], GLdouble proj[16], GLint vp[4]) {
    if (!gCapValid) return false;
    for (int i = 0; i < 16; i++) { mv[i] = gCapMV[i]; proj[i] = gCapProj[i]; }
    for (int i = 0; i < 4; i++) vp[i] = gCapVP[i];
    return true;
}

double MarkersPassAvgUs() { return gMarkerUsFrames > 0 ? gMarkerUsTotal / (double)gMarkerUsFrames : 0.0; }
void MarkersPhaseAvgs(double& genUs, double& drawUs, double& primsTested, double& primsEmitted) {
    genUs = gMarkerUsFrames > 0 ? (gEmitUsTotal - gDrawUsTotal) / (double)gMarkerUsFrames : 0.0; // generation + state setup/restore
    drawUs = gMarkerUsFrames > 0 ? gDrawUsTotal / (double)gMarkerUsFrames : 0.0; // the draw call itself
    primsTested = gMarkerUsFrames > 0 ? (double)gPrimsTested / (double)gMarkerUsFrames : 0.0;
    primsEmitted = gMarkerUsFrames > 0 ? (double)gPrimsEmitted / (double)gMarkerUsFrames : 0.0;
}

bool MarkersDumpPlan(const char* path) {
    // Batch 5A (L12): the plan is diagnostic output too - build it
    // completely, then publish through the same checked atomic
    // path as the PPM it accompanies.
    if (!path || !path[0]) return false;
    string text = "# per-square marker plan, image coords (x right, y DOWN): sq cx cy laneI laneO disc glow accent\n";
    char line[256];
    for (int sq = 0; sq < 64; sq++) {
        int n = snprintf(line, sizeof line, "%d %.2f %.2f %d %d %d %d %d\n", sq, (double)gSqX[sq], (double)(winH - gSqY[sq]),
                gPlanI[sq], gPlanO[sq], gPlanDisc[sq] ? 1 : 0, gPlanGlow[sq] ? 1 : 0, gPlanAccent[sq] ? 1 : 0);
        if (n < 0 || n >= (int)sizeof line) return false;
        text.append(line, (size_t)n);
    }
    return DiagnosticWriteBytesAtomic(path, (const unsigned char*)text.data(), text.size());
}

namespace {
// ---- projection: world/object point -> display pixels ----
// The combined matrix (projection x modelview) is built ONCE per frame
// (and once per recorded instance); projecting is then a single
// matrix-vector product plus the perspective divide. (gluProject was
// the first implementation and cost milliseconds per frame - it
// inverts the combined matrix on every call.)
void MatMulD(const GLdouble* a, const GLdouble* b, GLdouble* out) { // out = a * b, column-major
    for (int c = 0; c < 4; c++)
        for (int r = 0; r < 4; r++) {
            double s = 0;
            for (int k = 0; k < 4; k++) s += a[k * 4 + r] * b[c * 4 + k];
            out[c * 4 + r] = s;
        }
}
bool ProjectPt(double ox, double oy, double oz, const GLdouble* comb, float& sx, float& sy) {
    double cx = comb[0] * ox + comb[4] * oy + comb[8] * oz + comb[12];
    double cy = comb[1] * ox + comb[5] * oy + comb[9] * oz + comb[13];
    double cw = comb[3] * ox + comb[7] * oy + comb[11] * oz + comb[15];
    if (cw <= 0.0) return false; // behind the camera
    double wx = gCapVP[0] + (cx / cw * 0.5 + 0.5) * gCapVP[2];
    double wy = gCapVP[1] + (cy / cw * 0.5 + 0.5) * gCapVP[3];
    sx = (float)((wx - gCapVP[0]) / (double)(gCapVP[2] > 0 ? gCapVP[2] : 1) * winW);
    sy = (float)((wy - gCapVP[1]) / (double)(gCapVP[3] > 0 ? gCapVP[3] : 1) * winH);
    return true;
}

// ---- primitive emission with complete-primitive clipping ----
struct MVert { float x, y, z, a; };
// Surviving primitives are BATCHED into one triangle list and drawn
// with a single glDrawArrays: per-primitive glBegin/glEnd measured
// ~26 us each under software GL (hundreds of prims = milliseconds per
// frame), while the SAT work itself is tens of microseconds.
vector<float> gBatchPos, gBatchCol; // x,y,z per vertex (world space); r,g,b,a per vertex
void EmitPrim(const MVert* v, int nv, float r, float g, float b) {
    // Marker visibility (12 Dec 2026, O1): marker colours are authored
    // display values, but in Rich with post on they land in the HDR
    // target and pass through ACES+gamma, which brightens and
    // desaturates them (the Rich move dot measured near-zero warmth
    // on Study light squares). Linearize here - the single sink every
    // marker colour passes through - exactly as DrawCoordinates
    // already does for its colours. The converted triple is cached
    // (4 exact-match entries): a disc emits ~144 prims of one colour,
    // and the uncached powf triple measured +85 us/frame of
    // generation time on the 27-disc fixture (8544 prims); the cache
    // returns bit-identical powf results and removes most of that
    // uncached conversion overhead (cached generation median 631
    // us/frame vs 612 baseline and 696 uncached: +19 us, ~3.1%).
    if (PostTargetActive()) {
        static float cR[4] = {-1.0f, -1.0f, -1.0f, -1.0f}, cG[4] = {0, 0, 0, 0}, cB[4] = {0, 0, 0, 0};
        static float oR[4] = {0, 0, 0, 0}, oG[4] = {0, 0, 0, 0}, oB[4] = {0, 0, 0, 0};
        static int cNext = 0;
        int hit = -1;
        for (int i = 0; i < 4; i++) if (cR[i] == r && cG[i] == g && cB[i] == b) { hit = i; break; }
        if (hit >= 0) { r = oR[hit]; g = oG[hit]; b = oB[hit]; }
        else {
            float lr = powf(r, 2.2f), lg = powf(g, 2.2f), lb = powf(b, 2.2f);
            cR[cNext] = r; cG[cNext] = g; cB[cNext] = b;
            oR[cNext] = lr; oG[cNext] = lg; oB[cNext] = lb;
            cNext = (cNext + 1) & 3;
            r = lr; g = lg; b = lb;
        }
    }
    gPrimsTested++;
    gPrimsEmitted++;
    static const int TRI[6] = {0, 1, 2, 0, 2, 3}; // a quad becomes two triangles; a fan triangle uses the first three
    int n = (nv == 3) ? 3 : 6;
    for (int i = 0; i < n; i++) {
        const MVert& mv = v[TRI[i]];
        gBatchPos.push_back(mv.x); gBatchPos.push_back(mv.y); gBatchPos.push_back(mv.z);
        gBatchCol.push_back(r); gBatchCol.push_back(g); gBatchCol.push_back(b); gBatchCol.push_back(mv.a);
    }
}
// glBindBuffer is GL 1.5 - beyond the owner's GL 1.1 headers - so it
// is resolved once through the same GetProc route rich.cpp uses, and
// the two buffer tokens carry #ifndef guards. Whether buffer objects
// exist at all is a property of the CONTEXT, not of the loader: a
// non-null GetProc result does not establish support (Khronos' loading
// guidance is explicit on this), so FlushMarkerBatch asks
// MarkerBufferObjectsSupported() first - core GL 1.5 or
// GL_ARB_vertex_buffer_object - and only then touches the binding.
#ifndef GL_ARRAY_BUFFER
#define GL_ARRAY_BUFFER 0x8892
#endif
#ifndef GL_ARRAY_BUFFER_BINDING
#define GL_ARRAY_BUFFER_BINDING 0x8894
#endif
typedef void (APIENTRY *PFNMarkerBindBuffer)(GLenum, GLuint);
static bool MarkerBufferObjectsSupported() {
    static int supported = -1; // the game renders into one context; cache the answer
    if (supported >= 0) return supported == 1;
    supported = 0;
    const char* ver = (const char*)glGetString(GL_VERSION);
    if (ver) {
        int maj = 0, min = 0;
        if (sscanf(ver, "%d.%d", &maj, &min) == 2 && (maj > 1 || (maj == 1 && min >= 5))) supported = 1;
    }
    if (!supported) {
        const char* ext = (const char*)glGetString(GL_EXTENSIONS);
        if (ext) {
            const char* hit = strstr(ext, "GL_ARB_vertex_buffer_object");
            // token-boundary check: the name must stand alone in the list
            if (hit && (hit == ext || hit[-1] == ' ') && (hit[sizeof("GL_ARB_vertex_buffer_object") - 1] == ' ' || hit[sizeof("GL_ARB_vertex_buffer_object") - 1] == '\0')) supported = 1;
        }
    }
    return supported == 1;
}
static PFNMarkerBindBuffer MarkerBindBuffer() {
    static PFNMarkerBindBuffer fn = nullptr;
    static bool tried = false;
    if (!tried) {
        tried = true;
#ifdef _WIN32
        void* p = (void*)wglGetProcAddress("glBindBuffer");
        if (p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) p = nullptr;
#else
        void* p = (void*)glXGetProcAddress((const GLubyte*)"glBindBuffer");
#endif
        fn = (PFNMarkerBindBuffer)p;
    }
    return fn;
}
void FlushMarkerBatch() {
    if (gBatchPos.empty()) return;
// The pointers below are client-memory addresses; with an array
// buffer bound they would be read as byte offsets into it instead.
// Nothing in the game binds one today (models are display lists, the
// Rich path draws through shaders and FBOs), but the batch does not
// rely on that - and it does not touch the binding blindly either:
//   - capability comes first (MarkerBufferObjectsSupported: core 1.5
//     or GL_ARB_vertex_buffer_object). On a context without buffer
//     objects the binding token does not exist, nothing can be bound,
//     and the pointers are addresses by construction - no query.
//   - on a capable context the incoming binding is saved, zero is
//     bound for the draw, and the binding is restored afterwards.
//   - if the context is capable but the entry point cannot be
//     resolved, the batch is SKIPPED: drawing anyway would risk the
//     driver reading the pointers as offsets into a bound buffer.
// The capability check and the skip sit BEFORE the client-attrib
// push below, so the skip path can never strand a pushed entry on
// the client attribute stack (round-4 review catch: the skip used
// to return after the push, leaking one entry per skipped frame).
    const bool bufSupported = MarkerBufferObjectsSupported();
    PFNMarkerBindBuffer bindBuffer = bufSupported ? MarkerBindBuffer() : nullptr;
    if (bufSupported && !bindBuffer) { gBatchPos.clear(); gBatchCol.clear(); return; }
// Client vertex-array state (enables AND pointer definitions) is not
// covered by glPushAttrib; GL 1.1's glPushClientAttrib saves and
// restores it as a block, so no stale client-array state can escape
// into the HUD/UI drawing that follows the pass.
    glPushClientAttrib(GL_CLIENT_VERTEX_ARRAY_BIT);
    GLint arrayBufferWas = 0;
    if (bufSupported) {
        glGetIntegerv(GL_ARRAY_BUFFER_BINDING, &arrayBufferWas);
        if (arrayBufferWas != 0) bindBuffer(GL_ARRAY_BUFFER, 0);
    }
    glEnableClientState(GL_VERTEX_ARRAY);
    glEnableClientState(GL_COLOR_ARRAY);
    glVertexPointer(3, GL_FLOAT, 0, gBatchPos.data());
    glColorPointer(4, GL_FLOAT, 0, gBatchCol.data());
    glDrawArrays(GL_TRIANGLES, 0, (GLsizei)(gBatchPos.size() / 3));
    if (bufSupported && arrayBufferWas != 0) bindBuffer(GL_ARRAY_BUFFER, (GLuint)arrayBufferWas);
    glPopClientAttrib();
    gBatchPos.clear(); gBatchCol.clear();
}
GLdouble gCapComb[16]; // projection x base modelview for this frame, built once by the pass
bool RingPt(float cx, float cz, float my, float rad, float ang, MVert& out, float alpha) {
    out.x = cx + rad * cosf(ang); out.y = my; out.z = cz + rad * sinf(ang); out.a = alpha;
    return true; // world space: the GPU clips against the frustum and the depth buffer decides occlusion - no CPU projection, no behind-camera rejection
}
void DrawAnnulusM(float cx, float cz, float my, float rIn, float rOut, float r, float g, float b, float alpha) {
    const int SEG = 128; // annuli are 3 bands x 128 segments
    const float BW[3] = {0.45f, 1.0f, 0.45f}; // band weights; the middle band is the peak (measurement region)
    for (int band = 0; band < 3; band++) {
        float ra = rIn + (rOut - rIn) * (band / 3.0f);
        float rb = rIn + (rOut - rIn) * ((band + 1) / 3.0f);
        float a = alpha * BW[band];
        for (int i = 0; i < SEG; i++) {
            float t0 = (float)i * 6.2831853f / SEG, t1 = (float)(i + 1) * 6.2831853f / SEG;
            MVert v[4];
            if (!RingPt(cx, cz, my, ra, t0, v[0], a)) continue;
            if (!RingPt(cx, cz, my, ra, t1, v[1], a)) continue;
            if (!RingPt(cx, cz, my, rb, t1, v[2], a)) continue;
            if (!RingPt(cx, cz, my, rb, t0, v[3], a)) continue;
            EmitPrim(v, 4, r, g, b);
        }
    }
}
void DrawDiscM(float cx, float cz, float my, float rad, float r, float g, float b, float alpha, const float prof[4]) {
    const int SEG = 48;
    const float F[4] = {0.0f, 0.5f, 0.78f, 1.0f};
    MVert c;
    if (!RingPt(cx, cz, my, 0.0f, 0.0f, c, alpha * prof[0])) return;
    for (int i = 0; i < SEG; i++) {
        float t0 = (float)i * 6.2831853f / SEG, t1 = (float)(i + 1) * 6.2831853f / SEG;
        MVert p1, p2;
        if (!RingPt(cx, cz, my, rad * F[1], t0, p1, alpha * prof[1])) continue;
        if (!RingPt(cx, cz, my, rad * F[1], t1, p2, alpha * prof[1])) continue;
        MVert tri[3] = {c, p1, p2};
        EmitPrim(tri, 3, r, g, b);
    }
    for (int band = 1; band < 3; band++) {
        for (int i = 0; i < SEG; i++) {
            float t0 = (float)i * 6.2831853f / SEG, t1 = (float)(i + 1) * 6.2831853f / SEG;
            MVert v[4];
            if (!RingPt(cx, cz, my, rad * F[band], t0, v[0], alpha * prof[band])) continue;
            if (!RingPt(cx, cz, my, rad * F[band], t1, v[1], alpha * prof[band])) continue;
            if (!RingPt(cx, cz, my, rad * F[band + 1], t1, v[2], alpha * prof[band + 1])) continue;
            if (!RingPt(cx, cz, my, rad * F[band + 1], t0, v[3], alpha * prof[band + 1])) continue;
            EmitPrim(v, 4, r, g, b);
        }
    }
}
} // namespace

// Thread-CPU clock for the pass cost: on a shared/throttled machine the
// wall clock bills other tenants' work to this pass (identical solo
// runs measured 8 ms and 68 ms); the calling thread's own CPU time is
// the honest figure for the report.
static double PassNowUs() {
#ifdef _WIN32
// the calling thread's CPU time, matching the Linux branch and this
// function's contract - a wall-clock read would bill other threads'
// waits to the pass
    FILETIME ct, et, kt, ut;
    if (GetThreadTimes(GetCurrentThread(), &ct, &et, &kt, &ut)) {
        ULARGE_INTEGER k, u;
        k.LowPart = kt.dwLowDateTime; k.HighPart = kt.dwHighDateTime;
        u.LowPart = ut.dwLowDateTime; u.HighPart = ut.dwHighDateTime;
        return (double)(k.QuadPart + u.QuadPart) / 10.0;   // 100 ns units -> us
    }
    return chrono::duration<double, micro>(chrono::steady_clock::now().time_since_epoch()).count();
#else
    struct timespec ts;
    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &ts);
    return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
#endif
}

void DrawMarkersPass() {
    double t0 = PassNowUs();
    if (!gCapValid || gMarkersSuppress || NoMarkersEnv()) return;
    MatMulD(gCapProj, gCapMV, gCapComb); // this frame's combined matrix for all world-space marker points

// ---- predicates: copied from the in-world marker block this pass replaces ----
    int checkSq = -1;
    if (InCheck(state, state.wt)) checkSq = FindKing(state, state.wt);
    bool hintActive = (hintTo >= 0 && glutGet(GLUT_ELAPSED_TIME) < hintUntilMs);
    bool hoverLive = (hoverSq >= 0 && ui == UI_GAME && !paused && !gameOver && !anim.active && !(aiEnabled && state.wt == aiPlaysWhite));
    bool movesLive = (selectedFrom >= 0 && !gameOver && !anim.active);
    // Midnight under the HDR grade (measured, the 9 Dec §6.2 matrix): the
    // warm grade eats cool separation and inflates warm readings, so three
    // families carry a Midnight-Rich-only calibration - the hover ivory is
    // cooled (Δwarmth was +28.3 against the < +15 cap; Δlum +32.2 in the
    // round-2 matrix keeps its margin), the check red is deepened
    // (Δred was +9.3 against > +10), and the hint cool is the deepest
    // step of the Rich hint family below.
    // The hint family is deepened for Rich in EVERY scene (round 4, on
    // ChatGPT's F3 direction): on light squares the base tint read Δcool
    // +10.2/+11.0/+7.9 in Study/Garden/Midnight Rich against the approved
    // >= +12 floor (hint-to already carried the same family and cleared
    // at +13.5; both directions share this one colour, so both are
    // re-measured after the change). Classic keeps the base tint, whose
    // light-square readings (+54.6 and up) already clear its >= +40.
    // Every other scene/renderer uses the base colours below.
    bool richMode = RichActive();
    bool midRich = richMode && settings.scene == 3;
    float hintR = midRich ? 0.12f : (richMode ? 0.28f : 0.45f), hintG = midRich ? 0.50f : (richMode ? 0.66f : 0.80f);
    float hovR = midRich ? 0.45f : 0.93f, hovG = midRich ? 0.70f : 0.96f;
    float chkR = midRich ? 0.96f : 0.92f, chkG = midRich ? 0.05f : 0.10f, chkB = midRich ? 0.02f : 0.05f;
    // The HDR grade eats the gold family's warmth on light squares
    // (measured, §6.2 matrix): in Study Rich it inverts outright (disc
    // core Δwarmth -17..-27, selection ring -13.4, against the F1 Rich
    // floor of +25), and in Classroom/Garden Rich the selection ring
    // reads only +17..+20. So the Rich colour path carries a deepened
    // gold: a more saturated core (also slightly larger and fully
    // opaque, so less of the square bleeds through it) and a deepened
    // selection ring. Classic keeps the base gold; dark squares are
    // luminance-carried with large margins in both paths.
    bool richGold = RichActive();
    float goldG = richGold ? 0.54f : 0.80f, goldB = richGold ? 0.04f : 0.38f; // Rich core deepened again (12 Dec 2026 visibility audit: with the HDR wash corrected in EmitPrim, this core measures Δwarmth +165.8 worst-case on Rich light squares)
    float goldA = richGold ? 1.00f : 0.85f, goldRad = richGold ? 0.15f : 0.13f;
    float selG = richGold ? 0.62f : 0.78f, selB = richGold ? 0.08f : 0.36f;
    float selA = richGold ? 1.00f : 0.90f;
    float accG = richGold ? 0.64f : 0.80f, accB = richGold ? 0.10f : 0.42f; // last-move accents are gold family too
    bool anyMarker = lastMoveFrom >= 0 || checkSq >= 0 || selectedFrom >= 0 || hintActive || hoverLive;
    if (!anyMarker) return;

    double tH = PassNowUs();

// ---- composition plan: per-square lanes, priority by value ----
    enum { L_NONE = 0, L_HOVER = 1, L_HINTFROM = 2, L_SELECT = 3 };        // Lane I, low to high
    enum { O_NONE = 0, O_HINTTO = 1, O_CAPTURE = 2, O_CHECK = 3 };          // Lane O, low to high
    int laneI[64] = {0}, laneO[64] = {0};
    bool quietDisc[64] = {false}, underGlow[64] = {false};
    if (checkSq >= 0) laneO[checkSq] = O_CHECK;
    if (selectedFrom >= 0) laneI[selectedFrom] = L_SELECT;
    if (movesLive) {
        for (size_t i = 0; i < currentLegal.size(); i++) {
            const Move& m = currentLegal[i];
            if (m.from != selectedFrom) continue;
            bool capture = state.b[m.to] != 0 || m.isEP;
            if (capture) { if (laneO[m.to] < O_CAPTURE) laneO[m.to] = O_CAPTURE; }
            else quietDisc[m.to] = true;
        }
    }
    if (hintActive) {
        if (laneI[hintFrom] < L_HINTFROM) laneI[hintFrom] = L_HINTFROM; // selection supersedes hint-from
        if (laneO[hintTo] == O_NONE) { laneO[hintTo] = O_HINTTO; }
        else if (laneI[hintTo] == L_NONE) { laneI[hintTo] = -1; } // -1 marks the hint-to dropped to Lane I
        // else: both lanes taken on that square - the hint-to is suppressed there
    }
    if (hoverLive) {
        if (selectedFrom >= 0) {
            for (size_t i = 0; i < currentLegal.size(); i++)
                if (currentLegal[i].from == selectedFrom && currentLegal[i].to == hoverSq) { underGlow[hoverSq] = true; break; }
        } else if (state.b[hoverSq] != 0 && (state.b[hoverSq] > 0) == state.wt) {
            for (size_t i = 0; i < currentLegal.size(); i++)
                if (currentLegal[i].from == hoverSq) { if (laneI[hoverSq] == L_NONE) laneI[hoverSq] = L_HOVER; break; }
        }
    }

    // ---- record the plan for the capture diagnostics ----
    {
        float my0 = 0.016f; // the D3 lift, uniform at every tier (see the state block)
        for (int sq = 0; sq < 64; sq++) {
            gPlanI[sq] = laneI[sq]; gPlanO[sq] = laneO[sq];
            gPlanDisc[sq] = quietDisc[sq]; gPlanGlow[sq] = underGlow[sq];
            gPlanAccent[sq] = (lastMoveFrom >= 0 && (sq == lastMoveFrom || sq == lastMoveTo));
            float px, py;
            if (ProjectPt(sq % 8 - 4 + 0.5f, my0, sq / 8 - 4 + 0.5f, gCapComb, px, py)) { gSqX[sq] = px; gSqY[sq] = py; }
        }
        gPlanValid = true;
    }

// ---- GL state: the frame's own world matrices, depth test ON ----
// Marker rework (9 Dec 2026): the pass draws IN THE WORLD now - the
// captured projection/modelview are loaded, the depth test is enabled
// (depth write stays off), and the depth buffer cuts every marker
// per-pixel against whatever the world already drew. Polygon offset
// -1/-1 plus the preserved height lift resolve board-plane precision
// only; the offset is far too small to pull a marker in front of a
// piece - the D6 fixtures in the build report are the proof. Every
// state item touched is saved above and restored below, as before.
    float my = 0.016f; // the marker height offset - the approved D3 value at EVERY tier (the old pass inherited a quality split, 0.016 High / 0.004 below, with no measured reason; ChatGPT's review flagged it and the uniform value follows the brief)
    GLint matrixMode = 0;
    glGetIntegerv(GL_MATRIX_MODE, &matrixMode);
    GLboolean wasLight = glIsEnabled(GL_LIGHTING), wasTex = glIsEnabled(GL_TEXTURE_2D);
    GLboolean wasDepth = glIsEnabled(GL_DEPTH_TEST), wasFog = glIsEnabled(GL_FOG), wasBlend = glIsEnabled(GL_BLEND);
    GLboolean wasCull = glIsEnabled(GL_CULL_FACE); // the marker primitives do not share one winding (disc fans, annulus strips and corner accents are wound differently), so the pass must not inherit the scene's cull state - it is disabled below and restored after the draw
    GLint depthFuncWas = GL_LESS; glGetIntegerv(GL_DEPTH_FUNC, &depthFuncWas);
    GLboolean wasPolyOff = glIsEnabled(GL_POLYGON_OFFSET_FILL);
    GLfloat polyFactorWas = 0.0f, polyUnitsWas = 0.0f;
    glGetFloatv(GL_POLYGON_OFFSET_FACTOR, &polyFactorWas); glGetFloatv(GL_POLYGON_OFFSET_UNITS, &polyUnitsWas);
    GLint vpNow[4];
    glGetIntegerv(GL_VIEWPORT, vpNow);
    GLfloat curCol[4]; glGetFloatv(GL_CURRENT_COLOR, curCol); // the state contract names the current colour explicitly: saved here, restored after the draw (the batch itself colours per-vertex and never touches it)
    GLint blendSrc = GL_SRC_ALPHA, blendDst = GL_ONE_MINUS_SRC_ALPHA; glGetIntegerv(GL_BLEND_SRC, &blendSrc); glGetIntegerv(GL_BLEND_DST, &blendDst); // the pass sets its own blend factors below, so the incoming pair is saved and restored like the rest
    GLboolean depthMaskWas = GL_TRUE; glGetBooleanv(GL_DEPTH_WRITEMASK, &depthMaskWas); //same for the depth mask - it was previously restored to a hard-coded GL_TRUE
    bool vpChanged = !(vpNow[0] == gCapVP[0] && vpNow[1] == gCapVP[1] && vpNow[2] == gCapVP[2] && vpNow[3] == gCapVP[3]);
    if (vpChanged) glViewport(gCapVP[0], gCapVP[1], gCapVP[2], gCapVP[3]); // the captured world viewport, not an assumed full window: the loaded matrices (gCapProj/gCapMV) and gCapVP are one consistent set from MarkersCaptureWorld - if the world rendered into a sub-rectangle or a differently-sized target, the markers must land in that same rectangle
    glMatrixMode(GL_PROJECTION); glPushMatrix(); glLoadMatrixd(gCapProj);
    glMatrixMode(GL_MODELVIEW); glPushMatrix(); glLoadMatrixd(gCapMV);
    glDisable(GL_LIGHTING); glDisable(GL_TEXTURE_2D); glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);
    glEnable(GL_DEPTH_TEST); glDepthFunc(GL_LEQUAL);
    glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(-1.0f, -1.0f);
    glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);

    const float DISC_PROF[4] = {1.0f, 0.88f, 0.5f, 0.12f};
    const float RICH_DISC_PROF[4] = {1.0f, 0.94f, 0.66f, 0.24f}; // Rich quiet-dot glow (12 Dec 2026): the shared pale glow measured Δwarmth -13.6..+13.3 on Rich light squares - no visible body; the Rich profile holds warmth through the mid ring and feather
    const float RICH_DISC_PROF_DARK[4] = {1.0f, 0.90f, 0.34f, 0.02f}; // dark-square variant (13 Dec 2026): on a near-black square the light-square glow's saturated feather (measured warmth 123 at the rim band) read as a dark rim around the core; the dark glow is paler (1.0, 0.80, 0.42) and its feather fades to near-zero at the edge (edge step 99 -> ~60 luminance, feather warmth 123 -> 44), so the dot melts into the square in the same core-plus-halo language as the light-square dot. Same linearization, no raw bypass.
    const float CORE_PROF[4] = {1.0f, 1.0f, 1.0f, 1.0f}; // D5 clarity core: flat alpha across its small radius - a definite centre inside the feathered glow (\"light with a heart\", Marker_Rework_Brief.md)
    const float GLOW_PROF[4] = {1.0f, 0.95f, 0.6f, 0.15f};
    // last-move corner accents (inset 0.06, arms 0.16, every point >= 0.52 from the centre)
    if (lastMoveFrom >= 0) {
        int sqs[2] = {lastMoveFrom, lastMoveTo};
        float seen[16][4]; int nSeen = 0;
        for (int s = 0; s < 2; s++) {
            float cx = sqs[s] % 8 - 4 + 0.5f, cz = sqs[s] / 8 - 4 + 0.5f;
            for (int c = 0; c < 4; c++) {
                float sx = (c & 1) ? 1.0f : -1.0f, sz = (c & 2) ? 1.0f : -1.0f;
                // arm quads in world coords: (x0, z0, x1, z1)
                float arms[2][4] = {
                    {cx + sx * 0.28f, cz + sz * 0.44f, cx + sx * 0.49f, cz + sz * 0.49f}, // along the horizontal edge
                    {cx + sx * 0.44f, cz + sz * 0.28f, cx + sx * 0.49f, cz + sz * 0.44f}, // along the vertical edge
                };
                for (int a = 0; a < 2; a++) {
                    float* w = arms[a];
                    bool dup = false;
                    for (int k = 0; k < nSeen; k++)
                        if (seen[k][0] == w[0] && seen[k][1] == w[1] && seen[k][2] == w[2] && seen[k][3] == w[3]) { dup = true; break; }
                    if (dup) continue; // accents are deduplicated per board corner
                    if (nSeen < 16) { seen[nSeen][0] = w[0]; seen[nSeen][1] = w[1]; seen[nSeen][2] = w[2]; seen[nSeen][3] = w[3]; nSeen++; }
                    float wx[4] = {w[0], w[2], w[2], w[0]}, wz[4] = {w[1], w[1], w[3], w[3]};
                    MVert fv[4];
                    for (int k = 0; k < 4; k++) { fv[k].x = cx + (wx[k] - cx) * 1.18f; fv[k].y = my; fv[k].z = cz + (wz[k] - cz) * 1.18f; fv[k].a = 0.22f; }
                    EmitPrim(fv, 4, 1.0f, accG, accB); // the feather: the arm scaled 1.18x about the square's centre at low alpha, beneath the solid arm (D5: solid arms INSIDE their feather - the old accents had no feather at all)
                    MVert v[4];
                    for (int k = 0; k < 4; k++) { v[k].x = wx[k]; v[k].y = my; v[k].z = wz[k]; v[k].a = 0.85f; } // the solid arm itself
                    EmitPrim(v, 4, 1.0f, accG, accB);
                }
            }
        }
    }
    // centre discs: the hover under-glow first (beneath), then the quiet discs at full strength
    for (int sq = 0; sq < 64; sq++) {
        float cx = sq % 8 - 4 + 0.5f, cz = sq / 8 - 4 + 0.5f;
        if (underGlow[sq]) DrawDiscM(cx, cz, my, 0.34f, 0.93f, 0.96f, 1.00f, 0.10f, GLOW_PROF); //same near-neutral white as the hover ring (one ivory family)
        if (sq == checkSq) DrawDiscM(cx, cz, my, 0.42f, chkR, chkG, chkB, 0.50f, CORE_PROF); // D5's check core: a solid red pool at the king's base - the centre lies under the king (base ~0.345), the rim reads as a solid ring of red hugging the base inside the Lane O annulus
        if (quietDisc[sq]) { if (richGold) { bool darkSq = ((sq % 8 + sq / 8) % 2 == 1); if (darkSq) DrawDiscM(cx, cz, my, 0.30f, 1.0f, 0.80f, 0.42f, 0.72f, RICH_DISC_PROF_DARK); else DrawDiscM(cx, cz, my, 0.30f, 1.0f, 0.66f, 0.10f, 0.72f, RICH_DISC_PROF); } else DrawDiscM(cx, cz, my, 0.30f, 1.0f, 0.82f, 0.45f, 0.60f, DISC_PROF); DrawDiscM(cx, cz, my, goldRad, 1.0f, goldG, goldB, goldA, CORE_PROF); } // the core: saturated gold at high alpha, small enough that the feather still reads as light, not paint; the Rich glow joins the gold family at higher alpha so the disc has a visible body on warm light squares (12 Dec 2026); dark squares (odd parity per DrawBoard) take the paler edge-faded glow so the feather reads as light, not a rim (13 Dec 2026)
    }
    // Lane I annuli (0.40-0.45), then Lane O annuli (0.45-0.50)
    for (int sq = 0; sq < 64; sq++) {
        if (laneI[sq] == L_NONE) continue;
        float cx = sq % 8 - 4 + 0.5f, cz = sq / 8 - 4 + 0.5f;
        if (laneI[sq] == L_SELECT) { DrawAnnulusM(cx, cz, my, 0.40f, 0.45f, 1.0f, selG, selB, selA); DrawAnnulusM(cx, cz, my, 0.413f, 0.437f, 1.0f, selG, selB, 1.0f); } // the edge ring: a thin solid band at the lane's peak radius, so the selected square has a boundary the eye can hold
        else if (laneI[sq] == L_HINTFROM) { DrawAnnulusM(cx, cz, my, 0.40f, 0.45f, hintR, hintG, 1.00f, 0.85f); DrawAnnulusM(cx, cz, my, 0.413f, 0.437f, hintR, hintG, 1.00f, 1.0f); } // the hint's core treatment (D5): the same edge ring as selection, in the cool family - the pair's rings both carry a core now // stronger, more saturated cool - a weaker tint measured Δcool 5.0 in Rich Midnight under the scene grade; the Rich family was deepened again in round 4 and reads +63.0 there in the round-4 matrix
        else if (laneI[sq] == L_HOVER) DrawAnnulusM(cx, cz, my, 0.40f, 0.45f, hovR, hovG, 1.00f, 0.75f); // brighter, near-neutral white - Δlum must clear +8 in every scene while Δwarmth stays < +15. The warmth difference is background-driven (marker minus a cool Midnight board), so even a neutral ivory reads warm there: a warm ivory (1.0,0.95,0.85) at 0.35 measured Δlum 3.9-9.9 with Midnight Rich warmth already 13.6; the same tint at 0.60 cleared Δlum but pushed Midnight Rich warmth to 17.2; this near-neutral tint at 0.60 put warmth at -18.6..+8.7 everywhere but left scene-2 Rich Δlum at 7.0, so the alpha rises to 0.75 - both bounds then hold with margin
        else if (laneI[sq] == -1) { DrawAnnulusM(cx, cz, my, 0.40f, 0.45f, hintR, hintG, 1.00f, 0.80f); DrawAnnulusM(cx, cz, my, 0.413f, 0.437f, hintR, hintG, 1.00f, 1.0f); } // hint-to, dropped a lane (same hint family colour, same core ring)
    }
    for (int sq = 0; sq < 64; sq++) {
        if (laneO[sq] == O_NONE) continue;
        float cx = sq % 8 - 4 + 0.5f, cz = sq / 8 - 4 + 0.5f;
        if (laneO[sq] == O_CHECK) { DrawAnnulusM(cx, cz, my, 0.45f, 0.50f, chkR, chkG, chkB, 0.95f); DrawAnnulusM(cx, cz, my, 0.463f, 0.487f, chkR, chkG, chkB, 1.0f); } // solid band at the peak - the visible core of the check ring (its centre is under the king)
        else if (laneO[sq] == O_CAPTURE) { DrawAnnulusM(cx, cz, my, 0.45f, 0.50f, 0.92f, 0.10f, 0.05f, 0.85f); DrawAnnulusM(cx, cz, my, 0.463f, 0.487f, 0.92f, 0.10f, 0.05f, 1.0f); } // solid band at the peak, same treatment as check
        else if (laneO[sq] == O_HINTTO) { DrawAnnulusM(cx, cz, my, 0.45f, 0.50f, hintR, hintG, 1.00f, 0.80f); DrawAnnulusM(cx, cz, my, 0.463f, 0.487f, hintR, hintG, 1.00f, 1.0f); } // solid band at the peak - the hint's core. Both hint rings carry a full-strength core like every other marker (D5: a suggestion never reads as fainter than a move); only the surrounding GLOW is softer than a move's - the cores are equals, the feathers are not
    }

    double tE1 = PassNowUs();
    FlushMarkerBatch(); // one draw call for every surviving primitive, in plan order
    gDrawUsTotal += PassNowUs() - tE1;
    glColor4fv(curCol); // current colour restored (see the save at state setup)
    glDepthMask(depthMaskWas); //the incoming mask, not a hard-coded GL_TRUE
    glDepthFunc((GLenum)depthFuncWas);
    glPolygonOffset(polyFactorWas, polyUnitsWas);
    if (!wasPolyOff) glDisable(GL_POLYGON_OFFSET_FILL);
    glBlendFunc((GLenum)blendSrc, (GLenum)blendDst); //the incoming blend factors
    if (!wasBlend) glDisable(GL_BLEND);
    if (wasCull) glEnable(GL_CULL_FACE);
    if (wasFog) glEnable(GL_FOG);
    if (!wasDepth) glDisable(GL_DEPTH_TEST);
    if (wasTex) glEnable(GL_TEXTURE_2D);
    if (wasLight) glEnable(GL_LIGHTING);
    glMatrixMode(GL_MODELVIEW); glPopMatrix();
    glMatrixMode(GL_PROJECTION); glPopMatrix();
    if (vpChanged) glViewport(vpNow[0], vpNow[1], vpNow[2], vpNow[3]);
    glMatrixMode((GLenum)matrixMode);

    double t1 = PassNowUs();
    gMarkerUsTotal += t1 - t0;
    gEmitUsTotal += t1 - tH;
    gMarkerUsFrames++;
}

void DrawBoard() {
    bool grain = (grainTex != 0); // the grain is the board's albedo, not a quality economy - gating it off below Medium left the tiles at flat white, harness-measured at +43% luminance on empty squares (Low vs Medium), which is the washed-out shining Low the owner reported. The shadow system was measured innocent (a shadows-off pair showed the identical gap). Low's economies are the map size, MSAA, the model tier and the shadow filtering - not the board's surface.
    if (grain) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, grainTex); }
    else RichBindWhite();
    if (settings.quality == 2) { // lacquered tiles catch the light
        float spec[4] = {0.35f, 0.35f, 0.35f, 1.0f};
        glMaterialfv(GL_FRONT, GL_SPECULAR, spec);
        glMaterialf(GL_FRONT, GL_SHININESS, 42.0f);
    }
    glNormal3f(0.0f, 1.0f, 0.0f);
    for (int row = 0; row < 8; row++) {
        for (int col = 0; col < 8; col++) {
            bool lightSq = ((row + col) % 2 == 0);
            if (lightSq) { const Theme& th = THEMES[themeIndex]; glColor3f(th.light[0], th.light[1], th.light[2]); }
            else { const Theme& th = THEMES[themeIndex]; glColor3f(th.dark[0], th.dark[1], th.dark[2]); }
            float x = col - 4.0f;
            float z = row - 4.0f;
            if (settings.quality == 2) { // an inlaid tile, not a flat plane
                glPushMatrix();
                    glTranslatef(x + 0.5f, -0.013f, z + 0.5f);
                    glScalef(0.97f, 0.05f, 0.97f);
                    if (RichActive() && !RoughFlatDiag()) TexturedCube(); else glutSolidCube(1.0); // UVs for the Rich material maps at High - Classic and the ROUGH_FLAT diagnostic keep the original cube
                glPopMatrix();
            } else {
                glBegin(GL_QUADS);
                    glTexCoord2f(0, 0); glVertex3f(x,     0, z);
                    glTexCoord2f(1, 0); glVertex3f(x + 1, 0, z);
                    glTexCoord2f(1, 1); glVertex3f(x + 1, 0, z + 1);
                    glTexCoord2f(0, 1); glVertex3f(x,     0, z + 1);
                glEnd();
            }
        }
    }
    if (grain) glDisable(GL_TEXTURE_2D);
    if (settings.quality == 2) {
        float spec0[4] = {0, 0, 0, 1};
        glMaterialfv(GL_FRONT, GL_SPECULAR, spec0);
        glMaterialf(GL_FRONT, GL_SHININESS, 0.0f);
    }
// the flat in-world marker overlays that used to live here are gone -
// every marker is now drawn by the world-space pass
// (DrawMarkersPass, below) inside OnDisplay's world render, cut
// per-pixel by the depth buffer. The visibility predicates moved
// there unchanged.
}

void DrawCapturedTrays() {
    // Batch 2B (D1): set-up-aware baselines/capacity from the one
    // shared tray computation - extra queens/rooks are held, no
    // phantom captures from a set-up position
    int missW[7], missB[7], totalW = 0, totalB = 0;
    TrayMissingCounts(true, missW, missB, totalW, totalB);
    int idx = 0;
    for (int t = QUEEN; t >= PAWN; t--) {
        for (int k = 0; k < missB[t]; k++) {
            float z = (idx - (totalB - 1) / 2.0f) * 0.52f;
            DrawPieceWorld(-t, 4.85f, z, 0.6f, 0.0f);
            idx++;
        }
    }
    idx = 0;
    for (int t = QUEEN; t >= PAWN; t--) {
        for (int k = 0; k < missW[t]; k++) {
            float z = (idx - (totalW - 1) / 2.0f) * 0.52f;
            DrawPieceWorld(t, -4.85f, z, 0.6f, 0.0f);
            idx++;
        }
    }
}

// coordinates are PRINTED on the rails: stroke glyphs
// lying flat on the wood, one set per player, each reading
// correctly from its own side - not billboard text floating
// above the surface the way bitmap characters did.
void CoordGlyph(char ch, float cx, float cz, bool forBlack, float ox, float oy) {
    float scale = 0.21f / 119.05f;
    float w = glutStrokeWidth(GLUT_STROKE_ROMAN, ch) * scale;
    glPushMatrix();
        glTranslatef(cx, -0.006f, cz);
        if (forBlack) glRotatef(180.0f, 0, 1, 0);
        glRotatef(-90.0f, 1, 0, 0);
        glTranslatef(-w / 2 + ox, -0.105f + oy, 0);
        glScalef(scale, scale, scale);
        glutStrokeCharacter(GLUT_STROKE_ROMAN, ch);
    glPopMatrix();
}

void DrawCoordinates() {
    glDisable(GL_LIGHTING);
    const Theme& th = THEMES[themeIndex];
// the glyph colours are display values. When the HDR post target is
// bound this draw lands inside the world image, so the colours are
// written linear (pow 2.2) and the composite's gamma restores them;
// on the direct path nothing changes.
    float und[3] = {0.08f, 0.05f, 0.03f};
    float top[3] = {th.coord[0], th.coord[1], th.coord[2]};
    if (PostTargetActive()) {
        for (int i = 0; i < 3; i++) { und[i] = powf(und[i], 2.2f); top[i] = powf(top[i], 2.2f); }
    }
    glLineWidth(1.6f);
    // two passes: a dark underlay offset a hair down-right (in each
    // reader's own frame) carves the edge, the theme colour prints on top
    for (int pass = 0; pass < 2; pass++) {
        if (pass == 0) glColor3f(und[0], und[1], und[2]);
        else glColor3f(top[0], top[1], top[2]);
        float ox = (pass == 0) ? 0.012f : 0.0f;
        float oy = (pass == 0) ? -0.012f : 0.0f;
        for (int c = 0; c < 8; c++) {
            CoordGlyph('a' + c, c - 4 + 0.5f, 4.3f, false, ox, oy);
            CoordGlyph('a' + c, c - 4 + 0.5f, -4.3f, true, ox, oy);
        }
        for (int r = 0; r < 8; r++) {
            CoordGlyph('8' - r, -4.68f, r - 4 + 0.5f, false, ox, oy);
            CoordGlyph('8' - r, 4.68f, r - 4 + 0.5f, true, ox, oy);
        }
    }
    glLineWidth(1.0f);
    glEnable(GL_LIGHTING);
}

// -------------------- moving light --------------------
// The scene's light is alive: the Garden's sun arcs across the sky
// (a full arc in 180 s, warming as it gets low, sky and fog tint
// with it), Midnight's moon circles slowly (240 s), the Study's
// lamp sways gently. Lighting and shadow projection both read the
// SAME live position every frame, so they can never disagree.
float liveLightPos[3] = {5.0f, 10.0f, 5.0f};


void ComputeLiveScene(LiveScene& L) {
    const SceneDef& sc = SCENES[settings.scene];
    for (int i = 0; i < 3; i++) {
        L.lightPos[i] = sc.lightPos[i];
        L.lightCol[i] = sc.lightCol[i];
        L.amb[i] = sc.amb[i];
        L.bg[i] = sc.bg[i];
        L.fogCol[i] = sc.fogCol[i];
    }
    float t = SceneAnimSeconds(); //the scene-animation clock (frozen at phase 0 in benchmark mode)
    if (sc.kind == 1) { // The Study: a hanging lamp's gentle sway
        L.lightPos[0] += 0.45f * sinf(t * 0.34f); //the sway slowed ~2.6x (period 7s -> ~18s) - at game speed the moving shadows read as a distraction; the swing itself stays
        L.lightPos[2] += 0.30f * sinf(t * 0.34f + 1.3f);
    } else if (sc.kind == 2) { // The Garden: the sun stays fixed at the scene's angle. A moving sun made every projected shadow sweep and shimmer (hard stencil edges, no filtering); a fixed sun keeps the shadows rock steady.
    } else if (sc.kind == 3) { // Midnight: the moon's slow circle
        float a = t * 0.02618f; // 2pi / 240 s
        L.lightPos[0] = 9.0f * sinf(a);
        L.lightPos[1] = 9.5f;
        L.lightPos[2] = -6.0f * cosf(a);
    }
    liveLightPos[0] = L.lightPos[0];
    liveLightPos[1] = L.lightPos[1];
    liveLightPos[2] = L.lightPos[2];
}

// -------------------- projected shadows --------------------
// Shadows = High: every piece's real silhouette is projected from
// the scene's light onto the board plane into the stencil buffer,
// then the marked area is darkened exactly once - true shapes that
// lean away from the light and stretch as a piece hops, with no
// double-dark overlaps. Low keeps the classic blob shadows.
void BuildShadowMatrix(float m[16], float lx, float ly, float lz) {
    float L[4] = {lx, ly, lz, 1.0f};       // positional light
    float P[4] = {0.0f, 1.0f, 0.0f, 0.0f}; // plane y = 0
    float dot = ly;                        // P . L
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            m[j * 4 + i] = (i == j ? dot : 0.0f) - L[i] * P[j];
}

// the same projection onto an arbitrary horizontal plane (the
// furniture shadows land on the Study floor, y = planeY)
void BuildShadowMatrixY(float m[16], float lx, float ly, float lz, float planeY) {
    float L[4] = {lx, ly, lz, 1.0f};
    float P[4] = {0.0f, 1.0f, 0.0f, -planeY};
    float dot = ly - planeY;               // P . L
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            m[j * 4 + i] = (i == j ? dot : 0.0f) - L[i] * P[j];
}

void CastOneShadow(const float m[16], int code, float wx, float wz, float scale, float yOff) {
    glPushMatrix();
        glMultMatrixf(m);
        glTranslatef(wx, 0, wz);
        glTranslatef(0, yOff, 0);
        glScalef(scale, scale, scale);
// lean caster: a shadow needs only the silhouette -
// use the low-poly list when it exists (~13x cheaper than the
// full-detail one) and skip material/texture state entirely
        int t = abs(code);
        GLuint lst = pieceListsLo[t] != 0 ? pieceListsLo[t] : ActivePieceList(t);
        if (lst != 0) {
            glRotatef(MODEL_ROT[t] + (code > 0 ? 180.0f : 0.0f), 0, 1, 0);
            glCallList(lst);
        } else {
            DrawShapeOnly(code); // lathe fallback has no list to call
        }
    glPopMatrix();
}

//the capture flight's pose - the eased position, scale
// and height of the captured piece between its square and its tray
// slot. One implementation shared by the visible pass and the stencil
// casters: the shadow now follows the same path as the piece itself,
// where the casters previously held the shadow at the capture square
// for part of the flight and then jumped it to the tray.
static void CapFlightPose(float& x, float& z, float& scale, float& y) {
    float ft = capFlight.t > 1.0f ? 1.0f : capFlight.t;
    float fe = ft < 0.18f ? 0.0f : (ft - 0.18f) / 0.82f;
    fe = fe * fe * (3.0f - 2.0f * fe);
    y = sinf(fe * 3.14159f) * 0.85f;
    scale = 1.0f - 0.4f * fe;
    x = capFlight.sx + (capFlight.tx - capFlight.sx) * fe;
    z = capFlight.sz + (capFlight.tz - capFlight.sz) * fe;
}

void DrawShadowCasters(const float m[16], bool includeTrays) {
    for (int sq = 0; sq < 64; sq++) {
        if (state.b[sq] == 0) continue;
        if (anim.active && sq == anim.to) continue;
        if (anim.active && anim.castle && sq == anim.rookTo) continue;
        CastOneShadow(m, state.b[sq], sq % 8 - 4 + 0.5f, sq / 8 - 4 + 0.5f, 1.0f, 0.0f);
    }
    if (anim.active) {
        float t = anim.t > 1.0f ? 1.0f : anim.t;
        float e = t * t * (3.0f - 2.0f * t);
        float fx = anim.from % 8 - 4 + 0.5f, fz = anim.from / 8 - 4 + 0.5f;
        float tx = anim.to % 8 - 4 + 0.5f, tz = anim.to / 8 - 4 + 0.5f;
        float y = sin(3.14159f * t) * anim.hop;
        CastOneShadow(m, anim.code, fx + (tx - fx) * e, fz + (tz - fz) * e, 1.0f, y);
        if (anim.castle) {
            float rfx = anim.rookFrom % 8 - 4 + 0.5f, rz = anim.rookFrom / 8 - 4 + 0.5f;
            float rtx = anim.rookTo % 8 - 4 + 0.5f;
            CastOneShadow(m, anim.rookCode, rfx + (rtx - rfx) * e, rz, 1.0f, sin(3.14159f * t) * 0.15f);
        }
    }
    if (capFlight.active) {   //the captured piece's shadow rides the flight, at the shared pose
        float px, pz, ps, py;
        CapFlightPose(px, pz, ps, py);
        CastOneShadow(m, capFlight.code, px, pz, ps, py);
    }
    if (includeTrays) {   // captured trays - same layout as DrawCapturedTrays
        // Batch 2B (D1): the shared set-up-aware tray computation;
        // the flying piece leaves the tray (and its shadow) for
        // the whole flight, as DrawCapturedTrays does
        int missW[7], missB[7], totalW = 0, totalB = 0;
        TrayMissingCounts(true, missW, missB, totalW, totalB);
        int idx = 0;
        for (int t = QUEEN; t >= PAWN; t--)
            for (int k = 0; k < missB[t]; k++) {
                CastOneShadow(m, -t, 4.85f, (idx - (totalB - 1) / 2.0f) * 0.52f, 0.6f, 0.0f);
                idx++;
            }
        idx = 0;
        for (int t = QUEEN; t >= PAWN; t--)
            for (int k = 0; k < missW[t]; k++) {
                CastOneShadow(m, t, -4.85f, (idx - (totalW - 1) / 2.0f) * 0.52f, 0.6f, 0.0f);
                idx++;
            }
    }
}

// THE piece-placement sequence - the static pieces, the moving
// piece, the castling rook, the capture flight and the captured
// trays, exactly as they appear on screen. It exists exactly once:
// OnDisplay calls it to draw the pieces, and the Rich shadow-map
// casters call it to draw them into the map. The shared-transform
// requirement is structural, not a convention - a future change to
// easing, hop or flight height cannot update one pass and forget
// the other.
// v1.99.0 (Contrast Brief v4 section 6): the piece rim - a light, not an
// outline. One world position for both renderers: behind-and-above the
// board relative to the camera's home side, so turned surfaces catch a
// back light exactly at their edges. Classic: GL_LIGHT2, specular-only
// (diffuse and ambient zero), exploiting the pieces' existing specular
// materials; it is enabled ONLY around the visible piece draw below and
// disabled immediately afterwards, and OnDisplay zeroes its terms at
// every frame's light setup (the A5 state audit: no other code in the
// tree names LIGHT2). Rich: the uRim shader term, armed by the same
// window through RichRimBegin/RichRimEnd. The shadow casters call
// DrawVisiblePieceSet too and are never inside the window, so no shadow
// pass ever sees the rim.
const float PIECE_RIM_POS[4] = {0.0f, 6.5f, -7.5f, 1.0f};
// (9 Dec 2026, Garden brightness fix): the Classic side of the piece
// gain - the same per-scene exposure as Rich's uPieceGain, expressed
// in fixed function inside this window: LIGHT0's diffuse, ambient
// and specular and the rim's specular are scaled, then restored at
// the window's end (the cached terms below are the state audit's
// restore). Classic has no IBL stacking, so its Garden reads less
// hot than Rich's - whites 0.440 against the 0.420 Study line,
// blacks 0.032 against 0.028 - and its Garden factor is the gentler
// 0.90 to Rich's 0.65, landing both renderers on the same measured
// outcome. Rich never takes this branch (its shader gain is armed
// by RichRimBegin), so the two paths cannot stack.
// Coverage audit (ChatGPT's review ask, verified in source the same
// day): LIGHT0's specular is never set anywhere in the tree, so it
// holds the GL default (1,1,1,1) and DOES reach the pieces through
// SetPieceMaterial's specular - it is scaled here like the other
// LIGHT0 terms. Material emission is never set (default black).
// LIGHT1 is disabled and zeroed every frame in OnDisplay and is
// enabled only by the Study's floor lamp, 30 units from the board -
// nothing in the Garden. The one unscaled term is the light-model
// ambient: glLightModel is never called, so the GL default 0.2 x
// the piece colour lifts every Classic surface in EVERY scene
// equally - a scene-independent floor that is part of Classic's
// base look (it is why Classic blacks sit at ~0.031 where Rich
// reaches 0.028), not part of the Garden's excess, and scaling it
// only here would make the Garden's blacks darker than the same
// pieces elsewhere. Deliberately untouched.
static const float CLASSIC_PIECE_GAIN_BY_SCENE[] = {1.0f, 1.0f, 0.90f, 1.0f};
static_assert((int)(sizeof(CLASSIC_PIECE_GAIN_BY_SCENE) / sizeof(CLASSIC_PIECE_GAIN_BY_SCENE[0])) == SCENE_COUNT, "one Classic piece gain per scene");
static float gPieceGainL0[12];
static bool gPieceGainArmed = false;
void PieceRimBegin() {
    float gain = 1.0f;
    if (!RichActive()) { int sc = settings.scene < 0 ? 0 : (settings.scene > SCENE_COUNT - 1 ? SCENE_COUNT - 1 : settings.scene); gain = CLASSIC_PIECE_GAIN_BY_SCENE[sc]; }
    glLightfv(GL_LIGHT2, GL_POSITION, PIECE_RIM_POS);
    { float spec[4] = {0.8f * gain, 0.77f * gain, 0.72f * gain, 1.0f}; glLightfv(GL_LIGHT2, GL_SPECULAR, spec); } // warm white
    { float z[4] = {0.0f, 0.0f, 0.0f, 1.0f}; glLightfv(GL_LIGHT2, GL_DIFFUSE, z); glLightfv(GL_LIGHT2, GL_AMBIENT, z); }
    glEnable(GL_LIGHT2);
    if (gain != 1.0f) {
        glGetLightfv(GL_LIGHT0, GL_DIFFUSE, gPieceGainL0);
        glGetLightfv(GL_LIGHT0, GL_AMBIENT, gPieceGainL0 + 4);
        glGetLightfv(GL_LIGHT0, GL_SPECULAR, gPieceGainL0 + 8);
        float d[4], a[4], s[4];
        for (int i = 0; i < 4; i++) { d[i] = gPieceGainL0[i] * gain; a[i] = gPieceGainL0[4 + i] * gain; s[i] = gPieceGainL0[8 + i] * gain; }
        glLightfv(GL_LIGHT0, GL_DIFFUSE, d);
        glLightfv(GL_LIGHT0, GL_AMBIENT, a);
        glLightfv(GL_LIGHT0, GL_SPECULAR, s);
        gPieceGainArmed = true;
    }
    RichRimBegin();
}
void PieceRimEnd() {
    if (gPieceGainArmed) {
        glLightfv(GL_LIGHT0, GL_DIFFUSE, gPieceGainL0);
        glLightfv(GL_LIGHT0, GL_AMBIENT, gPieceGainL0 + 4);
        glLightfv(GL_LIGHT0, GL_SPECULAR, gPieceGainL0 + 8);
        gPieceGainArmed = false;
    }
    glDisable(GL_LIGHT2);
    RichRimEnd();
}

void DrawVisiblePieceSet() {
for (int sq = 0; sq < 64; sq++) {
    if (state.b[sq] == 0) continue;
    if (anim.active && sq == anim.to) continue;
    if (anim.active && anim.castle && sq == anim.rookTo) continue;
    DrawPieceAt(state.b[sq], sq / 8, sq % 8);
}
if (anim.active) {
    float t = anim.t > 1.0f ? 1.0f : anim.t;
    float e = t * t * (3.0f - 2.0f * t);
    float fx = anim.from % 8 - 4 + 0.5f, fz = anim.from / 8 - 4 + 0.5f;
    float tx = anim.to % 8 - 4 + 0.5f, tz = anim.to / 8 - 4 + 0.5f;
    float y = sin(3.14159f * t) * anim.hop;
    DrawPieceWorld(anim.code, fx + (tx - fx) * e, fz + (tz - fz) * e, 1.0f, y);
    if (anim.castle) {
        float rfx = anim.rookFrom % 8 - 4 + 0.5f, rz = anim.rookFrom / 8 - 4 + 0.5f;
        float rtx = anim.rookTo % 8 - 4 + 0.5f;
        DrawPieceWorld(anim.rookCode, rfx + (rtx - rfx) * e, rz, 1.0f, sin(3.14159f * t) * 0.15f);
    }
}

if (capFlight.active) {
    float px, pz, ps, py;
    CapFlightPose(px, pz, ps, py); //shared with the stencil casters
    DrawPieceWorld(capFlight.code, px, pz, ps, py);
}

DrawCapturedTrays();
}

void DrawProjectedShadows() {
    float m[16];
    BuildShadowMatrix(m, liveLightPos[0], liveLightPos[1], liveLightPos[2]);

    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_STENCIL_BUFFER_BIT);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glDisable(GL_DEPTH_TEST); // the stencil only needs the 2D footprint - depth would punch holes in it
    glDisable(GL_LIGHTING);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 1, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    DrawShadowCasters(m, true);

    bool soft = (settings.quality == 2);
    if (soft) { // a second, jittered projection feathers the edge (marked 2)
        float lx = liveLightPos[0], ly = liveLightPos[1], lz = liveLightPos[2];
        float gl2 = sqrtf(lx * lx + lz * lz);
        if (gl2 < 0.001f) gl2 = 1.0f;
        float m2[16];
        BuildShadowMatrix(m2, lx - lz / gl2 * 0.6f, ly, lz + lx / gl2 * 0.6f);
        glStencilFunc(GL_NOTEQUAL, 1, 0xff);
        glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
        DrawShadowCasters(m2, false);
    }

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_DEPTH_TEST); // the darkening must respect what stands in front of the board - with depth off it bled through the temple columns (and any furniture) as piece-shaped marks
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    float shY = (settings.quality == 2) ? 0.016f : 0.004f; // ride on top of the bevelled tiles
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glStencilFunc(GL_EQUAL, 1, 0xff);
    ShaderFlat();
    glColor4f(0.0f, 0.0f, 0.0f, 0.34f);
    glBegin(GL_QUADS);
        glNormal3f(0, 1, 0);
        glVertex3f(-5.3f, shY, -4.6f); glVertex3f(-5.3f, shY, 4.6f);
        glVertex3f(5.3f, shY, 4.6f); glVertex3f(5.3f, shY, -4.6f);
    glEnd();
    if (soft) {
        glStencilFunc(GL_EQUAL, 2, 0xff);
        glColor4f(0.0f, 0.0f, 0.0f, 0.17f);
        glBegin(GL_QUADS);
            glNormal3f(0, 1, 0);
            glVertex3f(-5.3f, shY, -4.6f); glVertex3f(-5.3f, shY, 4.6f);
            glVertex3f(5.3f, shY, 4.6f); glVertex3f(5.3f, shY, -4.6f);
        glEnd();
    }
    ShaderLit();
    glPopAttrib();
}

