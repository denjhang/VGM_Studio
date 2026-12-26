"""Build the local editor's emu2413 module with clang and wasm-ld."""
from pathlib import Path
import shutil
import subprocess
import tempfile

WEB = Path(__file__).resolve().parent
SRC = WEB.parent / "refs/furnace/extern/emu2413"


def build():
    # Fixed storage for one OPLL instance. At its native sample rate no
    # resampler is allocated. Clang supplies the freestanding integer headers.
    headers = {
        "stdio.h": "",
        "stdlib.h": """#include <stddef.h>
void *calloc(size_t, size_t);
void *malloc(size_t);
void free(void *);
""",
        "string.h": """#include <stddef.h>
#define memcpy __builtin_memcpy
#define memset __builtin_memset
""",
        "math.h": """#define floor __builtin_floor
double sin(double);
double cos(double);
""",
    }
    with tempfile.TemporaryDirectory() as tmp:
        for name, content in headers.items():
            (Path(tmp)/name).write_text(content, encoding="ascii")
        output = Path(tmp)/"opll.wasm"
        obj = Path(tmp)/"opll.o"
        subprocess.run(["clang", "--target=wasm32", "-c", "-O3", "-mbulk-memory",
                        "-I", tmp, "-I", SRC, WEB/"opll.c", "-o", obj], check=True)
        subprocess.run(["wasm-ld", "--no-entry", "--strip-all", obj, "-o", output], check=True)
        shutil.copyfile(output, WEB/"opll.wasm")
    shutil.copyfile(SRC/"LICENSE", WEB/"emu2413-LICENSE.txt")


if __name__ == "__main__":
    build()
