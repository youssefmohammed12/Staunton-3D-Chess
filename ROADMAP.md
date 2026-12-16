# Chess Game — personal project roadmap

Youssef's own game project (NOT the course project). Started 24 Nov 2026 from
helpy's one-file full chess game, after Youssef said he always wanted to
develop games and wants to build this into a real game together.

## Current state (v3.0, 13 Dec 2026)

The game is modular: fourteen C++ sources plus the vendored SheenBidi C
unit around `Staunton.h`, developed in a staging tree and pushed to this
repository per reviewed batch; `DEVLOG.md` is the authoritative history.
Four scenes (Classic, The Study, The Garden, Midnight), two renderers
(Classic fixed-function and the Rich GLSL pipeline with cascaded PCSS
shadow maps and GGX environment lighting), a full rules engine with a
three-level AI, PGN/FEN save/load, clocks, a complete settings and
Graphics system, an English/Arabic interface, the Guider pawn with
per-page guided tours, and host-and-join online play.

Since the v1.61 state archived below: the UI remake finished (shell,
HUD, Settings/Graphics pages, game-over and promotion surfaces, Phase 5
selection/highlight markers proven against framebuffer pixels); the
music switcher shipped five CC0 tracks; the Guider gained separated
Settings and Graphics guides; the full Arabic expansion landed
(SheenBidi shaping, Cairo fonts, width-aware fitting); the contrast
phase made piece legibility a measured contract (v1.99.1); markers
moved into the world pass with correct depth; and online play shipped
(host-authoritative, authenticated join codes, UPnP with manual
fallback, reconnect with resynchronisation).

A pre-release audit (10–12 Dec 2026, 69 findings) landed in reviewed
batches: online lifecycle and ownership, transactional settings and
strict PGN/FEN persistence, UI text fitting with width-aware scaling
(supported floor 640×480), hardening derivations with compile-time
assertions, code lows with atomic diagnostic writes, repository
hygiene, and a documentation pass. The release step closed the rest:
the game's own code is MIT-licensed (third-party material keeps its
own terms), music track 1 and the sound effects are recorded as
project-generated (synthesised for Staunton, 25 Nov 2026), a
full-history secret scan found no secrets in file contents or commit
messages (commit identity metadata still carries a personal email
address — an owner privacy decision before any public flip), and the
repository is complete — the 59 Study room textures and the 14 Study
room models (28 OBJ/MTL files) that existed only in staging are now
committed and blob-verified, so the repository contains the complete
Study room asset set. A clean-machine build and run remains an owner
gate (below). A marker visibility fix followed (Rich HDR
colour-space correction and a
deepened quiet dot, plus a dark-square glow correction), verified
against framebuffer pixels with Classic captures unchanged. With
the v3.0 version bump, all 69 audit findings are closed. The clean
harness: pawn 1932, ui 476, settings 50, engine 220, audio 13 checks,
0 failed.

Next, in order:

1. **Owner acceptance** — the owner's Windows build of the v3.0 tree,
   a rendered English/Arabic screen review, two-machine online
   verification over the real internet, a clean-machine build
   following the README literally, and inspection of the Release
   executable's DLL dependencies. These gates are open; nothing in
   this file should be read as claiming they have passed.
2. **Release packaging** — the standalone .exe archive (Release build,
   runtime DLLs and licence notices, asset folders) published as a
   GitHub Release. The `v3.0` tag is created together with that
   packaged release, so players get one owner-verified release point.
   Before any public flip of the repository, the owner decides how
   the commit author identity is handled.
3. **The Guider rework** — the owner judges the pawn an incomplete
   feature; after acceptance, his vision is cleared decision by
   decision and he is rebuilt as a character rather than patched.

### Archived: current state as of v1.61 (27 Nov 2026)

The game is modular: eight sources around `Staunton.h`, developed in a
staging tree and pushed to this repository per version; `DEVLOG.md` is the
authoritative history. Four scenes (Classic, Study, Garden, Midnight), two
renderers (Classic fixed-function and the Rich GLSL pipeline with cascaded
PCSS shadow maps), a full rules engine with a three-level AI, PGN save/load,
clocks, and a complete settings system.

Since v1.45: the unified shadow programme finished (S4/S5, quality-tier
wiring), the in-game test system shipped (v1.51–v1.53, two suites), and the
scene-0 shadow cache landed (v1.50). The Study shadow-cache quantisation
experiment (v1.54) was measured, prototyped and rejected on the owner's
motion verdict, closing the performance investigation: Rich High's GPU cost
is its feature bundle (tight cascade, high-detail pieces, High-only props,
inlaid board), not a defect. v1.56–v1.59 gave every Graphics option a plain
description plus visual-impact / performance-cost meters, corrected through
ChatGPT's review rounds. v1.60 brought whole-shader GGX to the Rich
renderer (true GGX-prefiltered environment, Karis fit, per-light diffuse
energy split, synthetic lamp lobes removed) — source-reviewed by ChatGPT
and accepted by the owner. v1.61 is ChatGPT's full-code-audit batch in one
push: OBJ cache recovery, undo ply selection, captured-piece stencil
shadows, compact PGN move numbers, search termination and draw
recognition, WAV hardening, atomic settings/cache writes, the zero-height
window guard, an env-asset source fingerprint, Rich init validation and
cleanup, and a permanent headless engine test target (`engine_tests.cpp`,
41 checks, no window needed).

Next: the v2.0 packaging (standalone .exe; assets resolved relative to
the executable). After that, the first post-v2.0 candidate is online play
with a friend — host-and-join between two players, moves-only
synchronisation, no server, accounts or matchmaking.

## How we work
- helpy is the builder; Youssef directs features, tests on his laptop, judges.
- One master tree, versioned per release (v1, v1.1, ... v1.41) and pushed
  to GitHub; Youssef pulls with GitHub Desktop and builds with F9.
- Loop: he picks a milestone -> helpy builds + verifies (compile + test
  suites + rendered checks) -> ChatGPT reviews the diff -> pushes only on
  Youssef's word -> he runs it and reports what he sees -> repeat.
- The visuals/camera come from his course-project code grown up, so he can
  tweak profiles, colours and camera values himself; helpy explains any part
  of the engine part-by-part when he asks, same as the course build.

## Versions
- **v1 (done 24 Nov 2026)** — full rules, AI (depth 3), clocks, HUD, notation,
  undo/flip/restart. Engine verified: perft 20 / 400 / 8902, Fool's mate,
  castling, en passant, promotion tests all pass.
- **v1.1 — feel (done 24 Nov 2026)** — pieces glide with a hop (knights jump
  higher), clickable promotion picker (four spinning 3D pieces in a panel;
  keys still work), captured pieces as mini 3D pieces on widened board trays,
  reworked profiles (curved feet, capped crowns) + glossy ebony / warm ivory
  materials. Also fixed a v1 bug helpy caught by rendering the game herself:
  the HUD was drawn after the buffer swap, so clocks/status never appeared.
  Verified: compiles clean, engine tests pass, headless renders inspected.
- **v1.2 — brain (done 24 Nov 2026)** — piece-square-table evaluation,
  move-ordered alpha-beta with quiescence search, a small opening book,
  three difficulty levels (keys 1/2/3), the AI can play either colour
  (A toggles, C switches side), hint key (H) and a live evaluation bar.
  Also carries Youssef's v1.1 fixes: the knight rebuilt as an extruded
  horse-head profile with a muzzle, the bishop slimmed with a deeper
  mitre slot, the last-move highlight made parity-aware (soft cream /
  dark olive instead of one bright patch), and the glide shadow no
  longer lightens mid-hop. Verified: compiles clean; perft, mate-in-1,
  book and eval tests pass; depth-4 root search ~1 s on the throttled
  VM (faster on his laptop); headless renders inspected.
- **v1.3 — real pieces (done 24 Nov 2026)** — all six pieces are true 3D
  models now: a Staunton set by Grab3D (CC0 1.0, public domain), downloaded
  as one combined GLB, split into per-piece OBJs, normalized (base centred,
  ground at y=0, king 1.30 tall) and loaded at startup into display lists
  from the `models/` folder beside the game. Youssef asked for this after
  the extruded-profile knight still read as a rocket. The built-in lathe
  pieces remain as an automatic fallback if a model file is missing.
  Facing verified from headless renders: knights and bishop slits face
  their opponent. Verified: compiles clean, full engine suite passes.
  **v1.3.1 fix round (25 Nov 2026, Youssef's catches):** he reported the
  knight looked rotated sideways and the blob shadows fit neither the
  pieces nor the board. He was right on the knight — a marker test (red
  ball at +Z, blue at +X, no eyeballing) proved the model faced −X, not
  +Z; the earlier crop-based "verification" had misread a profile as a
  back view. Knight rebaked rotated +90° and re-proven with the same
  marker test; the bishop's slit was measured geometrically and already
  faced +Z, so it was left alone. Shadows are now sized per piece from
  each model's measured base radius (0.21–0.27 instead of the fixed
  0.36 disc sized for the wider lathe pieces). Engine untouched.
- **v1.4 — real app (done 25 Nov 2026)** — save/load games as PGN (P/L,
  round-trip tested), step through the game move by move with the arrow
  keys (board, trays, eval and clocks all follow the viewed position),
  four board themes (T: Classic, Walnut, Tournament, Slate), time
  controls with Fischer increment (K: 10+0, 5+0, 3+2, 5+3, 15+10, no
  clock; increment verified to the second).
- **v1.5 — finish the match (done 25 Nov 2026)** — resign with a
  two-press confirm (X), draw offers the AI judges by the evaluation
  (D; in two-player the opponent accepts with D or declines by moving),
  a game-over result panel (N for a new game), real sound effects from
  a sounds/ folder with the beeps as fallback, and the Alt-Tab freeze
  fix (redraw on window restore + a timer watchdog).
- **v1.6 — the menu (done 25 Nov 2026)** — start menu over the
  orbiting board (mode, difficulty, colour, clock and theme chosen
  on the menu), a proper Controls screen, an Esc pause menu, and
  quiet looping music (M toggles).
- **v1.7 — settings (done 25 Nov 2026, pulled forward at Youssef's
  call)** — a Settings screen in the menu and pause: music volume,
  effects volume, shadows Off/Low/High, animation on/off, camera
  speed; persisted to settings.txt. Next on the presentation
  track: v1.8 background scenes, v1.9 dynamic shadows.
- **More updates to come** — Youssef (25 Nov 2026): v1.5 is not the
  last feature update; the game is still far from what he wants. The
  .exe release stays LAST, after the feature work is done.
- **Youssef's vision (25 Nov 2026):** the game must stop feeling like
  a demo and start feeling like a REAL game — presentation and
  atmosphere, not only mechanics. In his words: a menu for the game,
  better controls representation, background scenes that add weight,
  good graphics, shadows that move with the camera/light, and a
  settings screen to tweak things. Update order reshaped around it:
  v1.6 the menu (+ a proper controls screen, pause), v1.7 the first
  background scene(s), v1.8 real dynamic shadows, v1.9 settings.
  The mechanics backlog (FEN positions, resume, opening names,
  auto-flip, clock tenths) slots in after the presentation track.
- **v2.0 — the .exe release** — Release build, custom icon and name,
  freeglut.dll bundled beside the exe, zipped so it runs on any Windows PC
  with no Code::Blocks installed. (The version string reached v3.0 on
  13 Dec 2026 with the audit complete; the packaged .exe archive is
  still ahead. Online play, once listed here as post-v2.0, has already
  shipped.)

## The .exe facts
- Every F9 already produces an .exe in the project's bin\Debug.
- Standalone = Release-build .exe + freeglut.dll + the asset folders
  (`models/`, `models-hi/`, `models-lo/`, `models-room/`, `textures/`,
  `sounds/`, `fonts/`). The game resolves assets, `settings.txt` and
  `game.pgn` relative to its working directory, so the folders sit
  beside the exe and the game is launched from that folder. The asset
  payload is 330.66 MiB (346.72 MB), not a few hundred KB.
- Unsigned indie .exe: Windows SmartScreen may warn on first run — normal.

## Parking lot (far future, hard)
- Rematch in online play (past the first release), 3D piece themes.

## Guardrail
Side project for joy. Studies, the EPFL deadline (29 Nov 2026) and
freelancing come first; this gets the leftover energy, not the needed energy.

- v1.10 — DONE 25 Nov 2026: moving light (Garden sun arc, Midnight moon orbit, Study lamp sway); shadows trace the live light.
- v1.11 — DONE 25 Nov 2026: Graphics tab + Quality tiers (Low = pre-v1.11 look; Medium = AA + wood grain; High = + bevelled tiles, lacquer specular, soft shadows).
- Visual overhaul track (Youssef, 25 Nov 2026): richer scenes and surfaces across the whole game — after the shadows step, version by version.
