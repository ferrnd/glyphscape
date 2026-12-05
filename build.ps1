# Builds dist\Glyphscape.exe with the C# compiler that ships with Windows
# (.NET Framework 4.x), so nothing needs to be installed.
#
#   powershell -ExecutionPolicy Bypass -File build.ps1

$ErrorActionPreference = 'Stop'
$csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework64\v4.0.30319\csc.exe'
if (-not (Test-Path $csc)) { $csc = Join-Path $env:WINDIR 'Microsoft.NET\Framework\v4.0.30319\csc.exe' }
if (-not (Test-Path $csc)) { throw 'csc.exe (.NET Framework 4.x) not found' }

$src = Join-Path $PSScriptRoot 'src'
$dist = Join-Path $PSScriptRoot 'dist'
New-Item -ItemType Directory -Force $dist | Out-Null
$exe = Join-Path $dist 'Glyphscape.exe'

# No WinForms/WPF on purpose: the app talks to Win32 directly to stay tiny in size and memory.
# System.Drawing (GDI+, part of Windows) is only used to decode the chosen image.
& $csc /nologo /codepage:65001 /optimize+ /unsafe /platform:anycpu /target:winexe "/out:$exe" /r:System.Drawing.dll `
    (Get-ChildItem $src -Recurse -Filter *.cs).FullName
if ($LASTEXITCODE -ne 0) { throw 'compilation failed' }

Write-Host ("Built {0} ({1:N0} KB)" -f $exe, ((Get-Item $exe).Length / 1KB))
