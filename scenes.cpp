// Staunton - scenes.cpp
#include "Staunton.h"

// -------------------- room models --------------------
// Each usemtl group becomes a display list. Its .mtl may name
// diffuse, normal and ARM maps; Kd supplies the base colour
// for mapless groups. The piece loader stays single-material.

static bool ParseMtl(const string& path, map<string, RoomGroup>& mats) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return false; }
    vector<char> buf((size_t)sz + 1);
    if (sz > 0 && fread(buf.data(), 1, (size_t)sz, f) != (size_t)sz) { fclose(f); return false; }
    fclose(f); buf[(size_t)sz] = '\0';
    string cur;
    const char* p = buf.data(); const char* end = p + sz;
    while (p < end) {
        const char* nl = p; while (nl < end && *nl != '\n') nl++;
        string line(p, nl);
        if (line.rfind("newmtl ", 0) == 0) {
            cur = line.substr(7);
            while (!cur.empty() && (cur.back() == '\r' || cur.back() == ' ')) cur.pop_back();
            RoomGroup g; g.list = 0; g.tex = 0; g.texNor = 0; g.texArm = 0; g.kd[0] = g.kd[1] = g.kd[2] = 1.0f;
            mats[cur] = g;
        } else if (!cur.empty() && line.rfind("map_Kd ", 0) == 0) {
            string tp = line.substr(7);
            while (!tp.empty() && (tp.back() == '\r' || tp.back() == ' ')) tp.pop_back();
            mats[cur].tex = LoadBmpTexture(tp.c_str(), TEX_COLOUR); // the semantic is explicit - one loader serves all three map kinds
        } else if (!cur.empty() && line.rfind("map_nor ", 0) == 0) {
            string tp = line.substr(8);
            while (!tp.empty() && (tp.back() == '\r' || tp.back() == ' ')) tp.pop_back();
            mats[cur].texNor = LoadBmpTexture(tp.c_str(), TEX_NORMAL); // vectors, never gamma-averaged
        } else if (!cur.empty() && line.rfind("map_arm ", 0) == 0) {
            string tp = line.substr(8);
            while (!tp.empty() && (tp.back() == '\r' || tp.back() == ' ')) tp.pop_back();
            mats[cur].texArm = LoadBmpTexture(tp.c_str(), TEX_DATA); // raw channel data
        } else if (!cur.empty() && line.rfind("Kd ", 0) == 0) {
            float r = 1, g = 1, b = 1;
            if (sscanf(line.c_str(), "Kd %f %f %f", &r, &g, &b) == 3) {
                mats[cur].kd[0] = r; mats[cur].kd[1] = g; mats[cur].kd[2] = b;
            }
        }
        p = (nl < end) ? nl + 1 : end;
    }
    return true;
}

static bool LoadRoomModel(const char* objPath, RoomModel& out) {
    out.ok = false;
    FILE* f = fopen(objPath, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0) { fclose(f); return false; }
    vector<char> buf((size_t)sz + 1);
    if (sz > 0 && fread(buf.data(), 1, (size_t)sz, f) != (size_t)sz) { fclose(f); return false; }
    fclose(f); buf[(size_t)sz] = '\0';
    string mtlPath(objPath);
    if (mtlPath.size() > 4) mtlPath.replace(mtlPath.size() - 4, 4, ".mtl");
    map<string, RoomGroup> mats;
    ParseMtl(mtlPath, mats);
    vector<array<float, 3> > vs, ns;
    vector<array<float, 2> > ts;
    struct Idx { int v, t, n; };
    map<string, vector<array<Idx, 3> > > groupTris;
    string curMat;
    vs.reserve(60000); ns.reserve(60000);
    const char* p = buf.data(); const char* end = p + sz;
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
        } else if (p[0] == 'u' && p + 6 < end && strncmp(p, "usemtl ", 7) == 0) {
            p += 7;
            const char* s = p;
            while (p < end && *p != '\n' && *p != '\r' && *p != ' ') p++;
            curMat = string(s, p);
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
                groupTris[curMat].push_back(tri);
            }
        }
        while (p < end && *p != '\n') p++;
        if (p < end) p++;
    }
    if (vs.empty() || groupTris.empty()) return false;
    float maxY = -1e9f, minY = 1e9f;
    float minX = 1e9f, maxX = -1e9f, minZ = 1e9f, maxZ = -1e9f;
    for (size_t i = 0; i < vs.size(); i++) {
        if (vs[i][1] > maxY) maxY = vs[i][1];
        if (vs[i][1] < minY) minY = vs[i][1];
        if (vs[i][0] < minX) minX = vs[i][0];
        if (vs[i][0] > maxX) maxX = vs[i][0];
        if (vs[i][2] < minZ) minZ = vs[i][2];
        if (vs[i][2] > maxZ) maxZ = vs[i][2];
    }
    out.h = maxY - minY;
    out.minY = minY;
    out.cx = (minX + maxX) * 0.5f;
    out.cz = (minZ + maxZ) * 0.5f;
    out.bc[0] = (minX + maxX) * 0.5f; // the local bounding sphere, from the same extents - it follows the asset if the asset is ever replaced
    out.bc[1] = (minY + maxY) * 0.5f;
    out.bc[2] = (minZ + maxZ) * 0.5f;
    { float dx = maxX - minX, dy = maxY - minY, dz = maxZ - minZ;
      out.br = 0.5f * sqrtf(dx * dx + dy * dy + dz * dz); }
    for (map<string, vector<array<Idx, 3> > >::iterator it = groupTris.begin(); it != groupTris.end(); ++it) {
        RoomGroup g; g.list = 0; g.tex = 0; g.texNor = 0; g.texArm = 0; g.kd[0] = g.kd[1] = g.kd[2] = 1.0f;
        map<string, RoomGroup>::iterator mi = mats.find(it->first);
        if (mi != mats.end()) g = mi->second;
        GLuint list = glGenLists(1);
        glNewList(list, GL_COMPILE);
        glBegin(GL_TRIANGLES);
        const vector<array<Idx, 3> >& tris = it->second;
        for (size_t i = 0; i < tris.size(); i++) {
            for (int k = 0; k < 3; k++) {
                const Idx& c = tris[i][k];
                if (c.v < 0 || c.v >= (int)vs.size()) continue;
                float px = vs[c.v][0], py = vs[c.v][1], pz = vs[c.v][2];
                float nx = 0, ny = 1, nz = 0;
                if (c.n >= 0 && c.n < (int)ns.size()) { nx = ns[c.n][0]; ny = ns[c.n][1]; nz = ns[c.n][2]; }
                float tu = 0, tv = 0;
                if (c.t >= 0 && c.t < (int)ts.size()) { tu = ts[c.t][0]; tv = ts[c.t][1]; }
                else { float uvMaxY = maxY > 0.001f ? maxY : 0.001f; tu = (atan2f(pz, px) / 6.28318f + 0.5f) * 3.0f; tv = (py / uvMaxY) * 1.5f; }
                glNormal3f(nx, ny, nz);
                glTexCoord2f(tu, tv);
                glVertex3f(px, py, pz);
            }
        }
        glEnd();
        glEndList();
        g.list = list;
        out.groups.push_back(g);
    }
    out.ok = !out.groups.empty();
    return out.ok;
}

RoomModel rmTable, rmArmchair, rmShelf, rmLamp, rmBooks, rmFrame, rmClock, rmSideTable, rmVase;
RoomModel rmChairMid, rmChairCn, rmChairMod, rmLampMod, rmShelf01; // judging candidates, not placed in any room
RoomModel rmKLounge, rmKChair, rmKShelf, rmKTable, rmKLamp; // Kenney stylised kit
RoomModel rmKBooks, rmKCeiling, rmKSideTable, rmKPlant, rmKSofa, rmKDesk, rmKDeskChair, rmKLaptop, rmKRadio, rmKTrash, rmKCoffee, rmKRug; // the rest of the stylised Study
RoomModel rmGTree, rmGTree2, rmGBush, rmGBushLg, rmGFlower, rmGFlower2, rmGFlower3, rmGGrass, rmGRock, rmGFence; // the Garden candidates (Kenney Nature Kit, CC0)
bool roomLoaded = false;

void LoadRoomModels() {
    if (roomLoaded) return;
    roomLoaded = true;
    LoadRoomModel("models-room/diningtable.obj", rmTable);
    LoadRoomModel("models-room/armchair.obj", rmArmchair);
    LoadRoomModel("models-room/bookshelf.obj", rmShelf);
    LoadRoomModel("models-room/lamp.obj", rmLamp);
    LoadRoomModel("models-room/books.obj", rmBooks);
    LoadRoomModel("models-room/frame.obj", rmFrame);
    LoadRoomModel("models-room/clock.obj", rmClock);
    LoadRoomModel("models-room/sidetable.obj", rmSideTable);
    LoadRoomModel("models-room/vase.obj", rmVase);
    LoadRoomModel("models-room/chairmid.obj", rmChairMid);
    LoadRoomModel("models-room/chaircn.obj", rmChairCn);
    LoadRoomModel("models-room/chairmod.obj", rmChairMod);
    LoadRoomModel("models-room/lampmod.obj", rmLampMod);
    LoadRoomModel("models-room/shelf01.obj", rmShelf01);
    LoadRoomModel("models-room/klounge.obj", rmKLounge);
    LoadRoomModel("models-room/kchair.obj", rmKChair);
    LoadRoomModel("models-room/kshelf.obj", rmKShelf);
    LoadRoomModel("models-room/ktable.obj", rmKTable);
    LoadRoomModel("models-room/klamp.obj", rmKLamp);
    LoadRoomModel("models-room/kbooks.obj", rmKBooks);
    LoadRoomModel("models-room/kceiling.obj", rmKCeiling);
    LoadRoomModel("models-room/ksidetable.obj", rmKSideTable);
    LoadRoomModel("models-room/kplant.obj", rmKPlant);
    LoadRoomModel("models-room/ksofa.obj", rmKSofa);
    LoadRoomModel("models-room/kdesk.obj", rmKDesk);
    LoadRoomModel("models-room/kdeskchair.obj", rmKDeskChair);
    LoadRoomModel("models-room/klaptop.obj", rmKLaptop);
    LoadRoomModel("models-room/kradio.obj", rmKRadio);
    LoadRoomModel("models-room/ktrash.obj", rmKTrash);
    LoadRoomModel("models-room/kcoffee.obj", rmKCoffee);
    LoadRoomModel("models-room/krug.obj", rmKRug);
    LoadRoomModel("models-room/gtree.obj", rmGTree);
    LoadRoomModel("models-room/gtree2.obj", rmGTree2);
    LoadRoomModel("models-room/gbush.obj", rmGBush);
    LoadRoomModel("models-room/gbushlg.obj", rmGBushLg);
    LoadRoomModel("models-room/gflower.obj", rmGFlower);
    LoadRoomModel("models-room/gflower2.obj", rmGFlower2);
    LoadRoomModel("models-room/gflower3.obj", rmGFlower3);
    LoadRoomModel("models-room/ggrass.obj", rmGGrass);
    LoadRoomModel("models-room/grock.obj", rmGRock);
    LoadRoomModel("models-room/gfence.obj", rmGFence);
}

// when set, DrawRoomModel renders silhouettes only (display lists,
// no material state) - the furniture shadow pass
bool g_roomShadowPass = false;
float g_roomTint[3] = {1.0f, 1.0f, 1.0f}; // multiplied into room-model colours; a scene may grade its dressing (Midnight's night grade)

// draws a room model with its per-material textures; the caller sets
// the transform (translate/rotate/scale) before calling
void DrawRoomModel(const RoomModel& m) {
    if (!m.ok) return;
    if (g_roomShadowPass) {
        for (size_t i = 0; i < m.groups.size(); i++) glCallList(m.groups[i].list);
        return;
    }
    bool rich = RichActive();
    for (size_t i = 0; i < m.groups.size(); i++) {
        const RoomGroup& g = m.groups[i];
        if (rich) {
            // a group with no maps of its own is a flat-colour
            // material - matte surface terms; a real normal map is
            // the only thing that may perturb the normal
            RichSetSurface(1.0f, g.texNor != 0 ? 1.0f : 0.0f, 1.30f); // every room model is kit now - matte, always
            // unit 0 diffuse (white when the group has none), unit 1
            // normal map, unit 2 ARM - defaults stand in for any map
            // the material does not ship
            pActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, g.texNor != 0 ? g.texNor : richFlatNorTex);
            pActiveTexture(GL_TEXTURE2);
            glBindTexture(GL_TEXTURE_2D, g.texArm != 0 ? g.texArm : richDefArmTex);
            pActiveTexture(GL_TEXTURE0);
            if (g.tex != 0) {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, g.tex);
                glColor3f(g_roomTint[0], g_roomTint[1], g_roomTint[2]);
            } else {
                glBindTexture(GL_TEXTURE_2D, richWhiteTex);
                glColor3f(g.kd[0] * g_roomTint[0], g.kd[1] * g_roomTint[1], g.kd[2] * g_roomTint[2]);
            }
            glCallList(g.list);
            continue;
        }
        if (g.tex != 0) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, g.tex);
            glColor3f(g_roomTint[0], g_roomTint[1], g_roomTint[2]);
        } else {
            glDisable(GL_TEXTURE_2D);
            glColor3f(g.kd[0] * g_roomTint[0], g.kd[1] * g_roomTint[1], g.kd[2] * g_roomTint[2]);
        }
        glCallList(g.list);
    }
    if (rich) {
        RichSetSurface(1.0f, 0.0f, 1.30f); RichSetMaterial(-1.0f, 0.0f); // back to the matte default; the board opts into lacquer itself
        pActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, richFlatNorTex);
        pActiveTexture(GL_TEXTURE2); glBindTexture(GL_TEXTURE_2D, richDefArmTex);
        pActiveTexture(GL_TEXTURE0);
        RichBindWhite();
    }
    glDisable(GL_TEXTURE_2D);
}

bool baseLoaded = false, hiLoaded = false, loLoaded = false;

void LoadTierBase() {
    const char* paths[7] = {"", "models/pawn.obj", "models/knight.obj", "models/bishop.obj",
                            "models/rook.obj", "models/queen.obj", "models/king.obj"};
    for (int t = 1; t <= 6; t++) {
        GLuint list = glGenLists(1);
        if (LoadObjList(paths[t], list))
            pieceLists[t] = list;
        else if (list) glDeleteLists(list, 1);
    }
    baseLoaded = true;
}

void LoadTierHi() {
    const char* pathsHi[7] = {"", "models-hi/pawn.obj", "models-hi/knight.obj", "models-hi/bishop.obj",
                              "models-hi/rook.obj", "models-hi/queen.obj", "models-hi/king.obj"};
    for (int t = 1; t <= 6; t++) {
        GLuint list = glGenLists(1);
        if (LoadObjList(pathsHi[t], list))
            pieceListsHi[t] = list;
        else if (list) glDeleteLists(list, 1);
    }
    hiLoaded = true;
}

void LoadTierLo() {
    const char* pathsLo[7] = {"", "models-lo/pawn.obj", "models-lo/knight.obj", "models-lo/bishop.obj",
                              "models-lo/rook.obj", "models-lo/queen.obj", "models-lo/king.obj"};
    for (int t = 1; t <= 6; t++) {
        GLuint list = glGenLists(1);
        if (LoadObjList(pathsLo[t], list))
            pieceListsLo[t] = list;
        else if (list) glDeleteLists(list, 1);
    }
    loLoaded = true;
}

// only load the tiers the current settings can actually use;
// EnsureTiersForSettings tops up on demand when the player raises
// quality or shadow detail mid-session.
void EnsureTiersForSettings() {
    if (settings.quality == 2 && !hiLoaded) LoadTierHi();
    if ((settings.quality >= 1 || settings.shadows == 2) && !loLoaded) LoadTierLo();
}

void LoadModels() {
    LoadTierBase();
    EnsureTiersForSettings();
}

GLuint ActivePieceList(int t) {
    static int forceFB = -1; // diagnostic: STAUNTON_FORCE_FALLBACK=1 makes every piece take the procedural path, so the fallback hull point sets are what the A/B gate exercises
    if (forceFB < 0) { const char* e = getenv("STAUNTON_FORCE_FALLBACK"); forceFB = (e && e[0] == '1') ? 1 : 0; }
    if (forceFB) return 0;
    if (settings.quality == 2 && pieceListsHi[t] != 0) return pieceListsHi[t];
    if (settings.quality == 1 && pieceListsLo[t] != 0) return pieceListsLo[t];
    return pieceLists[t];
}

bool UsingNewSet(int t) {
    GLuint a = ActivePieceList(t);
    return a != 0 && (a == pieceListsHi[t] || a == pieceListsLo[t]);
}

void DrawShapeOnly(int code) {
    SetPieceMaterial(code);
    int t = abs(code);
    GLuint lst = ActivePieceList(t);
    if (settings.quality >= 1 && lst != 0) {
        glEnable(GL_TEXTURE_2D);
        // Texture chapter: the map must match the ACTIVE LIST's tier -
        // hi and lo models carry different UV layouts (24 maps, not 12).
        GLuint realTex = 0;
        if (lst == pieceListsHi[t]) realTex = code > 0 ? pieceTexLight[0][t] : pieceTexDark[0][t];
        else if (lst == pieceListsLo[t]) realTex = code > 0 ? pieceTexLight[1][t] : pieceTexDark[1][t];
        // Option A: the Classic look binds its own presentation of
        // the finish (it samples maps raw; the canonical maps are
        // calibrated for Rich's linearising path). A slot without a
        // derivative keeps the canonical map.
        if (!settings.rich && realTex != 0) {
            int tier = (lst == pieceListsHi[t]) ? 0 : 1;
            GLuint classicTex = code > 0 ? pieceTexLightClassic[tier][t] : pieceTexDarkClassic[tier][t];
            if (classicTex != 0) realTex = classicTex;
        }
        if (UsingNewSet(t) && realTex != 0) {
            glBindTexture(GL_TEXTURE_2D, realTex); // the new set's own wood finish
            glColor3f(1.0f, 1.0f, 1.0f);
        } else {
            glBindTexture(GL_TEXTURE_2D, code > 0 ? woodLightTex : woodDarkTex);
            if (code > 0) glColor3f(1.20f, 1.17f, 1.11f); // v1.99.0 (Contrast Brief v4 section 5, as amended by measurement), v1.99.1 (C8 fix round): the procedural woods colour multipliers - white up from the candidate but trimmed back (1.45 -> 1.20) after the owner playthrough showed the whites glowing at play angles; black held dark
            else glColor3f(0.78f, 0.72f, 0.64f);
        }
    } else {
        RichBindWhite();
    }
    if (lst != 0) {
        // models are baked facing +Z (Black's direction); White turns around
        glRotatef(MODEL_ROT[t] + (code > 0 ? 180.0f : 0.0f), 0, 1, 0);
        glCallList(lst);
        if (settings.quality >= 1) glDisable(GL_TEXTURE_2D);
        return;
    }
    switch (t) {
        case PAWN:   PawnShape();           break;
        case ROOK:   RookShape();           break;
        case KNIGHT: KnightShape(code > 0); break;
        case BISHOP: BishopShape(code > 0); break;
        case QUEEN:  QueenShape();          break;
        case KING:   KingShape();           break;
    }
}

void DrawPieceWorld(int code, float wx, float wz, float scale, float yOff) {
    glPushMatrix();
        glTranslatef(wx, 0, wz);
        if (settings.shadows == 1) { // Low: the classic blob (High draws real shadows in OnDisplay)
            glDisable(GL_LIGHTING);
            glEnable(GL_BLEND);
            glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
            ShaderFlat();
            int st = abs(code);
            float sr = 0.36f;
            if (settings.quality == 2 && pieceListsHi[st] != 0) sr = MODEL_SHADOW_R_HI[st];
            else if (settings.quality == 1 && pieceListsLo[st] != 0) sr = MODEL_SHADOW_R_LO[st];
            else if (pieceLists[st] != 0) sr = MODEL_SHADOW_R[st];
            float soff = 0.33f * sr * scale;
            glPushMatrix();
                glTranslatef(-soff, 0.02f, -soff);
                glScalef(scale, 0.02f, scale);
                glColor4f(0.0f, 0.0f, 0.0f, 0.35f);
                glutSolidSphere(sr, 20, 12);
            glPopMatrix();
            ShaderLit();
            glDisable(GL_BLEND);
            glEnable(GL_LIGHTING);
        }
        glPushMatrix();
            glTranslatef(0, yOff, 0);
            glScalef(scale, scale, scale);
            DrawShapeOnly(code);
        glPopMatrix();
    glPopMatrix();
}

void DrawPieceAt(int code, int row, int col) {
    DrawPieceWorld(code, col - 4 + 0.5f, row - 4 + 0.5f, 1.0f, 0.0f);
}

// ----------------------------- scenes -----------------------------
// The board sits in a place now. Each scene brings its own light,
// air (fog) and set dressing; Classic is the original empty white.
const SceneDef SCENES[] = {
    {"Classic",   {1.00f, 1.00f, 1.00f}, {5.0f, 10.0f, 5.0f},  {1.00f, 1.00f, 1.00f}, {0.00f, 0.00f, 0.00f}, {1.00f, 1.00f, 1.00f}, 0.0f,   0},
    {"The Study", {0.10f, 0.07f, 0.05f}, {3.5f, 6.5f, 2.5f},   {1.00f, 0.85f, 0.62f}, {0.22f, 0.16f, 0.10f}, {0.10f, 0.07f, 0.05f}, 0.016f, 1},
    {"The Garden",{0.62f, 0.78f, 0.92f}, {8.0f, 14.0f, 4.0f},  {1.00f, 1.00f, 0.97f}, {0.36f, 0.36f, 0.33f}, {0.62f, 0.78f, 0.92f}, 0.007f, 2},
    {"Midnight",  {0.03f, 0.04f, 0.08f}, {-6.0f, 9.0f, -3.0f}, {0.65f, 0.75f, 1.00f}, {0.10f, 0.12f, 0.20f}, {0.03f, 0.04f, 0.08f}, 0.015f, 3} // fog 0.015: thin enough that the tree ring stays visible
};
static_assert((int)(sizeof(SCENES) / sizeof(SCENES[0])) == SCENE_COUNT, "SCENES must hold exactly SCENE_COUNT entries");

// ---------------- tight-cascade caster culling ----------------
// The tight cascade costs as much as the wide one although its
// frustum covers a fraction of the room: it re-submits every
// caster in the scene. While the tight pass renders
// (and only then), a cull box is armed with that cascade's own
// half/near/far; the placement helpers below test each item's bounding
// sphere against it and skip items that are certainly outside.
//
// The test is transform-aware by construction: during a shadow pass
// the modelview IS the (snapped) light view, so transforming the
// item's local centre by the current modelview lands it in light
// space directly - placement, rotation, non-uniform scale and even
// animation sway are already in that matrix, and the basis columns'
// lengths give the true world scale for the radius. The projection is
// an orthographic box, so the test is the six box faces, padded on
// every side; an item is skipped only when its whole sphere lies
// beyond at least one padded face. Anything uncertain fails open
// (drawn): NaN comparisons are false, a degenerate radius never
// skips, and the helper returns at once when the box is not armed -
// the wide pass and every visible draw are untouched by construction.
static bool g_cullArmed = false;
static float g_cullHalf = 0.0f, g_cullNear = 0.0f, g_cullFar = 0.0f;
static const float CULL_PAD = 0.5f; // world units of safety on every face - about 41 tight-map texels at 2048
static unsigned long long g_cullTested = 0, g_cullSkipped = 0; // per profiler window; printed by PTReport when non-zero. Explicitly 64-bit: a 32-bit long (Windows) reset only by the profiler report could overflow across a very long profiler-off session with culling enabled; the width makes the question moot
unsigned long long g_cullTestedTotal = 0, g_cullSkippedTotal = 0; // session totals for the Tests screen - the window pair above resets at every PTReport, these never do

static bool CullSkipLocal(const float localC[3], float localR) {
    if (!g_cullArmed || localR <= 0.0f) return false;
    float mv[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, mv);
    float cx = mv[0] * localC[0] + mv[4] * localC[1] + mv[8] * localC[2] + mv[12];
    float cy = mv[1] * localC[0] + mv[5] * localC[1] + mv[9] * localC[2] + mv[13];
    float cz = mv[2] * localC[0] + mv[6] * localC[1] + mv[10] * localC[2] + mv[14];
    float sx = sqrtf(mv[0] * mv[0] + mv[1] * mv[1] + mv[2] * mv[2]);
    float sy = sqrtf(mv[4] * mv[4] + mv[5] * mv[5] + mv[6] * mv[6]);
    float sz = sqrtf(mv[8] * mv[8] + mv[9] * mv[9] + mv[10] * mv[10]);
    float r = localR * (sx > sy ? (sx > sz ? sx : sz) : (sy > sz ? sy : sz)); // the largest axis scale - a sphere stays a bound under non-uniform scale. Documented assumption: the largest basis-column length equals the maximum stretch only while the transformed basis stays orthogonal - true for every current placement path (rotations, uniform scales, and the Study tables' non-uniform scale, which has no non-uniformly scaled parent). A future nested non-uniform scale followed by another rotation would introduce shear and could make this bound underestimate; that path would need an operator-norm-safe scale bound instead
    g_cullTested++; g_cullTestedTotal++; // the total follows the window counter
    float h = g_cullHalf + CULL_PAD;
    bool out = (cx - r > h) || (cx + r < -h) || (cy - r > h) || (cy + r < -h)
            || (cz - r > -g_cullNear + CULL_PAD) || (cz + r < -g_cullFar - CULL_PAD); // view space: visible z runs [-far, -near]
    if (out) { g_cullSkipped++; g_cullSkippedTotal++; }
    return out;
}

void SceneBox(float cx, float cy, float cz, float sx, float sy, float sz, float r, float g, float b) {
    if (g_cullArmed) { // an explicit bound from the box's own parameters - its half-diagonal
        float c[3] = {cx, cy, cz};
        if (CullSkipLocal(c, 0.5f * sqrtf(sx * sx + sy * sy + sz * sz))) return;
    }
    RichBindWhite();
    glColor3f(r, g, b);
    glPushMatrix();
        glTranslatef(cx, cy, cz);
        glScalef(sx, sy, sz);
        glutSolidCube(1.0);
    glPopMatrix();
}

void SceneBall(float x, float y, float z, float rad, float r, float g, float b) {
    RichBindWhite();
    glColor3f(r, g, b);
    glPushMatrix();
        glTranslatef(x, y, z);
        glutSolidSphere(rad, 14, 10);
    glPopMatrix();
}

void SceneRect(float x0, float z0, float x1, float z1, float y, float r, float g, float b) {
    glColor3f(r, g, b);
    glBegin(GL_QUADS);
        glNormal3f(0, 1, 0);
        glVertex3f(x0, y, z0); glVertex3f(x0, y, z1);
        glVertex3f(x1, y, z1); glVertex3f(x1, y, z0);
    glEnd();
}

void SceneFloor(float y, float half, float r, float g, float b) {
    glColor3f(r, g, b);
    glBegin(GL_QUADS);
        glNormal3f(0, 1, 0);
        glVertex3f(-half, y, -half); glVertex3f(-half, y, half);
        glVertex3f(half, y, half); glVertex3f(half, y, -half);
    glEnd();
}

void SceneWall(float cx, float cz, float rotDeg, float w, float h, float r, float g, float b) {
    glColor3f(r, g, b);
    glPushMatrix();
        glTranslatef(cx, -0.87f, cz);
        glRotatef(rotDeg, 0, 1, 0);
        glBegin(GL_QUADS);
            glNormal3f(0, 0, 1);
            glVertex3f(-w / 2, 0, 0); glVertex3f(w / 2, 0, 0);
            glVertex3f(w / 2, h, 0); glVertex3f(-w / 2, h, 0);
        glEnd();
    glPopMatrix();
}

// a wall whose base sits at a given height (the Study floor is
// dropped; the other scenes keep SceneWall's original base)
void SceneWallAt(float cx, float cz, float rotDeg, float w, float h, float baseY, float r, float g, float b) {
    glColor3f(r, g, b);
    glPushMatrix();
        glTranslatef(cx, baseY, cz);
        glRotatef(rotDeg, 0, 1, 0);
        glBegin(GL_QUADS);
            glNormal3f(0, 0, 1);
            glVertex3f(-w / 2, 0, 0); glVertex3f(w / 2, 0, 0);
            glVertex3f(w / 2, h, 0); glVertex3f(-w / 2, h, 0);
        glEnd();
    glPopMatrix();
}

// a soft contact shadow on a horizontal surface, stretched away from
// the light so the furniture agrees with the piece shadows
static bool g_suppressContacts = false; // the shadow map grounds the furniture when it is active; contact quads would double the shade
void ContactShadow(float x, float z, float y, float sx, float sz, float lx, float lz, float strength) {
    if (g_suppressContacts) return;
    float dx = x - lx, dz = z - lz;
    float dl = sqrtf(dx * dx + dz * dz);
    if (dl > 0.001f) { dx /= dl; dz /= dl; }
    float ox = dx * 0.55f, oz = dz * 0.55f;
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    ShaderFlat();
    glColor4f(0.0f, 0.0f, 0.0f, strength);
    glBegin(GL_QUADS);
        glVertex3f(x - sx / 2 + ox, y, z - sz / 2 + oz); glVertex3f(x - sx / 2 + ox, y, z + sz / 2 + oz);
        glVertex3f(x + sx / 2 + ox, y, z + sz / 2 + oz); glVertex3f(x + sx / 2 + ox, y, z - sz / 2 + oz);
    glEnd();
    ShaderLit();
    glDisable(GL_BLEND);
    glEnable(GL_LIGHTING);
}

static const char* FurnModelName(const RoomModel& m) { // STAUNTON_FURN_DEBUG: identify a placement's model
    struct E { const RoomModel* p; const char* n; };
    static const E tab[] = {
        {&rmTable, "table"}, {&rmArmchair, "armchair"}, {&rmShelf, "shelf"}, {&rmLamp, "lamp"}, {&rmBooks, "books"},
        {&rmFrame, "frame"}, {&rmClock, "clock"}, {&rmSideTable, "sidetable"}, {&rmVase, "vase"},
        {&rmChairMid, "chairmid"}, {&rmChairCn, "chaircn"}, {&rmChairMod, "chairmod"}, {&rmLampMod, "lampmod"}, {&rmShelf01, "shelf01"},
        {&rmKLounge, "klounge"}, {&rmKChair, "kchair"}, {&rmKShelf, "kshelf"}, {&rmKTable, "ktable"}, {&rmKLamp, "klamp"},
        {&rmKBooks, "kbooks"}, {&rmKCeiling, "kceiling"}, {&rmKSideTable, "ksidetable"}, {&rmKPlant, "kplant"}, {&rmKSofa, "ksofa"},
        {&rmKDesk, "kdesk"}, {&rmKDeskChair, "kdeskchair"}, {&rmKLaptop, "klaptop"}, {&rmKRadio, "kradio"}, {&rmKTrash, "ktrash"},
        {&rmKCoffee, "kcoffee"}, {&rmKRug, "krug"},
        {&rmGTree, "gtree"}, {&rmGTree2, "gtree2"}, {&rmGBush, "gbush"}, {&rmGBushLg, "gbushlg"}, {&rmGFlower, "gflower"},
        {&rmGFlower2, "gflower2"}, {&rmGFlower3, "gflower3"}, {&rmGGrass, "ggrass"}, {&rmGRock, "grock"}, {&rmGFence, "gfence"},
    };
    for (size_t i = 0; i < sizeof(tab) / sizeof(tab[0]); i++) if (tab[i].p == &m) return tab[i].n;
    return "?";
}

// place a room model: position at its floor point, yaw, per-axis scale
void PlaceRoomModel(const RoomModel& m, float x, float y, float z, float yawDeg, float sx, float sy, float sz) {
    if (!m.ok) return;
    glPushMatrix();
        glTranslatef(x, y, z);
        glRotatef(yawDeg, 0, 1, 0);
        glScalef(sx, sy, sz);
        glTranslatef(-m.cx, 0, -m.cz);
        if (!CullSkipLocal(m.bc, m.br)) { if (!g_roomShadowPass) { static int fdOn = -1; if (fdOn < 0) { const char* fe = getenv("STAUNTON_FURN_DEBUG"); fdOn = (fe && fe[0] == '1') ? 1 : 0; } if (fdOn) { static int fdN = 0; if (fdN < 60) { fdN++; printf("[furndbg] %s at (%.2f, %.2f, %.2f) scale (%.2f, %.2f, %.2f)\n", FurnModelName(m), (double)x, (double)y, (double)z, (double)sx, (double)sy, (double)sz); fflush(stdout); } } } DrawRoomModel(m); } // the full placement transform is on the stack, so the model's own bounding sphere is tested exactly where it would be drawn (a no-op unless the tight cull box is armed); the STAUNTON_FURN_DEBUG placement print runs on the visible pass only, never a shadow caster (g_roomShadowPass), and only when the model is actually drawn (not culled)
    glPopMatrix();
}

// place a room model by its floor CENTRE (the model's own XZ centroid
// lands on x/z) - the layout numbers in DrawScene are written in those
// terms, so a piece's stated position is where its middle sits
void PlaceRoomModelC(const RoomModel& m, float x, float y, float z, float yawDeg, float s) {
    PlaceRoomModel(m, x, y, z, yawDeg, s, s, s);
}

// book rows for the Study shelves: the shelf unit ships empty,
// so its shelves are filled with simple spines - at reading
// distance they carry the library read, and the muted palette
// stays inside the room's colours. Drawn in the shelf unit's
// local units (the caller matches the unit's placement).
void ShelfBookRows(float x, float y, float z, float yawDeg, unsigned seed) {
    static const float floors[5] = {0.09f, 0.50f, 0.91f, 1.32f, 1.73f};
    static const float pal[8][3] = {
        {0.45f, 0.16f, 0.14f}, {0.16f, 0.28f, 0.20f}, {0.18f, 0.22f, 0.40f}, {0.55f, 0.42f, 0.25f},
        {0.40f, 0.26f, 0.16f}, {0.25f, 0.30f, 0.33f}, {0.58f, 0.50f, 0.38f}, {0.14f, 0.24f, 0.28f}};
    unsigned st = seed ? seed : 1;
    glPushMatrix();
        glTranslatef(x, y, z);
        glRotatef(yawDeg, 0, 1, 0);
        glScalef(4.2f, 4.2f, 4.2f);
        for (int s = 0; s < 5; s++) {
            float cx = -0.52f;
            int n = 0;
            while (cx < 0.48f && n < 40) {
                st = st * 1103515245u + 12345u;
                float r1 = ((st >> 16) & 0x7fff) / 32767.0f;
                st = st * 1103515245u + 12345u;
                float r2 = ((st >> 16) & 0x7fff) / 32767.0f;
                if (r1 < 0.10f) { cx += 0.06f; continue; } // a gap on the shelf
                float t = 0.028f + 0.022f * r1;
                float h = 0.24f + 0.08f * r2;
                const float* c = pal[(int)((st >> 8) % 8)];
                float b = 0.85f + 0.30f * r2;
                SceneBox(cx + t / 2, floors[s] + h / 2, 0.03f, t, h, 0.17f, c[0] * b, c[1] * b, c[2] * b);
                cx += t + 0.002f;
                n++;
            }
        }
    glPopMatrix();
}

extern float liveLightPos[3]; // defined with the scene lighting below

// a box with real UVs on every face - glutSolidCube only knows
// 0..1 per face, which stretches textures on long parts
void TexBox(float cx, float cy, float cz, float sx, float sy, float sz, float urep, float vrep) {
    float x0 = cx - sx / 2, x1 = cx + sx / 2, y0 = cy - sy / 2, y1 = cy + sy / 2, z0 = cz - sz / 2, z1 = cz + sz / 2;
    glBegin(GL_QUADS);
        glNormal3f(0, 1, 0);
        glTexCoord2f(0, 0); glVertex3f(x0, y1, z0);
        glTexCoord2f(urep, 0); glVertex3f(x1, y1, z0);
        glTexCoord2f(urep, vrep); glVertex3f(x1, y1, z1);
        glTexCoord2f(0, vrep); glVertex3f(x0, y1, z1);
        glNormal3f(0, -1, 0);
        glTexCoord2f(0, 0); glVertex3f(x0, y0, z1);
        glTexCoord2f(urep, 0); glVertex3f(x1, y0, z1);
        glTexCoord2f(urep, vrep); glVertex3f(x1, y0, z0);
        glTexCoord2f(0, vrep); glVertex3f(x0, y0, z0);
        glNormal3f(0, 0, 1);
        glTexCoord2f(0, 0); glVertex3f(x0, y0, z1);
        glTexCoord2f(urep, 0); glVertex3f(x1, y0, z1);
        glTexCoord2f(urep, vrep); glVertex3f(x1, y1, z1);
        glTexCoord2f(0, vrep); glVertex3f(x0, y1, z1);
        glNormal3f(0, 0, -1);
        glTexCoord2f(0, 0); glVertex3f(x1, y0, z0);
        glTexCoord2f(urep, 0); glVertex3f(x0, y0, z0);
        glTexCoord2f(urep, vrep); glVertex3f(x0, y1, z0);
        glTexCoord2f(0, vrep); glVertex3f(x1, y1, z0);
        glNormal3f(1, 0, 0);
        glTexCoord2f(0, 0); glVertex3f(x1, y0, z1);
        glTexCoord2f(urep, 0); glVertex3f(x1, y0, z0);
        glTexCoord2f(urep, vrep); glVertex3f(x1, y1, z0);
        glTexCoord2f(0, vrep); glVertex3f(x1, y1, z1);
        glNormal3f(-1, 0, 0);
        glTexCoord2f(0, 0); glVertex3f(x0, y0, z0);
        glTexCoord2f(urep, 0); glVertex3f(x0, y0, z1);
        glTexCoord2f(urep, vrep); glVertex3f(x0, y1, z1);
        glTexCoord2f(0, vrep); glVertex3f(x0, y1, z0);
    glEnd();
}

// a textured ground plane; rep = world units per texture tile
void SceneFloorTex(float x0, float z0, float x1, float z1, float y, GLuint tex, float rep, float r, float g, float b) {
    if (tex == 0) { SceneRect(x0, z0, x1, z1, y, r, g, b); return; }
    glColor3f(r, g, b);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, tex);
    glBegin(GL_QUADS);
        glNormal3f(0, 1, 0);
        float u = (x1 - x0) / rep, v = (z1 - z0) / rep;
        glTexCoord2f(0, 0); glVertex3f(x0, y, z0);
        glTexCoord2f(0, v); glVertex3f(x0, y, z1);
        glTexCoord2f(u, v); glVertex3f(x1, y, z1);
        glTexCoord2f(u, 0); glVertex3f(x1, y, z0);
    glEnd();
    RichBindWhite();
    glDisable(GL_TEXTURE_2D);
}

// ---------------- solo stage ----------------
// STAUNTON_SOLO=<n> shows one room model alone under the Study's
// light in Rich, at a fixed framing, so a piece of furniture is
// approved from this engine's own render before it enters a room.
int soloIdx = -1;

void DrawSoloStage() {
    float lx = liveLightPos[0], lz = liveLightPos[2];
    GLuint floorTex = (boardTex != 0) ? boardTex : woodDarkTex;
    SceneFloorTex(-30, -30, 30, 30, 0.0f, floorTex, 6.0f, 0.50f, 0.42f, 0.36f);
    SceneWallAt(0, -9, 0, 40, 14, 0.0f, 0.16f, 0.11f, 0.07f);
    const RoomModel* m = 0;
    float targetH = 4.47f;
    bool lamp = false;
    float yaw = 38.0f;
    switch (soloIdx) {
        case 0: m = &rmArmchair; break;
        case 1: m = &rmChairMid; break;
        case 2: m = &rmChairCn; break;
        case 3: m = &rmChairMod; break;
        case 4: m = &rmLamp; lamp = true; targetH = 2.6f; break;
        case 5: m = &rmLampMod; lamp = true; targetH = 2.6f; break;
        case 6: m = &rmShelf; targetH = 8.8f; break;
        case 7: m = &rmShelf01; targetH = 8.8f; break;
        case 8: m = &rmKLounge; yaw = 218.0f; targetH = 2.9f; break; // Kenney chairs face -Z; the lounge is wide and low, so it is sized by width
        case 9: m = &rmKChair; yaw = 218.0f; break;
        case 10: m = &rmKShelf; targetH = 8.8f; break;
        case 11: m = &rmKTable; targetH = 3.2f; break;
        case 12: m = &rmKLamp; targetH = 5.2f; break;
        case 13: m = &rmKSofa; yaw = 218.0f; targetH = 4.4f; break;
        case 14: m = &rmKDesk; yaw = 218.0f; targetH = 3.8f; break;
        case 15: m = &rmKDeskChair; yaw = 218.0f; targetH = 3.8f; break;
        case 16: m = &rmKCeiling; lamp = true; targetH = 2.6f; break; // hanging branch, like the other lamps
        case 17: m = &rmGTree; targetH = 5.6f; break;
        case 18: m = &rmGTree2; targetH = 6.4f; break;
        case 19: m = &rmGBush; targetH = 2.4f; break;
        case 20: m = &rmGFlower; targetH = 1.7f; break;
        case 21: m = &rmGRock; targetH = 1.6f; break;
        case 22: m = &rmGFence; targetH = 2.2f; break;
        case 23: m = &rmGBushLg; targetH = 2.2f; break;
    }
    if (!m || !m->ok || m->h <= 0.0f) return;
    float s = targetH / m->h;
    if (lamp) {
        float topY = 2.8f;
        float y = topY - (m->minY + m->h) * s;
        PlaceRoomModel(*m, 0, y, 0, 0, s, s, s);
        glDisable(GL_LIGHTING);
        ShaderFlat();
        glColor3f(1.0f, 0.92f, 0.70f);
        glPushMatrix();
            glTranslatef(0, y + m->minY * s + 0.10f * s, 0);
            glutSolidSphere(0.16f * s, 12, 10);
        glPopMatrix();
        ShaderLit();
        glEnable(GL_LIGHTING);
    } else {
        glColor3f(0.40f, 0.10f, 0.12f);
        TexBox(0, 0.013f, 0, 7.5f, 0.026f, 6.0f, 1, 1);
        PlaceRoomModel(*m, 0, -m->minY * s, 0, yaw, s, s, s); // PlaceRoomModel centres the model on x/z itself
        ContactShadow(0, 0, 0.045f, targetH * 0.95f, targetH * 0.8f, lx, lz, 0.35f);
    }
}

// the Study's furniture, placed once for the render and once for
// the furniture shadow pass - one list, two uses
void DrawStudyFurniture(bool shadows) {
    const float FY = -4.2f;
    const float TT = -0.516f;
    float lx = liveLightPos[0], lz = liveLightPos[2];
    (void)TT;
    // quality tiers in the Study: High dresses the room fully;
    // Medium drops the small props; Low also drops the shelf
    // dressing and the two side zones. Below High the contact
    // shadows carry the grounding alone, so they run stronger.
    const bool dressing = settings.quality >= 1;
    const bool props = settings.quality == 2;
    const bool zones = settings.quality >= 1;
    const float ca = settings.quality == 2 ? 1.0f : 1.8f;
    // the board's table: four kit tables in a 2x2 grid, their tops
    // meeting exactly at TT so the frame sits on a single surface
    {
        const float tsy = (TT - FY) / 0.33f;
        PlaceRoomModel(rmKTable, -2.94f, FY, -2.95f, 0, 7.0f, tsy, 13.1f);
        PlaceRoomModel(rmKTable,  2.94f, FY, -2.95f, 0, 7.0f, tsy, 13.1f);
        PlaceRoomModel(rmKTable, -2.94f, FY,  2.95f, 0, 7.0f, tsy, 13.1f);
        PlaceRoomModel(rmKTable,  2.94f, FY,  2.95f, 0, 7.0f, tsy, 13.1f);
    }
    if (!shadows) { // the board table's grounding pool; in shadow-map mode it stays on, fainter, as a static anchor while the map's cast shadow moves around it
        bool saveSuppress = g_suppressContacts; g_suppressContacts = false;
        ContactShadow(0, 0, FY + 0.045f, 12.8f, 12.8f, lx, lz, (saveSuppress ? 0.12f : 0.18f) * ca);
        g_suppressContacts = saveSuppress;
    }
    // the players' armchairs on the two playing sides, slightly angled
    PlaceRoomModelC(rmKLounge, -1.2f, FY, 9.6f, -10.0f, 8.75f);
    PlaceRoomModelC(rmKLounge, 1.2f, FY, -9.6f, 170.0f, 8.75f);
    if (!shadows) ContactShadow(-1.2f, 9.6f, FY + 0.045f, 6.8f, 6.4f, lx, lz, 0.18f * ca);
    if (!shadows) ContactShadow(1.2f, -9.6f, FY + 0.045f, 6.8f, 6.4f, lx, lz, 0.18f * ca);
    // two bookcases on the back wall, filled with the kit's book rows
    PlaceRoomModelC(rmKShelf, -7.0f, FY, -22.2f, 180.0f, 10.8f);
    PlaceRoomModelC(rmKShelf, 2.6f, FY, -22.2f, 180.0f, 10.8f);
    if (dressing) {
        const float levels[3] = {0.13f, 0.37f, 0.61f};
        const float units[2] = {-7.0f, 2.6f};
        for (int u = 0; u < 2; u++)
            for (int l = 0; l < 3; l++)
                for (int sg = 0; sg < 2; sg++) {
                    if ((l + sg + u) % 4 == 3) continue; // a lived-in gap
                    float dx = -0.09f + sg * 0.18f; // the case interior is only +-0.18 in local x
                    float jit = (float)((l * 7 + sg * 3 + u * 5) % 9) - 4.0f;
                    PlaceRoomModelC(rmKBooks, units[u] - dx * 10.8f, FY + levels[l] * 10.8f, -21.68f, 180.0f + jit, 10.8f);
                }
    }
    if (dressing) PlaceRoomModelC(rmKRadio, -7.0f, FY + 9.5f, -21.9f, 165.0f, 4.2f); // the radio lives on top of the left bookcase
    if (!shadows) ContactShadow(-2.2f, -22.2f, FY + 0.045f, 17.6f, 4.4f, lx, lz, 0.18f * ca);
    // flat-colour wall art flanking the bookcases
    SceneBox(-16.5f, 3.4f, -23.8f, 4.6f, 3.4f, 0.18f, 0.23f, 0.14f, 0.07f);
    SceneBox(-16.5f, 3.4f, -23.68f, 3.9f, 2.7f, 0.18f, 0.20f, 0.38f, 0.36f);
    SceneBox(13.5f, 3.4f, -23.8f, 4.6f, 3.4f, 0.18f, 0.23f, 0.14f, 0.07f);
    SceneBox(13.5f, 3.4f, -23.68f, 3.9f, 2.7f, 0.18f, 0.55f, 0.38f, 0.16f);
    // a sofa and coffee table along the right wall
    PlaceRoomModelC(rmKSofa, 21.6f, FY, 0.5f, 90.0f, 9.57f);
    PlaceRoomModelC(rmKCoffee, 16.9f, FY, 0.5f, 90.0f, 8.0f);
    if (props) PlaceRoomModelC(rmKPlant, 16.9f, FY + 1.84f, 2.2f, 0, 7.0f);
    if (!shadows) ContactShadow(21.6f, 0.5f, FY + 0.045f, 4.4f, 9.8f, lx, lz, 0.18f * ca);
    if (!shadows) ContactShadow(16.9f, 0.5f, FY + 0.045f, 3.6f, 5.6f, lx, lz, 0.18f * ca);
    // a work desk in the left-back corner: desk, office chair, laptop
    if (zones) {
    PlaceRoomModelC(rmKDesk, -21.3f, FY, -8.0f, 270.0f, 10.0f);
    PlaceRoomModelC(rmKDeskChair, -17.9f, FY, -8.0f, 90.0f, 6.2f);
    if (dressing) PlaceRoomModelC(rmKLaptop, -21.2f, FY + 3.8f, -8.0f, 270.0f, 5.5f);
    if (props) PlaceRoomModelC(rmKTrash, -22.6f, FY, -3.2f, 0, 3.6f);
    if (!shadows) ContactShadow(-21.3f, -8.0f, FY + 0.045f, 4.4f, 7.8f, lx, lz, 0.18f * ca);
    }
    // a reading corner in the left-front: chair, floor lamp, side table
    if (zones) {
    PlaceRoomModelC(rmKChair, -18.8f, FY, 17.8f, 222.0f, 8.7f);
    PlaceRoomModelC(rmKLamp, -21.5f, FY, 20.8f, 0, 10.0f);
    PlaceRoomModelC(rmKSideTable, -16.4f, FY, 20.9f, 0, 5.5f);
    if (props) PlaceRoomModelC(rmKPlant, -16.4f, FY + 2.1f, 20.9f, 40.0f, 6.0f);
    if (!shadows) ContactShadow(-18.8f, 17.8f, FY + 0.045f, 2.4f, 2.4f, lx, lz, 0.18f * ca);
    }
    // book rows where they belong: on the coffee table and the desk
    if (dressing) PlaceRoomModelC(rmKBooks, 16.9f, FY + 1.84f, -0.6f, 100.0f, 10.8f); // at z=-1.7 the stack overhung the table's end by ~0.4 (measured against the kit bounds); -0.6 sits fully on the top
    if (dressing) PlaceRoomModelC(rmKBooks, -21.2f, FY + 3.8f, -5.4f, 262.0f, 10.8f);
}

// one soft shadow: concentric ellipses whose alpha ramps to
// the centre - a feathered pool of shade with no hard edge to crawl
// while the camera moves and no stacked layers to fight. Depth
// writing stays OFF (the old flat contact quads wrote depth, which
// made overlapping ground layers flicker in motion).
static void SoftShadow(float cx, float cz, float y, float rx, float rz, float angDeg, float strength) {
    static const float LAYERS[6][2] = {{1.00f, 0.14f}, {0.84f, 0.26f}, {0.68f, 0.42f}, {0.52f, 0.60f}, {0.36f, 0.80f}, {0.20f, 1.00f}};
    float ca = cosf(angDeg * 0.0174533f), sa = sinf(angDeg * 0.0174533f);
    glDisable(GL_LIGHTING);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    ShaderFlat();
    for (int i = 0; i < 6; i++) {
        float ex = rx * LAYERS[i][0], ez = rz * LAYERS[i][0];
        glColor4f(0.0f, 0.0f, 0.0f, strength * LAYERS[i][1]);
        glBegin(GL_TRIANGLE_FAN);
            glVertex3f(cx, y, cz);
            for (int k = 0; k <= 20; k++) {
                float a = k * 0.3141593f;
                float px = cosf(a) * ex, pz = sinf(a) * ez;
                glVertex3f(cx + px * ca - pz * sa, y, cz + px * sa + pz * ca);
            }
        glEnd();
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    ShaderLit();
    glEnable(GL_LIGHTING);
}

// the shadow of a plant whose canopy centre is h above the lawn and
// r wide: displaced away from the sun by the sun's real geometry and
// stretched along its azimuth, darkest pooled under the canopy
static void PlantShadow(float x, float z, float r, float h, float strength) {
    const float G = -0.51f;
    float ly = liveLightPos[1] - G;
    float ox = -liveLightPos[0] / ly * h, oz = -liveLightPos[2] / ly * h;
    float len = sqrtf(ox * ox + oz * oz);
    float ang = atan2f(oz, ox) * 57.29578f;
    SoftShadow(x + ox * 0.5f, z + oz * 0.5f, G + 0.03f, r + len * 0.5f, r, ang, strength);
}

// the Garden's dressing: Kenney Nature Kit models on the lawn -
// one list for the render and the ground shadow pass, the same
// pattern as the Study furniture
static void PlaceTreeSway(const RoomModel& m, float x, float z, float yawDeg, float s, float phase); // defined with the scene helpers below

static void DrawGardenModels() {
    const float G = -0.51f; // the lawn
    const bool dressing = settings.quality >= 1;
    const bool props = settings.quality == 2;
    // hedges: overlapping large bushes along the four borders
    for (int side = 0; side < 4; side++) {
        bool alongX = side < 2;
        float fixed = (side == 0) ? -11.8f : (side == 1) ? 11.8f : (side == 2) ? -13.9f : 13.9f;
        int n = alongX ? 14 : 12;
        for (int i = 0; i < n; i++) {
            float t = -12.0f + i * (24.0f / (n - 1)) + ((i * 37 + side * 11) % 5 - 2) * 0.14f;
            float sc = 4.6f + ((i * 53 + side * 7) % 10) * 0.07f;
            float x = alongX ? t : fixed, z = alongX ? fixed : t * 0.92f;
            PlaceRoomModelC(rmGBushLg, x, G, z, (float)((i * 71 + side * 31) % 180), sc);
        }
    }
    // five trees: oaks and defaults mixed, at the old tree spots and the back corners - swaying gently
    PlaceTreeSway(rmGTree, -10.5f, -8.5f, 20.0f, 5.2f, 0.0f);
    PlaceTreeSway(rmGTree, 10.5f, -8.5f, 140.0f, 4.7f, 1.9f);
    PlaceTreeSway(rmGTree2, -11.0f, 11.0f, 75.0f, 3.9f, 3.7f);
    PlaceTreeSway(rmGTree, 11.5f, 10.8f, 260.0f, 4.9f, 5.3f);
    PlaceTreeSway(rmGTree2, 0.0f, -10.3f, 310.0f, 3.1f, 2.6f);
    if (dressing) {
        // spiky accent bushes at the slab corners
        PlaceRoomModelC(rmGBush, -7.6f, G, -6.4f, 15.0f, 3.4f);
        PlaceRoomModelC(rmGBush, 7.6f, G, -6.4f, 130.0f, 3.4f);
        PlaceRoomModelC(rmGBush, -7.6f, G, 6.4f, 240.0f, 3.4f);
        PlaceRoomModelC(rmGBush, 7.6f, G, 6.4f, 315.0f, 3.4f);
        // a low fence run inside the front hedge
        for (int i = 0; i < 6; i++)
            PlaceRoomModelC(rmGFence, -7.5f + i * 3.0f, G, 10.5f, 0.0f, 3.0f);
        // flower beds along the inside of the back and side hedges
        const RoomModel* fl[3] = {&rmGFlower, &rmGFlower2, &rmGFlower3};
        int nf = settings.quality == 2 ? 26 : 13;
        for (int i = 0; i < nf; i++) {
            float fx, fz;
            if (i % 3 == 0) { fx = -11.5f + fmodf(i * 1.37f, 23.0f); fz = -10.4f + ((i * 29) % 10) * 0.08f; }
            else if (i % 3 == 1) { fx = -12.6f + ((i * 17) % 10) * 0.08f; fz = -9.0f + fmodf(i * 1.53f, 18.0f); }
            else { fx = 12.6f - ((i * 23) % 10) * 0.08f; fz = -9.0f + fmodf(i * 1.71f, 18.0f); }
            PlaceRoomModelC(*fl[i % 3], fx, G, fz, (float)((i * 47) % 360), 2.6f);
        }
        // grass tufts over the lawn, kept off the slab
        int nt = settings.quality == 2 ? 18 : 9;
        for (int i = 0; i < nt; i++) {
            float a = i * 2.39996f;
            float rad = 8.0f + (i % 7) * 0.9f;
            float tx = cosf(a) * rad * 1.3f, tz = sinf(a) * rad;
            if (fabsf(tx) < 7.6f && fabsf(tz) < 6.2f) continue;
            if (fabsf(tx) > 13.0f || fabsf(tz) > 11.0f) continue;
            PlaceRoomModelC(rmGGrass, tx, G, tz, (float)((i * 31) % 180), 3.0f);
        }
    }
    if (props) {
        PlaceRoomModelC(rmGRock, -9.0f, G, -4.6f, 40.0f, 3.2f);
        PlaceRoomModelC(rmGRock, 12.2f, G, 5.6f, 190.0f, 2.7f);
        PlaceRoomModelC(rmGRock, -13.0f, G, 1.8f, 95.0f, 3.6f);
    }
}

// the soft shadows, kept as the fallback for when shadow
// mapping is unavailable
static void DrawGardenSoftShadows() {
    const float G = -0.51f;
    const bool dressing = settings.quality >= 1;
    const bool props = settings.quality == 2;
    { // one soft strip per hedge side, slipped away from the sun like everything else
        float ly = liveLightPos[1] - G;
        float ox = -liveLightPos[0] / ly * 0.55f, oz = -liveLightPos[2] / ly * 0.55f;
        SoftShadow(ox, -11.8f + oz, G + 0.03f, 13.6f, 1.6f, 0.0f, 0.34f);
        SoftShadow(ox, 11.8f + oz, G + 0.03f, 13.6f, 1.6f, 0.0f, 0.34f);
        SoftShadow(-13.9f + ox, oz, G + 0.03f, 12.4f, 1.6f, 90.0f, 0.34f);
        SoftShadow(13.9f + ox, oz, G + 0.03f, 12.4f, 1.6f, 90.0f, 0.34f);
    }
    PlantShadow(-10.5f, -8.5f, 1.66f, 4.42f, 0.50f);
    PlantShadow(10.5f, -8.5f, 1.50f, 4.00f, 0.50f);
    PlantShadow(-11.0f, 11.0f, 1.48f, 4.10f, 0.50f);
    PlantShadow(11.5f, 10.8f, 1.57f, 4.16f, 0.50f);
    PlantShadow(0.0f, -10.3f, 1.18f, 3.26f, 0.50f);
    if (dressing) {
        PlantShadow(-7.6f, -6.4f, 1.02f, 0.68f, 0.42f);
        PlantShadow(7.6f, -6.4f, 1.02f, 0.68f, 0.42f);
        PlantShadow(-7.6f, 6.4f, 1.02f, 0.68f, 0.42f);
        PlantShadow(7.6f, 6.4f, 1.02f, 0.68f, 0.42f);
        SoftShadow(-0.2f, 10.4f, G + 0.03f, 9.2f, 0.55f, 0.0f, 0.30f);
    }
    if (props) {
        PlantShadow(-9.0f, -4.6f, 1.44f, 0.42f, 0.40f);
        PlantShadow(12.2f, 5.6f, 1.22f, 0.35f, 0.40f);
        PlantShadow(-13.0f, 1.8f, 1.62f, 0.47f, 0.40f);
    }
}

void DrawGardenDressing(bool soft) {
    DrawGardenModels();
    if (soft) DrawGardenSoftShadows();
}

// -------------------- true shadow mapping (the Garden) --------------------
// The scene's depth is rendered from the sun into a depth texture
// on an FBO; the Garden's draws then sample it on texture unit 1
// with hardware comparison, so shade lands on every surface it
// should - lawn, slab, the plants themselves - with filtered
// edges. Any failure in setup falls back to the soft shadows.
#ifndef GL_CLAMP_TO_BORDER
#define GL_CLAMP_TO_BORDER 0x812D
#endif
#ifndef GL_TEXTURE_COMPARE_MODE
#define GL_TEXTURE_COMPARE_MODE 0x884C
#endif
#ifndef GL_COMPARE_R_TO_TEXTURE
#define GL_COMPARE_R_TO_TEXTURE 0x884E
#endif
#ifndef GL_DEPTH_TEXTURE_MODE
#define GL_DEPTH_TEXTURE_MODE 0x884B
#endif
#ifndef GL_FRAMEBUFFER_SM
#define GL_FRAMEBUFFER_SM 0x8D40
#endif
#ifndef GL_FRAMEBUFFER_BINDING_SM
#define GL_FRAMEBUFFER_BINDING_SM 0x8CA6
#endif
#ifndef GL_READ_FRAMEBUFFER_SM
#define GL_READ_FRAMEBUFFER_SM 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER_SM
#define GL_DRAW_FRAMEBUFFER_SM 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER_BINDING_SM
#define GL_READ_FRAMEBUFFER_BINDING_SM 0x8CAA
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING_SM
#define GL_DRAW_FRAMEBUFFER_BINDING_SM 0x8CA6
#endif
// framebuffer save/restore, shared by the shadow passes below.
// A shadow pass inside the world render must hand back the binding
// it found, not the screen: once the world renders into an
// off-screen target (the HDR post target), binding framebuffer 0
// unconditionally would lose it. The query is plain glGetIntegerv;
// restoring the incoming binding is a behavioural no-op while only
// the default framebuffer exists (verified pixel-identical on all
// four Rich scenes + Classic). The binding token is 0x8CA6
// (GL_FRAMEBUFFER_BINDING) - NOT 0x8D41, which is GL_RENDERBUFFER:
// with 0x8D41 the query fails with GL_INVALID_ENUM and the value
// silently stays 0 (proven by a focused drill: bind a real FBO,
// 0x8CA6 returns it, 0x8D41 errors).
static GLint SMIncomingFbo() { GLint b = 0; glGetIntegerv(GL_FRAMEBUFFER_BINDING_SM, &b); return b; }
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif
#ifndef GL_COMBINE
#define GL_COMBINE 0x8570
#endif
#ifndef GL_COMBINE_RGB
#define GL_COMBINE_RGB 0x8571
#endif
#ifndef GL_COMBINE_ALPHA
#define GL_COMBINE_ALPHA 0x8572
#endif
#ifndef GL_CONSTANT
#define GL_CONSTANT 0x8576
#endif
#ifndef GL_SOURCE0_ALPHA
#define GL_SOURCE0_ALPHA 0x8588
#endif
#ifndef GL_INTERPOLATE
#define GL_INTERPOLATE 0x8575
#endif
#ifndef GL_PREVIOUS
#define GL_PREVIOUS 0x8578
#endif
#ifndef GL_SOURCE0_RGB
#define GL_SOURCE0_RGB 0x8580
#endif
#ifndef GL_SOURCE1_RGB
#define GL_SOURCE1_RGB 0x8581
#endif
#ifndef GL_SOURCE2_RGB
#define GL_SOURCE2_RGB 0x8582
#endif

typedef void (*PFNGENFBO)(GLsizei, GLuint*);
typedef void (*PFNBINDFBO)(GLenum, GLuint);
typedef void (*PFNFBOTEX)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (*PFNCHECKFBO)(GLenum);
typedef void (*PFNBLITFBO)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
static PFNGENFBO pGenFramebuffers = 0;
static PFNBINDFBO pBindFramebuffer = 0;
static PFNFBOTEX pFramebufferTexture2D = 0;
static PFNCHECKFBO pCheckFramebufferStatus = 0;
static PFNBLITFBO pBlitFramebuffer = 0; // optional - null (or a failed first blit) keeps the twin re-render below
static void* SMGetProc(const char* name) {
#ifdef _WIN32
    void* p = (void*)wglGetProcAddress(name);
    if (p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) return nullptr;
    return p;
#else
    return (void*)glXGetProcAddress((const GLubyte*)name);
#endif
}

// capability detection for the depth blit. A non-null result
// from glXGetProcAddress does NOT prove the current context
// supports the function - the GLX spec allows a dispatch stub to
// be returned for unsupported entry points, and Mesa does exactly
// that (measured: a misspelled name returned a callable no-op, the
// twins were never written, and no error was raised - the
// error-latch fallback cannot catch that case). The unsuffixed
// glBlitFramebuffer is supported by OpenGL 3.0 core or by
// GL_ARB_framebuffer_object; enable the blit only when one of
// those is established for this context. (The EXT-suffixed blit
// entry points are a different path and are not loaded here.)
static bool SMBlitCapable() {
    const char* ver = (const char*)glGetString(GL_VERSION);
    if (ver) {
        int major = 0, minor = 0;
        if (sscanf(ver, "%d.%d", &major, &minor) == 2 && major >= 3) return true;
    }
    const char* ext = (const char*)glGetString(GL_EXTENSIONS);
    if (ext) {
        const char* want = "GL_ARB_framebuffer_object";
        size_t wl = strlen(want);
        for (const char* p = ext; (p = strstr(p, want)) != NULL; p += wl) {
            bool leftOk = p == ext || p[-1] == ' ';
            bool rightOk = p[wl] == '\0' || p[wl] == ' ';
            if (leftOk && rightOk) return true;
        }
    }
    return false;
}

static GLuint smTex = 0, smFbo = 0;
static GLuint smTex2 = 0, smFbo2 = 0; // the tight cascade map (Rich only)
static GLuint smRawTex = 0, smRawFbo = 0, smRawTex2 = 0, smRawFbo2 = 0; // raw-depth twins (compare mode off) - true PCSS reads blocker depths from these
static bool smRawOK = false;
static bool smBlitOK = true; // latched off forever if a depth blit ever reports a GL error - the twin re-render takes over from that frame on
static bool smBlitCapable = false; // the context's actual capability, established once at setup - a non-null loader result alone does not prove support (see SMBlitCapable)
static bool smTried = false, smOK = false;
static bool smTightOK = false; // the tight map's own verdict - its failure does not condemn the wide map
static int smBuiltSize = 0; // the resolution smTex was built at (the map size is a setting)
static bool smCfgTight = false, smCfgRaw = false; // the configuration the current resource state was ATTEMPTED for - success or failure, the answer is settled until the configuration changes
static float smPlanes[4][4];
static float smM[16]; // the same matrix, kept whole for the Rich shader
static float smM2[16]; // the tight map's matrix

// scene-0 shadow-map caching. The map resources above are SHARED
// by every scene, so a cached scene-0 map can be silently
// overwritten by another scene's render, or destroyed by a resource
// rebuild, while the board that produced it never changes. Two
// generation counters make both events visible to the cache:
// g_smWriteGen is bumped by every actual render into the shared
// textures (in RenderShadowMap, on the render path only - a cache
// hit must not invalidate itself), and g_smResGen by every
// InitShadowMap rebuild.
static unsigned long long g_smWriteGen = 0;
unsigned long long g_smWritesTotal = 0; // the same count, readable outside this file - the self-test driver waits on it to know another scene has really rendered into the shared textures
static unsigned long long g_smResGen = 0;
// The cache record: everything the cached scene-0 map is a function of.
// The board is compared EXACTLY (all 64 entries) - the captured trays are
// derived from the board counts inside DrawCapturedTrays, so the snapshot
// covers them; there is no separate captured-piece state to track. The
// matrix, sampling corrections, light distance and light position are
// kept whole because RichBegin zeroes the shader's shadow state every
// frame and smM itself is shared - on a hit, RichShadowUpdate is re-run
// from these copies, never from the live globals.
static bool g_c0Valid = false;
static int g_c0Board[64];
static int g_c0Quality = -1, g_c0Shadows = -1, g_c0Mapsize = 0, g_c0Snapmode = -2, g_c0BuiltSize = 0;
static unsigned long long g_c0WriteGen = 0, g_c0ResGen = 0;
static float g_c0Mat[16], g_c0Corr[2], g_c0LightDist = 0.0f, g_c0LightPos[3];
// Per profiler window; printed by PTReport when non-zero (64-bit).
static unsigned long long g_c0Hits = 0, g_c0MissFirst = 0, g_c0MissBoard = 0, g_c0MissAnim = 0, g_c0MissConfig = 0, g_c0MissOver = 0, g_c0MissRes = 0;
// session totals + the latest miss reason, for the perf overlay -
// the window counters above reset at every PTReport, the overlay must not.
unsigned long long g_c0HitsTotal = 0, g_c0MissTotal = 0;
int g_c0LastMiss = -1; // 0 first, 1 board, 2 anim, 3 config, 4 overwritten, 5 resource; -1 = no miss yet
unsigned long long g_c0MissWhy[6] = {0, 0, 0, 0, 0, 0}; // cumulative per-reason counts - the self-test driver's evidence (same reason codes)
unsigned long long g_c0FlightHitViolations = 0; // hits served while a piece was in flight, counted at the cache decision - must stay 0 forever

static bool InitShadowMap() {
    // the Rich-only resources are allocated only for the modes that
    // use them - the tight cascade is a Rich High-tier resource, the
    // raw-depth twins serve PCSS at Medium and up, and Classic needs
    // the wide map alone.
    bool needTight = RichActive() && settings.quality == 2 && CurrentShadowCfg().tight.half < CurrentShadowCfg().wide.half; // a 'tight' cascade no tighter than the wide one is a duplicate frustum (scene 0) - never allocated
    bool needRaw = RichActive() && settings.quality >= 1;
    // the early return keys on the attempted configuration, not on
    // success: if it required every optional resource to have
    // succeeded, a failed tight framebuffer or raw twin - with the
    // wide map healthy - would fall through and rebuild everything
    // on every frame.
    if (smBuiltSize == settings.mapsize && smCfgTight == needTight && smCfgRaw == needRaw) {
        if (smOK) return true;     // built for this configuration; an optional resource that failed stays failed - its fallback is already wired
        if (smTried) return false; // the wide map itself failed for this configuration - settled until the configuration changes
    }
    if (!smTried) {
        smTried = true;
        pGenFramebuffers = (PFNGENFBO)SMGetProc("glGenFramebuffers");
        pBindFramebuffer = (PFNBINDFBO)SMGetProc("glBindFramebuffer");
        pFramebufferTexture2D = (PFNFBOTEX)SMGetProc("glFramebufferTexture2D");
        pCheckFramebufferStatus = (PFNCHECKFBO)SMGetProc("glCheckFramebufferStatus");
        pBlitFramebuffer = (PFNBLITFBO)SMGetProc("glBlitFramebuffer"); // optional, deliberately NOT in the required check below - its absence only costs the twin optimisation
#ifdef _WIN32
        { // wglGetProcAddress reports failure not only as NULL but also as the sentinel values 1, 2, 3 and -1 - none of them is callable, so reject them all
            uintptr_t pv = (uintptr_t)(void*)pBlitFramebuffer;
            if (pv == 1 || pv == 2 || pv == 3 || pv == ~(uintptr_t)0) pBlitFramebuffer = 0;
        }
#endif
        smBlitCapable = SMBlitCapable(); // pointer AND capability - both are required before the blit may run
        if (!pGenFramebuffers || !pBindFramebuffer || !pFramebufferTexture2D || !pCheckFramebufferStatus || !pActiveTexture) return false;
        pGenFramebuffers(1, &smFbo);
    }
    if (!pGenFramebuffers) return false;
    GLint fboIn = SMIncomingFbo(); // restored at the end instead of a hard bind to 0 (the early returns above bind nothing, so they need no restore)
    // a downgrade at the same resolution releases what the new mode
    // does not use, instead of holding it until the next resize
    if (!needTight && smTex2 != 0) { glDeleteTextures(1, &smTex2); smTex2 = 0; smTightOK = false; }
    if (!needTight && smRawTex2 != 0) { glDeleteTextures(1, &smRawTex2); smRawTex2 = 0; }
    if (!needRaw && smRawTex != 0) { glDeleteTextures(1, &smRawTex); smRawTex = 0; smRawOK = false; }
    if (smFbo2 == 0) pGenFramebuffers(1, &smFbo2);
    if (smTex != 0) glDeleteTextures(1, &smTex); // a size change rebuilds the depth texture on the same FBO
    glGenTextures(1, &smTex);
    glBindTexture(GL_TEXTURE_2D, smTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
    float border[4] = {1.0f, 1.0f, 1.0f, 1.0f}; // outside the map reads as fully lit
    glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
    glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, settings.mapsize, settings.mapsize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, 0);
    pBindFramebuffer(GL_FRAMEBUFFER_SM, smFbo);
    pFramebufferTexture2D(GL_FRAMEBUFFER_SM, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, smTex, 0);
    glDrawBuffer(GL_NONE);
    glReadBuffer(GL_NONE);
    smOK = pCheckFramebufferStatus(GL_FRAMEBUFFER_SM) == GL_FRAMEBUFFER_COMPLETE;
    smTightOK = false;
    if (smOK && needTight) { // the tight map - same size and format, its own FBO. Rich High only, and the verdict is its own (smTightOK) - a tight failure costs the tight cascade, never the wide map
        if (smTex2 != 0) glDeleteTextures(1, &smTex2);
        glGenTextures(1, &smTex2);
        glBindTexture(GL_TEXTURE_2D, smTex2);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
        float border2[4] = {1.0f, 1.0f, 1.0f, 1.0f};
        glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, border2);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_COMPARE_R_TO_TEXTURE);
        glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, settings.mapsize, settings.mapsize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, 0);
        pBindFramebuffer(GL_FRAMEBUFFER_SM, smFbo2);
        pFramebufferTexture2D(GL_FRAMEBUFFER_SM, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, smTex2, 0);
        glDrawBuffer(GL_NONE);
        glReadBuffer(GL_NONE);
        smTightOK = pCheckFramebufferStatus(GL_FRAMEBUFFER_SM) == GL_FRAMEBUFFER_COMPLETE;
    }
    if (!needRaw) smRawOK = false;
    if (smOK && needRaw) { // raw-depth twins of both maps - same attachment, compare mode OFF and nearest filtering, so the Rich shader can read true blocker depths (a compare-mode texture returns no usable depth when sampled raw - measured). A failure here costs PCSS only, never the maps themselves - the probe heuristic remains as the fallback.
        if (smRawFbo == 0) pGenFramebuffers(1, &smRawFbo);
        if (smRawFbo2 == 0) pGenFramebuffers(1, &smRawFbo2);
        smRawOK = true;
        GLuint* rawTexP[2] = {&smRawTex, &smRawTex2};
        GLuint rawFboA[2] = {smRawFbo, smRawFbo2};
        int rawCount = smTightOK ? 2 : 1; // no tight map, no tight twin
        for (int i = 0; i < rawCount && smRawOK; i++) {
            if (*rawTexP[i] != 0) glDeleteTextures(1, rawTexP[i]);
            glGenTextures(1, rawTexP[i]);
            glBindTexture(GL_TEXTURE_2D, *rawTexP[i]);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_BORDER);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_BORDER);
            float rb[4] = {1.0f, 1.0f, 1.0f, 1.0f}; // outside the map reads as far away - never a blocker
            glTexParameterfv(GL_TEXTURE_2D, GL_TEXTURE_BORDER_COLOR, rb);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
            glTexParameteri(GL_TEXTURE_2D, GL_DEPTH_TEXTURE_MODE, GL_LUMINANCE);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT, settings.mapsize, settings.mapsize, 0, GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, 0);
            pBindFramebuffer(GL_FRAMEBUFFER_SM, rawFboA[i]);
            pFramebufferTexture2D(GL_FRAMEBUFFER_SM, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, *rawTexP[i], 0);
            glDrawBuffer(GL_NONE);
            glReadBuffer(GL_NONE);
            smRawOK = pCheckFramebufferStatus(GL_FRAMEBUFFER_SM) == GL_FRAMEBUFFER_COMPLETE;
        }
    }
    g_smResGen++; // the rebuild path replaced texture contents (or deleted them) - any cached map recorded against the old resources is void
    smBuiltSize = settings.mapsize;
    if (settings.mapsize == 4096) { // 4096 diagnostic (4096 arrives via the STAUNTON_MAPSIZE override or the Graphics row): report the ACTUAL allocated dimensions - smBuiltSize above records the request, not the result - plus the FBO verdicts and the viewport ceiling the shadow renders must fit under
        GLint vp[2] = {0, 0}; glGetIntegerv(GL_MAX_VIEWPORT_DIMS, vp);
        char dimBuf[4][24];
        auto texDim = [&dimBuf](GLuint t, int slot) -> const char* { if (!t) { snprintf(dimBuf[slot], 24, "absent"); return dimBuf[slot]; } glBindTexture(GL_TEXTURE_2D, t); GLint w = 0, h = 0; glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &w); glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &h); snprintf(dimBuf[slot], 24, "%dx%d", (int)w, (int)h); return dimBuf[slot]; };
        printf("[stage4] scene=%d req=%d wide=%s tight=%s raw=%s raw2=%s smOK=%d smTightOK=%d smRawOK=%d maxViewport=%dx%d\n",
               settings.scene, settings.mapsize, texDim(smTex, 0), texDim(smTex2, 1), texDim(smRawTex, 2), texDim(smRawTex2, 3), smOK ? 1 : 0, smTightOK ? 1 : 0, smRawOK ? 1 : 0, (int)vp[0], (int)vp[1]);
        fflush(stdout);
    }
    smCfgTight = needTight; smCfgRaw = needRaw; // record the attempted configuration, whatever the outcome
    pBindFramebuffer(GL_FRAMEBUFFER_SM, (GLuint)fboIn); // restore the incoming binding (0 today)
    glBindTexture(GL_TEXTURE_2D, 0);
    return smOK;
}

static void MatMul4(float out[16], const float a[16], const float b[16]) {
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++) {
            float v = 0.0f;
            for (int k = 0; k < 4; k++) v += a[i + 4 * k] * b[k + 4 * j];
            out[i + 4 * j] = v;
        }
}

// the table itself: values are exactly the constants that used to
// be hard-coded at their call sites, so the table changes no
// picture - it changes where the numbers live. lightRadius and
// lightAngle feed true PCSS; penScale/gate/blend feed the shader.
static const ShadowConfig SHADOW_CFG[] = {
    // scene 0 (Classic board scene): no dressing - a board-only map serves Rich piece shadows here (a valid board-only configuration, both cascades the same frustum); a distant light with a small angular radius
    { { 13.0f, 4.0f, 42.0f, true }, { 13.0f, 4.0f, 42.0f, true }, 11.0f, 12.5f, 0.0f, 0.020f, 150.0f, 0.30f, 0.55f },
    // scene 1, the Study - the lamp: a finite light, world radius
    { { 27.0f, 4.0f, 50.0f, true }, { 12.5f, 4.0f, 50.0f, true }, 11.0f, 12.5f, 0.30f, 0.0f, 150.0f, 0.30f, 0.55f }, // lightRadius starts at the drawn bulb's physical radius (glutSolidSphere 0.30); a larger effective emitter only as a documented calibration
    // scene 2, the Garden - the sun: a distant light, angular radius
    { { 20.0f, 10.0f, 56.0f, true }, { 12.5f, 10.0f, 56.0f, true }, 11.0f, 12.5f, 0.0f, 0.010f, 150.0f, 0.30f, 0.55f },
    // scene 3, Midnight - the moon: a distant light, angular radius
    { { 20.0f, 1.0f, 60.0f, true }, { 12.5f, 1.0f, 60.0f, true }, 11.0f, 12.5f, 0.0f, 0.006f, 150.0f, 0.30f, 0.55f },
};
static_assert((int)(sizeof(SHADOW_CFG) / sizeof(SHADOW_CFG[0])) == SCENE_COUNT, "SHADOW_CFG must hold one entry per scene");
// Batch 4B (H8): a defensive clamped READ for an out-of-domain
// scene value; the persisted setting itself is never modified,
// and every valid scene reads exactly as before.
const ShadowConfig& CurrentShadowCfg() {
    int sc = settings.scene < 0 ? 0 : (settings.scene > SCENE_COUNT - 1 ? SCENE_COUNT - 1 : settings.scene);
    return SHADOW_CFG[sc];
}

// ---------------- per-pass profiler (CPU timing) ----------------
// Built to answer what the tier totals could not: the tight-cascade
// package costs ~34 GPU points (Quadro measurements), but not which
// of its parts (map rendering, raw-depth generation, sampling) is
// the heavy one. The segments bracketed: the four shadow-map
// sub-passes inside RenderShadowMapEx, the scene draw (PT_SCENE,
// map passes included) and the post-scene stretch (PT_POST:
// fallbacks, frame, board, pieces) in OnDisplay; PT_COMP separately
// brackets PostComposite() - bloom, the tone map, gamma, vignette
// and FXAA - which PT_POST never covered.
//
// Timing is on the CPU wall clock, with a glFinish at both ends of
// each segment so the measured span covers the segment's GPU work
// COMPLETING, not merely its submission. (GL timer queries were
// tried first and produced no output at all on the owner's Quadro,
// across two harvest designs, while working under a software
// renderer - so the technique class was replaced, not patched.)
// The finishes serialise the pipeline, so the absolute frame cost
// inflates while profiling runs - but every segment pays the same
// sync tax, and the split between passes (the question this exists
// to answer) is preserved. No GL extension is involved, so there
// is nothing for a driver to withhold. Gated by settings.perftiming:
// at 0 every entry point returns on that single test and no finish,
// timestamp or file write ever happens.
#ifdef _WIN32
static double PTNowMs() {
    static LARGE_INTEGER freq = {0};
    if (freq.QuadPart == 0) QueryPerformanceFrequency(&freq);
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * 1000.0 / (double)freq.QuadPart;
}
#else
static double PTNowMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1.0e6;
}
#endif
static const int PT_WINDOW = 120; // frames per report (~2 s at 60 FPS)
static bool ptAlive = false;
static double ptT0[PT_COUNT];
static double ptSum[PT_COUNT];
static long ptCnt[PT_COUNT];
static int ptFrames = 0;

static void PTReport() {
    double ms[PT_COUNT];
    for (int p = 0; p < PT_COUNT; p++) ms[p] = ptCnt[p] ? ptSum[p] / (double)ptCnt[p] : -1.0;
    char line[512];
    snprintf(line, sizeof(line), "[perftiming] scene=%d renderer=%s quality=%d mapsize=%d frames=%d\n",
             settings.scene, RichActive() ? "Rich" : "Classic", settings.quality, settings.mapsize, ptFrames);
    printf("%s", line);
    FILE* lf = fopen("perftiming.log", "a");
    if (lf) { fputs(line, lf); }
    double maps = 0.0; bool mapsAny = false;
    for (int p = PT_WIDE_CMP; p <= PT_TIGHT_RAW; p++) if (ms[p] >= 0.0) { maps += ms[p]; mapsAny = true; }
    char seg[96];
    const char* names[PT_COUNT] = {"wide-cmp", "wide-raw", "tight-cmp", "tight-raw", "scene", "post", "comp"};
    for (int p = 0; p < PT_COUNT; p++) {
        if (ms[p] >= 0.0) snprintf(seg, sizeof(seg), "  %s %.3f ms (n=%ld)\n", names[p], ms[p], ptCnt[p]);
        else snprintf(seg, sizeof(seg), "  %s n/a\n", names[p]);
        printf("%s", seg);
        if (lf) fputs(seg, lf);
    }
    if (mapsAny && ms[PT_SCENE] >= 0.0) {
        snprintf(seg, sizeof(seg), "  maps-total %.3f ms | scene-visible %.3f ms\n", maps, ms[PT_SCENE] - maps);
        printf("%s", seg);
        if (lf) fputs(seg, lf);
    }
    if (g_cullTested > 0) { // the culling window's own account - tests run once per caster call, so at High each tight item is tested twice per frame (comparison + raw twin)
        snprintf(seg, sizeof(seg), "  cull: tested %llu skipped %llu (%.0f%%)\n", g_cullTested, g_cullSkipped, 100.0 * (double)g_cullSkipped / (double)g_cullTested);
        printf("%s", seg);
        if (lf) fputs(seg, lf);
        g_cullTested = 0; g_cullSkipped = 0;
    }
    {
        unsigned long long c0Miss = g_c0MissFirst + g_c0MissBoard + g_c0MissAnim + g_c0MissConfig + g_c0MissOver + g_c0MissRes;
        if (g_c0Hits > 0 || c0Miss > 0) { // the scene-0 cache's own account, with the invalidation reason for every miss - a stale shadow is tracked down by WHY the cache missed, not by hit counts alone
            char seg2[224];
            snprintf(seg2, sizeof(seg2), "  scene0 cache: hits %llu miss %llu (first %llu board %llu anim %llu config %llu overwritten %llu resource %llu)\n",
                     g_c0Hits, c0Miss, g_c0MissFirst, g_c0MissBoard, g_c0MissAnim, g_c0MissConfig, g_c0MissOver, g_c0MissRes);
            printf("%s", seg2);
            if (lf) fputs(seg2, lf);
            g_c0Hits = 0; g_c0MissFirst = 0; g_c0MissBoard = 0; g_c0MissAnim = 0; g_c0MissConfig = 0; g_c0MissOver = 0; g_c0MissRes = 0;
        }
    }
    fflush(stdout);
    if (lf) fclose(lf);
    for (int p = 0; p < PT_COUNT; p++) { ptSum[p] = 0.0; ptCnt[p] = 0; }
    ptFrames = 0;
}

void PerfTimerFrameBegin() {
    if (settings.perftiming == 0) return;
    if (!ptAlive) { // the proof-of-life line: if this reaches the log, the gate, the settings load and the frame loop are all confirmed working on the machine under test - whatever happens later is the timing path's own story
        ptAlive = true;
        FILE* lf = fopen("perftiming.log", "a");
        if (lf) { fputs("[perftiming] profiler active (CPU timing, glFinish-bracketed)\n", lf); fclose(lf); }
        printf("[perftiming] profiler active (CPU timing, glFinish-bracketed)\n");
        fflush(stdout);
    }
    if (ptFrames >= PT_WINDOW) PTReport();
}

void PerfTimerBegin(int pass) {
    if (settings.perftiming == 0) return;
    glFinish(); // drain everything submitted so far: the span that follows is this segment's own work
    ptT0[pass] = PTNowMs();
}
void PerfTimerEnd(int pass) {
    if (settings.perftiming == 0) return;
    glFinish(); // wait for this segment's work to complete on the GPU
    double dt = PTNowMs() - ptT0[pass];
    if (dt >= 0.0 && dt < 1000.0) { ptSum[pass] += dt; ptCnt[pass]++; } // >=1 s: an interrupted frame, not a measurement
}

void PerfTimerFrameEnd() {
    if (settings.perftiming == 0) return;
    ptFrames++;
}
static void RenderShadowMapEx(void (*casters)(), const ShadowMapConfig& mc, GLuint fbo, GLuint rawFbo, float* outM, bool primary, float* corrOut) {
    float lx = liveLightPos[0] * 2.0f, ly = liveLightPos[1] * 2.0f, lz = liveLightPos[2] * 2.0f;
    GLint vp[4];
    glGetIntegerv(GL_VIEWPORT, vp);
    GLint fboIn = SMIncomingFbo(); // restored at the end instead of a hard bind to 0 - a shadow pass inside the HDR world render must return to the world target
    PerfTimerBegin(primary ? PT_WIDE_CMP : PT_TIGHT_CMP); // the comparison-map pass (bind + clear + casters)
    if (!primary && settings.culltight == 1) { // arm the tight-cascade cull box with this cascade's own volume - both caster renders inside this call (comparison + raw twin) share the arming, and it is cleared at the end of the call, before any visible drawing
        g_cullArmed = true; g_cullHalf = mc.half; g_cullNear = mc.nearP; g_cullFar = mc.farP;
    }
    pBindFramebuffer(GL_FRAMEBUFFER_SM, fbo);
    glViewport(0, 0, smBuiltSize, smBuiltSize);
    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(-mc.half, mc.half, -mc.half, mc.half, mc.nearP, mc.farP);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();
    gluLookAt(lx, ly, lz, 0, 0, 0, 0, 1, 0);
    float P[16], V[16], PV[16], M[16];
    glGetFloatv(GL_PROJECTION_MATRIX, P);
    glGetFloatv(GL_MODELVIEW_MATRIX, V);
    {   // snap the light's view to the map's texel grid - a swaying
        // lamp or a circling moon otherwise drags every texel boundary
        // across the surfaces and the shadows boil; snapped, the map
        // is stable under small light motion. The snap policy is
        // investigable: snapmode forces a mode (0 off, 1 snap, 2 snap
        // + sub-texel correction); -1 keeps the config table's
        // policy. Mode 2 records the discarded fraction (in UV units)
        // so the shader can sample at the true position while the
        // map's texel content stays stable.
        int snapEff = settings.snapmode >= 0 ? settings.snapmode : (mc.snap ? 1 : 0);
        if (corrOut) { corrOut[0] = 0.0f; corrOut[1] = 0.0f; }
        if (snapEff >= 1) {
            float texelWorld = 2.0f * mc.half / (float)smBuiltSize;
            float fx = V[12] / texelWorld, fy = V[13] / texelWorld;
            V[12] = floorf(fx + 0.5f) * texelWorld;
            V[13] = floorf(fy + 0.5f) * texelWorld;
            if (snapEff == 2 && corrOut) {
                corrOut[0] = (fx - floorf(fx + 0.5f)) / (float)smBuiltSize;
                corrOut[1] = (fy - floorf(fy + 0.5f)) / (float)smBuiltSize;
            }
            glLoadMatrixf(V);
        }
    }
    MatMul4(PV, P, V);
    const float bias[16] = {0.5f, 0, 0, 0, 0, 0.5f, 0, 0, 0, 0, 0.5f, 0, 0.5f, 0.5f, 0.5f, 1.0f};
    MatMul4(M, bias, PV);
    memcpy(outM, M, sizeof(M));
    if (primary) { // Classic's texgen planes track the wide map only
        for (int r = 0; r < 4; r++) {
            smPlanes[r][0] = M[r];
            smPlanes[r][1] = M[r + 4];
            smPlanes[r][2] = M[r + 8];
            smPlanes[r][3] = M[r + 12];
        }
    }
    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_POLYGON_BIT);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(2.0f, 4.0f);
    glClear(GL_DEPTH_BUFFER_BIT);
    g_roomShadowPass = true;
    casters();
    g_roomShadowPass = false;
    glPopAttrib();
    PerfTimerEnd(primary ? PT_WIDE_CMP : PT_TIGHT_CMP);
    if (rawFbo != 0) { // the raw-depth twin of the comparison map - PCSS reads true blocker depths from it
        PerfTimerBegin(primary ? PT_WIDE_RAW : PT_TIGHT_RAW); // the raw-depth twin pass (whichever way the twin is produced, the segment still prices it)
        bool blitted = false;
        if (pBlitFramebuffer && smBlitOK && smBlitCapable) {
            // copy the depths instead of rendering the casters a
            // second time. The comparison pass has just stored the
            // final depths in fbo - polygon offset already applied at
            // rasterisation - and the twin's texture shares its format
            // and size, so a depth blit reproduces the re-render's
            // contents exactly. Both framebuffer bindings are saved
            // and restored: the shadow passes run inside the HDR world
            // render and must hand back the bindings they found.
            while (glGetError() != GL_NO_ERROR) {} // drain: the check below must price THIS blit, not an older error
            GLint readIn = 0, drawIn = 0;
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING_SM, &readIn);
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING_SM, &drawIn);
            pBindFramebuffer(GL_READ_FRAMEBUFFER_SM, fbo);
            pBindFramebuffer(GL_DRAW_FRAMEBUFFER_SM, rawFbo);
            pBlitFramebuffer(0, 0, settings.mapsize, settings.mapsize,
                             0, 0, settings.mapsize, settings.mapsize,
                             GL_DEPTH_BUFFER_BIT, GL_NEAREST);
            pBindFramebuffer(GL_READ_FRAMEBUFFER_SM, (GLuint)readIn);
            pBindFramebuffer(GL_DRAW_FRAMEBUFFER_SM, (GLuint)drawIn);
            blitted = glGetError() == GL_NO_ERROR;
            if (!blitted) smBlitOK = false; // unexpected on this driver: never blit again, and fall through to the re-render for THIS frame too
        }
        if (!blitted) {
            // the twin re-render - the fallback when no blit entry
            // point exists or a blit has failed: the identical casters
            // from the identical (possibly snapped) viewpoint, only
            // the target changes (the matrices are still loaded)
            pBindFramebuffer(GL_FRAMEBUFFER_SM, rawFbo);
            glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_POLYGON_BIT);
            glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
            glDisable(GL_LIGHTING);
            glDisable(GL_TEXTURE_2D);
            glEnable(GL_POLYGON_OFFSET_FILL);
            glPolygonOffset(2.0f, 4.0f);
            glClear(GL_DEPTH_BUFFER_BIT);
            g_roomShadowPass = true;
            casters();
            g_roomShadowPass = false;
            glPopAttrib();
        }
        PerfTimerEnd(primary ? PT_WIDE_RAW : PT_TIGHT_RAW);
    }
    glMatrixMode(GL_MODELVIEW);
    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);
    pBindFramebuffer(GL_FRAMEBUFFER_SM, (GLuint)fboIn); // restore the incoming binding (0 today)
    glViewport(vp[0], vp[1], vp[2], vp[3]);
    g_cullArmed = false; // disarmed before any visible drawing can happen
}

// the effective shadow-resource state, for the benchmark's CSV.
// Mirrors the render path's own conditions exactly: the raw twins
// exist per texture, their shared build verdict is smRawOK, and
// PCSS is active precisely when RenderShadowMap's raw gate
// (Rich + quality >= 1 + smRawOK) hands the shader a raw texture.
void ShadowResourceState(int* wideOk, int* tightOk, int* rawWideOk, int* rawTightOk, int* pcssActive) {
    *wideOk = smOK ? 1 : 0;
    *tightOk = smTightOK ? 1 : 0;
    *rawWideOk = (smRawOK && smRawTex != 0) ? 1 : 0;
    *rawTightOk = (smRawOK && smRawTex2 != 0) ? 1 : 0;
    *pcssActive = (RichActive() && settings.quality >= 1 && smRawOK && smRawTex != 0) ? 1 : 0;
}

static void RenderShadowMap(void (*casters)(), const ShadowConfig& cfg, bool cacheable) {
    float corrW[2] = {0.0f, 0.0f}, corrT[2] = {0.0f, 0.0f};
    // the Rich tier policy - Low runs the probe heuristic on the
    // wide map alone (no raw twins rendered), Medium runs true PCSS
    // on the wide map alone, High adds the tight cascade. Below High
    // the shader is handed the wide map as its own second cascade,
    // which makes the cascade blend a no-op.
    bool rich = RichActive();
    bool useTight = rich && settings.quality == 2 && smTightOK && cfg.tight.half < cfg.wide.half; // scene 0's identical cascades render once - the shader receives the wide map as its own second cascade, as below High
    bool raw = rich && settings.quality >= 1 && smRawOK; // the raw twins render only for Rich (Classic never samples them)
    // the scene-0 cache decision. Only the kind==0 caller passes
    // cacheable, and only in Rich - Classic scene 0 has no map to
    // cache. The transient check runs BEFORE the board comparison on
    // purpose: the board already shows a move's destination while
    // its piece is
    // still travelling, and capFlight (0.6 s) outlives anim (<= 0.45 s),
    // so the animation flags are the operative invalidation during play.
    bool cacheOn = cacheable && rich; // the scene-0 cache is not a setting - it is simply how scene 0 renders (its snapshot/generation checks below still decide every hit)
    bool transient = anim.active || capFlight.active;
    if (cacheOn) {
        int miss = -1; // 0 first, 1 board, 2 anim, 3 config, 4 overwritten, 5 resource
        if (transient) miss = 2; // transient outranks "first" - once a flight drops the record, classifying later flight frames as "first" would make the anim count lie about how many frames the flight actually invalidated
        else if (!g_c0Valid) miss = 0;
        else if (memcmp(g_c0Board, state.b, sizeof(g_c0Board)) != 0) miss = 1;
        else if (g_c0Quality != settings.quality || g_c0Shadows != settings.shadows || g_c0Mapsize != settings.mapsize || g_c0Snapmode != settings.snapmode || g_c0BuiltSize != smBuiltSize
                 || g_c0LightPos[0] != liveLightPos[0] || g_c0LightPos[1] != liveLightPos[1] || g_c0LightPos[2] != liveLightPos[2]) miss = 3;
        else if (g_c0WriteGen != g_smWriteGen) miss = 4;
        else if (g_c0ResGen != g_smResGen || smTex == 0 || (raw && smRawTex == 0)) miss = 5;
        if (miss < 0) { // a hit: skip BOTH depth renders, but the shader state is still re-activated from the cached copies - RichBegin zeroed it this frame, and smM may since have been overwritten by another scene
            if (transient) g_c0FlightHitViolations++; // the flight invariant asserted where it is decided - the classification above makes this unreachable today, and that is the point: if a future edit ever lets a hit through mid-flight, this counter fires at the decision, not at a timer sample that can miss the flight's last frame
            g_c0Hits++; g_c0HitsTotal++; // the overlay total follows the window counter
            RichShadowUpdate(smTex, g_c0Mat, g_c0BuiltSize, cfg.wide.half, smTex, g_c0Mat, cfg.wide.half, raw ? smRawTex : 0, raw ? smRawTex : 0, g_c0Corr[0], g_c0Corr[1], g_c0Corr[0], g_c0Corr[1], g_c0LightDist);
            return;
        }
        switch (miss) {
            case 0: g_c0MissFirst++; break;
            case 1: g_c0MissBoard++; break;
            case 2: g_c0MissAnim++; break;
            case 3: g_c0MissConfig++; break;
            case 4: g_c0MissOver++; break;
            default: g_c0MissRes++; break;
        }
        g_c0MissTotal++; g_c0LastMiss = miss; g_c0MissWhy[miss]++; // the overlay's account of the same decision, and the per-reason cumulative
        if (transient) g_c0Valid = false; // a mid-flight render is never recorded - its moving piece hangs in the air, and no later frame may be served it
    }
    g_smWriteGen++; g_smWritesTotal++; // an actual render into the shared textures follows - every cached map recorded earlier is now stale, this scene's included; the total follows for the test driver
    RenderShadowMapEx(casters, cfg.wide, smFbo, raw ? smRawFbo : 0, smM, true, corrW);
    if (rich) {
        if (useTight) RenderShadowMapEx(casters, cfg.tight, smFbo2, raw ? smRawFbo2 : 0, smM2, false, corrT); // the tight cascade - a second map hugging the board at the same resolution
        float lightDist = sqrtf(liveLightPos[0] * liveLightPos[0] + liveLightPos[1] * liveLightPos[1] + liveLightPos[2] * liveLightPos[2]); // the shadow camera sits at twice the light position, so map depths are offset by exactly this much from the true light
        RichShadowUpdate(smTex, smM, smBuiltSize, cfg.wide.half, useTight ? smTex2 : smTex, useTight ? smM2 : smM, useTight ? cfg.tight.half : cfg.wide.half, raw ? smRawTex : 0, (raw && useTight) ? smRawTex2 : (raw ? smRawTex : 0), corrW[0], corrW[1], useTight ? corrT[0] : corrW[0], useTight ? corrT[1] : corrW[1], lightDist);
        if (cacheOn && !transient) { // record the map just rendered, with everything it is a function of
            memcpy(g_c0Board, state.b, sizeof(g_c0Board));
            g_c0Quality = settings.quality; g_c0Shadows = settings.shadows; g_c0Mapsize = settings.mapsize; g_c0Snapmode = settings.snapmode; g_c0BuiltSize = smBuiltSize;
            g_c0WriteGen = g_smWriteGen; g_c0ResGen = g_smResGen;
            memcpy(g_c0Mat, smM, sizeof(g_c0Mat));
            g_c0Corr[0] = corrW[0]; g_c0Corr[1] = corrW[1];
            g_c0LightDist = lightDist;
            g_c0LightPos[0] = liveLightPos[0]; g_c0LightPos[1] = liveLightPos[1]; g_c0LightPos[2] = liveLightPos[2];
            g_c0Valid = true;
        }
    }
}

static void ShadowMapUnitOff() {
    pActiveTexture(GL_TEXTURE1);
    glDisable(GL_TEXTURE_GEN_S);
    glDisable(GL_TEXTURE_GEN_T);
    glDisable(GL_TEXTURE_GEN_R);
    glDisable(GL_TEXTURE_GEN_Q);
    glDisable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    glBindTexture(GL_TEXTURE_2D, 0);
    pActiveTexture(GL_TEXTURE0);
}

// the receivers (lawn and slab top) are redrawn with the compare
// result as a greyscale and a multiply blend, so the shade darkens
// what is already drawn by exactly the shadow strength - the
// texture chain alone cannot multiply by a remapped compare value
static void ShadowMapBegin(float strength) {
    pActiveTexture(GL_TEXTURE1);
    glEnable(GL_TEXTURE_2D);
    glBindTexture(GL_TEXTURE_2D, smTex);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_COMBINE);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_RGB, GL_INTERPOLATE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_RGB, GL_TEXTURE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE1_RGB, GL_CONSTANT);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE2_RGB, GL_CONSTANT);
    glTexEnvi(GL_TEXTURE_ENV, GL_COMBINE_ALPHA, GL_REPLACE);
    glTexEnvi(GL_TEXTURE_ENV, GL_SOURCE0_ALPHA, GL_PREVIOUS);
    float ec[4] = {1.0f, 1.0f, 1.0f, strength};
    glTexEnvfv(GL_TEXTURE_ENV, GL_TEXTURE_ENV_COLOR, ec);
    glEnable(GL_TEXTURE_GEN_S);
    glEnable(GL_TEXTURE_GEN_T);
    glEnable(GL_TEXTURE_GEN_R);
    glEnable(GL_TEXTURE_GEN_Q);
    glTexGeni(GL_S, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_T, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_R, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGeni(GL_Q, GL_TEXTURE_GEN_MODE, GL_OBJECT_LINEAR);
    glTexGenfv(GL_S, GL_OBJECT_PLANE, smPlanes[0]);
    glTexGenfv(GL_T, GL_OBJECT_PLANE, smPlanes[1]);
    glTexGenfv(GL_R, GL_OBJECT_PLANE, smPlanes[2]);
    glTexGenfv(GL_Q, GL_OBJECT_PLANE, smPlanes[3]);
    pActiveTexture(GL_TEXTURE0);
    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_POLYGON_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    ShaderFlat();
    glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    glEnable(GL_BLEND);
    glBlendFunc(GL_ZERO, GL_SRC_COLOR); // framebuffer x shadow value
    glDepthMask(GL_FALSE);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-2.0f, -2.0f);
}

static void ShadowMapQuad(float qx, float qz, float qy) {
    glBegin(GL_QUADS);
        glNormal3f(0, 1, 0);
        glVertex3f(-qx, qy, -qz); glVertex3f(-qx, qy, qz);
        glVertex3f(qx, qy, qz); glVertex3f(qx, qy, -qz);
    glEnd();
}

static void ShadowMapEnd() {
    glPopAttrib();
    ShadowMapUnitOff();
    ShaderLit();
    glEnable(GL_LIGHTING);
}

static void ApplyShadowMap(float strength, float q1x, float q1z, float q1y, float q2x, float q2z, float q2y) {
    ShadowMapBegin(strength);
    ShadowMapQuad(q1x, q1z, q1y); // the ground
    ShadowMapQuad(q2x, q2z, q2y); // the raised surface (slab / rug)
    ShadowMapEnd();
}

// The board is a receiver too, but it is drawn AFTER the scene, so
// its quad cannot live in ApplyShadowMap - the tiles would paint
// over it. The scene branches flag it; the frame loop calls this
// right after DrawBoard. One board-top plane at y 0.02 clears the
// tiles (0.012), the rails (-0.01) and the lip (0.007).
static bool g_boardRecvPending = false;
static float g_boardRecvStrength = 0.5f;

void ApplyBoardShadowMap() {
    if (!g_boardRecvPending) return;
    g_boardRecvPending = false;
    ShadowMapBegin(g_boardRecvStrength);
    ShadowMapQuad(5.3f, 4.6f, 0.02f);
    ShadowMapEnd();
}

static bool StudyMapActive() {
    return settings.scene == 1 && settings.sceneshadow == 1 && InitShadowMap(); // the map answers to its own switch, not to the piece-shadow and detail tiers; Rich renders it too and samples it in the shader
}
// in Rich the Study's furniture shadows come from the map - under
// the receiving policy (flats take the map in full, uprights stay
// slope-gated, contacts stay on) - with the stencil pass kept one
// settings key away (studyshadows=0) until the map passes the owner's
// motion gate. Classic is unchanged: the map serves it whenever it
// initialises.
static bool StudyMapServes() {
    return StudyMapActive() && (!RichActive() || settings.studymap == 1);
}

// the pieces join the Rich shadow maps. The two shadow settings
// keep their separate meanings: scene shadows switch the DRESSING
// casters, the piece setting (Projected) switches the PIECE
// casters - neither turns the other on. Classic never takes this
// path: its piece shadows stay on the stencil pass, permanently.
bool PiecesCastIntoMap() {
    return RichActive() && settings.shadows == 2 && soloIdx < 0 && InitShadowMap();
}
static void (*g_dressingCasters)() = nullptr;
static bool g_dressingOn = false;
static void CastUnified() {
    if (g_dressingOn && g_dressingCasters) g_dressingCasters();
    if (PiecesCastIntoMap()) DrawVisiblePieceSet(); // the same placement sequence the visible draw uses - the pieces, drawn into the map
}
static void RenderSceneMap(void (*dressing)(), bool dressingOn, const ShadowConfig& cfg, bool cacheable = false) {
    g_dressingCasters = dressing;
    g_dressingOn = dressingOn;
    RenderShadowMap(CastUnified, cfg, cacheable);
}

static void CastStudy() { DrawStudyFurniture(true); }
static void CastGarden() { DrawGardenModels(); }

// Midnight's dressing: an ancient temple courtyard - a ring of
// stone columns around the board, architrave beams across the back,
// one broken column and its fallen pieces. Hand-built hard geometry
// in flat stone tones, one list for the lit pass and the shadow-map
// caster pass, tier-aware.
static void DrawTempleColumn(float x, float z, float shaftH, bool broken) {
    const float G = -0.51f;
    SceneBox(x, G + 0.25f, z, 1.7f, 0.5f, 1.7f, 0.46f, 0.45f, 0.50f); // plinth
    glColor3f(0.40f, 0.39f, 0.45f); // shaft
    glPushMatrix();
        glTranslatef(x, G + 0.5f, z);
        glRotatef(-90.0f, 1, 0, 0);
        gluCylinder(gQuad, 0.86, 0.74, shaftH, 14, 1);
        glTranslatef(0, 0, shaftH);
        gluDisk(gQuad, 0.0, 0.74, 14, 1); // cap the shaft - gluCylinder is open-ended, and the broken column's stub showed a hollow tube
    glPopMatrix();
    if (!broken) {
        glPushMatrix();
            glTranslatef(x, G + 0.5f + shaftH, z);
            glRotatef(-90.0f, 1, 0, 0);
            gluCylinder(gQuad, 0.74, 1.06, 0.75, 14, 1); // capital flare
        glPopMatrix();
        SceneBox(x, G + 0.5f + shaftH + 0.75f + 0.18f, z, 1.95f, 0.36f, 1.95f, 0.46f, 0.45f, 0.50f); // abacus
    }
}

static void StoneBeam(float x, float y, float z, float yawDeg) {
    glPushMatrix();
        glTranslatef(x, y, z);
        glRotatef(yawDeg, 0, 1, 0);
        SceneBox(0, 0, 0, 8.8f, 0.8f, 1.5f, 0.44f, 0.43f, 0.48f);
    glPopMatrix();
}

// a brazier's stone: plinth, stem and bowl in the temple's grey -
// pure lit geometry, so it also casts in the moon shadow pass; the
// fire itself is drawn with the scene's glow effects, never here
static void DrawBrazierStone(float x, float z) {
    const float G = -0.51f;
    SceneBox(x, G + 0.25f, z, 1.6f, 0.5f, 1.6f, 0.42f, 0.41f, 0.47f);
    SceneBox(x, G + 0.95f, z, 0.85f, 0.9f, 0.85f, 0.45f, 0.44f, 0.50f);
    glColor3f(0.38f, 0.37f, 0.44f);
    glPushMatrix();
        glTranslatef(x, G + 1.40f, z);
        glRotatef(-90.0f, 1, 0, 0);
        gluCylinder(gQuad, 0.55, 1.05, 0.5, 16, 1);
    glPopMatrix();
}

static void DrawMidnightTemple() {
    const float G = -0.51f;
    const bool full = settings.quality >= 1;
    const bool props = settings.quality == 2;
    glPushAttrib(GL_ENABLE_BIT);
    glDisable(GL_TEXTURE_2D);
    int ncol = settings.quality == 0 ? 6 : 8;
    for (int i = 0; i < ncol; i++) {
        float a = i * (6.28318f / ncol);
        bool broken = (i == 2);
        DrawTempleColumn(10.8f * cosf(a), 10.8f * sinf(a), broken ? 2.6f : 5.8f, broken); // the ring sits close: at 13.5 the columns left the default camera's frame and only a floating shaft segment showed
    }
    if (full) {
        DrawBrazierStone(-8.1f, -3.6f); // two fire bowls flanking the board's far side - the near side sits outside the playing camera's frame
        DrawBrazierStone(8.1f, -3.6f);
        StoneBeam(-3.9f, G + 7.8f, -9.8f, 23.0f); // architrave across the back columns
        StoneBeam(3.9f, G + 7.8f, -9.8f, -23.0f);
        // the broken column's capital, on the ground beside it
        SceneBox(-2.4f, G + 0.55f, 10.2f, 1.6f, 1.1f, 1.6f, 0.44f, 0.43f, 0.48f);
        // a fallen column drum
        glColor3f(0.40f, 0.39f, 0.45f);
        glPushMatrix();
            glTranslatef(7.2f, G + 0.82f, -5.2f);
            glRotatef(35.0f, 0, 1, 0);
            glRotatef(90.0f, 1, 0, 0);
            gluCylinder(gQuad, 0.82, 0.82, 2.4, 14, 1);
            gluDisk(gQuad, 0.0, 0.82, 14, 1); // cap the far end (it read as an open tube from above)
            glTranslatef(0, 0, 2.4f);
            gluDisk(gQuad, 0.0, 0.82, 14, 1); // and the near end
        glPopMatrix();
    }
    if (props) { // rubble
        SceneBox(-8.2f, G + 0.3f, -3.4f, 1.3f, 0.6f, 0.9f, 0.42f, 0.41f, 0.46f);
        SceneBox(5.2f, G + 0.22f, 7.8f, 0.9f, 0.44f, 0.8f, 0.42f, 0.41f, 0.46f);
        SceneBox(-5.6f, G + 0.18f, 7.4f, 0.7f, 0.36f, 0.7f, 0.38f, 0.37f, 0.42f);
    }
    glPopAttrib();
}
static void CastMidnight() { DrawMidnightTemple(); }

static void DrawMidnightSoftShadows() { // the Midnight counterpart of the Garden's decal fallback - one slipped ellipse per column, tracking the circling moon through liveLightPos, so the temple keeps ground shadows when the map cannot initialise
    int ncol = settings.quality == 0 ? 6 : 8;
    for (int i = 0; i < ncol; i++) {
        float a = i * (6.28318f / ncol);
        PlantShadow(10.8f * cosf(a), 10.8f * sinf(a), 0.95f, (i == 2) ? 2.6f : 5.8f, 0.40f);
    }
}

// the Study's own stencil pass, split per receiving surface. The
// furniture casts real projected shadows here - the same stencil
// technique as the pieces: each mark uses a shadow matrix for
// its receiving plane, whether the floor or the raised rug, and
// depth testing is left ON, so a shadow lands only on
// floor/rug the camera can actually see (never on the furniture
// itself or through the table), and the marks are cleared
// afterwards so the piece pass starts clean. The shared pass
// projects once at ground height and paints that single silhouette
// onto both the floor and the raised rug - and under the default
// GL_LESS depth test its floor-height marks are rejected by the
// coplanar floor itself (verified by a paint-the-marks test: the
// shared pass marked ~0 pixels in Rich). Here each surface runs
// its own mark-and-darken cycle at its own height: the marking
// pass uses GL_LEQUAL, so geometry projected exactly onto the
// drawn surface passes its depth test, while real occluders still
// reject whatever they cover; the stencil is cleared between
// surfaces so neither borrows the other's silhouette.
static void StudyMark(float planeY, void (*casters)()) {
    float m[16];
    BuildShadowMatrixY(m, liveLightPos[0], liveLightPos[1], liveLightPos[2], planeY);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL); // coplanar with the receiver: equal depth must pass, or nothing is ever marked
    glDisable(GL_LIGHTING);
    glEnable(GL_STENCIL_TEST);
    glStencilFunc(GL_ALWAYS, 1, 0xff);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    g_roomShadowPass = true;
    glPushMatrix();
        glMultMatrixf(m);
        casters();
    glPopMatrix();
    g_roomShadowPass = false;
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}
static void StudyDarken(float qx, float qz, float qy) {
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    glStencilFunc(GL_EQUAL, 1, 0xff);
    ShaderFlat();
    glColor4f(0.0f, 0.0f, 0.0f, 0.32f);
    glEnable(GL_POLYGON_OFFSET_FILL); // same pull-toward-camera as the shared pass, so the darkening can never z-fight the surface it lies on
    glPolygonOffset(-2.0f, -2.0f);
    glBegin(GL_QUADS);
        glNormal3f(0, 1, 0);
        glVertex3f(-qx, qy, -qz); glVertex3f(-qx, qy, qz);
        glVertex3f(qx, qy, qz); glVertex3f(qx, qy, -qz);
    glEnd();
    ShaderLit();
}
static void StudyGroundShadowPass() {
    const float FY = -4.2f;
    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_STENCIL_BUFFER_BIT | GL_POLYGON_BIT);
    StudyMark(FY, CastStudy);              // project at floor height
    StudyDarken(24.0f, 24.0f, FY + 0.02f); // darken the floor (the part beneath the rug is hidden by the rug itself)
    glClear(GL_STENCIL_BUFFER_BIT);
    StudyMark(FY + 0.185f, CastStudy);     // project at rug height
    StudyDarken(11.8f, 6.9f, FY + 0.185f); // darken the rug, with its own silhouette
    glPopAttrib();
    glClear(GL_STENCIL_BUFFER_BIT);
}

void DrawSceneShadows() {
    if (soloIdx >= 0) return; // every tier - a High-only gate would leave Medium with no Study furniture shadows at all when the map could not initialise
    if (StudyMapServes()) return; // the map serves the Study (Classic always; in Rich too, unless studyshadows=0 selects this stencil pass instead)
    if (settings.scene == 1) { // the Study: floor plane, rug on top - each with its own projection
        StudyGroundShadowPass();
    }
}

// -------------------- drifting motes --------------------
// One soft-particle system for every scene's air: dust in the Study's
// lamplight, pollen over the Garden, dust in the Midnight moonlight.
// Camera-facing triangle fans with a fading rim - no textures, no
// extensions - so the Rich renderer inherits them unchanged.
static float MoteRand(int i, int k) {
    float v = sinf(i * 127.1f + k * 311.7f) * 43758.5453f;
    return v - floorf(v);
}

static void DrawMotes(int count, float cx, float cy, float cz,
                      float hx, float hy, float hz,
                      float r, float g, float b, float alpha, float size, float t) {
    if (count <= 0) return;
    float m[16]; glGetFloatv(GL_MODELVIEW_MATRIX, m);
    float rx = m[0], ry = m[4], rz = m[8], ux = m[1], uy = m[5], uz = m[9];
    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    ShaderFlat();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glBegin(GL_TRIANGLES);
    for (int i = 0; i < count; i++) {
        float bx = (MoteRand(i, 1) * 2.0f - 1.0f) * hx;
        float by = (MoteRand(i, 2) * 2.0f - 1.0f) * hy;
        float bz = (MoteRand(i, 3) * 2.0f - 1.0f) * hz;
        float ph = MoteRand(i, 4) * 6.28318f;
        float span = hx * 2.0f; // drift with the air, wrapping inside the volume
        float dx = bx + t * (0.10f + MoteRand(i, 5) * 0.15f);
        dx = dx - floorf((dx + hx) / span) * span;
        float x = cx + dx;
        float y = cy + by + sinf(t * 0.35f + ph) * 0.28f;
        float z = cz + bz + cosf(t * 0.22f + ph * 1.7f) * 0.22f;
        float tw = 0.55f + 0.45f * sinf(t * (0.4f + MoteRand(i, 6) * 0.5f) + ph * 3.0f);
        float edge = (1.0f - fabsf(by) / hy) * 0.6f + 0.4f; // fade toward the volume's ceiling and floor
        float a = alpha * tw * edge;
        float sz = size * (0.7f + MoteRand(i, 7) * 0.6f);
        for (int k = 0; k < 6; k++) {
            float a1 = k / 6.0f * 6.28318f, a2 = (k + 1) / 6.0f * 6.28318f;
            glColor4f(r, g, b, a);
            glVertex3f(x, y, z);
            glColor4f(r, g, b, 0.0f);
            glVertex3f(x + (rx * cosf(a1) + ux * sinf(a1)) * sz, y + (ry * cosf(a1) + uy * sinf(a1)) * sz, z + (rz * cosf(a1) + uz * sinf(a1)) * sz);
            glVertex3f(x + (rx * cosf(a2) + ux * sinf(a2)) * sz, y + (ry * cosf(a2) + uy * sinf(a2)) * sz, z + (rz * cosf(a2) + uz * sinf(a2)) * sz);
        }
    }
    glEnd();
    glPopAttrib();
    ShaderLit(); // the flat flag is a shader uniform, not GL state - glPopAttrib does not restore it, and leaving it set would make every later lit draw (the board frame first) render as flat colour in Rich
}

// a camera-facing additive glow fan: the moon-halo trick as a
// shared helper - bulb halos, the sun, brazier flames all draw with it
static void GlowFan(float x, float y, float z, float radius, float r, float g, float b, float alpha) {
    float m[16]; glGetFloatv(GL_MODELVIEW_MATRIX, m);
    float rx = m[0], ry = m[4], rz = m[8], ux = m[1], uy = m[5], uz = m[9];
    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    ShaderFlat();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glBegin(GL_TRIANGLE_FAN);
        glColor4f(r, g, b, alpha);
        glVertex3f(x, y, z);
        glColor4f(r, g, b, 0.0f);
        for (int i = 0; i <= 20; i++) {
            float a = i / 20.0f * 6.28318f, ca = cosf(a) * radius, sa = sinf(a) * radius;
            glVertex3f(x + rx * ca + ux * sa, y + ry * ca + uy * sa, z + rz * ca + uz * sa);
        }
    glEnd();
    glPopAttrib();
    ShaderLit();
}

// a soft additive pool of light lying on a horizontal surface:
// the bright twin of the soft shadows - one fan, alpha gone at the rim
static void PoolFan(float cx, float cz, float y, float radius, float r, float g, float b, float alpha) {
    glPushAttrib(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_ENABLE_BIT | GL_POLYGON_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    ShaderFlat();
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE);
    glDepthMask(GL_FALSE);
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -1.0f);
    glBegin(GL_TRIANGLE_FAN);
        glColor4f(r, g, b, alpha);
        glNormal3f(0, 1, 0);
        glVertex3f(cx, y, cz);
        glColor4f(r, g, b, 0.0f);
        for (int i = 0; i <= 24; i++) {
            float a = i / 24.0f * 6.28318f;
            glVertex3f(cx + cosf(a) * radius, y, cz + sinf(a) * radius);
        }
    glEnd();
    glPopAttrib();
    ShaderLit();
}

// the Garden's sky: a gradient dome - warm at the horizon, deep
// blue at the zenith - vertex colours only, drawn before the world
// with depth writing off, so the lawn and hedges overdraw it
static void DrawGardenSky() {
    glPushAttrib(GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
    glDisable(GL_LIGHTING);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_FOG);
    glDepthMask(GL_FALSE);
    ShaderFlat();
    const float R = 60.0f;
    const int NA = 24, NE = 6;
    static const float stops[7][4] = { // elevation fraction, r, g, b
        {0.00f, 0.96f, 0.83f, 0.62f},
        {0.06f, 0.83f, 0.82f, 0.78f},
        {0.18f, 0.62f, 0.78f, 0.92f},
        {0.40f, 0.47f, 0.68f, 0.90f},
        {0.65f, 0.36f, 0.58f, 0.88f},
        {0.85f, 0.30f, 0.52f, 0.87f},
        {1.00f, 0.28f, 0.50f, 0.86f}};
    for (int e = 0; e < NE; e++) {
        float y0 = stops[e][0] * R, y1 = stops[e + 1][0] * R;
        float r0 = sqrtf(R * R - y0 * y0), r1 = sqrtf(R * R - y1 * y1);
        glBegin(GL_TRIANGLE_STRIP);
        for (int i = 0; i <= NA; i++) {
            float a = i / (float)NA * 6.28318f, ca = cosf(a), sa = sinf(a);
            glColor3f(stops[e][1], stops[e][2], stops[e][3]);
            glVertex3f(r0 * ca, y0 - 2.0f, r0 * sa);
            glColor3f(stops[e + 1][1], stops[e + 1][2], stops[e + 1][3]);
            glVertex3f(r1 * ca, y1 - 2.0f, r1 * sa);
        }
        glEnd();
    }
    glPopAttrib();
    ShaderLit();
}

// a Garden tree with a breath of wind in it: a sub-half-degree
// tilt around its own base, phased per tree; the shadow passes call
// the same placement, so a tree's shadow sways with the tree
static float g_swayT = 0.0f; // the frame's sway time, captured once in DrawScene - every caster pass and the visible draw share it, so the compare map, the raw map and the second cascade can never hold different tree poses
static void PlaceTreeSway(const RoomModel& m, float x, float z, float yawDeg, float s, float phase) {
    float t = g_swayT;
    float tx = 0.38f * sinf(t * 0.55f + phase);
    float tz = 0.30f * sinf(t * 0.42f + phase * 1.7f + 1.1f);
    glPushMatrix();
        glTranslatef(x, -0.51f, z);
        glRotatef(tx, 1, 0, 0);
        glRotatef(tz, 0, 0, 1);
        PlaceRoomModelC(m, 0, 0, 0, yawDeg, s);
    glPopMatrix();
}

void DrawScene() {
    g_swayT = SceneAnimSeconds(); // one sway time for the whole frame, read through the scene-animation clock (frozen at phase 0 in benchmark mode)
    const SceneDef& sc = SCENES[settings.scene];
    if (sc.kind == 0) { // no dressing to cast - but Rich piece shadows still need their board-only map (row 0 of the table)
        if (PiecesCastIntoMap()) RenderSceneMap(nullptr, false, CurrentShadowCfg(), true); // the one cacheable caller - scene 0's map is pieces-only under a static light
        return;
    }
    if (sc.kind == 1) { // The Study: a real room dressed from the Kenney stylised kit - flat colours, no textures to smear
        if (soloIdx >= 0) { DrawSoloStage(); return; }
        bool useMap = StudyMapServes(); // the map serves the Study in both renderers (in Rich, unless the owner flips studyshadows=0 back to the stencil A/B path)
        if (useMap || PiecesCastIntoMap()) RenderSceneMap(CastStudy, useMap, CurrentShadowCfg()); // the map also renders when only the pieces need it (scene shadows off, Projected on) - dressing casters then stay out
        const float FY = -4.2f;          // the room floor
        const float TT = -0.516f;        // the table top the board rests on
        float lx = liveLightPos[0], ly = liveLightPos[1], lz = liveLightPos[2];
        GLuint floorTex = (boardTex != 0) ? boardTex : woodDarkTex;
        SceneFloorTex(-50, -50, 50, 50, FY, floorTex, 6.0f, 0.60f, 0.52f, 0.45f);
        // the rug under the table (kit model, flat colours)
        PlaceRoomModelC(rmKRug, 0, FY + 0.02f, 0, 0, 15.0f);
        // walls at +-24 (at +-34 the room was a cavern) + wainscot
        SceneWallAt(0, -24, 0, 50, 18, FY, 0.16f, 0.11f, 0.07f);
        SceneWallAt(0, 24, 180, 50, 18, FY, 0.13f, 0.09f, 0.06f);
        SceneWallAt(-24, 0, 90, 50, 18, FY, 0.15f, 0.10f, 0.065f);
        SceneWallAt(24, 0, -90, 50, 18, FY, 0.15f, 0.10f, 0.065f);
        glColor3f(0.28f, 0.18f, 0.10f);
        TexBox(0, FY + 1.1f, -23.85f, 48, 2.2f, 0.3f, 8, 1);
        TexBox(0, FY + 1.1f, 23.85f, 48, 2.2f, 0.3f, 8, 1);
        TexBox(-23.85f, FY + 1.1f, 0, 0.3f, 2.2f, 48, 8, 1);
        TexBox(23.85f, FY + 1.1f, 0, 0.3f, 2.2f, 48, 8, 1);
        if (settings.quality >= 1) { // the reading corner's floor lamp is a real second light: warm and short-reached - at the chair it is strong, at the board 30 units away it has faded to nothing. Set before the furniture draws so they catch it; main() disables LIGHT1 every frame, so no other scene can inherit it
            float l1p[4] = {-21.5f, FY + 7.6f, 20.8f, 1.0f};
            glLightfv(GL_LIGHT1, GL_POSITION, l1p);
            float l1d[4] = {1.0f, 0.72f, 0.42f, 1.0f};
            glLightfv(GL_LIGHT1, GL_DIFFUSE, l1d);
            float l1s[4] = {0.50f, 0.38f, 0.22f, 1.0f};
            glLightfv(GL_LIGHT1, GL_SPECULAR, l1s);
            float l1z[4] = {0.0f, 0.0f, 0.0f, 1.0f};
            glLightfv(GL_LIGHT1, GL_AMBIENT, l1z); // no ambient: a light's ambient is not distance-faded in this pipeline and would lift the whole room
            glLightf(GL_LIGHT1, GL_CONSTANT_ATTENUATION, 1.0f);
            glLightf(GL_LIGHT1, GL_LINEAR_ATTENUATION, 0.055f);
            glLightf(GL_LIGHT1, GL_QUADRATIC_ATTENUATION, 0.011f);
            glEnable(GL_LIGHT1);
        }
        g_suppressContacts = useMap && !RichActive(); // suppression is the CLASSIC map's job (it replaces the contacts' grounding there); Rich keeps contacts as a permanent layer - keying this on useMap alone would silently kill them the moment Rich took the map
        DrawStudyFurniture(false);
        g_suppressContacts = false;

        // THE light source: the kit's ceiling lamp hangs so the bulb
        // sphere sits inside its shade at liveLightPos - the same point
        // the lighting and the projected piece shadows are computed
        // from - and sways with it
        glColor3f(0.10f, 0.10f, 0.10f);
        TexBox(lx, (ly + 2.1f + 13.8f) / 2, lz, 0.05f, 13.8f - (ly + 2.1f), 0.05f, 1, 1);
        PlaceRoomModelC(rmKCeiling, lx, ly - 0.2f, lz, 0, 10.0f);
        glDisable(GL_LIGHTING);
        ShaderFlat();
        glColor3f(1.0f, 0.92f, 0.70f);
        glPushMatrix();
            glTranslatef(lx, ly, lz);
            glutSolidSphere(0.30, 14, 10);
        glPopMatrix();
        { // the bulb's glow: a soft halo at the light's own position, the moon-halo trick at lamp scale, so the light reads as a source
            float m[16]; glGetFloatv(GL_MODELVIEW_MATRIX, m);
            float rx = m[0], ry = m[4], rz = m[8], ux = m[1], uy = m[5], uz = m[9];
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE); glDepthMask(GL_FALSE);
            glBegin(GL_TRIANGLE_FAN);
                glColor4f(1.0f, 0.86f, 0.58f, 0.20f);
                glVertex3f(lx, ly, lz);
                glColor4f(1.0f, 0.86f, 0.58f, 0.0f);
                for (int i = 0; i <= 20; i++) {
                    float a = i / 20.0f * 6.28318f, ca = cosf(a) * 1.7f, sa = sinf(a) * 1.7f;
                    glVertex3f(lx + rx * ca + ux * sa, ly + ry * ca + uy * sa, lz + rz * ca + uz * sa);
                }
            glEnd();
            glDepthMask(GL_TRUE); glDisable(GL_BLEND);
        }
        if (settings.quality >= 1) { // the floor lamp's own glow, and the pool it throws on the floorboards: the floor is a single quad, so per-vertex light could never pool on it - the decal is the pool, while the real GL_LIGHT1 above lights the chair, table and lamp themselves
            GlowFan(-21.5f, FY + 7.6f, 20.8f, 1.15f, 1.0f, 0.80f, 0.50f, 0.17f);
            PoolFan(-21.5f, 20.8f, FY + 0.03f, 6.8f, 1.0f, 0.72f, 0.40f, 0.10f);
        }
        ShaderLit();
        glEnable(GL_LIGHTING);
        if (useMap && !RichActive()) { ApplyShadowMap(0.50f, 24.0f, 24.0f, FY + 0.02f, 11.8f, 6.9f, FY + 0.185f); g_boardRecvPending = true; g_boardRecvStrength = 0.50f; } // in Rich the shader does this job
        DrawMotes(settings.quality == 2 ? 130 : settings.quality == 1 ? 65 : 0,
                  lx, ly - 1.3f, lz, 3.4f, 2.6f, 3.4f,
                  1.0f, 0.90f, 0.70f, 0.16f, 0.055f, SceneAnimSeconds()); // dust hanging in the lamplight, swaying with the lamp
    } else if (sc.kind == 2) { // The Garden: real lawn, a stone slab, hedges, fuller trees, flowers
        bool useMap = settings.sceneshadow == 1 && InitShadowMap(); // Rich included
        if (useMap || PiecesCastIntoMap()) RenderSceneMap(CastGarden, useMap, CurrentShadowCfg()); // pieces join this map too
        DrawGardenSky(); // a gradient dome instead of the flat clear colour
        { // the sun's glow, sitting at the sun's own fixed direction
            float sl = sqrtf(liveLightPos[0] * liveLightPos[0] + liveLightPos[1] * liveLightPos[1] + liveLightPos[2] * liveLightPos[2]);
            float sx = liveLightPos[0] / sl * 58, sy = liveLightPos[1] / sl * 58, sz = liveLightPos[2] / sl * 58;
            GlowFan(sx, sy, sz, 15.0f, 1.0f, 0.92f, 0.72f, 0.28f);
            GlowFan(sx, sy, sz, 6.0f, 1.0f, 0.97f, 0.85f, 0.35f);
        }
        SceneFloorTex(-70, -70, 70, 70, -0.51f, grassTex, 5.0f, 1.0f, 1.0f, 1.0f);
        if (grainTex != 0) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, grainTex);
            SceneBox(0, -0.61f, 0, 13, 0.24f, 10.5f, 0.66f, 0.66f, 0.63f);
            glDisable(GL_TEXTURE_2D);
        } else {
            SceneBox(0, -0.61f, 0, 13, 0.24f, 10.5f, 0.62f, 0.62f, 0.60f);
        }
        DrawGardenDressing(!useMap && settings.sceneshadow == 1); // the decal fallback serves only when scene shadows are wanted but the map is unavailable
        if (useMap && !RichActive()) { ApplyShadowMap(0.52f, 70.0f, 70.0f, -0.51f, 6.5f, 5.25f, -0.49f); g_boardRecvPending = true; g_boardRecvStrength = 0.52f; } // in Rich the shader does this job
        DrawMotes(settings.quality == 2 ? 160 : settings.quality == 1 ? 80 : 0,
                  0, 1.7f, 0, 11.0f, 1.8f, 11.0f,
                  1.0f, 0.95f, 0.75f, 0.13f, 0.06f, SceneAnimSeconds()); // pollen on the air
    } else if (sc.kind == 3) { // Midnight: an ancient temple courtyard, shadow-mapped from the circling moon
        bool useMap = settings.sceneshadow == 1 && InitShadowMap(); // Rich included
        if (useMap || PiecesCastIntoMap()) RenderSceneMap(CastMidnight, useMap, CurrentShadowCfg()); // pieces join this map too
        SceneFloorTex(-70, -70, 70, 70, -0.51f, grainTex != 0 ? grainTex : grassTex, 7.0f, 0.34f, 0.36f, 0.44f); // the courtyard's stone
        if (grainTex != 0) {
            glEnable(GL_TEXTURE_2D);
            glBindTexture(GL_TEXTURE_2D, grainTex);
            SceneBox(0, -0.61f, 0, 13, 0.24f, 10.5f, 0.36f, 0.39f, 0.46f);
            glDisable(GL_TEXTURE_2D);
        } else {
            SceneBox(0, -0.61f, 0, 13, 0.24f, 10.5f, 0.10f, 0.11f, 0.14f);
        }
        DrawMidnightTemple();
        if (!useMap && settings.sceneshadow == 1) DrawMidnightSoftShadows(); // the decal fallback serves only when scene shadows are wanted but the map is unavailable
        glDisable(GL_LIGHTING);
        ShaderFlat();
        glColor3f(0.90f, 0.93f, 1.0f);
        glPointSize(1.6f);
        glBegin(GL_POINTS);
            for (int i = 0; i < 160; i++) {
                float a = (i * 137.5f) * 0.0174533f;
                float e = 0.15f + 0.75f * ((i * 61) % 100) / 100.0f;
                float r = 55.0f;
                glVertex3f(r * cosf(e) * cosf(a), r * sinf(e), r * cosf(e) * sinf(a));
            }
        glEnd();
        glPointSize(1.0f);
        float ml = sqrtf(liveLightPos[0] * liveLightPos[0] + liveLightPos[1] * liveLightPos[1] + liveLightPos[2] * liveLightPos[2]);
        float mx = liveLightPos[0] / ml * 52, my = liveLightPos[1] / ml * 52, mz = liveLightPos[2] / ml * 52;
        glColor3f(0.90f, 0.94f, 1.0f);
        glPushMatrix();
            glTranslatef(mx, my, mz);
            glutSolidSphere(2.3, 20, 14);
        glPopMatrix();
        { // the moon's halo: one camera-facing fan, alpha falling to the rim
            float m[16]; glGetFloatv(GL_MODELVIEW_MATRIX, m);
            float rx = m[0], ry = m[4], rz = m[8], ux = m[1], uy = m[5], uz = m[9];
            glEnable(GL_BLEND); glBlendFunc(GL_SRC_ALPHA, GL_ONE); glDepthMask(GL_FALSE);
            glBegin(GL_TRIANGLE_FAN);
                glColor4f(0.72f, 0.80f, 1.0f, 0.32f);
                glVertex3f(mx, my, mz);
                glColor4f(0.72f, 0.80f, 1.0f, 0.0f);
                for (int i = 0; i <= 24; i++) {
                    float a = i / 24.0f * 6.28318f, ca = cosf(a) * 11.0f, sa = sinf(a) * 11.0f;
                    glVertex3f(mx + rx * ca + ux * sa, my + ry * ca + uy * sa, mz + rz * ca + uz * sa);
                }
            glEnd();
            glDepthMask(GL_TRUE); glDisable(GL_BLEND);
        }
        ShaderLit();
        if (settings.quality >= 1) { // the braziers' fire: a coal heart, two nested glow fans breathing on a shared flicker, a warm pool on the stone, and a few rising embers - all sprite work, so Rich inherits every bit of it
            float bt = SceneAnimSeconds(); // the scene-animation clock (frozen at phase 0 in benchmark mode)
            const float bx[2] = {-8.1f, 8.1f};
            for (int i = 0; i < 2; i++) {
                float ph = i * 2.4f;
                float fl = 0.82f + 0.28f * sinf(bt * 3.7f + ph) * sinf(bt * 1.9f + ph * 1.7f); // the flicker rates are slowed ~3x (11.0/5.3 read as a distracting strobe, worst through the bloom); depth and base unchanged
                glDisable(GL_LIGHTING);
                ShaderFlat();
                glBegin(GL_TRIANGLE_FAN); // the coal bed: bright heart, dark rim
                    glColor3f(1.0f, 0.45f, 0.13f);
                    glVertex3f(bx[i], -0.51f + 1.88f, -3.6f);
                    glColor3f(0.25f, 0.08f, 0.02f);
                    for (int k = 0; k <= 16; k++) {
                        float a = k / 16.0f * 6.28318f;
                        glVertex3f(bx[i] + cosf(a) * 0.92f, -0.51f + 1.88f, -3.6f + sinf(a) * 0.92f);
                    }
                glEnd();
                ShaderLit();
                GlowFan(bx[i], -0.51f + 2.20f, -3.6f, 1.7f, 1.0f, 0.55f, 0.18f, 0.20f * fl);
                GlowFan(bx[i], -0.51f + 2.55f, -3.6f, 0.85f, 1.0f, 0.78f, 0.42f, 0.36f * fl);
                PoolFan(bx[i], -3.6f, -0.51f + 0.02f, 4.6f, 1.0f, 0.60f, 0.25f, 0.11f * fl);
                DrawMotes(7, bx[i], -0.51f + 2.7f, -3.6f, 0.45f, 0.8f, 0.45f,
                          1.0f, 0.62f, 0.25f, 0.50f, 0.05f, bt); // embers
            }
        }
        glEnable(GL_LIGHTING);
        if (useMap && !RichActive()) { ApplyShadowMap(0.55f, 70.0f, 70.0f, -0.51f, 6.5f, 5.25f, -0.49f); g_boardRecvPending = true; g_boardRecvStrength = 0.55f; } // in Rich the shader does this job
        DrawMotes(settings.quality == 2 ? 90 : settings.quality == 1 ? 45 : 0,
                  0, 2.3f, 0, 9.0f, 2.4f, 9.0f,
                  0.75f, 0.85f, 1.0f, 0.12f, 0.05f, SceneAnimSeconds()); // dust in the moonlight
    }
}

void DrawFrame() {
    RichBindWhite();
    const Theme& th = THEMES[themeIndex];
    bool tex = (settings.quality >= 1);
    GLuint wood = (boardTex != 0) ? boardTex : woodDarkTex;
    // the board's body: an inset plinth, darker than the top
    if (tex) { glEnable(GL_TEXTURE_2D); glBindTexture(GL_TEXTURE_2D, wood); glColor3f(0.52f, 0.50f, 0.48f); }
    else glColor3f(th.frame[0] * 0.7f, th.frame[1] * 0.7f, th.frame[2] * 0.7f);
    TexBox(0, -0.285f, 0, 10.3f, 0.45f, 8.9f, 4, 1);
    // rails: the apron the trays and coordinates live on (top at -0.01)
    if (tex) glColor3f(0.92f, 0.90f, 0.88f);
    else glColor3f(th.frame[0], th.frame[1], th.frame[2]);
    TexBox(-4.68f, -0.035f, 0, 1.24f, 0.05f, 9.2f, 4, 1);
    TexBox(4.68f, -0.035f, 0, 1.24f, 0.05f, 9.2f, 4, 1);
    TexBox(0, -0.035f, -4.3f, 8.12f, 0.05f, 0.6f, 4, 1);
    TexBox(0, -0.035f, 4.3f, 8.12f, 0.05f, 0.6f, 4, 1);
    // a maple inlay line between the squares and the rails
    if (tex) { glBindTexture(GL_TEXTURE_2D, woodLightTex); glColor3f(1.0f, 0.97f, 0.90f); }
    else glColor3f(th.frame[0] * 1.5f, th.frame[1] * 1.5f, th.frame[2] * 1.5f);
    TexBox(-4.045f, -0.031f, 0, 0.07f, 0.058f, 8.16f, 3, 1);
    TexBox(4.045f, -0.031f, 0, 0.07f, 0.058f, 8.16f, 3, 1);
    TexBox(0, -0.031f, -4.045f, 8.16f, 0.058f, 0.07f, 3, 1);
    TexBox(0, -0.031f, 4.045f, 8.16f, 0.058f, 0.07f, 3, 1);
    // a raised lip around the outer edge
    if (tex) { glBindTexture(GL_TEXTURE_2D, wood); glColor3f(1.0f, 0.98f, 0.95f); }
    else glColor3f(th.frame[0] * 1.2f, th.frame[1] * 1.2f, th.frame[2] * 1.2f);
    TexBox(-5.24f, -0.017f, 0, 0.12f, 0.048f, 9.2f, 4, 1);
    TexBox(5.24f, -0.017f, 0, 0.12f, 0.048f, 9.2f, 4, 1);
    TexBox(0, -0.017f, -4.54f, 10.36f, 0.048f, 0.12f, 4, 1);
    TexBox(0, -0.017f, 4.54f, 10.36f, 0.048f, 0.12f, 4, 1);
    if (tex) glDisable(GL_TEXTURE_2D);
}


