$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$site = Join-Path $root "ai-video"
$port = if ($env:SMARTSYNC_VIDEO_PORT) { [int]$env:SMARTSYNC_VIDEO_PORT } else { 4175 }
$python = Join-Path $env:USERPROFILE ".platformio\penv\Scripts\python.exe"
if (-not (Test-Path $python)) { $python = "python" }
Write-Host "SmartSync AI video: http://127.0.0.1:$port/"
Write-Host "Press Ctrl+C to stop."
& $python -m http.server $port --bind 127.0.0.1 --directory $site
