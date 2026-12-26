param(
    [string]$Toolchain = 'D:\msys64\mingw64\bin',
    [int]$Jobs = 4
)
$ErrorActionPreference = 'Stop'
$src = (Resolve-Path "$PSScriptRoot/../refs/furnace").Path
$build = "$PSScriptRoot/build"
$originalPath = $env:PATH
try {
    $env:PATH = "$Toolchain;$originalPath"
    foreach ($path in 'extern/adpcm/bs_codec.c', 'extern/YM2414-LLE/opz_lle.c', 'extern/fmt/CMakeLists.txt') {
        if (!(Test-Path -LiteralPath "$src/$path")) {
            throw "Missing $path. In refs/furnace run git submodule update --init -- extern/adpcm extern/YM2414-LLE extern/fmt"
        }
    }
    $hostFile = ([IO.Path]::GetFullPath("$PSScriptRoot/host.cmake")).Replace('\','/')
    cmake -G Ninja -S $src -B $build "-DCMAKE_PROJECT_furnace_INCLUDE=$hostFile" `
        '-DCMAKE_POLICY_VERSION_MINIMUM=3.10' -DCMAKE_BUILD_TYPE=Release `
        '-DCMAKE_C_FLAGS_RELEASE=-O1 -DNDEBUG' '-DCMAKE_CXX_FLAGS_RELEASE=-O1 -DNDEBUG' `
        -DCONSOLE_SUBSYSTEM=ON -DBUILD_GUI=OFF -DWITH_JSON=OFF -DWITH_LOCALE=OFF `
        -DUSE_SDL2=OFF -DUSE_RTMIDI=OFF -DWITH_PORTAUDIO=OFF -DWITH_JACK=OFF `
        -DWITH_ASIO=OFF -DUSE_SNDFILE=ON -DWITH_OGG=OFF -DWITH_MPEG=OFF `
        -DUSE_BACKWARD=OFF -DSYSTEM_ZLIB=ON
    if ($LASTEXITCODE) { throw 'Furnace CMake configure failed' }
    cmake --build $build --target furnace --parallel $Jobs
    if ($LASTEXITCODE) { throw 'Furnace build failed' }
} finally {
    $env:PATH = $originalPath
}
