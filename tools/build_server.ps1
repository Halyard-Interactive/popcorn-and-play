<#
.SYNOPSIS
  Build "SoftTube Server.exe": the server as one Windows app with a tray icon.
  It carries the latest 3DS build (client/ctrtube.cia), so build that first
  (tools/build.ps1 cia). Output: dist/SoftTube Server.exe
#>
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$py = Join-Path $env:LOCALAPPDATA "ctrtube-venv\Scripts\python.exe"
if (-not (Test-Path $py)) { $py = "python" }
foreach ($f in "ctrtube.cia", "ctrtube.3dsx", "ctrtube.build.json") {
  if (-not (Test-Path "$root\client\$f")) { throw "client\$f is missing: run tools\build.ps1 cia first" }
}
& $py "$root\tools\brand\make_brand.py" softtube | Out-Null

$work = "$root\build\pyi"
$args = @(
  "-m", "PyInstaller", "--noconfirm", "--clean", "--onefile", "--windowed",
  "--name", "SoftTube Server",
  "--icon", "$root\server\ctrtube\web\softtube.ico",
  "--distpath", "$root\dist", "--workpath", $work, "--specpath", $work,
  "--paths", "$root\server",
  "--add-data", "$root\server\ctrtube\web;ctrtube\web",
  "--add-data", "$root\client\ctrtube.cia;client",
  "--add-data", "$root\client\ctrtube.3dsx;client",
  "--add-data", "$root\client\ctrtube.build.json;client",
  "--collect-submodules", "uvicorn",
  "--collect-submodules", "ctrtube",
  "--collect-data", "yt_dlp_ejs",
  "--hidden-import", "pystray._win32",
  "--exclude-module", "tkinter", "--exclude-module", "pytest",
  "$root\server\ctrtube_app.py"
)
$ErrorActionPreference = "Continue"
& $py @args 2>&1 | Select-String -Pattern "ERROR|Building EXE|completed successfully" | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { Write-Error "PyInstaller failed"; exit 1 }
$exe = Get-Item "$root\dist\SoftTube Server.exe"
"built $($exe.FullName) ($([math]::Round($exe.Length / 1MB)) MB)"
