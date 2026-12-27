param(
    [string]$MsysRoot = 'D:\msys64',
    [int]$Jobs = 6
)
$ErrorActionPreference = 'Stop'
$saved = @{}
foreach ($key in 'Path','EM_CACHE','EMCC_CORES','BINARYEN_CORES','PYTHONUTF8') {
    $saved[$key] = [Environment]::GetEnvironmentVariable($key)
}
Push-Location (Join-Path $PSScriptRoot '..')
try {
    $env:Path = "$MsysRoot\ucrt64\lib\emscripten;$MsysRoot\ucrt64\bin;$MsysRoot\mingw64\bin;$env:Path"
    $env:PYTHONUTF8 = '1'
    $env:EMCC_CORES = "$Jobs"
    # Avoid a Binaryen thread pool hang on MSYS2.
    $env:BINARYEN_CORES = '1'
    $env:EM_CACHE = "$MsysRoot\var\cache\vgm-studio-emscripten"
    $build = '.work/libvgm-wasm'
    New-Item -ItemType Directory -Force -Path $build | Out-Null
    emcc --use-port=zlib -c refs/libvgm/utils/MemoryLoader.c -o "$build/probe.o"
    if ($LASTEXITCODE) { throw 'Emscripten zlib setup failed' }
    # Emscripten provides iconv in libc.
    emcmake cmake -G Ninja -S refs/libvgm -B $build -DCMAKE_BUILD_TYPE=Release `
        "-DCMAKE_PROJECT_libvgmMain_INCLUDE=$((Resolve-Path cli/ensoniq/libvgm.cmake).Path)" `
        -DSNDEMU__ALL=ON -DREALLY_NEED_CXX14=ON -DBUILD_LIBAUDIO=OFF `
        -DBUILD_PLAYER=OFF -DBUILD_VGM2WAV=OFF -DUTIL_THREADING=OFF `
        -DUTIL_CHARCNV_ICONV=ON -DIconv_IS_BUILT_IN=ON -DIconv_LIBRARY:STRING=c `
        -DUSE_SANITIZERS=OFF "-DZLIB_INCLUDE_DIR=$env:EM_CACHE/sysroot/include" `
        "-DZLIB_LIBRARY=$env:EM_CACHE/sysroot/lib/wasm32-emscripten/libz.a"
    if ($LASTEXITCODE) { throw 'libvgm configuration failed' }
    cmake --build $build -j $Jobs
    if ($LASTEXITCODE) { throw 'libvgm compilation failed' }
    em++ -std=c++17 -O3 -Irefs/libvgm -DHAVE_STDINT_H -DVGM_LITTLE_ENDIAN `
        web/wasm_player.cpp "$build/bin/libvgm-player.a" "$build/bin/libvgm-emu.a" `
        "$build/bin/libvgm-utils.a" --use-port=zlib --no-entry -sMODULARIZE=1 `
        -sEXPORT_ES6=1 -sEXPORT_NAME=createLibVgm '-sENVIRONMENT=worker,node' `
        -sFILESYSTEM=0 -sALLOW_MEMORY_GROWTH=1 -sMAXIMUM_MEMORY=536870912 `
        -sDYNAMIC_EXECUTION=0 -sEMULATE_FUNCTION_POINTER_CASTS=1 `
        '-sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP16,UTF8ToString' `
        '-sEXPORTED_FUNCTIONS=_malloc,_free' -o "$build/libvgm.js"
    if ($LASTEXITCODE) { throw 'WebAssembly link failed' }
    Copy-Item "$build/libvgm.js","$build/libvgm.wasm" -Destination web -Force
} finally {
    Pop-Location
    foreach ($key in $saved.Keys) {
        [Environment]::SetEnvironmentVariable($key,$saved[$key])
    }
}
