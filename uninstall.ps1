$ErrorActionPreference = "SilentlyContinue"
$InstallDir = Join-Path $env:LOCALAPPDATA "soundcloud-discord-rpc"
$StartupShortcut = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\Startup\SoundCloud RPC.lnk"

Get-Process -Name "soundcloud-rpc" | Stop-Process -Force
Start-Sleep -Milliseconds 300
if (Test-Path $StartupShortcut) { Remove-Item $StartupShortcut -Force }
if (Test-Path $InstallDir) { Remove-Item $InstallDir -Recurse -Force }
Write-Host "SoundCloud Discord RPC uninstalled." -ForegroundColor Green
