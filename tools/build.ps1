<#
.SYNOPSIS
  Build the 3DS client from a normal PowerShell window.
.EXAMPLE
  .\tools\build.ps1            # popcornplay.3dsx
  .\tools\build.ps1 cia        # popcornplay.cia as well; installed apps pick it up as an update
  .\tools\build.ps1 clean
#>
param([string]$Target = "all", [switch]$NoBeacon, [string]$UpdateTest = "")
$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$bash = "C:\devkitPro\msys2\usr\bin\bash.exe"
if (-not (Test-Path $bash)) { throw "devkitPro not found at C:\devkitPro. Install it first (see README)." }

# Generated assets: atlas, fonts, sounds, icon and banner, the app's pictures.
$py = "popcornplay-venv", "ctrtube-venv" | ForEach-Object { "$env:LOCALAPPDATA\$_\Scripts\python.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $py) { $py = "python" }
if ($Target -ne "clean") {
  & $py "$root\tools\make_atlas.py"
  & $py "$root\tools\make_font.py"
  & $py "$root\tools\import_sounds.py" | Out-Null
  & $py "$root\tools\brand\make_brand.py"
}

# Build number: the build time as yyMMddHHmm (grows with every build; fits 32 bits).
# version.c is touched so it is recompiled with the new number every build.
$build = [int64](Get-Date -Format "yyMMddHHmm")
(Get-Item "$root\client\source\version.c").LastWriteTime = Get-Date

# devkitPro's make runs inside its MSYS2 shell; give it a POSIX path.
$client = (Join-Path $root "client") -replace '\\', '/'
$client = '/' + $client.Substring(0, 1).ToLower() + $client.Substring(2)
$makerom = ((Get-ChildItem "$root\tools\bin\makerom" -Recurse -Filter makerom.exe -ErrorAction SilentlyContinue | Select-Object -First 1).FullName) -replace '\\', '/'
$banner = ((Get-ChildItem "$root\tools\bin\bannertool" -Recurse -Filter bannertool.exe -ErrorAction SilentlyContinue | Select-Object -First 1).FullName) -replace '\\', '/'
$extra = " APP_BUILD=$build"
# Where the 3DS looks up this PC's internet address when it's away from home (server/popcornplay/beacon.py).
# Kept outside the repo; builds for sharing leave it out with -NoBeacon (tools/release.ps1 does).
$beaconFile = Join-Path $env:USERPROFILE ".config\softtube\beacon_url.txt"
if (-not $NoBeacon -and (Test-Path $beaconFile)) {
  $beacon = (Get-Content $beaconFile -Raw).Trim()
  if ($beacon -match '^https://gist\.githubusercontent\.com/[\w.-]+/[0-9a-f]+/raw/softtube\.json$') { $extra += " BEACON_URL='$beacon'" }
}
if ($UpdateTest) { $extra += " UPDATE_TEST='$UpdateTest'" }
if ($makerom) { $extra += " MAKEROM='$makerom'" }
if ($banner) { $extra += " BANNERTOOL='$banner'" }

# Compiler warnings arrive on stderr; don't let PowerShell 5.1 treat them as fatal.
$ErrorActionPreference = "Continue"
& $bash -lc "cd '$client' && make -j4 $Target$extra" 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { Write-Error "build failed"; exit 1 }

if ($Target -eq "cia") {
  # Catch what emulators can't: a .cia the HOME Menu would refuse to launch.
  # A failed check leaves the previous build on offer.
  & $py "$root\tools\check_cia.py" "$root\client\popcornplay.cia"
  if ($LASTEXITCODE -ne 0) { Write-Error "popcornplay.cia failed its checks; not offered as an update"; exit 1 }
  # Keep this build's symbols: crash dumps from the console name addresses in it.
  New-Item -ItemType Directory -Force "$root\client\elf" | Out-Null
  Copy-Item "$root\client\popcornplay.elf" "$root\client\elf\$build.elf"
  # The server offers this build to installed apps (see server/popcornplay/routes/update.py).
  $version = (Select-String -Path "$root\client\Makefile" -Pattern '^APP_VERSION\s*:=\s*(\S+)').Matches[0].Groups[1].Value
  $info = @{ version = $version; build = $build } | ConvertTo-Json -Compress
  [IO.File]::WriteAllText("$root\client\popcornplay.build.json", $info)
  "build $build ($version) is now offered as an update"
}
