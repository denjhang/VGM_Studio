#!/usr/bin/env bash
# csm-opn-check.sh —— YM2203 / YM3812 的 CSM 回归。
#
# 跑两件事，任何一件失败就退出非零：
#   1. 两个芯片的生成 + ymfm 渲染 + SpeechCheck 自检
#      （判据与 txt2vgm --check 是同一份 SpeechCheck.cpp）
#   2. 双核比对 --crosscheck：
#      · YM2203 —— ymfm 与 libvgm 两套独立实现逐段最强谐波必须一致
#      · YM3812 —— ymfm 必须出声、libvgm 必须静音
#        （后者是"libvgm 的 fmopl 不给 OPL 定时器计时"的直接证据；
#          哪天 libvgm 修好了，这条会失败并提醒更新 docs/CSM-OPN-OPL.md §3.2）
#
# 用法：bash cli/tools/csm-opn-check.sh [out_dir]
set -u

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="${1:-$ROOT/out/csm-opn/_check}"
BIN="$ROOT/cli/build/csm2203.exe"

export PATH="/d/msys64/mingw64/bin:$PATH"   # libz-1.dll 等运行时

if [[ ! -x "$BIN" ]]; then
  echo "error: $BIN 还没编译。先跑 ninja -C cli/build csm2203" >&2
  exit 1
fi
mkdir -p "$OUT"

fail=0
note() { printf '\n=== %s ===\n' "$*"; }

run() {
  local name="$1"; shift
  printf '\n--- %s ---\n' "$name"
  if ! "$BIN" "$@" -o "$OUT/$name.vgm" > "$OUT/$name.log" 2>&1; then
    echo "FAIL: $name"
    tail -25 "$OUT/$name.log"
    fail=1
  else
    grep -E "^    (opn|opl):|^level|RESULT|^  (OK|seg|FAIL)|ymfm rms" "$OUT/$name.log" \
      | sed 's/^/    /'
  fi
}

note "1/2 生成 + 自检（ymfm 渲染）"
run opn_vowels  --chip opn --say a,i,u,e,o --f0 110 --check
run opn_a       --chip opn --say a --f0 110 --check
run opn_music   --chip opn --say a --f0 110 --music --check
run opn_nosnap  --chip opn --say a --f0 110 --no-snap --check
run opl_vowels  --chip opl --say a,i,u --f0 110 --check

note "2/2 双核比对（ymfm vs libvgm）"
run opn_cross   --chip opn --say a,i,u,e,o --f0 110 --crosscheck
run opl_cross   --chip opl --say a,i,u --f0 110 --crosscheck

printf '\n'
if (( fail )); then
  echo "RESULT: FAILURES PRESENT"
  exit 1
fi
echo "RESULT: ALL PASS  (产物在 $OUT)"