<#
.SYNOPSIS
  Build "Popcorn & Play Server.exe": the server as one Windows app with a tray icon.
  It carries the latest 3DS build (client/popcornplay.cia), so build that first
  (tools/build.ps1 cia). Output: dist/Popcorn & Play Server.exe
#>
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$py = "popcornplay-venv", "ctrtube-venv" | ForEach-Object { "$env:LOCALAPPDATA\$_\Scripts\python.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $py) { $py = "python" }
foreach ($f in "popcornplay.cia", "popcornplay.3dsx", "popcornplay.build.json") {
  if (-not (Test-Path "$root\client\$f")) { throw "client\$f is missing: run tools\build.ps1 cia first" }
}
& $py "$root\tools\brand\make_brand.py" softtube | Out-Null

$work = "$root\build\pyi"
$args = @(
  "-m", "PyInstaller", "--noconfirm", "--clean", "--onefile", "--windowed",
  "--name", "Popcorn & Play Server",
  "--icon", "$root\server\popcornplay\web\popcornplay.ico",
  "--distpath", "$root\dist", "--workpath", $work, "--specpath", $work,
  "--paths", "$root\server",
  "--add-data", "$root\server\popcornplay\web;popcornplay\web",
  "--add-data", "$root\client\popcornplay.cia;client",
  "--add-data", "$root\client\popcornplay.3dsx;client",
  "--add-data", "$root\client\popcornplay.build.json;client",
  "--collect-submodules", "uvicorn",
  "--collect-submodules", "popcornplay",
  "--collect-data", "yt_dlp_ejs",
  "--hidden-import", "pystray._win32",
  "--exclude-module", "tkinter", "--exclude-module", "pytest",
  "$root\server\popcornplay_app.py"
)
$ErrorActionPreference = "Continue"
& $py @args 2>&1 | Select-String -Pattern "ERROR|Building EXE|completed successfully" | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { Write-Error "PyInstaller failed"; exit 1 }
$exe = Get-Item "$root\dist\Popcorn & Play Server.exe"
"built $($exe.FullName) ($([math]::Round($exe.Length / 1MB)) MB)"
