# Glyphscape — Plan

One tiny native Windows exe (C#, built with the Windows-bundled `csc.exe`, no installers, no web)
that turns the desktop into a living ASCII world. Built one stage at a time; each stage ends
working, committed and pushed before the next one starts.

## Stages

| # | Stage | What "done" means |
|---|-------|-------------------|
| 0 | **Skeleton** | Repo, build script, empty tray app that starts/quits cleanly. |
| 1 | **Generative ASCII wallpaper** | Animated ASCII drawn *behind the desktop icons* (WorkerW). Noise-driven, seeded by time so it never repeats. Modes: ocean, fire, rain, life. Low CPU. |
| 2 | **Reactive wallpaper** | Animation reacts to CPU, RAM and system audio (music makes it pulse). |
| 3 | **Real sky** | Sun, moon and stars at their real positions for your time/location, computed offline. |
| 4 | **Terrarium** | Small glyph creatures that live, eat, breed and evolve on the wallpaper over days. |
| 5 | **Theme that follows the sun** | Auto light/dark mode and accent colour at sunrise/sunset. |
| 6 | **Cursor trail** | Transparent click-through overlay with ASCII particles following the mouse. |
| 7 | **Living taskbar** | Translucent taskbar with a subtle glow that shifts with time/active app. |
| 8 | **ASCII screensaver** | Captures the current screen and melts it into characters. |
| 9 | **Floating ASCII widget** | Minimal clock / CPU / network corner widget. |
| 10 | **Polish & release** | Settings in the tray menu, start with Windows, README with GIFs, v1.0.0 release. |

## Rules

- Everything in English (code, UI, commits, docs).
- Small, meaningful commits, pushed often.
- Each feature can be toggled on/off from the tray menu.
- Stay minimal: only what each feature needs.

## Progress

- [x] 0 Skeleton (9 KB exe, ~1.7 MB working set)
- [x] 1 Generative ASCII wallpaper (22 KB exe, ~1% CPU, ~5 MB working set)
- [x] 2 Reactive wallpaper (CPU = speed, RAM = density, music = brightness and beats)
- [ ] 3 Real sky
- [ ] 4 Terrarium
- [ ] 5 Theme that follows the sun
- [ ] 6 Cursor trail
- [ ] 7 Living taskbar
- [ ] 8 ASCII screensaver
- [ ] 9 Floating ASCII widget
- [ ] 10 Polish & release
