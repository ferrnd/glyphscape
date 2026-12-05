<p align="center">
  <img src="src/glyphscape.png" width="112" alt="Glyphscape icon">
</p>

<h1 align="center">Glyphscape</h1>

<p align="center">
  Turn any picture into an ASCII wallpaper that lives behind your desktop icons.<br>
  Still, swaying, glitching, or rustling under your mouse. Tiny, native, and light on old PCs.
</p>

<p align="center">
  <img alt="Windows 7 to 11" src="https://img.shields.io/badge/Windows-7%20%E2%80%93%2011-0078D6">
  <img alt="Written in C" src="https://img.shields.io/badge/written%20in-C-555">
  <img alt="Size" src="https://img.shields.io/badge/exe-~120%20KB-6EF0A0">
  <img alt="MIT license" src="https://img.shields.io/badge/license-MIT-blue">
</p>

<p align="center">
  <img src="docs/screenshot.png" width="760" alt="The Glyphscape window, in a black Windows XP style: a terminal with a live preview of the ASCII wallpaper, the wallpaper library and the settings">
</p>

## Features

- **Any image becomes ASCII**: colours stay faithful to the original photo, with an optional glow
  behind each character.
- **Your wallpaper library**: drop pictures on the window or click *Add image*; click one to use it.
  Every image is copied into `%APPDATA%\Glyphscape\Library`, so it stays even if the original moves.
- **Live preview** in a little terminal, in a black Windows XP style window: every setting you click shows up right away, motion included.
- **Detail and style**: 80 to 320 columns; Classic, Binary, Blocks or Dense characters.
- **Motion**: Still, Sway, Wave, Wobble, Breathe or Glitch.
- **Cursor effects** on the bare desktop: *Wind* scatters letters like leaves, *Wake* leaves a soft trail
  like a boat on water, *Repel* pushes characters away like a lens.
- **Stays out of the way**: lives in the tray, starts with Windows if you want, and pauses completely
  while a game or video is full screen.

## Light by design

The ASCII image is drawn once. Motion only moves strips of that finished picture around, and cursor
effects repaint just the cells they touch. A still wallpaper costs no CPU at all, an animated one
around 1–2% on an old i5, and the app uses about 2 MB of memory with its window closed.

It is one C file using plain Win32 and GDI, and it needs nothing Windows doesn't already ship.

## Use

1. Run `Glyphscape.exe`.
2. Add a picture (drag it onto the window) and click it.
3. Pick columns, characters, motion and cursor effect. The preview shows the result.

Closing the window keeps the wallpaper running; click the tray icon to open it again.
Right-click the tray icon to turn the wallpaper off or quit.

## Build

With [MSYS2](https://www.msys2.org) and its 32-bit GCC (`pacman -S mingw-w64-i686-gcc`):

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

The result is `dist\Glyphscape.exe`, a 32-bit exe that runs on Windows 7, 8, 10 and 11, 32- or 64-bit.
The icon is drawn by `tools/make_icon.py` (Python with Pillow).

## Roadmap

See [PLAN.md](PLAN.md).

## License

[MIT](LICENSE)
