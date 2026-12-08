<#
.SYNOPSIS
  Make a release: the 3DS app, the Windows app and latest.json, in dist/release.
  With -Publish, put them on GitHub as release v<version>. Every installed 3DS and PC then updates by itself.

  Before: set the version in client/Makefile and server/popcornplay/__init__.py, and write docs/whatsnew.md
  (the first line is the version; the first paragraph after it is shown on the 3DS, in a sentence or two).
.EXAMPLE
  .\tools\release.ps1             # build and check only
  .\tools\release.ps1 -Publish
#>
param([switch]$Publish, [switch]$SkipBuild)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$repo = "Halyard-Interactive/popcorn-and-play"
$out = "$root\dist\release"

$version = (Select-String -Path "$root\client\Makefile" -Pattern '^APP_VERSION\s*:=\s*(\S+)').Matches[0].Groups[1].Value
$server = (Select-String -Path "$root\server\popcornplay\__init__.py" -Pattern '^__version__ = "(.+)"').Matches[0].Groups[1].Value
if ($version -ne $server) { throw "The 3DS app is $version and the server ${server}: they're released together, with one version" }
$news = [IO.File]::ReadAllText("$root\docs\whatsnew.md") -replace "`r", ""
$first, $rest = $news -split "`n", 2
if ($first.Trim("# ").Trim() -ne $version) { throw "docs/whatsnew.md is about '$($first.Trim('# '))', not $version" }
$short = (($rest.Trim() -split "`n`n")[0] -replace "`n", " ").Trim()
if ($short.Length -gt 190) { throw "The first paragraph of docs/whatsnew.md is $($short.Length) characters; the 3DS has room for 190" }

if (-not $SkipBuild) {
  & "$root\tools\build.ps1" clean | Out-Null   # nothing left over from a test build's settings
  & "$root\tools\build.ps1" cia -NoBeacon  # nothing about this PC in what's handed out
  if ($LASTEXITCODE -ne 0) { throw "the 3DS app didn't build" }
  & "$root\tools\build_server.ps1"
  if ($LASTEXITCODE -ne 0) { throw "the Windows app didn't build" }
}
if (Test-Path $out) { Remove-Item $out -Recurse -Force }
New-Item -ItemType Directory -Force $out | Out-Null
Copy-Item "$root\client\popcornplay.cia" "$out\PopcornPlay.cia"
Copy-Item "$root\dist\PopcornPlayServer.exe" "$out\PopcornPlayServer.exe"
$build = (Get-Content "$root\client\popcornplay.build.json" -Raw | ConvertFrom-Json)
if ($build.version -ne $version) { throw "client/popcornplay.cia is version $($build.version): build it again" }

function Get-Entry([string]$name) {
  $f = Get-Item "$out\$name"
  [ordered]@{ file = $name; size = $f.Length; sha256 = (Get-FileHash $f.FullName -Algorithm SHA256).Hash.ToLower() }
}
$app = Get-Entry "PopcornPlay.cia"
$app["build"] = [int64]$build.build
$latest = [ordered]@{ version = $version; tag = "v$version"; notes = $short; app = $app; server = (Get-Entry "PopcornPlayServer.exe") }
[IO.File]::WriteAllText("$out\latest.json", ($latest | ConvertTo-Json -Depth 4))
Get-ChildItem $out | ForEach-Object { "{0,-24} {1,8:n1} MB" -f $_.Name, ($_.Length / 1MB) }

# What's handed out must say nothing about the PC it was made on.
$py = "popcornplay-venv", "ctrtube-venv" | ForEach-Object { "$env:LOCALAPPDATA\$_\Scripts\python.exe" } | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $py) { $py = "python" }
& $py "$root\tools\check_release.py" $out
if ($LASTEXITCODE -ne 0) { throw "the release holds something private" }

if ($Publish) {
  $gh = (Get-Command gh -ErrorAction SilentlyContinue).Source
  if (-not $gh) { $gh = "C:\Program Files\GitHub CLI\gh.exe" }
  if (-not $env:GH_CONFIG_DIR -and (Test-Path "$env:USERPROFILE\.config\gh")) { $env:GH_CONFIG_DIR = "$env:USERPROFILE\.config\gh" }
  $notes = "$out\..\release-notes.md"
  [IO.File]::WriteAllText($notes, $rest.Trim() + "`n")
  & $gh release create "v$version" "$out\PopcornPlay.cia" "$out\PopcornPlayServer.exe" "$out\latest.json" -R $repo --title "Popcorn & Play $version" --notes-file $notes --latest
  if ($LASTEXITCODE -ne 0) { throw "GitHub didn't take the release" }
  "published v$version"
}
