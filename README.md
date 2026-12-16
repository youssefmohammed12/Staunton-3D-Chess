# Staunton — 3D Chess

A complete 3D chess game built from scratch in **C++17 and OpenGL** — no game engine, no chess library. Every system in the game, from move legality to shadow mapping, was written by hand and verified with a tiered automated test harness of 1,500+ checks.

![Staunton — Study scene](screenshots/study-rich.png)

## Highlights

- **Full chess engine** — legal move generation for every piece, check/checkmate/stalemate detection, castling, en passant, promotion, draw rules, game clocks, move review, save/load, and a built-in AI opponent with multiple difficulty levels.
- **Real-time 3D rendering** — custom OpenGL pipeline with PCF-soft shadow mapping, physically based materials (roughness/metalness maps baked per piece), environment lighting from PMREM-filtered HDR maps, and multiple board/piece themes.
- **Living scenes** — themed environments (a lamplit Study, a Garden, Classic) with animated light: a swaying lamp, flickering braziers, and drifting dust, all computed per frame.
- **An in-game guide** — a pawn character who teaches the interface through staged, interruptible dialogue that reacts to what the player actually does, including out-of-order actions.
- **Arabic localization** — full right-to-left UI with shaped Arabic text rendering.
- **Engineering discipline** — content-addressed incremental builds, pixel-truth visual validation (rendered silhouettes checked against the framebuffer itself), measured legibility gates for piece contrast, and structured code review of every change before release.

![Mid-game](screenshots/midgame.png)

## Technology

| Area | Implementation |
|---|---|
| Language | C++17 (MinGW-w64 / GCC) |
| Graphics | OpenGL via FreeGLUT, custom shaders, shadow mapping, PBR materials |
| Engine | Hand-written move generation, evaluation, and AI search |
| Testing | Custom harness: engine suites, geometry/pixel validation, capture-based visual gates |
| Platforms | Windows (primary), Linux (development/testing) |

![Classic theme](screenshots/classic-rich.png)

## About

Staunton is a personal project by **Youssef Mohamed Hassan El-Soufy**, an IT student and software developer from Fayoum, Egypt. It began as a way to learn real-time graphics deeply — by building the whole stack, measuring everything, and refusing to ship what the measurements didn't support.

- Portfolio: https://youssefmohammed12.github.io/my-portfolio-website/
- GitHub: https://github.com/youssefmohammed12
- LinkedIn: https://www.linkedin.com/in/youssef1g-mohamed

© 2026 Youssef Mohamed Hassan El-Soufy. All rights reserved. This repository is a showcase; the game's source code is maintained in a private repository.
