$ErrorActionPreference = "Stop"

$root = Split-Path -Parent $PSScriptRoot
$previewDir = Join-Path $root "preview"
$port = if ($env:SMARTSYNC_PREVIEW_PORT) { [int]$env:SMARTSYNC_PREVIEW_PORT } else { 4173 }
$python = Join-Path $env:USERPROFILE ".platformio\penv\Scripts\python.exe"

if (-not (Test-Path $python)) {
    $python = "python"
}

Write-Host "SmartSync UI preview: http://127.0.0.1:$port/"
Write-Host "Press Ctrl+C to stop."
& $python -m http.server $port --bind 127.0.0.1 --directory $previewDir
