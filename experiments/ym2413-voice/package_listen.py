"""Build a double-clickable offline listening ZIP from a verified experiment."""

import argparse
import base64
import gzip
import json
from pathlib import Path
import re
from zipfile import ZIP_DEFLATED, ZipFile, ZipInfo


ROOT = Path(__file__).resolve().parent
REPORTS = (
    "results.json", "probe-results.json", "scan-results.json", "held-results.json",
    "audio/comparison.json", "audio/isolate.json", "audio/rate-control.json",
    "audio/score-rate.json",
)


def read(name):
    path = ROOT / name
    if path.resolve() != path or not path.is_file():
        raise ValueError(f"Missing or redirected experiment file: {name}")
    return path.read_bytes()


def select_media(report, comparison, experiment=None, clarity=None):
    """Follow only the checked inventories. Never glob uploaded or scratch files."""
    original, revised = report["items"], comparison["items"]
    indexed = {}
    for base, group in comparison["groups"].items():
        for method, key in group["takes"].items():
            if (base not in original or revised[key]["baseline"] != base
                    or revised[key]["method"] != method):
                raise ValueError(f"Inconsistent A/B mapping for {key}")
            indexed[key] = base
    if len(revised) < 32 or revised.keys() != indexed.keys() or original.keys() & revised.keys():
        raise ValueError("Incomplete comparison set or duplicate take")
    takes = {**original, **revised}
    check = comparison["check"]
    if not check["ok"] or check["pairs"] != len(takes) or check["pcm_mismatches"]:
        raise ValueError("Regenerate the complete replay check before packaging")
    if experiment:
        groups = {f"{v['language']}-{v['variant']}" for v in original.values()}
        for group, rates in experiment["groups"].items():
            if group not in groups:
                raise ValueError(f"Unknown flow experiment group: {group}")
            for rate, pair in rates.items():
                for version in ("control", "flow"):
                    name = pair[version]
                    if name not in takes:
                        if name != f"{group}-{version}-{rate}":
                            raise ValueError(f"Invalid flow experiment filename: {name}")
                        takes[name] = experiment["items"][name]
                    if str(takes[name]["hz"]) != rate:
                        raise ValueError(f"Mismatched flow experiment rate: {name}")
                name = f"{group}-clear-{rate}"
                if clarity and name in clarity["items"]:
                    candidate = clarity["items"][name]
                    reference = takes[pair["flow"]]
                    if (candidate.get("method") != "clear" or any(
                            candidate[k] != reference[k] for k in
                            ("hz", "lanes", "language", "variant", "kind"))):
                        raise ValueError(f"Mismatched clarity take: {name}")
                    takes[name] = candidate
    media, inline = {}, {}
    audio = set()
    for key, item in takes.items():
        if not re.fullmatch(r"(zh|en|vocal|sweep|held|vowel)-[a-z-]+-[1-9][0-9]*", key):
            raise ValueError(f"Invalid experiment take: {key}")
        if not item["roundtrip_ok"] or not item["timing_ok"]:
            raise ValueError(f"Failed replay checks for {key}")
        audio.add(key)
        if item["kind"] == "wave":
            audio.add(key.split("-")[0] + "-source")
        for i, solo in enumerate(item.get("solos", []), 1):
            if solo != f"{key}-ch{i}":
                raise ValueError(f"Invalid solo name: {solo}")
            audio.add(solo)
        path = f"audio/{key}"
        for ext in (".vgm", ".vgz"):
            media[path + ext] = inline[path + ext] = read(path + ext)
        if gzip.decompress(media[path + ".vgz"]) != media[path + ".vgm"]:
            raise ValueError(f"VGM and VGZ differ for {key}")
    for key in sorted(audio):
        path = f"audio/{key}"
        for ext in (".wav", ".png"):
            media[path + ext] = read(path + ext)
        if "hits" in takes.get(key, {}).get("vowels", {}):
            inline[path + ".wav"] = media[path + ".wav"]
    return media, inline


def substitute(text, pattern, replacement):
    updated, count = re.subn(pattern, lambda _: replacement, text, flags=re.S)
    if count != 1:
        raise ValueError(f"Unexpected page structure at {pattern!r}, found {count} matches")
    return updated


def offline_page(report, comparison, inline, experiment=None, clarity=None):
    """Keep the Studio UI, replacing network-only operations for file URLs."""
    html = read("index.html").decode("utf-8")
    html = substitute(html, r' *<button data-tab="encode">.*?</button>', "")
    html = substitute(html, r' *<section id="convert".*?(?=</main>)', "")
    html = substitute(html, r'(?=<script defer src="app\.js">)',
                      '<script defer src="offline.js"></script>\n  ')

    # A classic deferred script works on file:// without CORS or a web server.
    # The monitor and Web Audio decoder need bytes. Normal WAV and PNG playback
    # can use relative URLs, so only quiz audio is duplicated in this script.
    assets = dict(report=report, comparison=comparison, experiment=experiment, clarity=clarity,
                  bytes={name: base64.b64encode(data).decode("ascii")
                         for name, data in sorted(inline.items())})
    payload = "const offline = " + json.dumps(assets, separators=(",", ":"), allow_nan=False)
    payload += """
function localBytes(path) {
  return Uint8Array.from(atob(offline.bytes[path]), c => c.charCodeAt(0)).buffer
}
const fileURLs = new Map()
function localDownload(path) {
  if (!Object.hasOwn(offline.bytes, path)) return path
  if (!fileURLs.has(path)) {
    const type = path.endsWith('.wav') ? 'audio/wav' : 'application/octet-stream'
    fileURLs.set(path, URL.createObjectURL(new Blob([localBytes(path)], {type})))
  }
  return fileURLs.get(path)
}
"""
    js = read("app.js").decode("utf-8")
    js = substitute(js, r"const res=await fetch\(url\).*?const bytes=await res\.arrayBuffer\(\)",
                    "const bytes=localBytes(url)")
    js = substitute(js, r"const data = await fetch\(player\.src\).*?await data\.arrayBuffer\(\)\)",
                    "buffer = await context.decodeAudioData(localBytes('audio/'+activeFile+'.wav'))")
    js = substitute(js, r"a\.href = url\b", "a.href = localDownload(url)")
    js = substitute(js, r"\$\('listen'\)\.hidden = tab === 'encode'.*?(?=  const isFlow = )",
                    "$('listen').hidden = false\n  showNotice('')\n")
    js = substitute(js, r"// The encoder always returns.*?Promise\.all\(\[fetch.*?(?=\.then\(\(\[data,extra,experiment,clarity\])",
                    "Promise.all([offline.report,offline.comparison,offline.experiment,offline.clarity])")
    js = substitute(js, r"if \(take==='encode'\) state.tab='encode'", "")
    js = substitute(js, r"history\.replaceState\(null,'','\?take='\+encodeURIComponent\(link\)\)",
                    "location.replace('#take='+encodeURIComponent(link))")
    js = substitute(js, r"new URLSearchParams\(location\.search\)",
                    "new URLSearchParams(location.hash.slice(1) || location.search)")
    js = substitute(js, r"(?<=\.catch\(error => showNotice\(')[^']+(?='\)\))",
                    r"\u8bf7\u5b8c\u6574\u89e3\u538b ZIP \u540e\u6253\u5f00 index.html\u3002")
    if "fetch(" in js or "/encode?" in js or 'id="encoder"' in html:
        raise ValueError("Unexpected network dependency in the offline page")
    return {"index.html": html.encode(), "app.js": js.encode(),
            "offline.js": payload.encode(), "style.css": read("style.css")}


def quick_start(report, comparison, experiment=None, clarity=None):
    extra = ""
    if experiment and experiment.get("groups"):
        extra = (
            "- The last tab compares a baseline with a revision aimed at reducing\n"
            "  watery artifacts. Available interrupt rates depend on the selected\n"
            "  experiment. A/B plays the baseline first. See audio/flow.json.\n"
        )
        if clarity and clarity.get("items"):
            extra += (
                "  Where a third version is available, select it to compare the\n"
                "  previous revision with the fricative-preserving version. See\n"
                "  audio/clarity.json. The Mandarin waveform examples also offer\n"
                "  short source-aligned listening excerpts for hao, shi and jie.\n"
            )
    return f"""# YM2413 Voice Lab | Offline listening edition

1. Extract the entire ZIP to one folder. Keep the audio folder beside index.html.
2. Double-click index.html in a current desktop browser. The controls are in
   Simplified Chinese. No server, account, Internet access or installation is needed.
3. Start playback at a comfortable volume. Click the spectrogram to seek,
   switch between the source and chip, and compare 60 and 120 Hz.

## Listening guide

- The first tab fits a source waveform. Try the Mandarin and English clips.
  For supported takes, compare the original with a revision using the A/B
  button. The checkbox matches playback levels without changing the files.
- Try the sustained spectrum and moving vowel to compare harmonic fits
  with near-sine controls. Use the mix selector to hear individual channels.
- The second tab uses formant trajectories. The third tab plays vowels.
  Select a steady vowel set and use the quiz button for randomized excerpts.
  A close spectral match alone cannot establish speech intelligibility.
{extra}- The keyboard displays the register pitch before instrument multipliers.
  Use the frame arrows to step through the actual VGM writes.

## Contents

The main set has {len(report['items'])} original takes and {len(comparison['items'])} comparison takes.
Each has a WAV replay, a PNG spectrogram and equivalent VGM and VGZ streams.
Reference signals and channel solos have WAV and PNG files. All are under
audio/. If the browser opens a file instead of downloading it, use Save As or
copy it directly from that folder. The JSON reports contain measured results.

This offline edition plays the prepared examples. Converting new recordings
requires the full VGM Studio experiment. Each chip stream uses at most three
melodic channels and only ROM instruments 01-15. User patch 00 remains free.
Measurements refer to emulator playback, not a physical chip.
""".encode()


def build(target):
    if target.suffix.lower() != ".zip":
        raise ValueError("Choose an output filename ending in .zip")
    files = {name: read(name) for name in REPORTS}
    report = json.loads(files["results.json"])
    comparison = json.loads(files["audio/comparison.json"])
    experiment = None
    if (ROOT / "audio/flow.json").is_file():
        files["audio/flow.json"] = read("audio/flow.json")
        experiment = json.loads(files["audio/flow.json"])
    clarity = None
    if experiment and (ROOT / "audio/clarity.json").is_file():
        files["audio/clarity.json"] = read("audio/clarity.json")
        clarity = json.loads(files["audio/clarity.json"])
    media, inline = select_media(report, comparison, experiment, clarity)
    files.update(media)
    files.update(offline_page(report, comparison, inline, experiment, clarity))
    files["README.md"] = quick_start(report, comparison, experiment, clarity)
    target.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(target, "x") as archive:
        for name, data in sorted(files.items()):
            # Stable metadata makes repeated builds byte-identical.
            info = ZipInfo(name)
            info.create_system = 3
            info.external_attr = 0o100644 << 16
            archive.writestr(info, data, compress_type=ZIP_DEFLATED, compresslevel=5)
    with ZipFile(target) as archive:
        if set(archive.namelist()) != files.keys() or archive.testzip():
            raise ValueError("Archive verification failed")
    print(f"{target}: {len(files)} files, {sum(k.endswith('.vgm') for k in media)} takes, "
          f"{target.stat().st_size:,} bytes")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path, help="New ZIP path, existing files are never replaced")
    build(parser.parse_args().output)
