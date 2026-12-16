# Development log — Staunton

Every version since the first build, newest last. Started 24 November
2026 as a one-evening experiment; became a full project the same night.

## v1 — First full game · 24 Nov 2026

- Complete rules engine on an 8×8 board array: castling with all
  conditions, en passant, four-way promotion, checkmate/stalemate,
  fifty-move rule, threefold repetition, insufficient material.
  Verified before delivery: perft(1)=20, perft(2)=400, perft(3)=8902 —
  the known-correct values — plus Fool's mate, castling and en-passant
  probes.
- Pieces built as lathe-turned profiles with one shared helper; lighting,
  blob shadows, board coordinates.
- Legal-move dots and capture rings; selected square gold, last-move
  tint, king-in-check tint.
- HUD: 10-minute clocks, status line, captured pieces as letters,
  material difference, recent moves in algebraic notation.
- Undo (U), restart (R), board flip (F); promotion by keyboard.
- Optional AI: negamax alpha-beta, material + small positional score,
  near-best move variety. Windows beeps on move/capture/check.

## v1.1 — "Feel" · 24 Nov 2026

- Pieces **glide** between squares with smoothstep easing and a hop
  (knights hop higher); castling glides the rook too; input locks during
  the animation; the AI answers only after the player's glide lands.
- **Clickable promotion picker**: four slowly spinning 3D pieces
  (queen/rook/bishop/knight) instead of keyboard-only promotion.
- Captured pieces now collect as **mini 3D pieces on side trays**
  (the board frame was widened to fit them); the captured-as-letters
  HUD lines were removed.
- Piece profiles refined (concave feet, 36-slice lathes) and materials
  split: ivory for White, glossy ebony for Black.
- Bug found by screenshot and fixed: the HUD had been drawn **after**
  the buffer swap, so in v1 the clocks and status were never actually
  visible. Also fixed hollow-looking queen/king crowns (open profile
  tops) and a hole that let the human move Black's pieces during the
  AI's turn.

## v1.2 — "Brain" · 24 Nov 2026

Focus of this round: the knight and bishop models, and the last-move
highlight.

- Knight rebuilt as an extruded horse-head silhouette with a rounded
  muzzle and eyes; bishop slimmed with a deeper mitre slot and a
  pointed tip.
- Last-move highlight made parity-aware (soft cream on light squares,
  deep olive on dark) instead of one pale colour glowing on both; the
  glide shadow no longer lightens mid-hop.
- Evaluation upgraded: piece-square tables for all six piece types,
  bishop-pair bonus.
- Search upgraded: MVV-LVA move ordering at every node and a
  quiescence search (captures/promotions) to stop horizon blunders.
- Opening book: eight known lines (Ruy Lopez, Italian, Sicilian,
  French, Caro-Kann, Queen's Gambit Declined, Nimzo-Indian, King's
  Gambit) with randomised continuation picks.
- Difficulty levels (keys 1/2/3): Easy searches depth 2 with a
  tolerance band and occasional blunders; Medium depth 3; Hard depth 4.
- The AI can play either colour (A toggles it, C switches its side).
- Hint key (H) marks the engine's suggested move on the board; a live
  **evaluation bar** runs down the left edge of the window.
- Verified: engine suite green, including a mate-in-1 position the
  engine solves exactly; depth-4 search ≈ 1 second from a middlegame.

## v1.3 — "Real pieces" · 24 Nov 2026

- All six pieces replaced with **real Staunton 3D models** (Grab3D,
  CC0): the combined model file was split into per-piece OBJ files,
  normalised to one scale, and the game loads them from `models/`
  into display lists. The promotion picker and the captured trays use
  the same models.
- The lathe-built pieces remain in the code as an automatic fallback:
  if the models folder is missing, the game still runs.
- This model set's king has a ball finial instead of a cross (the
  set author's choice).

## v1.3.1 — Facing + shadow fixes · 25 Nov 2026

Two defects caught in play-testing: the knight looked rotated
sideways, and the shadows fit neither the pieces nor the board.

- **Knight facing**: measured, not eyeballed — a marker test (red
  sphere at +Z, blue at +X) proved the model faced −X (full sideways),
  so the first "verified facing" claim in v1.3 was wrong. The knight
  was rebaked rotated +90° and re-proven with the same marker test.
  The bishop's slit was measured geometrically (groove-angle analysis)
  and already faced +Z, so it was left untouched.
- **Shadows**: the blob shadow was one fixed 0.36-radius disc sized
  for the old, wider lathe pieces, so it ringed the slimmer models.
  Each piece's shadow is now sized from its model's measured base
  radius (0.21–0.27), with the offset scaled to match.
- Engine code untouched in this round.

## v1.3.2 — Knight centring fix · 25 Nov 2026

- Play-testing found the knight still did not sit centred on its
  square. Measured, not eyeballed: the knight's base disc centre was at
  z = −0.0375 while every other piece's base sits at exactly (0, 0) —
  a leftover of the v1.3.1 rotation rebake, which centred the piece's
  bounding box rather than its base.
- Fix: translated knight.obj by +0.0375 in z so the base disc centre is
  exactly (0, 0), matching the other five pieces. Re-measured after the
  fix (disc centre and vertex centroid both 0.0000) and verified in a
  start-position render. No code change in this round.

## v1.4 — Real app · 25 Nov 2026

- **PGN save/load (P / L):** P writes `game.pgn` beside the game with
  tag headers and full SAN movetext; L reads it back and replays the
  game move by move. Verified by round-trip tests: Scholar's mate and
  an en-passant + castling game both save, reload and land on the
  identical position with an identical move log. Loading is forgiving
  (move numbers, results, comments, +/#, 0-0 castling all accepted);
  variations in foreign files are not followed.
- **Step-through review (Left/Right arrows):** walk the whole game
  backwards and forwards; the board, captured trays, eval bar and
  last-move highlight all follow the position being viewed, the clocks
  pause, and U (or stepping past the end) returns to the live game.
- **Themes (T):** Classic (black & white), Walnut, Tournament
  (green/cream) and Slate — board, frame and coordinate colours.
- **Time controls (K):** 10+0, 5+0, 3+2, 5+3, 15+10 and No clock, with
  Fischer increment added after each move (verified: 3+2 gives the
  mover exactly +2 s). K applies immediately before a game or after it
  ends; mid-game it sets up the next game.
- Engine untouched: perft 20 / 400 / 8902 still exact, plus new tests
  for PGN round-trips, review, promotion SAN and the increment.

## v1.3.3 — Knight facing fix · 25 Nov 2026

- The centring report turned out to concern where the knight LOOKS,
  not where it stands. Measured numerically this time (no renders):
  the head's long axis (PCA over the mesh vertices) sat at yaw
  +20.0 degrees in every height band, neck to ears, and the muzzle
  tip at +27.8 degrees. The v1.3.1 rebake had rotated the piece
  exactly +90 degrees, but the source knight's facing was never
  exactly on-axis, leaving a 20-degree turn — the knight was glancing
  to its left. The earlier "verified facing" was a judgement call on
  a render; this one is arithmetic.
- Fix: rotated knight.obj by -20 degrees about the base axis (vertices
  and normals). Re-measured: long-axis yaw 0.00 degrees in every band,
  base disc centre still exactly (0, 0), and a dead-ahead camera test
  shows the face straight-on toward +Z. No code change.

## v1.5 — Finish the match · 25 Nov 2026

- **Resign (X):** press once to arm ("press X again to resign", 4 s
  window), again to confirm. The side to move resigns; any other key
  or click disarms it.
- **Draw offers (D):** against the AI it decides from the evaluation —
  accepts when it is not better than half a pawn, declines when
  winning, and will not hear a second offer until a move is played.
  Two-player: D offers, the opponent's D accepts, any move declines.
- **Game-over panel:** a centred result banner (winner + how: mate,
  time, resignation, stalemate, fifty-move, threefold, agreement)
  with N for a new game, arrows to review, P to save the PGN. Hidden
  while reviewing so the board stays visible.
- **Real sounds:** move / capture / check / game-end WAVs in a
  `sounds/` folder beside the game, played through winmm loaded at
  runtime (no extra linker library needed); MessageBeep remains the
  fallback when the files are absent. The WAVs are binary, so they
  are committed through GitHub Desktop (the connector channel is
  text-only).
- **Alt-Tab freeze fix:** the game now forces a redraw when the window
  is shown/retained again or the pointer re-enters it, and an idle
  watchdog restarts the 16 ms timer chain if it ever stalls (a
  healthy chain ticks every ~16 ms and never trips it). The stall
  cannot be reproduced on the Linux build VM; final validation is
  on the target Windows machine.
- Tests: full v1.4 suite still green, plus resign, draw accept/decline
  against the AI, hot-seat draw accept/decline, game-over text and
  the watchdog.

## v1.6 — The Menu · 25 Nov 2026

- **Start menu:** the game now opens on a menu over the live board,
  which slowly orbits behind a dark veil. STAUNTON title in stroke
  lettering; rows: Play vs AI, Two Players, Load PGN, then settings
  changed right on the menu — Difficulty, Play as (White/Black),
  Time control, Theme — then Controls and Quit. Mouse hover/click
  and arrow keys + Enter both work.
- **Controls screen:** every binding in two clean columns (gold keys,
  white actions) instead of the tiny footer lines. Reached from the
  menu or from pause; Esc or click goes back.
- **Pause (Esc):** its own small menu — Resume, Controls, Restart
  game, Main menu, Quit. Clocks and the AI wait while paused.
- **Music:** a quiet 64-second composed loop (A-minor pads with
  sparse plucked notes, seamless) in sounds/music.wav, played on its
  own MCI channel so move sounds never cut it. M toggles it. Like
  the other WAVs, it is committed through GitHub Desktop.
- The in-game keys all still work exactly as before; the menu is an
  addition, not a replacement. Full v1.5 test suite still green.

## v1.6.1 — Music fix · 25 Nov 2026

- The v1.6 music used the legacy MCI channel: on Windows it opened
  silently and never played (the file itself was fine — it played in
  a media player, and the sound effects worked). Playback rebuilt on
  the waveOut API: the WAV is parsed and loaded into memory, then
  looped as one buffer on its own audio stream at ~35% volume;
  M pauses/resumes it. Verified by cross-compiling the full game for
  Windows (MinGW), not just the Linux build.

## v1.7 — Settings · 25 Nov 2026

- **Settings screen** (moved forward from the v1.9 plan; reachable
  from the main menu and from pause): Music volume and Effects
  volume as separate 0–100% controls, Shadows Off/Low/High (High =
  a softer two-layer shadow), Piece animation on/off, Camera speed
  Slow/Normal/Fast. Changed with Left/Right, the mouse, or Enter;
  saved to settings.txt automatically and reloaded at startup, so
  settings persist between runs.
- Effects moved onto the waveOut engine too (a pool of voices,
  samples scaled by the effects volume) so their volume is real;
  PlaySound remains the fallback when a WAV is missing. Music
  volume now comes from the setting (default 35%, the level
  v1.6.1 shipped with).
- Verified: full regression suite green, settings persistence
  round-trip test green, Windows cross-compile clean, menu and
  settings screens render-checked.

## v1.7.1 — Fixes · 25 Nov 2026

Three fixes from play-testing:
- **AI froze with piece animation off:** the AI was chained to the
  animation finishing; with animation off no animation ever ran,
  so the handover never fired. The timer now hands over whenever
  no animation is active (regression-tested both ways).
- **Alt-Tab freeze, round two:** the v1.5 watchdog only ran on
  idle. Now every window event — repaint, mouse move, click, key,
  regaining focus — checks the timer chain and restarts it if it
  died while the game was in the background.
- **On-screen arrows:** clicking a setting cycled it forward
  wherever the click landed. Now the click side decides, in Settings
  and in the main menu alike: left of centre = back (<), right of
  centre = forward (>), middle = just select. Keyboard arrows
  unchanged.

## v1.7.2 — Fixes · 25 Nov 2026

- **Arrow-true clicks:** in Settings and the main menu, only the
  on-screen arrow itself (or ~26 px around it) changes a value
  now; clicking the label just selects the row. The arrows are
  drawn separately from the label: on the selected row they
  breathe gently, and a pressed arrow pops in its direction.
- **Alt-Tab freeze, attacked at the OS level:** the game loop's
  heartbeat was GLUT's one-shot timer chain, which can lose an
  event while the window is backgrounded. A Windows SetTimer now
  pokes the game 10x per second through the message queue and
  restarts the chain if it ever stalls — on top of the v1.7.1
  event-driven revivals. (One freeze was still observed on v1.7.1
  under Alt-Tab stress, which is what prompted this round.)

## v1.8 — Scenes · 25 Nov 2026

The board sits in a place now. Four scenes, each with its own
light colour/position, ambient, fog and set dressing:
- **Classic** — the original empty white, unchanged.
- **The Study** — warm dark room: wooden floor, a heavy table
  under the board, walls, lamplight.
- **The Garden** — two-tone lawn, the board on a stone slab,
  bushes and trees around (they appear as you orbit).
- **Midnight** — dark floor, slate slab, stars, cool moonlight.
Chosen in Settings (new Scene row), cycled in game with **B**,
remembered between runs. HUD text switches to light ink in the
dark scenes so status/clocks stay readable. Caught while
verifying: the garden/midnight slab tops were exactly coplanar
with the lawn/floor, which striped at grazing angles — the slabs
now stand 0.02 proud.
Next on the presentation track: v1.9 dynamic shadows.

## v1.9 — Real shadows · 25 Nov 2026

- **Scene row in the main menu** now, next to Theme (in v1.8 it
  was only in Settings).
- **Shadows = High is real now:** each piece's actual silhouette
  is projected from the scene's light onto the board through the
  stencil buffer and darkened exactly once. Shadows lean away
  from each scene's light, keep the piece's shape, and stretch
  while a piece hops. Low keeps the classic blobs; Off is off.
  (Verification caught the first pass speckling — the depth test
  was punching holes in the stencil footprint; the footprint
  pass now runs depth-free.)
- Noted for later: a full visual overhaul of the scenes and
  surfaces — v1.9 is the first step of it.

## v1.10 — Moving light · 25 Nov 2026

Goal of this round: shadows that move by tracing the sun. The
scene light is alive, and because lighting and shadow projection
read the same live position every frame, the shadows trace it
exactly.
- **The Garden:** the sun arcs across the sky in 180 s — long
  warm morning shadows, short noon shadows, long evening ones
  the other way; the light warms and the sky/fog tint as it
  lowers. Verified with two captures 30 s apart in one run:
  shadows visibly shortened and swung as the sun climbed.
- **Midnight:** the moon circles slowly (240 s); shadows creep
  around the pieces.
- **The Study:** the lamp sways gently (7 s period); the light
  and shadows breathe.
- **Classic:** fixed, as the reference scene.

## v1.11 — Graphics tab + quality tiers · 25 Nov 2026

Design: a dedicated Graphics tab, and quality tiers with the
existing rendering as Low.
- **Graphics tab** (main menu + pause): Shadows first, Piece
  animation, Quality, Back — same arrows/navigation as Settings.
  Settings keeps Music, Effects, Camera speed, Scene.
- **Quality** (persisted, default High): Low = the exact look up
  to v1.10. Medium adds anti-aliasing and generated wood grain
  (procedural textures, no files: pale maple on White, deep
  walnut on Black, grain running like lathe-turned wood; the
  frame's top apron got its own UV'd strips after the GLUT cube
  proved to have unusable texcoords). High adds bevelled inlaid
  board tiles, a polished lacquer specular, and soft-edged
  projected shadows (a second jittered stencil pass feathers
  the fringe; the shadow fill rides at tile height).
- First texture pass was too tan/dark — lightened the maple and
  deepened the walnut before shipping, verified by crops.

## v1.11.1 — Performance pass · 25 Nov 2026

Performance investigation: the game felt laggy on the target
laptop. Root cause found in the repo's own project file: the
Code::Blocks Debug target (what F9 builds) had -g and NO
optimization, so every F9 build to that point was unoptimized —
the AI search suffers most. Fix shipped in the repo: Staunton.cbp's
Debug target now also carries -O2 (Release already had it), so
the usual Pull → F9 workflow produces an optimized build.
In-game: a Performance overlay row in the Graphics tab shows
FPS, worst frame gap and AI think time (measured around the
search), so lag can be diagnosed from the overlay instead of
guessed. Soft-shadow fringe pass no longer re-projects the
captured trays. (Note: the build VM's software renderer manages
14 FPS at High — not representative of the target hardware.)

## v1.11.2 — Smooth camera · 25 Nov 2026

The remaining lag was isolated to camera dragging. Input now moves a
camera TARGET (drag, wheel, flip, menu orbit) and the camera
eases toward it every frame (1 - exp(-16 dt)), so mouse events
arriving in bursts read as a glide instead of steps.

## v1.12 — New pieces + board rework · 25 Nov 2026

Pieces: the Polyy.AI CC0 Staunton set (itch.io; downloaded through
the browser after itch.io's API refused scripted access).
High = full detail (~55k tris/piece), Medium = the pack's own
low-poly twins (~4.3k), Low = the original Grab3D set. Baked to
game scale (king 1.30, tournament ratios), base radii measured
per piece; the knight measured yaw 0.0 deg — it faces +Z as
documented, no correction needed. The king has a proper cross
at last. The pack's own textures were REJECTED: AI-generated,
with dark blotches baked in that speckled the light pieces —
the set runs on the game's procedural maple/walnut (cylindrical
UVs) and looks cleaner for it. Board: the frame now wears Poly
Haven's CC0 dark wooden planks (textures/planks.bmp, real
photographed wood) on Medium/High. Assets ship as a zip (they
are large/binary); the game falls back to the old set gracefully
until they are extracted.

## v1.12.1 — Lean shadows · 25 Nov 2026

Problem: ~1 FPS on High with the new piece set. First fix:
the shadow casters were drawing the FULL-detail lists twice
more per frame (core + fringe stencil passes) with full
material/texture setup. Casters now project the low-poly lists
(same silhouettes) with no material/texture state. Open at the
time: whether Windows was running the game on the discrete GPU
at all. Resolved the same day: it was not — the exe had been
assigned to the integrated GPU, and forcing High performance
for it in Windows Graphics settings restored 62 FPS.

## v1.12.2 — Startup + think budget · 25 Nov 2026

Startup: the OBJ loader is now a fast pointer parser (was
istringstream per line) with a binary cache — each .obj gets a
.obj.bin twin (gitignored); later launches read floats, not
text. Only the tiers the settings can use are loaded (High
loads all; Medium skips the 29 MB full-detail parse; Low skips
both new sets); raising quality/shadows mid-session tops up on
demand. AI: iterative deepening under a hard budget — 0.3 s
Easy, 0.8 s Medium, 1.5 s Hard — verified in a sharp middlegame
where the uncapped search ground far past the cap: the AI
answered in 1503 ms with the best move of the last completed
depth. Hint capped at 0.6 s the same way.

## v1.13 — Board + scenes rework · 25 Nov 2026

Board: squares carry a neutral wood grain under every theme
(Medium+; lacquer specular on High). The frame is built up —
inset darker plinth, plank rails with real UVs (new TexBox
helper), a maple inlay line, a raised outer lip — same outer
dimensions and heights, so coordinates, trays and the shadow
footprint are untouched. Scenes: Study gets a plank floor, a
bordered rug, a plank table, wainscot walls, books and a
hanging lamp whose shade and bulb ride the swaying light;
Garden gets a mottled grass lawn, a grain-stone slab, hedges,
three-sphere canopies, two-tone bushes and 70 deterministic
flowers; Midnight gets a dark plank floor, cypress cones and
a visible moon on the light's orbit path (draw path verified
by a placement probe). All four scenes render-verified.

## v1.14 — Printed coordinates + pro markers · 25 Nov 2026

Problem: the coordinates floated (bitmap billboards at y=0.02,
on White's two rails only). They are now stroke glyphs printed
flat on all four rails — carved two-tone print (dark underlay
offset in the reader's frame + theme ivory on top; Classic's
coord colour changed from dark brown to warm ivory to match).
Markers reworked to flat translucent overlays: last move is a
soft warm wash on both squares, check a soft red wash, the
selection is a gold wash with a crisp inset border, legal
moves are flat green discs and captures clean flat rings
(the 3D blobs and torus are gone); the hint matches in cyan.
Settings screen gained a Board theme row (pause → Settings),
so the board changes mid-game without the main menu.
Render-verified with a forced 1.e4 e5 + Ng1-selected state.

## v1.15 — Usability pass · 25 Nov 2026

Coordinates: the printed glyphs shrink from 0.30 to 0.21 of a
square — print size, not signage. Markers rebuilt to the
proportions the major chess sites converged on (Chessground's
published measurements): move dots at 32% of the square, drawn
as two layered discs; capture rings at 94% of the square,
under the piece. Both use a mid-grey that stays visible on
light and dark squares alike — the first pass used near-black,
which disappeared on this board's black squares, and a green
that clashed with the Tournament theme. Last move is a
yellow-green wash on both squares; check is a layered red
glow under the king instead of a painted square; the selection
keeps its gold wash and inset border. A hover frame now tracks
the mouse: a soft frame over a movable piece, a brighter one
over a legal target. Picking was factored into one shared
SquareAtPixel used by both clicks and hover.
HUD: each clock sits in a dark panel with a gold edge on the
side to move and red figures under 30 seconds; the status line
gets the same panel treatment; the eval bar gains a border
and a gold centre tick; the two footer lines collapse into one
quiet line of essentials.
Fullscreen: F11 toggles it anywhere, a Fullscreen row joins
the Graphics tab, the previous window geometry is restored on
exit, and the choice persists in settings.txt. The Controls
screen lists the new key.
Verified: Linux build and renders (selection, capture ring,
hover frame, check glow, panels), Windows cross-compile
clean; the cross-link step is unavailable in the build VM
(its MinGW import library was lost with a VM replacement —
the Code::Blocks build links against the local freeglut
install as before).

## v1.16 — Copied from the best · 25 Nov 2026

Field report from fullscreen play on the Garden scene: the
status line was invisible (dark text on the new dark pill —
the text colours still assumed a bare background), the corner
lines washed out on green, and some markers disappeared on
dark squares while others vanished on light ones.
Markers: the palette is now copied from Chessground's
published stylesheet (the board Lichess runs) instead of
approximated — move dots rgba(20,85,30,0.5) at 21% of the
square with the dark rim from their gradient, capture rings
from 80% of the square outward, selection a flat
rgba(20,85,30,0.5) fill, last move rgba(155,199,0,0.41)
exactly, check as their radial red gradient approximated in
four layers, hover as their destination fill. A saturated
hue at partial alpha reads on both square colours; the greys
and whites it replaces could not. Two adaptations for 3D:
the capture ring's alpha is raised (0.3 in the stylesheet,
over flat colours) and the ring sits under the piece.
HUD: every text element now sits on a dark chip with light
ink — status pill, clock panels, move log, game info, AI
line, material and eval labels, plus a backing strip under
the footer — so the interface reads identically on all four
scenes.
Captures: a captured piece no longer vanishes. It holds on
its square for the impact (the first fifth of the flight),
then arcs to the exact slot it will occupy in its tray —
the destination replicates the tray layout on the
post-capture position — shrinking to tray size on the way;
the tray begins drawing it the frame it lands. En passant
flies from the pawn's own square. With piece animation off,
captures go straight to the tray as before.
Verified: Linux build, Windows cross-compile, renders for
the markers, the Garden HUD, and the flight (frozen
mid-arc; the landed frame shows the pawn in its slot).

## v1.17 — "Light, not paint" · 25 Nov 2026

Problem: two successive marker/HUD redesigns (v1.15, v1.16)
verified in small software renders did not hold up at
fullscreen on the target display — flat web-style overlays
read as pasted onto a 3D scene. The reference chosen for the
correction is Chess Ultra, a 3D game: its markers are light
inside the scene and its interface is two corner plates.

Markers: all flat overlays replaced by feathered radial
glows (concentric discs, alpha rising toward the centre).
Selection is a warm gold pool of light on the square; quiet
moves are small soft discs of the same light; captures are a
feathered ring of light around the enemy piece's base; the
last move is a faint feathered wash; hover only lifts the
light on a square. Check keeps its red glow, now drawn by
the same glow helper. The hint keeps a cool tint so a
suggestion never reads as a move.

HUD: the evaluation bar, footer strip, status pill and the
scattered corner chips are removed. Two slim corner plates
carry name + clock (the AI's plate names its level; a gold
edge marks the side to move; clock figures turn red under
30 seconds). Evaluation, material, clock/theme and the last
eight full moves fold into one side plate on the right edge.
A single bottom-centre status line appears only when there
is news — check, draw offers, messages; a bare side-to-move
state stays silent.

Method: one build against the reference instead of another
blind redesign; verified in renders on two scenes (Garden,
Study) with a held selection, with final judgement reserved
for the target display at fullscreen.

Verified: Linux build clean; Windows cross-compile clean;
renders confirm marker placement (d2 selected, d3/d4
targets, a6 last-move wash) and the plate layout.

## v1.17.1 — Collapsible info panel · 25 Nov 2026

The v1.17 side plate was a full-height slab even in a short
game. Tab now collapses it to its minimal lines (evaluation,
material when nonzero) under the corner plate, and expands
it back to the full record; expanded, the plate's height
fits its rows instead of running the screen's edge. The
state persists in settings.txt (panel=). The Controls
screen and the README key table list the new key.

Verified: Linux build clean; Windows cross-compile clean;
renders of both states (expanded in the Garden, collapsed
in the Study).

## v1.18 — Cinematic camera option · 25 Nov 2026

Phase 2 of the Chess Ultra pass, reduced to the part that is
not scene work: the low camera, as an option and never the
default. A Graphics-tab row or the V key toggles it; the
camera eases to the preset (24 degrees elevation, distance
10.2, against the normal 39 / 12.8), orbiting is capped at
40 degrees while it is on so the framing stays at table
level, and the choice persists in settings.txt (cine=).
Turning it off eases back to the standard framing.

The remainder of the original phase-2 sketch — wood, a
dressed room — is scene construction and is deferred to a
later full scene rebuild using ready-made assets rather
than hand-built geometry.

Verified: Linux build clean; Windows cross-compile clean;
renders of the same Study position in both framings
(normal and cinematic) confirm the preset and that the
default is unchanged.

## v1.19 — The new Study · 25 Nov 2026

The deferred scene rebuild, first room. The Study is now
furnished with real models (Poly Haven, CC0) instead of
boxes: a wooden dining table under the board, two ornate
armchairs, a side table with a vase, two bookshelf units, a
grandfather clock, a framed picture, and a stack of
encyclopedias on the table. The room floor drops to real
furniture depth and the rug grows to match.

Support work: a multi-material OBJ loader (the piece loader
is single-material) — each usemtl group in a model gets its
own display list and the diffuse BMP named in the model's
.mtl. Models were converted from glTF with a small local
converter; only diffuse maps are used, at 1k. The Poly
Haven bookshelf unit ships empty, so its shelves are filled
with simple coloured spines in a muted palette.

Light discipline: one visible source. An industrial pendant
hangs with its bulb exactly at the scene's light point, so
the lamp model, the OpenGL shading, the projected piece
shadows and the soft contact shadows under the furniture
all agree on where the light comes from. The pendant sways
with the light, as the old cone lamp did. Contact shadows
are plain dark quads offset away from the light — furniture
does not cast projected shadows yet.

Asset note: Poly Haven's dining table model wears a
gingham tablecloth; a plain wooden table from the same
library is used instead. The other three scenes are
untouched.

Verified: Linux build clean; Windows cross-compile clean;
renders in the normal and cinematic framings and from
behind the board confirm the table contact, the lamp/light
coincidence and the filled shelves.
## v1.20 — Rich renderer, phase 1 · 25 Nov 2026

Problem: the room models carry PBR surface data (normal,
occlusion, roughness, metalness) that the fixed-function
pipeline cannot express; only the diffuse map was used, so
carved and woven surfaces rendered flat.

Change: an opt-in GLSL path for the 3D world (Graphics
tab: Renderer Classic / Rich, persisted as rich=). The
fragment shader computes per-pixel Blinn-Phong lighting
with derivative-based normal mapping (no tangents are
added to any geometry), samples the ARM maps the models
ship with, and adds a small analytic environment term for
reflections. The room loader binds diffuse / normal / ARM
on texture units 0 / 1 / 2 per material, with flat defaults
standing in where a map is absent. Unlit overlays inside
the 3D pass (glow markers, projected-shadow quads, contact
shadows, blob shadows, the lamp bulb) route through a flat
mode that outputs the current colour untouched. Fog is
recomputed in-shader with the same EXP2 law. Entry points
are loaded at runtime (wgl/glXGetProcAddress); geometry,
display lists and draw order are unchanged.

Method notes: normals are used exactly as the fixed
pipeline used them (no front-face flip — the hand-built
board tiles wind against their normals and rely on it),
and normal perturbation is skipped when a surface carries
no UV gradient (GLUT solids), where the derivative frame
would degenerate.

Verified: Linux build clean; Windows cross-compile clean;
renders of the Study in Rich at chair close-up and wide
framings (fabric relief and board sheen visible, markers
and HUD unchanged); Classic renders identically to v1.19.
Phase 2 (board and piece material tuning) is separate.


## v1.20.1 — Build fix for 1.1-era GL headers · 25 Nov 2026

The Rich renderer's GL 2.0 tokens (GL_TEXTURE0..2,
GL_VERTEX_SHADER, GL_FRAGMENT_SHADER, GL_COMPILE_STATUS,
GL_LINK_STATUS) and the GLchar type are absent from the
1.1-era headers in the Code::Blocks MinGW include path, so
v1.20 failed to build there while passing against newer
headers. The tokens are now defined under #ifndef guards
with their spec values (the pattern already used for
GL_MULTISAMPLE), and the shader function-pointer typedefs
use plain char instead of GLchar.

Verified: Linux build clean; Windows cross-compile clean.

## v1.21 — Judgement build: two candidate chairs in situ · 25 Nov 2026

Phase 0 of the furniture fix plan rendered candidate pieces
solo in-engine. Its chair finalists — a mid-century plywood
lounge chair and a modern black-leather arm chair — now sit
in the Study itself, one per side (left: mid-century,
right: modern), height-matched to the chairs they may
replace, so the pick is made in the room, on the player's
own screen, instead of from test renders. The rejected
candidates (the ribbed original, a Chinese armchair that
comes apart in this pipeline, a pale shelf) are documented
in the phase notes. This is a comparison build, not the
room redesign: the layout work is a later phase.

Verified: Linux build clean; Windows cross-compile clean;
the modern chair renders in the room in Rich.

## v1.22 — Rich renderer phase 2: a real environment · 25 Nov 2026

The v1.20 shader lit PBR materials with a small analytic
environment — a gradient and a lamp lobe. This phase gives
Rich the environment those materials expect: a CC0 HDRI
of a wood-panelled interior (Poly Haven cayley_interior,
1k), converted offline to two equirectangular BMPs —
env_map.bmp (mipmapped, sampled by the reflection vector
with a roughness-driven blur) and env_irr.bmp (pre-blurred,
sampled by the world normal as ambient irradiance). World
normals and positions are carried as new varyings. The lit
path now works in linear colour end to end: albedo decodes
from sRGB, fog blends in linear, and the frame finishes
with ACES filmic tone mapping and a gamma encode. The flat
overlay path is unchanged, and if the env files are absent
the shader falls back to the analytic environment.

Verified: Linux build clean; Windows cross-compile clean;
solo renders of both candidate chairs and a wide Study
render compared before/after. Known side effect: colours
authored as flat material tints in the old pipeline (the
rug, scene walls) shift saturation under the linear path;
a colour pass follows only if the direction is approved.
This build is the photoreal direction's verdict gate.

## v1.23 - File split and the stylised Study

Two structural changes, no engine or rules changes.

The single-file source (Chess_Full_Game.cpp, 5,131 lines) is split
into a shared header and seven modules: Staunton.h carries the
platform block, all types, extern globals and prototypes; main.cpp
holds settings, fullscreen, OnDisplay and startup; engine.cpp the
rules, notation, PGN, evaluation, search and AI; audio.cpp the
waveOut engine; render.cpp textures, the board, model loading and
projected shadows; rich.cpp the shader renderer; scenes.cpp the
room models and the three scenes; ui.cpp the HUD, menus and input.
A handful of helpers that were file-static in the single file
(ScanFloat/ScanInt, the Rich default textures, pActiveTexture,
PlayWav) are shared through the header. Staunton.cbp lists the new
units. Verification: both the Linux build and the Windows
cross-compile are clean, and a fixed test position renders
identically before and after the split (mean pixel difference at
the level of the lamp's sway animation).

The Study is rebuilt as a composed room from the Kenney furniture
kit (CC0): the models carry flat material colours and no textures,
so nothing in the room can smear or ghost. The walls move in from
+-34 to +-24. The board rests on four kit tables in a 2x2 grid
whose tops meet at the previous table height. Two lounge armchairs
sit on the playing sides; two bookcases on the back wall are filled
with the kit's book rows, with the radio on top of one; flat-colour
panels serve as wall art. A sofa and coffee table line the right
wall, a desk with an office chair and laptop occupies the back-left
corner, and a reading chair with a floor lamp and side table the
front-left. The kit's ceiling lamp hangs at the live light point
with the bulb inside its shade, as the light discipline requires.
Room models are now placed by their floor centre (PlaceRoomModel
centres on the model's XZ centroid), which keeps layout numbers
readable. The Poly Haven furniture is no longer placed in the
Study; its models and the Rich renderer remain in place, and the
Rich path renders the new room without artifacts.

## v1.24 - Furniture shadows; shelf dressing corrected

- The Study's furniture now casts real projected shadows on the floor: the piece-shadow stencil technique generalised with a shadow matrix built for the floor plane (BuildShadowMatrixY) and depth testing left enabled, so shadows land only on visible floor and rug surfaces. The furniture placements live in a single DrawStudyFurniture list used by both the render and the shadow pass; contact-shadow quads remain underneath at reduced alpha as a grounding layer.
- Shelf dressing corrected against the measured case geometry: book rows now sit on the shelf boards within the case interior (two segments per level, z centred on the boards) instead of floating in front of the cases; the radio sits on the case top; the book row that hung past the board table's edge moved to the coffee table, with a second row on the desk.
- Verification: Linux build clean; all modules cross-compile for Windows; rendered checks from the playing view show the books inside the cases on their boards and furniture shadows falling on the floor and rug.

## v1.25 - Rich renderer polished for the stylised room

- The Rich shader was tuned for the earlier PBR furniture set; on the flat-colour kit it added a uniform plastic sheen, tinted surfaces with the HDRI environment, shifted colours away from the Classic render, and ran its derivative normal-mapping on surfaces with no normal map (a shimmer source on the kit's atlas UVs). The lit path now takes per-surface terms (RichSetSurface): a mapless group renders matte - no normal perturbation, no environment reflection, neutral (untinted) ambient, high roughness - and normal perturbation runs only when a real normal map is bound. The environment term on the remaining lit surfaces is reduced to 0.40.
- Verification: identical-frame Classic/Rich captures from the bookcase camera differ by at most a few RGB points across bookcase wood, sofa, floor and wall samples; Linux build clean; all modules cross-compile for Windows.

## v1.26 - Quality tiers reshape the Study; Rich labelled Beta

- The Graphics menu now shows the shader renderer as "Rich (Beta)".
- Quality tiers previously changed mostly the chess pieces. The Study now scales with the tier as well (High unchanged): the projected furniture shadows run only on High; Medium drops the small props (plants, trash can); Low additionally drops the shelf dressing (book rows, radio, laptop) and the two side zones (desk corner, reading corner), keeping the table, armchairs, bookcases, sofa and coffee table. Below High the contact shadows run stronger (x1.8) since they carry the grounding alone.
- Verification: all three tiers rendered from the bookcase camera - High fully dressed, Medium dressed without props, Low with bare shelves and the simple piece set; the desk corner confirmed empty on Low from the side camera. Linux build clean; all modules cross-compile for Windows.

## v1.27 - The Garden remade from the Nature Kit; ground shadows generalised

- The Garden's hand-built dressing (box hedges, ball bushes and trees, ball flowers) is replaced by Kenney Nature Kit models (CC0, the furniture kit's sibling): hedges are rows of overlapping large bushes, five mixed oak/default trees stand at the old spots and back corners, spiky bushes mark the slab corners, a low fence runs inside the front hedge, flower beds (red/yellow/purple) line the hedges, grass tufts and rocks scatter the lawn. The lawn texture and the scene's ambient/fog were rebalanced toward the kit's fresher palette. Placements live in DrawGardenDressing, one list for the render and the shadow pass.
- The projected ground-shadow pass is generalised (DrawSceneShadows): one stencil core serves the Study (floor + rug) and the Garden (lawn + stone slab), High tier only, with contact shadows underneath at every tier. Garden tiers follow the Study pattern: Medium halves the flowers/tufts and drops the rocks; Low keeps trees and hedges only.
- Verification: Linux build clean; all modules cross-compile for Windows; the Garden rendered at High and Low; a shadows on/off capture diff confirms the projected tree shadows land on the lawn where the sun's position says they should.

## v1.27.1 - Garden shadow flicker fix

- The Garden's lawn shadow layer sat at exactly the stone slab's top height, so the two surfaces z-fought wherever they overlapped and the shadows flickered as the camera moved. The lawn layer is now drawn as a frame around the slab footprint (the slab keeps its own layer), and the ground shadow pass enables a polygon offset that pulls its darkening toward the camera in depth, so the layer can never fight the ground it lies on in either scene.
- Verification: builds clean on Linux and Windows; a shadows on/off capture diff confirms the projected shadows still land on the lawn after the change.

## v1.27.2 - The Garden's sun is fixed; the moving sun was the flicker

- v1.27.1 fixed a real coplanar overlap but the flicker remained: the Garden's light was an animated sun arcing across the sky on a 180-second cycle, so every projected shadow swept continuously, and hard unfiltered stencil edges shimmer as they move. The sun now stays at the scene's defined angle and grade; the Study's lamp sway and Midnight's moon are unchanged. Measured: two captures six seconds apart previously differed in ~1,700 lawn pixels; after the change they are identical.

## v1.28 - Garden shadows rebuilt as single soft shadows

- The Garden's dressing no longer uses the projected stencil pass (it keeps serving the Study furniture and the pieces). Each tree, bush and rock gets one soft shadow: concentric ellipses with the alpha ramped to the centre, displaced from the base by the sun's real geometry and stretched along its azimuth; the hedges get one feathered strip per side and the fence a thin strip. The double shadow (contact ellipse plus a displaced silhouette) is gone, and with it the hard binary edges that crawled while the camera moved and the stacked depth-writing ground layers that fought each other. The soft shadows write no depth and the sun is fixed, so the Garden is now completely still.
- Verification: builds clean on Linux and Windows; the Garden rendered from the standard and cinematic cameras; the Study's rendered view is unchanged against the previous build.

## v1.29 - True shadow mapping for the Garden

- The Garden's shadows are now real shadow maps: the dressing is rendered from the sun into a 1024 depth texture on an FBO, and the lawn and stone slab are darkened by hardware depth comparison against it (fixed-function compare mode with linear filtering, so the edges are filtered soft). The shadows are true silhouettes, computed from the live light every frame, and they fall across the lawn and the slab alike. Because a texture unit cannot multiply the lit colour by a remapped compare value in one stage, the receivers are redrawn in a multiply-blend pass that applies the comparison as a greyscale at the chosen strength. Setup is proc-loaded like the Rich renderer's; any failure falls back to the v1.28 soft shadows, and the map is skipped in Rich mode. The Study and the pieces keep their stencil shadows.
- Verification: builds clean on Linux and Windows (all extension tokens guarded); the Garden rendered from the standard and cinematic cameras - tree shadows land as true canopy silhouettes with soft edges and no visible acne; frames six seconds apart are pixel-identical; board, pieces and HUD colours confirm no texture state leaks from the extra pass.

## v1.30 - Shadow mapping for the Study (roadmap phase 1)

- The shadow-map system is generalised (per-scene casters, frustum and receiver quads; one 2048 map serves both scenes) and now serves the Study: at Shadows = Projected and Medium quality or better, the furniture's shadows come from the map, rendered each frame from the live lamp position, so they still sway with the lamp. The contact quads are suppressed in map mode so nothing is shaded twice. The stencil ground pass remains as the fallback for when shadow mapping is unavailable or Rich mode is on, and the Garden's mapping is unchanged in behaviour.
- Verification: builds clean on Linux and Windows; capture diffs confirm the Study's map darkens the floor against the unmapped render and that the shadows move with the lamp's sway; the Garden renders as before.

## v1.30.1 - Study: a static anchor under the board table

- In shadow-map mode the board table's contact pool stays on at reduced strength (0.12 against the usual 0.18) while every other contact remains suppressed. The map's cast shadow of the tall table slides roughly 1.5x the lamp's sway across the rug; with no static shade beneath it the table read as unsteady. The still pool anchors it, and the cast shadow moves around the anchor. All other behaviour is unchanged.
- Verification: builds clean on Linux and Windows; the mapped render darkens against the shadowless render and the scene is otherwise identical.

## v1.31 - Midnight remade: a moonlit clearing (roadmap phase 2)

- The last hand-built scene is rebuilt in the stylised kit language: the plank floor and procedural cypresses are gone. In their place, a dark grass clearing (the Garden's lawn graded deep blue), the same stone slab, and a ring of Nature Kit trees and hedges read as night silhouettes, with rocks and grass tufts at High. The stars stay; the moon gains a soft camera-facing halo.
- Shadows are shadow mapping from the start, the circling moon as the light (the map re-renders each frame as the moon moves, as the Study's does for its lamp). One composition lesson is recorded: Midnight's fog (0.020) swallows everything past ~20 units, so the ring sits at radius 8-16, inside the clear zone, like the old cypresses - and the fog is trimmed to 0.015 so the ring has a visible stage. A per-scene tint now multiplies room-model colours (g_roomTint), because the kit oak's foliage is a bright teal (Kd 0.16, 0.79, 0.67) that turns pure blue under moonlight; Midnight grades its dressing (0.36, 0.46, 0.36) and lets the blue come from the light itself.
- Verification: builds clean on Linux and Windows; captures confirm the night grade, the ring inside the fog zone and clean tiers (Low thins the ring to six trees, no props). The default camera sits tight on the board, so the clearing's moon-shadows read best zoomed out - the scene's verdict, as ever, is the player's screen.

## v1.32 - Midnight becomes a temple courtyard (supersedes the v1.31 clearing)

- Direction change: the v1.31 clearing read as the Garden at night, so Midnight gets its own place - an ancient temple courtyard. The tree ring is replaced by a ring of eight hand-built stone columns (plinth, tapered shaft, flared capital, abacus) at radius 10.8, architrave beams across the back pair, one broken column with its capital on the ground beside it, a fallen column drum and rubble. The floor is stone now (the grain texture graded dark blue-grey); the slab, stars, circling moon and its halo stay. Column shadows come from the same moon shadow map.
- Composition note: the first ring at radius 13.5 left the default camera's frame - only a floating shaft segment showed. At 10.8 the columns frame the board in the standard view; the beams and broken pieces reveal themselves on orbit and zoom-out. The g_roomTint grade from v1.31 remains in the engine as infrastructure but Midnight no longer needs it.
- Verification: builds clean on Linux and Windows; captures confirm the colonnade framing the board and shadow shapes landing on the courtyard.

## v1.32.1 - Two shadow bugs fixed (reported from live play)

- Scene shadows stopped at the board's edge: the shadow map's receivers were the ground and the slab only, so a column's shadow crossed the courtyard and cut off instead of continuing over the board. The board top is a receiver now - the map pass flags it and the frame loop applies a board-top quad right after DrawBoard (the board is drawn after the scene, so the quad cannot live in the scene pass). All three mapped scenes (Study, Garden, Midnight) get it.
- Piece shadows showed through solid objects: the projected piece-shadow pass darkened its board quad with depth testing disabled, so wherever the board's screen footprint overlapped nearer geometry (a column in front of the board), the piece-shaped marks painted onto that geometry. The darkening now depth-tests; the stencil marking is unchanged.
- Verification: builds clean on Linux and Windows. With the moon swung to the side, a capture diff against v1.32 shows ~4,700 board pixels newly darkened by the column shadow (50 in the other direction - capture jitter), and the through-object mechanism is removed at the source.

## v1.33 - Graphics settings architecture (roadmap phase 3, part 1)

- The Graphics menu now opens with a Preset row (Low / Medium / High). A preset is a named bundle of the four tier options; the label is computed live, so the moment any option diverges from every bundle the preset reads Custom, and restoring the values restores the preset's name.
- The options, each with its own tiers: Shadows (Off / Blob / Projected - the pieces), Scene shadows (Off / On - the shadow map, now its own switch instead of being implied by the piece-shadow and detail tiers), Scene detail (Low / Medium / High - the former Quality row), Shadow map (512 / 1024 / 2048 - the map rebuilds at the new size on the next frame). Piece animation, performance overlay, fullscreen, cinematic camera and renderer keep their own rows. Everything persists in settings.txt (new keys: sceneshadow, mapsize); existing settings files load with defaults that reproduce the old behaviour exactly.
- Presets: Low = Blob / off / Low / 512; Medium = Projected / on / Medium / 1024; High = Projected / on / High / 2048.
- Verification: a standalone harness exercised the preset math (defaults read High, every preset applies and reads back, any single tweak reads Custom); menu captures confirm both states render correctly, and a mixed settings file (Blob / off / Low / 1024) renders the scene at Low with no scene shadows, as set. Builds clean on Linux and Windows.

## v1.34 - Air: drifting motes and the lamp's glow (roadmap phase 3, part 2)

- One soft-particle system for every scene's air (DrawMotes): camera-facing triangle fans with a fading rim - no textures, no extensions - so the Rich renderer inherits it unchanged. Each mote drifts with the air and wraps inside its volume, bobs gently, twinkles slowly, and fades toward the volume's ceiling and floor.
- Tunings: the Study gets warm dust hanging in the lamplight (130 motes in a volume centred on the lamp, so the cloud sways with it); the Garden gets pale-gold pollen across the lawn (160); Midnight gets sparse blue-white dust over the courtyard (90). Counts halve at Medium detail and switch off at Low.
- The Study's bulb gains a glow: a soft additive halo at the light's exact position (the moon-halo trick at lamp scale), so the light reads as a source.
- Verification: builds clean on Linux and Windows; capture diffs against v1.33 are one-directional brightening at mote scale in both the Study and Midnight (hundreds of pixels, no darkening beyond the moon's own motion), and the scene renders unchanged around them.

## v1.34.1 - The Study lamp sways slower

- Play feedback: at its original period (~7 s) the hanging lamp's swing kept pulling the eye during games. The sway's angular speed drops from 0.90 to 0.34 rad/s (period ~18 s); the amplitude is unchanged, and the lighting, the shadow map and the dust cloud all follow the same light position, so everything stays in step.

## v1.35 - Sky, fire, wind, and a second lamp (roadmap phase 3, part 3)

- The Garden's sky: a gradient dome (warm at the horizon, deep blue at the zenith, vertex colours only) replaces the flat clear colour, drawn before the world with depth writing off so the lawn and hedges overdraw it. The sun gains a two-layer glow at its own fixed direction. Both are plain geometry and colour, so the Rich renderer inherits them unchanged.
- Midnight's braziers: two stone fire bowls (plinth, stem, lathe-turned bowl) flank the board on the far side - the near side sits outside the playing camera's frame. The stone is ordinary lit geometry and casts in the moon shadow pass; the fire is sprite work drawn with the scene's effects: a coal bed with a bright heart, two nested glow fans breathing on a shared flicker, a warm pool on the courtyard stone, and a few rising embers from the mote system.
- The Garden's trees sway: a sub-half-degree tilt around each tree's own base, phased per tree. The shadow passes place trees through the same code, so a tree's shadow sways with the tree.
- The Study's floor lamp is a real second light now. GL_LIGHT1 (unused until now) sits at the lamp's bulb in the reading corner: warm diffuse and specular, no ambient (a light's ambient term is not distance-faded in this pipeline and would lift the whole room), and attenuation tuned so the chair and side table catch it fully while the board, 30 units away, is untouched. main() disables LIGHT1 every frame and only the Study enables it, so no other scene can inherit it; it follows the same quality gate as the lamp model itself. Two effects complete it: a small glow fan at the shade, and an additive pool on the floorboards - the floor is a single quad, so per-vertex light alone could never pool there. The Rich shader gains the matching second-light term (reading gl_LightSource[1] with its attenuation), so the lamp lights Rich too instead of becoming a Classic-only feature. The shadow map is still rendered from the main light only; the corner's existing contact shadows keep the furniture grounded.
- Two shared helpers came out of this: GlowFan (the moon-halo trick as a reusable camera-facing fan) and PoolFan (a soft additive light pool on a horizontal surface).
- Verification: builds clean on Linux and Windows. Captures: the dome's gradient is visible across the horizon from a low Garden camera; a two-capture diff in the Garden concentrates in the tree band (the sway); the braziers render lit and glowing in a wide Midnight frame; and a same-quality A/B in the Study (lamp light compiled out vs in) localises its differences to the reading corner's screen area, with the board region unchanged.

## v1.36 - Rich, recalibrated (roadmap phase 4, part 1)

- Diagnosis first (same-frame Classic/Rich pairs, measured): the Rich image was washed because its ambient light came from the HDRI environment photo at a fixed gain in every scene; every surface that was not a room model ran a default medium-gloss material (mirror streaks on the floor, a metallic sheen on the board frame); specular and reflection terms were computed from the swaying lamp per pixel, so highlights crawled across the frame; and world-space normals were reconstructed with a transpose shortcut that is only valid for unscaled transforms, in an engine that scales almost everything.
- Ambient now derives from the scene's own light: the shader decodes light 0's ambient and diffuse to linear before use (the fixed pipeline multiplies them in display space; skipping the decode made the ambient roughly three times too strong on mid-tones), and the environment photo no longer lights the room at all. It survives only as a reflection source, at reduced gain, scaled by the scene light's own luminance, and only on surfaces that opt in.
- Materials are explicit, and matte is the default: RichBegin starts every frame on the matte surface, room models stay matte, and the frame, board and pieces opt into a lacquer material (roughness 0.38, halved environment term) at their draw site. Gloss is never inherited by accident again.
- Light 0 gains a per-scene distance falloff in the shader. Classic's big ground quads are dim partly because their corners graze the light under per-vertex lighting; the falloff restores that pool of light around the board under per-pixel lighting (an intimate lamp pools tight, the moon less, the sun barely).
- World normals and positions are now reconstructed through the frame-start view transform (a pure orbit, so its inverse rotation is exact), passed as uniforms - correct under any model scaling.
- Both shaders declare `#version 120`: they use 1.20 features, and on a strict driver the undeclared version made the compile fail and Rich silently fall back to Classic.
- Verification: builds clean on Linux and Windows. Same-frame pairs against Classic: the Study's mean brightness lands within ~10% and its near-black share at 27% vs Classic's 29% (the pre-fix Rich measured +45% and 6%); the floor's mirror streak is gone; Midnight reads as night again instead of a day-blue courtyard, and a Rich Garden frame is coherent daylight. Rich still does not sample the shadow maps - that is the next step - and it stays labelled Beta.

## v1.36.1 - The board's wood is back in Rich (Garden and Midnight)

- Problem: in Rich, the board's frame rendered as flat pale colour in the Garden and Midnight - the wood texture simply gone - while the Study looked correct and the pieces were unaffected.
- Cause: DrawMotes switches the Rich shader to its flat path for the mote sprites and restored only GL state (glPopAttrib) at the end. The flat switch is a shader uniform, which GL state does not cover, so it stayed set for everything drawn afterwards - the frame and the board first. The Study masked the leak because its stencil shadow pass runs between the scene and the board and restores the lit path on its way out; the Garden and Midnight have no such pass in that slot. Classic was never affected - the flat switch exists only in the shader.
- Fix: DrawMotes restores the lit path before returning, as the glow and pool fans already did. The room-model surface call is also aligned to the tuned exposure (1.30) used everywhere else.
- Verification: builds clean on Linux and Windows. Rich frame crops in the Garden and Midnight show the plank grain and coordinates again (the Garden rail sample reads (97, 87, 69) against Classic's (82, 76, 66); before the fix it read (234, 229, 224) - flat tint, no texture). The Study is unchanged.

## v1.36.2 - The board top is satin, not lacquer

- Problem: in Rich, a glossy sheen band swept the board top at playing angles in every scene - dark squares washed grey where the band passed, worst at low cameras. The frame and board shared the pieces' lacquer material (roughness 0.38, half-strength environment reflection); on small curved pieces that reads as lacquer, but the board is one large flat expanse, and at grazing angles the fresnel term drives the reflection toward full strength across it.
- Change: the three draws get separate materials. The frame keeps the lacquer with its environment term softened (0.5 -> 0.35). The board top gets a satin material (roughness 0.85, environment 0.10) - near-matte, with just enough response to sit naturally beside the pieces. The pieces keep the full lacquer (0.38 / 0.5), restored before the piece loop.
- Verification: builds clean on Linux and Windows. At a low Garden camera the sheen band is gone - dark squares read uniform from edge to edge, matching Classic's matte board, while the pieces keep their gloss; the Study board is likewise even under the lamp.

## v1.37 - Rich gets real shadows: the scene shadow map, sampled in the shader

- Problem (from the phase-4 diagnosis): Rich had no shadow maps at all. The Study fell back to the stencil pass, the Garden to soft decals, and Midnight had nothing - its temple columns floated on the floor, and the board cast no shadow pool on its slab.
- Change: the scene shadow map Classic already renders (one depth texture per scene, from the scene's own light) is now rendered in Rich too, and the Rich shader samples it directly. A shadow2DShadow sampler on texture unit 5 with the same bias-projection matrix the fixed pipeline used for its texgen planes (carried into a vertex-shader uniform), a 3x3 PCF tap pattern (each tap is itself hardware-filtered by the texture's LINEAR compare mode), applied to light 0's diffuse and specular only - ambient and the second light are untouched, so shadowed areas keep the scene's own fill. The fixed-pipeline receiver passes (the multiply quads) stay Classic-only; in Rich every surface receives, furniture and pieces included. The Study's stencil pass steps aside in Rich exactly as it does in Classic when the map is active.
- Verification: builds clean on Linux and Windows. Midnight is transformed - the columns throw long moon shadows across the courtyard and the board sits in its own shadowed ground instead of floating. The Garden's trees cast map shadows on the lawn (decals off), the Study's room is shadowed from its lamp, and no acne or peter-panning shows at the default 2048 map. Classic output is unchanged (mean abs diff 0.04 against the previous build - animation timing noise only).

## v1.37.1 - Build fix for the older MinGW headers

- v1.37 used GL_TEXTURE5 (the shadow map's texture unit); the Code::Blocks MinGW GL headers stop at GL_TEXTURE4, so the build failed there while passing the newer cross-compile headers here - the same trap as v1.29. The token is now #ifndef-guarded to its standard value (0x84C5). No behaviour change. (The 'TT' unused-variable warning in scenes.cpp predates this version and is harmless.)

## v1.38 - PCSS-soft shadows, capped drums, and the end of the column streaks

- Three fixes from a close look at Midnight on the target machine. (1) The fallen column drum - and the broken column's stub - were open tubes: gluCylinder draws no end caps, so from above you saw into the drum. Both now carry cap discs (the shaft is capped too; whole columns hide it under the capital). (2) Streaky self-shadow patches crawled on the column shafts - classic shadow acne on curved stone at a grazing light angle. The shader now samples the map from a point pushed ~1.6 texels along the surface normal (normal-offset bias), the standard cure, instead of relying on depth bias alone. (3) The fixed 3x3 PCF of v1.37 became PCSS-style variable softness: the blocker gap along the light ray is estimated by probing the compare sampler at five swept reference depths, the penumbra radius follows the gap (clamped 1-9 texels), and the 3x3 PCF runs at that radius - contact shadows stay crisp, long shadows melt at their far ends. (A true blocker search would need raw depth reads; sampling the compare texture as a plain texture returns nothing on Mesa-class drivers, hence the probe method, which needs no second depth render.)
- Verification: builds clean on Linux and Windows; no new GL tokens beyond the already-guarded set. Midnight keeps its long column shadows, now softening with distance; Garden and Study unchanged in character; Classic output identical (mean abs diff vs v1.36 within animation noise). The acne cure is verified in mechanism - final confirmation belongs to the target GPU, where the streaks were seen.

## v1.39 - The cascade: a second, tight shadow map - and the books sit on the table

- Context: v1.38's constant normal-offset bias did not cure the self-shadow streaks on the target GPU (temple columns, Study sofa and armchair), and matching Classic's receiver set instead was rejected on principle - no trading visuals away until the fuller treatment has been tried. So the fuller treatment:
- A second shadow map (the cascade): same resolution and format as the wide map, but its frustum hugs the board (half 12.5 instead of the scene's 20-27), rendered right after the wide map with the same casters, Rich only. The shader samples both and blends across a soft radial band (11 to 12.5 world units) - inside it, texel density is roughly doubled, which is where the pieces, the board, the playing-side chairs and the Midnight columns (ring at 10.8) live. PCSS probing runs per map, with the penumbra scale adjusted so both maps agree on world-space softness.
- The bias became slope-scaled: the normal offset now grows as the light grazes the surface (1.2 + 3.5 x (1 - |N.L|), computed per-vertex for both maps) instead of one constant for all angles - grazing faces, the worst acne offenders, get the large offset they actually need; flat faces keep a small one and their contact shadows stay tight.
- Also fixed, measured against the kit bounds: the coffee-table book stack hung ~0.4 units off the table's end (placed at z=-1.7; the top ends at z=-2.15 and the stack spans ~0.9) - re-seated at z=-0.6, fully on the top.
- Verification: builds clean on Linux and Windows (GL_TEXTURE7 guarded for the older MinGW headers). All three scenes render with the cascade live and no visible blend seam; the Study capture shows the books on the table. Classic is untouched - the tight map renders only in Rich - and its Garden output matches the previous build (mean abs diff 0.034, animation noise). As with v1.38, the streak cure's final judge is the target GPU.

## v1.40 - Both: the map is tamed, and the furniture leaves it

- Context: v1.39's cascade did not cure the artifacts on the target GPU, and the owner's follow-up evidence reframed them - the stripes MOVE, and the shelf books shimmer while the lamp sways. Both of the game's lights are in constant motion (a swaying lamp, a circling moon), so every sampling flaw in the shadow map becomes visible motion: boiling. Two sampling flaws, two cures, plus a change of system for the surfaces that suffered most.
- The map is tamed (Garden and Midnight keep it; it demonstrably works there): (1) the PCF kernel is now a 12-tap Poisson disc instead of a rigid 3x3 grid - a grid over a soft edge bands into regular stripes, scattered taps dissolve the pattern into softness; PCSS probing is unchanged and runs per map as before. (2) Texel snapping: the light's view is snapped to the map's texel grid when the map renders, so a swaying lamp no longer drags texel boundaries across every surface - small light motion leaves the map still, larger motion steps it cleanly. (This also stabilises Classic's map, which shares the render.)
- The furniture leaves the map: in the Study, Rich no longer renders the shadow maps at all - the furniture's floor shadows come from the stencil projection pass (exact geometry, nothing sampled, nothing to boil; the same system Classic falls back to and the room was approved with), and contact shading is back on. In the shader, a slope gate fades the map out on upright and curved surfaces everywhere (column shafts, trunks, chair backs) while flat surfaces - ground, floors, the board - keep it fully; a pillar can no longer stripe itself, and its long ground shadow is untouched.
- Verification: builds clean on Linux and Windows; no new GL tokens. All three scenes render coherently: Midnight keeps its long column shadows with evenly lit shafts, the Study reads as the approved stencil-lit room with Rich's per-pixel light, Classic's Garden is unchanged in character. The boiling itself is a temporal artifact on the target GPU - stills cannot prove its absence; the verdict belongs to the owner's screen in motion.

## v1.41 - Correctness pass (external review round 1)

- An external code review of v1.40 raised a set of correctness findings; each was verified against the source before being acted on (all of the load-bearing ones reproduced). This version fixes the verified set. The review's remaining items - AI threading and clock accounting, startup load order, cache hardening, automated test target, measured Rich performance - are scheduled as their own steps, not bundled here.
- PGN loading is transactional (engine.cpp, ParsePGN): the parser previously called Restart() and applied moves directly to the live game, so a malformed file destroyed the game in progress and left a half-import. The full game state (position, undo stack, histories, clocks, flags, animation state) is now snapshotted before the parse and restored whole on failure, with the status line reporting that the game was kept.
- PGN variations are skipped properly: the strip pass tracks parenthesis depth and drops variation contents, instead of deleting the brackets and playing the variation as mainline moves. A decisive result token (1-0 / 0-1 / 1/2-1/2) now finishes the loaded game - a game that ended by resignation no longer loads as playable-on.
- Repetition identity (PositionKey): the en-passant target is part of the key only when a pawn of the side to move actually stands to capture it; an unusable target no longer distinguishes positions that are identical for threefold purposes.
- AI move selection (RootIteration): candidates are scored first and the random pick is made from the final set within tolerance of the final best score; the old incremental list could retain moves that a later small improvement had pushed outside the band.
- Scene shadows follow their own switch (main.cpp): DrawSceneShadows is called on settings.sceneshadow alone. The previous condition also fired on piece-shadows=Projected, so scene dressing shadows rendered with Scene shadows Off. Garden and Midnight already gated their maps on the same switch; the Study's stencil fallback behaviour is unchanged (map when it can, stencil when it cannot - both under the scene-shadow switch).
- The renderer's menu label tells the truth (ui.cpp, rich.cpp): a new RichReady() reports whether the Rich pipeline actually initialised; when Rich is selected but unavailable the row reads "Rich (unavailable - Classic)" instead of presenting Rich while Classic renders.
- Housekeeping from the same review: the duplicated review-mode 'b' branch removed; version strings updated from v1.18 to v1.41 (window title, menu header); README build instructions describe the modular project (Staunton.cbp, eight sources) and the full asset set; ROADMAP gained a current-state section and the actual next steps.
- Verification: builds clean on Linux and on the Windows cross-compiler; no new GL tokens. A throwaway TESTPGN harness (not shipped) exercised the parser against the running engine: (A) a PGN failing mid-file returns false and leaves the live game byte-identical (board + move log), (B) a PGN with a bracketed variation applies exactly the mainline moves, (C) a resignation-terminated PGN loads as a finished game with the correct winner in the status line, (D) the position key ignores an unusable en-passant target and honours a usable one. All four pass. Rendered sanity: the Study in Rich is unchanged with scene shadows on, and its furniture shadows now disappear with the switch off.

## v1.41.1 - Correctness pass, round 2 (re-check fixes)

- The external re-check of v1.41 confirmed most of the round and found four gaps; each was verified in the source before fixing. This patch closes all four plus the documentation points the re-check raised.
- PGN structure is validated before anything is touched (engine.cpp, ParsePGN): the strip pass now flags a stray closing bracket and, at end of input, any unclosed tag, comment or variation. A malformed file is rejected before Restart() runs, with the live game untouched - previously an unclosed variation silently swallowed the rest of the file and a truncated PGN could still replace the game with a partial import, which broke the transactional guarantee at exactly the edge it existed for.
- Imported results get their proper headline (GameOverParts): statuses produced by a PGN result token ("Loaded N moves from PGN - White wins / Black wins / Draw") are now recognised and presented as the matching winner/draw headline with an "imported from PGN" sub-line, instead of falling through to the generic game-over text.
- The load snapshot is complete: hint state (hintFrom, hintTo, hintText) is captured and restored like everything else; Restart() cleared it and a failed load previously lost an active hint.
- The repetition key's en-passant test is exact (PositionKey): pawn presence is no longer sufficient - the capture is played on a scratch copy and the key includes the ep target only if the capture leaves the king safe. The rare pinned case (both pawns vacating a rank or file and exposing the king) no longer distinguishes positions with identical legal moves.
- Documentation: the README no longer describes the game as a single C++ file; the settings description names the actual shadow options (Off/Blob/Projected, scene shadows on/off); the scene-switching note says B cycles scenes while reviewing (its actual scope in OnKeyboard), not during ordinary play.
- Version strings updated to v1.41.1. Verification: builds clean on Linux and the Windows cross-compiler, no new GL tokens; the behavioural harness was extended to eight tests - the original four (transactional restore, variation skipping, result state, ep presence) plus malformed-input rejection across four malformed forms with the live game verified untouched, hint preservation across a failed load, the game-over headline for imported win and draw results, and the pinned-ep position keyed identically to the same position with no ep target (with the rook moved off the rank as the legal control). All eight pass.

## v1.41.2 - Correctness pass, round 3 (final re-check fixes)

- The external re-check of v1.41.1 closed all four of its findings and raised two last edge cases; both verified in the source and fixed here. This closes the review series that began at v1.41.
- Semicolon comments inside variations (engine.cpp, ParsePGN): the strip pass recognised ';' only after the variation-depth handling, so brackets typed inside a semicolon comment inside a variation corrupted the depth counter and swallowed the mainline that followed. A ';' comment is now recognised before any structural character (after the tag/brace contexts, whose contents it cannot interrupt) and skipped to end-of-line wherever it appears.
- Terminal reasons survive import (GameOverParts): an imported finished game whose ending was decided on the board - checkmate, stalemate, a positional draw - had its status prefixed by the loader ("Loaded N moves from PGN - Checkmate - ..."), which hid the reason from the panel's start-of-string checks and collapsed the display into the generic imported-result line. The function now strips the loader prefix and judges the ending by what follows it; the imported-result wording remains only for games whose finish comes from the result token alone (resignation, agreement).
- README: a leftover word at an edit seam ("shadow piece shadows") removed.
- Version strings updated to v1.41.2. Verification: builds clean on Linux and the Windows cross-compiler, no new GL tokens. The behavioural harness grew to eleven tests - the eight from v1.41.1 plus: a semicolon comment containing brackets inside a variation (mainline intact), a checkmate PGN (Fool's mate) presenting "Black wins / by checkmate", and a stalemate PGN presenting "Draw / by stalemate". All eleven pass. (The stalemate test uses Loyd's ten-move line with 5. h4; an h3 variant first tried from memory leaves Black two legal moves and was rejected by the engine during test development - the suite only accepts positions the engine itself confirms terminal.)

## v1.42 - AI worker thread and honest clocks

- The milestone the external review series pointed at: the AI no longer thinks on the main thread, and the chess clocks no longer lie about it. (Numbering note: this step took v1.42 ahead of the GGX treatment, which moves to v1.43 - the owner chose the order.)
- Threaded search (engine.cpp): the old AIMove() split into a pure computation and a worker. ComputeAIMove works entirely on a snapshot - the position, the coordinate history as text, the level - and touches no game state: TryBookMove and RootIteration now take the position as a parameter instead of reading the global, and the search's random picks use a dedicated std::mt19937 instead of rand(). AIThinkStart launches a std::thread with that snapshot; the worker never calls GLUT or GL (its deadline runs on std::chrono::steady_clock, which also replaces GLUT elapsed time throughout the search) and never applies anything - the main thread polls AIThinkService from the timer, and OnTimer applies the finished move itself via DoMove once the customary half-second pause has also elapsed. Thinking starts the moment the turn is owed, so the search overlaps the opponent's move animation instead of waiting for it to finish.
- Stale results are impossible by construction: DoMove, Undo and Restart all bump an epoch counter (AIInvalidate), the worker tags its result with the epoch it started in, and a result whose epoch no longer matches is dropped, never played. A held (finished but not yet applied) move is discarded by the same bump. If the platform refuses to create a thread, the start path falls back to computing on the spot - the AI still moves.
- One search at a time: the search control block (deadline, node counter, abort flag) is shared with ShowHint, so searches serialise on a mutex - the worker holds it for its search; the hint search tries the lock and quietly skips if a search is already running (previously impossible to collide; now possible for the length of a stale think after an undo). The abort flag is std::atomic, and both Quit paths call AIThinkShutdown, which sets it and joins the worker, so the game never exits with a search still running.
- Honest clocks (ui.cpp, OnTimer): the frame delta still caps at 0.1 s for animation and camera work, but the clocks are charged the real elapsed time (realDt). Previously the capped value was charged, so a 1.5 s AI think that froze the timer chain cost the AI about a tenth of a second. A gap over ten seconds is treated as a process suspension, not play, and is not charged.
- Build plumbing: the AI thread needs -pthread - Staunton.cbp now sets it for compiler and linker, and the README's manual-build steps say so.
- Verification: builds clean on Linux and the Windows cross-compiler (the -posix MinGW provides std::thread); no new GL tokens. A throwaway TESTAI harness (not shipped) played a real timed game against the threaded AI on Hard from a book-exhausted Ruy Lopez position: (R) frames kept rendering throughout the 1.5 s search - 4 frames against an idle baseline of ~3.5 fps on this machine's software renderer, where the old design rendered exactly none by construction; (S) Black's clock was charged 1.80 s over 1.80 s of wall time spanning the think (the pre-fix code charged ~0.1-0.2 s for the same think); (T) the recorded think time was the full 1503 ms budget, proving a real search ran; (U) invalidating mid-think (the two-player switch scenario) dropped the finished result - no move was ever applied to the reset game. The eleven PGN/engine behavioural tests from the v1.41.x suite were re-run against this build as a regression gate: all pass.

## v1.42.1 - Thread lifecycle fixes (review of v1.42)

- The external review of v1.42 kept the architecture and found four defects in the thread lifecycle and timing; each was verified in the source before fixing. All four are closed here.
- Window close is a shutdown path (main.cpp): the two menu Quit actions already called AIThinkShutdown, but the window's X button did not - freeglut's default close exits the process, static destructors run, and a still-joinable worker thread would have called std::terminate. glutCloseFunc(AIThinkShutdown) is now registered at window creation (freeglut_ext.h included for its declaration), so every exit road stops and joins the worker first.
- The think now genuinely overlaps the move animation (ui.cpp, OnTimer): v1.42 launched the search from the aiPending block, which is only entered after the animation completes - the milestone report overstated this, and the review caught it. The launch condition now fires when the turn is owed (aiPending OR aiAfterAnim, the flag DoMove sets the moment the AI's turn begins); the logical position is already final at that point, only the visual glide is still running. Application of the move still waits for aiPending and the half-second pause, so the board rhythm is unchanged - the animation time is simply no longer added to the response time.
- Cancellation cannot be undone by the search (engine.cpp): RootIteration reset searchAborted at every iteration, so a shutdown landing between iterations could be overwritten and the join would ride out the remaining budget. The reset now happens once per search, in ComputeAIMove under the search lock, and SearchTick additionally checks a dedicated searchCancel atomic that only AIThinkShutdown sets and nothing clears.
- The search clock is 64-bit end to end: NowMs returns long long and searchDeadlineMs is a long long (header updated), removing the 32-bit narrowing that would have broken deadline comparisons after ~24.8 days of system uptime.
- Portability evidence for the Windows gate (review point 3): the cross toolchain here is GCC 13 in both threading models. A std::thread + std::mutex + std::atomic test program now compiles AND links cleanly with both the -posix and the -win32 compilers, and the game's engine/ui/main compile under the win32 model as well - consistent with GCC 13's win32-model thread support. A full game link for Windows is not possible in this environment (no MinGW freeglut library at hand), and the owner's exact Code::Blocks compiler remains the final proof; the gate stays marked open until his F9 build confirms it.
- Verification: builds clean on Linux and under both MinGW models; no new GL tokens. The TESTAI harness gained two tests: (V) the worker is observed running while the opponent's move animation is still in progress - the overlap is now structural, not claimed; (W) AIThinkShutdown during a Hard think joins promptly (under the timer's 1 ms resolution in the sampled run). R/S/T/U re-pass (frames flowing during the search, the clock charged exactly the wall time, the full search budget used, the stale result dropped), and the eleven PGN/engine tests pass as the regression gate.

## Correction note (from the v1.42.1 review)

- The response-time formula in the v1.42.1 fix report was imprecise. aiWait restarts when the animation completes and then counts alongside the remaining search, so a finished move is applied at **max(search completion, animation completion + 0.5 s)** - not max(animation, search) + pause. When the search runs long, the pause is fully absorbed and adds nothing. The implementation was already correct; only the description overstated the delay.

## v1.42.2 - Ask for the discrete GPU

- Owner's request: the game should choose the main graphics card itself instead of relying on the manual Windows per-app setting (which resets when Windows is reinstalled or the .exe moves - the 1-FPS integrated-GPU trap from v1.12). main.cpp now exports the two vendor-documented hint symbols on Windows: NvOptimusEnablement (= 1) for NVIDIA and AmdPowerXpressRequestHighPerformance (= 1) for AMD. The driver reads them from the .exe before any window exists and creates the OpenGL context on the high-performance GPU. Guarded by _WIN32; other platforms are unaffected.
- So the result is checkable in-game, the perf overlay (ui.cpp) now appends the renderer's name from glGetString(GL_RENDERER) - a launch on the wrong card is visible at a glance instead of only by frame rate.
- Honest scope: the exports are the vendors' official request mechanism, not an override - a conflicting manual per-app preference in Windows settings would still win (the owner's existing High-performance setting agrees with the hint, so there is no conflict in practice).
- Verification: Linux build clean (the block compiles away); both MinGW models compile main.cpp, and the produced objects carry both export directives in their .drectve sections (-export:"NvOptimusEnablement",data and -export:"AmdPowerXpressRequestHighPerformance",data), which is what the linker turns into the .exe's export table for the driver to read. The two 'initialized and declared extern' warnings are the known benign warnings this vendor idiom produces. Final proof is the owner's machine: the perf overlay should name the Quadro after this build.

## v1.42.3 - The Rich Study's furniture shadows actually land

- External review finding (verified before fixing): since v1.40 the Study's stencil furniture shadows in Rich marked essentially nothing. The shared GroundShadowPass projects the furniture exactly onto the floor plane and depth-tests the marks against the already-drawn floor under the default GL_LESS - coplanar fragments fail, so no stencil marks, so no darkening; only the contact pools remained. A paint-the-marks test (darkening colour swapped for magenta in a throwaway build) measured the old pass at 2 marked pixels in a 700x700 frame.
- Fix, scoped to the Study as specified (the shared pass and the Garden/Midnight routes are untouched): a dedicated StudyGroundShadowPass runs one mark-and-darken cycle per receiving surface. The marking step sets GL_DEPTH_FUNC to GL_LEQUAL for its duration (restored by the attrib push/pop), so geometry projected exactly onto the drawn surface passes, while genuine occluders still reject what they cover - shadows stay occluded correctly instead of bleeding through furniture. The floor cycle projects at FY and darkens the floor; the stencil is then cleared and the rug cycle projects at the rug's own height (FY + 0.185) and darkens only the rug, replacing the old single floor-height silhouette that was painted onto both.
- Verification: Linux build clean; scenes.cpp compiles under both MinGW models (GCC 13, -posix and -win32); the only depth token involved, GL_LEQUAL, is OpenGL 1.0-era and needs no guard on the owner's older headers. The magenta test on the fixed pass marks 16,019 pixels in structured furniture-shaped regions on the floor and around the table legs, with the board, pieces and walls clean; a normal-colour scene-shadows on/off pair differs in 16,263 pixels, cross-checking the mask. As always the owner's screen is the aesthetic verdict.

## Cleanup (post-v1.42.3 review)

- The shared GroundShadowPass is removed: the Study was its only call site, so after v1.42.3 it was dead code (the compiler agreed - 'defined but not used' under -Wall). Garden and Midnight were verified unaffected: their scene shadows come from the shadow-map path in the scene draw, and this function was only ever called for the Study. No behaviour change; no version bump.
- Recorded for the GGX step: the Study's furniture shadows are a dedicated stencil path in Rich by design (v1.40's decision, repaired in v1.42.3). GGX work on materials and reflections must not route the Study's furniture back through shadow-map sampling.

## v1.43 - Unified shadow system S1: the configuration refactor

- Stage S1 of the unified shadow programme (design: Unified_Shadow_System_Design.md, Rev. 2, Option B - true PCSS - approved by the owner). No visual change is intended or made: every shadow constant that was hard-coded at a call site now lives in one per-scene table (ShadowConfig in Staunton.h, values in scenes.cpp) - the wide and tight cascade frustums, the cascade blend band, the penumbra growth factor, and the receiving slope-gate band. The shader's blend and gate literals (smoothstep(11.0, 12.5) and smoothstep(0.30, 0.55)) became uniforms fed from the table, initialised at program start to the old literals so scenes that render no map in a frame (the Rich Study) sample exactly as before. Texel snapping is now a per-map flag in the table (on everywhere, as it was unconditionally). lightRadius (lamp) and lightAngle (sun, moon) are recorded in the table as placeholders - nothing reads them until true PCSS lands at S2; Classic's legacy shadow parameters are deliberately not in the table and did not move.
- Verification (the stage's own gate, per the design's C4): before/after captures of all four shadow paths (Study Rich, Study Classic, Garden Rich, Midnight Rich), two runs per build to establish run-to-run variance from the moving lights. Garden (static sun): mean abs diff 0.004 - pixel-identical in practice. Study Classic 0.043 and Study Rich 0.100, both inside their run-to-run bands. Midnight needed a second round to judge honestly: the scene's temporal variance is high (the base build's own run-to-run measured 0.020 in one round and 0.290 in the next, as capture timing lands on different frames of the circling moon at software-renderer frame rates); the round-2 before/after diff of 0.117 sits below both builds' run-to-run values. Linux build clean; scenes.cpp and rich.cpp compile under both MinGW models.
- Next: S2 (v1.44) - the Study's furniture joins the map in Rich, with the snapping investigation and the contact-suppression fix; piece shadows unchanged in that stage.

## v1.44 - Unified shadow system S2: the Study joins the map in Rich, and PCSS becomes true PCSS

- Routing (design S2): the Study's furniture shadows in Rich move from the v1.42.3 stencil pass to the shadow map. One helper decides who serves the Study (StudyMapServes): the map serves Classic whenever it initialises, and Rich too unless the owner flips the new settings key studyshadows=0, which restores the stencil pass as an in-build A/B until the map passes the owner's motion gate. DrawSceneShadows obeys the same helper, so the two systems can never double-draw. The settings contract is unchanged: sceneshadow still governs all Study furniture shadows in both renderers (its gate sits at the DrawSceneShadows call site), and the piece-shadow setting still does not touch them.
- The contact-suppression fix (design 5.7): contact pools are suppressed only when the Classic map serves. The flag previously keyed on "the map is in use", which would have silently killed the contacts the moment Rich took the map; Rich now keeps contacts as the permanent grounding layer its receiving policy specifies. Measured with the cast shadows off, contacts on/off differ across 3,967 pixels at a low threshold (they are a gentle layer by design); in map mode they remain present on top of the cast shadows.
- True PCSS (design 5.4, Option B): each cascade FBO gains a raw-depth twin - a second depth texture with compare mode off and nearest filtering, rendered from the identical viewpoint in the same pass - because blocker search needs real depths and a compare-mode texture cannot be sampled for them. The Rich fragment shader now runs an actual PCSS: a 12-tap blocker search over the raw depth, an average blocker depth, a penumbra from the light's physical size and the blocker/receiver distances (the ortho light projection makes texture depth linear in distance, so the conversion is exact), then 12-tap Poisson PCF at that radius, per cascade, blended as before. The old depth-probe heuristic remains compiled in as the automatic fallback if the raw twins ever fail to initialise. The Study's light size starts at the drawn bulb's physical radius (0.30, set in the S1 table at this stage); distant lights use tan(angular radius) - their tuning is S4's. Verified as a mechanism, not just compiled: instrumentation confirmed the raw twins initialise and reach the shader; forcing the light radius x10 changed 74,124 pixels in the PCSS frame (penumbras balloon) and exactly 0 in a forced-heuristic control build (the heuristic never reads the radius - the control that proves the difference is the PCSS itself).
- The snapping investigation (design 5.6): the snap policy is now switchable in-build (snapmode: -1 config default, 0 unsnapped, 1 snapped, 2 snapped + sub-texel sampling correction - mode 2 records the fraction the snap discards and shifts the sampling by it, so edges can sit at their true positions while the map's texel content stays stable). A frozen-clock sweep (eight captures 17 ms apart across the lamp's sway) measured whole-frame temporal variation at 0.578 (unsnapped), 0.579 (snapped) and 0.316 (corrected) - mode 2 never worse on any step and lowest overall on this renderer, but the metric also contains the lamp-glow cadence and a software renderer cannot settle a motion question. The shipped default stays the proven snap (mode 1 via the config); modes 0 and 2 are one settings key away at the owner's motion gate, where the decision belongs.
- Regression evidence: Classic Study is pixel-identical to v1.43 on a phase-locked (frozen-clock) comparison - mean abs diff 0.0. Rich Garden and Midnight render unbroken under the new sampling (their tuning is S4). The Study's map contribution in Rich measures 17,395 changed pixels against scene-shadows-off, comparable to the stencil path's 15,932. Builds clean on Linux and under both MinGW models; the only new GL tokens (GL_TEXTURE6, GL_TEXTURE8) are #ifndef-guarded like their predecessors.
- The stage gate is unchanged and still open: the owner's F9 build and his motion verdict on the Quadro - the stencil A/B key stays in the build until the map passes in motion on his screen.

## v1.44.1 - S2 review corrections: true PCSS light geometry (26 Nov 2026)
- Problem (S2 source review): the shadow camera sits at twice the light position (an inherited orthographic device), so every depth the PCSS shader reads is offset by the light's distance from the origin, while the penumbra formula divides by the blocker distance - the Study's penumbras were therefore computed from inflated distances, and the report's "physical radius" claim ran ahead of the geometry. The same review found the distant-light blocker-search radius used half the convention of the finite branch. A follow-up claim that the finite branch lacked the blocker-distance division was checked against the committed shader and did not hold: the division is in the finite branch (the quoted line was the distant one), so the correction below is the whole fix.
- Change: RichShadowUpdate takes the true light distance (length of the live light position, per frame - the lamp sways) and passes it as uShLightDist; the shader subtracts it from receiver and blocker distances in both cascades, so all PCSS distances are measured from the actual light and lightRadius 0.30 is the drawn bulb's radius in fact. The shader's overloaded eff variable is replaced by an explicitly named source diameter; the distant branch now builds the same diameter (2 x tan(angle) x true distance), making the blocker-search radius equal the source radius in both branches. The finite denominator gains a 0.25 floor (was 0.001) so a hypothetical near-light blocker cannot explode the penumbra past its existing clamp.
- Method: the design document records the geometry in section 5.4; the review's two deferred items are written into the S4 (animated-caster passes) and S5 (wide-cascade early-out; per-cascade depth uniforms if near/far ever split) stage lines.
- Verification: builds clean on Linux and under both MinGW threading models. Frozen-clock captures with the game assets present (an early capture round ran from a directory without the asset folders and measured an empty room - rerun correctly): the Study map contributes 15,000 changed pixels over scene-shadows-off; v1.44 vs v1.44.1 differ in 1,373 pixels (mean 0.258), the penumbra widening at furniture shadow edges; Classic Study remains pixel-identical to v1.43 (0.0). The owner's motion verdict on the corrected softness is the remaining gate.

## v1.45 - Unified shadows S3: pieces become map casters in Rich (26 Nov 2026)
- Change: in the Rich renderer with piece shadows set to Projected, the pieces now cast into the shadow maps and the stencil piece pass stands down (never both - every piece shadow would double). A new DrawMapCasters() in render.cpp draws the pieces as true 3D casters with placement identical to the visible draw - same squares skipped mid-animation, same eased interpolation and hop, same castling rook, same captured trays - plus one deliberate difference: the capture flight is included, as it is real geometry in the air (the stencil caster omits it). Caster groups compose per the design's settings contract: the scene switch gates the dressing casters, the piece setting gates the piece casters, and the map renders when either group needs it - so Projected pieces cast even with scene shadows off (verified below). The solo/review stage is excluded (it renders no map; the stencil still serves it).
- Scene-0 decision (owed since the S1 review): the Classic board scene gets a valid board-only configuration - row 0 of the shadow table is now a real frustum (half 13, both cascades the same) with a small distant-light angle, and DrawScene renders a pieces-only map there in Rich. The alternative (keeping stencil pieces in that scene's Rich mode) was not taken: one casting system in Rich, everywhere.
- Verification: builds clean on Linux and under both MinGW threading models. Frozen-clock captures (assets present): Study Rich v1.44.1 vs v1.45 differ in 14,331 pixels (the piece shadows changed system; pieces also self-shadow now); with scene shadows OFF, Projected vs Off piece shadows differ in 8,157 pixels (the pieces-only map serving on its own); scene 0 Rich Projected vs Off differs in 5,681 pixels (the board-only map casting); Classic Study remains pixel-identical to v1.43 (0.0) - Classic's stencil piece shadows are untouched, permanently. The owner's gate is the motion test: contact hardening at the bases, no stepping under the swaying lamp, and the moving piece agreeing with its shadow through moves, hops, castling and the capture flight.

## v1.45.1 - S3 review follow-up: one shared piece-placement implementation (27 Nov 2026)
- Problem (S3 source review): v1.45's map casters duplicated the visible piece-placement code - OnDisplay in main.cpp and DrawMapCasters in render.cpp held two copies of the same animation mathematics. They matched, but the design's section 5.2 requirement was structural: factor the placement into a shared form both passes call, so a future change to easing, hop or flight height cannot update the visible piece and forget its shadow.
- Change: the placement sequence (static pieces with the animation skips, the eased moving piece and its hop, the castling rook, the capture flight, the captured trays) was extracted verbatim from OnDisplay into DrawVisiblePieceSet() in render.cpp. OnDisplay now calls it where the inline block stood; the shadow-map caster composition calls the same function; DrawMapCasters and its duplicated body are removed. Material setup stays at the call sites, as the review allowed.
- Verification: behaviour-preserving by measurement - frozen-clock captures of v1.45.1 are pixel-identical to v1.45 in both Study Rich and Classic Study (0.0). The same captures answer the review's smoke-test request for the other two scenes: Garden Rich Projected vs Off piece shadows differ in 5,088 pixels, Midnight in 6,203 - the piece casters serve both scenes' maps. Builds clean on Linux and under both MinGW threading models.

## Note on v1.45.1 (S3 follow-up review, 27 Nov 2026)
- Precision, recorded from the review: the shared-placement statement covers the visible draw and the Rich map casters. Classic's stencil caster (DrawShadowCasters) keeps its own animation calculations - deliberately, as part of the preserved Classic path. The codebase therefore has one placement implementation for everything Rich, plus the legacy stencil one for Classic; descriptions should not claim a single implementation overall.

## v1.46 - Unified shadows S4: Garden and Midnight under the unified system (27 Nov 2026)
- The animated-caster fix (carried from the S2 review): the Garden's tree sway read the elapsed clock inside PlaceTreeSway, so the compare map, the raw-depth map and the tight cascade - up to four caster draws per frame - could each hold a slightly different tree pose, and the raw map could describe a different silhouette from the comparison map it supports. The sway time is now captured once per frame in DrawScene (g_swayT) and shared by every caster pass and the visible draw. Midnight needed no equivalent: its casters are static and its moving light already comes from the single per-frame liveLightPos.
- Per-light tuning assessment: frozen Rich captures of both scenes were inspected before touching any number. The Garden's tree shadows read broad and soft (angle 0.010), Midnight's column shadows soft but defined (angle 0.006) - both match the characters the design asks for, with no acne, striping or missing shadows at the test camera. No angle was changed on software-renderer evidence; final softness calibration belongs to the owner's Quadro gate, where the two angles are single numbers in the shadow table.
- Verification: builds clean on Linux and under both MinGW threading models. Frozen-clock captures (where the sway time is a constant in both builds, so identity is the expected result): Garden and Midnight, Rich and Classic, are all pixel-identical to v1.45.1 (0.0). The fix's effect is live-motion only - the passes now agree by construction - and the owner's in-motion verdict on both scenes is the stage gate. This commit also carries the v1.45.1 review precision note appended after that version shipped.

## v1.47 - Graphics audit fixes: tier policy, fallbacks, resource allocation, startup order (27 Nov 2026)
- Finding A (tier policy, design section 5.9): RenderShadowMap now implements the Rich tiers - Low renders the wide map alone and the probe heuristic (no raw-depth twins), Medium renders true PCSS on the wide map alone, High adds the tight cascade. Below High the shader receives the wide map as its own second cascade, making the cascade blend a no-op. Allocation follows the same policy in InitShadowMap: the tight map and the raw twins are created only for the modes that use them.
- Finding B (fallbacks): the Study's stencil ground-shadow pass no longer refuses to run below High detail - the gate left Medium with no furniture shadows at all when the map could not initialise. Midnight gains the fallback it lacked: DrawMidnightSoftShadows slips one soft ellipse per temple column away from the circling moon (the Garden's decal language, driven by liveLightPos), serving when scene shadows are wanted but the map is unavailable.
- Finding C (resources): the tight map's framebuffer verdict is now its own (smTightOK); a tight failure costs the tight cascade, never the wide map. Classic allocates the wide map alone - the tight map and both raw twins are Rich-only resources now.
- Finding D (startup): LoadSettings runs before LoadModels in InitGraphics, so the saved preferences exist before model tiers are selected; a Low player no longer preloads the High and Medium tiers.
- The Graphics menu's "Shadows" row is renamed "Piece shadows" (the audit's suggestion) - it drives pieces only; scene shadows have their own row.
- Verification: builds clean on Linux and under both MinGW threading models. Frozen captures against v1.46: High Rich in the Study, Garden and Midnight and High Classic in the Study are all pixel-identical (0.0) - the High path is untouched. Medium Rich (wide-only PCSS) renders with shadows present (17,938 px against all-shadows-off); the Study stencil fallback at Medium contributes 15,930 px against scene-shadows-off; the Midnight decal fallback, exercised on a build with shadow-map initialisation forced to fail, contributes 4,084 px against scene-shadows-off and reads correctly at the column bases. The penumbra question from the S4 gate is closed by measurement in the same period: capping the PCSS penumbra at 0.6/0.45/0.3 - and even 0.15 in the Study and 0.05 in Midnight - changes zero pixels; the game's penumbra peaks below 0.15 world units, so the softness the owner saw is the low lamp's long silhouettes plus a small blur, working as designed. Left as it is, at the owner's word.

## v1.47.1 - InitShadowMap: optional-resource failures are settled, not retried (27 Nov 2026)
- The v1.47 review found the defect in the new initialisation logic: the early return required every requested optional resource to have SUCCEEDED, while the failure guard only covered the wide map. With the wide map healthy but the tight framebuffer or a raw twin failing, InitShadowMap fell through and rebuilt everything on every frame - the fallbacks were wired, but the game paid a full re-allocation per frame to reach them. The reviewer was right; the miss was in the retry logic, not the tier policy.
- The fix keys the early return on the ATTEMPTED configuration (smCfgTight/smCfgRaw, recorded after every attempt, whatever the outcome): for an unchanged configuration the answer - success or failure - is settled, and a configuration change (renderer, tier or map size) is the only retry trigger. The reviewer's second point is handled too: a downgrade at the same resolution now releases the tight texture and raw twins the new mode does not use, instead of holding them until a resize.
- Proof, on instrumented builds with the framebuffer verdicts forced to fail: over a five-second run the v1.47 code re-ran the initialisation body 5 times (tight failure) and 10 times (raw failure) - once per rendered frame at software-renderer speeds, and proportionally worse at real frame rates - while v1.47.1 runs it exactly once in both cases, after which the wired fallbacks serve (wide-only PCSS for a tight failure, the probe heuristic for a raw failure). Frozen captures: High Rich Study is pixel-identical to v1.47 and v1.46 (0.0; one intermediate capture showed sub-threshold shimmer that a same-code re-run proved to be harness noise - the re-run is the 0.0 of record). Builds clean on Linux and under both MinGW threading models.

## v1.48 - Unified shadows S5: the two structural savings (27 Nov 2026)
- The wide-cascade early-out (carried from the S2 review, per design section 6): the Rich shader computed the wide cascade's full PCSS - blocker search plus filtering - for every fragment, then blended toward the tight cascade by a radial weight. The blend band sits at 11.0-12.5 world units, so across the whole board and room interior the weight is saturated and the mix discarded the wide result entirely. The shader now computes the blend weight first and skips the wide evaluation wherever the weight is exactly saturated; at saturation mix(a, b, 1) is b, so the skip is exact, not approximate. In the blend band and beyond, both cascades evaluate as before.
- Scene 0 collapsed to a single cascade (the S3 review's candidate): its configuration row defines both cascades as the identical frustum (half 13, 4/42), and at High the game rendered that same map twice per frame (four caster passes with the raw twins). A cascade no tighter than the wide one is now treated as no cascade: it is neither allocated nor rendered, in InitShadowMap's needs test and in RenderShadowMap alike, and the shader receives the wide map as its own second cascade - the same construction the lower tiers use. The rule is general (tight.half < wide.half), not a scene-0 special case.
- The frame-cap question, answered with the owner's own readings: his overlay shows 67-73 FPS in Rich, so the GPU is not spinning at an unbounded frame rate - the 40-60% is per-frame cost, and a cap would not reduce it. No cap is added; the savings above attack the per-frame cost itself.
- What remains of S5 is measurement, and it belongs to the owner's Quadro: the protocol (Study in Rich High / Medium / Low-with-Projected / Classic High, GPU% at each) isolates the tight cascade's and PCSS's prices now that the tier wiring makes them switchable, and its numbers decide whether any boundary moves. The design's one conditional retirement - the Study stencil selection in Rich (studyshadows=0), if S2's gate has stayed passed - is put to the owner rather than taken silently: the A/B has been his comparison tool since v1.44.
- Verification: builds clean on Linux and under both MinGW threading models. Frozen captures against v1.47.1 are pixel-identical (0.0) in High Rich across the Study, Garden and Midnight, and in scene 0 under both renderers - both changes remove only work whose result was discarded or duplicated. (One Study capture in the batch came back black and was redone under the brightness check before use.)

## Correction to the v1.48 report (27 Nov 2026, from the S5 review)
- The report said single-cascade modes were untouched by the early-out because "wb reads 0 there". That was wrong: below High the shader receives the wide map as its own second cascade with uShadow2 enabled, so the blend weight can saturate there too, and the early-out removes duplicated sampling in Low, Medium and scene 0 as well - beneficially, and with identical output (both branches sample the same texture with the same coordinates; scene 0's High capture in the v1.48 batch exercised exactly this path and was pixel-identical). The correction is to the explanation, not the code.
- The frame-cap paragraph conflated two quantities: a cap does not reduce per-frame cost, but it can reduce average GPU utilisation, power and temperature by rendering fewer frames. At the owner's measured 67-73 FPS the reclaimable headroom is small, and the no-cap decision stands on that basis.

## S5 Quadro measurements (27 Nov 2026, owner-measured)
Protocol: Task Manager, Staunton.exe on the Quadro (GPU 1 - 3D), Study, default board view, settled readings; FPS vsync-pinned at 62 in all four (worst frame 16-17 ms), so GPU % is comparable per-frame cost.
- Rich High: 49.2% GPU
- Rich Medium: 15.4% GPU
- Rich Low (Projected): 10.7% GPU
- Classic High: 11.2% GPU
Diagnosis: the tight cascade is the dominant Rich cost (High->Medium removes ~34 points, about two-thirds); PCSS versus the probe heuristic is ~5 points (Medium->Low); Rich Low costs the same as Classic High. Rich High sits inside the pre-S5 40-60% baseline band, so the v1.48 early-out shows no dramatic High-tier change under this metric. Candidate lever recorded for a future stage: shadow maps do not depend on the camera, so in scenes where nothing that casts or lights changes between frames, the map passes could be rendered on demand instead of every frame - identical images, cost removed only where the maps would have been identical anyway.

## Correction to the S5 measurements entry (27 Nov 2026, from the S5 review discussion)
- The on-demand caching candidate recorded above does not survive inspection of the source: the Study lamp sways (its live position feeds the shadow camera), the Garden casters sway and the Midnight moon circles, so in all three Rich scenes the map contents change continuously and a cache would invalidate every frame; holding the maps still would change visual behaviour. Only scene 0 (static light, board-only casters) is a genuine caching candidate, and it is not where the measured cost lives. The agreed order instead: per-pass profiling (v1.48.1, below), then conservative tight-cascade caster culling, then the scene-0 caching experiment, then a repeat of the Quadro protocol. The Study stencil A/B is retained meanwhile.

## v1.48.1 - Per-pass GPU profiler, gated (27 Nov 2026)
- A diagnostic for the tight-cascade package the S5 measurements isolated: which of its parts - comparison-map rendering, raw-depth generation, main-pass sampling - actually carries the ~34-point High-to-Medium difference. GL_TIMESTAMP marker pairs (points in the command stream, so segments may nest where begin/end elapsed queries could not) bracket the four shadow-map sub-passes inside RenderShadowMapEx - wide comparison, wide raw twin, tight comparison, tight raw twin - and two visible-draw segments in OnDisplay: the scene draw (map passes included) and the post-scene stretch (fallback passes, frame, board, pieces). A derived line reports maps-total and scene-visible (scene minus maps), which is where the sampling cost lives.
- Results are harvested four frames later through a query ring, never blocking on the GPU; samples outside a sane range are discarded as mismatched pairs. Every 120 harvested frames a report goes to stdout and is appended to perftiming.log, headed with the live configuration (scene, renderer, quality, map size) so each tier's run labels itself.
- Gating: the new settings key perftiming (settings.txt only, no menu row) defaults to 0. At 0 every entry point returns on that single test - no query object is created and no marker is issued. If the timer-query entry points cannot be loaded, the profiler disables itself with one printed line and the game runs on.
- Verification: builds clean on Linux and under both MinGW threading models; the new GL tokens (GL_TIMESTAMP, GL_QUERY_RESULT, GL_QUERY_RESULT_AVAILABLE) are #ifndef-guarded for the older MinGW headers and all four query functions load through GetProcAddress, so nothing new is linked. Frozen captures with the profiler on and off are pixel-identical (0.0) in the Study at High and Medium and in the Garden at High; against v1.48 the only delta is the mouse-hover marker's square, a harness pointer artifact (the marker follows the virtual display's pointer, which rests in a different place between sessions). A live software-renderer run at Medium produced the full report with correct per-tier pass presence (tight rows n/a) and clean sample counts - magnitudes there are the software renderer's, not the Quadro's; the per-pass split that matters is the owner's to collect.

## v1.48.2 - Profiler harvest fix (27 Nov 2026)
- Field failure of v1.48.1: on the owner's Quadro the profiler produced no output at all - no report, no log file - while the same build reported correctly under the VM's software renderer. Cause: v1.48.1 revisited each query slot exactly once, four frames after issue, and DISCARDED the slot's data if the tail marker's result was not yet available. A software renderer executes almost synchronously with submission, so results were always ready; a real GPU running with frames queued ahead (vsync plus driver pre-rendering) can sit further behind submission than the ring's depth, so every slot was discarded unready, the harvested-frame count never moved, and no report ever fired.
- Fix: the harvest is now a deferred in-order walk. A separate read pointer trails the write pointer; each frame it harvests every slot whose results ARE ready and stops at the first that is not - that slot's data stays in place and is retried next frame, never dropped for lateness. The ring deepens from 4 to 8 slots. If the write pointer ever laps the read pointer (lag beyond the whole ring), the single oldest slot is surrendered so live queries are never overwritten - a bounded loss that keeps the harvester moving.
- The self-disable path (timer-query entry points unavailable) now also appends its line to perftiming.log, so that failure is visible in the folder the owner checks instead of only on a console window.
- Verification: builds clean on Linux and under both MinGW threading models. Frozen captures with the profiler on and off remain pixel-identical (0.0, Study High). A live software-renderer run with the new harvester produced the full report with clean counts (120/120 per pass at Medium) - the software renderer cannot reproduce the field condition (it never lags), so the Quadro re-run is the proof of this fix.

## v1.48.3 - Profiler rebuilt on CPU timing (27 Nov 2026)
- v1.48.2 also produced no log on the owner's Quadro, under a verified-correct protocol (title confirmed in-window, a full 30 s at the board, settings saved by the game itself on exit). Two harvest designs over the GL timer-query path have now failed on the target hardware while passing on the builder's software renderer, and the failure leaves no trace to diagnose remotely. Per the standing rule - and the commitment made to the owner before the v1.48.2 run - the technique class is replaced, not patched again.
- The profiler now times the same six segments on the CPU wall clock (QueryPerformanceCounter / clock_gettime), with a glFinish at both ends of each segment so a span covers the segment's GPU work completing, not just its submission. The finishes serialise the pipeline: absolute frame cost inflates while profiling, every segment pays the same sync tax, and the split between passes - the question the profiler exists to answer - is preserved. No GL extension is loaded or queried, so there is nothing left for a driver to withhold.
- A proof-of-life line ("profiler active") is appended to perftiming.log on the first profiled frame, so the file's mere existence now confirms the gate, the settings load and the frame loop on the machine under test, independently of any report.
- Verification: builds clean on Linux and under both MinGW threading models. Frozen captures with the profiler on and off remain pixel-identical (0.0, Study High) - glFinish changes scheduling, never output. Live software-renderer runs wrote the active line immediately and full reports with correct per-tier pass presence (Low: wide comparison only, raw rows n/a). As with v1.48.2, the Quadro run is the field proof - but this time the mechanism shares no component with the two that failed there.

## S5 per-pass measurements (27 Nov 2026, owner-run on the Quadro, v1.48.3 profiler)
Protocol: Study, Rich High, mapsize 2048, board view, 25 consecutive report blocks of 120 frames each; the figures below are the settled values the blocks converge to. The profiler's glFinish brackets inflate absolute times (the pipeline is serialised while measuring), so these numbers are a SPLIT, not absolutes - they rank the passes against each other.
- wide comparison map: ~1.06 ms
- wide raw-depth twin: ~0.97 ms
- tight comparison map: ~0.98 ms
- tight raw-depth twin: ~0.96 ms
- All map passes together: ~3.97 ms of a ~9.6 ms measured frame (scene ~7.3 ms including the maps, post-scene ~2.25 ms); the visible scene draw (scene minus maps, sampling included) settles at ~3.3 ms.
Finding: the four map passes cost almost exactly the same, although the tight cascade's frustum (half 12.5) covers a fraction of the wide one's (half 27). The tight pass's price is therefore not its coverage but its caster set: it re-submits the entire scene's casters - every Study furniture item included - into a board-sized map. The tight pair (~1.93 ms) is about half the whole map budget. This is the measurement the agreed plan's step 2 aims at: conservative tight-cascade caster culling (per-item bounding-sphere test against the tight frustum; the pieces stand inside that frustum by construction, so the cullable set is the furniture). The wide passes gain little from culling - their frustum is the room.

## v1.49 (27 Nov 2026) - tight-cascade caster culling (S5 step 2; Study is the pilot gate)
The S5 split showed the tight cascade costing as much as the wide one although its frustum covers a fraction of the room: it re-submits every caster in the scene. This stage skips, in the tight passes only, casters that are certainly outside that cascade's frustum.
- Bounds strategy, per the design review: no hand-maintained radii. RoomModel now retains a local bounding sphere (centre bc[3], radius br) computed in LoadRoomModel from the vertex extents the loader already calculated, so a model's bounds follow its asset. SceneBox items derive their bound from their own parameters (the half-diagonal). Midnight's GLU-cylinder geometry (temple columns, braziers) is not routed through either helper and is never culled this stage - it fails open by construction.
- The test (CullSkipLocal, scenes.cpp) is transform-aware: during a shadow pass the modelview IS the cascade's own snapped light view, so the item's local centre transformed by the current modelview lands in light space directly, and the radius is scaled by the modelview's largest basis-column length (safe under non-uniform scale, parent rotations and animation sway - the matrix at draw time is the truth). An item is skipped only when its whole sphere lies beyond one padded face of the orthographic box (x/y +-half, z in [-far, -near]); the pad is 0.5 world units on every face. Anything uncertain fails open: disarmed -> drawn, degenerate radius -> drawn, NaN comparisons false -> drawn.
- Arming: RenderShadowMapEx arms the box only for the tight cascade (primary == false) and only when settings.culltight == 1; both renders inside the call (comparison map and raw-depth twin) share the arming, and it is cleared before the call returns. The wide cascade, every visible draw and the pieces (never routed through the culling helpers) are untouched.
- Gate: settings.txt key culltight, default 0 (off) until the owner's motion gate passes; the switch stays afterwards as the A/B kill-switch.
- Instrumentation: the per-pass profiler report gains a "cull: tested N skipped (P%)" line per window whenever any test ran.
- Verification (builder-side, software renderer): frozen captures with culltight on vs off are pixel-identical (0 pixels changed) in all three scenes at Rich High / 2048 - Study (the pilot gate), Garden (swaying model casters, all routed through PlaceRoomModelC), Midnight (SceneBox parts tested per part; GLU geometry unculled). Cull-off captures match the v1.48 baselines except the known 352-pixel harness hover-marker artifact. A live instrumented run (Study, Rich High) reports tested 8400, skipped 5328 (63%) over 120 frames - 35 items tested per tight render, two renders per frame: about two-thirds of the tight caster submissions are removed. Builds clean on Linux and MinGW (posix and win32); the new code uses no GL tokens beyond the already-guarded set.
- Still the owner's, on the Quadro: the profiler split with perftiming=1 + culltight=1, the GPU-utilisation protocol with perftiming=0 (the actual performance verdict), and the motion gate - Study lamp sway, Garden tree sway, Midnight moon - A/B'd with the kill-switch. If accepted, a later version flips the default to 1.

## v1.49 field note (27 Nov 2026) - first owner run did not engage the culling
The owner's first v1.49 profiler run (Study, Rich High, 2048, 28 blocks) contains no "cull:" line in any block, and its settled split matches the v1.48.3 baseline within noise (tight pair ~1.89 ms vs ~1.93; maps-total ~3.88 vs ~3.97). Conclusion: culltight was not 1 at launch on that run - the gate was off, so the run measured the unmodified path. (If it had engaged, the report would print the cull line and the VM reference run's 63% skip rate would have a counterpart.) Discriminator for the re-run: v1.49's SaveSettings always writes a culltight line, so a settings.txt with no culltight line at all means the old binary is still running; culltight=0 in the file after exit means the =1 edit was not in place at launch (an edit made while the game is open is overwritten on exit). No code change follows from this - the mechanism is proven engaged and pixel-identical on the builder side; the Quadro verdict awaits a run with the gate actually on.

## v1.49 Quadro result (27 Nov 2026) - culling engages and skips ~63%, bracketed tight times unchanged
The corrected owner run (culltight=1, perftiming=1, Study, Rich High, 2048, 18 blocks) prints the cull line in every block: tested 8400, skipped 5040-5736 (60-68%, settling ~63-66%; the rate breathes with the lamp's sway, which moves the light view against the room). The mechanism is proven in the field and matches the builder-side reference (63%).
The finish-bracketed pass times, however, did not move: tight pair ~1.95 ms against the ~1.93 ms culling-off baseline, maps-total ~3.93 vs ~3.97 - noise. Reading: on this GPU the tight pass's bracketed cost is not dominated by the culled submissions. What remains in the pass is what culling can never remove - two 2048x2048 depth clears and the FBO work (fixed), plus the retained core the cascade exists for (the pieces and the board table, the heaviest geometry in the set). The culled items are mostly light furniture. This is the reviewer's stated qualification arriving on schedule: a submission reduction is not a time reduction.
The designated arbiter is still outstanding: the GPU-utilisation protocol with perftiming=0 (the bracketed profiler serialises the pipeline and may mask free-running savings), plus the motion gate. If utilisation also does not move, the culling stands as a correct, pixel-identical optimisation that simply is not this GPU's bottleneck, and the performance hunt re-aims at what the split shows next: the wide pair and the visible scene's sampling cost.

## v1.49 Quadro performance verdict (27 Nov 2026) - the submission reduction does not translate
The owner's Task Manager protocol with perftiming=0 and culltight=1 reads 50-60% GPU - the same band as the culling-off baseline (49.2% protocol value). Combined with the unchanged bracketed tight timings, both of the review's performance gates fail on their stated criteria while the correctness gates hold (pixel-identical, field-proven 63% skip). Conclusion: tight-cascade caster submissions were never the Quadro's bottleneck. The tight cascade's real cost concentrates where culling cannot reach - the fixed pass costs and the retained core, above all the 32 pieces rendered twice (comparison + raw twin) into 2048x2048 maps; removing the whole cascade (Medium) is what moved utilisation in the original protocol, and the pieces are the difference between "cascade present" and "cascade culled". Disposition per the review: culltight stays default OFF, the code stays in as an approved experimental optimisation (pixel-identical, kill-switchable, negligible disarmed cost), and no compensating changes are made - High keeps its 2048 maps, the moving lights and the shadow appearance. The performance question re-aims: if it is pursued further, the candidates are the pieces' shadow-pass cost and the visible scene's sampling cost, not caster submissions.

## v1.49.1 (27 Nov 2026) - review follow-up: counter width + documented assumption
Two non-blocking notes from the v1.49 source review, actioned. (1) The cull counters are now unsigned long long: as 32-bit longs on Windows, reset only by the profiler report, they could in principle overflow across a very long profiler-off session with culling enabled (~140 hours of continuous play at the measured test rate - distant, but the width makes the question moot). The report line's format follows (%llu). (2) The radius-scale comment in CullSkipLocal now documents its assumption explicitly: the largest basis-column length equals the maximum stretch only while the transformed basis stays orthogonal, which holds for every current placement path; a future nested non-uniform scale followed by another rotation (shear) would need an operator-norm-safe bound. No behaviour change: builds clean on Linux and MinGW (posix, win32); frozen Study High captures are pixel-identical with culling on and off, and identical to v1.49's verified captures. (One capture in the verification batch landed as a full-frame, max-delta-13 outlier; a same-settings repeat and the on/off pair are mutually pixel-identical, isolating it as a first-capture artifact of the software-renderer harness, not a code difference.)

## v1.50 (27 Nov 2026) - scene-0 shadow-map caching (S5 step 3)
Step 3 of the agreed S5 order, built to the reviewed contract (plan + review in the v1.50 folder). Scene 0's Rich shadow map is pieces-only under a completely static light, and its content is a pure function of the piece arrangement and the map's settings inputs - yet it was re-rendered every frame (comparison map plus raw-depth twin, up to 2048x2048). The cache reuses it while everything it depends on is unchanged.
- Scope: scene 0, Rich, projected piece shadows only. Only DrawScene's kind==0 caller passes the new cacheable flag through RenderSceneMap into RenderShadowMap; Classic scene 0 uses stencil projection and has no map to cache.
- Invalidation, checked in this order each frame: no valid record yet ("first"); a transient caster is moving - anim.active || capFlight.active, checked before the board because the board already shows a move's destination while its piece is travelling, and capFlight (0.6 s) outlives anim (<= 0.45 s) ("anim"); the exact int[64] board snapshot differs - the captured trays are derived from the board counts inside DrawCapturedTrays, so the snapshot covers them, and every board-changing path (moves, undo, restart, PGN load, review navigation) is caught without chasing mutation call sites ("board"); the configuration changed - quality, shadows mode, mapsize, snapmode, the built map size, or the light position ("config"); another scene rendered into the shared map textures since the record (a shadow-map write generation, bumped on RenderShadowMap's render path only, so a hit never invalidates itself) ("overwritten"); the map resources were rebuilt (a resource generation, bumped by InitShadowMap's rebuild path) or a needed texture is absent ("resource").
- A mid-flight render is never recorded: while either animation flag is up, the frame renders as before and any previous record is dropped, so no later frame can be served a map whose moving piece hangs in the air.
- The render/activate split the review required: RichBegin zeroes the shader's shadow state every frame (texture units 5-8, both shadow-enable uniforms, PCSS, the sampling corrections), so a hit skips only the two depth renders and still calls RichShadowUpdate - from cached copies of the matrix, the sampling corrections, the light distance and the built size, never from the live globals (smM is shared and may hold another scene's matrix by then). Camera movement does not invalidate: the map is light-space.
- Gate: settings.txt key cachemap0, default 0 (off) until the owner's play gate passes; with the gate off the code path is the pre-v1.50 renderer apart from the write-generation increment.
- Instrumentation: the profiler report gains a "scene0 cache: hits H miss M (first/board/anim/config/overwritten/resource)" line per window whenever the cache decided anything - the invalidation reason, not just the count, so a stale shadow can be tracked to its cause.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); the new code introduces no GL tokens at all. Frozen scene-0 captures at Rich High / 2048 with cachemap0 on vs off are pixel-identical (0 pixels changed). An instrumented run (static board, perftiming=1, cache on) reports its first 120-frame window as hits 119, miss 1 (first) - the map renders once and is then served from cache, and the wide-pass timers fire only on the rendering frame. The move/capture/scene-switch paths cannot be exercised builder-side (the harness has no input); they are the owner's play gate, with the reason counters as the diagnostic.
- Sized honestly, as in the plan: scene 0 is the cheapest scene. This removes one comparison+raw render pair from its Rich frames between moves and completes step 3 with a provably-safe saving; it does not address the Study's utilisation, whose cost the culling experiment located in the retained pieces and the fixed pass work. The 2048 High target and all shadow visuals are unchanged.

## v1.50 field note (27 Nov 2026) - new binary confirmed on the owner's machine; Study split unchanged
The owner's settings.txt, saved by the game itself, ends with a cachemap0=1 line - a key only v1.50's SaveSettings writes - so the v1.50 binary is confirmed running on the Quadro machine, with the cache gate on. The perftiming log pasted alongside it is scene=1 (the Study): no scene0 cache line appears, as designed - the cache exists only on the kind==0 path. Read as a regression check instead, the Study split on v1.50 matches the v1.48.3 baseline within the usual band (maps-total settling ~4.0-4.2 ms against ~3.97; scene-visible ~3.5 against ~3.3; cull line live at 60-69% skipped, culltight still 1 in the owner's settings). The shared RenderShadowMap changes cost the Study nothing measurable. Still outstanding: the scene-0 play gate itself - moves, captures, scene switch and back - with the cache line as its readout.

## v1.51 (27 Nov 2026) - the test system: gates in the menu, verdicts on screen, and a self-test that plays the sequence itself
- Why: through v1.49-v1.50 every owner test ran the same manual protocol - edit settings.txt with the game closed (edits made while it runs are overwritten on exit), play a scripted sequence by hand, then dig counters out of perftiming.log and paste them back. The friction sat entirely on the owner. v1.51 replaces the protocol with an in-game system in three layers; future features add their checks to it instead of inventing a new ritual.
- Layer 1, switches in the menu: the three test gates (perftiming, culltight, cachemap0) are rows in the Graphics tab now, toggled and saved like every other setting (GRAPHICS_ROWS 11 -> 14). The graphics list outgrew the shared settings top, so it starts higher (GraphicsTopY, winH*0.70); the settings list keeps its own top. All three gates are read live each frame, so flipping one mid-session is safe.
- Layer 2, verdicts on screen: the perf overlay gains a second line in scene 0 - "scene0 cache: hits H - miss M - last miss: <reason>" (or "off") - fed by new session totals in scenes.cpp (g_c0HitsTotal/g_c0MissTotal/g_c0LastMiss, and cumulative per-reason g_c0MissWhy[6]; the profiler's window counters are unchanged). A Tests screen (new UI_TESTS state, entered from both menus) shows the same counters live, plus the culling session totals (g_cullTestedTotal/g_cullSkippedTotal, which never reset, unlike the profiler window pair).
- Layer 3, scripted self-tests: the Tests screen's Run command drives a state machine from the game tick. It snapshots the owner's game (GameSnapshotSave/Restore in engine.cpp - the field set mirrors ParsePGN's proven snapshot), saves the settings it touches, starts a two-player scratch game in scene 0 with the cache armed, and plays the v1.50 play-gate sequence itself through the engine's own DoMove/Undo: settle and engage, e2-e4, d7-d5, e4xd5, undo twice, scene round-trip to the Study and back. Five checks, each a PASS/FAIL line on screen: cache engages and serves hits; a move invalidates (anim, then re-cache); no cached frame is served while a capture flies (a standing invariant sampled every tick against the animation state); undo invalidates (board); a scene switch overwrites. Results are also written to test-results.txt - the one small file to paste back if a check ever fails. The scratch game is then discarded and the owner's game and settings restored exactly.
- Robustness details, each earned in testing: the settle windows and the scene-away wait are counted in rendered frames / texture writes (cache decisions, g_smWritesTotal), never in ticks - under the software renderer ticks run far ahead of frames and a tick-counted wait "passed" without the Study ever rendering. The scene step forces sceneshadow on (saved/restored) so the Study really renders its map. Every step has a 25 s timeout that fails the step and restores. Squares are engine indices (row 0 is rank 8: e2 = 52).
- Verification (builder-side): builds clean on Linux and MinGW (posix and win32); no new GL tokens. The Graphics and Tests screens were captured and read (all 14 graphics rows fit; the Tests screen shows its live counters). The driver itself was run end-to-end under the software renderer with a harness-only auto-start in a throwaway copy (the shipped code has no auto-start): final result 5 of 5 checks passed, written by the game to test-results.txt. The two failures on the way were test-script bugs, both fixed and re-proven: mirrored square indices, and the tick-counted scene wait above. Owner gate: pull, open Tests from the menu, Run - expect the same five PASS lines on the Quadro, with his own game untouched afterwards.

## v1.51 field note (27 Nov 2026) - owner run on the Quadro: 5 of 5
The owner's own screenshot of the Tests screen after running the self-tests on the Quadro machine: all five checks PASS ("5 of 5 checks passed - saved to test-results.txt"). The live counters in the same shot: scene-0 cache on, hits 48 / misses 95 session totals with last miss "overwritten" (the expected tail of the scene round-trip), and tight culling on at 262,010 tested / 166,020 skipped (63%) - the known culling rate, now readable in-game. With this, the v1.50 scene-0 play gate is discharged on the target hardware by the game itself, and the test protocol that motivated v1.51 (settings.txt edits, hand-played sequences, log pasting) is retired for the cache. Next in the agreed order: S5 step 4 re-measure, then GGX.

## v1.52 (27 Nov 2026) - the v1.51 review corrections, and the test net widens
An external source review of v1.51 raised four points; all four were verified against the source and all four were right. (1) The flight invariant was sampled in the timer tick, which can miss a flight's last rendered frame - it is now counted where it is decided: scenes.cpp increments a session counter (g_c0FlightHitViolations) inside the cache-hit branch if a transient caster is active, and the driver asserts the counter never moves. The classification makes it unreachable today; that is the point of a guard. (2) Miss classification checked "first" before "anim", so every flight frame after the first was mislabelled - transient now outranks "first". (3) The main-menu version label had lagged two versions behind the window title (it read v1.49.1) - now v1.52. (4) The 13-row main menu overflowed the default window (Quit fell below the screen): the menu now uses a 31 px row spacing (RowAt takes a spacing parameter; the other screens keep 34) and a raised top, and the status line takes the hint line's slot instead of colliding with the footer. Verified in a 700x700 capture: all 13 rows plus both footer lines visible. The review's qualification stands as a known limit: below ~650 px window height the menu and graphics layouts crowd the footer; the game is played fullscreen.

The Tests screen gains a second suite, "Run integration tests", covering the rest of the original v1.50 acceptance list by runtime rather than by reasoning: a composed 15-half-move line containing an en-passant capture, a castle and a promotion (each judged on the shared flight evidence - anim invalidation, the decision-point violation counter, hits resumed), then Restart, a prepared PGN load (asserted loaded at the right length), review navigation out and back, and a camera swing, which is the negative check - ten rendered frames of pure camera motion must produce no miss at all. The line itself caught its author once: the first composed draft played a waiting move after the pawn reached d7, but that pawn gives check on e8, so the waiting move was illegal - the engine was right, the script was wrong, and Black's reply is now Ke7, stepping out of the check before the promotion. Builder evidence under the software renderer, using a harness-only auto-start in a throwaway copy (the shipped driver is untouched): core suite 5 of 5 PASS, integration suite 7 of 7 PASS, archived beside this entry. With both suites green, the original v1.50 acceptance list is now fully covered by automated runtime checks; the owner's run of both suites on the target machine is the remaining confirmation. The earlier claim that the v1.50 gate was fully discharged by the v1.51 core suite alone was overstated - it covered the basic paths, and this entry corrects the record.

## v1.52 field note (27 Nov 2026) - owner run on the Quadro: 12 of 12
The owner's screenshots of the Tests screen after running both suites on the target machine: core 5 of 5 PASS (last miss "overwritten", the expected tail of the scene round-trip) and integration 7 of 7 PASS (en passant, castling, promotion, restart, PGN load, review navigation, camera). Session counters in the same shots show culling steady at 63-64% skipped. With this, the original v1.50 acceptance list is closed on the target hardware by runtime tests end to end - every scenario the list named is now a check the game runs on itself. The testing framework the owner asked for in place of the settings-file protocol is the standing way future rendering work gets verified.

## v1.53 (27 Nov 2026) - the test system learns to leave no trace
The v1.52 review found two state-restoration defects in the test driver, both real. (1) The integration suite's camera step moved camThetaT by +50 degrees and nothing restored the camera, so each run permanently rotated the owner's view. The driver now saves all six camera values (theta/phi/dist, current and target) at start and restores them in TestFinish - which is the single exit for completion, timeout and abort alike, so the timeout path is covered by construction. (2) More serious: GameSnapshotSave/Restore did not preserve liveBackup, so an owner who launched the integration suite mid-review (reachable from the pause menu) would have had the scratch game's backup left behind, and exiting review afterwards would have restored the scratch position instead of their live game. liveBackup is now a field of the snapshot - one field beyond ParsePGN's set, deliberately, with the reason recorded at the field. The review's reporting note is also addressed: each suite writes its own results file (test-results.txt, test-results-integration.txt) and the Tests screen names the file it saved. Builder evidence under the software renderer: both suites green again (5 of 5, 7 of 7), and the restoration fixes were proven in the review's exact scenario - a harness-only setup in a throwaway copy built a real game, played two moves, entered review, then ran the integration suite: the camera values after the run equal the values before to the printed precision, the run finished with the review still active, and exiting review returned the owner's live position (full log archived with the version sources).

## v1.54 (27 Nov 2026) - the quantised shadow camera: a prototype that changes nothing until it is switched on
- Why: the Study-cache investigation reached a measured fork. The lamp sways, so the complete shadow transform never repeats (0 identical consecutive matrices in 3,326 sampled pairs), and a cache keyed on the existing transform would never hit. The chosen experiment: quantise the shadow camera position to a world grid before the lookAt, so the transform repeats while the lamp stays in one cell. Trajectory sampling predicted reuse of 89.4% / 94.6% / 97.4% of frames at grids 0.05 / 0.10 / 0.20, with cell identity and matrix identity in perfect agreement. v1.54 builds the quantisation only - no cache - so the visual cost of the stepping can be judged in motion before anything depends on it.
- The gate: a new Graphics row, "Study Shadow Camera Grid (test)": Off / 0.05 / 0.10 / 0.20, default Off, persisted as quantgrid. The Graphics list grows to 15 rows and tightens to 31 px spacing (the menu's v1.52 density) so all rows fit the default window. The policy is computed by QuantGridStep() - zero unless Rich is the renderer in use and the setting is on - and is passed explicitly by the Study's map call; no other scene's call passes a step, and Classic never does.
- The mechanism: RenderShadowMap computes the effective camera once per render (2x the light, or its quantised form via QuantizeCameraPos - the same function the sampler measured: cell = floor(E/step + 0.5), position = cell x step) and passes it to both cascade renders, so the wide and tight cascades always share one camera. liveLightPos itself is never modified; the lamp model and all scene lighting keep the true position.
- The distance correction: PCSS converts map depths to light distances by subtracting uShLightDist, which equals the light's length only because the camera sits at exactly 2x the light. Under a quantised camera the offset becomes |E_q| - dot(L, normalize(E_q)), recomputed from the live light on every frame - the lamp keeps moving inside a held cell and the uniform follows it; the value is never stored. With the gate off, the v1.44.1 formula runs unchanged.
- Verification (builder-side, software renderer; archived as quantisation-proof.txt): off-mode parity is exact - a frozen-frame dump of both cascades' matrices, corrections and lightDist is byte-identical to v1.53's, and the rendered Study frame differs by 0 pixels. In a quantised trace at grid 0.10 (sway slowed in the throwaway copy only, so the slow renderer holds cells for several frames), every frame's camera sits on the grid, frames sharing a cell share both matrices exactly, lightDist varies inside held cells, and the value handed to the shader matches an independent CPU evaluation of the corrected formula to 5e-7. Isolation at the coarsest grid: scene 0, Garden, Midnight (Rich) and the Study under Classic each differ by 0 pixels with the gate on. The sampler's angular diagnostic bounds the directional error the quantisation introduces: at most 0.26 degrees at grid 0.10 (0.13 at 0.05, 0.52 at 0.20). Builds clean on Linux and MinGW (posix and win32); no new GL tokens; the diff adds no cache code - the only "cache" tokens in it are the pre-existing cacheable parameter carried through two signatures.
- Owner gate: pull, open Graphics, set Study Shadow Camera Grid to 0.10, and watch the Study's shadows while the lamp sways - stepping at cell boundaries is the thing being judged. Then 0.05 and 0.20. The cache decision waits for that verdict and the external review of this version.

## v1.55 (27 Nov 2026) - the menus settle: the cache becomes plumbing, the grid is removed, and every option explains itself
- The owner's verdicts after the v1.54 motion test and the performance investigation, applied. The Study Shadow Camera Grid failed its motion gate - stepping was very noticeable and bad looking even at the finest grid - so the quantisation is removed entirely: row, setting and code. scenes.cpp differs from v1.53 by exactly one line (the cache gate, below); the Study renders precisely as it did before the experiment. The Study-cache investigation is closed with it: the map-side optimisations all measured out, and the owner's own isolation test found the real story - High's cost is its feature set (the tight cascade, high-detail pieces, extra props and the inlaid board all ride on the one Scene detail setting; measured 51% GPU on High vs 22% on Medium on the Quadro, across all scenes, while shadow-map size barely matters).
- The scene-0 cache graduates: it is no longer a setting. The cache decision no longer consults a toggle; the cache is simply how scene 0 renders, its snapshot/settings/generation checks deciding every hit as before. The settings field, its save/load lines, its Graphics row and the test driver's save/force plumbing are gone; the perf overlay and the Tests screen now always show its counters.
- Tight culling stays, as an ordinary option: the "(test)" label is removed, the default is still Off, behaviour unchanged.
- The timing log leaves the Graphics menu but stays in the game: perftiming still works from settings.txt and the profiler code is untouched, for any future investigation.
- The Tests screen's menu entries (main menu and pause) are removed; the suites, the driver and the screen code remain compiled and intact, dormant until a future feature needs them. Main menu rows 13 -> 12, pause rows 8 -> 7.
- Every Graphics option now explains itself: two lines under the list for the selected row - what it changes on screen and what it costs, carrying the owner's measured numbers where they exist (Scene detail and Renderer carry the 51/22/11 figures; Shadow map admits its small effect). Graphics rows 15 -> 12, spacing back to 34 px.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); no GL tokens in the diff. Study Rich High frozen capture vs v1.53: 0 differing pixels (the quantisation removal is an exact reversion). Scene 0 frozen capture with the cache always on vs v1.54 with the cache switched off: 0 differing pixels. Graphics and main-menu captures read directly: 12 rows each, the selected option's explanation rendering under the list, no Tests entry, version label v1.55.

## v1.56 (27 Nov 2026) - the Graphics explanations grow meters: relative impact, no machine's numbers
- The owner rejected the v1.55 description text on two grounds, both right: it quoted one GPU's percentages (51% vs 22% on his Quadro), which mean nothing on any other machine, and two bare sentences are a poor way to show impact. v1.56 replaces the second line with the presentation he approved from a mock-up: one plain sentence describing the value actually selected, plus Visual impact and Performance cost as five-block meters in the menu's gold.
- The levels are relative and machine-independent, and they are measured, not vibes (full record: experiments/impact/results.md). Visual side, from frozen-frame pixel diffs against Rich High: Renderer changes 80.2% of the picture; Scene detail Low vs High 37.3%, Medium vs High 9.3%; scene shadows off 4.3%; shadow map 512 vs 2048 just 3.1% at the lowest intensity (edges only); piece shadows Projected to Blob/Off 2.8% concentrated at the piece bases; tight culling 0.1% - the noise floor, identical as designed. Cost side: exact pass accounting (High renders four map passes, Medium two, Low one; scene shadows put the whole room in every pass; map size changes texel work, not pass count), the clean within-run profiler splits (Medium's maps are 28% of its frame, Low's 13%), cross-checked against the owner's Quadro readings (quality bundle 51 to 22, map size barely moving, culling's 63% skip invisible in the total). One method was tried and discarded on the record: absolute per-option timings on the builder VM, whose throttled shared CPU swung identical passes between 85 ms and 460 ms across runs - no honest level could rest on that.
- The meters follow the selected value, not just the row: Scene detail shows High 4/5, Medium 3/2, Low 2/1; the Preset row rates the tier it selects, and a Custom preset (the owner's own mix) shows its sentence with no meters, since a mix cannot be rated as one thing. Zero costs carry their qualification beside the meter instead of a bare row of empty blocks: animation and piece shadows Off read "None", the overlay "Negligible", fullscreen "Follows your screen size", cinematic camera "Menus only", tight culling "None - can only help".
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); the diff's only GL tokens are the GL 1.x set the existing RowBar already uses. Captures read directly: Preset High (sentence, Visual 4, Cost 5), Scene detail Medium reached directly (its own sentence, Visual 3, Cost 2, Preset correctly reading Custom), Tight culling On (both meters empty, the "can only help" note beside Cost). Study gameplay capture vs v1.55: identical apart from the harness's own mouse-cursor glyph in one frame (344 px inside the cursor's box, nothing else).

## v1.57 (27 Nov 2026) - the v1.56 review corrections: effective-renderer descriptions, an honest culling note, the meters' legend, and the missing measurement record
- An external review of v1.56 approved the meter design and the selected-value architecture, and found five accuracy defects in the descriptions - every one verified against the source before being acted on, and every one real. (1) The cinematic camera was described as a menu drift; ApplyCinematic in fact moves the GAMEPLAY camera (elevation 39 to 24 degrees, distance 12.8 to 10.2 - a lower, closer, table-level view, toggled in game by V). Its row now says so and rates Visual 3. (2) The Renderer description branched on the requested setting; it now branches on RichActive(), with a third state for "Rich could not start on this machine, so the game is using Classic" - the same honesty the row label already had via RichReady(). (3) Scene detail's High text promised the close-up cascade unconditionally; the cascade (and the raw map twins) are Rich-only, so the detail and preset descriptions and costs now branch on the effective renderer (Classic High: no cascade in the text, Visual 3, Cost 3). (4) Projected piece shadows are "soft at the edges" only under Rich's PCSS; under Classic's stencil path the text now says "sharp edges". (5) Tight culling's "None - can only help" overclaimed: the check itself costs CPU (a modelview fetch and a sphere test per eligible object) and the owner's Quadro runs measured no GPU gain from its 63% skip rate. The row now reads "Skips what the close-up map cannot see - the picture does not change. It trades CPU checks for fewer draws", with the note "No measured GPU gain".
- The meters' calibration is now defined where it belongs: in the code comment (Visual impact = relative influence on the game's appearance, 0-5; Performance cost = estimated relative rendering workload, not a promised frame time or GPU percentage) and in the game itself - the Back row, which has nothing of its own to rate, carries the legend sentence.
- The review's missing artifact is restored: the measurement record the v1.56 entry cited (experiments/impact/results.md) is now part of the repository, at the path the DEVLOG already referenced.
- One builder-side find during verification: the first culling sentence was long enough that its centred start fell off-screen, and an off-screen raster position makes GL draw none of the string - the row rendered with no sentence at all. Caught by measuring the capture's sentence band (147 bright pixels against ~1,000+ for real sentences), not by eyeballing; the sentence was shortened and the re-capture measures 1,468. The trap is pre-existing in the text helper and is now commented at the sentence it bit.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); no GL tokens in the diff. Captures read directly: cinematic On (its sentence, Visual 3, and the menu's own backdrop sitting at the lower, closer camera the sentence describes), Scene detail High under Classic (no cascade promised, Visual 3, Cost 3, Renderer row reading Classic), tight culling On (sentence + "No measured GPU gain"), and the Back row legend. The renderer-fallback sentence is source-verified only - Rich initialises on the builder renderer, so the failure state cannot be captured here. Study gameplay is unchanged (descriptions only).

## v1.58 (27 Nov 2026) - the v1.57 review corrections: tight culling learns to say whether it is doing anything
- The v1.57 review's three remaining points, all verified in source first. (1) The culling row described active skipping unconditionally, but the cull box only arms inside the tight cascade's render (scenes.cpp: the !primary branch), and the tight cascade exists only under Rich + High detail with a tighter-than-wide frustum - so under Classic, Medium or Low the option was switched on and doing nothing while its text claimed otherwise. The row now branches: active (Rich + High) keeps the skipping explanation; otherwise it reads "Only works with Rich + High detail - no effect under the current settings". (2) An active culling now rates Cost 1 instead of 0 - the calibration defines 0 as no added workload, and the per-object modelview fetch and sphere test are workload, whatever the net effect; the "No measured GPU gain" note stays. Inactive rates 0, since the checks never run. (3) The measurement record gains a clearly labelled "Adopted ratings (post-review, v1.57-v1.58)" section documenting every rating the two review rounds changed - the original proposal table is preserved untouched above it, as history rather than silently rewritten.
- With this, the Graphics explanations are settled: design approved, descriptions verified against the implementation, calibration defined in code, in the menu and in the archived record. The performance investigation remains closed (the review concurs: the owner's isolation measurements already established Scene detail as the dominant cost). Next in the agreed order: GGX, the board's mirror-edge treatment - a visual improvement, not a performance promise.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); no GL tokens in the diff. Captures read directly: culling active under Rich High (the skipping sentence, Cost 1, the GPU-gain note) and inactive under Classic ("Only works with Rich + High detail", both meters 0). Study gameplay capture vs v1.57: 0 differing pixels - descriptions and documentation only.

## v1.59 (27 Nov 2026) - the last wording: the culling sentence learns about scene 0
- The v1.58 review's single remaining correction, verified in the configuration table before editing: scene 0's two cascades are the same frustum (wide 13.0, tight 13.0), so the tight cascade never renders there and culling never runs - yet the v1.58 row keyed only on Rich + High and would have described active skipping in the one scene where it cannot happen. Rather than branch the text per scene (the review's own presentation concern), the active sentence now carries the qualification itself, in the review's preferred wording: "In Rich + High scenes with a close-up map, skips objects outside it. It trades CPU checks for fewer draws." Cost 1 and the "No measured GPU gain" note are unchanged; the inactive branch is unchanged.
- With this the Graphics explanations are settled end to end: design, calibration, effective-renderer awareness and the archived measurement record all approved across the v1.56-v1.59 review sequence. Next in the agreed order: GGX, the board's mirror-edge treatment, judged by appearance.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); no GL tokens in the diff. The culling capture reads the new sentence in place (its band measures 1,400 bright pixels - rendered, not vanished), Cost 1 beside the note. Study gameplay capture vs v1.58: 0 differing pixels - one sentence changed.

## v1.60 (27 Nov 2026) - GGX: the board's mirror edges, treated at the model
- The Rich renderer's specular model is replaced wholesale, per the reviewed brief (proposal, two review rounds and a v3 addendum, all before code). Direct lighting: one shared GGX BRDF for both lights - Trowbridge-Reitz distribution (alpha = roughness^2), Schlick-GGX geometry with the direct-light k = (r+1)^2/8, Schlick Fresnel with F0 = mix(0.04, albedo, metal) - replacing Blinn-Phong and its 0.30 dielectric multiplier. Each light's diffuse is scaled by kD = (1 - F)(1 - metal) with that light's own Fresnel: an energy-aware split within the existing lighting model (the ambient term, the 1.25 diffuse calibration and the matte specular gate are deliberately unchanged). All shadow, attenuation and AO plumbing is preserved.
- Environment reflection: split-sum done properly. The loader GGX-prefilters the environment into its mip chain (importance-sampled convolution of the original 1024x512 equirect, in linear light, every level generated from the original; the texel solid angle only selects each sample's source mip in a separate ordinary linear chain - filtered importance sampling). The shader multiplies the prefiltered radiance by the Karis two-factor fit (F0*A + B, verbatim coefficients); the old Schlick multiplier and (1 - rough^2) factor are gone, not stacked. LOD selection is absolute via GL_ARB_shader_texture_lod / texture2DLod under GLSL 1.20 (the desktop extension; the GLES variant is absent on these renderers), with a derivative-compensated bias fallback where the extension is missing. Both synthetic lamp lobes are removed - the direct term answers for the lamp (a controlled comparison with the lobes restored differed by 916 px).
- The convolution costs ~17 s on the builder VM, so it runs once: the game generates textures/env_prefiltered.bmp from its own loader code (STAUNTON_GGXGEN) and every normal start loads that asset in ~15-20 ms, byte-identical; the CPU path remains as the fallback when the asset is missing or mismatched. Environment availability (uEnvOK) now follows the reflection texture alone - the never-sampled irradiance texture no longer vetoes reflections.
- Materials unchanged (frame 0.38/0.35, board top 0.85/0.10, pieces 0.38/0.50): a captured 0.30 variant changed nothing material at the bevel (edge-crop p95/p99 identical), and the baseline already reads as lacquer - no retune was applied; the gloss level remains the owner's call on the Quadro.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); the only new GL token is GL_TEXTURE_MAX_LEVEL (guarded; core since GL 1.2). Captures across all four scenes and three cameras: whole-frame means move -2.5 to -5.5 (the F0 change - expected and modest), near-black shares stable except Midnight (6.6% -> 12.1%, moodier), no clipped highlight pixels anywhere; the board-edge crop's p99 falls (214 -> 205 in the close-up) with the hard bevel streak gone. Classic compares 0 px against v1.59; the env-missing fallback renders coherently; irr-missing now compares 0 px against the full build. The contribution diagnostic used for the direct/env/lobe captures was removed before shipping; its removal is render-exact (the only differing pixels in the parity check are the X11 cursor glyph, twice). The final look verdict is the owner's, on the Quadro.

## v1.61 (27 Nov 2026) - the audit batch: cache recovery, undo plies, flight shadows, compact PGN, search draws, hardened loaders, and a permanent engine test target
- One push carrying the full external code audit (baseline v1.59; every finding re-verified against the v1.60 source before being acted on, and every one real). The batch was the owner's choice over the review's smaller-releases suggestion; CI wiring stays future work.
- OBJ cache recovery (render.cpp): the cache header gains a record-size field (format version 2). A load now validates the file's byte size against header + corners x record before reading anything, loads into a temporary vector, and publishes only on a complete read - a truncated or header-corrupt cache reparses the OBJ instead of leaving a partial model (previously the first N corners of nothing). Saves write a .tmp sibling and rename, with the write checked, so an interrupted save cannot leave a torn cache; the same atomic pattern now covers settings.txt (main.cpp).
- Undo (engine.cpp): the ply count keys on whether the AI has actually replied - two plies only when the AI has moved and the human is to move again. Undoing during the AI's turn (or before its reply) previously removed the human's last move as well as the pending one.
- Captured-piece stencil shadows (render.cpp): one shared flight-pose helper now feeds both the visible captured piece and its shadow caster, so the projected shadow rides the flight for its whole arc (previously only an en-passant capture cast anything, from the capture square). The tray shadow tally keys on the same flight state as the visible trays.
- PGN import (engine.cpp): compact move numbers are stripped (1.e4, 1...e5, 23.Nf3) - previously a compact file parsed as zero moves and silently replaced the live game with the initial position. Malformed input still rolls back whole.
- Search termination and draws (engine.cpp): quiescence is capped at 48 plies; positions repeating on the current search path score as draws (FNV-1a keys, path seeded at the root by both search entry points); insufficient material scores 0 inside search and quiescence, not only at the game level.
- WAV loading (audio.cpp, Windows path): chunk walking is bounds-checked against the real file size, the format is structurally validated (sample rate, channels, block alignment, whole-frame data), non-PCM clips are refused at load, a failed voice unprepare no longer frees a possibly-playing buffer, and a failed music load unwinds everything it opened.
- Zero-height guard: reshape clamps the window to at least 1x1 and the projection guards its aspect division.
- Environment asset fingerprint (rich.cpp): the generated prefilter asset gains a fingerprint row - a magic tag plus the 64-bit FNV-1a hash of the decoded source pixels - and is only trusted when it matches the current env_map.bmp; a stale or old-format asset falls back to the convolution. Building this exposed a defect in the v1.60 asset path, recorded here plainly: the asset writer stored the canvas unswapped while the BMP decoder returns every pixel channel-swapped, so the v1.60 asset has been uploading reflections with red and blue exchanged versus the convolution path - the v1.60 entry's "byte-identical" claim was wrong (it rested on load timing and file bytes, not the uploaded chain). The writer now pre-swaps, the round trip is exact, and the asset was regenerated; the owner's v1.60 look verdict predates his committing the asset, so it was given on the convolution path this restores.
- Rich initialisation (rich.cpp): shader objects are deleted after linking and on every failure path, the failed program is deleted on link failure, and every GL entry point the renderer calls is validated (the two matrix-uniform pointers stay optional - both call sites already guard them).
- A permanent engine test target joins the tree: engine_tests.cpp, a headless suite linking only the engine (41 checks - perft against known node counts, castling legality, en-passant pins, promotions, insufficient material, fifty-move and threefold draws, spaced and compact PGN, malformed-PGN rollback, undo in all three modes, mate and draw recognition inside search). Build commands for Linux and MinGW are in its header; the .cbp is untouched. ROADMAP.md's current-state section is refreshed to v1.61.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32); no new GL tokens. Engine tests 41/41, headless. The in-game suites pass on this build (core 5/5, integration 7/7). Cache drill: a truncated cache and a header claiming ~1e9 corners both reparse and rewrite whole, with the game reaching Rich normally. Asset drills: the old-format asset is rejected and regenerated; the new asset loads in ~6 ms with its fingerprint verified, level 0 matching the convolution's own encoding texel for texel (524,288 of 524,288); one flipped byte in env_map.bmp rejects the asset and falls back to the convolution. Capture parity: Classic Study and Rich Study (convolution) both compare 0 px against v1.60, and Rich asset vs Rich convolution compares 0 px - the two paths are identical for the first time. The frozen mid-flight frame differs from v1.60 in exactly 226 px, a single pawn-shadow patch, proven by construction: disabling only the new flight caster in a scratch build reproduces the identical 226-px diff against the full build. The Windows-only audio paths are source-verified and compile-checked on both MinGW thread models; the five shipped WAVs pass the new parser's rules.

## v1.61.1 (27 Nov 2026) - the review follow-up: quiescence draws, WAV arithmetic, voice ownership, checked replaces
- The external review of v1.61 confirmed the batch and found six remaining edge cases; every one was re-verified in the v1.61 source before being acted on, and every one was real. This entry is the whole follow-up - nothing else changed.
- Quiescence (engine.cpp): three connected gaps. The fifty-move rule lived only in Search, whose depth-0 nodes redirect into Quiescence - a drawn position at the frontier was searched as live. Stalemate returned the static evaluation instead of 0. And the 48-ply cap returned the static evaluation before terminal positions were tested, so a mate or stalemate sitting exactly at the cap scored as neither. Quiescence now checks the half-move clock, generates moves and settles mate/stalemate first, and applies the cap only to non-terminal positions. Five new engine tests cover it (46 in total): the fifty-move draw, a control showing the same capture is found at half=99, stalemate, and stalemate and mate beyond the cap.
- WAV chunk walk (audio.cpp): the bounds arithmetic ran through long, which is 32-bit on Windows - a chunk declaring more than INT_MAX wrapped negative, read as fitting, and the data branch would have copied far past the file buffer. The walk now runs in unsigned 64-bit end to end; the declared size is never narrowed before it is validated.
- WAV voice ownership (audio.cpp): a voice whose prepare succeeded but whose write failed was left prepared-but-never-started, and the reuse path keyed its unprepare on started - so the still-prepared header's buffer was freed under the device. Voices now track prepared separately, the reuse path unprepares any prepared header before freeing, and a failed write leaves the voice prepared for exactly that path. The music failure unwind applies the same rule: the buffer is released only when unprepare proves the device has let go; if it refuses, handle and buffer are deliberately left in place and the loader refuses to stack a second open.
- Checked replaces (main.cpp, render.cpp, Staunton.h): settings saving short-circuited its fclose behind the fprintf result, leaking the handle on the write-error path; the file now closes unconditionally. Both settings and cache publishing used remove-then-rename, unchecked - a crash or failure in between lost the old file. A shared FileReplace (MoveFileEx with REPLACE_EXISTING on Windows, rename on POSIX) now publishes both, checked, keeping the old file until the new one is in place.
- Two small gaps: the OBJ cache load gains a corner-count sanity cap (4,000,000 - the largest shipped model is ~176k) before its resize, so a length-matched but absurd cache cannot force a huge allocation; and RichCompile now deletes the failed shader object it used to discard by returning 0. One builder find folded in: Staunton.h still declared the pre-v1.61 Search/Quiescence signatures (without ply) - no TU called them that way, but the declarations now match the definitions.
- Verification (builder-side, software renderer): builds clean on Linux and MinGW (posix and win32). Engine tests 46/46. The WAV parser was drilled standalone under AddressSanitizer + UBSan (the parser extracted verbatim; it is Windows-compiled in the game, so this is the closest runnable evidence): the five shipped files parse with their exact data lengths; a data chunk declaring 0xFFFFFFF0 in a 100-byte file clamps to the real bytes with no out-of-bounds access; an unknown chunk declaring 0xFFFFFFFF stops the walk deterministically. Capture parity: Rich and Classic Study both 0 px against v1.61. A deleted cache reappears whole through the new replace path, no temp leftovers. The Windows device-ownership paths remain source-verified and compile-checked, not run - the standing caveat.

## v1.61.2 (27 Nov 2026) - mate precedes the fifty-move draw in quiescence
- The v1.61.1 review found one ordering flaw in the quiescence restructure: the fifty-move check ran before terminal detection, so a position checkmated on the 100th half-move scored 0 (draw) in Quiescence while Search and EvaluateEnd scored the same position mate. Chess law and the engine's own convention agree: mate prevails. Terminal detection (mate/stalemate) now leads, the fifty-move check follows it, and the ply cap still applies only to non-terminal positions. One regression test added (mate at half=100 scores -100000); the v1.61.1 fifty-move test on a non-terminal position still passes, so the draw case is intact. Engine suite: 47/47; builds clean on Linux and both MinGW models. With this, the reviewer considers the original audit follow-up complete.

## v1.62 (27 Nov 2026) - Visual additions Stage 1: diffuse IBL
- The Rich shader now lights diffuse surfaces from the environment itself: a 128x64 irradiance convolution of the same source, sampled by the geometric world normal (the same wN the reflection lookup uses), as albedo x irradiance x AO x kD x gain, with kD = (1 - Fview)(1 - metal) - the direct lights' energy split, per the design review. Stored as E/pi (cosine-weighted average), so no pi factor appears anywhere. Matte surfaces receive it in full; the specular chain's 1.6 calibration does not apply to it.
- One asset, one provenance: the irradiance ships inside env_prefiltered.bmp (container v2: GGX levels + irradiance strip + a metadata row carrying the source fingerprint, container/GGX-algorithm/irradiance-algorithm versions, irradiance dimensions and storage convention). Any algorithm change invalidates old assets like a source change. The separate env_irr.bmp load is gone. Asset publishing is now temp-file + checked writes + FileReplace, like settings and caches.
- The scene ambient share is reduced (uAmb 1.15 -> 0.60) and the IBL gain is a per-scene table calibrated by probe on the frozen four-scene means (the scenes sample the one environment too differently for a global gain): final means vs v1.61.2 {+1.07, +0.06, +0.04, +0.82}; the Study stays below its Classic mean; Classic is pixel-identical.
- Drills: a solid-colour environment yields that exact colour in all 8,192 irradiance texels; the v1 asset is rejected and the convolution fallback runs (~18 s); the v2 asset loads in 16 ms; the GGX levels are byte-identical to the v1 asset's. Engine suite 47/47; builds clean on Linux and both MinGW models.
- Builder incident, owned: the synthetic drill briefly overwrote staging's env_map.bmp through a symlink in the scratch run dir. The original was recovered from the repo and verified byte-identical by its FNV-1a fingerprint against the v1 asset's stored hash before any further work.

## v1.62.1 (27 Nov 2026) - Stage 1 review follow-ups
- The diffuse term now has its own availability flag (uIblOK, from richEnvIrrTex): one asset and one loader call, but two independent GPU uploads, and a failed irradiance upload must not leave the shader sampling texture 0 - nor may it veto the specular term, which stays gated on its own texture.
- The calibration comment now states plainly that scene 3's gain (0.15) is a deliberate override of the probe formula's 0.067, chosen so the Garden's IBL stays visible at a measured +0.82 mean cost, subject to the owner's look verdict. Scenes 1 and 2 use the formula exactly. No value changed; the Study capture is pixel-identical to v1.62.

## v1.62.2 (28 Nov 2026) - verify the irradiance upload actually landed
- RichUploadTexBytes now checks the uploaded level-0 dimensions and the GL error state after glTexImage2D; a failed allocation deletes the texture name and returns 0, so uIblOK stays off instead of the shader sampling a texture that was never stored. Success path unchanged (Study capture pixel-identical to v1.62).

## v1.63 (28 Nov 2026) - frame-rate cap: 60 / 120 / Unlimited
- The owner's report: frames sit at ~62 idle but jump far higher while the camera moves. Diagnosis: the 16 ms logic timer was never the only redisplay source - mouse motion posts its own redisplay per event, so during a drag the render rate ran as fast as events arrived. DisplayAll now gates drawing on a schedule (a redisplay before the due time is dropped; the due time advances by the cap interval per drawn frame; a stall resyncs instead of bursting). Logic is untouched - OnTimer still ticks at 16 ms, so animation, clocks and camera easing keep their pace at every cap value; the FPS meter now counts drawn frames only.
- New Graphics row "Frame rate" (60 default / 120 / Unlimited), persisted as fpscap. The Graphics page returns to a 31 px row pitch to fit 13 rows above the explanation text (draw and hit-testing agree).
- Verification: the gate arithmetic was exercised on simulated post streams (125/s and 500/s mouse floods cap to exactly 62.5 and 125 draws/s; the 62/s timer stream passes unstarved; no catch-up burst after a 1.5 s stall); the game runs normally at all three caps; the Graphics page renders with the new row and the loaded value. The burst itself is a Windows input-rate phenomenon - the Linux VM's event loop paces posts at the timer rate, so it is proven by the stream simulation plus the single-display-callback path, not reproduced live here.

## v1.63.1 — True 60/120 intervals + honest 120 wording (review fix)

ChatGPT's v1.63 review passed the architecture and the Quadro test
but caught the numbers: the gate's whole-millisecond intervals
(16 ms, 8 ms) cap at 62.5/125, not the advertised 60/120 - and the
builder's own gate test had printed exactly that. Both points stand.

- DisplayAll gate: the accumulator is now a double and the intervals
  are the true fractional ones (1000.0/60, 1000.0/120 ms). Frame gaps
  alternate between the adjacent whole milliseconds (16/17, 8/9) and
  average exactly on target. Architecture unchanged: same central
  gate, same stall resync (no catch-up bursts), solo bypass, logic
  timer untouched, meter counts drawn frames.
- Focused re-test of the verbatim new gate logic on simulated
  streams: cap 60 turns 500/s and 125/s post streams into exactly
  60.00 draws/s, and - new with the fractional interval - also caps
  the 62/s timer stream to exactly 60.00/s over a 60 s run (v1.63
  passed it through at 62.1). Cap 120 turns 500/s into exactly
  120.00/s and passes the 62/s stream whole. Unlimited unchanged.
  Min draw gap at cap 60 is 16 ms, so no two draws land closer than
  the old quantum.
- Graphics text for 120 corrected per the same review: camera easing
  runs inside OnTimer at 16 ms at every cap value, so 120 adds draws
  during fast input, not camera updates. The text now says so
  instead of promising smoother camera motion.
- Builds clean (main/ui/rich). One honest note: the idle rate on a
  60 Hz vsync display will still READ about 60 either way - the
  visible change is the true ceiling during input bursts and the
  exact long-run average, not a different idle number.

## v1.63.2 — Wording precision (v1.63.1 review follow-up)

ChatGPT passed the v1.63.1 implementation (fractional accumulator,
drift, resync, mode switching) and asked for two wording corrections
plus one recorded limitation. Text only - no behaviour change.

- The 120 description said the camera "still updates 60 times a
  second"; the logic timer's nominal rate is 62.5/s (16 ms) and real
  callback timing varies. It now reads "...camera easing still
  updates on the 16 ms logic timer" - it names the mechanism instead
  of promising a rate.
- The gate comment claimed gaps "alternate between 16/17, 8/9 ms";
  that is the ideal pattern, not the universal one (the 62/s stream
  showed 16.1-32.2 ms gaps). The comment now says the deadlines
  average to 16.67/8.33 ms, gaps approximate 16/17 or 8/9 with
  frequent redisplays, and delayed or missed posts can run longer.
- Recorded, NOT fixed (per the review's own scoping): GLUT's elapsed
  time is a signed-int millisecond count that runs out at ~24.85
  days of continuous uptime; past that, toolkit behaviour is not
  guaranteed and the gate's deadline comparison could suppress
  rendering until the counter catches up. The limitation predates
  the cap (v1.63 had the same comparison in integers; the double
  accumulator neither caused nor cures it). It belongs to a future
  long-uptime hardening pass, not this correction.

## v1.64 — Visuals Stage 2+3: HDR post pipeline + FXAA

The Rich renderer gains an optional post chain (Graphics: "Post
processing", default on, persisted as post=). The world renders into
an RGBA16F target with packed depth+stencil; the world shader's
uPost mode outputs linear colour with no tone mapping; a composite
pass adds quarter-res bloom (two H/V blur rounds), applies the
world's own ACES at the same 1.30 exposure, gamma 1/2.2 and a 0.30
vignette into an LDR intermediate; FXAA (console/Lottes) runs as the
separate final pass over that intermediate. Post off - or any
initialisation failure at a given size, latched - is the v1.61.1
in-shader path, pixel-identical (verified 0 differing pixels on all
four Rich scenes against v1.63.2, Classic untouched). Step 1 of the
stage made the shadow passes save/restore the incoming framebuffer
binding instead of assuming 0. (Its token was briefly defined as
0x8D41 - GL_RENDERBUFFER - before step 2 caught it; the correct
0x8CA6 is drill-proven. The step-1 proof could not see it: every
incoming binding was 0 either way.)

Two findings shaped the final build:

- 36 NaN texels live in the HDR buffer at the board centre in scenes
  0/2/3 - pre-existing (the direct path renders them as dark specks),
  but the bloom blur smeared them into a black block. The bright pass
  and the composite now sanitise non-finite samples (NaN -> black,
  Inf clamped), so the chain can neither contain nor spread them.
  The producing computation is unidentified and recorded as a
  separate finding in the stage report.
- The planned bloom threshold (1.0-1.8) extracted nothing: measured
  linear peaks are 1.000 (scene 0's background plateau), 0.607
  (Study lamp), 0.973 (Garden), 0.595 (Midnight). The knee is a
  per-scene table in the atten/IBL pattern; scene 0's knee starts at
  its plateau so the white void stays clean. Bloom amount 0.55
  unchanged; Study A/B measures 41,631 px differing, max delta 35.

## v1.64.1 — Review follow-up (v1.64 stage review)

Four corrections, no behaviour redesign:

- Windows build fix: GL_FRAMEBUFFER_COMPLETE was used in rich.cpp
  but only defined in scenes.cpp; the builder's Linux headers define
  it globally, which masked the omission - the owner's MinGW build
  failed on it. It is now #ifndef-defined in rich.cpp with the rest
  of the post token block (0x8CD5, same value as scenes.cpp).
- The composite's vignette used smoothstep(1.0, 0.35, d) - reversed
  edges are undefined in GLSL 1.20. It is now the algebraically
  identical 1.0 - smoothstep(0.35, 1.0, d), defined on every driver.
  Captures: scene 0 pixel-identical to v1.64; the Study differs in
  2 pixels by 1 unit in one channel (float rounding between the two
  forms), nothing visible.
- PostComposite no longer pushes GL_COLOR_BUFFER_BIT: the push runs
  with the HDR FBO bound and the pop after binding the default
  framebuffer, and that group carries GL_DRAW_BUFFER - restoring
  the FBO's GL_COLOR_ATTACHMENT0 selection onto the default
  framebuffer is the cross-FBO hazard the review flagged. The
  function modifies no state in that group. State drill (temporary,
  removed): GL_DRAW_BUFFER 0x8CE0 (attachment) before, 0x0405
  (GL_BACK) after, glGetError 0.
- The bloom-knee comment claimed full extraction at each scene's
  peak; it now records the measured truth: extraction at peak is
  S0 0%, Study 40%, Garden 28%, Midnight 83%, with 0.00% / 4.14% /
  3.44% / 2.12% of pixels above the lower knee. Partial extraction
  is the restraint; the values are unchanged, pending the owner's
  Quadro verdict.

Tracked separately, before v2.0 (the review's candidate): the world
shader's view vector wV = normalize(-vWorldPos) treats the origin
as the camera - at the board centre that normalises a near-zero
vector, a strong candidate for the 36 pre-existing NaN texels. The
post chain's sanitisation contains it meanwhile.

## v1.64.2 — the 36 NaN texels fixed (SpecGGX dot clamp)

Root cause (bisect-proven against the HDR dump, 17 gated runs): in SpecGGX the
dot products were clamped only from below; near the highlight centre fp32
rounding pushes dot(V, H) past 1.0, making pow(1.0 - vdh, 5.0) a negative-base
pow — undefined in GLSL, NaN on the builder's driver. The NaN Fresnel poisoned
specular directly and diffuse via kD, which is why no single term-off cured
it. The wV = normalize(-vWorldPos) hypothesis was tested and is NOT the cause.
Fix: ndv/ndl/ndh/vdh are now clamp(dot, 0.0, 1.0). Verification: HDR dumps
scene 0/2/3 all 0 NaNs (scene 0 was 108 channels / 36 texels); scene-0 capture
diff vs v1.64.1 confined to the old patch + bloom neighbourhood (other diffs
were the screen-grab pointer); compiles x5. Full record:
v1.64.2/NaN_Investigation_Report_v1.64.2.md.

## v1.64.3 — Midnight brazier flicker slowed (owner's word, 28 Nov)

The two braziers' shared flicker ran at sin(bt*11.0)*sin(bt*5.3) — a ~0.6 s
dominant beat that read as a distracting strobe through the bloom. Rates
slowed ~3x to 3.7 / 1.9 (scenes.cpp, the v1.35 fire block); the flicker depth
(0.28) and base (0.82) are unchanged, so the fire's character is the same,
just calm. Owner judges the rate on his screen; more or less is one number.

## v1.65 — backlog Item 1: shadow receiver-gate early-out (28 Nov)

The world shader now evaluates the receiver gate FIRST and runs the shadow
block only where shGate > 0.0; where the gate is zero the final mix discarded
shf anyway, so the skipped samples were pure waste on near-vertical surfaces.
Item 1 only — nothing else from the backlog, and nothing that re-opens a
settled fix (the owner's v1.54 boundary). Parity vs v1.64.3 on the builder's
harness: HDR world dumps BIT-EQUAL on all four scenes; captures 0 px post-on
and 0 px post-off on all four; compiles x5. Performance is UNPROVEN until
the owner's Quadro measurement — if it shows no gain, the branch comes back
out. Report: v1.65/Stage_Report_v1.65.md.

## v1.66 — deterministic benchmark mode (28 Nov)

A measurement tool only — no rendering change. A one-shot bench=1 in
settings.txt (settings.txt-only, like perftiming) is latched at startup,
consumed back to 0 through the ordinary SaveSettings, and the clear is
verified by re-reading the file before the run starts; if it cannot be
verified the benchmark aborts and the game starts normally. A benchmark
launch selects its own callbacks in InitGraphics: continuous-redraw
idle, input locked, and NO 16 ms game timer (the chain never starts, so
KickTimer stays inert and no logic, clock, AI or camera-easing tick
runs). The run visits scenes 0..3 in order from the standard initial
position, the standard camera locked (theta 0, phi 39, dist 12.8,
current and target equal), the software frame cap bypassed (the saved
cap is recorded as configured), VSync requested off on Windows via
WGL_EXT_swap_control with the reported interval recorded, and the
scene-visual animation clock frozen at phase 0 through the new
SceneAnimSeconds() (the Study lamp, Midnight moon and braziers, tree
sway, motes — six call sites; the game timer, clocks and AI keep the
raw elapsed clock). Per scene: 5 s warmup (not sampled), one glFinish,
then 30 s of frame times stamped at DisplayAll entry with
QueryPerformanceCounter (clock_gettime off Windows), each delta a full
frame, swap included. Samples sit in a preallocated buffer — no
per-frame allocation or file I/O. The per-pass profiler is forced off
for the run (runtime only; the saved value is preserved and recorded).
At the end, one block of rows is appended to benchlog.csv (run id,
timestamp, GL vendor/renderer/version, framebuffer size, refresh rate,
MSAA samples, VSync requested/reported/status, the full settings
snapshot with configured-vs-effective where the run overrides, camera,
and per scene: frames, avg ms, avg FPS from totals, p95, p99, frames
over 33.3/50 ms, plus a validity flag — a hidden/minimised window or a
mid-run resolution change marks the run invalid) and the process
exits. With bench=0 nothing changes: parity vs v1.65 on the builder's
harness is 0 px on Rich scenes 0–3 (post on) and Classic scenes 0–1;
all translation units compile under MinGW. Builder's end-to-end run
(llvmpipe, Classic, quality 1): 452/266/293/310 frames per scene, CSV
written, one-shot consumption and profiler suppression verified, a
second launch started the normal game. The first real numbers come
from the owner's Quadro: v1.66 is the deterministic baseline for the
backlog, and Item 1's keep/revert is decided by an A/B — this build
vs the same build with rich.cpp swapped to the byte-verified
pre-gate blob (v1.64.3, d80d3fe9) — three runs each, alternating,
medians compared. Report: v1.66/Stage_Report_v1.66.md.

## v1.66.1 — benchmark review fixes + the owner's build error (28 Nov 2026)

The owner's first Windows build of v1.66 failed: 'GL_SAMPLES' was not
declared in main.cpp (BenchSetup) — an OpenGL 1.3 token the builder's
MinGW headers define but the owner's Code::Blocks MinGW headers do
not. Fixed by the standing guard rule: main.cpp now defines GL_SAMPLES
(0x80A9, the specification value) under #ifndef, in the file that uses
it. It was the only post-GL_TEXTURE4-era token in the v1.66 additions
(full audit: GL_VENDOR/GL_RENDERER/GL_VERSION are GL 1.0).

The same release resolves the four points from ChatGPT's v1.66 stage
review; no rendering or benchmark-architecture change:

- Build identification: a new persisted setting, benchlabel
  (settings.txt), written into every benchlog.csv row as build_label
  (CSV schema 2). Empty = the version string. The Item 1 A/B now runs
  as benchlabel=v1.66.1-gate vs benchlabel=v1.66.1-pre-gate.
- Focus loss: a Windows guard joins the hidden-window and resolution
  checks — if the game window held foreground focus and then loses
  it, the run is marked invalid ("focus lost during the run"). The
  window is found by its title at setup; if the lookup fails the
  guard stays off.
- VSync reporting: the CSV now splits vsync_extension_present,
  vsync_set_success, vsync_interval_requested and
  vsync_interval_reported; the status for a reported interval of 0
  reads api_reports_zero (the status claims only what the API proves;
  a driver control-panel override is invisible to it — the recorded
  refresh rate vs the measured FPS is the cross-check). A run whose
  interval could not be set to 0 on Windows is now marked invalid.
- Settings snapshot: perf overlay is forced off for the run like
  perftiming (perf_configured / perf_effective recorded), and panel,
  theme and fullscreen_configured join the row.
- Documented per the review: percentiles use the nearest-rank
  convention (rank = ceil(p x n)); frame times are inter-frame
  intervals (rendering + swap + event-loop), not pure GPU time;
  SceneAnimSeconds() is now inline in Staunton.h so the normal path
  carries no cross-unit call.

Verified by the builder: Linux build clean; MinGW cross-compile of
all eight translation units clean; benchmark end-to-end run writes
schema-2 rows with the label round-tripped through settings.txt, the
one-shot consumed (bench back to 0, every player value preserved),
perf and perftiming recorded effective 0; normal-mode parity vs the
v1.65 sources is 0 differing pixels on Rich scenes 0-3 and Classic
scenes 0-1 (frozen-clock harness). Windows-only paths (the swap
control and the focus guard) are compile-verified only — first real
exercise is the owner's build and first run. Report:
v1.66.1/Stage_Report_v1.66.1.md.

## v1.66.2 — benchmark review round 2: CSV migration + fail-closed focus (28 Nov 2026)

Two blocking points from ChatGPT's report-level review of v1.66.1,
plus a terminology correction. Benchmark-only; no rendering change
(the whole delta vs v1.66.1 is six hunks inside main.cpp's benchmark
block and its comments - Staunton.h identical).

- CSV schema migration: BenchFinishRun now compares the existing
  benchlog.csv's first line against the schema-2 header constant
  (the header lives in one constant so the check and the writer
  cannot drift). A mismatch - e.g. a schema-1 file from v1.66 - is
  rotated aside untouched (benchlog.pre-schema2.csv, then -2, -3...)
  and a fresh schema-2 file is started; if rotation itself fails,
  the run is written to benchlog.schema2.csv instead. Schema-2 rows
  are never appended under a foreign header. Verified end-to-end:
  a real schema-1 log from the v1.66 builder run was rotated
  byte-identical and the new file carries the schema-2 header.
  The same run verified build_label escaping: a label containing a
  comma and quotes (v1.66.2, "smoke") round-trips through the CSV
  exactly, via the existing BenchCsvQ quoting.
- Focus guard fails closed (Windows): if the game window cannot be
  located at setup, the run is invalid ("focus guard unavailable");
  if the window never held foreground focus by the end of warmup,
  the run is invalid ("game window never held foreground focus").
  A valid=1 now means the focus check was available and passed.
- Correction: GL_SAMPLES is an OpenGL 1.3 token (multisampling),
  not GL 3.0-era as the v1.66.1 entry and code comment said; both
  wordings are fixed. The guard and the value (0x80A9) were already
  right.

Verified by the builder: Linux build clean; MinGW cross-compile of
all eight translation units clean; the migration run above (4 rows,
valid, one-shot consumed). Capture parity was not re-run: the delta
touches no normal-path code (diff-audited), per the focused-tests
rule. Windows-only paths remain compile-verified only. Report:
v1.66.2/Stage_Report_v1.66.2.md.

## v1.66.3 — CSV fallback gets the same header validation (28 Nov 2026)

One edge case from ChatGPT's v1.66.2 review. In v1.66.2 the fallback
destination (benchlog.schema2.csv, used when rotating a foreign-
header benchlog.csv fails) was chosen by file size alone - the same
flaw the migration safeguard fixed for benchlog.csv itself, one
level down: a fallback file already existing under a foreign header
would have received schema-2 rows beneath it.

Fix: one state check, BenchCsvState(path), for every destination -
0 = exists with this schema's header (append, no header), 1 =
absent or empty (write the header), 2 = foreign header (never
touch). When rotation fails, the fallback candidates
(benchlog.schema2.csv, then -2, -3...) are walked with that check;
foreign ones are preserved and skipped, the first clean candidate
wins, and if none is clean the run reports its results to the
console only rather than corrupt a file.

Verified by the builder, with focused tests matched to the size of
the change: Linux build clean; MinGW cross-compile of all eight
translation units clean. Rotation-failure test - all 99 rotation
names blocked with directories, benchlog.csv seeded with the real
schema-1 log, benchlog.schema2.csv seeded with a foreign header:
the run preserved both files byte-identical and wrote to a fresh
benchlog.schema2-2.csv (schema-2 header, 4 rows). Append test -
same directory, benchmark durations shrunk in a scratch build only
(0.5 s warmup / 1 s measurement): the run appended 4 more rows to
benchlog.schema2-2.csv under its existing header (8 rows, 1 header
line, 2 run ids). The delta vs v1.66.2 is five hunks inside
main.cpp's benchmark block (diff-audited; nothing else changed).
Report: v1.66.3/Stage_Report_v1.66.3.md.

## v1.66.4 — fullscreen benchmark runs invalidated by the size latch (28 Nov 2026)

The owner's first Quadro benchmark run (v1.66.3, fullscreen) came
back valid=0 on every row: "resolution changed mid-run", with the
framebuffer recorded as 700x700 despite fullscreen being on. Root
cause: BenchReshape latched the FIRST reshape event as the run's
size - the window's 700x700 creation size - and the fullscreen
switch landing a moment later then counted as a mid-run change.
All builder tests were windowed, so this never showed here. (The
run otherwise proved the machinery on real hardware: Quadro T1000,
Rich/High, vsync api_reports_zero with 341/111/140/143 FPS against
a 60 Hz display - genuinely uncapped. Its frame times are NOT a
baseline: the run is invalid and its recorded size is wrong.)

Fix: the resolution guard now arms when the first measurement
begins. Until then, reshape events simply re-latch the size (the
window settling into fullscreen is startup, not a mid-run change);
the arming also snapshots the settled size via glutGet. Once armed,
any size change invalidates exactly as before, for every scene.

Verified by the builder with focused tests: the bug was first
reproduced with the v1.66.3 code (fullscreen run under Xvfb:
700x700 recorded, valid=0, same reason). With the fix, the same
fullscreen run is valid=1 and records the real settled size
(1024x1024, the Xvfb screen), and a windowed run still records
700x700, valid=1. Linux build clean; MinGW cross-compile of the
changed translation unit clean. Report:
v1.66.4/Stage_Report_v1.66.4.md.

## v1.66.5 — CSV header check defeated by Windows CRLF (28 Nov 2026)

The owner's first VALID baseline run also surfaced this: his
v1.66.3 log was rotated to benchlog.pre-schema2.csv when v1.66.4
started, even though both files carry the schema-2 header. The CSV
is written in text mode, which translates the header constant's
trailing "\n" to "\r\n" on Windows; BenchCsvState compared the
returned line with strcmp, so on Windows the game's own header
never matched and every run would rotate the previous log aside
instead of appending. Linux writes LF only, so the builder's tests
never saw it. No data was lost - rotation preserved the file
intact - but baseline and A/B runs would scatter across files.

Fix: BenchCsvState strips trailing CR/LF from both the returned
line and the constant before comparing. Genuinely foreign headers
still mismatch and are still preserved untouched.

Also from that run, the good news: baseline run 1 of 3 is VALID -
all four rows valid=1, vsync api_reports_zero, framebuffer
1536x864 (the owner's 1080p panel at 125% Windows scaling, the
real settled fullscreen size), avg 2.931 / 8.954 / 7.166 /
6.972 ms - within 0.03 ms of the invalid run's figures, confirming
that run really had been measuring at fullscreen size.

Verified by the builder with focused tests: the bug was reproduced
with the v1.66.4 code (a CRLF-seeded schema-2 log was rotated
instead of appended); with the fix, the same seed appends - 8 rows
grow to 12, one header, no rotation file created, new rows valid.
Linux build clean; MinGW cross-compile of the changed translation
unit clean. Report: v1.66.5/Stage_Report_v1.66.5.md.

## v1.67 — backlog item 2: the raw-depth twins are blitted, not re-rendered (28 Nov 2026)

Sizing first (owner's benchmark, 28 Nov): a probe build with the
raw twins disabled priced them at 2.258 ms in the Study (25.2% of
the frame), 1.672 ms in the Garden (23.3%), 1.562 ms at Midnight
(22.4%), 0.105 ms in scene 0 - far over the build bar. Item 2
therefore went ahead: in RenderShadowMapEx, the twin's full caster
re-render is replaced by a depth glBlitFramebuffer from the
comparison FBO to the twin FBO. The comparison pass has just
stored the final depths (polygon offset already applied at
rasterisation) in a texture of identical format and size, so the
blit reproduces the re-render's contents exactly.

Discipline, per the backlog review's conditions: the blit entry
point is loaded through SMGetProc as an OPTIONAL capability (not
part of the required check); the READ/DRAW framebuffer tokens and
binding queries are #ifndef-guarded in scenes.cpp; both bindings
are saved before and restored after the blit (the v1.64
discipline - shadow passes run inside the HDR world render); the
error queue is drained before the blit and checked after it, and
any error latches the blit off permanently. When the entry point
is absent or latched off, the original re-render runs instead -
including for the frame whose blit just failed. The perf timers
still bracket the segment, so wide-raw/tight-raw now price the
blit (or the fallback) and stay comparable with older logs.

Verified by the builder: Linux build and MinGW cross-compile of
all eight translation units clean. Rich capture parity against
the v1.66.5 reference: 0 differing pixels in all four scenes. A
marker build proved the blit branch is genuinely taken on this
driver stack (wide and tight). The fallback, tested with the
entry point forced null, also reproduces the reference exactly
(0 px, scene 1). Benchmark smoke run: valid rows, version v1.67.
(One test artifact worth recording: disabling the blit by asking
the loader for a misspelled name does NOT test the fallback on
Mesa - glXGetProcAddress returns a no-op stub for unknown names,
so the pointer is non-null and the twins are never written. The
forced-null test is the honest one.) The true performance
recovery is the owner's bench A/B: v1.67 against the v1.66.4/5
baseline - expected to recover most of the probe delta, less the
part that was the probe's cheaper PCSS fallback. Report:
v1.67/Stage_Report_v1.67.md.

## v1.67.1 — review fix: the blit now requires proven capability, not just a pointer (28 Nov 2026)

ChatGPT's review of v1.67 approved the design and the sizing but
blocked acceptance on one point, and it was right: v1.67 treated a
non-null glBlitFramebuffer pointer as proof of support. Per the
GLX spec, glXGetProcAddress may return a non-null dispatch stub
for a function the current context does not support - the stub
does nothing, raises no error, and the error-latch fallback never
fires, so the twins could silently stay unwritten. (The builder's
own misspelled-name experiment during v1.67 testing demonstrated
exactly this stub behaviour on Mesa.) The forced-null fallback
test did not cover the non-null-but-unsupported case.

The fix is narrow - scenes.cpp only, plus the version strings.
A new SMBlitCapable() establishes the context's real support once
at shadow setup: OpenGL version 3.0 or higher (parsed from
GL_VERSION), or the token GL_ARB_framebuffer_object in
GL_EXTENSIONS - the two conditions under which the unsuffixed
entry point is defined. The blit branch now requires pointer AND
error latch AND capability. On Windows, the wglGetProcAddress
failure sentinels (1, 2, 3, -1) are rejected as non-callable at
load. Nothing else changed: no shader, no shadow redesign.

Verified by the builder: Linux build and MinGW cross-compile of
all eight translation units clean. Rich capture parity against
the v1.66.5 reference: byte-identical files in all four scenes
(the blit still runs on this stack - llvmpipe reports OpenGL 4.5,
so the capability check passes). The review's specific test was
run as its own build: real non-null pointer, capability forced
off - the blit branch was never entered (0 markers), the twin
re-render ran (10 markers), and the Study frame came out
byte-identical to the reference. Benchmark smoke run: valid rows,
version v1.67.1. Item 2's performance verdict is still the
owner's: three valid Quadro runs of the corrected build against
the v1.66.4/5 baseline. Report: v1.67.1/Stage_Report_v1.67.1.md.

## v1.68 — graphics-ceiling Stage 0: the post chain gets its own timer (28 Nov 2026)

The graphics-ceiling programme (plan Rev 3, approved by ChatGPT and
the owner) opens with measurement honesty. The per-pass profiler's
PT_POST segment ends before RichEnd(), DrawCoordinates() and
PostComposite(), so the bloom / tone-map / gamma / vignette / FXAA
stretch was in the whole-frame numbers but in no segment. Stage 0
adds PT_COMP as a separate timer bracketing PostComposite() in
OnDisplay (PT_POST is not repurposed). The segment rides the existing
machinery: one enum entry (Staunton.h), one name ("comp") in the
report writer, and the Begin/End pair at the single composite call
site - all no-ops unless perftiming=1. The bench CSV is unchanged
(schema 2; segments live in perftiming.log, as they always have).
No visual change of any kind.

## v1.69 — graphics-ceiling Stage 1: HDR MSAA (28 Nov 2026)

The world now renders into a multisample HDR target and resolves
(colour only, GL_NEAREST, equal dimensions) into the existing post
texture; bloom, the composite and FXAA run unchanged downstream.
The setting is `hdrmsaa` (0/2/4, persisted; Graphics row 13, presets
gain it as a fifth component - Low Off, Medium 2x, High 4x; the
default 4x is provisional for the review build). The multisample
resources are satellites of the post pipeline, never part of it:
their failure frees only themselves and can never take the
single-sample path down. Admission is exact-count only - the spec
lets an allocation return MORE samples than requested, and a 2x
request silently becoming 4x would break the GPU budget's meaning;
every renderbuffer's actual count is queried (two in the packed
depth/stencil layout, three in the separate fallback). The ladder
is 4x -> 2x without a latch; only a 2x failure or a resolve failure
latches MSAA off for the session, and the latches live outside the
resource lifecycle so a resize cannot clear them. GL_MULTISAMPLE is
force-enabled for the world pass whenever the MS target is bound
(at Low quality the quality rule disables it, which would silently
alias the result) and restored after the coordinates draw. A failed
resolve never composites the stale texture: the frame's
presentation is skipped outright (DisplayAll draws no UI and swaps
nothing), and the next frame presents single-sample. The bench CSV
moves to schema 3 (five HDR MSAA / FXAA columns after msaa_samples,
captured at the START of each scene's measurement interval; any
mid-interval effective change invalidates the run). STAUNTON_FXAA=0
is the acceptance matrix's diagnostic kill. Brief:
Stage1_HDR_MSAA_Brief.md Rev 5 (four ChatGPT review rounds).

## v1.69.1 — an FXAA switch in the Graphics page (28 Nov 2026)

The owner's ask, mid-way through the Stage 1 acceptance bench:
comparing MSAA with and without FXAA should not need an environment
variable. FXAA gains a Graphics row (row 14, under HDR MSAA) and a
persisted `fxaa` setting; the composite's pass choice and
PostFxaaActive() read it, so the bench's fxaa_active column stays
truthful either way. STAUNTON_FXAA=0 remains as a diagnostic
override. The page goes to 16 rows at a 25 px pitch (Back lands
where it was). Rendering at the defaults is unchanged - this is a
switch, not a picture change.

## v1.70 — graphics-ceiling Stage 2: mipmaps in linear light + anisotropic filtering (28 Nov 2026)

Every surface texture now uploads with a full mip chain built on the
CPU in floating point (Stage 2 brief Rev 4 + approval addendum;
ChatGPT's final confirmation: "nothing remains"). The averaging is
semantic-aware, because one loader serves three texture kinds:
colour is averaged in linear light (pow-2.2), normals as vectors
(renormalized, flat fallback when opposing normals cancel), ARM/data
raw. Dimensions floor-halve per OpenGL's rule and the filter is
area-weighted, so odd sizes lose nothing. Grain and grass generate
at 512 (the board woods stay 256 - the chain is their fix).
Anisotropic filtering joins the Graphics page: capability-checked
(GL 4.6 core or the ARB/EXT extension), requested vs effective kept
apart (the saved request is never overwritten by a weaker GPU), the
row shows 1 as Off and qualifies clamped/unavailable states, and
changes re-apply live through a registry of the surface textures -
created once, never deleted, binding preserved. Detection is lazy
(first texture-helper call): main creates textures on both sides of
InitRichRenderer, so no single init site sees the whole set.
Diagnostics, inert unless set: STAUNTON_MIP_TEST (the brief's
numeric chain tests) and STAUNTON_ANISO_AUDIT (per-texture
driver-side values, with a no-touch path on unsupported hardware).
Verification addendum (same day): three inert diagnostics
(STAUNTON_MIPS_OFF / STAUNTON_ANISO_FORCE_OFF /
STAUNTON_ANISO_FORCE_MAX4) and a magnification render probe close
the review's remaining tests - magnified render hash identical
with and without the chain, forced-unsupported and forced-clamp
paths exercised, binding preservation asserted directly.

## v1.70.1 — Windows build fix (28 Nov 2026)

v1.70 failed to compile in the owner's Code::Blocks: his Windows
GL headers stop at GL 1.1, so GL_ACTIVE_TEXTURE / glActiveTexture
(the texture-unit save/restore in the anisotropy registry walk)
are undeclared - the builder's newer MinGW headers masked it.
Fix: the registry walk never switches texture units at all; it
works on the caller's active unit and saves/restores only its 2D
binding, which makes unit preservation true by construction. The
audit's preservation assertion now checks the binding (the only
state the walk can move). No behaviour change anywhere else.

## v1.71 — Stage 3: grain-derived roughness + wood detail normal (28 Nov 2026)

The board and frame stop using flat roughness overrides in Rich.
Two generated 512² ARM maps (board base 0.85, frame base 0.38)
carry the game's own grain pattern in the roughness channel,
centred on the flat values they replace; AO stays neutral and
metal zero. The uRough = -1 sentinel switches the shader to the
maps; envAmt is unchanged. A shared generated detail normal
(mean tilt 4.79° at the calibrated strength) serves board +
frame behind the new Graphics row "Board detail" (default On) -
an experiment that can lose. The High-quality board tiles get
real texture coordinates (a conditional TexturedCube; Classic
keeps glutSolidCube), because the GLUT cube emits no UVs and the
maps need them. The board block captures the actual unit-1/2
texture bindings before binding the generated maps and restores
them before the pieces - the shader samples ARM unconditionally,
so the room draw's leftover bindings are part of the state.
One disclosed deviation: the raw grain pattern is texel-scale
hash noise, so the generators smooth the blended field first
(wrap-aware box blur, radius 4, two passes); the comparison
evidence is in the stage report. Diagnostics (inert unless set):
STAUNTON_ROUGH_FLAT (the full v1.70.1 state - byte-identical
captures in all four scenes), STAUNTON_GEOM_ONLY,
STAUNTON_UV_CHECK, STAUNTON_ROUGH_TEST. Brief Rev 5, five review
rounds; report in the builder's v1.71 folder.

## v1.71.1 — owner's verdict fixes (28 Nov 2026)

Two changes from the owner's visual check of v1.71. (1) The detail
normal now serves the board only: on the frame, its repeating UVs
compressed the relief into a chevron moire on the bevel (the
owner's screenshot). The frame keeps the grain roughness, which
read correctly. Verified by capture diff: the frame is the only
thing that changes; tiles and pieces are pixel-identical to
v1.71, and ROUGH_FLAT parity still holds byte-for-byte.
(2) The Graphics page breathes with the window: the row pitch is
responsive (22 px floor at the 700 px window, up to 30 px in a
tall window - 28 px at 864) instead of staying cramped at 22 in
fullscreen, per the owner's ask as the page reached 18 rows.

## v1.72 - Stage 4 experiment: 4096 shadow maps behind a diagnostic override (28 Nov 2026)
The ceiling programme's Stage 4 is an experiment, not a feature:
STAUNTON_MAPSIZE=4096 raises settings.mapsize for the session.
Placement is load-bearing - the override sits AFTER BenchConsume()
in InitGraphics, because BenchConsume's SaveSettings (the bench
one-shot) must serialize the loaded 2048, never the override. The
block never saves; the load clamp (<=2048) heals any 4096 an
interactive settings write persists, next boot. When the override
is active, InitShadowMap prints the ACTUAL allocated texture
widths (queried, not requested), the FBO verdicts and
GL_MAX_VIEWPORT_DIMS. Builder verification: compiles clean on
both toolchains; override-unset captures byte-identical to
v1.71.1 (Rich s0/s1, Classic s0); at 4096 all four maps measure
4096 wide on the harness driver (scene 0: tight/raw2 absent by
design), verdicts as expected, viewport ceiling 16384; the
settings file still reads 2048 after the sessions. The
2048-vs-4096 change is small and confined to shadowed regions
(mean |delta| 0.12-0.31; the Study, the acne-prone scene, changes
least) - whether it earns its cost is the owner's Quadro verdict
(GPU under the 90% cap + his eye), per the brief's design.
Also: a stale comment in render.cpp corrected (InitBoardTextures
-> InitGraphics).
Post-review addition (same version): the SaveSettings protection.
g_fileMapsize is captured at load; while the override is active,
SaveSettings serializes it instead of the live 4096, so no save
path (F11, Graphics changes, anything) can persist the override.
An explicit mapsize choice (row or preset) clears the override
via MapSizeOverrideClear. Regression-tested: file at 1024, boot
under the override, forced post-startup save - file still 1024,
rendering unchanged.

## v1.72.1 - Stage 4 commit-review polish (28 Nov 2026)
Two non-blocking observations from the v1.72 commit review, both
one-liners: (1) the override match is now an exact strcmp against
"4096" (atoi would also have accepted "4096abc"); (2) MapSizeIdx
returns 3 for 4096, so the Graphics page reads Preset: Custom
during an override session instead of High (the map-size row
always showed the true 4096). No rendering change.

## v1.73 - 4096 becomes a Graphics-row value (28 Nov 2026)
The owner's ask: a live toggle beats relaunching with an env var
when comparing shadow sizes. The Shadow map row now cycles
512 / 1024 / 2048 / 4096 (PRESET_MAPSIZE extended to four; the
cycle is mod 4), the load clamp admits 4096, and the row's
description gains its line ("The finest shadow edges - four
times the shadow memory of 2048", Visual 3 / Cost 3). Presets
are unchanged - they still cap at 2048; 4096 reads as Custom,
and its place in the tier ladder waits for the Very High work.
The STAUNTON_MAPSIZE override and its SaveSettings protection
are untouched: an explicit row choice still clears the override
and becomes the file value. This is the toggle for the owner's
Stage 4 acceptance comparison, not a default change - 2048
remains the default and the High preset's value.

## v1.74 - the Low preset keeps shadow mapping (28 Nov 2026)

The owner's report: at Low on Rich, the board and the scenes look
bright and shining. The audit (Stage 5 brief, section 0) found the
cause is not the quality tier - Rich's materials, env asset and
exposure are identical at every tier - but the Low preset's bundle:
it dropped Shadows from Map (2) to Blob (1), and in blob mode Rich
receives no shadow map at all (the map path is gated on shadows==2),
so the shader's direct light and environment reflections run
completely unoccluded. Classic has no env term to unocclude, so the
same preset only cost it shadows; on Rich it was a brightness change.

The fix is the one value: PRESET_VALS Low's shadows component
1 -> 2. Low keeps every other economy - quality 0, 512 shadow maps,
scene shadows off, no MSAA, no PCSS or tight cascade (quality 0
already excludes both) - it simply stops removing the occlusion
Rich's lighting model assumes. Blob mode is unchanged and remains
a manual Shadows-row choice. Medium and High are untouched, and
with any non-Low settings active the build is behaviour-identical
to v1.73 (the harness default-boot captures are byte-identical to
the v1.71.1 references). The preset path itself is verified by
code path - ApplyPreset copies the table verbatim and
CurrentPreset matches against it, so the label follows the values
automatically; the owner's in-game Low check is the live test.

## v1.74.1 - the Low preset completed: scene shadows back on (28 Nov 2026)

The Stage 5 brief's review of v1.74 found the fix incomplete and
one wording error in it. Both are corrected here.

Incomplete: v1.74 restored the piece shadow map, but the Low preset
still had scene shadows off - and sceneshadow is an independent
switch: it alone gates the scene maps in the Study, Garden and
Midnight and the Classic scene-shadow pass. With it off, the rooms
had no cast shadows of any kind. Low's sceneshadow component now
goes 0 -> 1, completing the preset as {2, 1, 0, 0, 0}: Map piece
shadows, scene shadows on, Low detail, 512 maps, no MSAA. The tier
still avoids the tight cascade and the PCSS raw twins, which are
quality-gated and quality stays 0.

Wording correction to the v1.74 entry above: it says blob mode left
"direct light and environment reflections" unoccluded. The env
reflection (and the diffuse IBL) are NOT multiplied by the shadow
factor at any tier - they are shadow-map-independent by design.
What blob mode removed was the shadow map's spatial attenuation of
the primary (GL_LIGHT0) diffuse and direct specular terms, which
is what read as bright and shining. (The GL_LIGHT1 terms are not
shadow-factored either, but that light is absent below Medium, so
it plays no part at Low.) The ui.cpp comment is corrected in place
with this build; this entry corrects the log. If excess sheen ever
remains after this fix, the next investigation is material
roughness or env-reflection strength - not shadow attenuation of
the IBL, which does not exist in this shader.

Verification, same shape as v1.74: compiles on both toolchains;
default-boot captures byte-identical to the v1.71.1 references
(the change is inert unless the Low preset is applied); the preset
path is code-verified, and the owner's in-game Low check - look
plus GPU under the 90% cap - is the acceptance test.

## v1.75 - Stage 5 L1a cutover: GGX prefilter at 2048 samples (29 Nov 2026)

The L1a checkpoint closed with a promote-2048 verdict (2048->4096 sat
at the 8-bit floor; 512->2048 is the measured convergence knee), and
the owner approved the promotion. This build executes the frozen
cutover sequence exactly:

- rich.cpp: the specular GGX convolution now runs at 2048
  samples/texel (was 512). Levels 1..7 only; level 0 remains the
  direct source copy. The irradiance builder is untouched (L1b is a
  separate lever, still untested).
- ENV_GGX_ALG_VER 1 -> 2, so every pre-v1.75 env asset fails
  validation on its metadata and can never be silently paired with
  the new code.
- The matching asset was regenerated via STAUNTON_GGXGEN with this
  build (one-time generation: 73.8 s wall to asset on the build VM)
  and ships as textures/env_prefiltered.bmp. Its embedded metadata
  verifies: container 2, GGX alg 2, irradiance alg 1, 128x64, E/pi
  convention, 1024x1085 container. The chain data is byte-identical
  to the L1a investigation's 2048 chain - the whole file differs from
  that asset by exactly one byte, the GGX version field - so what
  ships is precisely what the checkpoint measured and reviewed.
- Ordinary startup cache-hits: six verification boots (Rich x4
  scenes, Classic x2) all loaded the shipped asset, prefilter 2-8 ms
  against the ~67 s a miss costs. Runtime convolution stays a
  generation path, never the startup path. Runtime cost of the
  change is zero by construction: same texture dimensions, same
  memory (~2 MiB chain), same per-frame work - the samples only ever
  existed inside the one-time convolution.

Verification: compiles 16/16 (Linux full build + MinGW, all eight
translation units each). Captures: Rich scenes 0-3 byte-identical to
the L1a 2048-sample captures; Classic scenes 0 and 2 byte-identical
to the v1.71.1 references (Classic never reads the env chain). The
staging asset's checksum was stable across every verification boot.
Acceptance is the owner's visual check after he pulls; if his eye
says no, the revert is the v1.74.1 asset + the version constant.

## v1.76 - Stage 5 L2 cutover: environment source at 2048x1024 + fallback LOD uniform (29 Nov 2026)

The L2 checkpoint closed with a lean-promote verdict from the review
and the owner's visual acceptance (Board/Garden capture pairs: no
difference seen - as with Stage 2, the change is taken for source
fidelity, fallback correctness and ceiling headroom, not for a
visible jump at current roughnesses). L1b had already closed as a
measured non-promotion (irradiance stays 128x64), so this build
completes Stage 5. The cutover:

- textures/env_map.bmp: the environment source is now the 2048x1024
  twin - Poly Haven cayley_interior's native 2k master (CC0;
  publisher-md5-verified download), encoded through the empirically
  recovered transfer of the original 25 Nov conversion (the recovered
  curve reproduces the shipped 1024 file at 96.6% of texels within
  1 LSB; no pure scale+gamma form does - best pure fit leaves a
  1.4 LSB S-curve residual). Provenance correction, recorded
  plainly: the source is a photographic panorama used as
  reflection/irradiance data only; the Stage 5 brief's "stylised"
  description was wrong. Twin gates (brief, frozen): weighted linear
  MAE 0.00211 (limit 0.01), p95 0.00411 (0.03), p99 0.05312 (0.06 -
  the limiting gate), regional max 0.00661 (0.02), wrap seam no worse
  than the original's, key-light direction within 0.33 deg on the
  authoritative solid-angle-weighted mean statistic.
- rich.cpp: the fallback LOD branch's hardcoded vec2(1024.0, 512.0)
  becomes a uEnvSize uniform carrying the loaded source dims
  (location, statics and upload beside uEnvMaxLod; pUniform2f was
  already in the loaded-pointer table). No new GL tokens. At 1024
  the change is byte-identical on both shader paths (ARB-path
  control captures identical to production in all four scenes;
  forced-fallback uniform build identical to forced-fallback
  pristine code). Controlled isolation at 2048 - same build, only
  the uploaded scale varied: the correct scale lands the fallback
  ~3.6x closer to the LOD path than the old hardcoded value.
- The GGX chain grows to 9 levels through the loader's existing
  generic level computation; uEnvMaxLod follows the loaded count.
  The matching asset was regenerated via STAUNTON_GGXGEN with this
  build (one-time generation 266 s on the build VM) and ships as
  textures/env_prefiltered.bmp: 2048x2109 canvas, 12,957,750 bytes,
  md5 5d1f772abbd6c4631741f1161bcd7a37; the game validates it
  (container/GGX/irr metadata + source fingerprint) on every boot.
  Its irradiance strip differs from v1.75's by at most 1 LSB per
  value (the irradiance builder's source-footprint effect, measured
  in the investigation; L1b's closure stands - the strip stays
  128x64). Source and asset are ONE release unit: a mismatched pair
  is rejected and costs the full convolution per boot until paired.
- Costs: env chain GPU ~2 -> ~8 MiB; startup asset load ~5 -> ~78 ms
  (build VM); per-frame work unchanged (no extra fetches or
  instructions; sampled LODs shift by the chain's extra level).

Verification: compiles clean - Linux full build and MinGW (posix),
all translation units. Captures from this final staging tree: Rich
scenes 0 and 2 byte-identical to the L2 investigation's twin-arm
captures (the checkpoint's measured evidence); all verification
boots cache-hit the shipped asset (24-26 ms, 9 levels) and the
asset's checksum was stable across them. The two binary textures
travel out-of-band to the owner (the push tool carries text only),
mirroring v1.75: he places both into D:\Staunton\textures and
commits them from GitHub Desktop. Revert: restore the v1.75
env_map/env_prefiltered pair (the uniform hunks alone are
behaviour-neutral at 1024).

## v1.77 — Benchmark audit matrix · 29 Nov 2026

- Bench tooling only; no gameplay or rendering change. A new
  one-shot settings key, `benchmatrix=1` alongside `bench=1`
  (consumed and verified cleared with the bench flag, same
  mechanism), turns the benchmark into the settings audit's
  measurement run: instead of measuring only the launched
  configuration, the run cycles 11 configurations itself — base,
  noscene, nopieces, stencil, map512, map4096, nodetail, nopost,
  nofxaa, msaa4, culltight — applying each live at a segment
  boundary (every audited field is per-frame-read or rebuilds on
  change, per the audit's part 1 trace), measuring the dressed
  scenes 1-3 under each (5 s warmup + 20 s measurement), then
  running the whole table a second time in reverse order so
  thermal drift lands on both sides of every comparison. One
  launch, ~28 minutes, no settings edits between configurations.
- Rows are stamped from a per-configuration snapshot taken when
  the configuration was applied, under the label
  `auditmx/<name> p<pass>`; the row builder is shared with the
  classic bench, whose output is otherwise unchanged. The
  player's settings are the base every entry starts from; only
  runtime copies change, nothing is saved back.
- Segment durations became variables (the CSV prints them, so a
  shortened run is self-describing); the STAUNTON_BENCH_FAST
  environment diagnostic shortens them for builder verification.
- The CSV version stamp and fallback label, stale at v1.70.1 /
  v1.76, now read v1.77.
- Verification: compiles clean — Linux full build and MinGW
  (posix), main.cpp + Staunton.h the only files touched, no new
  GL calls. A FAST matrix run in the harness completed the full
  cycle and exited on its own: 66 rows under one run id, pass 1
  in table order and pass 2 exactly reversed, every
  configuration's stamped columns matching its definition
  (including effective-state columns: fxaa_active 0 on the nofxaa
  rows), all rows valid, and settings.txt left with bench=0 and
  benchmatrix=0. A classic bench=1 run still writes its four
  scene rows unchanged. Frame counts in the harness are nominal
  (software GL); the measurement itself is the owner's run.

## v1.78 - 2026-11-29 - Audit matrix hardening (checkpoint review fixes)

Bench tooling only; no gameplay or rendering change. The
checkpoint review of v1.77 accepted the 66-segment machinery but
flagged measurement-coverage gaps; this version closes them
before the owner's run.

- **Forced audit baseline.** The matrix base is no longer the
  player's launched settings: BenchConsume forces the audited
  fields to the canonical baseline the comparisons are defined
  against (Projected pieces, scene shadows On, Study map On,
  mapsize 2048, post On, FXAA On, HDR MSAA 0, board detail On,
  culltight Off), and BenchSetup forces quality High for the run
  (runtime only - nothing is ever saved back). An inherited value
  equal to a tested value would otherwise silently duplicate a
  configuration and call it data.
- **Preflight invalidation.** A matrix run with rich=0, with Rich
  failing to activate by the first measurement, or with any
  diagnostic override set (STAUNTON_FXAA, STAUNTON_MAPSIZE,
  STAUNTON_ROUGH_FLAT, STAUNTON_GEOM_ONLY) completes but writes
  every row invalid with the reason recorded.
- **CSV schema 4.** fxaa_requested joins fxaa_active;
  boarddetail joins the configuration columns; five effective
  shadow-resource columns (shadow_wide_ok, shadow_tight_ok,
  shadow_raw_wide_ok, shadow_raw_tight_ok, shadow_pcss_active)
  are snapshotted at measurement-open via the new scenes-side
  ShadowResourceState() accessor, which mirrors the render
  path's own gates - requested and effective state are now both
  on the record. An older benchlog.csv rotates aside untouched
  (benchlog.pre-schema4.csv), as with earlier schema bumps.
- **Two more configurations:** map1024 and msaa2 join the table
  (13 configurations). Segment measurement drops to 18 s so the
  full run stays inside the owner's 30-minute budget
  (13 x 3 scenes x 23 s x 2 passes = ~30 min).
- The methodology (ABBA two-pass instead of the brief's original
  A/B/A + B/A/B triples, per the owner's twice-not-three-times
  constraint) is recorded as working note 7 in
  Settings_Audit_Brief.md; the owner's explicit acceptance of
  the substitution was requested with this version.

Verified: Linux and MinGW builds clean. Harness FAST matrix run
from a deliberately wrong settings file (mapsize 4096, MSAA 4,
shadows/FXAA/post off): 78 rows, the base stamps the forced
baseline exactly, pass 2 reversed, every configuration's
columns correct, shadow-resource columns all reporting the
allocated state. A STAUNTON_FXAA=0 matrix run wrote all 78 rows
invalid with the override named. The classic bench still writes
its 4 rows, now at schema 4. The T1000 numbers themselves
remain the owner's run to produce.

## v1.79 - 2026-11-29 - Tier top-up for the forced High (checkpoint review fix)

Bench tooling only. The checkpoint review of v1.78 found the
one case the forced baseline did not cover: LoadModels() runs
during InitGraphics, before BenchSetup(), and
EnsureTiersForSettings() only loads the high-detail piece
models at quality High - so a run launched from a saved Low or
Medium would have measured with the base model set under rows
stamped High (ActivePieceList falls back when the hi lists are
absent). The owner's own saved quality is High, so his run
would not have hit it; the force exists to make the run
independent of saved state, and now it is.

- BenchSetup's matrix branch calls EnsureTiersForSettings()
  immediately after the quality override - the same on-demand
  top-up the settings UI makes when the player raises quality
  mid-session (ui.cpp).
- STAUNTON_BENCH_FAST matrix runs are now marked invalid with
  the reason recorded: a diagnostic run's rows carry their real
  durations, but they must never be mistaken for audit
  evidence. (The classic bench is unchanged.)

Verified: Linux and MinGW builds clean. A diagnostic build
(printf inside LoadTierHi, diagnostic only - never shipped)
ran the FAST matrix from a saved quality of Low with shadows
Off, a state in which LoadModels loads the base tier only: the
hi tier loaded exactly once, at BenchSetup, before the first
configuration applied. The run wrote 78 rows at schema 4,
quality stamped 2 throughout, all invalid with the FAST
reason - the new marking working as designed.

## v1.80 — 2026-11-29 — the settings audit's two fixes: Low's board grain, and the fpscap above 60

Owner-approved ("fix both") after the audit's manual micro-checks
and the measured Low-sheen diagnosis.

1. THE LOW SHEEN IS THE BOARD GRAIN. Harness diagnosis (Garden,
   Rich, quality 0 vs 1, everything else held equal): Low's whole
   frame +12% luminance, the white-pieces zone +29%, the empty
   centre squares +43%, the grass pixel-identical. A second pair
   with shadows completely OFF showed the identical gap - the
   shadow system (probe heuristic included) is innocent. The
   cause: DrawBoard gated the grain texture to quality >= 1, so
   at Low the tiles rendered at flat white albedo. The grain is
   the board's surface, not a quality economy: the gate is gone
   (grain applies wherever the texture loaded). Verified by
   capture: Low's centre squares 177.9 -> 127.7 (Medium 124.0),
   pieces zone 151.1 -> 121.7 (Medium 117.2); the residual ~3%
   is the tier's legitimate shading differences. Stage 5's Low
   acceptance is now met on the measured evidence; the owner's
   in-game look is the final word.
2. FPSCAP 120 / UNLIMITED NEVER EXCEEDED ~60 (owner report,
   mechanism proven from source): the cap is a throttle-only
   gate in DisplayAll - it can skip draws, never create them -
   and draws were posted only by the 16 ms timer chain (~62/s)
   plus input events, which is why the rate rose only while the
   camera moved. OnIdle now posts redisplays whenever the cap
   is above 60 (solo mode excluded; bench never registers this
   callback): the gate still thins them to exactly 120, and
   Unlimited draws continuously - the same pattern the
   benchmark's idle callback uses. The 60 path is byte-for-byte
   the old behaviour (no idle posts at fpscap 0 - verified with
   a diagnostic counter build; the post path verified firing
   at fpscap 2. The harness renders at ~30 FPS under llvmpipe
   and cannot rate-test above that; the owner's in-game check
   is the rate proof). No GL usage; Linux + MinGW builds clean.

## v1.81 — 2026-11-29 — the preset system end-state: nine-option bundles, Very High, Recommended

Owner direction (modern games' model, researched with him) + his
Recommended addition; plan at Preset_System_Plan_v1.81.md, Rev 3 -
design approved by the external review with its corrections folded
in (aniso capability removed from the guess, ENOENT-only first run,
checked save, IsRecommended helper, ordered GPU matching).

1. PRESETS OWN ALL NINE GRAPHICS OPTIONS (shadows, scene shadows,
   detail, map size, HDR MSAA, post, fxaa, aniso, board detail) -
   PRESET_VALS is [4][9] with one shared field order for apply and
   detect (PresetFields). Detection compares REQUESTED values only.
   The two shadow switches, post and fxaa are ON in every bundle:
   twice measured (v1.74, v1.80), removing them changes the scene's
   grade rather than its quality. The ladder differentiates on
   detail / map size / MSAA / aniso / board detail.
2. VERY HIGH: the fourth tier - High with the 4096 shadow map the
   code had reserved for it since v1.73.
3. RECOMMENDED (the owner's design, his persistence rules): the
   Preset row cycles five states, Recommended last; its label reads
   "Recommended (High)" - the resolved tier in parentheses.
   RecommendTier() guesses from the GL renderer string (ordered,
   specific-first matching; software renderers and basic integrated
   -> Low; high-end discrete -> Very High; the owner's T1000 class
   -> High; unknown -> Medium) plus the GLUT-reported display size
   (>= 8,294,400 px drops one tier; unavailable dimensions skip the
   adjustment). AnisoEffective() is deliberately NOT an input - it
   is derived from the requested setting and cannot describe the
   hardware. FIRST RUN: LoadSettings treats ENOENT (only) as a
   first launch, applies Recommended before LoadModels, and
   persists it through the now-bool SaveSettings (Staunton.h
   declaration updated too; <cerrno> included explicitly). If the
   save fails, nothing is committed and the next launch retries.
   After that one application the game NEVER re-guesses: changing
   any bundled option's value clears autopreset (a no-op row
   interaction does not - GraphicsAdjust compares the bundle
   signature before/after), and the label falls to the tier or
   Custom. Non-bundled rows never clear it.
4. VERSION PASS completed in all three places it lives: the bench
   stamps, the window title (was still v1.70.1) and the menu
   footer (was still v1.60).

Verified: Linux + MinGW builds clean; no new GL beyond glGetString
(GL 1.0). Harness: a no-settings boot writes the full Low bundle +
autopreset=1 + rectier=0 (llvmpipe); a second boot leaves the file
untouched even with a hand-changed value; a v1.80 settings file
boots unchanged; a diagnostic build shows RecommendTier identical
with aniso forced 1 vs 8; a Garden capture renders clean. The menu
cycling itself is the owner's in-game acceptance.

## v1.82 — 2026-11-29 — the Resolution option (plan Rev 5 + Rev 6 addendum, approved for implementation)

The game had no resolution setting at all (700x700 window, native-only
fullscreen). Built exactly to the six-round reviewed plan; the three
approval guardrails and two consistency checks are in.

1. THE SETTING: resw/resh persisted, (0,0) = Native. One row on the
   Graphics page beside Fullscreen (19 rows; pitch floor 20 px).
   Ladder: Native, 1280x720, 1366x768, 1600x900, 1920x1080, 2560x1440,
   3840x2160. Load validates the pair - anything but (0,0) or an exact
   ladder pair resolves to Native for the session. Windowed changes
   resize + save immediately (a failed save reverts both); the applied
   windowed size is capped to the monitor's work area (outer rect),
   the stored value keeps the request, the row says when capped.
2. TWO-PHASE STARTUP: LoadSettings is split - phase 1 parses only
   (GL-independent, line buffer 64 -> 256 for the monitor identity),
   before glutInitWindowSize; phase 2 (CompleteSettingsLoad) performs
   v1.81's first-run Recommended application where the old call sat,
   semantics verbatim. The bench latch is read from phase 1: bench
   starts 700x700, keeps its fullscreen preference, never touches a
   display mode or the saved preference.
3. ROUTE A (Windows): modes are applied with ChangeDisplaySettingsExA
   under freeglut fullscreen. Device resolution is two-level
   (EnumDisplayDevicesA adapter for the API name; its child monitor
   with EDD_GET_DEVICE_INTERFACE_NAME for the persistent physical
   identity). Candidates are dmFields-validated, current-bit-depth
   first, highest explicit refresh (0/1/absent = the default option);
   CDS_TEST before CDS_FULLSCREEN; DM_POSITION is stripped so a mode
   change never moves the monitor. DEVMODEs are retained as full
   buffers (8192 bytes of driver-extra capacity, declared before each
   enumeration; oversize = unusable, fail safe); originals are
   captured with ENUM_CURRENT_SETTINGS, per device, before the
   changing call.
4. THE CONFIRMATION TRANSACTION: an unconfirmed fullscreen mode opens
   a pending transaction - the values live outside settings until
   Enter commits them through one checked save (record + preference);
   Esc, the 15 s timeout (steady_clock), a failed save, or a failed
   runtime verification (client size + winW/winH must agree within a
   2 s deadline) all roll back to the pending-previous mode. The
   countdown starts only after a frame drawing the overlay has been
   SWAPPED; input is modal from the transaction's first moment. The
   confirmation record (monitor identity + w/h/bpp/rate-identity)
   skips the countdown only on an exact match. Native never asks:
   it restores the device's session-original mode, in and out of
   fullscreen, and the record survives it.
5. LIFECYCLE: leaving fullscreen restores the device's original mode
   BEFORE the windowed size is recomputed against the restored work
   area (a failed restore keeps the game fullscreen and says so);
   shutdown restores pending-then-originals on every device via the
   central ShutdownGame (both Quit paths, BenchFinish, the extended
   glutCloseFunc) plus an atexit safeguard registered at the first
   mode application.
6. RECOMMENDED INDEPENDENCE: the display size RecommendTier reads is
   captured once at startup, before any mode application - a chosen
   resolution can never feed back into the guess.

Verified: Linux + MinGW builds clean (all 8 TUs, the Win32 core
included); no new GL. Harness: a saved 1280x720 starts the window at
1280x720 (the engine log's HDR line); an invalid pair (9999x123)
resolves to Native 700x700; a first run through the split loader
writes the v1.81 Low bundle + autopreset exactly as before; a Garden
capture renders clean. Everything display-mode is Windows-only by
construction - the owner's Windows acceptance list in the plan is
the proof for that half, as the plan states.

## v1.82.1 — 2026-11-29 — Recommended description wording (post-push v1.81 implementation review)

One sentence: the Recommended preset description claimed the guess
came "from the renderer it reports" and that changing "any option"
hands control back. Both were wrong - the guess also uses the
display size, and only the nine bundled options clear Recommended.
Now: "Recommended for your hardware and display size. Change any of
the nine quality options and it is yours." (Shorter than the line it
replaces, so it fits the description row.) The same review's other
findings needed no code: preset detection stays exact-match by the
owner's decision, and silent save failures in ordinary settings
changes are a broader settings-system item, parked for the UI
remake era.

## v1.83 — 2026-11-29 — Resolution rework: the fullscreen switch rebuilt

Implements Resolution_Rework_Plan_v1.83.md (Rev 3 + Rev 4 addendum +
final guardrails; four ChatGPT review rounds) after v1.82's
fullscreen switch failed its first Windows test. The ceiling is now
the monitor's preferred physical mode via DisplayConfig (session-
original fallback; never the largest enumerated mode), resolved by
matching the active path's source name to the window monitor - the
same target supplies the persistent identity (monitorDevicePath,
persisted losslessly as UTF-8) and fails closed on clone ambiguity.
The window refit is a three-stage asynchronous state machine
(leave/resize/enter, each completing on observed state).
Verification reads the actual mode back with dmFields validation,
applies the DEFAULT-vs-effective refresh rule, and proves
screen-space coverage on the intended monitor. Confirmed modes
refit and verify too; their preference save waits for verification.
Captures are mandatory; rollback targets are per-operation; a
failed restoration is a persistent recovery state that retries on
the frame tick and never reports itself "reverted". Entry is
tri-state: the state machine owns custom-mode entry exclusively.
REFUSED_CLEAN means no mode change occurred - proven by read-back
where a changing call was attempted. Every failure names its size.
The windowed path is untouched. Windows-only machinery: the
builder's Linux checks cover the builds and the windowed
regression; the mode-switching half is proven only by the owner's
Windows acceptance (plan section 4).

## v1.84 — 2026-11-29 — Engine performance: quiescence, mate scores, hint threading

Implements Engine_Performance_Plan_v1.84.md (external review ->
plan -> three ChatGPT review rounds -> final approval additions).
E1: Quiescence outside check now generates pseudo-moves once and
legality-tests only the tactical candidates (captures, en passant,
all promotions); the full LegalMoves runs only in check. The
v1.61.1/v1.61.2 terminal ordering is preserved and completed -
mate/stalemate detection (with the quiet existence pass for
stalemate) precedes the fifty-move rule, the ply cap AND the
stand-pat cutoff. Decision 2: one mate convention everywhere,
-MATE_SCORE + ply (distance from root) in Search and Quiescence.
E3: ShowHint runs on a dedicated worker thread (the v1.42 pattern):
atomic hint epoch with HintInvalidate() coverage extended to
ShowPly/ExitReview/GameSnapshotRestore, a thread-local tick
context so hint cancellation can never abort an AI search, both
budgets starting after searchMutex (ComputeAIMove's t0 moved),
no synchronous fallback. Measured on the builder's VM (ratios, not
absolutes): fixed-depth searches run 2.4-3.2x faster at node counts
within +/-3.5% and identical scores - the external reviewer's ~5x
did not transfer unchanged and is not claimed. Experiment B (1.5 s
Hard budget, 5 reps x 4 positions): depth 5 completed only on the
quiet positions, not on Kiwipete or the Italian set, so per the
pre-agreed gate Hard STAYS at depth 4; E1's gain lands as depth 4
completing reliably inside the budget. Tests: 59 checks pass (47
pre-existing incl. the updated beyond-cap mate test, 12 new:
stalemate-above-beta pair, mate distance x3, quiet promotion, en
passant, pinned capture, in-check evasions, two hint-contention
tests). In-game acceptance (hint responsiveness, the E3 table) is
the owner's, on Windows.

## v1.84.1 — Resolution hardening · 29 Nov 2026

- Four findings from ChatGPT's source review of the pushed v1.83,
  fixed directly at the owner's instruction. (The review's header
  also reported v1.84 missing from the repository; it had in fact
  been pushed minutes earlier - commit 941f4717, remote SHAs
  verified equal to the local files - and the review's own text
  confirms it inspected v1.83.)
- Refresh rate joins the mode comparisons: ResReadbackMatches now
  requires an explicitly recorded rate to be confirmed by the
  read-back (a DEFAULT rate still accepts any reported rate - the
  same policy verification applies to a fresh candidate), and
  ResSameMode treats two records as different modes when both carry
  concrete but different rates. A restore landing the right size at
  the wrong refresh can no longer read as "the original is back".
- Recovery finishes the refit: when the recovery tick's checked
  restore lands and the window is fullscreen on that device with no
  transaction open, it arms a refit-only FINISH pass at the restored
  size (new ResArmFinish, shared by the rollback, the Native-failure
  and the recovery paths) instead of assuming FreeGLUT followed the
  display mode.
- The atexit safeguard arms earlier: ResRegisterAtexit now runs as
  soon as the session-original capture exists - before CDS_TEST and
  the apply in ResOpenModeTx, and before the restore attempt in
  ResBeginNativeTx - so an uncertain failed apply carries the same
  ultimate restoration protection as a successful one.
- Rollback completion is verified: TK_FINISH no longer completes on
  GLUT_FULL_SCREEN alone. FINISH passes carry the target's bpp,
  refresh policy and monitor identity through the refit into the
  same ResVerifyNow proof as any other transaction (mode read-back,
  client size, screen-space coverage); success settles through
  ResFinishComplete, a failed proof or deadline through
  ResFinishFail with the established FINISH wording.
- All four fixes live in the Windows display paths; the Linux and
  MinGW builds are clean, the harness boot smoke passes, and the
  Garden capture is byte-identical in size to v1.84's - rendering
  untouched. The Windows acceptance (now covering the v1.83 section
  4 list plus a rollback's verified finish) remains the owner's.

## v1.84.2 — Review corrections, both reviews · 29 Nov 2026

- ChatGPT's reviews of v1.84 (four findings) and v1.84.1 (three
  findings) landed together; all seven were verified against the
  source and fixed in one push at the owner's instruction.
- Hint publish gate (v1.84 F1): HintSearchRun published the first
  ordered root move even when the deadline expired during its
  search, unevaluated. A root move now counts only when its search
  completed; with no completed root move there is no hint.
- Deterministic contention tests (v1.84 F2): the v1.84 tests
  assumed their interleavings (back-to-back starts, a fixed sleep).
  The workers now expose observable searching state (AISearching /
  HintSearching, set under searchMutex for exactly the search
  span); the tests poll and ASSERT those states before proceeding,
  and a new positive test proves a hint for an unchanged position
  is delivered and legal.
- Hint after game over (v1.84 F3): HintService now rechecks
  gameOver before publishing - resigning or agreeing a draw ends
  the game without moving a piece, so the epoch cannot catch it.
- Mate-delay selection test (v1.84 F4): the formula tests scored
  positions but never made the engine choose. New test: the
  mate-in-3 net plus a black rook on b8 - 1...Ka7 walks into 2.Qa6
  mate at ply 2, 1...Rc8 delays it to ply 4, and Search must
  return the delayed value. (The first hand-designed position
  failed against the engine - a rook interposition line did not
  mate as analysed - so the shipped position was found and
  verified with the engine itself as the oracle.)
- Recovery refit context (v1.84.1 F1, the priority): the recovery
  tick armed its FINISH pass only when gFsDevice already named the
  device - never true on a FIRST fullscreen entry, where nothing
  committed. ResRecovery now remembers refitOwed itself, set at
  every (fullscreen-context) entry into recovery, and the tick
  arms on that flag; the applied-state value is computed for the
  FINISH pass even when gFsDevice was never assigned.
- FINISH mode failure (v1.84.1 F2): ResFinishFail settled the
  bookkeeping even when verification had failed on the MODE.
  FINISH transactions now preserve their target mode; a mode-side
  failure re-proves it with a checked restore, allows one refit
  retry if it lands, and hands the target to recovery if it
  cannot be proven - the bookkeeping never settles on an
  unverified mode. Geometry-only failures keep the previous
  behaviour, as the review allowed.
- Conservative rate identity (v1.84.1 F3): ResSameMode treated a
  one-sided unknown refresh rate as identical. For restoration
  bookkeeping, unproven now reads as not identical - the cost is
  at most one extra checked restore. The DEFAULT candidate policy
  in ResReadbackMatches is unchanged.
- Benchmark evidence: Benchmarks_v1.84.md (new in the repo)
  preserves the full Experiment A and B tables - re-measured for
  this push against the hash-verified pre-v1.84 engine and the
  current one: 2.5-3.1x fixed-depth speedup, scores identical,
  node deltas within ±3.5%, and Experiment B again failing the
  depth-5 gate, so Hard stays at depth 4.
- Engine tests: 65/65 (59 + deterministic-state asserts, the
  positive hint test, the three selection asserts). Linux and
  MinGW builds clean; harness boot smoke clean; Garden capture
  byte-identical in size to v1.84.1's. Windows acceptance (the
  v1.83 section 4 list, a rollback's verified finish, and the
  in-game hint protocol) remains the owner's.

## v1.84.3 — Deterministic test synchronization · 29 Nov 2026

- ChatGPT's v1.84.2 review accepted all six substantive
  corrections and left one finding: the contention tests observed
  the workers' searching states, but a point-in-time observation
  is not a guarantee - a worker could finish between the
  observation and the test's next action. Fixed at the owner's
  instruction; the resolution work is untouched, exactly as the
  review scoped it.
- A latch-based test hook now lives in engine.cpp (TestHookArm /
  Held / Waiting / Release over a mutex + condition variable),
  inert in the game - nothing outside engine_tests.cpp ever arms
  it, and the hold points return immediately when unarmed, so
  production search behaviour is unchanged. The AI worker can be
  latched inside ComputeAIMove while provably holding
  searchMutex; the hint worker signals when it is about to block
  on the mutex and can be latched inside HintSearchRun just after
  its deadline is set. AIThinkShutdown releases all latches
  before joining, so a test can never hang shutdown.
- The contention tests now run as FORCED sequences. (a) Queued
  hint: AI latched -> hint established waiting -> position
  invalidated while both are pinned -> AI released -> the queued
  hint takes the mutex, sees the stale epoch and exits without
  searching. (b) Active hint: hint latched inside its search ->
  invalidated while pinned -> released -> its first tick aborts.
  The v1.84.2 positive delivery test is kept unchanged.
- Two direct regressions the review asked for. (d) The
  no-completed-root-move case, driven by the DEADLINE itself: the
  test binary's GLUT clock double is now controllable; with the
  hint latched after its deadline is set, the clock is advanced
  far past 600 ms and the latch released - the first root search
  dies on its first tick and the unevaluated first move is not
  published. (e) The game-over guard: a hint worker completes a
  real result for an unchanged position (epoch still matching),
  the game is ended before delivery, and HintService must
  discard it.
- Engine tests: 70/70, run twice for stability. Linux and MinGW
  builds clean; harness boot smoke clean; Garden capture
  byte-identical in size to v1.84.2's. Windows acceptance remains
  the owner's.

## v1.85 — UI remake Phase 0: the font pipeline · 29 Nov 2026

- The total UI remake opens with its foundation, per the
  approved brief (A+B direction, geometric sans, restrained
  red) and ChatGPT's review conditions. New module ui_text.cpp
  owns all font work; the screens never touch a font again.
- Backends, explicitly reported at startup: SDF (Manrope
  Regular + SemiBold baked as signed distance fields at 48 px,
  6 px padding, edge 128, distance scale 21.17, both weights in
  ONE shared 1024x1024 GL_ALPHA atlas, drawn through a small
  GLSL 120 shader with fwidth smoothing and the true edge
  threshold 128/255 - every shader entry point behind a loaded
  pointer, with the wgl sentinel values rejected), BITMAP
  (antialiased atlases at 16/24/48 px, fixed-function quads,
  STAUNTON_UI_TEXT_FORCE_BITMAP=1 selects it for testing), and
  GLUT (the original bitmap behaviour) as the floor. The gate
  is capability, never RichActive: Classic gets the shader path
  whenever the context supports it, and no failure can block
  startup. stb_truetype is vendored at v1.28; the fonts and
  their OFL license live in fonts/.
- Drawing and UITextWidth share one metrics story per backend
  (advances + GPOS-aware kerning extracted at bake time; the
  TTF buffers are freed once the tables exist). Sizes are
  specified at the 700 px reference height and scale with the
  window, so 720p and fullscreen hold the design's proportions.
- Scope held exactly: DrawMenu alone converts - title,
  subtitle, rows, status and version lines - at UNCHANGED
  positions and colours, so the proof isolates the renderer.
  The menu's setting rows get a menu-only renderer and the
  menu mouse branch computes its arrow centres on the new
  metrics; the shared DrawSettingRow/SettingArrowCentres still
  serve Settings and Graphics untouched. UITextShutdown is
  wired into ShutdownGame (idempotent, context alive).
  Staunton.cbp lists the new file.

- Pre-push correction pass (ChatGPT's Phase 0 review, same
  evening): (1) glActiveTexture is now a module-private,
  sentinel-checked pointer - the shared Rich pointer is never
  touched, since Rich's loader does not reject the wgl sentinel
  values and non-null there never proved callable. (2) The SDF
  draw saves unit 0's texture binding AFTER switching to unit
  0; the first version saved it before and would have restored
  the wrong unit's binding into unit 0 (latent at the current
  seam, wrong in principle). (3) Kerning extraction rebuilt on
  stbtt_GetCodepointKernAdvance over all 95x95 pairs: the
  legacy-table query the first version used exposes no GPOS
  pairs and reported none, where 763 nonzero pairs per weight
  actually exist (AV -2.46 px, To -2.81 px at the reference).
  Startup now reports the pair counts. No font change.

## v1.85.1 - Phase 0 source-review fixes (29 Nov)

- UTF-8 iteration unified: a shared decoder (NextChar) now feeds
  every measure and draw loop in all three backends. One
  unsupported codepoint costs exactly one '?' everywhere; the
  GLUT width path previously measured the raw string with
  glutBitmapLength while its draw loop printed '?' per byte, so
  centering drifted on non-ASCII strings. Kerning now applies
  between decoded characters via a previous-char pattern.
  Focused probe (GLUT backend widths): 2/3/4-byte sequences and
  a malformed lone lead byte each price identically to the same
  string with a literal '?'; ASCII unchanged. 6/6 pass.
- GLUT draw honours the caller's alpha (glColor4f; was
  glColor3f) - the three backends now agree on fading before
  the Phase 4 animation work relies on it.
- README: the manual build list names ui_text.cpp (and notes
  the vendored stb_truetype.h), and the asset-folder list names
  fonts/ with its fallback behaviour.

## v1.85.2 - Phase 0 review round 3 (29 Nov)

- GLUT text now blends: the draw enables GL_BLEND around the
  bitmap calls inside a push/pop that also covers the current
  colour and raster position (GL_CURRENT_BIT). The menu's Veil
  leaves blending disabled, so caller alpha was still dead in
  this backend after v1.85.1's glColor4f. The bitmap branch's
  attrib mask gained GL_CURRENT_BIT for the same reason (its
  glColor4f was likewise unrestored) - a same-defect consistency
  fix, declared here rather than hidden.
- The UTF-8 decoder rejects overlong encodings, UTF-16
  surrogates and values past U+10FFFF; C1 A1 previously decoded
  to a printable 'a'. Probe extended with the four invalid
  forms: 10/10.
- Owner typography verdict recorded the same evening: the font
  is accepted. Phase 0 closes; Phase 1 (shell + main menu) is
  next, on a reviewed brief.

## v1.85.3 - Phase 0 review round 4 (29 Nov)

- The SDF draw's attrib mask gains GL_CURRENT_BIT: its glyph
  loop writes glTexCoord2f, and current texture coordinates
  live in CURRENT state - the one branch still leaking draw
  state after rounds 2-3 covered colour, blending and raster
  position in the other two. All three backends now restore
  the full set of state they touch.

## v1.86 - UI remake Phase 1: shell + main menu (29 Nov)
Brief: UI_Phase1_Shell_Menu_Brief.md incl. section 9 + 9.6.
- Two menu pages inside UI_MENU (enum class MenuPage in
  Staunton.h; state in engine.cpp): Main (Look group, New Game,
  Load PGN, Settings, Graphics, Controls, Quit) and New Game
  (Play vs AI, Two Players, the five setting rows, Back). Each
  page remembers its selection (mainMenuSel starts on New
  Game); every old flat-row consumer now dispatches on
  (page, stop). Pause's Main menu action returns to the Main
  page. Esc on the New Game page is handled inside the UI_MENU
  keyboard branch, which returns before generic Esc handling.
- One shell for menu + pause: veil (0.55 menu / 0.45 pause -
  pause's private 420-wide panel retired), one centred panel
  460x500 (ref), one pure layout function of (winW, winH, kind)
  feeding BOTH drawing and hit-testing. Footer lives inside
  the panel in a fixed slot; menuStatus replaces the hint
  there. Menu text 18 -> 19 via the single MENU_TEXT_SIZE.
- Look cards: radio group = one navigation stop; gold border +
  Active marker follow RichActive(); focus wash follows
  navigation. New RichAvailable() (rich.cpp) separates
  "initialised" from "active", so a failed Rich shows the
  two-line unavailable text and is inert to keys and clicks.
  settings.rich switches live.
- The layout probe ships in the binary: ValidateShellLayout
  prints [menu-layout] OK/FAIL once per (kind, window size)
  from the draw path - panel containment, exact row tiling,
  arrow click zones (the shipped +-26 px tolerance), and every
  card string re-measured against the 172 px usable width.
- ui_text: the SDF atlas now carries a CPU box-filtered mip
  chain (pure GL 1.1 calls, no glGenerateMipmap) - see the
  finding below.
- FINDING (Phase 0 latent, exposed by Phase 1's 12-13 px
  strings): under the harness's Mesa software renderer, SDF
  text at 12-13 px breaks up on thin strokes (l, i, descenders)
  while the bitmap backend renders the same strings perfectly
  and larger SDF sizes are clean. Isolated with a standalone
  probe; a fixed smoothing width is WORSE, a -1 texture bias
  is better but not clean; at the owner's native 1536x864
  scale the probe text is largely legible. The mip chain above
  is the principled part of the fix; whether more is needed is
  the owner's ZBook check - his GPU is the judge of record.
- Verification: Linux + MinGW builds clean (ui, ui_text,
  engine, rich, main); engine tests 70/70; layout validator OK
  for Main/NewGame/Pause at 700x700; captures: Main (Rich
  active), Main (Classic active), Main with Rich unavailable
  (throwaway build, richOK forced false, never shipped), New
  Game page, pause - keyboard-driven end to end (synthetic X
  keys). Scaled captures could NOT be driven in the Linux
  harness: the v1.83 window-size path caps to the platform
  work area (700x700 here) and external resize does not take
  under bare Xvfb - named, and left to the owner's 1536x864 /
  1280x720 checks per the brief.
- Review fixes (same evening, pre-push): (1) SDF small text -
  the mip chain alone did NOT cure the Mesa breakage (post-fix
  probe evidence in the updated report), so the text module is
  now hybrid: when SDF is active the bitmap atlases are built
  too, and text at <= 18 px effective goes through the bitmap
  path (one predicate, SmallTextBitmap, consulted by both
  measure and draw). Post-fix probe under the same Mesa
  renderer: 12/13 px strings and the l/i/p/g torture rows are
  fully formed; 19 px SDF unchanged. (2) Arrow click tolerance
  is now 26 ref px x layout scale (was a fixed 26 screen px);
  the validator additionally asserts no arrow zone reaches its
  label's centre. The layout validator only ever prints -
  it cannot fail the game.
- Second review round (pre-push): the 18/19 boundary probe
  found SDF torture strings still broken at 19 px under Mesa
  (ordinary rows looked fine; the torture row did not), so the
  bitmap threshold rose 18 -> 24 px effective - the largest
  near-native bitmap bake. Re-probed: 18 and 19 px clean on
  the bitmap path, 28 px clean on SDF. Texture lifecycle
  verified from source (see the report addendum).
- Chronology, for the next maintainer: the mip chain came
  FIRST and was measured insufficient for the small-text
  breakup; the hybrid bitmap path is the fix that worked.
  Do not repeat the mip-only experiment.
- Source-review cleanups (same evening): the duplicate
  RichAvailable() helper was removed in favour of the
  existing RichReady() (same richOK value), and
  ComputeShellLayout now takes (width, height, kind)
  explicitly instead of reading the window globals.

## v1.87 - UI remake Phase 2: HUD + markers
- DrawHUD migrated from GLUT bitmaps to the Manrope module:
  content gathered first, then a pure ComputeHUDLayout(w, h,
  content) measures (via the new UITextWidthAtHeight) and
  places. Nominal sizes only - the module scales text itself;
  geometry scales by winH/700, unclamped, as the shell does.
- ui_text.cpp gains UITextWidthAtHeight: the same WidthAtEff
  advance path and SmallTextBitmap predicate, with the
  effective size computed from an explicit height. It exists
  because UITextWidth reads the live winH - a layout validator
  testing other resolutions would otherwise measure fiction.
- Plates take the shell's fill family; the 1 px gold/grey
  outline is replaced by a 3 ref px gold bar on the active
  plate's inner edge. Low-clock digits use a restrained deep
  red. Side plate: the newest displayed move row (including
  an incomplete final pair) is full ivory, older rows muted.
- A print-only [hud-layout] validator proves at 700x700,
  1280x720 and 1536x864 that the clock plates cannot collide
  and the 236 ref px side plate fits its widest content
  (every time-control x theme row, long-SAN stress rows).
- Markers: the hover is a soft ivory GlowDisc now (it was the
  last flat MarkerQuad in the glow system); capture rings
  take the colour law's deep red (0.92, 0.10, 0.05), ring
  geometry unchanged. The hint keeps its cool tint - the one
  deliberate cool-colour exception, ruled in the Phase 2
  brief; hint STATUS TEXT stays ivory like other messages.
- Behaviour frozen: clocks, Tab, status visibility, hint
  timing/service, marker conditions. Game-over panel,
  promotion picker, perf readout and the Phase 3 pages are
  untouched.

## v1.88 - UI remake Phase 3: Settings + Graphics pages
- Both pages migrate to Manrope: plain uppercase SemiBold
  titles (28), split label/value rows (19), descriptions (14),
  meter labels (11) and notes (12), footers (12) - nominal
  sizes throughout, measured via UITextWidthAtHeight.
- One pure layout per page (ComputeSettingsLayout, kind 0/1)
  feeds draw, hit-testing and the validator. Pitch is computed
  from the space between the reserved regions, bounded in
  reference px (Settings max 34, Graphics 20-30); the old
  GraphicsPitch clamp dance and the fixed 34 are gone.
- Rows are split columns: the label is left-anchored and the
  value sits in a fixed right-hand column whose arrow centres
  come from the layout, never from the value's width - cycling
  Preset, Resolution or Renderer now moves nothing but the
  value text. Back stays a centred, non-adjustable item. The
  arrow nudge/pop is unchanged.
- Hit bands are pitch tiles that meet exactly and never
  overlap; the old RowAt bands (~33 px at a ~21 px pitch)
  could select the wrong row in the overlap. Arrow zones use
  the scaled 26 ref px tolerance, contained in the row band.
  RowAt / SettingArrowCentres / DrawSettingRow / the old
  top/pitch helpers are retired.
- The detail area's geometry comes from the layout; a
  description that exceeds the window wraps to a second line
  (space reserved) instead of spilling. DrawMeter's blocks
  stay immediate-mode quads sized by the layout.
- The parked settings-audit fixes land, all conditional on
  the state actually in effect: scene-shadows Off text (with
  a "Piece map remains" note while piece shadows are
  Projected), the neutral Rich description, and renderer-
  conditional Off texts for Post, HDR MSAA and FXAA (Classic
  is never described as drawing an HDR picture). Board detail
  is cost 1 when active in Rich (it binds the board normal
  texture; no measurement ever proved zero), note "Board
  only"; the stale board+frame label comment is corrected.
- A print-only [settings-layout] validator exercises every
  conditional GraphicsRowDesc branch under controlled
  fixtures (asserting text, Visual/Cost and note), the
  longest labels/values against the fixed columns, exact
  band tiling, and every description's wrap at 700x700,
  1280x720 and 1536x864: OK at all three.
- Behaviour frozen: every adjust path, the preset cycle and
  Recommended clear-on-change, the v1.83 resolution
  transaction and its save guard, save-on-adjust semantics.
  ui_text.cpp untouched.

## v1.88.1 - owner acceptance fixes for Phase 3 (30 Nov)

Owner-reported on the ZBook: (1) hover highlight feels off from the mouse on the menu and the Settings/Graphics pages - the cursor below a row still selects it; (2) the Graphics page feels compacted. Diagnosis from source: the Phase 3 hit bands tiled symmetrically around each row's text baseline while the glyphs and the selection wash sit above it (wash centre = baseline + 7.5 ref px), so every band sat ~7.5 ref px too low - worst at the Graphics pitch of 20.16, where the band's top also cut through the glyphs and the 31-tall wash overlapped the neighbouring rows. The shell's tiles were closer ([-13, +23]) but off-centre by the same logic. Fixes: hit bands and tiles on ALL row surfaces (menu, pause, Settings, Graphics) now centre on the wash centre (layout-owned bandOff), and page washes clamp to the pitch (washH = min(31, pitch - 4)) so a highlight can never bleed into a neighbour. Graphics reserves tightened - rows start at h - 196 (was 210) and the detail block sits lower (descBase 84, meters at 44/22, reserve 96, was 117) - pitch 20.16 -> 22.05 ref px. Both layout validators assert the shifted tiling and the layout-owned reserve. No adjust, content or behaviour change.

## v1.88.2 - two-column Graphics page (30 Nov)

Owner-directed structural fix: the single-column Graphics page stayed compacted after v1.88.1, so on wide windows it now splits into two grids. ComputeSettingsLayout describes the page as a complete per-row record (baseline, hit band, hit x-range, label/arrow/value anchors, explicit arrow action rects) and DrawPageRow/PageRowAt consume the record only. Graphics is two-column when w >= 840*s (17 nominal row text, pitch 36, columns 384 wide with a 28 gap, rows 0-8 left / 9-17 right, Back centred below at a 12 ref px band gap, detail area unchanged); below the breakpoint the v1.88.1 single column stands, and Settings is always single. Arrow action rects are explicit: in two-column mode the historical centre +/- 26 zones would overlap the longest value's bounds by 11 ref px, so the rects are clipped to keep 6 ref px clear of the worst-case value (validator-asserted from the fixture sweep in both modes). The settings validator also probes the breakpoint exactly (839 single / 840 two-column / 841 two-column). No content, order, description or adjust change.

## v1.89 - UI remake Phase 4: finish (30 Nov)

Game over, promotion, Controls, micro-motion. The game-over panel joins the plate family in Manrope (title 28 SemiBold, subtitle 14, hint 12) via a content-first ComputeGameOverLayout(w, h, subtitleLines): the real subtitle wraps against the panel's inner width and the panel grows vertically past two lines instead of clipping; content (GameOverParts) unchanged, keys unchanged. The promotion picker scales with the window (cell 64, pitch 72, strip 280, pad 12 - ref px) from one ComputePromoLayout whose rounded integer cell rects feed viewports, scissor and mouse boxes alike (PromoX0 retired); the backdrop joins the plate family; the hovered piece raises (eased, or snapped when animations are off), hover clears on leaving, and the board hover is frozen while the picker is up. Controls converts to Manrope on ComputeControlsLayout (title 28 SemiBold, keys gold 13 SemiBold, actions ivory 13, footer 12) with its exit behaviour (any ordinary key, any click) untouched. Micro-motion: a ~150 ms entrance fade for menu/pause/Settings/Graphics/Controls and a fade + slight rise for the game-over panel, all one shared pass-local opacity (scoped text multiplier that preserves caller alpha + OpA at the surfaces' fill sites), tracked by complete surface identity with the game-over panel on its own visibility edge (returning from review re-arms it). New persisted Settings row "UI animations" (uianim=, default On; older files keep On) gates the fades, the arrow nudge/pop, the promotion spin (fixed per-piece angles when off) and hover ease, and the menu's ambient camera drift - never gameplay motion. Validators: [phase4-layout] (real GameOverParts fixtures with statusText saved/restored, promo rect identity, all 22 Controls pairs measured) and [phase4-persist] (uianim round trips inside a private temp dir); [settings-layout] reruns at seven Settings rows.

## v1.89.1 - Phase 4 review corrections (30 Nov)

Two required fixes and the validator strengthenings from the v1.89 review. (1) A disabled transition is now COMPLETED, not masked: FadeOpacityFor and the game-over edge move their start time 150 ms into the past when animations are off, so re-enabling can never resume a half-finished fade. (2) The persistence validator runs in a unique, exclusively created temp directory (mkdtemp / PID+tick CreateDirectory), a failed test-file creation is a test failure rather than a silent pass, and cleanup plus the working-directory restore are checked. Also: switching animations off zeroes the promotion spin phase so the fixed angles are the phase (no jump on re-enable); the Q/R/B/N mapping is one shared pair of helpers (PromoPieceCode / PromoPieceForKey) consumed by the picker, the click handler and the key handler, and asserted by the validator; the game-over validator's fallback is now a long IMPORTED status verified to return the complete original subtitle, every fallback line is measured with the layout's own subtitle/hint gap arithmetic (36 ref px at one line, 19 at two or more - ~7 clear of the text bounds), an explicit two-line subtitle fixture is asserted, the hint is measured against the real inner width, and the Controls footer's width and bottom edge are checked.

## v1.89.2 - persistence-validator ownership correction (30 Nov)

The v1.89.1 review's one remaining item: the persistence validator's cleanup now tracks directory ownership - a dirCreated flag set only on successful exclusive creation gates the removal, the path buffer is defensively initialised, and if the working-directory restore failed (so the process may still be inside the temp dir) the directory is preserved and the failure stands instead of removing it from inside.

## v1.89.3 - hit-test round-trip assertions (30 Nov)

Validator-only, from the v1.89.2 push review: ValidateSettingsLayout now asserts that the centre of every row's hit band maps back to that row through PageRowAt (the function the mouse handlers actually call) - Settings rows 0-6 and Graphics rows 0-18 including Back, across sizes producing both Graphics modes, plus the two-column 8 -> 9 column seam explicitly. No production code changed.

## v1.90 - UI remake Phase 5: selection and highlights

The selection system moves to a display-space overlay built on
recorded piece silhouettes: the visible piece draw records each
instance's full modelview at the emission point (shadow casters
call the same code unarmed), and the marker hulls are proven
against the framebuffer's own pixels rather than sampled points.
Correction rounds through v1.90.4 (the v1.90.2 push review's
four findings, all re-verified against source before editing)
closed the phase; the furniture-clipping fix landed as v1.90.3.

## v1.91 - music switcher (1 Dec 2026)

Five quiet looping tracks with an in-game switcher. Tracks 2-5
are CC0 recordings (KiluaBoy, Centurion_of_war, The Cynic
Project) prepared as seamless loops - loop points found with
PyMusicLooper's chroma-based detection for two of them and
approved by the owner's ear; loudness matched to track 1 by
RMS. The classical set shipped briefly before them was replaced
at the owner's direction. Credits and conversion figures:
`sounds/CREDITS.txt`.

## v1.92-v1.98 - the Guider

The pawn becomes the Guider: a commentator with memory, a
guided tour of the game, and per-page guides for Settings and
Graphics. v1.98.4 (4 Dec 2026) separated the two page guides
into independent machines with their own records, offer and
parking ownership - a guide never expects the player to predict
a page change; each starts, runs and completes on its own page.
v1.98.5 (5 Dec 2026) fixed the owner's re-play findings,
including the cut-off lock: a guide line cut off mid-speech no
longer counts as heard.

## v1.99.0-v1.99.1 - contrast phase (5 Dec 2026)

Piece legibility becomes a measured contract: floors defined
by an empty-board reference ruler, captures frozen against
scene-animation phase so Midnight readings repeat, and peak
claims checked against isolated-surface diagnostics (the
peak-rectangle metric includes neighbours). v1.99.1 is the C8
fix round from the owner's playthrough - white pieces blowing
out under bloom at close camera - pushed 5 Dec 2026 as commit
`4dbc3837`. The Classic board's identity (pure black and white
squares) was restored after v1.99.0 pulled the pair together
chasing ratios; the rim and the warm black finish carry
black-on-dark instead.

## Arabic expansion (8 Dec 2026)

The whole interface gains Arabic: a keyed English/Arabic
string table, Cairo fonts, and a shaping pipeline (logical
UTF-8 in, visual-order glyphs out) built on vendored SheenBidi
for the bidirectional algorithm. Layout is width-aware
throughout, so Arabic text fits by measurement, not by hope.
Step 5 verification (8 Dec): clean harness, MinGW, and a fit
re-audit on the final strings.

## Marker rework (9 Dec 2026)

The marker pass moves into the world: drawn after the pieces
and coordinates, before post-composition, with the depth test
on (GL_LEQUAL) and depth write off, emitting the same geometry
in world coordinates on the board plane. Lane system,
predicates, suppression rules, profiles and colours are
unchanged; the depth-writing guarantee and per-path calibration
from the amended brief are what the verification matrix pins.

## Online play (10 Dec 2026)

Host-and-join multiplayer, no server or accounts. Phase A:
transport, wire protocol, SHA-256/HMAC/HKDF handshake (a
reference backend verified against published test vectors, and
a Windows CNG backend shipping in the game), host-side legality
validation, and an adversarial test suite. Phase B: the online
manager and UI - join codes (`public-IP:port#secret`, fresh
256-bit secret per session, authenticated but not encrypted),
UPnP mapping with manual-forwarding fallback, host-authoritative
clocks and move commits, and resynchronisation after a dropped
connection. Pushed 10 Dec 2026.

## Pre-release audit (10-12 Dec 2026)

A full audit of the shipped game produced 69 findings
(ownership and lifecycle seams, persistence, UI fitting,
hardening, repository/docs, correctness lows); the engine and
the online cryptography came through clean. Fixes landed in
reviewed batches, each pushed on the owner's word after
ChatGPT's diff review:

- **1A-1D, online lifecycle** (`ee305494`, `8f39ad44`,
  `5f228260`, `b9d017a3`): idempotent teardown and UPnP lease
  ownership; a mutation firewall so no local operation can
  touch an online-owned board; reconnect with peer generations
  and the invariant that no gameplay resumes before fresh
  authentication plus acknowledged resynchronisation; explicit
  Leave as final in both directions, with local preferences
  snapshot and restored.
- **2A-2B, persistence** (`7713ed14`, `8e78ced7`): settings
  writes became transactional (PID temp files, parse-valid
  recovery, unknown keys and comments preserved, visible save
  failure); PGN/FEN handling became strict (typed load results,
  multi-game and variant files refused, backup copy-publish to
  `game.pgn.bak`, malformed files reported truthfully).
- **3A-3B, UI fitting** (`7b4df201`, `186f6c7f`, `40b39f25`):
  shared wrap/fit/draw helpers with real-surface pixel
  containment in English and Arabic; width-aware UI scale
  (`s = min(h/700, (w-4)/696)`, supported floor 640x480);
  shared hover/click hit testing, centre-click focus-then-adjust
  rows, and a safe text-editing contract (arrows/F11 swallowed
  while editing, UTF-8-validated paste, rejected commits stay
  open with a reason).
- **4A-4C, hardening** (`c51c6722`, `c0d09e93`, `9b12e021`):
  layout capacities, preset schema, domain counts and
  identities derived from single sources with compile-time
  assertions; the string table keyed by `UiStrId` with
  positional assertions and byte-identical EN/AR payloads; GL
  token guards centralised for the owner's GL 1.1 headers.
- **5A, code lows** (`7de550dd`): dead code deleted with
  warning-identity evidence; diagnostic writes (GGX generation,
  PPM dumps, marker plans) became explicit-path, checked and
  atomically published with exclusive temp creation -
  `STAUNTON_GGXGEN` now takes the output path as its value.
  The Guider's music-accident behaviour was verified as
  deliberate and pinned by fixtures.
- **5B, repository hygiene** (`724e0cd3`, `18f07b8c`):
  `.gitignore` reconciled to one source (proven with
  `git check-ignore --no-index` over all tracked paths); three
  unreferenced textures removed after a full-tree reference
  sweep and pixel-identical before/after captures (the
  repository-side deletion was `textures/env_irr.bmp`; its blob
  remains in Git history); the Polyy.AI licence file synced
  byte-identically into staging. The batch also recorded that
  59 Study room textures exist in staging but not in the
  repository - carried into the release step, and stated in
  README/ASSETS rather than papered over.
- **5C, docs truth** (this change): README rewritten from
  `Staunton.cbp` and the tree (build units, libraries and
  options mechanically extracted; controls cross-checked
  against the in-game Controls data; runtime file lookup
  verified as working-directory-relative), ASSETS.md added as
  the single provenance record, this DEVLOG brought current,
  and ROADMAP refreshed.

Clean harness at 5B: pawn 1932, ui 476, settings 50, engine
220, audio 13 - 0 failed. Still open after the audit batches,
by design: the owner's Windows build and rendered English/
Arabic screen review, two-machine online verification, and the
release decisions (own-code licence, Track 1/SFX provenance,
asset payload publication, the v3.0 version bump).

## v3.0 - audit complete (13 Dec 2026)

The release step (Batch 5D) closed the audit's remaining
findings, and this version bump is the last of the 69:

- **Licence and notices** (`9f047df6`): the game's own code
  (owner-authored sources and test suites) is MIT-licensed;
  third-party and vendored components, fonts, assets and
  documentation are expressly outside that grant.
  `THIRD-PARTY-NOTICES.txt` carries the SheenBidi (Apache-2.0),
  stb_truetype, freeglut, font (OFL) and MinGW runtime notices.
- **Audio provenance**: music track 1 and the four sound
  effects are recorded as project-generated - synthesised
  programmatically for Staunton on 25 Nov 2026, with no
  third-party samples, loops, recordings or sound libraries.
  Tracks 2-5 remain CC0 with sources in `sounds/CREDITS.txt`.
- **History scan**: all 247 commit messages and 1,192 unique
  file-content blobs (text and binary) were scanned. No
  secrets or personal data were found in those contents; the
  only pattern hits were UPnP parser test fixtures and
  pixel-gradient byte sequences. Separately, commit
  author/committer metadata contains a personal email address
  in 489 identity fields; its treatment remains an owner
  privacy decision before any public visibility change.
- **Repository completeness**: the 59 Study room textures
  (103,025,778 bytes; `c3d7b084`, `a0372542`, `4120075f`) and
  the 14 Study room models (28 OBJ/MTL files; `68be0de8`,
  `ababfa72`, `4e3918b5`, `ca5889c7`, `d7a0b884`, `9b2fe824`,
  `cb2e8fff`, `d4acb177`, `80747f18`, `302289f5`, `f7a416ef`,
  `02c4112a`, `0abce088`, `f7e94959`) that existed only in
  staging are now committed; every blob was verified against
  a recorded manifest, so the repository contains the
  complete Study room asset set. The README/ASSETS wording
  was aligned in `ca0bb0cb0e24f376d4f24fe077362b6d6f8d52ee`.
- **Marker visibility** (`fa7cee42`, `382c4897`): in Rich
  with post-processing on, marker colours are now linearized
  before entering the HDR target (they were being washed out
  by ACES+gamma - the quiet move dot measured near-zero
  warmth on Study light squares), and the Rich quiet dot's
  core and glow were deepened so the disc has a visible body.
  A follow-up gave the dark-square dot a paler,
  outward-desaturating glow after the owner's playthrough
  showed a rim. Classic captures are pixel-identical
  throughout; the change is colour and alpha only.

The version bump touches display and benchmark metadata only
(window title, menu footer, benchmark CSV fields). The online
wire protocol keeps its own version (`kProtocolVersion = 1`),
so v3.0 remains wire-compatible with v1.99.1 builds.

Clean harness: pawn 1932, ui 476, settings 50, engine 220,
audio 13 - 0 failed. Still open, as owner gates rather than
audit findings: the Windows build and rendered English/Arabic
screen review of the v3.0 tree, two-machine online
verification, a clean-machine build following the README
literally, Release executable DLL inspection, and the packaged
.exe release archive.
