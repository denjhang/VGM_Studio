#!/usr/bin/env bash
# 新旧 A/B 对照表：把 out/speech/{v1,v2}/{noise,csm}/ 同一句文本的
# 时长、RMS、峰值、自检结果并排列出来。只读产物 + 调 wavcheck，不重新合成。
#
# 用法：bash cli/tools/ab_speech.sh
#       bash cli/tools/ab_speech.sh zh_nihaoshijie   # 只看一条
set -u

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$ROOT" || exit 1

NAMES="zh_nihaoshijie zh_hecheng en_hello en_sentence ja_konnichiwa ja_sentence mixed intro_zh intro_en intro_ja"
if [ $# -ge 1 ]; then NAMES="$1"; fi

vgm_secs() {  # $1 = .vgm
    python -c "
import struct,sys
d=open(sys.argv[1],'rb').read()
print('%.2f' % (struct.unpack('<I', d[0x18:0x1c])[0] / 44100.0))" "$1"
}

row() {  # $1=name $2=ver $3=mode
    local f="out/speech/$2/$3/$1"
    if [ ! -f "$f.wav" ]; then printf '%-9s ' '-'; return; fi
    local sec level result
    sec=$(vgm_secs "$f.vgm")
    level=$(./cli/build/wavcheck.exe "$f.wav" "$f.csv" 2>/dev/null | sed -n 's/^level    = peak \([0-9.-]*\) (\([0-9.-]*\) dBFS), rms \([0-9.-]*\) (\([0-9.-]*\) dBFS).*/rms \4/p')
    if ./cli/build/wavcheck.exe "$f.wav" "$f.csv" >/dev/null 2>&1; then result=PASS; else result=FAIL; fi
    printf '%-9s %-6s %-6s ' "$sec" "${level#rms }" "$result"
}

printf '\n%-17s | %19s | %19s | %19s | %19s\n' "" "v1 / noise" "v2 / noise" "v1 / csm" "v2 / csm"
printf '%-17s | %-19s | %-19s | %-19s | %-19s\n' "name" "sec  rmsdB  chk" "sec  rmsdB  chk" "sec  rmsdB  chk" "sec  rmsdB  chk"
for n in $NAMES; do
    printf '%-17s | ' "$n"
    row "$n" v1 noise; printf '| '
    row "$n" v2 noise; printf '| '
    row "$n" v1 csm;   printf '| '
    row "$n" v2 csm;   printf '\n'
done
echo
