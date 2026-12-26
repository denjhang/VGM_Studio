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
        throw "端口 8732 的服务没有返回 VGM Studio 曲目列表，请检查端口占用和 vgm 曲库。"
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
            throw "缺少 studio.exe 或 vgm2json.exe。请先准备 MSYS2 MinGW64 的 CMake、Ninja、libvgm 和 espeak-ng 构建依赖，见 README.md。"
        }
        Write-Warning "构建环境不完整，将使用现有引擎。"
        return
    }
    if (!(Test-Path -LiteralPath 'cli\build\build.ninja')) {
        & $cmake.Source -S cli -B cli/build -G Ninja -DCMAKE_BUILD_TYPE=Release
        if ($LASTEXITCODE -ne 0) { throw "CMake 配置失败，请查看上方依赖检查结果。" }
    }
    # Ask Ninja about the entire dependency graph, including shared headers.
    $plan = & $ninja.Source -C cli/build -n studio vgm2json
    if ($LASTEXITCODE -eq 0 -and $plan -contains 'ninja: no work to do.') { return }
    Write-Host '正在构建或更新 VGM Studio 引擎…'
    & $cmake.Source --build cli/build --target studio vgm2json --parallel 4
    if ($LASTEXITCODE -ne 0) { throw "构建引擎失败，请查看上方编译信息。" }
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
        Write-Host "VGM Studio 已在运行 $url"
        if (!$NoBrowser) { Start-Process -FilePath $url }
    } else {
        if (!$python) { throw "请安装 Python 3 并将 python.exe 或 py.exe 加入 PATH。" }
        if (!(Test-Path -LiteralPath 'web\server.py')) { throw "未找到 web\server.py。请从完整的 VGM Studio 工程目录启动。" }
        $pythonArgs += @('-B', 'web/server.py')
        if (!$NoBrowser) { $pythonArgs += '--open' }
        Write-Host "即将启动 $url   使用期间请保留此窗口，按 Ctrl+C 可停止服务。"
        & $python.Source @pythonArgs
        if ($LASTEXITCODE -ne 0) {
            throw "本地服务未能正常运行。请检查上方错误及端口 8732 的占用情况。"
        }
    }
} catch {
    Write-Host "VGM Studio 启动失败。$($_.Exception.Message)" -ForegroundColor Red
    exit 1
} finally {
    Pop-Location
}
