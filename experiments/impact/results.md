# Graphics options - measured impact (27 Nov 2026)

Purpose: replace the v1.55 description text (which quoted one machine's GPU %)
with general, relative impact levels a player on any machine can use.

## Visual impact - frozen Study frame vs Rich High baseline (700x700, threshold >12)
- Renderer Classic vs Rich:        393,143 px (80.2%), mean abs diff 16.44 - the whole picture
- Scene detail Low vs High:        182,876 px (37.3%), mean 9.11 - large
- Scene detail Medium vs High:      45,359 px (9.3%),  mean 1.97 - moderate (tight cascade + models + props)
- Scene shadows Off vs On:          21,302 px (4.3%),  mean 1.62 - furniture shadows vanish
- Shadow map 512 vs 2048:           15,049 px (3.1%),  mean 0.67 - subtle, edges only, lowest intensity
- Piece shadows Blob vs Projected:  13,896 px (2.8%),  mean 0.95 - small area, concentrated at piece bases
- Piece shadows Off vs Projected:   13,510 px (2.8%),  mean 0.92 - same area story
- Tight culling On vs Off:             344 px (0.1%),  mean 0.07 - noise level; identical as designed

## Performance - what is defensible
This VM is a throttled shared cell: identical passes measured 85 ms in one run
and 460 ms in another, and >1 s segments are discarded by the profiler's own
sanity filter, corrupting whole blocks. Cross-run absolute timings here are
NOT a sound basis for per-option costs. The levels rest on:
1. Pass accounting (exact, from source): High = 4 map passes (wide pair + tight
   pair) + hi-poly pieces + extra props + inlaid board; Medium = wide pair only;
   Low = a single map pass. Scene shadows put the whole room in every map pass.
   Map size changes texel work per pass, not the pass count.
2. Clean within-run profiler splits (unthrottled windows): Medium maps-total
   168 ms of a 593 ms frame (28%); Low maps-total 70 ms of 521 ms (13%, one
   pass); Classic: scene+maps ~39 ms vs Rich Medium's scene alone 453 ms.
3. Owner Quadro readings (real GPU): quality bundle High 51% vs Medium 22%
   across scenes; shadow-map size barely moves the %; culling's 63% skip rate
   did not move the % (fixed pass costs dominate); Classic High ~11%.

## Levels adopted for the proposal (5-step)
- Scene detail:      Visual High 4 / Med 3 / Low 2 (vs the tier above) - Cost High 5 / Med 2 / Low 1
- Renderer:          Visual 5 (whole picture) - Cost Rich 4 / Classic 2
- Scene shadows:     Visual 2 - Cost On 3 / Off 1
- Piece shadows:     Visual 2 (small area, high importance) - Cost Projected 2 / Blob 1 / Off 0
- Shadow map size:   Visual 2 (edges only) - Cost 2 at every size (pass count unchanged)
- Tight culling:     Visual 0 (identical, measured) - Cost 0 (can only help)
- Piece animation:   Visual 2 (motion only) - Cost 0
- Perf overlay:      Visual 0 - Cost 0 (negligible)
- Fullscreen:        Visual 0 - Cost follows screen size
- Cinematic camera:  Visual 0 in game (menus only) - Cost 0

## Adopted ratings (post-review, v1.57-v1.58) - this section supersedes the proposal table above where they differ
The levels above were the builder's proposal. Two review rounds corrected
the following, and the game now ships these:
- Descriptions follow the EFFECTIVE renderer (RichActive()), not the
  requested setting, including a "Rich could not start - using Classic"
  state for the Renderer row.
- Scene detail: the close-up cascade, raw map twins and their costs are
  Rich-only. Classic High reads Visual 3 / Cost 3 (no cascade promised);
  Preset costs likewise drop under Classic (High tier 5 Rich / 3 Classic).
- Projected piece shadows: "soft at the edges" under Rich (PCSS),
  "sharp edges" under Classic (stencil path). Meters unchanged (2/2).
- Renderer: Rich Visual 5 / Cost 4; Classic Visual 5 / Cost 1
  (the proposal table's Classic Cost 2 was not adopted).
- Cinematic camera: a GAMEPLAY camera (elevation 39 to 24 degrees,
  distance 12.8 to 10.2; V key) - Visual 3 when on, Cost 0. The proposal
  table's "menus only / Visual 0" was a factual error in the builder's
  v1.55-era description, corrected in v1.57.
- Tight culling: Visual 0 always (identical picture, measured 0.1%).
  Cost 1 while ACTIVE - its per-object modelview fetch and sphere test
  are real CPU work - with the note "No measured GPU gain" (the owner's
  Quadro runs showed no GPU-utilisation improvement from its ~63% skip
  rate). Culling is only active under Rich + High detail, where the
  tight cascade exists; under any other configuration the row states it
  has no effect and rates Cost 0. The proposal's "Cost 0 - can only
  help" was an overclaim and is withdrawn.
- Meter calibration (also stated in the code and on the Graphics Back
  row): Visual impact = relative influence on the game's appearance,
  0-5. Performance cost = estimated relative rendering workload, 0-5 -
  not a promised frame time or GPU percentage on any machine.
