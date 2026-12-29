# Installs, checks and removes the built installer, with a made-up game folder. CI only: on a player's PC it would
# replace and then remove an installed mod.
#
# Usage: scripts/test-windows-installer.ps1 [-Installer <installer.msi>]
param([string]$Installer = "$PSScriptRoot/../zig-out/installer/en-US/stfc-community-mod-installer.msi")
$ErrorActionPreference = 'Stop'
if (-not $env:CI) { throw 'This test installs and removes the mod for the current user. Run it in CI only.' }

$installer = (Resolve-Path $Installer).Path
$root = Join-Path ([IO.Path]::GetTempPath()) "stfc installer test $PID"
$log = "$root\msi.log"
$settings = "$env:LOCALAPPDATA\Star Trek Fleet Command\launcher_settings.ini"

function Invoke-Msi([string]$Arguments, [int]$Expected = 0) {
  $code = (Start-Process msiexec "$Arguments /qn /l*v `"$log`"" -Wait -PassThru).ExitCode
  if ($code -ne $Expected) {
    Get-Content $log | Select-Object -Last 80 | Write-Host
    throw "msiexec $Arguments returned $code instead of $Expected"
  }
}
function Assert([bool]$Condition, [string]$What) {
  if (-not $Condition) { throw "Failed: $What" }
  Write-Host "ok: $What"
}
function New-Game([string]$Name) {
  $folder = "$root\$Name"
  New-Item -ItemType Directory $folder | Out-Null
  Set-Content "$folder\prime.exe" 'game'
  return $folder
}
function Test-Mod([string]$Folder) {
  $dll = "$Folder\version.dll"
  return (Test-Path $dll) -and (Get-FileHash $dll).Hash -eq (Get-FileHash "$PSScriptRoot/../zig-out/bin/version.dll").Hash
}

New-Item -ItemType Directory $root, (Split-Path $settings) -Force | Out-Null
try {
  Invoke-Msi "/i `"$installer`" INSTALLFOLDER=`"$root`"" 1603
  Assert (-not (Test-Path "$root\version.dll")) 'refuses a folder without prime.exe'

  $first = New-Game 'first game'
  Set-Content "$first\version.dll" 'copied by hand'
  Set-Content "$first\community_patch_settings.toml" 'mine'
  Set-Content $settings "[General]", "152033..GAME_PATH=$($first.Replace('\', '/'))/"
  Invoke-Msi "/i `"$installer`""
  Assert (Test-Mod $first) "finds the launcher's game folder and replaces a mod copied by hand"

  # The game moves, but repair and uninstall stay with the folder the mod is in.
  $second = New-Game 'second game'
  Set-Content $settings "[General]", "152033..GAME_PATH=$($second.Replace('\', '/'))/"
  Remove-Item "$first\version.dll"
  Invoke-Msi "/fa `"$installer`""
  Assert ((Test-Mod $first) -and -not (Test-Path "$second\version.dll")) 'repairs the mod where it is'

  Invoke-Msi "/x `"$installer`""
  Assert (-not (Test-Path "$first\version.dll")) 'uninstall removes the mod'
  Assert ((Test-Path "$first\prime.exe") -and (Get-Content "$first\community_patch_settings.toml") -eq 'mine') `
    'uninstall keeps the game and the settings'
} finally {
  Remove-Item $root, $settings -Recurse -Force -ErrorAction SilentlyContinue
}
