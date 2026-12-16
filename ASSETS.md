# Staunton — asset provenance and licences

This file is the provenance record for everything Staunton ships that is
not the game's own code: where each asset group came from, under what
licence, and where the evidence sits in the tree. It exists for
recordability. Most of the third-party material here is CC0, which needs
no attribution legally; the credits are given anyway, and the licences
that do impose conditions (Apache-2.0, the SIL Open Font License) are
carried in the tree as noted.

The game's own code — the owner-authored C/C++ sources and test
suites — is licensed under the **MIT License**; see `LICENSE` for the
exact scope. That licence does **not** relicense the third-party
material below, the fonts, the assets or this documentation; each
item keeps its own terms, collected in `THIRD-PARTY-NOTICES.txt`.

## Repository completeness

This inventory lists the assets the game loads, as of the post-hygiene
tree (three unreferenced textures were removed in the pre-release audit:
`textures/env_irr.bmp`, `textures/planks_diff.jpg` and
`textures/room_lamp_m1_nor.bmp` are gone and are not listed).

The repository is complete: the 59 Study room textures
(`textures/room_*.bmp`, 103,025,778 bytes = 103.03 MB / 98.25 MiB) and
the 14 Study room models with their materials (`models-room/*.obj` and
`*.mtl`, 37,217,767 bytes) are present in this repository, so a fresh
clone renders the Study room fully textured. This file describes the
shipped game and the repository alike. The freeglut runtime DLL remains
a separate runtime dependency, not a repository asset.

## Project-authored material

- **Game code** — `main.cpp`, `engine.cpp`, `render.cpp`, `rich.cpp`,
  `scenes.cpp`, `ui.cpp`, `ui_text.cpp`, `audio.cpp`, `pawn.cpp`,
  `online_*.cpp`, `Staunton.h`, `arabic_pipeline.h`, `online_*.h` and
  the `tests/` suites. Written for Staunton (with AI assistance, openly —
  see DEVLOG.md). Licence: MIT (see `LICENSE`, code and test suites
  only).
- **Procedural piece textures** — `textures/hi/` and `textures/lo/`
  (24 BMPs each: light/dark and Classic finishes per piece) are baked by
  the game's own texture code; the Polyy.AI pack's own textures were
  rejected during development (see DEVLOG v1.12).
- **Generated environment asset** — `textures/env_prefiltered.bmp` is
  produced by the game's own GGX convolution (`STAUNTON_GGXGEN=<path>`)
  from the Poly Haven HDRI below; it is a derivative of that CC0 source.
- **Model caches** — `*.obj.bin` files beside the models are runtime
  caches the game writes itself; they are regenerable and not source
  assets.

## Third-party assets

### Chess pieces

- **High and Medium tiers** — `models-hi/` (full detail) and
  `models-lo/` (the pack's low-poly twins): "3D Chess Pieces Pack" by
  Polyy.AI, generated with polyy.ai. Licence evidence:
  `PolyyAI-LICENSE.txt` in the repository root. That file declares
  **CC0 1.0 Universal** and permits use, modification and redistribution
  without attribution; the same file additionally states "You cannot:
  Resell the pack unmodified as your own asset pack". Both statements
  are recorded here as written: the CC0 dedication is the licence the
  file declares, and the no-unmodified-resale line is the upstream
  request that accompanies it. Staunton ships these models as part of a
  game, modified (rebaked to game scale, retextured procedurally), not
  as an asset pack.
- **Low tier** — `models/`: "Chess Pieces" by Grab3D, **CC0 1.0**.
  Split from the author's combined model into per-piece OBJs and
  normalised (base centred, ground at y=0). This set's king carries a
  ball finial instead of a cross, as modelled by its author.

### Room and garden models

- **Kenney kits** — `models-room/k*.obj` (Furniture Kit: lounge, chairs,
  shelf, tables, lamp, books, ceiling, plant, sofa, desk, laptop, radio,
  trash, coffee, rug) and `models-room/g*.obj` (Nature Kit: trees,
  bushes, flowers, grass, rocks, fence), by Kenney (kenney.nl),
  **CC0**. Evidence: `# Created by Kenney (www.kenney.nl)` headers in
  the `.mtl` files and the kit comments in `scenes.cpp`. The kits carry
  flat material colours and no textures.
- **Poly Haven room models** — the remaining `models-room/*.obj`
  (dining table, armchairs, bookshelves, lamp, books, frame, clock, side
  table, vase, chairs, ceiling lamp, shelf unit), **CC0**. Converted
  from glTF with a local converter; each material's maps are the
  `textures/room_*.bmp` PBR sets (diffuse, ARM and normal maps at 1k) —
  the group noted as not yet in the repository above.

### Textures and environment

- **Board frame** — `textures/planks.bmp`: Poly Haven "Dark Wooden
  Planks", **CC0** (real photographed wood).
- **Environment** — `textures/env_map.bmp`: Poly Haven
  `cayley_interior` HDRI (CC0, 2k master), converted offline to an
  equirectangular BMP; `textures/env_prefiltered.bmp` is the game's
  GGX-prefiltered derivative of it (see project-authored material).

### Audio

- **Music tracks 2–5** — `sounds/music2.wav` … `music5.wav` ("SchoolDay"
  and "ThroughSea" by KiluaBoy, "Morning Sky" by Centurion_of_war, "A
  New Town" by The Cynic Project): the recordings themselves are
  **CC0 1.0**, as stated on their source pages. Full details, source
  URLs and loop-conversion figures: `sounds/CREDITS.txt`.
- **Music track 1 and sound effects** — `sounds/music.wav` ("Staunton
  Theme") and `sounds/move.wav`, `capture.wav`, `check.wav`,
  `end.wav`: **project-generated**. Synthesised programmatically for
  Staunton on 25 Nov 2026 (v1.5 sound effects; v1.6 Track 1, a
  64-second A-minor loop of pads and sparse plucked notes). No
  third-party samples, loops, recordings or sound libraries were
  used. Recorded in the project's 25 Nov 2026 development records
  (synthesised WAVs delivered for the game; DEVLOG v1.5/v1.6) and
  attested by the owner on 12 Dec 2026.

### Fonts

- **Manrope** (Regular, SemiBold) and **Cairo** (Regular, SemiBold) —
  `fonts/*.ttf`, SIL Open Font License 1.1. Licence texts in tree:
  `fonts/OFL.txt` (Manrope) and `fonts/OFL-Cairo.txt` (Cairo). The Cairo
  statics were instanced from the google/fonts variable font for the
  Arabic interface.

## Vendored code and dependencies

- **SheenBidi** — `sheenbidi/` (Unicode Bidirectional Algorithm
  implementation, used by the Arabic text pipeline), **Apache-2.0**;
  licence in tree at `sheenbidi/LICENSE`. Built as the single unity
  unit `sheenbidi/Source/SheenBidi.c` with `-DSB_CONFIG_UNITY`.
- **stb_truetype** — `stb_truetype.h` v1.28, dual-licensed
  **MIT / Unlicense** (public domain); the licence text is in the file
  header.
- **freeglut** — windowing/input runtime dependency, **not shipped in
  this repository** (the builder installs it; a standalone build carries
  `freeglut.dll`). freeglut is distributed under an MIT-style (X11)
  licence; its licence text is carried in `THIRD-PARTY-NOTICES.txt`
  for any release archive that bundles the DLL.
- **Windows system libraries** — `opengl32`, `glu32`, `bcrypt` (CNG
  crypto backend) and `ws2_32` (Winsock) are operating-system
  components linked at build time, not redistributed material.

## Sizes (staging tree, December 2026)

Measured one way throughout: the sum of regular-file sizes (apparent
size, not disk allocation) in each directory. MiB is bytes ÷ 1,048,576;
MB is bytes ÷ 1,000,000.

| Group | Bytes | MiB | MB |
|---|---:|---:|---:|
| `textures/` (incl. the 59 room textures) | 219,795,252 | 209.61 | 219.80 |
| `models-hi/` | 66,158,882 | 63.09 | 66.16 |
| `models-room/` | 37,590,517 | 35.85 | 37.59 |
| `sounds/` | 13,589,423 | 12.96 | 13.59 |
| `models-lo/` | 5,211,460 | 4.97 | 5.21 |
| `models/` | 3,015,354 | 2.88 | 3.02 |
| **Six asset directories** | **345,360,888** | **329.36** | **345.36** |
| `fonts/` + `sheenbidi/` | 1,358,967 | 1.30 | 1.36 |
| **All of the above** | **346,719,855** | **330.66** | **346.72** |

The six-directory subtotal (345,360,888 bytes = 329.36 MiB = 345.36 MB)
is the figure measured in Batch 5B; fonts and SheenBidi were excluded
from that measurement and are listed separately here so the two totals
reconcile exactly. (An earlier version of this table mixed rounded
MiB and MB figures per row; the byte counts above replace it.) How that payload is published
(repository history, release archive, or a fresh public repository) is
the owner's release-step decision; deleting a file from the current
tree does not remove it from Git history, and this file makes no claim
about history contents.
