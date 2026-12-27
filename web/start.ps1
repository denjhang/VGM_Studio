[CmdletBinding()]
param([switch]$NoBrowser)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$url = 'http://127.0.0.1:8732/'

function Test-StudioRunning {
    try {
        $songs = Invoke-RestMethod -Uri "${url}api/songs" -TimeoutSec 2 -MaximumRedirection 0
    } catch {
        return $false
    }
    if ($songs.Count -lt 1 -or !$songs[0].id -or !$songs[0].album -or !$songs[0].name) {
        throw "No song list on port 8732. Check the port and the vgm library."
    }
    return $true
}

function Update-StudioTools {
    $missing = !(Test-Path -LiteralPath 'cli\build\studio.exe') -or
               !(Test-Path -LiteralPath 'cli\build\vgm2json.exe')
    $cmake = Get-Command cmake.exe -ErrorAction SilentlyContinue
    $ninja = Get-Command ninja.exe -ErrorAction SilentlyContinue
    if (!$cmake -or !$ninja -or !(Test-Path -LiteralPath 'refs\libvgm\build\libvgmConfig.cmake') -or
        !(Test-Path -LiteralPath 'refs\espeak-ng\build\src\libespeak-ng\libespeak-ng.a')) {
        if ($missing) {
            throw "Missing studio.exe or vgm2json.exe. See README.md for MSYS2 MinGW64, CMake, Ninja, libvgm and espeak-ng dependencies."
        }
        Write-Host "Using the prebuilt VGM Studio engine."
        return
    }
    if (!(Test-Path -LiteralPath 'cli\build\build.ninja')) {
        & $cmake.Source -S cli -B cli/build -G Ninja -DCMAKE_BUILD_TYPE=Release
        if ($LASTEXITCODE -ne 0) { throw "CMake configuration failed. Check dependencies above." }
    }
    # Ask Ninja about the entire dependency graph, including shared headers.
    $plan = & $ninja.Source -C cli/build -n studio vgm2json live_trace logtrace
    if ($LASTEXITCODE -eq 0 -and $plan -contains 'ninja: no work to do.') { return }
    Write-Host 'Building the VGM Studio engine...'
    & $cmake.Source --build cli/build --target studio vgm2json live_trace logtrace --parallel 4
    if ($LASTEXITCODE -ne 0) { throw "Engine build failed. Check the build log above." }
}

Push-Location -LiteralPath $root
try {
    # Resolve Python first. Prepending MinGW later supplies the native runtime DLLs.
    $python = Get-Command python.exe -ErrorAction SilentlyContinue |
        Where-Object { $_.Source -notlike '*\WindowsApps\*' } | Select-Object -First 1
    $pythonArgs = @()
    if (!$python) {
        $python = Get-Command py.exe -ErrorAction SilentlyContinue
        $pythonArgs += '-3'
    }
    $env:Path = "D:\msys64\mingw64\bin;$env:Path"
    Update-StudioTools
    if (Test-StudioRunning) {
        Write-Host "VGM Studio is running at $url"
        if (!$NoBrowser) { Start-Process -FilePath $url }
    } else {
        if (!$python) { throw "Install Python 3 and add python.exe or py.exe to PATH." }
        if (!(Test-Path -LiteralPath 'web\server.py')) { throw "Missing web\server.py. Start from the VGM Studio project directory." }
        $pythonArgs += @('-B', 'web/server.py')
        if (!$NoBrowser) { $pythonArgs += '--open' }
        Write-Host "Starting $url   Keep this window open. Press Ctrl+C to stop."
        & $python.Source @pythonArgs
        if ($LASTEXITCODE -ne 0) {
            throw "Local server failed. Check the errors above and port 8732."
        }
    }
} catch {
    Write-Host "VGM Studio failed to start. $($_.Exception.Message)" -ForegroundColor Red
    exit 1
} finally {
    Pop-Location
}
