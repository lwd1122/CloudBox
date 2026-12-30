param([string]$Python="python")
$ErrorActionPreference="Stop"
Set-Location $PSScriptRoot
New-Item -ItemType Directory -Force build | Out-Null
& $Python scripts/embed.py build/assets.h
if($LASTEXITCODE){throw 'Web packaging failed'}
$files=(Get-ChildItem src/*.c).FullName
gcc -std=c11 -O2 -Wall -Wextra -Wpedantic -Ibuild $files -static -s -o build/cloudbox.exe -lsqlite3 -lcrypto -lwinpthread -lws2_32 -lcrypt32 -lbcrypt -lshell32 -ladvapi32 -luser32
if($LASTEXITCODE){throw 'Compilation failed'}
Write-Host 'Built build/cloudbox.exe'
