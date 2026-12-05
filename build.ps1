# Builds dist\Glyphscape.exe from one C file with 32-bit MinGW GCC (MSYS2: https://www.msys2.org,
# then `pacman -S mingw-w64-i686-gcc`). A 32-bit exe on the classic msvcrt.dll runs on every
# Windows from 7 to 11, 32- or 64-bit, and depends only on DLLs Windows ships.
#
#   powershell -ExecutionPolicy Bypass -File build.ps1

$ErrorActionPreference = 'Stop'
$gcc = 'C:\msys64\mingw32\bin\gcc.exe'
if (-not (Test-Path $gcc)) { throw 'gcc not found (install MSYS2, then: pacman -S mingw-w64-i686-gcc)' }
$env:PATH = (Split-Path $gcc) + ';' + $env:PATH  # gcc needs its own tools on PATH

$dist = Join-Path $PSScriptRoot 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
$exe = Join-Path $dist 'Glyphscape.exe'

& $gcc -std=c11 -Os -s -municode -mwindows -Wall -static-libgcc -D_WIN32_WINNT=0x0601 `
    -fno-asynchronous-unwind-tables -ffunction-sections -fdata-sections '-Wl,--gc-sections' `
    (Join-Path $PSScriptRoot 'src\glyphscape.c') -o $exe -lgdiplus -lcomdlg32
if ($LASTEXITCODE -ne 0) { throw 'compilation failed' }

Write-Host ("Built {0} ({1:N0} KB)" -f $exe, ((Get-Item $exe).Length / 1KB))
