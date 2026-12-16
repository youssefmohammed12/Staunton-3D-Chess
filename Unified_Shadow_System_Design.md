# Staunton — Unified Shadow System: Design Document

**Status:** Revision 2 — APPROVED by the owner 26 Nov 2026, including §5.4 Option B (true PCSS). Implementation begins at S1 (v1.43).
**Date:** 26 Nov 2026
**Supersedes:** the queued "GGX next" ordering (see §8 for the new queue)
**Scope:** Rich renderer first; Classic remains the fallback tier throughout

**Revision 2 changelog (all items verified against the source before adoption):** (1) the current Rich softness algorithm is named accurately — PCF with a depth-probe heuristic, not PCSS — and §5.4 now poses the real-PCSS decision explicitly; (2) light size is defined per light type (world radius for the lamp, angular radius for sun/moon); (3) a settings→casters mapping (§5.3) guarantees the existing `sceneshadow` / `shadows` controls keep their exact meanings; (4) two implementation traps are named as requirements — contact suppression must key on the Classic map only (§5.7), and map casters must reuse the existing animated-piece transform code (§5.2); (5) the snapping policy becomes an investigated decision with three named candidates (§5.6); (6) the configuration structure represents both cascades and their blend explicitly, with Classic's legacy parameters kept separate (§5.1); (7) stages re-cut so S2 migrates Study furniture only, and S5 retires Rich-only paths only — Classic's stencil fallbacks are permanent (§6); (8) a like-for-like performance recording protocol is a gate from S2 onward (§6).

---

## 1. Purpose

The immediate trigger is a quality defect the owner can see in motion: the Study's furniture shadows (stencil projections, repaired in v1.42.3) have binary, one-pixel edges. Under the swaying lamp those edges can only advance in discrete pixel steps, which reads as stuttering. The same hard-edge technique draws the piece shadows. No tuning inside the stencil technique removes this — it is the technique's ceiling.

The underlying condition is architectural: Staunton currently has **four different shadow arrangements** grown one problem at a time (see §2). This document designs one shadow-mapping system for the whole game, built around PCSS (percentage-closer soft shadows), migrated in stages, with every current path kept alive as a fallback until its replacement has passed on the owner's hardware.

**Non-goals:** no renderer rewrite (the existing GLSL 1.20 + FBO infrastructure is sufficient); no change to the lamp's movement, the contact-shadow system, or the Classic renderer's look; no shadow for the Study's second lamp (GL_LIGHT1) — recorded as an accepted limitation in §7.

## 2. Where we stand (verified from the source, 26 Nov 2026)

| Area | Technique today | Notes |
|---|---|---|
| Garden / Midnight (both renderers) | Shadow map, dressing casters only | Wide map per scene (half 20); Rich adds a tight cascade (half 12.5) |
| Study (Classic) | Shadow map (half 27) when it initialises; stencil pass as fallback | Contacts suppressed while the map serves |
| Study (Rich) | **No map at all** (v1.40 decision) — stencil furniture pass + contacts | The stencil pass is Study-only since v1.42.3, with per-surface projections (floor, rug) |
| Chess pieces (both renderers) | Stencil projection onto the board top only | One core projection (α 0.34) + one jittered feather pass (α 0.17) on High |
| Pieces as casters | Pieces cast **only** via the stencil pass | They do not cast into any shadow map; furniture and pieces never shadow each other |
| Rich sampling | 12-tap Poisson **PCF with a depth-probe softness heuristic** — five compare probes at the receiver's own coordinate (depth offsets 0.004–0.09), the first probe that finds light sets an estimated gap, penumbra = clamp(gap × 150, 1, 9); slope-scaled normal-offset bias (1.2 + 3.5×(1−\|N·L\|), base ≈1.6 texels); slope gate fading the map out on upright surfaces | **Not true PCSS**: no spatial blocker search, no average blocker depth, no light-size term. The filtering core is good; the softness estimate is a heuristic (see §5.4) |
| Map stability | Light view snapped to the texel grid in `RenderShadowMapEx` (v1.40) | Stops swimming; quantises small light motion (see C3) |
| Map size | `settings.mapsize` — 512 / 1024 / 2048 by preset | One size shared by both cascades |

## 3. Constraints from our own history

These are measured facts from this project's development, and the design is written around them:

- **C1 — The boiling trilogy (v1.37–v1.40).** Shadow maps on the Study's furniture failed on the owner's Quadro T1000 three times (constant bias → PCSS probes → cascade + slope bias), each time passing on the builder's software renderer. Root cause: curved and upright surfaces *receiving their own map shadows* under a constantly moving light turn sampling error into visible temporal boiling. Any design that puts the Study back on maps must answer C1 specifically, not generally.
- **C2 — The owner's screen is the only visual verdict.** Software-renderer captures prove mechanisms (coverage, seams, state bugs). Motion quality, boiling and edge behaviour are judged on the Quadro, in motion, by the owner. Every stage gate in §6 is written accordingly.
- **C3 — Snapping trades swim for step.** Texel snapping (v1.40) stabilised the maps, but a snapped light view ignores light motion smaller than one texel, then jumps. The step size is the texel size: at half 27 / 2048 the wide Study map's texel is ≈ 2.6 cm; the tight cascade's (half 12.5) is ≈ 1.2 cm. Stability budgets must be set per light, with the frustum size as the lever.
- **C4 — Measure the system you claim to measure.** v1.42.3 existed because "shadows are present" was accepted as verification while the projected pass contributed 2 pixels and the contacts did the visible work. Each stage below names the exact measurement that proves *its* claim (coverage counts, on/off diffs, motion verdicts).
- **C5 — Contacts are grounding, not shadows.** The contact pools stay, at every stage, as a separate subtle system. They are never again allowed to masquerade as evidence that cast shadows work.

## 4. Design principles

1. **One pipeline, honest receiving.** A single map pipeline casts and samples everywhere in Rich. Receiving *policy* may differ by surface class (§5.5) — that is part of the design, not a patch on it.
2. **Fallback until passed.** No existing path is deleted or disabled until its replacement passes its stage gate on the owner's screen. The stencil paths remain selectable during migration.
3. **Per-light character.** Lamp, sun and moon get different light sizes, softness and stability settings (§5.4, §5.5). One-size-fits-all shadow parameters are how the current patchwork started.
4. **Quality tiers are policy, not accidents.** Map size, tap count and PCSS on/off are set by the existing preset architecture; High targets the Quadro T1000 and is measured with the perf overlay.
5. **The lamp keeps moving.** Its sway (slowed once, v1.34.1, at the owner's verdict) is atmosphere. The rendering adapts to the light, never the reverse.

## 5. Target architecture

### 5.1 One map pipeline, table-driven, both cascades explicit

`RenderShadowMapEx` is generalised behind a per-scene configuration that names both cascades and their blend — today the tight cascade's half (12.5) and the blend band (≈11 → 12.5) are hidden constants inside `RenderShadowMap` and the shader:

```cpp
struct ShadowMapConfig {
    float half, nearP, farP;   // light frustum
    bool  snap;                // texel-snap this map's light view (see §5.6)
};

struct ShadowConfig {
    ShadowMapConfig wide;      // the scene map (Classic samples this one too)
    ShadowMapConfig tight;     // Rich-only cascade (today: half 12.5)
    float blendStart, blendEnd;

    float lightRadius;         // world-units source radius — finite lights (the lamp)
    float lightAngle;          // angular radius, radians — distant lights (sun, moon)
    float penScale;            // penumbra calibration (today's implicit 150, made explicit)

    float gateLo, gateHi;      // receiving slope-gate band (today: 0.30, 0.55)
};
```

Exactly one of `lightRadius` / `lightAngle` is meaningful per scene (§5.4). Today's frustum values (Study 27/4/50, Garden 20/10/56, Midnight 20/1/60) become rows in this table. **Classic's legacy parameters stay in a separate, frozen row set** — tuning for Rich must never move Classic's picture. Stage S1 is this refactor alone, behaviour-identical.

### 5.2 Unified casting — with the animation requirement

In Rich, the map casters for each scene become **dressing + pieces**. Consequences, all desirable: pieces shadow furniture and receive furniture shadows; the board — already a shader receiver — gets piece shadows from the same system as everything else.

**Requirement (from review): the casters must reproduce the rendered piece transforms exactly.** The logical board already holds a moving piece at its destination while the visible piece is still gliding, hopping, or — for a capture — flying. The stencil caster (`DrawShadowCasters`, render.cpp) already solves this completely: eased interpolation, hop height, the castling rook, the captured piece until t = 0.8. S3 must factor that placement logic into a shared form both passes call — not re-derive an approximation inside the shadow system. A piece and its shadow disagreeing mid-move is exactly the class of defect this programme exists to eliminate.

### 5.3 The existing settings keep their meanings

The two user controls stay independent, and the map pipeline composes its caster groups from them:

| Setting | Value | Map casters contributed |
|---|---|---|
| `sceneshadow` | Off | No dressing casters |
| `sceneshadow` | On | Furniture, trees, columns, dressing |
| `shadows` (pieces) | Off | No piece casters |
| `shadows` (pieces) | Blob | No piece casters (blob system unchanged) |
| `shadows` (pieces) | Projected | Pieces become map casters **in Rich**; in Classic, the stencil pass as today |

Enabling scene shadows must never switch piece shadows on, and Projected pieces with scene shadows off still works (the map renders with piece casters only). No quiet redefinition of what the owner already has set.

### 5.4 Soft shadows: the PCSS decision — DECIDED: Option B (owner, 26 Nov 2026)

What exists today is PCF with a depth-probe heuristic (§2): it estimates a gap from compare probes at a single coordinate. It is not PCSS — there is no blocker search and no light size anywhere in it. Two ways forward:

- **Option A — calibrate the heuristic.** Keep the probe algorithm; give it per-light parameters (probe ladder, growth factor) and tune per scene. Less invasive; the ceiling is the heuristic's: softness responds to *a* depth gap at the receiver's own texel, not to the actual blockers between light and receiver.
- **Option B — implement true PCSS (recommended).** A spatial blocker search (Poisson taps sampling **raw depth**, averaged over blockers nearer than the receiver), penumbra from the light's size and the blocker–receiver geometry, then the existing 12-tap Poisson PCF at that radius. The implementation route under our constraints: the depth textures are compare-mode, and raw-depth sampling of a compare texture is undefined (measured on Mesa in v1.38: returns 0) — so each cascade FBO gains a colour attachment storing light-view depth, written by a small caster shader used when Rich is active. Classic's fixed-function depth render is untouched. Cost: one extra texture per cascade and ≈16 raw taps for the search, inside the frustum only. The current heuristic survives as the Low tier and as the automatic fallback if the depth-colour path fails to initialise — nothing working is thrown away.

With true PCSS the light-size fields of §5.1 gain their physical meaning. One calibration note (from the S1 review): the Study's drawn bulb is a sphere of radius 0.30 (scenes.cpp), while the table's placeholder `lightRadius` is 0.35. S2 starts from the physical 0.30; the lamp shade occludes part of the sphere, so a different *effective* emitter size may prove right — but any value other than 0.30 must arrive as a documented calibration at S2's gate, not as an assumption carried in the table. penumbra grows with blocker distance for the lamp via `lightRadius`, and with depth gap scaled by `lightAngle` for the sun and moon. Desired characters — Study: firm, softening with distance; Garden: broad and soft; Midnight: soft but defined enough to keep the temple's mood — are then calibrations of one formula, not three hacks.

**Light geometry (clarified at the S2 review; corrected in v1.44.1).** The shadow camera sits at TWICE the light position (an inherited orthographic device: the projected image is unchanged, but every map depth is offset by exactly the light's distance from the origin). PCSS therefore measures all distances from the ACTUAL light: the offset — the length of the live light position, recomputed per frame because the lamp sways — is passed to the shader and subtracted from receiver and blocker distances before the penumbra formula runs. With that correction, the finite branch's blocker-distance denominator and the distant branch's search radius use true distances, and the configured `lightRadius` is the bulb's physical radius in fact, not in name only. The blocker-search radius convention is unified across branches — it equals the source radius (finite: the emitter radius; distant: tan(angle) x true receiver distance) — via an explicitly named source-diameter variable in the shader. One precision, recorded at the same review: these are distances along the orthographic light-projection axis, measured from the plane through the light — not exact Euclidean distances from the bulb to arbitrary points. The projection still approximates a positional light with parallel shadow rays; the correction makes the PCSS arithmetic consistent with that projection, it does not turn it into a fully physical point/area-light simulation.

Whichever option is chosen, the document and the UI must name it honestly: "PCSS" only if it is one.

### 5.5 Receiving policy (the slope gate, promoted to policy)

Every Rich surface already receives through the shader; the question is how much map shadow each surface class trusts:

| Surface class | Examples | Policy |
|---|---|---|
| Flat receivers | floors, rug, lawn, slab, board top, table tops | Full soft-shadow map |
| Upright / curved | furniture bodies, columns, piece bodies, bookcase sides | Map shadow faded by the slope gate (band per config); grounding from contacts + shading |
| Small props | books, radio, laptop | Full shadow on their flat tops; sides gated — watched explicitly at the Study gate (the v1.39 book-shimmer site) |

This is C1 encoded: the map is never again asked to shade the surfaces it boiled on, while flats — where the map always behaved — get its full quality.

### 5.6 Temporal stability: snapping is a decision, not a default

Texel snapping (v1.40) trades swim for step, and a tighter frustum shrinks the step without removing it. It also does not cover the whole Study: furniture outside the tight cascade is served by the wide map at 2.64 cm texels, not 1.22 cm. Before S2 commits to a policy, three candidates are investigated on the Study's lamp — the best test case in the game, a close light in constant slow motion:

1. **Current snapping** on both cascades (the baseline).
2. **Unsnapped maps** with the soft filtering of §5.4 — does proper PCSS hide the swim that made snapping necessary in the PCF era?
3. **Snapping with sub-texel correction** — snap the light view for rasterisation stability, but carry the discarded fractional offset into the sampling coordinates, so shadows can still move by sub-texel amounts. Promising and unproven here; it is investigated, not promised.

The outcome is recorded in the DEVLOG with the owner's motion verdict, and the chosen policy becomes per-light config (`snap` in §5.1, plus the correction flag if candidate 3 wins). PCF/PCSS radii are specified in **world units** and converted per map, so softness is constant across the cascade blend and the band cannot crawl.

### 5.7 The Study, specifically — and the contact trap

Stage S2 returns the Study to the map **for flat receiving**: floor and rug receive furniture shadows through the soft-shadow system; furniture uprights stay gated (§5.5); the v1.42.3 stencil pass remains in the build, selectable by an internal settings key (`studyshadows=map|stencil`), so the owner can A/B the two systems on his own screen in the same build.

**Requirement (from review): contact suppression must not follow the map flag.** Today `g_suppressContacts = useMap` in the Study draw (scenes.cpp) — correct for Classic, where the map replaces the contacts' grounding job. Rich's design keeps contacts as a permanent grounding layer (C5). If S2 simply widens `useMap` to include Rich, the existing line silently suppresses Rich's contacts. The implementation must key suppression on *the Classic map serving*, explicitly, and the S2 gate includes a contacts-present check in Rich.

### 5.8 Classic

Classic keeps its current, proven arrangement end-to-end (texgen map receiving on flats, Study stencil fallback when its map cannot initialise, piece stencil, blob option). It is the fallback tier and the low-spec path; convergence with Rich is explicitly **not** a goal of this programme, and **none of Classic's paths are retirement candidates at any stage** (§6, S5).

### 5.9 Quality tiers and the shadow system

§4.4 states the principle (tiers are policy); this section is the concrete mapping, pinned at the owner's request (26 Nov) so no stage can ship past it. The tier input is the existing **Scene detail** option (`settings.quality`: Low / Medium / High) — the preset architecture (v1.33) already bundles it with piece shadows, scene shadows and map size, and the preset label stays derived (any divergence reads Custom). The shadow policy follows the detail option itself, so a Custom combination behaves as its options say, not as a hidden tier. `sceneshadow` off still disables scene shadows at every tier (the §5.3 contract).

| Tier (Scene detail) | Rich sampling | Cascades | Raw-depth twins | Notes |
|---|---|---|---|---|
| **Low** | Probe heuristic (no blocker search) | Wide only | Not rendered | The heuristic's designated home (Option B); the two extra caster passes per cascade are saved entirely |
| **Medium** | True PCSS | Wide only | Wide only | The tight cascade and its twin are not rendered |
| **High** | True PCSS | Wide + tight | Both | Exactly S2's shipped behaviour; the Quadro target |

The heuristic also remains the automatic fallback at Medium and High if the raw twins fail to initialise (S2's behaviour, unchanged). Map size stays an independent option, as the presets already bundle it (512 / 1024 / 2048). Classic is untouched by this mapping (§5.8 stands — its tiers already act through map size, scene shadows and detail as they do today).

Implementation is owned by **S5** (§6), alongside the performance protocol: each tier is measured on the owner's Quadro under that protocol, and S5 may move a boundary (e.g. which tiers get the tight cascade) if the measured numbers demand it — any such change is recorded in the DEVLOG with its measurements. Until S5 lands, Rich runs the High row at every tier whenever scene shadows are on (S2's shipped behaviour); that is a known interim state, not the design.

## 6. Migration stages and gates

Each stage is its own version, stops for the owner's verdict, and names its proof (C4):

- **S1 — v1.43: configuration refactor.** The §5.1 table; all call sites converted; zero intended visual change. *Proof:* per-scene captures before/after are pixel-near-identical; all builds clean.
- **S2 — v1.44: the Study's furniture joins the map (Rich only).** Floor/rug receiving per §5.7, the snapping investigation of §5.6, the contact-suppression fix, the stencil A/B key. **Piece shadows do not change in this stage** — the stencil piece pass stays exactly as it is, so the furniture comparison is clean (one variable at a time). *Gate:* owner's Quadro, Study in motion — no boiling or striping on furniture, books steady on their shelves, contacts visibly present, floor/rug shadows softer than the stencil's and smooth under the sway. *Proof beside the verdict:* coverage measurement of the map's contribution on floor and rug (the v1.42.3 magenta method).
- **S3 — v1.45: pieces become map casters (Rich).** The shared animation-transform requirement of §5.2; caster groups composed per §5.3. **Scene-0 decision (from the S1 review):** the Classic board scene's table row is zero-filled because it renders no scene map today; if piece migration needs a map there, S3 must either give scene 0 a valid board-only configuration or explicitly keep the stencil path in that scene — decided and recorded at S3, not discovered during it. *Gate:* owner's screen — piece shadows contact-harden (firm at the base, soft at distance), no stepping under the lamp, the moving piece and its shadow agree through moves, hops, castling and the capture flight.
- **S4 — v1.46: Garden and Midnight under the unified system.** Unified casting (trees, columns join pieces where the scene has them) and final per-light tuning of size, softness and stability. Also carried from the S2 review: the Garden's animated casters are drawn once per map pass today, and the sway reads elapsed time per draw, so the compare and raw passes (and the two cascades) can hold slightly different tree poses — capture the animation time once per frame and reuse it for every caster pass. *Gate:* owner's screen in motion, both scenes.
- **S5 — v1.47: measurement, fallback verification, retirement of Rich-only paths, and the quality-tier wiring of §5.9.** The performance protocol below is completed for all four scenes; the fallback matrix is exercised (Rich init failure → Classic; map init failure → stencil/decal paths) and recorded. The §5.9 tier mapping is implemented and measured per tier under the same protocol; any boundary moved on the measured numbers is recorded in the DEVLOG. Also carried from the S2 review: the shader currently evaluates the wide cascade even where the tight cascade's blend weight fully replaces it — add the early-out (skip the wide PCSS evaluation when the blend weight saturates) as part of this stage's performance work; and note the shader converts both cascades' depths with the WIDE map's near/far, which is correct only while a scene's two cascades share near/far (true of every current row) — if a future row splits them, per-cascade depth uniforms are required. Also from the S3 review: scene 0's two cascades are identical frustums rendering duplicate maps — collapsing it to a single-cascade configuration is a recorded S5 optimisation candidate alongside the early-out. Retirement is limited to paths that served **Rich only** and have been replaced (e.g. the Study stencil *selection* in Rich, if S2's gate has stayed passed). **Classic's stencil fallbacks are not retired — they are Classic's map-failure behaviour, permanently.**
- **S6 — v1.48: GGX** (see below).

**Performance protocol (a gate from S2 onward, per review).** Before and after each stage, under identical scene, camera, settings and duration, record: average FPS, worst frame gap, frame-time behaviour during lamp movement (Study) or moon orbit (Midnight), at the default camera and at a close-up furniture view, with the board and pieces visible. The perf overlay (FPS + worst frame + GPU name) is the recording instrument on the owner's machine; VM numbers are relative only. No stage ships on a regression the owner can feel, whatever the averages say.

GGX (the parked board-reflection treatment, including the env camera-vector fix) follows as **v1.48**, unless the owner re-prioritises mid-programme — S2 is the natural pause point if he does.

## 7. Accepted limitations (recorded, not discovered later)

- GL_LIGHT1 (the reading-corner lamp) casts no shadow, in every renderer, as today.
- Classic and Rich will continue to differ in shadow character; Classic is a tier, not a bug.
- Map shadows exist only inside each scene's light frustum; the frustum values in §5.1 are the coverage contract.
- The tight cascade covers the board's neighbourhood (half 12.5); outside it, the wide map alone serves — the blend band is a watched item at every gate.

## 8. Queue after this document

Design approval → S1 (v1.43) → S2 (v1.44) → S3 (v1.45) → S4 (v1.46) → S5 (v1.47) → GGX (v1.48) → permanent test target → load order → cache/asset robustness → v2.0 packaging. The Windows F9 confirmation for the v1.42.x line remains owner-pending and independent of this programme.
