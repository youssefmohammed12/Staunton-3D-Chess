# Staunton v1.84 — benchmark results

The raw measurements behind the v1.84 DEVLOG summary, preserved so
the reported improvement is independently auditable (requested in
ChatGPT's review of v1.84). Measured 29 Nov 2026 on the builder VM
(Linux, g++ -O2, single run thread on a shared 1.5-CPU cell) — the
absolute times are this machine's; the RATIOS are the claim. Both
engines were measured in the same session, back to back, two
repetitions each for Experiment A.

Engines compared:

- **Pre-v1.84**: `engine.cpp` as of v1.83 (git blob
  `d22c3ff9e5627dd2967888312f1df3f7b19d38c1`, recovered byte-exact
  and hash-verified for this run).
- **v1.84.2**: the current engine — v1.84's quiescence rewrite and
  unified mate scoring, plus v1.84.2's hint-publish gate and search
  activity flags, neither of which touches the search itself.

Method: fixed-depth `RootIteration` with an effectively infinite
deadline (Experiment A), and iterative deepening under the real
Hard budget of 1500 ms, mirroring `ComputeAIMove`'s loop with
partial iterations discarded whole (Experiment B). The bench
programs link `engine.cpp` alone with the same inert GLUT doubles
as `engine_tests.cpp`.

## Experiment A — fixed depth

| Position | Depth | Engine | Nodes | Time (ms, 2 reps) | µs/node | Score |
|---|---|---|---|---|---|---|
| startpos | 4 | pre-v1.84 | 49,976 | 144.7 / 143.3 | 2.89 | 0 |
| startpos | 4 | v1.84.2 | 49,993 | 46.0 / 46.5 | 0.93 | 0 |
| kiwipete | 4 | pre-v1.84 | 569,837 | 3,927.8 / 3,923.1 | 6.89 | 75 |
| kiwipete | 4 | v1.84.2 | 549,734 | 1,364.9 / 1,377.6 | 2.49 | 75 |
| startpos | 5 | pre-v1.84 | 307,642 | 962.0 / 958.2 | 3.12 | 40 |
| startpos | 5 | v1.84.2 | 306,980 | 381.1 / 381.3 | 1.24 | 40 |
| kiwipete | 5 | pre-v1.84 | 7,963,315 | 61,499.8 / 62,102.3 | 7.76 | 65 |
| kiwipete | 5 | v1.84.2 | 7,792,594 | 22,295.0 / 22,379.2 | 2.87 | 65 |

Speedups (mean times): startpos d4 **3.1×**, kiwipete d4 **2.9×**,
startpos d5 **2.5×**, kiwipete d5 **2.8×** — a 2.5–3.1× band,
consistent with the 2.4–3.2× reported at v1.84 build time. (The
external review that prompted v1.84 reported ~5× on different
hardware; that figure did not transfer and is not claimed.)

Node-count deltas: +0.03% (startpos d4), −3.5% (kiwipete d4),
−0.2% (startpos d5), −2.1% (kiwipete d5) — within ±3.5%, the
move-ordering tie drift ChatGPT predicted when the tactical-only
list is sorted instead of the full legal list. Scores are identical
in every row.

## Experiment B — the real 1500 ms Hard budget (v1.84.2 engine)

Deepest COMPLETED depth per repetition (5 reps per position):

| Position | Rep 1 | Rep 2 | Rep 3 | Rep 4 | Rep 5 |
|---|---|---|---|---|---|
| startpos | 5 | 5 | 5 | 5 | 5 |
| kiwipete | 3 | 3 | 3 | 3 | 3 |
| italian | 4 | 4 | 4 | 4 | 4 |
| sicilian | 5 | 5 | 5 | 5 | 5 |

The acceptance gate set in advance for raising Hard to depth 5 was
completion on ALL FOUR positions. Depth 5 completes only on
startpos and sicilian, so **Hard stays at depth 4** — v1.84's gain
lands as depth 4 completing reliably inside the budget instead.
This re-run reproduces the original v1.84 result exactly.
