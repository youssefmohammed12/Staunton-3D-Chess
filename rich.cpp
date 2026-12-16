// Staunton - rich.cpp
#include "Staunton.h"

// the Code::Blocks MinGW headers stop at GL_TEXTURE4 - guard the
// later tokens the same way (a clean cross-compile here does not
// prove his build; his headers are older)
#ifndef GL_TEXTURE5
#define GL_TEXTURE5 0x84C5
#endif
#ifndef GL_TEXTURE7
#define GL_TEXTURE7 0x84C7
#endif
#ifndef GL_TEXTURE6
#define GL_TEXTURE6 0x84C6
#endif
#ifndef GL_TEXTURE8
#define GL_TEXTURE8 0x84C8
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif

// -------------------- Rich renderer --------------------
// An opt-in GLSL path for the 3D world: per-pixel lighting, normal
// mapping (derivative cotangent frame - no tangents needed), and
// AO / roughness / metalness from the ARM maps Poly Haven ships.
// Geometry, display lists and draw order are untouched; the shader
// only changes how light is computed. Classic stays the default and
// the fallback: if the program fails to build, Rich silently does
// nothing. Colour semantics mirror the fixed pipeline (glColor is
// the material colour, COLOR_MATERIAL style; texture modulates).
static PFNCREATESHADER pCreateShader = 0;
static PFNSHADERSOURCE pShaderSource = 0;
static PFNCOMPILESHADER pCompileShader = 0;
static PFNGETSHADERIV pGetShaderiv = 0;
static PFNGETSHADERINFOLOG pGetShaderInfoLog = 0;
static PFNCREATEPROGRAM pCreateProgram = 0;
static PFNATTACHSHADER pAttachShader = 0;
static PFNLINKPROGRAM pLinkProgram = 0;
static PFNGETPROGRAMIV pGetProgramiv = 0;
static PFNUSEPROGRAM pUseProgram = 0;
static PFNGETUNIFORMLOC pGetUniformLocation = 0;
static PFNUNIFORM1I pUniform1i = 0;
static PFNUNIFORM1F pUniform1f = 0;
static PFNUNIFORM2F pUniform2f = 0;
static PFNUNIFORM3F pUniform3f = 0;
static PFNUNIFORMMATRIX3FV pUniformMatrix3fv = 0;
static PFNUNIFORMMATRIX4FV pUniformMatrix4fv = 0;
PFNACTIVETEX pActiveTexture = 0;
static PFNDELETESHADER pDeleteShader = 0;
static PFNDELETEPROGRAM pDeleteProgram = 0;

static GLuint richProg = 0;
static bool richOK = false;
static GLint uLocTex = -1, uLocNor = -1, uLocArm = -1, uLocFlat = -1,
             uLocFog = -1, uLocUp = -1, uLocLampDir = -1, uLocNorStr = -1,
             uLocEnvMap = -1, uLocEnvIrr = -1, uLocEnvOK = -1, uLocLampW = -1,
             uLocMatte = -1, uLocHasNor = -1, uLocExpo = -1, uLocPost = -1,
             uLocRim = -1, uLocRimPos = -1, uLocRimCol = -1, uLocPieceGain = -1,
             uLocAmb = -1, uLocRough = -1, uLocEnvAmt = -1, uLocIblAmt = -1, uLocIblOK = -1,
             uLocAtten = -1, uLocEnvScale = -1, uLocEnvMaxLod = -1, uLocEnvSize = -1,
             uLocViewRot = -1, uLocViewT = -1,
             uLocShadowMap = -1, uLocShadow = -1, uLocShTexel = -1, uLocShadowMat = -1,
             uLocShBiasW = -1, uLocShPen = -1, uLocShBlend = -1, uLocShGate = -1,
             uLocShadowMap2 = -1, uLocShadow2 = -1, uLocShadowMat2 = -1, uLocShBiasW2 = -1, uLocShPen2 = -1,
             uLocDepthMap = -1, uLocDepthMap2 = -1, uLocShPcss = -1, uLocShDepth = -1, uLocShLight = -1, uLocShHalf = -1, uLocShCorr = -1, uLocShCorr2 = -1, uLocShLightDist = -1;
GLuint richWhiteTex = 0, richFlatNorTex = 0, richDefArmTex = 0;
static GLuint richEnvTex = 0, richEnvIrrTex = 0;
static bool g_postBound = false; // the HDR post target is bound for this frame's world render (set by PostBeginWorld, read by RichBegin for the shader's output mode, cleared by PostComposite) - declared here, the pipeline itself lives below
static int richEnvLevels = 0;      // mip levels in the prefiltered env chain
static int richEnvW = 1024, richEnvH = 512; // the loaded env source dims, carried to the shader fallback as uEnvSize - defaults are the historical source size
static long richPrefilterMs = -1;  // loader convolution time
static bool richLodARB = false;    // GL_ARB_shader_texture_lod present -> absolute texture2DLod in the shader

static const char* RICH_VS =
    "#version 120\n"
    "uniform mat3 uViewInvRot; uniform vec3 uViewT; uniform mat4 uShadowMat; uniform float uShBiasW; uniform mat4 uShadowMat2; uniform float uShBiasW2;\n"
    "varying vec3 vN; varying vec3 vEyePos; varying vec2 vUv;\n"
    "varying vec4 vColor; varying float vFogDepth;\n"
    "varying vec3 vWorldN; varying vec3 vWorldPos;\n"
    "varying vec4 vShCoord;\n"
    "varying vec4 vShCoord2;\n"
    "void main() {\n"
    "    vec4 mv = gl_ModelViewMatrix * gl_Vertex;\n"
    "    vEyePos = mv.xyz; vFogDepth = -mv.z;\n"
    "    vN = gl_NormalMatrix * gl_Normal;\n"
    "    vWorldN = uViewInvRot * vN;\n"
    "    vWorldPos = uViewInvRot * (mv.xyz - uViewT);\n"
    "    vec3 nrmW = normalize(vWorldN);\n"
    "    vec3 lwPos = uViewInvRot * (gl_LightSource[0].position.xyz - uViewT);\n"
    "    float slope = 1.2 + 3.5 * (1.0 - abs(dot(nrmW, normalize(lwPos - vWorldPos))));\n"
    "    vShCoord = uShadowMat * vec4(vWorldPos + nrmW * (uShBiasW * slope), 1.0);\n"
    "    vShCoord2 = uShadowMat2 * vec4(vWorldPos + nrmW * (uShBiasW2 * slope), 1.0);\n"
    "    vUv = gl_MultiTexCoord0.xy;\n"
    "    vColor = gl_Color;\n"
    "    gl_Position = gl_ProjectionMatrix * mv;\n"
    "}\n";

static const char* RICH_FS_BODY = // the version line and the LOD extension are composed at compile time in InitRichRenderer (GL_ARB_shader_texture_lod when present)
    "uniform sampler2D uTex; uniform sampler2D uNor; uniform sampler2D uArm;\n"
    "uniform sampler2D uEnvMap; uniform sampler2D uEnvIrr;\n"
    "uniform sampler2DShadow uShadowMap; uniform float uShadow; uniform vec2 uShTexel; uniform float uShPen; uniform sampler2DShadow uShadowMap2; uniform float uShadow2; uniform float uShPen2; uniform vec2 uShBlend; uniform vec2 uShGate; uniform sampler2D uDepthMap; uniform sampler2D uDepthMap2; uniform float uShPcss; uniform vec2 uShDepth; uniform vec2 uShLight; uniform vec2 uShHalf; uniform vec2 uShCorr; uniform vec2 uShCorr2; uniform float uShLightDist;\n"
    "uniform float uFlat; uniform float uFogOn; uniform float uNorStrength;\n"
    "uniform float uMatte; uniform float uHasNor; uniform float uExpo;\n"
    "uniform float uAmb; uniform float uRough; uniform float uEnvAmt;\n"
    "uniform float uIblAmt;\n" // diffuse image-based lighting gain
    "uniform float uIblOK;\n" // the irradiance texture's own availability - the two uploads can fail independently, so each env term is gated on its own texture
    "uniform float uPost;\n" // output mode - 0 = the original finish in-shader (ACES + gamma); 1 = linear HDR out, the composite applies the curve once at the end
    "uniform float uRim; uniform vec3 uRimPos; uniform vec3 uRimCol;\n" // v1.99.0 (Contrast Brief v4 section 6): the piece rim - strength, eye-space position, linear colour; armed only around the visible piece draw
    "uniform float uPieceGain;\n" // (9 Dec 2026, Garden brightness fix): per-scene exposure for the visible piece draw only, armed by RichRimBegin from RICH_PIECE_GAIN_BY_SCENE; 1.0 everywhere outside the piece window
    "uniform float uAtten; uniform float uEnvScale;\n"
    "uniform float uEnvOK;\n"
    "uniform float uEnvMaxLod;\n" // the prefiltered env chain's LOD range (levels - 1)
    "uniform vec2 uEnvSize;\n" // the env source size in texels - the fallback LOD branch must not hardcode it
    "uniform vec3 uUpEye; uniform vec3 uLampDirEye; uniform vec3 uLampDirW;\n"
    "varying vec3 vN; varying vec3 vEyePos; varying vec2 vUv;\n"
    "varying vec4 vColor; varying float vFogDepth;\n"
    "varying vec3 vWorldN; varying vec3 vWorldPos;\n"
    "varying vec4 vShCoord;\n"
    "varying vec4 vShCoord2;\n"
    "vec3 PerturbNormal(vec3 N, vec3 p, vec2 uv, vec3 mapN) {\n"
    "    vec3 q0 = dFdx(p); vec3 q1 = dFdy(p);\n"
    "    vec2 st0 = dFdx(uv); vec2 st1 = dFdy(uv);\n"
    "    if (dot(st0, st0) + dot(st1, st1) < 1e-10) return N;\n"
    "    vec3 S = normalize(q0 * st1.t - q1 * st0.t);\n"
    "    vec3 T = normalize(-q0 * st1.s + q1 * st0.s);\n"
    "    return normalize(mat3(S, T, N) * mapN);\n"
    "}\n"
    "vec3 EnvColor(vec3 R) {\n"
    "    float up = dot(R, uUpEye) * 0.5 + 0.5;\n"
    "    vec3 c = mix(vec3(0.10, 0.075, 0.055), vec3(0.40, 0.35, 0.28), pow(clamp(up, 0.0, 1.0), 1.4));\n"
    "    return c;\n" // the synthetic lamp lobe that used to be added here is gone - the GGX direct term answers for the lamp now (a controlled comparison showed it added almost nothing on top: 916 px)
    "}\n"
    "vec2 EnvUV(vec3 d) {\n"
    "    return vec2(atan(d.z, d.x) * 0.15915494 + 0.5,\n"
    "                acos(clamp(d.y, -1.0, 1.0)) * 0.31830989);\n"
    "}\n"
    "vec2 EnvBRDFApprox(float roughness, float NdotV) {\n" // the Karis two-factor fit, verbatim - it embodies its own IBL geometry convention and is used as fitted, never re-derived from the direct term
    "    vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);\n"
    "    vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);\n"
    "    vec4 r = roughness * c0 + c1;\n"
    "    float a004 = min(r.x * r.x, exp2(-9.28 * NdotV)) * r.x + r.y;\n"
    "    return vec2(-1.04, 1.04) * a004 + r.zw;\n"
    "}\n"
    "vec3 EnvPrefiltered(vec3 wR, float rough) {\n" // samples the GGX-prefiltered mip chain (built in the loader); the decode matches the prefilter's storage convention
    "    vec3 d = normalize(wR);\n"
    "    vec2 uv = EnvUV(d);\n"
    "    float lod = rough * uEnvMaxLod;\n"
    "#if STAUNTON_LOD_OK\n"
    "    vec3 c = texture2DLod(uEnvMap, uv, lod).rgb;\n" // absolute LOD via GL_ARB_shader_texture_lod (desktop extension; the GLES GL_EXT variant is absent on these renderers - verified on the builder)
    "#else\n"
    "    vec2 sx = dFdx(uv) * uEnvSize;\n" // fallback: texture2D bias ADDS to the implicit LOD in GLSL 1.20, so subtract the footprint estimate (uEnvSize carries the loaded source size)
    "    vec2 sy = dFdy(uv) * uEnvSize;\n"
    "    float rho = max(dot(sx, sx), dot(sy, sy));\n"
    "    float implicit = 0.5 * log2(max(rho, 1.0));\n"
    "    vec3 c = texture2D(uEnvMap, uv, lod - implicit).rgb;\n"
    "#endif\n"
    "    vec3 e = pow(c, vec3(2.2)) * 1.6;\n"
    "    return e;\n" // no synthetic lamp lobe here either - see EnvColor
    "}\n"
    "vec3 SpecGGX(vec3 N, vec3 V, vec3 L, float rough, vec3 F0, out vec3 Fout) {\n" // one microfacet BRDF for both direct lights - GGX distribution, Schlick-GGX geometry (k = (r+1)^2/8, the direct-light convention), Schlick Fresnel; returns f_spec, the caller multiplies N.L and its own plumbing
    "    vec3 H = normalize(L + V + vec3(1e-5));\n"
    "    float ndv = clamp(dot(N, V), 0.0, 1.0);\n" // the dots of unit vectors are clamped BOTH ways - fp32 rounding can push dot(V, H) a hair past 1.0 near the highlight centre, and pow(1.0 - vdh, 5.0) with a negative base is undefined in GLSL (it returned NaN on the owner's driver - 36 NaN texels at the board centre)
    "    float ndl = clamp(dot(N, L), 0.0, 1.0);\n"
    "    float ndh = clamp(dot(N, H), 0.0, 1.0);\n"
    "    float vdh = clamp(dot(V, H), 0.0, 1.0);\n"
    "    float a = rough * rough;\n"
    "    float a2 = a * a;\n"
    "    float den = ndh * ndh * (a2 - 1.0) + 1.0;\n"
    "    float D = a2 / (3.14159265 * den * den);\n"
    "    float k = (rough + 1.0) * (rough + 1.0) * 0.125;\n"
    "    float G = (ndv / max(ndv * (1.0 - k) + k, 1e-4)) * (ndl / max(ndl * (1.0 - k) + k, 1e-4));\n"
    "    vec3 F = F0 + (1.0 - F0) * pow(1.0 - vdh, 5.0);\n"
    "    Fout = F;\n"
    "    if (ndl <= 0.0 || ndv <= 0.0) return vec3(0.0);\n"
    "    return (D * G) * F / max(4.0 * ndv * ndl, 1e-4);\n"
    "}\n"
    "vec3 ACES(vec3 x) {\n"
    "    return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0);\n"
    "}\n"
    "void main() {\n"
    "    vec4 outCol;\n"
    "    if (uFlat > 0.5) {\n"
    "        outCol = vColor;\n"
    "        if (uPost > 0.5) outCol.rgb = pow(outCol.rgb, vec3(2.2));\n" // flat colours (glow markers, shadow quads, the bulb, contact shadows) are display values - in post mode they enter the HDR target linear, and the fog colour converts with them so the mix happens in one space
    "        if (uFogOn > 0.5) {\n"
    "            float f = 1.0 - exp(-gl_Fog.density * gl_Fog.density * vFogDepth * vFogDepth);\n"
    "            vec3 fogC = (uPost > 0.5) ? pow(gl_Fog.color.rgb, vec3(2.2)) : gl_Fog.color.rgb;\n"
    "            outCol.rgb = mix(outCol.rgb, fogC, clamp(f, 0.0, 1.0));\n"
    "        }\n"
    "    } else {\n"
    "        vec3 N = normalize(vN);\n"
    "        vec3 mapN = texture2D(uNor, vUv).rgb * 2.0 - 1.0;\n"
    "        mapN.xy *= uNorStrength;\n"
    "        if (uHasNor > 0.5 && dot(mapN, mapN) > 0.001) N = PerturbNormal(N, vEyePos, vUv, normalize(mapN));\n"
    "        vec4 arm = texture2D(uArm, vUv);\n"
    "        float ao = mix(0.35, 1.0, arm.r);\n"
    "        float rough = uMatte > 0.5 ? 0.92 : (uRough >= 0.0 ? uRough : clamp(arm.g, 0.05, 1.0));\n"
    "        float metal = arm.b;\n"
    "        vec3 alb = pow(texture2D(uTex, vUv).rgb * vColor.rgb, vec3(2.2));\n"
    "        vec3 V = normalize(-vEyePos);\n"
    "        vec3 Lp = gl_LightSource[0].position.xyz;\n"
    "        vec3 Lv = Lp - vEyePos;\n"
    "        float ld = length(Lv);\n"
    "        vec3 L = Lv / max(ld, 0.001);\n"
    "        float att0 = 1.0 / (1.0 + uAtten * ld);\n"
    "        vec3 H = normalize(L + V);\n"
    "        float ndl = max(dot(N, L), 0.0);\n"
    "        vec3 wN = normalize(vWorldN);\n"
    "        vec3 wV = normalize(-vWorldPos);\n"
    "        vec3 wR = reflect(-wV, wN);\n"
    "        vec3 diff0 = pow(gl_LightSource[0].diffuse.rgb, vec3(2.2));\n"
    "        vec3 amb = pow(gl_LightSource[0].ambient.rgb, vec3(2.2)) * uAmb + diff0 * 0.12;\n"
    "        vec3 col = alb * amb * ao;\n"
        "        float shGate = smoothstep(uShGate.x, uShGate.y, abs(normalize(vWorldN).y));\n" // the receiver gate is evaluated FIRST, and the whole shadow block below runs only where the gate is nonzero - where it is zero the final mix discards shf anyway (mix(1.0, shf, 0.0) == 1.0 == the initialised shf), so the samples are pure waste on near-vertical surfaces. No epsilon, no approximation: smoothstep is exactly 0 at and below its lower edge
    "        float shf = 1.0;\n"
    "        if (shGate > 0.0 && uShadow > 0.5 && vShCoord.w > 0.0) {\n"
    "            vec2 pk[12];\n"
    "            pk[0] = vec2(-0.94, -0.40); pk[1] = vec2(0.94, 0.40); pk[2] = vec2(-0.66, 0.54); pk[3] = vec2(0.66, -0.54);\n"
    "            pk[4] = vec2(-0.28, -0.83); pk[5] = vec2(0.28, 0.83); pk[6] = vec2(-0.10, 0.42); pk[7] = vec2(0.10, -0.42);\n"
    "            pk[8] = vec2(-0.55, -0.11); pk[9] = vec2(0.55, 0.11); pk[10] = vec2(-0.87, 0.29); pk[11] = vec2(0.87, -0.29);\n"
    "            vec4 shC = vec4(vShCoord.xy + uShCorr * vShCoord.w, vShCoord.z, vShCoord.w);\n"
    "            float wb = (uShadow2 > 0.5 && vShCoord2.w > 0.0) ? 1.0 - smoothstep(uShBlend.x, uShBlend.y, length(vWorldPos.xz)) : 0.0; // v1.48 (S5): the blend weight first - where it saturates (wb == 1, the whole board and room interior) the mix below discards the wide result entirely, so the wide cascade is not evaluated there\n"
    "            if (uShPcss > 0.5 && wb < 1.0) {\n"
    "                vec2 buv = shC.xy / shC.w;\n"
    "                float rd = shC.z / shC.w;\n"
    "                float distR = uShDepth.x + rd * uShDepth.y - uShLightDist;\n"
    "                float lightDiam = (uShLight.y > 0.5) ? uShLight.x * distR * 2.0 : uShLight.x * 2.0;\n"
    "                vec2 sUv = vec2(clamp(lightDiam * 0.5, 0.05, 4.0) / (2.0 * uShHalf.x));\n"
    "                float bsum = 0.0; float bcnt = 0.0;\n"
    "                for (int ti = 0; ti < 12; ti++) {\n"
    "                    float bd = texture2D(uDepthMap, buv + pk[ti] * sUv).r;\n"
    "                    if (bd < rd - 0.0008) { bsum += bd; bcnt += 1.0; }\n"
    "                }\n"
    "                if (bcnt > 0.5) {\n"
    "                    float distB = uShDepth.x + (bsum / bcnt) * uShDepth.y - uShLightDist;\n"
    "                    float penW = (uShLight.y > 0.5) ? uShLight.x * (distR - distB) : lightDiam * (distR - distB) / max(distB, 0.25);\n"
    "                    vec2 pUv = vec2(max(clamp(penW, 0.0, 3.0) / (2.0 * uShHalf.x), uShTexel.x * 0.75));\n"
    "                    float ssum = 0.0;\n"
    "                    for (int ti = 0; ti < 12; ti++)\n"
    "                        ssum += vec4(shadow2DProj(uShadowMap, vec4(shC.xy + pk[ti] * pUv * shC.w, shC.z, shC.w))).r;\n"
    "                    shf = ssum / 12.0;\n"
    "                } else shf = 1.0;\n"
    "            } else if (wb < 1.0) {\n"
    "                float gap = 0.12;\n"
    "                float probes[5];\n"
    "                probes[0] = 0.004; probes[1] = 0.012; probes[2] = 0.025; probes[3] = 0.05; probes[4] = 0.09;\n"
    "                for (int pi = 0; pi < 5; pi++) {\n"
    "                    float pr = vec4(shadow2DProj(uShadowMap, vec4(shC.xy, shC.z - probes[pi] * shC.w, shC.w))).r;\n"
    "                    if (pr > 0.5) { gap = probes[pi]; break; }\n"
    "                }\n"
    "                float pen = clamp(gap * uShPen, 1.0, 9.0);\n"
    "                float ssum = 0.0;\n"
    "                for (int ti = 0; ti < 12; ti++)\n"
    "                    ssum += vec4(shadow2DProj(uShadowMap, vec4(shC.xy + pk[ti] * uShTexel * pen * shC.w, shC.z, shC.w))).r;\n"
    "                shf = ssum / 12.0;\n"
    "            }\n"
    "            if (uShadow2 > 0.5 && vShCoord2.w > 0.0) {\n"
    "                if (wb > 0.001) {\n"
    "                    vec4 shC2 = vec4(vShCoord2.xy + uShCorr2 * vShCoord2.w, vShCoord2.z, vShCoord2.w);\n"
    "                    float shf2 = 1.0;\n"
    "                    if (uShPcss > 0.5) {\n"
    "                        vec2 buv2 = shC2.xy / shC2.w;\n"
    "                        float rd2 = shC2.z / shC2.w;\n"
    "                        float distR2 = uShDepth.x + rd2 * uShDepth.y - uShLightDist;\n"
    "                        float lightDiam2 = (uShLight.y > 0.5) ? uShLight.x * distR2 * 2.0 : uShLight.x * 2.0;\n"
    "                        vec2 sUv2 = vec2(clamp(lightDiam2 * 0.5, 0.05, 4.0) / (2.0 * uShHalf.y));\n"
    "                        float bsum2 = 0.0; float bcnt2 = 0.0;\n"
    "                        for (int ti = 0; ti < 12; ti++) {\n"
    "                            float bd2 = texture2D(uDepthMap2, buv2 + pk[ti] * sUv2).r;\n"
    "                            if (bd2 < rd2 - 0.0008) { bsum2 += bd2; bcnt2 += 1.0; }\n"
    "                        }\n"
    "                        if (bcnt2 > 0.5) {\n"
    "                            float distB2 = uShDepth.x + (bsum2 / bcnt2) * uShDepth.y - uShLightDist;\n"
    "                            float penW2 = (uShLight.y > 0.5) ? uShLight.x * (distR2 - distB2) : lightDiam2 * (distR2 - distB2) / max(distB2, 0.25);\n"
    "                            vec2 pUv2 = vec2(max(clamp(penW2, 0.0, 3.0) / (2.0 * uShHalf.y), uShTexel.x * 0.75));\n"
    "                            float ssum2 = 0.0;\n"
    "                            for (int ti = 0; ti < 12; ti++)\n"
    "                                ssum2 += vec4(shadow2DProj(uShadowMap2, vec4(shC2.xy + pk[ti] * pUv2 * shC2.w, shC2.z, shC2.w))).r;\n"
    "                            shf2 = ssum2 / 12.0;\n"
    "                        }\n"
    "                    } else {\n"
    "                        float gap2 = 0.12;\n"
    "                        float probes2[5];\n"
    "                        probes2[0] = 0.004; probes2[1] = 0.012; probes2[2] = 0.025; probes2[3] = 0.05; probes2[4] = 0.09;\n"
    "                        for (int pi = 0; pi < 5; pi++) {\n"
    "                            float pr = vec4(shadow2DProj(uShadowMap2, vec4(shC2.xy, shC2.z - probes2[pi] * shC2.w, shC2.w))).r;\n"
    "                            if (pr > 0.5) { gap2 = probes2[pi]; break; }\n"
    "                        }\n"
    "                        float pen2 = clamp(gap2 * uShPen2, 1.0, 9.0);\n"
    "                        float ssum2 = 0.0;\n"
    "                        for (int ti = 0; ti < 12; ti++)\n"
    "                            ssum2 += vec4(shadow2DProj(uShadowMap2, vec4(shC2.xy + pk[ti] * uShTexel * pen2 * shC2.w, shC2.z, shC2.w))).r;\n"
    "                        shf2 = ssum2 / 12.0;\n"
    "                    }\n"
    "                    shf = mix(shf, shf2, wb);\n"
    "                }\n"
    "            }\n"
    "        }\n"
"        shf = mix(1.0, shf, shGate);\n" // same mix, gate computed once above
    "        vec3 F0 = mix(vec3(0.04), alb, metal);\n" // GGX direct-light split: each light's diffuse is scaled by kD = (1 - F)(1 - metal) with that light's own Fresnel; the ambient term, the 1.25 calibration and the matte gate are unchanged
    "        vec3 Fh0;\n"
    "        vec3 sp0 = SpecGGX(N, V, L, rough, F0, Fh0);\n"
    "        vec3 kD0 = (vec3(1.0) - Fh0) * (1.0 - metal);\n"
    "        col += alb * diff0 * ndl * (0.45 + 0.55 * ao) * 1.25 * att0 * shf * kD0;\n"
    "        col += diff0 * sp0 * ndl * att0 * shf * (1.0 - uMatte * 0.75);\n"
    "        vec3 L1v = gl_LightSource[1].position.xyz - vEyePos;\n"
    "        float d1 = length(L1v);\n"
    "        float att1 = 1.0 / (gl_LightSource[1].constantAttenuation + gl_LightSource[1].linearAttenuation * d1 + gl_LightSource[1].quadraticAttenuation * d1 * d1);\n"
    "        vec3 L1 = L1v / max(d1, 0.001);\n"
    "        float ndl1 = max(dot(N, L1), 0.0);\n"
    "        vec3 Fh1;\n"
    "        vec3 sp1 = SpecGGX(N, V, L1, rough, F0, Fh1);\n"
    "        vec3 kD1 = (vec3(1.0) - Fh1) * (1.0 - metal);\n"
    "        col += alb * pow(gl_LightSource[1].diffuse.rgb, vec3(2.2)) * ndl1 * att1 * (0.45 + 0.55 * ao) * 1.25 * kD1;\n"
    "        col += pow(gl_LightSource[1].diffuse.rgb, vec3(2.2)) * sp1 * ndl1 * att1 * (1.0 - uMatte * 0.75);\n"
    "        vec3 R = reflect(-V, N);\n"
    "        vec2 ebrdf = EnvBRDFApprox(rough, max(dot(N, V), 0.0));\n" // split-sum - the prefiltered radiance times (F0*A + B) IS the whole env response; no extra Schlick multiplier or (1 - rough^2) factor is stacked on top
    "        vec3 envC = (uEnvOK > 0.5) ? EnvPrefiltered(wR, rough) : EnvColor(R);\n"
    "        col += envC * (F0 * ebrdf.x + ebrdf.y) * ao * (1.0 - uMatte) * uEnvAmt * uEnvScale;\n"
    "        if (uIblOK > 0.5) {\n" // diffuse IBL - the irradiance strip of the same fingerprinted asset (E/pi stored, so no pi factor here); decoded WITHOUT the specular chain's 1.6 calibration, which belongs to that chain alone. kD uses the view Fresnel, the same energy split as the direct lights; matte surfaces receive it in full (they are the diffuse-dominant ones)
    "            vec3 irr = pow(texture2D(uEnvIrr, EnvUV(wN)).rgb, vec3(2.2));\n"
    "            float ndvI = max(dot(N, V), 0.0);\n"
    "            vec3 Fv = F0 + (1.0 - F0) * pow(1.0 - ndvI, 5.0);\n"
    "            vec3 kDv = (vec3(1.0) - Fv) * (1.0 - metal);\n"
    "            col += alb * irr * ao * kDv * uIblAmt;\n"
    "        }\n"
    "        if (uRim > 0.0) {\n" // the rim: fresnel-weighted and gated by the rim light's own incidence, so a surface facing away from it receives none - a light, not a halo; added into the common linear col before the uPost split, so both output modes receive the identical treatment
    "            vec3 Lr = normalize(uRimPos - vEyePos);\n"
    "            float fr = pow(1.0 - max(dot(N, V), 0.0), 3.0);\n"
    "            col += uRimCol * (uRim * fr * max(dot(N, Lr), 0.0));\n"
    "        }\n"
    "        if (uFogOn > 0.5) {\n"
    "            float f = 1.0 - exp(-gl_Fog.density * gl_Fog.density * vFogDepth * vFogDepth);\n"
    "            col = mix(col, pow(gl_Fog.color.rgb, vec3(2.2)), clamp(f, 0.0, 1.0));\n"
    "        }\n"
    "        col *= uPieceGain;\n" // the piece gain is the last word on the assembled colour, before the output split: every light term (sun, ambient, IBL, env, rim) is inside it, and the fog blend above has already had its say at board distances (f < 0.01), so distance air is not dimmed twice
    "        if (uPost > 0.5) {\n"
    "            outCol = vec4(col, vColor.a);\n" // linear HDR out - exposure is NOT applied here; the composite applies the same ACES at the same exposure once, at the end. Every RichBegin/RichSetSurface call site passes 1.30, so the single composite exposure is exact
    "        } else {\n"
    "            col = ACES(col * uExpo);\n"
    "            col = pow(col, vec3(1.0 / 2.2));\n"
    "            outCol = vec4(col, vColor.a);\n"
    "        }\n"
    "    }\n"
    "    gl_FragColor = outCol;\n"
    "}\n";

// the environment pair: a 24-bit BMP equirect. The decode is
// shared with the GGX prefilter below; the sharp texture's mips
// are real GGX convolutions (RichLoadEnvPrefiltered), not a
// gluBuild2DMipmaps chain. The irradiance is generated by the
// same loader from the same source and shipped in the same
// asset; the shader samples it for diffuse IBL.
static bool RichDecodeBMP(const char* path, int& w, int& h, vector<unsigned char>& rgb) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    unsigned char hdr[54];
    if (fread(hdr, 1, 54, f) != 54) { fclose(f); return false; }
    int dataOff = 0, hRaw = 0;
    short bpp = 0;
    memcpy(&dataOff, hdr + 10, 4);
    memcpy(&w, hdr + 18, 4);
    memcpy(&hRaw, hdr + 22, 4);
    memcpy(&bpp, hdr + 28, 2);
    if (bpp != 24 || w <= 0 || hRaw == 0 || dataOff < 54) { fclose(f); return false; }
    bool flip = hRaw > 0;
    long long hLL = hRaw < 0 ? -(long long)hRaw : (long long)hRaw;
    if (hLL > 16384 || w > 16384) { fclose(f); return false; }
    h = (int)hLL;
    int rowSize = ((w * 3 + 3) / 4) * 4;
    vector<unsigned char> data((size_t)rowSize * h);
    if (fseek(f, dataOff, SEEK_SET) != 0 || fread(data.data(), 1, data.size(), f) != data.size()) { fclose(f); return false; }
    fclose(f);
    rgb.assign((size_t)w * h * 3, 0);
    for (int y = 0; y < h; y++) {
        int sy = flip ? (h - 1 - y) : y;
        for (int x = 0; x < w; x++) {
            const unsigned char* px = &data[(size_t)sy * rowSize + x * 3];
            unsigned char* dst = &rgb[((size_t)y * w + x) * 3];
            dst[0] = px[2]; dst[1] = px[1]; dst[2] = px[0];
        }
    }
    return true;
}

static GLuint RichUploadTexBytes(const vector<unsigned char>& rgb, int w, int h) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    while (glGetError() != GL_NO_ERROR) {}
    GLint prevAlign = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    // a texture name is not an upload - verify the storage actually
    // landed (level-0 dimensions as requested, no GL error) before
    // the caller treats the texture as available. On failure the
    // name is deleted and 0 returned, so uIblOK simply stays off.
    GLint tw = 0, th = 0;
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH, &tw);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &th);
    if (tw != w || th != h || glGetError() != GL_NO_ERROR) {
        glDeleteTextures(1, &tex);
        return 0;
    }
    return tex;
}

// -------------------- the GGX environment prefilter --------------------
// Split-sum, done properly: every mip level below the top is a GGX
// importance-sampled convolution of the ORIGINAL environment, computed
// in linear light (the shader's pow-2.2 convention, inverted on store
// so its decode stays exact). Estimator per output texel, N = V = R:
// sample GGX half-vectors (Hammersley), reflect to L, skip N.L <= 0,
// accumulate radiance * N.L, divide by the accumulated N.L. The
// equirect texel solid angle is used ONLY to pick each sample's mip in
// the separate ordinary linear source chain (filtered importance
// sampling) - never as an extra weight in the estimator.
struct EnvF3 { float r, g, b; };
struct EnvSrc { vector<vector<EnvF3> > mips; vector<int> ws, hs; };

static float RichRadicalInverse(unsigned int bits) {
    bits = (bits << 16) | (bits >> 16);
    bits = ((bits & 0x55555555u) << 1) | ((bits & 0xAAAAAAAAu) >> 1);
    bits = ((bits & 0x33333333u) << 2) | ((bits & 0xCCCCCCCCu) >> 2);
    bits = ((bits & 0x0F0F0F0Fu) << 4) | ((bits & 0xF0F0F0F0u) >> 4);
    bits = ((bits & 0x00FF00FFu) << 8) | ((bits & 0xFF00FF00u) >> 8);
    return (float)bits * 2.3283064365386963e-10f;
}

static void EnvDirFromUV(float u, float v, float& x, float& y, float& z) {
    float theta = v * 3.14159265f;                    // matches EnvUV's acos(y)
    float phi = (u - 0.5f) * 2.0f * 3.14159265f;      // matches EnvUV's atan2(z, x)
    float st = sinf(theta);
    x = st * cosf(phi); y = cosf(theta); z = st * sinf(phi);
}

static EnvF3 EnvBilinear(const EnvSrc& s, int lvl, float u, float v) {
    int w = s.ws[lvl], h = s.hs[lvl];
    float fx = u * (float)w - 0.5f, fy = v * (float)h - 0.5f;
    int x0 = (int)floorf(fx), y0 = (int)floorf(fy);
    float tx = fx - (float)x0, ty = fy - (float)y0;
    int yA = y0 < 0 ? 0 : (y0 > h - 1 ? h - 1 : y0);
    int yB = y0 + 1 < 0 ? 0 : (y0 + 1 > h - 1 ? h - 1 : y0 + 1);
    int xa = x0 % w; if (xa < 0) xa += w;
    int xb = (x0 + 1) % w; if (xb < 0) xb += w;
    const vector<EnvF3>& m = s.mips[lvl];
    EnvF3 a = m[(size_t)yA * w + xa], b = m[(size_t)yA * w + xb], c = m[(size_t)yB * w + xa], d = m[(size_t)yB * w + xb];
    EnvF3 r;
    r.r = (a.r * (1 - tx) + b.r * tx) * (1 - ty) + (c.r * (1 - tx) + d.r * tx) * ty;
    r.g = (a.g * (1 - tx) + b.g * tx) * (1 - ty) + (c.g * (1 - tx) + d.g * tx) * ty;
    r.b = (a.b * (1 - tx) + b.b * tx) * (1 - ty) + (c.b * (1 - tx) + d.b * tx) * ty;
    return r;
}

static EnvF3 EnvSampleSrc(const EnvSrc& s, float x, float y, float z, float lod) {
    float u = atan2f(z, x) * 0.15915494f + 0.5f;
    float cy = y < -1.0f ? -1.0f : (y > 1.0f ? 1.0f : y);
    float v = acosf(cy) * 0.31830989f;
    int maxL = (int)s.mips.size() - 1;
    if (lod < 0.0f) lod = 0.0f;
    if (lod > (float)maxL) lod = (float)maxL;
    int l0 = (int)floorf(lod);
    int l1 = l0 + 1 > maxL ? maxL : l0 + 1;
    float f = lod - (float)l0;
    EnvF3 a = EnvBilinear(s, l0, u, v), b = EnvBilinear(s, l1, u, v);
    EnvF3 r = { a.r + (b.r - a.r) * f, a.g + (b.g - a.g) * f, a.b + (b.b - a.b) * f };
    return r;
}

static unsigned char EnvEncode(float v) {
    if (v < 0.0f) v = 0.0f;
    if (v > 1.0f) v = 1.0f;
    return (unsigned char)(powf(v, 1.0f / 2.2f) * 255.0f + 0.5f);
}

// the prefiltered chain as a shippable asset: the levels stacked in one
// BMP (1024 wide, heights 512+256+...+4 = 1020). Written by the game
// itself under STAUNTON_GGXGEN=<path> (the convolution above is the only
// implementation of the math), read back byte-identically on every
// normal start - the CPU convolution remains the fallback when the
// asset is missing, its dimensions do not match the source env, or
// its source fingerprint is stale.
static GLuint RichUploadEnvChain(vector<vector<unsigned char> >& out, int w, int h, int levels, int& levelsOut) {
    GLuint tex = 0;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, levels - 1);
    GLint prevAlign = 4;
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlign);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    for (int L = 0; L < levels; L++)
        glTexImage2D(GL_TEXTURE_2D, L, GL_RGB, w >> L, h >> L, 0, GL_RGB, GL_UNSIGNED_BYTE, out[L].data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlign);
    levelsOut = levels;
    return tex;
}

// the asset carries a fingerprint of the source environment image
// in one extra canvas row below the levels - magic "STNF" + a
// 64-bit FNV-1a hash of the decoded source pixels. Validating
// dimensions only would let a replaced env_map.bmp of the same
// size leave the old prefilter silently in use; a mismatch rejects
// the asset and the loader falls back to the convolution (and
// GGXGEN writes a fresh asset).
static unsigned long long RichEnvSourceHash(const vector<unsigned char>& rgb) {
    unsigned long long h = 1469598103934665603ULL; // FNV-1a
    for (size_t i = 0; i < rgb.size(); i++) { h ^= rgb[i]; h *= 1099511628211ULL; }
    return h;
}

// the asset format is container version 2 - the GGX levels plus a
// 128x64 diffuse-irradiance strip and a fuller metadata row:
// source fingerprint, container version, GGX algorithm version,
// irradiance algorithm version, irradiance dimensions and its
// storage convention. Any algorithm change bumps its version and
// invalidates old assets exactly as a source change does. The
// irradiance strip stores E/pi (see RichBuildIrradiance), pow-2.2
// encoded like the rest.
// GGX algorithm version 2 = the specular convolution at 2048
// samples/texel (was 512 at version 1); older assets fail
// validation on the version and are regenerated via STAUNTON_GGXGEN=<path>.
static const int ENV_IRR_W = 128, ENV_IRR_H = 64;
static const unsigned int ENV_ASSET_CONTAINER_VER = 2, ENV_GGX_ALG_VER = 2,
                          ENV_IRR_ALG_VER = 1, ENV_IRR_CONVENTION = 1; // 1 = E/pi cosine-weighted average, pow-2.2 storage

// diffuse irradiance - a cosine-weighted convolution of the same
// source the GGX prefilter reads. The plain average of radiance over
// cosine-weighted directions IS E/pi (the cosine-weighted pdf is
// cos/pi, so the pi cancels), which is exactly the factor the Lambert
// term needs: the shader multiplies albedo * irradiance with no pi
// anywhere. Deterministic (Hammersley), through the same filtered
// source chain as the specular convolution.
static void RichBuildIrradiance(const EnvSrc& src, vector<unsigned char>& irrOut) {
    const int SAMPLES = 1024;
    int sw = src.ws[0], sh = src.hs[0];
    irrOut.resize((size_t)ENV_IRR_W * ENV_IRR_H * 3);
    for (int y = 0; y < ENV_IRR_H; y++) for (int x = 0; x < ENV_IRR_W; x++) {
        float nx, ny, nz;
        EnvDirFromUV(((float)x + 0.5f) / (float)ENV_IRR_W, ((float)y + 0.5f) / (float)ENV_IRR_H, nx, ny, nz);
        float ux = 0.0f, uy = 1.0f, uz = 0.0f;
        if (fabsf(ny) > 0.999f) { ux = 1.0f; uy = 0.0f; }
        float tx = uy * nz - uz * ny, ty = uz * nx - ux * nz, tz = ux * ny - uy * nx;
        float tl = sqrtf(tx * tx + ty * ty + tz * tz); tx /= tl; ty /= tl; tz /= tl;
        float bx = ny * tz - nz * ty, by = nz * tx - nx * tz, bz = nx * ty - ny * tx;
        float ar = 0.0f, ag = 0.0f, ab = 0.0f;
        for (int i = 0; i < SAMPLES; i++) {
            float xi1 = (float)i / (float)SAMPLES;
            float xi2 = RichRadicalInverse((unsigned int)i);
            float phi = 2.0f * 3.14159265f * xi1;
            float cth = sqrtf(1.0f - xi2); // cosine-weighted hemisphere: cos = sqrt(1 - xi)
            float sth = sqrtf(xi2);
            float cph = cosf(phi), sph = sinf(phi);
            float lx = tx * (sth * cph) + bx * (sth * sph) + nx * cth;
            float ly = ty * (sth * cph) + by * (sth * sph) + ny * cth;
            float lz = tz * (sth * cph) + bz * (sth * sph) + nz * cth;
            float pdf = cth / 3.14159265f;
            float omegaS = pdf > 1e-6f ? 1.0f / ((float)SAMPLES * pdf) : 0.0f;
            float cyL = ly < -1.0f ? -1.0f : (ly > 1.0f ? 1.0f : ly);
            float omegaT = 2.0f * 3.14159265f * 3.14159265f * sqrtf(1.0f - cyL * cyL) / ((float)sw * (float)sh);
            float lodS = (omegaT > 1e-8f && omegaS > 0.0f) ? 0.5f * log2f(omegaS / omegaT) : 0.0f;
            EnvF3 c = EnvSampleSrc(src, lx, ly, lz, lodS);
            ar += c.r; ag += c.g; ab += c.b;
        }
        unsigned char* dst = &irrOut[((size_t)y * ENV_IRR_W + x) * 3];
        dst[0] = EnvEncode(ar / (float)SAMPLES);
        dst[1] = EnvEncode(ag / (float)SAMPLES);
        dst[2] = EnvEncode(ab / (float)SAMPLES);
    }
}

static unsigned int EnvMetaU32(const unsigned char* meta, int off) {
    return (unsigned int)meta[off] | ((unsigned int)meta[off + 1] << 8)
         | ((unsigned int)meta[off + 2] << 16) | ((unsigned int)meta[off + 3] << 24);
}
static void EnvMetaPutU32(unsigned char* meta, int off, unsigned int v) {
    meta[off] = (unsigned char)(v & 0xff); meta[off + 1] = (unsigned char)((v >> 8) & 0xff);
    meta[off + 2] = (unsigned char)((v >> 16) & 0xff); meta[off + 3] = (unsigned char)((v >> 24) & 0xff);
}

static bool RichReadEnvAsset(const char* assetPath, int w, int h, int levels, unsigned long long expectHash, vector<vector<unsigned char> >& out, vector<unsigned char>& irrOut) {
    int cw, ch;
    vector<unsigned char> canvas;
    if (!RichDecodeBMP(assetPath, cw, ch, canvas)) return false;
    int totalH = 0;
    for (int L = 0; L < levels; L++) totalH += h >> L;
    if (cw != w || ch != totalH + ENV_IRR_H + 1) return false; // layout: levels + irradiance strip + metadata row; older-format assets are rejected here and regenerated
    const unsigned char* meta = &canvas[(size_t)(totalH + ENV_IRR_H) * w * 3];
    if (memcmp(meta, "STNF", 4) != 0) return false;
    unsigned long long stored = 0;
    for (int i = 0; i < 8; i++) stored |= (unsigned long long)meta[4 + i] << (8 * i);
    if (stored != expectHash) return false; // stale: the source env changed since this asset was generated
    if (EnvMetaU32(meta, 12) != ENV_ASSET_CONTAINER_VER || EnvMetaU32(meta, 16) != ENV_GGX_ALG_VER
        || EnvMetaU32(meta, 20) != ENV_IRR_ALG_VER || EnvMetaU32(meta, 24) != (unsigned int)ENV_IRR_W
        || EnvMetaU32(meta, 28) != (unsigned int)ENV_IRR_H || EnvMetaU32(meta, 32) != ENV_IRR_CONVENTION)
        return false; // generated by an older algorithm or format: regenerate
    out.assign(levels, vector<unsigned char>());
    int off = 0;
    for (int L = 0; L < levels; L++) {
        int lw = w >> L, lh = h >> L;
        out[L].resize((size_t)lw * lh * 3);
        for (int y = 0; y < lh; y++)
            memcpy(&out[L][(size_t)y * lw * 3], &canvas[((size_t)(off + y) * w) * 3], (size_t)lw * 3);
        off += lh;
    }
    irrOut.resize((size_t)ENV_IRR_W * ENV_IRR_H * 3);
    for (int y = 0; y < ENV_IRR_H; y++)
        memcpy(&irrOut[(size_t)y * ENV_IRR_W * 3], &canvas[((size_t)(totalH + y) * w) * 3], (size_t)ENV_IRR_W * 3);
    return true;
}

bool RichWriteEnvAsset(const char* assetPath, vector<vector<unsigned char> >& out, const vector<unsigned char>& irr, int w, int h, int levels, unsigned long long srcHash) {
    if (!assetPath || !assetPath[0] || w <= 0 || h <= 0 || levels <= 0 || (int)out.size() < levels
        || irr.size() < (size_t)ENV_IRR_W * ENV_IRR_H * 3) return false;
    for (int L = 0; L < levels; L++) {
        int lw = w >> L, lh = h >> L;
        if (lw <= 0 || lh <= 0 || out[L].size() < (size_t)lw * lh * 3) return false;
    }
    int totalH = 0;
    for (int L = 0; L < levels; L++) totalH += h >> L;
    int rows = totalH + ENV_IRR_H + 1;
    vector<unsigned char> canvas((size_t)w * rows * 3, 0);
    int off = 0;
    for (int L = 0; L < levels; L++) {
        int lw = w >> L, lh = h >> L;
        for (int y = 0; y < lh; y++)
            memcpy(&canvas[((size_t)(off + y) * w) * 3], &out[L][(size_t)y * lw * 3], (size_t)lw * 3);
        off += lh;
    }
    for (int y = 0; y < ENV_IRR_H; y++)
        memcpy(&canvas[((size_t)(totalH + y) * w) * 3], &irr[(size_t)y * ENV_IRR_W * 3], (size_t)ENV_IRR_W * 3);
    unsigned char* meta = &canvas[(size_t)(totalH + ENV_IRR_H) * w * 3]; // the metadata row
    memcpy(meta, "STNF", 4);
    for (int i = 0; i < 8; i++) meta[4 + i] = (unsigned char)((srcHash >> (8 * i)) & 0xff);
    EnvMetaPutU32(meta, 12, ENV_ASSET_CONTAINER_VER);
    EnvMetaPutU32(meta, 16, ENV_GGX_ALG_VER);
    EnvMetaPutU32(meta, 20, ENV_IRR_ALG_VER);
    EnvMetaPutU32(meta, 24, (unsigned int)ENV_IRR_W);
    EnvMetaPutU32(meta, 28, (unsigned int)ENV_IRR_H);
    EnvMetaPutU32(meta, 32, ENV_IRR_CONVENTION);
    // RichDecodeBMP returns every pixel with its channels swapped
    // (it reads the file's BGR order into RGB), so the canvas is
    // pre-swapped here and reads back exactly as generated.
    for (size_t i = 0; i + 2 < canvas.size(); i += 3) {
        unsigned char t = canvas[i]; canvas[i] = canvas[i + 2]; canvas[i + 2] = t;
    }
    int rowSize = ((w * 3 + 3) / 4) * 4;
    vector<unsigned char> file((size_t)rowSize * rows, 0);
    for (int r = 0; r < rows; r++) // BMP with positive height stores rows bottom-up; the decoder flips them back
        memcpy(&file[(size_t)r * rowSize], &canvas[(size_t)(rows - 1 - r) * w * 3], (size_t)w * 3);
    unsigned char hdr[54] = {0};
    hdr[0] = 'B'; hdr[1] = 'M';
    *(int*)(hdr + 2) = (int)(54 + file.size());
    *(int*)(hdr + 10) = 54;
    *(int*)(hdr + 14) = 40;
    *(int*)(hdr + 18) = w;
    *(int*)(hdr + 22) = rows;
    *(short*)(hdr + 26) = 1;
    *(short*)(hdr + 28) = 24;
    // Batch 5A (L12): publish through the shared diagnostic path -
    // a PID temp beside the explicitly named target, checked
    // write/sync/close, then replace. A failure leaves any previous
    // file at assetPath untouched and removes the temp.
    vector<unsigned char> bytes;
    bytes.reserve(54 + file.size());
    bytes.insert(bytes.end(), hdr, hdr + 54);
    bytes.insert(bytes.end(), file.begin(), file.end());
    return DiagnosticWriteBytesAtomic(assetPath, bytes.data(), bytes.size());
}

static GLuint RichLoadEnvPrefiltered(const char* path, int& levelsOut, GLuint& irrTexOut) {
    levelsOut = 0;
    irrTexOut = 0;
    int w, h;
    vector<unsigned char> rgb;
    if (!RichDecodeBMP(path, w, h, rgb)) return 0;
    richEnvW = w; richEnvH = h; // publish the loaded source dims for uEnvSize
    unsigned long long srcHash = RichEnvSourceHash(rgb); // the asset must have been generated from THIS source image
    clock_t t0 = clock();
    int levelsPre = 0;
    { int tw = w, th = h; while (true) { levelsPre++; if (tw <= 8 || th <= 4) break; tw /= 2; th /= 2; } }
    {
        vector<vector<unsigned char> > assetOut;
        vector<unsigned char> assetIrr;
        if (RichReadEnvAsset("textures/env_prefiltered.bmp", w, h, levelsPre, srcHash, assetOut, assetIrr)) {
            richPrefilterMs = (long)((clock() - t0) * 1000 / CLOCKS_PER_SEC);
            irrTexOut = RichUploadTexBytes(assetIrr, ENV_IRR_W, ENV_IRR_H);
            return RichUploadEnvChain(assetOut, w, h, levelsPre, levelsOut);
        }
    }
    vector<EnvF3> lin((size_t)w * h);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        lin[i].r = powf(rgb[i * 3] / 255.0f, 2.2f);
        lin[i].g = powf(rgb[i * 3 + 1] / 255.0f, 2.2f);
        lin[i].b = powf(rgb[i * 3 + 2] / 255.0f, 2.2f);
    }
    EnvSrc src;
    src.mips.push_back(lin); src.ws.push_back(w); src.hs.push_back(h);
    while (src.ws.back() > 1 || src.hs.back() > 1) { // the ordinary linear source chain, for filtered importance sampling
        int pw = src.ws.back(), ph = src.hs.back();
        int nw = pw > 1 ? pw / 2 : 1, nh = ph > 1 ? ph / 2 : 1;
        const vector<EnvF3>& pm = src.mips.back();
        vector<EnvF3> nm((size_t)nw * nh);
        for (int y = 0; y < nh; y++) for (int x = 0; x < nw; x++) {
            int x0 = x * 2, y0 = y * 2;
            int x1 = x0 + 1 < pw ? x0 + 1 : x0, y1 = y0 + 1 < ph ? y0 + 1 : y0;
            EnvF3 a = pm[(size_t)y0 * pw + x0], b = pm[(size_t)y0 * pw + x1], c = pm[(size_t)y1 * pw + x0], d = pm[(size_t)y1 * pw + x1];
            nm[(size_t)y * nw + x].r = (a.r + b.r + c.r + d.r) * 0.25f;
            nm[(size_t)y * nw + x].g = (a.g + b.g + c.g + d.g) * 0.25f;
            nm[(size_t)y * nw + x].b = (a.b + b.b + c.b + d.b) * 0.25f;
        }
        src.mips.push_back(nm); src.ws.push_back(nw); src.hs.push_back(nh);
    }
    int levels = 0;
    { int tw = w, th = h; while (true) { levels++; if (tw <= 8 || th <= 4) break; tw /= 2; th /= 2; } } // 1024x512 -> 8 levels, down to 8x4
    vector<vector<unsigned char> > out(levels);
    out[0].resize((size_t)w * h * 3);
    for (size_t i = 0; i < (size_t)w * h; i++) {
        out[0][i * 3] = EnvEncode(lin[i].r); out[0][i * 3 + 1] = EnvEncode(lin[i].g); out[0][i * 3 + 2] = EnvEncode(lin[i].b);
    }
    const int SAMPLES = 2048; // 2048 = the measured convergence knee (2048->4096 sat at the 8-bit floor); generation is one-time/offline, the shipped asset is precomputed
    for (int L = 1; L < levels; L++) {
        int ow = w >> L, oh = h >> L;
        float rough = (float)L / (float)(levels - 1);
        float a = rough * rough, a2 = a * a;
        out[L].resize((size_t)ow * oh * 3);
        for (int y = 0; y < oh; y++) for (int x = 0; x < ow; x++) {
            float nx, ny, nz;
            EnvDirFromUV(((float)x + 0.5f) / (float)ow, ((float)y + 0.5f) / (float)oh, nx, ny, nz);
            float ux = 0.0f, uy = 1.0f, uz = 0.0f;
            if (fabsf(ny) > 0.999f) { ux = 1.0f; uy = 0.0f; }
            float tx = uy * nz - uz * ny, ty = uz * nx - ux * nz, tz = ux * ny - uy * nx;
            float tl = sqrtf(tx * tx + ty * ty + tz * tz); tx /= tl; ty /= tl; tz /= tl;
            float bx = ny * tz - nz * ty, by = nz * tx - nx * tz, bz = nx * ty - ny * tx;
            float ar = 0.0f, ag = 0.0f, ab = 0.0f, wsum = 0.0f;
            for (int i = 0; i < SAMPLES; i++) {
                float xi1 = (float)i / (float)SAMPLES;
                float xi2 = RichRadicalInverse((unsigned int)i);
                float phi = 2.0f * 3.14159265f * xi1;
                float cth = sqrtf((1.0f - xi2) / (1.0f + (a2 - 1.0f) * xi2));
                float sth = sqrtf(1.0f - cth * cth);
                float cph = cosf(phi), sph = sinf(phi);
                float hx = tx * (sth * cph) + bx * (sth * sph) + nx * cth;
                float hy = ty * (sth * cph) + by * (sth * sph) + ny * cth;
                float hz = tz * (sth * cph) + bz * (sth * sph) + nz * cth;
                float vdh = nx * hx + ny * hy + nz * hz; // V == N, so N.H == V.H
                if (vdh <= 0.0f) continue;
                float lx = 2.0f * vdh * hx - nx, ly = 2.0f * vdh * hy - ny, lz = 2.0f * vdh * hz - nz;
                float ndl = nx * lx + ny * ly + nz * lz;
                if (ndl <= 0.0f) continue;
                float den = vdh * vdh * (a2 - 1.0f) + 1.0f;
                float D = a2 / (3.14159265f * den * den);
                float pdf = D * 0.25f; // D * (N.H) / (4 * (V.H)) with N.H == V.H
                float omegaS = 1.0f / ((float)SAMPLES * pdf);
                float cyL = ly < -1.0f ? -1.0f : (ly > 1.0f ? 1.0f : ly);
                float omegaT = 2.0f * 3.14159265f * 3.14159265f * sqrtf(1.0f - cyL * cyL) / ((float)w * (float)h);
                float lodS = omegaT > 1e-8f ? 0.5f * log2f(omegaS / omegaT) : 0.0f;
                EnvF3 c = EnvSampleSrc(src, lx, ly, lz, lodS);
                ar += c.r * ndl; ag += c.g * ndl; ab += c.b * ndl; wsum += ndl;
            }
            unsigned char* dst = &out[L][((size_t)y * ow + x) * 3];
            dst[0] = EnvEncode(wsum > 0.0f ? ar / wsum : 0.0f);
            dst[1] = EnvEncode(wsum > 0.0f ? ag / wsum : 0.0f);
            dst[2] = EnvEncode(wsum > 0.0f ? ab / wsum : 0.0f);
        }
    }
    vector<unsigned char> irr;
    RichBuildIrradiance(src, irr); // the diffuse half of the same convolution pass
    irrTexOut = RichUploadTexBytes(irr, ENV_IRR_W, ENV_IRR_H);
    // Batch 5A (L12): the variable's VALUE is the output path.
    // Absent or empty means no generation at all - there is no
    // fallback to the shipped asset. Regenerating the shipped
    // asset is the deliberate act of naming it:
    // STAUNTON_GGXGEN=textures/env_prefiltered.bmp
    const char* ggxPath = getenv("STAUNTON_GGXGEN");
    if (ggxPath && ggxPath[0]) {
        if (RichWriteEnvAsset(ggxPath, out, irr, w, h, levels, srcHash)) printf("[ggxgen] wrote %s\n", ggxPath);
        else fprintf(stderr, "[ggxgen] failed to write %s\n", ggxPath);
        fflush(stdout);
    }
    richPrefilterMs = (long)((clock() - t0) * 1000 / CLOCKS_PER_SEC);
    return RichUploadEnvChain(out, w, h, levels, levelsOut);
}

static GLuint RichSolidTex(unsigned char r, unsigned char g, unsigned char b) {
    unsigned char px[3] = {r, g, b};
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1, 1, 0, GL_RGB, GL_UNSIGNED_BYTE, px);
    return t;
}

static GLuint RichCompile(GLenum type, const char* src) {
    GLuint sh = pCreateShader(type);
    pShaderSource(sh, 1, &src, 0);
    pCompileShader(sh);
    GLint ok = 0;
    pGetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        pGetShaderInfoLog(sh, sizeof(log), 0, log);
        fprintf(stderr, "Rich shader compile failed: %s\n", log);
        pDeleteShader(sh); // the failed object is deleted here - the caller only ever sees 0 and cannot reclaim it
        return 0;
    }
    return sh;
}

static void* RichGetProc(const char* name) {
#ifdef _WIN32
    void* p = (void*)wglGetProcAddress(name);
    if (p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) return nullptr;
    return p;
#else
    return (void*)glXGetProcAddress((const GLubyte*)name);
#endif
}

void InitRichRenderer() {
    if (richOK) return;
    pCreateShader = (PFNCREATESHADER)RichGetProc("glCreateShader");
    pShaderSource = (PFNSHADERSOURCE)RichGetProc("glShaderSource");
    pCompileShader = (PFNCOMPILESHADER)RichGetProc("glCompileShader");
    pGetShaderiv = (PFNGETSHADERIV)RichGetProc("glGetShaderiv");
    pGetShaderInfoLog = (PFNGETSHADERINFOLOG)RichGetProc("glGetShaderInfoLog");
    pCreateProgram = (PFNCREATEPROGRAM)RichGetProc("glCreateProgram");
    pAttachShader = (PFNATTACHSHADER)RichGetProc("glAttachShader");
    pLinkProgram = (PFNLINKPROGRAM)RichGetProc("glLinkProgram");
    pGetProgramiv = (PFNGETPROGRAMIV)RichGetProc("glGetProgramiv");
    pUseProgram = (PFNUSEPROGRAM)RichGetProc("glUseProgram");
    pGetUniformLocation = (PFNGETUNIFORMLOC)RichGetProc("glGetUniformLocation");
    pUniform1i = (PFNUNIFORM1I)RichGetProc("glUniform1i");
    pUniform1f = (PFNUNIFORM1F)RichGetProc("glUniform1f");
    pUniform2f = (PFNUNIFORM2F)RichGetProc("glUniform2f");
    pUniform3f = (PFNUNIFORM3F)RichGetProc("glUniform3f");
    pUniformMatrix3fv = (PFNUNIFORMMATRIX3FV)RichGetProc("glUniformMatrix3fv");
    pUniformMatrix4fv = (PFNUNIFORMMATRIX4FV)RichGetProc("glUniformMatrix4fv");
    pActiveTexture = (PFNACTIVETEX)RichGetProc("glActiveTexture");
    pDeleteShader = (PFNDELETESHADER)RichGetProc("glDeleteShader");
    pDeleteProgram = (PFNDELETEPROGRAM)RichGetProc("glDeleteProgram");
    // validate every entry point the renderer actually calls
    // unguarded - checking only some of them would leave a null
    // pointer to jump through on a driver missing any other. (The
    // two matrix-uniform pointers stay optional: both call sites
    // already guard them.) Any miss leaves richOK false and the
    // game falls back to Classic, exactly as a shader failure does.
    if (!pCreateShader || !pShaderSource || !pCompileShader || !pGetShaderiv || !pGetShaderInfoLog
        || !pCreateProgram || !pAttachShader || !pLinkProgram || !pGetProgramiv || !pUseProgram
        || !pGetUniformLocation || !pUniform1i || !pUniform1f || !pUniform2f || !pUniform3f
        || !pActiveTexture || !pDeleteShader || !pDeleteProgram) return;
    GLuint vs = RichCompile(GL_VERTEX_SHADER, RICH_VS);
    const char* extStr = (const char*)glGetString(GL_EXTENSIONS);
    richLodARB = extStr && strstr(extStr, "GL_ARB_shader_texture_lod"); // the DESKTOP extension - it adds texture2DLod to fragment shaders under GLSL 1.20; the GLES GL_EXT variant is absent on these renderers
    std::string fsSrc = "#version 120\n";
    if (richLodARB) fsSrc += "#extension GL_ARB_shader_texture_lod : enable\n#define STAUNTON_LOD_OK 1\n";
    else fsSrc += "#define STAUNTON_LOD_OK 0\n";
    fsSrc += RICH_FS_BODY;
    GLuint fs = RichCompile(GL_FRAGMENT_SHADER, fsSrc.c_str());
    if (!vs || !fs) {   // delete whichever shader did compile - never leak it
        if (vs) pDeleteShader(vs);
        if (fs) pDeleteShader(fs);
        return;
    }
    richProg = pCreateProgram();
    pAttachShader(richProg, vs);
    pAttachShader(richProg, fs);
    pLinkProgram(richProg);
    GLint ok = 0;
    pGetProgramiv(richProg, GL_LINK_STATUS, &ok);
    if (!ok) {   // the failed program and both shaders are deleted, not leaked
        pDeleteProgram(richProg);
        pDeleteShader(vs);
        pDeleteShader(fs);
        richProg = 0;
        return;
    }
    pDeleteShader(vs); // linked: the program keeps the compiled code
    pDeleteShader(fs);
    uLocTex = pGetUniformLocation(richProg, "uTex");
    uLocNor = pGetUniformLocation(richProg, "uNor");
    uLocArm = pGetUniformLocation(richProg, "uArm");
    uLocFlat = pGetUniformLocation(richProg, "uFlat");
    uLocFog = pGetUniformLocation(richProg, "uFogOn");
    uLocUp = pGetUniformLocation(richProg, "uUpEye");
    uLocLampDir = pGetUniformLocation(richProg, "uLampDirEye");
    uLocNorStr = pGetUniformLocation(richProg, "uNorStrength");
    uLocEnvMap = pGetUniformLocation(richProg, "uEnvMap");
    uLocEnvIrr = pGetUniformLocation(richProg, "uEnvIrr");
    uLocEnvOK = pGetUniformLocation(richProg, "uEnvOK");
    uLocLampW = pGetUniformLocation(richProg, "uLampDirW");
    uLocMatte = pGetUniformLocation(richProg, "uMatte");
    uLocHasNor = pGetUniformLocation(richProg, "uHasNor");
    uLocExpo = pGetUniformLocation(richProg, "uExpo");
    uLocPost = pGetUniformLocation(richProg, "uPost");
    uLocAmb = pGetUniformLocation(richProg, "uAmb");
    uLocRough = pGetUniformLocation(richProg, "uRough");
    uLocEnvAmt = pGetUniformLocation(richProg, "uEnvAmt");
    uLocIblAmt = pGetUniformLocation(richProg, "uIblAmt");
    uLocIblOK = pGetUniformLocation(richProg, "uIblOK");
    uLocRim = pGetUniformLocation(richProg, "uRim");
    uLocRimPos = pGetUniformLocation(richProg, "uRimPos");
    uLocRimCol = pGetUniformLocation(richProg, "uRimCol");
    uLocPieceGain = pGetUniformLocation(richProg, "uPieceGain");
    uLocViewRot = pGetUniformLocation(richProg, "uViewInvRot");
    uLocViewT = pGetUniformLocation(richProg, "uViewT");
    uLocAtten = pGetUniformLocation(richProg, "uAtten");
    uLocEnvScale = pGetUniformLocation(richProg, "uEnvScale");
    uLocEnvMaxLod = pGetUniformLocation(richProg, "uEnvMaxLod");
    uLocEnvSize = pGetUniformLocation(richProg, "uEnvSize");
    uLocShadowMap = pGetUniformLocation(richProg, "uShadowMap");
    uLocShadow = pGetUniformLocation(richProg, "uShadow");
    uLocShTexel = pGetUniformLocation(richProg, "uShTexel");
    uLocShadowMat = pGetUniformLocation(richProg, "uShadowMat");
    uLocShBiasW = pGetUniformLocation(richProg, "uShBiasW");
    uLocShPen = pGetUniformLocation(richProg, "uShPen");
    uLocShadowMap2 = pGetUniformLocation(richProg, "uShadowMap2");
    uLocShadow2 = pGetUniformLocation(richProg, "uShadow2");
    uLocShadowMat2 = pGetUniformLocation(richProg, "uShadowMat2");
    uLocShBiasW2 = pGetUniformLocation(richProg, "uShBiasW2");
    uLocShPen2 = pGetUniformLocation(richProg, "uShPen2");
    uLocShBlend = pGetUniformLocation(richProg, "uShBlend");
    uLocShGate = pGetUniformLocation(richProg, "uShGate");
    uLocDepthMap = pGetUniformLocation(richProg, "uDepthMap");
    uLocDepthMap2 = pGetUniformLocation(richProg, "uDepthMap2");
    uLocShPcss = pGetUniformLocation(richProg, "uShPcss");
    uLocShDepth = pGetUniformLocation(richProg, "uShDepth");
    uLocShLight = pGetUniformLocation(richProg, "uShLight");
    uLocShHalf = pGetUniformLocation(richProg, "uShHalf");
    uLocShCorr = pGetUniformLocation(richProg, "uShCorr");
    uLocShCorr2 = pGetUniformLocation(richProg, "uShCorr2");
    uLocShLightDist = pGetUniformLocation(richProg, "uShLightDist");
    richWhiteTex = RichSolidTex(255, 255, 255);
    richFlatNorTex = RichSolidTex(128, 128, 255);
    richDefArmTex = RichSolidTex(255, 128, 0); // AO 1, roughness 0.5, no metal
    richEnvTex = RichLoadEnvPrefiltered("textures/env_map.bmp", richEnvLevels, richEnvIrrTex); // reflections and irradiance from the one fingerprinted asset
    fprintf(stderr, "Rich GGX: env LOD path = %s; prefilter %ld ms over %d levels\n", richLodARB ? "ARB texture2DLod" : "derivative-compensated bias", richPrefilterMs, richEnvLevels);
    richOK = true;
}

bool RichActive() { return settings.rich && richOK; }
bool RichReady() { return richOK; } // lets the UI say honestly when Rich was requested but failed to initialise

// binds the three default maps; textured draws rebind unit 0 (and
// the room models units 1/2) with their own maps as they go
void RichBegin(bool fogOn, float lampX, float lampY, float lampZ) {
    if (!RichActive()) return;
    pUseProgram(richProg);
    pUniform1i(uLocTex, 0);
    pUniform1i(uLocNor, 1);
    pUniform1i(uLocArm, 2);
    pUniform1i(uLocEnvMap, 3);
    pUniform1i(uLocEnvIrr, 4);
    pUniform1f(uLocEnvOK, richEnvTex ? 1.0f : 0.0f); // availability follows the reflection texture; the specular term needs nothing else
    pUniform1f(uLocIblOK, richEnvIrrTex ? 1.0f : 0.0f); // the diffuse term is gated on the irradiance texture itself - one asset and one loader call, but two independent GPU uploads, and a failed second upload must not leave the shader sampling texture 0
    pUniform1f(uLocEnvMaxLod, richEnvLevels > 0 ? (float)(richEnvLevels - 1) : 0.0f);
    pUniform2f(uLocEnvSize, (float)richEnvW, (float)richEnvH); // the fallback branch scales derivatives by the real source size
    {
        float ll = sqrtf(lampX * lampX + lampY * lampY + lampZ * lampZ);
        if (ll > 0.001f) pUniform3f(uLocLampW, lampX / ll, lampY / ll, lampZ / ll);
    }
    pUniform1f(uLocFlat, 0.0f);
    pUniform1f(uLocRim, 0.0f); // v1.99.0: the rim starts every frame off; PieceRimBegin arms it only around the visible piece draw
    pUniform1f(uLocPieceGain, 1.0f); // the piece gain likewise starts every frame at unity; RichRimBegin arms the scene's value only around the visible piece draw
    pUniform1f(uLocFog, fogOn ? 1.0f : 0.0f);
    pUniform1f(uLocNorStr, 1.0f);
    pUniform1f(uLocMatte, 1.0f); // the world is matte by default; gloss is opt-in (the board and pieces ask for it)
    pUniform1f(uLocHasNor, 0.0f);
    pUniform1f(uLocExpo, 1.30f);
    pUniform1f(uLocPost, g_postBound ? 1.0f : 0.0f); // the output mode follows the frame's target - PostBeginWorld has already decided (and bound) before RichBegin runs
    pUniform1f(uLocAmb, 0.60f); // reduced share - diffuse IBL (below) now carries part of the ambient; the scene's own light ambient stays for its colour identity, the two calibrated together against the measured pre-IBL scene means
    pUniform1f(uLocRough, -1.0f);
    pUniform1f(uLocEnvAmt, 0.0f); // no photo reflection unless a surface opts in
    {   // falloff and reflection strength follow the scene's own
        // light - an intimate lamp pools, a moon stays faint, a sun carries
        static const float attenByScene[] = {0.030f, 0.045f, 0.010f, 0.055f};
        static_assert((int)(sizeof(attenByScene) / sizeof(attenByScene[0])) == SCENE_COUNT, "one attenuation value per scene");
        int sc = settings.scene < 0 ? 0 : (settings.scene > SCENE_COUNT - 1 ? SCENE_COUNT - 1 : settings.scene);
        pUniform1f(uLocAtten, attenByScene[sc]);
        // diffuse IBL gain per scene, calibrated on the frozen
        // four-scene means (probe method: the ambient cut 1.15 ->
        // 0.60 cost A luminance, IBL at 0.85 added B; the restoring
        // gain is A/(B/0.85)) - scenes 1 and 2 use it exactly.
        // Scene 3 is a deliberate override: the formula gives
        // 0.067, which would make the Garden's IBL nearly invisible;
        // 0.15 keeps it present at a measured cost of +0.82 mean
        // luminance on the darkest scene, subject to the owner's
        // look verdict. The scenes sample the one environment very
        // differently - the dark Garden's matte surfaces face its
        // bright upper half, the Study's face its dim walls - so
        // one global gain cannot hold all four means: A/B measured
        // {S0: 0.00/1.75, S1: 0.91/5.46, S2: 3.29/3.69, S3: 0.58/7.40}.
        // Scene 0's ambient is nil (A = 0), so its gain is set by
        // eye against its bright baseline instead.
        static const float iblByScene[] = {0.50f, 0.14f, 0.76f, 0.15f};
        static_assert((int)(sizeof(iblByScene) / sizeof(iblByScene[0])) == SCENE_COUNT, "one IBL gain per scene");
        pUniform1f(uLocIblAmt, iblByScene[sc]);
        float dc[4] = {0.4f, 0.4f, 0.4f, 1.0f};
        glGetLightfv(GL_LIGHT0, GL_DIFFUSE, dc);
        float lum = 0.2126f * dc[0] + 0.7152f * dc[1] + 0.0722f * dc[2];
        pUniform1f(uLocEnvScale, 0.20f + 0.80f * lum);
    }
    if (pActiveTexture) { pActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, 0); pActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D, 0); pActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, 0); pActiveTexture(GL_TEXTURE8); glBindTexture(GL_TEXTURE_2D, 0); pActiveTexture(GL_TEXTURE0); } // units 5/7 are the shadow maps', 6/8 their raw-depth twins
    pUniform1i(uLocShadowMap2, 7);
    pUniform1f(uLocShadow2, 0.0f);
    pUniform1i(uLocShadowMap, 5);
    pUniform1f(uLocShadow, 0.0f); // RenderShadowMap turns it on when a map exists
    pUniform1i(uLocDepthMap, 6);
    pUniform1i(uLocDepthMap2, 8);
    pUniform1f(uLocShPcss, 0.0f); // PCSS off until RichShadowUpdate confirms the raw-depth twins exist
    pUniform2f(uLocShCorr, 0.0f, 0.0f);
    pUniform2f(uLocShCorr2, 0.0f, 0.0f);
    pUniform1f(uLocShLightDist, 0.0f);
    pUniform2f(uLocShBlend, 11.0f, 12.5f); // defaults, so scenes that render no map this frame (the Rich Study) sample exactly as before; RichShadowUpdate overwrites them per scene
    pUniform2f(uLocShGate, 0.30f, 0.55f);
    pUniform2f(uLocShTexel, 1.0f / 1024.0f, 1.0f / 1024.0f);
    float mv[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, mv);
    {   // the view transform at frame start is a pure orbit (no scale):
        // its inverse rotation takes eye-space normals/positions back to
        // world space exactly, whatever the model transforms do
        float inv[9] = {mv[0], mv[4], mv[8], mv[1], mv[5], mv[9], mv[2], mv[6], mv[10]};
        if (pUniformMatrix3fv) pUniformMatrix3fv(uLocViewRot, 1, GL_FALSE, inv);
        pUniform3f(uLocViewT, mv[12], mv[13], mv[14]);
    }
    // world up and the lamp direction, carried into eye space
    float ux = mv[1], uy = mv[5], uz = mv[9];
    float ul = sqrtf(ux * ux + uy * uy + uz * uz);
    if (ul > 0.001f) pUniform3f(uLocUp, ux / ul, uy / ul, uz / ul);
    float ex = mv[0] * lampX + mv[4] * lampY + mv[8] * lampZ + mv[12];
    float ey = mv[1] * lampX + mv[5] * lampY + mv[9] * lampZ + mv[13];
    float ez = mv[2] * lampX + mv[6] * lampY + mv[10] * lampZ + mv[14];
    float el = sqrtf(ex * ex + ey * ey + ez * ez);
    if (el > 0.001f) pUniform3f(uLocLampDir, ex / el, ey / el, ez / el);
    pActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, richEnvIrrTex);
    pActiveTexture(GL_TEXTURE3);
    glBindTexture(GL_TEXTURE_2D, richEnvTex);
    pActiveTexture(GL_TEXTURE2);
    glBindTexture(GL_TEXTURE_2D, richDefArmTex);
    pActiveTexture(GL_TEXTURE1);
    glBindTexture(GL_TEXTURE_2D, richFlatNorTex);
    pActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, richWhiteTex);
}

void RichEnd() {
    if (!RichActive()) return;
    pUseProgram(0);
    pActiveTexture(GL_TEXTURE0);
}

// flat-colour mode for the unlit overlay draws inside the 3D pass
// (glow markers, shadow quads, contact shadows, the bulb): the
// shader outputs glColor untouched, exactly like the fixed path
void ShaderFlat() { if (RichActive()) pUniform1f(uLocFlat, 1.0f); }
void ShaderLit() { if (RichActive()) pUniform1f(uLocFlat, 0.0f); }

// v1.99.0 (Contrast Brief v4 section 6): the Rich rim's CPU side. The
// eye-space position is PIECE_RIM_POS transformed by the modelview in
// force at the window (the world camera), so the shader's rim light and
// Classic's GL_LIGHT2 are the same light. Strength is tuned per renderer
// to the same measured outcome (T2), not shared with the fixed-function
// path's specular colour.
static const float RICH_RIM_STRENGTH = 0.35f;
// (9 Dec 2026, Garden brightness fix): the piece gain per scene, Rich
// side - tuned per renderer to the same measured outcome, the rim's
// own pattern. The Garden stacks the strongest sun, the highest scene
// ambient (0.36) and a bright-sky IBL, and at the standard camera its
// white piece bodies measured 0.555 display luminance against the
// Study's 0.420 (blacks 0.045 against 0.028 - the ambient lift washing
// them). The gain acts in linear light, so the display response is
// softer than the factor: 0.75 measured 0.466, and 0.65 lands the
// whites on the Study line at 0.432 with blacks at 0.033 (from
// 0.555 / 0.045). Every other scene is unity: the complaint, and
// the measurement, are the Garden's alone. The scene's own light,
// lawn and sky are never touched - only the pieces' response, and
// only inside this window.
static const float RICH_PIECE_GAIN_BY_SCENE[] = {1.0f, 1.0f, 0.65f, 1.0f};
static_assert((int)(sizeof(RICH_PIECE_GAIN_BY_SCENE) / sizeof(RICH_PIECE_GAIN_BY_SCENE[0])) == SCENE_COUNT, "one Rich piece gain per scene");
void RichRimBegin() {
    if (!RichActive() || uLocRim < 0) return;
    float m[16];
    glGetFloatv(GL_MODELVIEW_MATRIX, m);
    float x = PIECE_RIM_POS[0], y = PIECE_RIM_POS[1], z = PIECE_RIM_POS[2];
    float ex = m[0] * x + m[4] * y + m[8] * z + m[12];
    float ey = m[1] * x + m[5] * y + m[9] * z + m[13];
    float ez = m[2] * x + m[6] * y + m[10] * z + m[14];
    pUniform3f(uLocRimPos, ex, ey, ez);
    pUniform3f(uLocRimCol, 1.0f, 0.90f, 0.76f); // warm white, linear
    pUniform1f(uLocRim, RICH_RIM_STRENGTH);
    { int sc = settings.scene < 0 ? 0 : (settings.scene > SCENE_COUNT - 1 ? SCENE_COUNT - 1 : settings.scene); pUniform1f(uLocPieceGain, RICH_PIECE_GAIN_BY_SCENE[sc]); }
}
void RichRimEnd() { if (!RichActive()) return; if (uLocRim >= 0) pUniform1f(uLocRim, 0.0f); if (uLocPieceGain >= 0) pUniform1f(uLocPieceGain, 1.0f); }

// per-surface terms for the lit path: matte = a mapless
// flat-colour material (the furniture kit) - no normal perturbation,
// no environment reflection, neutral ambient, its own exposure;
// hasNor = a real normal map is bound on unit 1
void RichSetSurface(float matte, float hasNor, float expo) {
    if (!RichActive()) return;
    pUniform1f(uLocMatte, matte);
    pUniform1f(uLocHasNor, hasNor);
    pUniform1f(uLocExpo, expo);
}

void RichShadowUpdate(unsigned int tex, const float* mat, int size, float halfWorld, unsigned int tex2, const float* mat2, float halfWorld2, unsigned int rawTex, unsigned int rawTex2, float corrU, float corrV, float corrU2, float corrV2, float lightDist) {
    if (!richOK || !pUniform1f) return;
    if (pActiveTexture) { pActiveTexture(GL_TEXTURE5); glBindTexture(GL_TEXTURE_2D, tex); pActiveTexture(GL_TEXTURE7); glBindTexture(GL_TEXTURE_2D, tex2); pActiveTexture(GL_TEXTURE6); glBindTexture(GL_TEXTURE_2D, rawTex); pActiveTexture(GL_TEXTURE8); glBindTexture(GL_TEXTURE_2D, rawTex2); pActiveTexture(GL_TEXTURE0); }
    if (pUniformMatrix4fv) { pUniformMatrix4fv(uLocShadowMat, 1, GL_FALSE, mat); pUniformMatrix4fv(uLocShadowMat2, 1, GL_FALSE, mat2); }
    pUniform2f(uLocShTexel, 1.0f / (float)size, 1.0f / (float)size);
    float texelWorld = 2.0f * halfWorld / (float)size;
    pUniform1f(uLocShBiasW, texelWorld * 1.6f); // normal-offset bias base, ~1.6 texels, slope-scaled in the vertex shader
    const ShadowConfig& cfg = CurrentShadowCfg(); // the per-scene table feeds the shader
    pUniform1f(uLocShPen, cfg.penScale); // penumbra growth per unit of blocker gap (probe heuristic; true PCSS reads lightRadius/lightAngle from the config)
    pUniform2f(uLocShBlend, cfg.blendStart, cfg.blendEnd);
    pUniform2f(uLocShGate, cfg.gateLo, cfg.gateHi);
    float texelWorld2 = 2.0f * halfWorld2 / (float)size;
    pUniform1f(uLocShBiasW2, texelWorld2 * 1.6f);
    pUniform1f(uLocShPen2, cfg.penScale * (halfWorld / halfWorld2)); // the same world softness is more texels on the tight map
    // true PCSS inputs - the raw-depth twins switch the
    // shader from the probe heuristic to a real blocker search; the
    // ortho light projection makes texture depth linear in distance,
    // so (near, far-near) converts samples to world units exactly.
    // Finite lights give a radius (the lamp: the drawn bulb, 0.30);
    // distant lights give tan(angular radius) instead.
    pUniform1f(uLocShPcss, rawTex != 0 ? 1.0f : 0.0f);
    pUniform2f(uLocShDepth, cfg.wide.nearP, cfg.wide.farP - cfg.wide.nearP);
    if (cfg.lightRadius > 0.0f) pUniform2f(uLocShLight, cfg.lightRadius, 0.0f);
    else pUniform2f(uLocShLight, tanf(cfg.lightAngle), 1.0f);
    pUniform2f(uLocShHalf, halfWorld, halfWorld2);
    pUniform2f(uLocShCorr, corrU, corrV);
    pUniform2f(uLocShCorr2, corrU2, corrV2);
    pUniform1f(uLocShLightDist, lightDist); // PCSS distances are measured from the actual light - the shadow camera sits at twice its position, so raw map depths are offset by exactly this amount
    pUniform1f(uLocShadow, 1.0f);
    pUniform1f(uLocShadow2, 1.0f);
}

// explicit material terms: rough >= 0 overrides the ARM/default
// roughness; envAmt scales the environment reflection (0 = none)
void RichSetMaterial(float rough, float envAmt) {
    if (!RichActive()) return;
    pUniform1f(uLocRough, rough);
    pUniform1f(uLocEnvAmt, envAmt);
}

// -------------------- the HDR post pipeline --------------------
// The world renders into an RGBA16F target (with its own depth+stencil)
// in linear colour - the Rich shader's uPost mode - and one composite
// finishes the picture: bloom added, the SAME ACES equation at the SAME
// 1.30 exposure the in-shader path uses, gamma once, a gentle vignette.
// The composite writes a tone-mapped LDR intermediate and FXAA samples
// THAT (never its own output) as the separate final pass. HUD and menus
// draw afterwards, on the default framebuffer, untouched.
//
// Everything here is capability-gated: the entry points must resolve,
// the float target must allocate and complete (packed depth/stencil,
// with separate depth + stencil renderbuffers as the tested fallback,
// and an RGBA32F colour retry), and every program must link. Any
// failure leaves Post unavailable and the direct Rich renderer running
// - never a fall to Classic, never a black screen. Post is Rich-only
// and is forced off in solo mode (the solo path in OnDisplay returns
// before the composite; PostBeginWorld simply never binds there).
//
// The linear inventory - every colour
// path that reaches the world target, and where it converts:
//   1. lit material output - the shader's uPost branch (this file)
//   2. flat geometry + its fog - the shader's flat branch (this file)
//   3. scene clear colour - converted at the glClearColor call (main.cpp)
//   4. additive glow effects - they ride the flat path (item 2)
//   5. board coordinates - converted at the source in DrawCoordinates
//      (render.cpp); the draw itself stays after RichEnd, but with the
//      target bound it lands inside the world image
//   6. alpha-blended world overlays - the markers and shadow quads all
//      draw through the flat path (item 2); nothing else blends into
//      the world pass
//   7. display gamma - exactly once, in the composite below
#ifndef GL_FRAMEBUFFER
#define GL_FRAMEBUFFER 0x8D40
#endif
#ifndef GL_COLOR_ATTACHMENT0
#define GL_COLOR_ATTACHMENT0 0x8CE0
#endif
#ifndef GL_DEPTH_ATTACHMENT
#define GL_DEPTH_ATTACHMENT 0x8D00
#endif
#ifndef GL_STENCIL_ATTACHMENT
#define GL_STENCIL_ATTACHMENT 0x8D20
#endif
#ifndef GL_RENDERBUFFER
#define GL_RENDERBUFFER 0x8D41
#endif
#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_RGBA32F
#define GL_RGBA32F 0x8814
#endif
#ifndef GL_DEPTH24_STENCIL8
#define GL_DEPTH24_STENCIL8 0x88F0
#endif
#ifndef GL_DEPTH_STENCIL_ATTACHMENT
#define GL_DEPTH_STENCIL_ATTACHMENT 0x821A
#endif
#ifndef GL_DEPTH_COMPONENT24
#define GL_DEPTH_COMPONENT24 0x81A6
#endif
#ifndef GL_STENCIL_INDEX8
#define GL_STENCIL_INDEX8 0x8D48
#endif
#ifndef GL_SAMPLE_BUFFERS
#define GL_SAMPLE_BUFFERS 0x80A8
#endif
#ifndef GL_SAMPLES
#define GL_SAMPLES 0x80A9
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif
#ifndef GL_MAX_RENDERBUFFER_SIZE
#define GL_MAX_RENDERBUFFER_SIZE 0x84E8
#endif
#ifndef GL_RENDERBUFFER_SAMPLES
#define GL_RENDERBUFFER_SAMPLES 0x8CAB
#endif
#ifndef GL_READ_FRAMEBUFFER
#define GL_READ_FRAMEBUFFER 0x8CA8
#endif
#ifndef GL_DRAW_FRAMEBUFFER
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#endif
#ifndef GL_READ_FRAMEBUFFER_BINDING
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_DRAW_FRAMEBUFFER_BINDING
#define GL_DRAW_FRAMEBUFFER_BINDING 0x8CA6
#endif
#ifndef GL_FRAMEBUFFER_COMPLETE
#define GL_FRAMEBUFFER_COMPLETE 0x8CD5
#endif

typedef void (*PFNPOSTGENFBO)(GLsizei, GLuint*);
typedef void (*PFNPOSTBINDFBO)(GLenum, GLuint);
typedef void (*PFNPOSTFBOTEX)(GLenum, GLenum, GLenum, GLuint, GLint);
typedef GLenum (*PFNPOSTCHECKFBO)(GLenum);
typedef void (*PFNPOSTDELFBO)(GLsizei, const GLuint*);
typedef void (*PFNPOSTGENRB)(GLsizei, GLuint*);
typedef void (*PFNPOSTBINDRB)(GLenum, GLuint);
typedef void (*PFNPOSTRBSTORAGE)(GLenum, GLenum, GLsizei, GLsizei);
typedef void (*PFNPOSTFBORB)(GLenum, GLenum, GLenum, GLuint);
typedef void (*PFNPOSTDELRB)(GLsizei, const GLuint*);
typedef void (*PFNPOSTRBSTORAGEMULTI)(GLenum, GLsizei, GLenum, GLsizei, GLsizei);
typedef void (*PFNPOSTBLITFBO)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield, GLenum);
typedef void (*PFNPOSTGETRBPARAM)(GLenum, GLenum, GLint*);
static PFNPOSTGENFBO pPostGenFbo = 0;
static PFNPOSTBINDFBO pPostBindFbo = 0;
static PFNPOSTFBOTEX pPostFboTex = 0;
static PFNPOSTCHECKFBO pPostCheckFbo = 0;
static PFNPOSTDELFBO pPostDelFbo = 0;
static PFNPOSTGENRB pPostGenRb = 0;
static PFNPOSTBINDRB pPostBindRb = 0;
static PFNPOSTRBSTORAGE pPostRbStorage = 0;
static PFNPOSTFBORB pPostFboRb = 0;
static PFNPOSTDELRB pPostDelRb = 0;
static PFNPOSTRBSTORAGEMULTI pPostRbStorageMulti = 0;
static PFNPOSTBLITFBO pPostBlitFbo = 0;              
static PFNPOSTGETRBPARAM pPostGetRbParam = 0;        

static GLuint postFbo = 0, postTex = 0, postDepthRb = 0, postStencilRb = 0;
static GLuint ldrFbo = 0, ldrTex = 0;
static GLuint bloomFboA = 0, bloomTexA = 0, bloomFboB = 0, bloomTexB = 0;
static GLuint postBrightProg = 0, postBlurProg = 0, postCompProg = 0, postFxaaProg = 0;
static GLint pbrLocTex = -1, pbrLocKnee = -1, pbLocTex = -1, pbLocDir = -1;
static GLint pcLocHdr = -1, pcLocBloom = -1, pcLocExpo = -1, pcLocBloomAmt = -1, pcLocVig = -1;
static GLint pfLocTex = -1, pfLocTexel = -1;
static int postW = 0, postH = 0;         // the size the live resources were built at
static int postFailW = -1, postFailH = -1; // a size that already failed init - not retried until the size changes
static bool postOK = false;
static float postBloomAmt = 0.55f; // STAUNTON_BLOOM overrides it for measurement runs; unset, this is the shipped value

// the HDR MSAA satellite. These resources are deliberately NOT
// part of the post lifecycle above - their failure must never
// tear the single-sample pipeline down, so they have their own
// build/free and their own latches, and the latches live outside
// the resource functions entirely (a resize frees and rebuilds
// resources; it must never clear a latch).
static GLuint msFbo = 0, msColorRb = 0, msDepthRb = 0, msStencilRb = 0;
static int postMsaaEffective = 0;      // the sample count actually in use (0 = single-sample)
static bool postMsaaFallback = false;  // an eligible request was honoured lower, or not at all
static bool msaaSessionLatch = false;  // permanent for the session: set when 2x cannot be established or a resolve fails
static int postBuiltMsaaRequest = -1;  // the settings.hdrmsaa the satellite was last built for (-1 = nothing built)
static bool postMsaaBound = false;     // the world is rendering into msFbo this frame
static bool postSkipFlag = false;      // a resolve failed: DisplayAll must skip this frame's presentation

static const char* POST_VS =
    "#version 120\n"
    "varying vec2 vUv;\n"
    "void main() { vUv = gl_MultiTexCoord0.xy; gl_Position = vec4(gl_Vertex.xy, 0.0, 1.0); }\n";

static const char* POST_BRIGHT_FS =
    "#version 120\n"
    "uniform sampler2D uTex; uniform vec2 uKnee;\n"
    "varying vec2 vUv;\n"
    // the world shader can emit isolated NaN texels (36 px at the
    // board centre in scenes 0/2/3, present in the direct path too,
    // where they render as dark specks). Stored raw in the HDR
    // target, one NaN texel poisons every blur tap that touches it
    // and the composite renders the whole smeared patch black. A
    // texel with any non-finite channel is garbage: drop it to
    // black here, at the source, so the bloom chain can never
    // contain a non-finite value. notEqual(c,c) is true exactly
    // where c is NaN (portable GLSL 1.20, no isnan needed); the
    // clamp bounds +/-Inf and any stray negative into the half range.
    "vec3 San(vec3 c) { if (any(notEqual(c, c))) return vec3(0.0); return clamp(c, vec3(0.0), vec3(65504.0)); }\n"
    "void main() {\n"
    "    vec3 c = San(texture2D(uTex, vUv).rgb);\n"
    "    float l = dot(c, vec3(0.2126, 0.7152, 0.0722));\n"
    "    float s = smoothstep(uKnee.x, uKnee.y, l);\n" // per-scene soft knee (uKnee, set from bloomKneeByScene): this game's linear range tops out near 1.0 and differs per scene, so a fixed 1.0-1.8 threshold would extract nothing anywhere
    "    gl_FragColor = vec4(c * s, 1.0);\n"
    "}\n";

static const char* POST_BLUR_FS =
    "#version 120\n"
    "uniform sampler2D uTex; uniform vec2 uDir;\n"
    "varying vec2 vUv;\n"
    "void main() {\n" // the standard 5-tap linear-sampled gaussian (effective 9 taps)
    "    vec3 c = texture2D(uTex, vUv).rgb * 0.227027;\n"
    "    c += (texture2D(uTex, vUv + uDir * 1.384615).rgb + texture2D(uTex, vUv - uDir * 1.384615).rgb) * 0.316216;\n"
    "    c += (texture2D(uTex, vUv + uDir * 3.230769).rgb + texture2D(uTex, vUv - uDir * 3.230769).rgb) * 0.070270;\n"
    "    gl_FragColor = vec4(c, 1.0);\n"
    "}\n";

// the vignette falloff is written 1.0 - smoothstep(0.35, 1.0, d).
// The reversed-edge form smoothstep(1.0, 0.35, d) is undefined in
// GLSL 1.20 (results are undefined when edge0 >= edge1) - it happened
// to evaluate as this same curve on llvmpipe, but a conforming driver
// owes nothing. Same shape: full strength at the centre, corners at
// 1.0 - uVig (0.70 at the shipped 0.30).
static const char* POST_COMP_FS =
    "#version 120\n"
    "uniform sampler2D uHdr; uniform sampler2D uBloom;\n"
    "uniform float uExpo; uniform float uBloomAmt; uniform float uVig;\n"
    "varying vec2 vUv;\n"
    "vec3 ACES(vec3 x) { return clamp((x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14), 0.0, 1.0); }\n" // the world's own equation, verbatim - the composite changes WHERE the curve is applied, not the curve
    "vec3 San(vec3 c) { if (any(notEqual(c, c))) return vec3(0.0); return clamp(c, vec3(0.0), vec3(65504.0)); }\n" // defence in depth (see POST_BRIGHT_FS): a non-finite HDR texel renders black - the direct path's local behaviour for those texels - never a smeared hole; ACES(NaN) would be undefined
    "void main() {\n"
    "    vec3 c = San(texture2D(uHdr, vUv).rgb) + San(texture2D(uBloom, vUv).rgb) * uBloomAmt;\n"
    "    c = ACES(c * uExpo);\n"
    "    c = pow(c, vec3(1.0 / 2.2));\n"
    "    float d = distance(vUv, vec2(0.5)) * 1.41421;\n" // 0 at the centre, 1 at the corners
    "    float vig = mix(1.0, 1.0 - smoothstep(0.35, 1.0, d), uVig);\n"
    "    gl_FragColor = vec4(c * vig, 1.0);\n"
    "}\n";

static const char* POST_FXAA_FS =
    "#version 120\n"
    "uniform sampler2D uTex; uniform vec2 uTexel;\n"
    "varying vec2 vUv;\n"
    "float Luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }\n"
    "void main() {\n" // FXAA console algorithm (Lottes): luma edge detect, directional two-range blend; runs on the tone-mapped LDR intermediate, never on its own output
    "    vec3 cM = texture2D(uTex, vUv).rgb;\n"
    "    float lM = Luma(cM);\n"
    "    float lNW = Luma(texture2D(uTex, vUv + vec2(-1.0, -1.0) * uTexel).rgb);\n"
    "    float lNE = Luma(texture2D(uTex, vUv + vec2(1.0, -1.0) * uTexel).rgb);\n"
    "    float lSW = Luma(texture2D(uTex, vUv + vec2(-1.0, 1.0) * uTexel).rgb);\n"
    "    float lSE = Luma(texture2D(uTex, vUv + vec2(1.0, 1.0) * uTexel).rgb);\n"
    "    float lMax = max(max(lNW, lNE), max(lSW, lSE)); lMax = max(lMax, lM);\n"
    "    float lMin = min(min(lNW, lNE), min(lSW, lSE)); lMin = min(lMin, lM);\n"
    "    if (lMax - lMin < max(0.03125, lMax * 0.125)) { gl_FragColor = vec4(cM, 1.0); return; }\n"
    "    vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));\n"
    "    float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125, 0.0078125);\n"
    "    float rcp = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);\n"
    "    dir = clamp(dir * rcp, vec2(-8.0), vec2(8.0)) * uTexel;\n"
    "    vec3 rgbA = 0.5 * (texture2D(uTex, vUv + dir * (1.0 / 3.0 - 0.5)).rgb + texture2D(uTex, vUv + dir * (2.0 / 3.0 - 0.5)).rgb);\n"
    "    vec3 rgbB = rgbA * 0.5 + 0.25 * (texture2D(uTex, vUv - dir * 0.5).rgb + texture2D(uTex, vUv + dir * 0.5).rgb);\n"
    "    float lB = Luma(rgbB);\n"
    "    gl_FragColor = vec4((lB < lMin || lB > lMax) ? rgbA : rgbB, 1.0);\n"
    "}\n";

static GLuint PostBuildProg(const char* fsSrc) {
    GLuint vs = RichCompile(GL_VERTEX_SHADER, POST_VS);
    GLuint fs = RichCompile(GL_FRAGMENT_SHADER, fsSrc);
    if (!vs || !fs) { if (vs) pDeleteShader(vs); if (fs) pDeleteShader(fs); return 0; }
    GLuint pr = pCreateProgram();
    pAttachShader(pr, vs);
    pAttachShader(pr, fs);
    pLinkProgram(pr);
    GLint ok = 0;
    pGetProgramiv(pr, GL_LINK_STATUS, &ok);
    pDeleteShader(vs);
    pDeleteShader(fs);
    if (!ok) { pDeleteProgram(pr); return 0; }
    return pr;
}

static GLuint PostMakeTex(int w, int h, GLint internal) {
    GLuint t = 0;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, internal, w, h, 0, GL_RGBA, GL_FLOAT, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    return t;
}

// the MSAA entry points load through the same wgl/glX path as
// the rest of the post pipeline, with the wglGetProcAddress sentinels
// (1, 2, 3, -1) rejected - they are not NULL but not callable either.
static void* PostMsGetProc(const char* name) {
    void* p = RichGetProc(name);
#ifdef _WIN32
    if (p == (void*)1 || p == (void*)2 || p == (void*)3 || p == (void*)-1) return NULL;
#endif
    return p;
}

// capability evidence for the resolve path - a GL >= 3.0 version
// string, or the GL_ARB_framebuffer_object token.
static bool PostMsaaCapable() {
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

static void PostFreeMsaa() {
    if (msFbo && pPostDelFbo) pPostDelFbo(1, &msFbo);
    if (msColorRb && pPostDelRb) pPostDelRb(1, &msColorRb);
    if (msDepthRb && pPostDelRb) pPostDelRb(1, &msDepthRb);
    if (msStencilRb && pPostDelRb) pPostDelRb(1, &msStencilRb);
    msFbo = msColorRb = msDepthRb = msStencilRb = 0;
    postMsaaEffective = 0;
    postBuiltMsaaRequest = -1;
    postMsaaBound = false;
}

// one ladder candidate. Exact-count admission is deliberate
// policy: glRenderbufferStorageMultisample treats its count as a
// MINIMUM, so an allocation returning more samples than requested is
// rejected and cleaned up like any other failure - a 2x request must
// never silently become 4x under a GPU budget. Every renderbuffer's
// actual count is queried (two in the packed layout, three in the
// separate depth/stencil fallback) and all must equal the candidate.
// On false, everything the attempt created is deleted.
static bool PostMsaaTryCandidate(int samples, int w, int h) {
    while (glGetError() != GL_NO_ERROR) {} // drained: the verdict below is this candidate's own
    GLuint fbo = 0, colorRb = 0, depthRb = 0, stencilRb = 0;
    pPostGenFbo(1, &fbo); pPostGenRb(1, &colorRb); pPostGenRb(1, &depthRb);
    bool ok = fbo && colorRb && depthRb;
    bool separate = false;
    GLint colorSamples = -1;
    if (ok) {
        pPostBindRb(GL_RENDERBUFFER, colorRb);
        pPostRbStorageMulti(GL_RENDERBUFFER, samples, GL_RGBA16F, w, h);
        pPostGetRbParam(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &colorSamples);
        pPostBindRb(GL_RENDERBUFFER, depthRb);
        pPostRbStorageMulti(GL_RENDERBUFFER, samples, GL_DEPTH24_STENCIL8, w, h);
        GLint depthSamples = -1;
        pPostGetRbParam(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &depthSamples);
        ok = glGetError() == GL_NO_ERROR && colorSamples == samples && depthSamples == samples;
        if (!ok) { // the packed layout failed: separate depth + stencil, three exact counts
            if (pPostDelRb) pPostDelRb(1, &depthRb);
            depthRb = 0;
            pPostGenRb(1, &depthRb); pPostGenRb(1, &stencilRb);
            if (depthRb && stencilRb) {
                while (glGetError() != GL_NO_ERROR) {}
                pPostBindRb(GL_RENDERBUFFER, depthRb);
                pPostRbStorageMulti(GL_RENDERBUFFER, samples, GL_DEPTH_COMPONENT24, w, h);
                GLint d2 = -1; pPostGetRbParam(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &d2);
                pPostBindRb(GL_RENDERBUFFER, stencilRb);
                pPostRbStorageMulti(GL_RENDERBUFFER, samples, GL_STENCIL_INDEX8, w, h);
                GLint s2 = -1; pPostGetRbParam(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &s2);
                ok = glGetError() == GL_NO_ERROR && colorSamples == samples && d2 == samples && s2 == samples;
                separate = ok;
            }
        }
    }
    if (ok) {
        pPostBindFbo(GL_FRAMEBUFFER, fbo);
        pPostFboRb(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, colorRb);
        if (separate) {
            pPostFboRb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, depthRb);
            pPostFboRb(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, stencilRb);
        } else {
            pPostFboRb(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depthRb);
        }
        ok = pPostCheckFbo(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE && glGetError() == GL_NO_ERROR;
        pPostBindFbo(GL_FRAMEBUFFER, 0);
    }
    pPostBindRb(GL_RENDERBUFFER, 0);
    if (!ok) {
        if (fbo && pPostDelFbo) pPostDelFbo(1, &fbo);
        if (colorRb && pPostDelRb) pPostDelRb(1, &colorRb);
        if (depthRb && pPostDelRb) pPostDelRb(1, &depthRb);
        if (stencilRb && pPostDelRb) pPostDelRb(1, &stencilRb);
        return false;
    }
    msFbo = fbo; msColorRb = colorRb; msDepthRb = depthRb; msStencilRb = stencilRb;
    return true;
}

// (re)build the satellite for the CURRENT settings.hdrmsaa, or
// idle it (request Off). The ladder is 4x -> 2x: a 4x failure steps
// down WITHOUT latching; only a 2x failure (or a resolve failure)
// latches the session. Owns postMsaaEffective / postMsaaFallback /
// postBuiltMsaaRequest.
static void PostBuildMsaa(int w, int h) {
    PostFreeMsaa();
    int requested = settings.hdrmsaa;
    postBuiltMsaaRequest = requested;
    postMsaaFallback = false;
    if (requested <= 0) return;
    if (msaaSessionLatch) { postMsaaFallback = true; return; }
    if (!pPostRbStorageMulti) pPostRbStorageMulti = (PFNPOSTRBSTORAGEMULTI)PostMsGetProc("glRenderbufferStorageMultisample");
    if (!pPostBlitFbo) pPostBlitFbo = (PFNPOSTBLITFBO)PostMsGetProc("glBlitFramebuffer");
    if (!pPostGetRbParam) pPostGetRbParam = (PFNPOSTGETRBPARAM)PostMsGetProc("glGetRenderbufferParameteriv");
    if (!pPostRbStorageMulti || !pPostBlitFbo || !pPostGetRbParam || !PostMsaaCapable()) {
        postMsaaFallback = true; msaaSessionLatch = true;
        fprintf(stderr, "Post: HDR MSAA unavailable (entry points missing, or GL < 3.0 without GL_ARB_framebuffer_object) - single-sample for this session\n");
        return;
    }
    GLint maxSamples = 0, maxRbSize = 0;
    glGetIntegerv(GL_MAX_SAMPLES, &maxSamples);
    glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &maxRbSize);
    if (maxRbSize > 0 && (w > maxRbSize || h > maxRbSize)) {
        postMsaaFallback = true; msaaSessionLatch = true;
        fprintf(stderr, "Post: HDR MSAA unavailable at %dx%d (GL_MAX_RENDERBUFFER_SIZE %d) - single-sample for this session\n", w, h, (int)maxRbSize);
        return;
    }
    int ladder[2]; int n = 0;
    if (requested >= 4) { ladder[n++] = 4; ladder[n++] = 2; } else ladder[n++] = 2;
    for (int i = 0; i < n; i++) {
        int cand = ladder[i];
        if (maxSamples > 0 && cand > maxSamples) continue;
        if (PostMsaaTryCandidate(cand, w, h)) {
            postMsaaEffective = cand;
            postMsaaFallback = cand != requested;
            fprintf(stderr, "Post: HDR MSAA %dx active at %dx%d%s\n", cand, w, h, postMsaaFallback ? " (stepped down from the request)" : "");
            return;
        }
    }
    postMsaaFallback = true; msaaSessionLatch = true;
    fprintf(stderr, "Post: HDR MSAA could not allocate %dx at %dx%d - single-sample for this session\n", requested, w, h);
}

// step 0 of the composite - resolve the multisample target
// into the single-sample post texture. Colour only: nothing
// downstream reads the world depth/stencil (the shadow maps are
// separate targets). Scissor is disabled around the blit (a leftover
// scissor box would clip it) and the READ/DRAW bindings are restored
// afterwards. On any GL error: the session latches MSAA off, the
// satellite is freed, and the presentation skip is raised - the
// stale post texture is never composited.
static bool PostResolveMsaa() {
    GLint readIn = 0, drawIn = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readIn);
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawIn);
    GLboolean scissorWas = glIsEnabled(GL_SCISSOR_TEST);
    if (scissorWas) glDisable(GL_SCISSOR_TEST);
    while (glGetError() != GL_NO_ERROR) {}
    pPostBindFbo(GL_READ_FRAMEBUFFER, msFbo);
    pPostBindFbo(GL_DRAW_FRAMEBUFFER, postFbo);
    pPostBlitFbo(0, 0, postW, postH, 0, 0, postW, postH, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    GLenum err = glGetError();
    pPostBindFbo(GL_READ_FRAMEBUFFER, (GLuint)readIn);
    pPostBindFbo(GL_DRAW_FRAMEBUFFER, (GLuint)drawIn);
    if (scissorWas) glEnable(GL_SCISSOR_TEST);
    if (err != GL_NO_ERROR) {
        msaaSessionLatch = true;
        PostFreeMsaa();
        postMsaaFallback = true;
        postSkipFlag = true;
        pPostBindFbo(GL_FRAMEBUFFER, 0);
        fprintf(stderr, "Post: HDR MSAA resolve failed (GL error 0x%x) - latched off for the session; the frame is not presented\n", err);
        return false;
    }
    return true;
}

// the STAUNTON_FXAA diagnostic kill (MSAA with FXAA off isolates
// the two edge treatments). Read once; the shipped value is
// unaffected when unset.
static bool PostFxaaEnvOff() {
    static int cached = -1;
    if (cached < 0) { const char* e = getenv("STAUNTON_FXAA"); cached = (e && e[0] == '0') ? 1 : 0; }
    return cached != 0;
}

static void PostFreeResources() {
    PostFreeMsaa(); // the satellite dies with the pipeline's resources; its latch (above) does not
    if (pPostBindFbo) pPostBindFbo(GL_FRAMEBUFFER, 0);
    GLuint fb[4] = {postFbo, ldrFbo, bloomFboA, bloomFboB};
    for (int i = 0; i < 4; i++) if (fb[i] && pPostDelFbo) pPostDelFbo(1, &fb[i]);
    postFbo = ldrFbo = bloomFboA = bloomFboB = 0;
    GLuint tx[4] = {postTex, ldrTex, bloomTexA, bloomTexB};
    for (int i = 0; i < 4; i++) if (tx[i]) glDeleteTextures(1, &tx[i]);
    postTex = ldrTex = bloomTexA = bloomTexB = 0;
    GLuint rb[2] = {postDepthRb, postStencilRb};
    for (int i = 0; i < 2; i++) if (rb[i] && pPostDelRb) pPostDelRb(1, &rb[i]);
    postDepthRb = postStencilRb = 0;
    postOK = false;
}

static bool PostInitResources(int w, int h) {
    if (!pPostGenFbo) {
        pPostGenFbo = (PFNPOSTGENFBO)RichGetProc("glGenFramebuffers");
        pPostBindFbo = (PFNPOSTBINDFBO)RichGetProc("glBindFramebuffer");
        pPostFboTex = (PFNPOSTFBOTEX)RichGetProc("glFramebufferTexture2D");
        pPostCheckFbo = (PFNPOSTCHECKFBO)RichGetProc("glCheckFramebufferStatus");
        pPostDelFbo = (PFNPOSTDELFBO)RichGetProc("glDeleteFramebuffers");
        pPostGenRb = (PFNPOSTGENRB)RichGetProc("glGenRenderbuffers");
        pPostBindRb = (PFNPOSTBINDRB)RichGetProc("glBindRenderbuffer");
        pPostRbStorage = (PFNPOSTRBSTORAGE)RichGetProc("glRenderbufferStorage");
        pPostFboRb = (PFNPOSTFBORB)RichGetProc("glFramebufferRenderbuffer");
        pPostDelRb = (PFNPOSTDELRB)RichGetProc("glDeleteRenderbuffers");
    }
    if (!pPostGenFbo || !pPostBindFbo || !pPostFboTex || !pPostCheckFbo || !pPostGenRb || !pPostBindRb || !pPostRbStorage || !pPostFboRb) return false;
    {   // one diagnostic: what the default framebuffer actually
        // grants for multisampling today (queried now, while it is bound)
        GLint sb = 0, sm = 0;
        glGetIntegerv(GL_SAMPLE_BUFFERS, &sb);
        glGetIntegerv(GL_SAMPLES, &sm);
        fprintf(stderr, "Post: default framebuffer SAMPLE_BUFFERS=%d SAMPLES=%d\n", (int)sb, (int)sm);
    }
    if (!postBrightProg) {
        postBrightProg = PostBuildProg(POST_BRIGHT_FS);
        if (postBrightProg) { pbrLocTex = pGetUniformLocation(postBrightProg, "uTex"); pbrLocKnee = pGetUniformLocation(postBrightProg, "uKnee"); }
    }
    if (!postBlurProg) {
        postBlurProg = PostBuildProg(POST_BLUR_FS);
        if (postBlurProg) { pbLocTex = pGetUniformLocation(postBlurProg, "uTex"); pbLocDir = pGetUniformLocation(postBlurProg, "uDir"); }
    }
    if (!postCompProg) {
        postCompProg = PostBuildProg(POST_COMP_FS);
        if (postCompProg) { pcLocHdr = pGetUniformLocation(postCompProg, "uHdr"); pcLocBloom = pGetUniformLocation(postCompProg, "uBloom"); pcLocExpo = pGetUniformLocation(postCompProg, "uExpo"); pcLocBloomAmt = pGetUniformLocation(postCompProg, "uBloomAmt"); pcLocVig = pGetUniformLocation(postCompProg, "uVig"); }
    }
    if (!postFxaaProg) {
        postFxaaProg = PostBuildProg(POST_FXAA_FS); // FXAA alone may fail: the composite then writes the screen directly
        if (postFxaaProg) { pfLocTex = pGetUniformLocation(postFxaaProg, "uTex"); pfLocTexel = pGetUniformLocation(postFxaaProg, "uTexel"); }
    }
    {
        const char* be = getenv("STAUNTON_BLOOM");
        if (be) postBloomAmt = (float)atof(be);
    }
    if (!postBrightProg || !postBlurProg || !postCompProg) {
        if (postBrightProg && pDeleteProgram) { pDeleteProgram(postBrightProg); postBrightProg = 0; }
        if (postBlurProg && pDeleteProgram) { pDeleteProgram(postBlurProg); postBlurProg = 0; }
        if (postCompProg && pDeleteProgram) { pDeleteProgram(postCompProg); postCompProg = 0; }
        if (postFxaaProg && pDeleteProgram) { pDeleteProgram(postFxaaProg); postFxaaProg = 0; }
        return false;
    }
    // the HDR world target: float colour + depth/stencil
    postTex = PostMakeTex(w, h, GL_RGBA16F);
    pPostGenFbo(1, &postFbo);
    pPostBindFbo(GL_FRAMEBUFFER, postFbo);
    pPostFboTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, postTex, 0);
    pPostGenRb(1, &postDepthRb);
    pPostBindRb(GL_RENDERBUFFER, postDepthRb);
    pPostRbStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, w, h);
    pPostFboRb(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, postDepthRb);
    bool complete = pPostCheckFbo(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (!complete) { // tested fallback: separate depth and stencil renderbuffers
        if (postStencilRb == 0) pPostGenRb(1, &postStencilRb);
        pPostBindRb(GL_RENDERBUFFER, postDepthRb);
        pPostRbStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT24, w, h);
        pPostFboRb(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, postDepthRb);
        pPostBindRb(GL_RENDERBUFFER, postStencilRb);
        pPostRbStorage(GL_RENDERBUFFER, GL_STENCIL_INDEX8, w, h);
        pPostFboRb(GL_FRAMEBUFFER, GL_STENCIL_ATTACHMENT, GL_RENDERBUFFER, postStencilRb);
        complete = pPostCheckFbo(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    if (!complete) { // last resort: a 32-bit float colour attachment
        glDeleteTextures(1, &postTex);
        postTex = PostMakeTex(w, h, GL_RGBA32F);
        pPostFboTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, postTex, 0);
        complete = pPostCheckFbo(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    pPostBindRb(GL_RENDERBUFFER, 0);
    if (!complete) { PostFreeResources(); return false; }
    // the LDR intermediate the composite writes and FXAA reads
    ldrTex = PostMakeTex(w, h, GL_RGBA);
    pPostGenFbo(1, &ldrFbo);
    pPostBindFbo(GL_FRAMEBUFFER, ldrFbo);
    pPostFboTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ldrTex, 0);
    if (pPostCheckFbo(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { PostFreeResources(); return false; }
    // the bloom pair at quarter resolution (HDR - the blur runs pre-curve)
    int bw = w / 4 < 1 ? 1 : w / 4, bh = h / 4 < 1 ? 1 : h / 4;
    bloomTexA = PostMakeTex(bw, bh, GL_RGBA16F);
    bloomTexB = PostMakeTex(bw, bh, GL_RGBA16F);
    pPostGenFbo(1, &bloomFboA);
    pPostBindFbo(GL_FRAMEBUFFER, bloomFboA);
    pPostFboTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloomTexA, 0);
    if (pPostCheckFbo(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { PostFreeResources(); return false; }
    pPostGenFbo(1, &bloomFboB);
    pPostBindFbo(GL_FRAMEBUFFER, bloomFboB);
    pPostFboTex(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, bloomTexB, 0);
    if (pPostCheckFbo(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { PostFreeResources(); return false; }
    pPostBindFbo(GL_FRAMEBUFFER, 0);
    glBindTexture(GL_TEXTURE_2D, 0);
    postW = w; postH = h;
    postOK = true;
    fprintf(stderr, "Post: HDR pipeline initialised at %dx%d (bloom %dx%d, FXAA %s)\n", w, h, bw, bh, postFxaaProg ? "on" : "unavailable - composite direct");
    return true;
}

bool PostReady() { return postOK; }

// the HDR MSAA satellite's public state (Staunton.h)
int PostHdrMsaaEffective() { return postMsaaEffective; }
bool PostHdrMsaaFallback() { return postMsaaFallback; }
bool PostHdrMsaaActive() { return postMsaaEffective > 0 && postOK && settings.post && RichActive() && soloIdx < 0; }
bool PostFxaaActive() { return postOK && settings.post && settings.fxaa && RichActive() && soloIdx < 0 && postFxaaProg != 0 && !PostFxaaEnvOff(); }
bool PostMsaaBound() { return postMsaaBound; }
bool PostSkipPresentation() { bool s = postSkipFlag; postSkipFlag = false; return s; }
bool PostTargetActive() { return g_postBound; }

bool PostBeginWorld() {
    g_postBound = false;
    if (!settings.post || !RichActive() || soloIdx >= 0) return false; // solo: forced off - the diagnostic path renders direct, as it always has
    if (!postOK || postW != winW || postH != winH) {
        if (postFailW == winW && postFailH == winH) return false; // this size already failed once - do not retry every frame
        PostFreeResources();
        if (!PostInitResources(winW, winH)) { postFailW = winW; postFailH = winH; return false; }
    }
    // the HDR MSAA satellite follows the request live - a
    // changed setting (or satellite resources freed by the resize
    // above) rebuilds or idles it here; a latched session never
    // retries. The world then renders into the multisample target
    // when one is in use, the single-sample target otherwise.
    if (settings.hdrmsaa != postBuiltMsaaRequest && !msaaSessionLatch) PostBuildMsaa(postW, postH);
    postMsaaBound = postMsaaEffective > 0 && msFbo != 0;
    pPostBindFbo(GL_FRAMEBUFFER, postMsaaBound ? msFbo : postFbo);
    g_postBound = true;
    return true;
}

static void PostQuad() {
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(-1.0f, -1.0f);
    glTexCoord2f(1.0f, 0.0f); glVertex2f(1.0f, -1.0f);
    glTexCoord2f(1.0f, 1.0f); glVertex2f(1.0f, 1.0f);
    glTexCoord2f(0.0f, 1.0f); glVertex2f(-1.0f, 1.0f);
    glEnd();
}

void PostComposite() {
    if (!g_postBound) return;
    g_postBound = false;
    // step 0: resolve the multisample world target into the
    // single-sample post texture. On failure PostResolveMsaa has
    // latched MSAA off and raised the presentation skip - return
    // without compositing the stale texture (DisplayAll skips the
    // frame's UI draw and swap).
    if (postMsaaBound) {
        postMsaaBound = false;
        if (!PostResolveMsaa()) return;
    }
    int w = postW, h = postH;
    int bw = w / 4 < 1 ? 1 : w / 4, bh = h / 4 < 1 ? 1 : h / 4;
    // GL_COLOR_BUFFER_BIT is deliberately NOT in this mask. The
    // push happens with the HDR FBO bound and the pop after binding the
    // default framebuffer; COLOR_BUFFER_BIT carries GL_DRAW_BUFFER,
    // whose saved value (GL_COLOR_ATTACHMENT0, an FBO name) is not a
    // valid draw buffer for the default framebuffer - restoring it
    // across the switch is the cross-FBO PushAttrib hazard NVIDIA's
    // EXT_framebuffer_object notes describe. Nothing in this function
    // modifies draw/read-buffer, blend or colour-mask state, so there
    // is nothing in that group it needs back; framebuffer and texture
    // bindings are restored explicitly below.
    glPushAttrib(GL_ENABLE_BIT | GL_DEPTH_BUFFER_BIT | GL_VIEWPORT_BIT | GL_TEXTURE_BIT);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_LIGHTING);
    glDisable(GL_FOG);
    glDepthMask(GL_FALSE);
    if (pActiveTexture) pActiveTexture(GL_TEXTURE0);
    // 1) bright pass: HDR highlights into bloom A at quarter resolution
    pPostBindFbo(GL_FRAMEBUFFER, bloomFboA);
    glViewport(0, 0, bw, bh);
    pUseProgram(postBrightProg);
    pUniform1i(pbrLocTex, 0);
    {   // bloom knee per scene, calibrated on the measured linear
        // HDR range of each frozen scene (frame-10 readback): scene 0
        // peaks at luminance 1.000 - its white background plateau -
        // so its knee starts AT 1.0 and nothing blooms there (correct:
        // the bare board has no glow source; blooming the void would
        // haze the whole backdrop). The Study peaks at 0.607 (the
        // lamp), the Garden at 0.973 (sun/sky peaks, max channel
        // 1.156), Midnight at 0.595 (moon/flames). Each knee sits just
        // below its scene's designed glow source. Extraction is
        // PARTIAL by design (the peaks sit below the upper knee, so
        // nothing reaches full extraction): at each scene's measured
        // peak the factor is S0 0%, Study 40%, Garden 28%, Midnight
        // 83%, and the share of pixels above the lower knee is 0.00% /
        // 4.14% / 3.44% / 2.12%. That partial extraction IS the
        // restraint. Subject to the owner's look verdict, like the
        // IBL gains.
        static const float bloomKneeByScene[][2] = {
            {1.00f, 1.60f}, {0.42f, 0.85f}, {0.80f, 1.30f}, {0.30f, 0.70f}};
        static_assert((int)(sizeof(bloomKneeByScene) / sizeof(bloomKneeByScene[0])) == SCENE_COUNT, "one bloom knee per scene");
        int sc = settings.scene < 0 ? 0 : (settings.scene > SCENE_COUNT - 1 ? SCENE_COUNT - 1 : settings.scene);
        pUniform2f(pbrLocKnee, bloomKneeByScene[sc][0], bloomKneeByScene[sc][1]);
    }
    glBindTexture(GL_TEXTURE_2D, postTex);
    PostQuad();
    // 2) blur: two H/V rounds ping-ponging A<->B (distinct source and
    //    destination textures every pass), ending back in A
    pUseProgram(postBlurProg);
    pUniform1i(pbLocTex, 0);
    for (int round = 0; round < 2; round++) {
        pPostBindFbo(GL_FRAMEBUFFER, bloomFboB);
        glBindTexture(GL_TEXTURE_2D, bloomTexA);
        pUniform2f(pbLocDir, 1.0f / (float)bw, 0.0f);
        PostQuad();
        pPostBindFbo(GL_FRAMEBUFFER, bloomFboA);
        glBindTexture(GL_TEXTURE_2D, bloomTexB);
        pUniform2f(pbLocDir, 0.0f, 1.0f / (float)bh);
        PostQuad();
    }
    // 3) composite: HDR + bloom -> ACES -> gamma -> vignette, into the
    //    LDR intermediate (or straight to the screen if FXAA is absent)
    bool useFxaa = postFxaaProg != 0 && settings.fxaa && !PostFxaaEnvOff(); // the Graphics FXAA row is the owner's switch; STAUNTON_FXAA=0 remains the diagnostic override
    pPostBindFbo(GL_FRAMEBUFFER, useFxaa ? ldrFbo : 0);
    glViewport(0, 0, w, h);
    pUseProgram(postCompProg);
    pUniform1i(pcLocHdr, 0);
    pUniform1i(pcLocBloom, 1);
    pUniform1f(pcLocExpo, 1.30f); // the one exposure - every world call site uses 1.30 (see the shader's uPost branch)
    pUniform1f(pcLocBloomAmt, postBloomAmt);
    pUniform1f(pcLocVig, 0.30f);
    if (pActiveTexture) { pActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, bloomTexA); pActiveTexture(GL_TEXTURE0); }
    glBindTexture(GL_TEXTURE_2D, postTex);
    PostQuad();
    // 4) FXAA: the separate final pass, LDR in, screen out
    if (useFxaa) {
        pPostBindFbo(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, w, h);
        pUseProgram(postFxaaProg);
        pUniform1i(pfLocTex, 0);
        pUniform2f(pfLocTexel, 1.0f / (float)w, 1.0f / (float)h);
        glBindTexture(GL_TEXTURE_2D, ldrTex);
        PostQuad();
    }
    pUseProgram(0);
    if (pActiveTexture) { pActiveTexture(GL_TEXTURE1); glBindTexture(GL_TEXTURE_2D, 0); pActiveTexture(GL_TEXTURE0); }
    glBindTexture(GL_TEXTURE_2D, 0);
    pPostBindFbo(GL_FRAMEBUFFER, 0);
    glPopAttrib();
}

// unit-0 white: for draws that are plain colour in the fixed path
void RichBindWhite() {
    if (RichActive()) glBindTexture(GL_TEXTURE_2D, richWhiteTex);
}

// quality-tier model sets: Hi = full-detail set, Lo = its
// low-poly twins; the original models/ set stays as the Low tier.
GLuint pieceListsHi[7] = {0, 0, 0, 0, 0, 0, 0};
GLuint pieceListsLo[7] = {0, 0, 0, 0, 0, 0, 0};
float MODEL_SHADOW_R_HI[7] = {0, 0.227f, 0.249f, 0.206f, 0.269f, 0.264f, 0.273f}; // Polyy.AI bake, 25 Nov 2026
float MODEL_SHADOW_R_LO[7] = {0, 0.227f, 0.248f, 0.206f, 0.269f, 0.264f, 0.273f}; // Polyy.AI low-poly bake
GLuint pieceTexLight[2][7] = {};
GLuint pieceTexDark[2][7] = {};
GLuint pieceTexLightClassic[2][7] = {};
GLuint pieceTexDarkClassic[2][7] = {};
GLuint boardTex = 0;

