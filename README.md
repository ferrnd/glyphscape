# Glyphscape

Turn any image into an ASCII wallpaper that lives behind your desktop icons — still, swaying,
or reacting to your mouse. A tiny native Windows app that stays out of your PC's way.

> Work in progress — see [PLAN.md](PLAN.md) for the roadmap.

## Build

One C file, no dependencies beyond what Windows ships. With [MSYS2](https://www.msys2.org)
(`pacman -S mingw-w64-ucrt-x86_64-gcc`):

```powershell
powershell -ExecutionPolicy Bypass -File build.ps1
```

The result is `dist\Glyphscape.exe` (~35 KB, ~2 MB of memory while running).

## License

MIT
