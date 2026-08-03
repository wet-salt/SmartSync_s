$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$showcaseDir = Join-Path $root "showcase"
$port = if ($env:SMARTSYNC_SHOWCASE_PORT) { [int]$env:SMARTSYNC_SHOWCASE_PORT } else { 4174 }
$python = Join-Path $env:USERPROFILE ".platformio\penv\Scripts\python.exe"

if (-not (Test-Path $python)) {
    $python = "python"
}

Write-Host "SmartSync competition showcase: http://127.0.0.1:$port/"
Write-Host "Press Ctrl+C to stop."
& $python -m http.server $port --bind 127.0.0.1 --directory $showcaseDir
