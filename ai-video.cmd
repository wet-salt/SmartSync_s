@echo off
cd /d "%~dp0"
powershell -ExecutionPolicy Bypass -File tools\ai-video.ps1
