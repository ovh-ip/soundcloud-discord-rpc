$ErrorActionPreference = "Stop"
[Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12

$Repo = "ovh-ip/soundcloud-discord-rpc"
$ReleaseUrl = "https://github.com/$Repo/releases/latest/download/soundcloud-rpc-windows-x64.exe"
$InstallDir = Join-Path $env:LOCALAPPDATA "soundcloud-discord-rpc"
$ExePath = Join-Path $InstallDir "soundcloud-rpc.exe"
$StartupShortcut = Join-Path $env:APPDATA "Microsoft\Windows\Start Menu\Programs\Startup\SoundCloud RPC.lnk"

Write-Host "==> Installing SoundCloud Discord RPC (C++20)..." -ForegroundColor Cyan

# Stop existing instances (C++ and legacy Python)
Get-Process -Name "soundcloud-rpc" -ErrorAction SilentlyContinue | Stop-Process -Force -ErrorAction SilentlyContinue
Get-CimInstance Win32_Process -ErrorAction SilentlyContinue |
    Where-Object { $_.CommandLine -match 'soundcloud-discord-rpc[\\/]rpc\.py' -or $_.CommandLine -match '\brpc\.py\b' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Milliseconds 300

New-Item -ItemType Directory -Force -Path $InstallDir | Out-Null

$downloaded = $false
if ([Environment]::Is64BitOperatingSystem) {
    try {
        Write-Host "==> Downloading prebuilt binary from GitHub Releases..."
        Invoke-WebRequest -Uri $ReleaseUrl -OutFile $ExePath -UseBasicParsing
        if ((Test-Path $ExePath) -and ((Get-Item $ExePath).Length -gt 50000)) {
            & $ExePath --help *> $null
            if ($LASTEXITCODE -eq 0) {
                $downloaded = $true
            }
        }
    } catch {
        Write-Host "Prebuilt binary unavailable, falling back to building from source..." -ForegroundColor Yellow
    }
}

if (-not $downloaded) {
    $tmp = Join-Path $env:TEMP ("scrpc-build-" + [Guid]::NewGuid().ToString("N"))
    New-Item -ItemType Directory -Force -Path $tmp | Out-Null
    try {
        if (-not (Get-Command git -ErrorAction SilentlyContinue)) {
            throw "Neither prebuilt release download succeeded nor 'git' is installed."
        }
        if (-not (Get-Command cmake -ErrorAction SilentlyContinue)) {
            throw "'cmake' is required to build from source."
        }
        $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
        if (-not (Test-Path $vswhere)) {
            throw "Visual Studio Build Tools not found. Install VS Build Tools (C++ desktop) or wait for GitHub Release build."
        }
        $vsPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
        if (-not $vsPath) {
            throw "MSVC x64 C++ build tools not found."
        }
        $vcvars = Join-Path $vsPath "VC\Auxiliary\Build\vcvars64.bat"

        Write-Host "==> Cloning repository and building from source..."
        git clone --depth 1 "https://github.com/$Repo.git" "$tmp\src"
        $cmd = "`"$vcvars`" && cmake -S `"$tmp\src`" -B `"$tmp\build`" -DCMAKE_BUILD_TYPE=Release && cmake --build `"$tmp\build`" --config Release"
        cmd /c $cmd
        if ($LASTEXITCODE -ne 0) { throw "CMake build failed." }

        $builtExe = Get-ChildItem -Path "$tmp\build" -Filter "soundcloud-rpc.exe" -Recurse | Select-Object -First 1
        if (-not $builtExe) { throw "Built binary not found." }
        Copy-Item -Path $builtExe.FullName -Destination $ExePath -Force
    } finally {
        Remove-Item -Path $tmp -Recurse -Force -ErrorAction SilentlyContinue
    }
}

# Create Startup shortcut
$wsh = New-Object -ComObject WScript.Shell
$sc = $wsh.CreateShortcut($StartupShortcut)
$sc.TargetPath = $ExePath
$sc.Arguments = "--hidden"
$sc.WorkingDirectory = $InstallDir
$sc.Description = "SoundCloud Discord Rich Presence"
$sc.Save()

# Launch immediately in background
Start-Process -FilePath $ExePath -ArgumentList "--hidden" -WorkingDirectory $InstallDir -WindowStyle Hidden

Write-Host ""
Write-Host "Installed successfully!" -ForegroundColor Green
Write-Host "  Binary:   $ExePath"
Write-Host "  Startup:  $StartupShortcut"
Write-Host "  Logs/Cache: $InstallDir"
Write-Host "  Uninstall: irm https://raw.githubusercontent.com/$Repo/main/uninstall.ps1 | iex"
