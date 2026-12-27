"""Build the live player from the same libvgm checkout as studio.exe."""
from pathlib import Path
import shutil
import subprocess
import tempfile

WEB = Path(__file__).resolve().parent
LIB = WEB.parent / "refs/libvgm"


def build():
    with tempfile.TemporaryDirectory() as tmp:
        d = Path(tmp)
        (d/"stdlib.h").write_text("""#include <stddef.h>
void *calloc(size_t, size_t);
void *malloc(size_t);
void free(void *);
void abort(void);
""")
        (d/"math.h").write_text("#define floor __builtin_floor\ndouble sin(double);\ndouble cos(double);\n")
        (d/"string.h").write_text("#define memcpy __builtin_memcpy\n#define memset __builtin_memset\n")
        objects = []
        for src in (WEB/"live_opll.c", LIB/"emu/panning.c"):
            obj = d/(src.stem+".o")
            subprocess.run(["clang", "--target=wasm32", "-O3", "-mbulk-memory", "-ffunction-sections",
                            "-I", d, "-I", LIB, "-c", src, "-o", obj], check=True)
            objects.append(obj)
        (d/"math.txt").write_text("sin\ncos\n")
        subprocess.run(["wasm-ld", "--no-entry", "--strip-all", "--allow-undefined-file="+str(d/"math.txt"),
                        *objects, "-o", d/"live_opll.wasm"], check=True)
        shutil.copyfile(d/"live_opll.wasm", WEB/"live_opll.wasm")


if __name__ == "__main__":
    build()
