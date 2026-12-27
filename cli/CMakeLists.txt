# VGM Studio CLI —— 独立工程
#
# 只依赖 libvgm（已编出的三个 .a）与 nlohmann/json。
# 不与 0x808 共用源码树、不链它的 engine/gui（RULES.md F6/F7/F8）。
#
# 构建：
#   cmake -S cli -B cli/build -G Ninja -DCMAKE_BUILD_TYPE=Release
#   ninja -C cli/build

cmake_minimum_required(VERSION 3.20)
project(vgmstudio_cli LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# ── libvgm ────────────────────────────────────────────────────────────────────
# 外部参考工程统一放在 refs/ 下（各自带 .git，不进本仓库的版本控制）。
set(VGMSTUDIO_LIBVGM_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../refs/libvgm/build")
if(NOT EXISTS "${VGMSTUDIO_LIBVGM_DIR}/libvgmConfig.cmake")
    message(FATAL_ERROR
        "libvgm 还没编译。先跑：\n"
        "  cmake -S refs/libvgm -B refs/libvgm/build -G Ninja -DCMAKE_BUILD_TYPE=Release "
        "-DBUILD_LIBAUDIO=OFF -DBUILD_PLAYER=OFF -DBUILD_VGM2WAV=ON -DUSE_SANITIZERS=OFF\n"
        "（BUILD_PLAYER 必须 OFF：player.cpp 会要 WavWrt_SetFileName）")
endif()
find_package(libvgm CONFIG REQUIRED PATHS "${VGMSTUDIO_LIBVGM_DIR}" NO_DEFAULT_PATH)

# ── nlohmann/json ─────────────────────────────────────────────────────────────
find_package(nlohmann_json CONFIG REQUIRED)

# ── Furnace 的 .fui 读写（直接复制 instrument.cpp，不自写解析器）──────────────
# GPL-2.0+：链进来意味着本工程整体按 GPL-2.0+ 分发，见 third_party/furnace/README.md
set(FURNACE_VENDOR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/furnace)
add_library(furnace_fui STATIC
    ${FURNACE_VENDOR}/src/engine/instrument.cpp
    ${FURNACE_VENDOR}/src/engine/safeReader.cpp
    ${FURNACE_VENDOR}/src/engine/safeWriter.cpp
    ${FURNACE_VENDOR}/stubs.cpp
)
target_include_directories(furnace_fui PUBLIC
    ${FURNACE_VENDOR}/src
    ${FURNACE_VENDOR}/src/engine
)
target_include_directories(furnace_fui PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fmt/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/sndfile/include
)
target_compile_definitions(furnace_fui PRIVATE FMT_HEADER_ONLY HAVE_SNDFILE)
target_compile_options(furnace_fui PRIVATE -w)   # 第三方代码不报警告

# ── 共用库 ────────────────────────────────────────────────────────────────────
add_library(vgmcore STATIC
    src/RegStream.h
    src/AnalyzerYm2151.h
    src/NoteSplitter.h
    src/NoteSplitter.cpp
    src/Document.h
    src/Document.cpp
    src/VgmImportPlayer.h
    src/VgmImportPlayer.cpp
    src/Importer.h
    src/Importer.cpp
    src/VgmRebuild.h
    src/VgmRebuild.cpp
    src/FmVoice.h
    src/FmVoice.cpp
    src/Opm2Opll.h
    src/Opm2Opll.cpp
    src/PreviewVgm.h
    src/PreviewVgm.cpp
    src/FuiVoice.h
    src/FuiVoice.cpp
    src/FurFile.h
    src/FurFile.cpp
    src/InstrumentLibrary.h
    src/InstrumentLibrary.cpp
    src/MacroEngine.h
    src/MacroEngine.cpp
)
target_include_directories(vgmcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(vgmcore PUBLIC libvgm::vgm-player nlohmann_json::nlohmann_json)
# .fur 是 zlib 压缩的（furnace fileOpsCommon.cpp:49-140 同款解压）
find_package(ZLIB REQUIRED)
target_link_libraries(vgmcore PUBLIC ZLIB::ZLIB)
# vgmcore 里的 FuiVoice.cpp 需要 Furnace 的头文件（furnace_fui 在后面定义，
# 所以这里用 target_link_libraries 的延迟求值特性：直接写库名也可以，Ninja 会排好序）
# FuiVoice.cpp 会 include furnace 的 instrument.h → fixedQueue.h → ta-log.h → fmt/printf.h，
# 所以 vgmcore 也要拿到 fmt 头和 FMT_HEADER_ONLY；furnace 的实现符号在 furnace_fui 里。
target_include_directories(vgmcore PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/furnace/src
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/furnace/src/engine
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fmt/include
)
target_compile_definitions(vgmcore PUBLIC FMT_HEADER_ONLY)
target_link_libraries(vgmcore PUBLIC furnace_fui)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(vgmcore PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()

# ── MIDI 库（直接复制自 Denjhang_Music_Player_v16/midifile，Craig Sapp smf）────
add_library(midifile STATIC
    third_party/midifile/src/Binasc.cpp
    third_party/midifile/src/MidiEvent.cpp
    third_party/midifile/src/MidiEventList.cpp
    third_party/midifile/src/MidiFile.cpp
    third_party/midifile/src/MidiMessage.cpp
    third_party/midifile/src/Options.cpp
)
target_include_directories(midifile PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/midifile/include)

# ── 每个业务一个可执行程序 ────────────────────────────────────────────────────
foreach(tool vgminfo vgm2json jsondump json2vgm vgmroundtrip opm2opll)
    add_executable(${tool} src/cli/${tool}.cpp)
    target_link_libraries(${tool} PRIVATE vgmcore)
endforeach()

add_executable(json2mid src/cli/json2mid.cpp)
target_link_libraries(json2mid PRIVATE vgmcore midifile)

add_executable(fuitool src/cli/fuitool.cpp)
target_link_libraries(fuitool PRIVATE vgmcore furnace_fui)

# CX5M CSM 语音：ROM 音素表 → YM2151 CSM VGM。只用标准库，不链 vgmcore。
add_executable(csm2vgm src/cli/csm2vgm.cpp)

# ── ymfm（BSD-3）────────────────────────────────────────────────────────────
# 原样复制的 Yamaha FM 逐周期模型。只有它实现了 OPL 的定时器链路，
# 所以 OPL2 的 CSM 只有这条路径能渲染（libvgm 的 fmopl 不给定时器计时）。
# 见 cli/third_party/ymfm/README.md 与 docs/CSM-OPN-OPL.md §3。
set(YMFM_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ymfm)
add_library(ymfm_emu STATIC
    ${YMFM_DIR}/ymfm_opl.cpp
    ${YMFM_DIR}/ymfm_opm.cpp
    ${YMFM_DIR}/ymfm_opn.cpp
    ${YMFM_DIR}/ymfm_misc.cpp
    ${YMFM_DIR}/ymfm_adpcm.cpp
    ${YMFM_DIR}/ymfm_pcm.cpp
    ${YMFM_DIR}/ymfm_ssg.cpp
)
target_include_directories(ymfm_emu PUBLIC ${YMFM_DIR})
target_compile_options(ymfm_emu PRIVATE -w)   # 第三方代码不报警告

# ── 语音：espeak-ng 静态库 + 自检 + 进程内渲染 + txt2vgm ─────────────────────
#
# ★ 直链 libespeak-ng 的**静态库**：音素串、停顿时长、语调类型都在进程内拿到，
#   不再 system() 调 espeak-ng.exe + 临时 .bat / 临时 txt。
#   静态库来自 docs/ESPEAK-CSM-PIPELINE.md §10 的 cmake 构建（BUILD_SHARED_LIBS=OFF）。
set(ESPEAK_BUILD "${CMAKE_CURRENT_SOURCE_DIR}/../refs/espeak-ng/build")
set(ESPEAK_LIB "${ESPEAK_BUILD}/src/libespeak-ng/libespeak-ng.a")
set(ESPEAK_UCD "${ESPEAK_BUILD}/src/ucd-tools/libucd.a")
if(NOT EXISTS "${ESPEAK_LIB}")
    message(FATAL_ERROR
        "libespeak-ng.a 还没编译。先跑：\n"
        "  cd refs/espeak-ng && cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release "
        "-DBUILD_SHARED_LIBS=OFF && ninja -C build\n"
        "（详见 docs/ESPEAK-CSM-PIPELINE.md §10）")
endif()

add_library(espeak_static STATIC IMPORTED)
set_target_properties(espeak_static PROPERTIES
    IMPORTED_LOCATION "${ESPEAK_LIB}"
    INTERFACE_INCLUDE_DIRECTORIES "${CMAKE_CURRENT_SOURCE_DIR}/../refs/espeak-ng/src/include"
    # 静态库要把 ESPEAK_API 展开成 dllexport 才能链到符号（否则是 dllimport）
    INTERFACE_COMPILE_DEFINITIONS "LIBESPEAK_NG_EXPORT=1"
)

add_library(ucd_static STATIC IMPORTED)
set_target_properties(ucd_static PROPERTIES IMPORTED_LOCATION "${ESPEAK_UCD}")

# SpeechCheck：CSM 语音 WAV 的验收判据（wavcheck 与 txt2vgm --check 共用一份）
add_library(speechcheck STATIC src/cli/SpeechCheck.cpp)
target_include_directories(speechcheck PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)

# VgmRender：libvgm 的 VGMPlayer + PlayerA，把内存 VGM 渲成 16bit 立体声 PCM
add_library(vgmrender STATIC src/cli/VgmRender.cpp)
target_include_directories(vgmrender PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)
target_link_libraries(vgmrender PUBLIC libvgm::vgm-player libvgm::vgm-utils)

add_executable(studio src/cli/studio.cpp src/cli/StudioArrange.cpp src/cli/StudioPlay.cpp)
target_link_libraries(studio PRIVATE vgmcore vgmrender ymfm_emu)
add_executable(live_trace ../web/live_trace.cpp)
add_executable(logtrace ../web/logtrace.cpp)
target_link_libraries(logtrace PRIVATE libvgm::vgm-player libvgm::vgm-utils)
add_executable(test_ensoniq EXCLUDE_FROM_ALL ensoniq/test_device.cpp)
target_link_libraries(test_ensoniq PRIVATE libvgm::vgm-emu)
target_link_libraries(live_trace PRIVATE libvgm::vgm-player libvgm::vgm-utils)

# YmfmRender：ymfm 版渲染。libvgm 不给 OPL 定时器计时，所以 OPL2 的 CSM
# 只有这条路径能渲染（YM2203 两条路都行，用它对 libvgm 做交叉验证）。
add_library(ymfmrender STATIC src/cli/YmfmRender.cpp)
target_include_directories(ymfmrender PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)
target_link_libraries(ymfmrender PUBLIC ymfm_emu)

# CSM → OPN(YM2203) / OPL2(YM3812)：元音共振峰直接写成 VGM，不读 ROM。
# 两条路径的寄存器约束与实测见 docs/CSM-OPN-OPL.md。
# --wav / --check 默认走 ymfmrender（OPL 只能靠它），判据复用 speechcheck。
# 另外链 vgmrender 是为了 --render libvgm 的交叉验证：YM2203 两条核都能出声，
# 用两份独立实现渲染同一份 VGM 才算把结论钉死（见 docs/CSM-OPN-OPL.md §1.6）。
add_executable(csm2203 src/cli/csm2203.cpp)
target_include_directories(csm2203 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)
target_link_libraries(csm2203 PRIVATE speechcheck ymfmrender vgmrender)

# 文本 → CSM VGM 的完整合成器（进程内音素化 + 进程内渲染 + 自检）
add_executable(txt2vgm src/cli/txt2vgm.cpp)
target_include_directories(txt2vgm PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)
target_link_libraries(txt2vgm PRIVATE speechcheck vgmrender ymfmrender espeak_static ucd_static)
if(WIN32)
    target_link_libraries(txt2vgm PRIVATE kernel32 user32 gdi32 winspool shell32 ole32
        oleaut32 uuid comdlg32 advapi32)
endif()

# 独立播放器：任意单芯片 VGM → WAV。存在的理由只有一句 —— **很多播放器不支持
# OPL 的 CSM**（libvgm 系的 fmopl 不跑 OPL 定时器，回放恒静音），所以 OPL 的产物
# 必须自带渲染。YM2151 / YM2203 / YM3812 走同一条 ymfm 路径。
add_executable(vgm2wav_ymfm src/cli/vgm2wav_ymfm.cpp)
target_include_directories(vgm2wav_ymfm PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)
target_link_libraries(vgm2wav_ymfm PRIVATE ymfmrender vgmrender)

# WAV 有效性自检（命令行外壳；判据在 speechcheck 里，与 txt2vgm --check 同一份）
add_executable(wavcheck src/cli/wavcheck.cpp)
target_include_directories(wavcheck PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)
target_link_libraries(wavcheck PRIVATE speechcheck)

# espeak-ng 已编译语音数据（phontab/phonindex/phondata）→ 音素表 + 帧序列 CSV。
add_executable(espk_dump src/cli/espk_dump.cpp)

# 旧版入口（保留：README/历史脚本仍引用 phoneme2csm。
# ★ v2 的源码不再复制一份，直接复用 txt2vgm.cpp —— 它们是同一个程序，
#   phoneme2csm 只是把旧的 --lang 参数映射到 --voice。
add_executable(phoneme2csm src/cli/txt2vgm.cpp)
target_include_directories(phoneme2csm PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/cli)
target_compile_definitions(phoneme2csm PRIVATE TXT2VGM_COMPAT_NAME=1)
target_link_libraries(phoneme2csm PRIVATE speechcheck vgmrender ymfmrender espeak_static ucd_static)
if(WIN32)
    target_link_libraries(phoneme2csm PRIVATE kernel32 user32 gdi32 winspool shell32 ole32
        oleaut32 uuid comdlg32 advapi32)
endif()

# 宏引擎单元测试（纯内存，无外部文件）
add_executable(macro_test tests/macro_engine_test.cpp)
target_link_libraries(macro_test PRIVATE vgmcore furnace_fui)
