@echo off
cd /d "%~dp0"
if exist build\cloudbox.exe (
  build\cloudbox.exe --open
) else (
  cloudbox.exe --open
)
if errorlevel 1 pause
