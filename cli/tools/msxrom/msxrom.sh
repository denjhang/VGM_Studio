#!/bin/bash
# Ghidra headless runner tuned for MSX cartridge ROMs (raw binary, Z80).
#
# Usage:
#   ./msxrom.sh import <proj> <romPath> [baseAddrHex]
#   ./msxrom.sh seed   <proj> <romPath> [baseAddrHex]
#   ./msxrom.sh dec    <proj> <programFile> <outDir> <addr[:label]>...
#   ./msxrom.sh script <proj> <programFile> <Script.java> [args...]
#
# `seed` is the one to use on a fresh ROM: it runs SeedCart.java as a PRE-script
# so disassembly roots exist before auto-analysis, which is the difference
# between 0 functions and a real call graph. `import` alone leaves the binary
# with an empty listing because a headerless blob gives the analyzers nothing.
#
# Why this exists instead of ghidra.sh's plain import:
#   A raw .rom has no header, so Ghidra reports
#   "No load spec found" and refuses. We must name the loader explicitly:
#     -loader BinaryLoader -loader-baseAddr <addr> -processor z80:LE:16:default
#
# Default base address follows the CX5M convention documented on
# cx5m.file-hunter.com/software:
#   YRM-* cartridges are mapped at 0x4000
#   SFG-05 (the YM2151 firmware) is mapped at 0x0000
set -u

GHIDRA_HOME="${GHIDRA_HOME:-/d/Program Files/ghidra_12.1_PUBLIC_20260513/ghidra_12.1_PUBLIC}"
PROJECT_DIR="${PROJECT_DIR:-C:\\Users\\Administrator\\AppData\\Local\\Temp\\ghidra_cx5m}"
LANGID="z80:LE:16:default"

java_major() {
  local v
  v="$("$1/bin/java" -version 2>&1 \
        | sed -n 's/.*version "\([0-9][0-9]*\).*/\1/p' | head -1)"
  echo "${v:-0}"
}

pick_java() {
  local c
  for c in "${GHIDRA_JAVA:-}" "${JAVA_HOME:-}" \
           "/d/Program Files/Eclipse Adoptium/jdk-26.0.1.8-hotspot" \
           "/c/Program Files/Eclipse Adoptium/jdk-26.0.1.8-hotspot"; do
    [ -n "$c" ] && [ -x "$c/bin/java" ] || continue
    if [ "$(java_major "$c")" -ge 21 ]; then echo "$c"; return 0; fi
  done
  return 1
}

JHOME="$(pick_java)" || {
  echo "找不到 JDK 21+。设置 GHIDRA_JAVA 指向 JDK 21+ 的目录：" >&2
  exit 1
}

winpath() { cygpath -w "$1" 2>/dev/null || echo "$1"; }

export JAVA_HOME="$(winpath "$JHOME")"
export PATH="$JHOME/bin:$PATH"

SCRIPTS_UNIX="$(cd "$(dirname "$0")" && pwd)"
SCRIPTS_WIN="${SCRIPTS_WIN:-$(winpath "$SCRIPTS_UNIX")}"

HEADLESS="$GHIDRA_HOME/support/analyzeHeadless.bat"
[ -f "$HEADLESS" ] || { echo "GHIDRA_HOME 不对：找不到 $HEADLESS" >&2; exit 1; }

cmd=${1:?usage: msxrom.sh import|dec|script ...}
shift

case "$cmd" in
  import)
    proj=$1; bin=$2; base=${3:-0x4000}
    "$HEADLESS" "$PROJECT_DIR" "$proj" \
      -import "$bin" \
      -processor "$LANGID" \
      -loader BinaryLoader \
      -loader-baseAddr "$base" \
      -analysisTimeoutPerFile 3600 2>&1
    ;;
  seed)
    proj=$1; bin=$2; base=${3:-0x4000}
    if [ $# -ge 3 ]; then shift 3; else shift $#; fi
    "$HEADLESS" "$PROJECT_DIR" "$proj" \
      -import "$bin" \
      -processor "$LANGID" \
      -loader BinaryLoader \
      -loader-baseAddr "$base" \
      -scriptPath "$SCRIPTS_WIN" \
      -preScript SeedCart.java "$@" \
      -analysisTimeoutPerFile 3600 2>&1
    ;;
  dec)
    proj=$1; prog=$2; out=$3; shift 3
    "$HEADLESS" "$PROJECT_DIR" "$proj" -process "$prog" -noanalysis \
      -scriptPath "$SCRIPTS_WIN" -postScript DecompAt.java "$out" "$@" 2>&1
    ;;
  script)
    proj=$1; prog=$2; script=$3; shift 3
    "$HEADLESS" "$PROJECT_DIR" "$proj" -process "$prog" -noanalysis \
      -scriptPath "$SCRIPTS_WIN" -postScript "$script" "$@" 2>&1
    ;;
  *)
    echo "unknown command $cmd" >&2; exit 1;;
esac
