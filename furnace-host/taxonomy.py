"""Generate only the label tables from the exact checked-out Furnace revision."""
import json
import re
import sys
from pathlib import Path


def values(source, prefix):
    return {int(v): key for key, v in re.findall(
        rf"^\s*({prefix}[A-Z_0-9]+)\s*=\s*([0-9]+)\s*,?", source, re.M)}


def gui_labels(source, table):
    match = re.search(rf"\b{table}\[.+?=\s*\{{(.*?)\n\}};", source, re.S)
    if not match:
        raise ValueError(f"Missing Furnace label table {table}")
    labels = {}
    rows = [s for s in match[1].splitlines() if s.strip() and not s.lstrip().startswith("//")]
    for number, line in enumerate(rows):
        field = line.split(",", 1)[0]
        if "NULL" in field:
            continue
        labels[number] = re.search(r'"([^"]+)"', field)[1]
    return labels


def generate(src):
    gui = (src / "gui/guiConst.cpp").read_text(encoding="utf-8")
    instrument = (src / "engine/instrument.h").read_text(encoding="utf-8")
    sample = (src / "engine/sample.h").read_text(encoding="utf-8")
    systems = (src / "engine/sysDef.h").read_text(encoding="utf-8")
    lines = ["// Generated from the local Furnace source. Do not edit.",
             "struct Label {int id; const char* key; const char* name;};"]
    for name, keys, labels in (
            ("instruments", values(instrument, "DIV_INS_"), gui_labels(gui, "insTypes")),
            ("formats", values(sample, "DIV_SAMPLE_DEPTH_"), gui_labels(gui, "sampleDepths")),
            ("channels", values(systems, "DIV_CH_"), None)):
        lines.append(f"constexpr Label {name}[] = {{")
        for value, key in sorted(keys.items()):
            # Skip disabled/reserved values even where the GUI retains a label.
            label = labels[value] if labels is not None else {
                "FM": "FM", "PULSE": "Pulse", "NOISE": "Noise", "WAVE": "Wave",
                "PCM": "PCM", "OP": "Operator", "TIMER": "Timer",
            }[key[len("DIV_CH_"):]]
            lines.append(f'    {{{key}, "{key}", {json.dumps(label, ensure_ascii=False)}}},')
        lines.append("};")
    block = systems.split("enum DivSystem {", 1)[1].split("DIV_SYSTEM_MAX", 1)[0]
    lines.append("const char* systemKey(DivSystem sys) { switch (sys) {")
    for key in re.findall(r"^\s*(DIV_SYSTEM_[A-Z_0-9]+)\s*[,=]", block, re.M):
        lines.append(f'    case {key}: return "{key}";')
    lines += ['    default: return "";', '}}']
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    src, dest = map(Path, sys.argv[1:])
    output = generate(src)
    if not dest.exists() or dest.read_text(encoding="utf-8") != output:
        dest.write_text(output, encoding="utf-8")
