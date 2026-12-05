# Builds dist\Glyphscape.exe from one C file with GCC (MSYS2 UCRT64: https://www.msys2.org,
# then `pacman -S mingw-w64-ucrt-x86_64-gcc`). The result depends only on DLLs Windows ships.
#
#   powershell -ExecutionPolicy Bypass -File build.ps1

$ErrorActionPreference = 'Stop'
$gcc = (Get-Command gcc -ErrorAction SilentlyContinue).Source
if (-not $gcc) { $gcc = 'C:\msys64\ucrt64\bin\gcc.exe' }
if (-not (Test-Path $gcc)) { throw 'gcc not found (install MSYS2 UCRT64 gcc)' }

$dist = Join-Path $PSScriptRoot 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
$exe = Join-Path $dist 'Glyphscape.exe'

& $gcc -std=c11 -Os -s -municode -mwindows -Wall -fno-asynchronous-unwind-tables `
    -ffunction-sections -fdata-sections '-Wl,--gc-sections' `
    (Join-Path $PSScriptRoot 'src\glyphscape.c') -o $exe -lgdiplus -lcomdlg32
if ($LASTEXITCODE -ne 0) { throw 'compilation failed' }

Write-Host ("Built {0} ({1:N0} KB)" -f $exe, ((Get-Item $exe).Length / 1KB))
