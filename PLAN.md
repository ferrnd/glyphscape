# Glyphscape — Plan

Pick any image and Glyphscape turns it into an ASCII wallpaper that sits behind your desktop
icons. Then choose how it behaves: still, swaying, or reacting to the mouse.

One tiny native Windows exe (a single C file, built with GCC; no runtime, no installers, no web).
Built one stage at a time; each stage ends working, committed and pushed before the next one starts.

## Why this direction

The first version generated full-screen animations every frame and stuttered on weaker PCs.
Here the heavy work (turning the image into ASCII) happens **once**. A still wallpaper costs
nothing after that, and animations only redraw what actually moves.

## Stages

| # | Stage | What "done" means |
|---|-------|-------------------|
| 0 | **Skeleton** | Tray app, single instance, draws behind the desktop icons. *(kept from v0)* |
| 1 | **Image to ASCII** | "Choose image..." in the tray menu; the image becomes a coloured ASCII wallpaper, drawn once. 0% CPU while still. Choice is remembered. |
| 2 | **Look options** | Character size, colour or monochrome, character set (classic / blocks / dense). |
| 3 | **Sway** | Optional gentle wave motion, like the image is underwater or in the wind. Low frame rate, low cost. |
| 4 | **Mouse reaction** | Optional: characters push away from / ripple around the cursor; only the area near the cursor is redrawn. |
| 5 | **Lightness pass** | Measure on a weak PC; pause under full-screen apps; keep CPU near zero. |
| 6 | **Polish & release** | Start with Windows, icon, README with GIFs, v1.0.0 release. |

## Rules

- Everything in English (code, UI, commits, docs).
- Small, meaningful commits, pushed often.
- Every option lives in the tray menu and is remembered.
- Stay minimal: only what each feature needs. Lightness first.

## Progress

- [x] 0 Skeleton
- [x] 1 Image to ASCII (18 KB exe, 0% CPU while still, ~3 MB working set)
- [x] 2 Look options (columns 80-320, Classic / Binary / Blocks / Dense, glow on/off)
- [x] 3 Sway (~1% CPU at 12 fps, characters never redrawn)
- [x] 4 Mouse reaction (Wind / Wake / Repel, on top of any motion, under 0.5% CPU while moving)
- [x] 5 Lightness pass (ported to C: ~20 MB to ~2 MB private memory, 1,100 lines of C# to ~690 lines of C)
- [ ] 6 Polish & release
