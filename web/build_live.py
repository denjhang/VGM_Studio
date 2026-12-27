"""Build the live player from the same libvgm checkout as studio.exe."""
from pathlib import Path
import shutil
import subprocess
import tempfile

WEB = Path(__file__).resolve().parent
LIB = WEB.parent / "refs/libvgm"


def build(name):
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        (d/"stdlib.h").write_text("""#include <stddef.h>
void *calloc(size_t, size_t);
void *malloc(size_t);
void free(void *);
void abort(void);
""")
        (d/"math.h").write_text("""#define floor __builtin_floor
#define fabs __builtin_fabs
#define M_PI 3.14159265358979323846
double sin(double);
double cos(double);
double pow(double,double);
double log(double);
""")
        (d/"string.h").write_text("#define memcpy __builtin_memcpy\n#define memset __builtin_memset\n")
        objects = []
        for src in (WEB/(name+".c"), LIB/"emu/panning.c"):
            obj = d/(src.stem+".o")
            subprocess.run(["clang", "--target=wasm32", "-O3", "-mbulk-memory", "-ffunction-sections", "-fno-builtin-pow",
                            "-I", d, "-I", LIB, "-c", src, "-o", obj], check=True)
            objects.append(obj)
        (d/"math.txt").write_text("sin\ncos\npow\nlog\n")
        subprocess.run(["wasm-ld", "--no-entry", "--strip-all", "--allow-undefined-file="+str(d/"math.txt"),
                        *objects, "-o", d/(name+".wasm")], check=True)
        shutil.copyfile(d/(name+".wasm"), WEB/(name+".wasm"))


if __name__ == "__main__":
    for name in ("live_opm", "live_opll"):
        build(name)
