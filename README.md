<img src="src/glyphscape.png" width="96" alt="">

# Glyphscape

Turn any image into an ASCII wallpaper that lives behind your desktop icons — still, swaying,
or reacting to your mouse. A tiny native Windows app that stays out of your PC's way.

> Work in progress — see [PLAN.md](PLAN.md) for the roadmap.

## Use

Run `Glyphscape.exe`. The window keeps your wallpapers: add images and click one to use it.
Each one is copied into `%APPDATA%\Glyphscape\Library`, so it stays even if the original moves.
Next to the gallery are the settings: columns, characters, glow, motion, cursor effect and start
with Windows. Closing the window keeps the wallpaper running; the tray icon opens it again.

## Build

One C file, no dependencies beyond what Windows ships. With [MSYS2](https://www.msys2.org)
(`pacman -S mingw-w64-i686-gcc`):

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

The result is `dist\Glyphscape.exe` (~38 KB, ~2 MB of memory while running). It is a 32-bit exe that needs only DLLs Windows ships, so it runs on Windows 7, 8, 10 and 11, 32- or 64-bit.

## License

MIT
