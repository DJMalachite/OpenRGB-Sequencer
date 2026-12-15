# Installs the built plugin for the current user. OpenRGB must be closed.
$dll = Join-Path $PSScriptRoot "release\OpenRGBSequencerPlugin.dll"
$dest = Join-Path $env:APPDATA "OpenRGB\plugins"
if (Get-Process OpenRGB -ErrorAction SilentlyContinue) { Write-Output "OpenRGB is running - close it first."; exit 1 }
if (-not (Test-Path $dll)) { Write-Output "Not built yet: $dll"; exit 1 }
New-Item -ItemType Directory -Force $dest | Out-Null
Copy-Item $dll (Join-Path $dest "OpenRGBSequencerPlugin.dll") -Force
Get-Item (Join-Path $dest "OpenRGBSequencerPlugin.dll") | Select-Object FullName, Length, LastWriteTime
