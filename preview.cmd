@echo off
cd /d "%~dp0"
powershell -ExecutionPolicy Bypass -File tools\preview.ps1
