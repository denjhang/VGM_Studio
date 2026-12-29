"""VGM Studio local client for Codex and scripts. Reads/writes JSON on stdin/stdout."""
import argparse
import json
import sys
import urllib.error
import urllib.request
from urllib.parse import urlencode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["selection", "songs", "status", "summary", "voices", "notes",
                                         "propose", "commit", "undo", "redo", "accept", "reject",
                                         "systems", "draft", "save-draft"])
    parser.add_argument("--id", help="song id, defaults to selection")
    parser.add_argument("--version", type=int, help="musical version, defaults to the displayed version or current for --id")
    parser.add_argument("--channel", type=int)
    parser.add_argument("--slot")
    parser.add_argument("--range", type=int, nargs=2, metavar=("START", "END"))
    parser.add_argument("--revision", type=int)
    parser.add_argument("--label", default="AI Edit")
    parser.add_argument("--port", type=int, default=8732)
    args = parser.parse_args()

    def call(endpoint, payload=None, **params):
        url = f"http://127.0.0.1:{args.port}/api/" + endpoint
        if params:
            url += "?" + urlencode(params)
        req = urllib.request.Request(url, headers={"Content-Type": "application/json"},
                                     data=None if payload is None else json.dumps(payload).encode())
        return json.loads(urllib.request.urlopen(req, timeout=90).read())

    cmd = args.action
    if cmd in ("songs", "selection"):
        return call(cmd)
    if cmd in ("systems", "draft"):
        return call("compose/"+cmd)
    if cmd in ("save-draft", "propose", "commit", "undo", "redo", "accept", "reject") and args.revision is None:
        parser.error("For writes use --revision with the last revision number")
    if cmd == "save-draft":
        return call("compose/draft", {"revision": args.revision, "project": json.load(sys.stdin)})
    selection = call("selection")
    sid = args.id or selection.get("id")
    if not sid:
        parser.error("Select a song in the browser first or pass --id 31")
    version = args.version if args.version is not None or args.id else selection.get("version")
    params = {} if version is None else {"version": version}
    if cmd == "status":
        return call("status", id=sid)
    if cmd in ("propose", "commit", "undo", "redo", "accept", "reject"):
        ops = json.load(sys.stdin) if cmd in ("propose", "commit") else []
        return call("action", {"revision": args.revision, "mode": cmd, "label": args.label, "ops": ops, **params}, id=sid)
    song = call("song", id=sid, **params)
    view = song.pop("view")
    voices = view["voices"]
    if cmd in ("summary", "voices"):
        song["instrumentBank"] = view.get("instrumentBank", {})
        song["customPriority"] = view.get("customPriority", list(range(1, 10)))
        song["followSlots"] = view.get("followSlots", [])
    if cmd == "summary":
        song["timeBase"] = view["timeBase"]
        song["warnings"] = view.get("warnings", [])
        song["voices"] = {k: {"name": v["target"]["name"], "origin": v["origin"], "instrumentId":v.get("instrumentId"),
                                   "preset": v["target"]["opllPreset"]} for k, v in voices.items()}
    if cmd == "voices":
        song["voices"] = {args.slot: voices[args.slot]} if args.slot else voices
    if cmd == "notes":
        channel = args.channel or (selection.get("channel", 1) if selection.get("id") == sid else 1)
        if not 1 <= channel <= 9:
            parser.error("Channel range 1 to 9")
        notes = view["channels"][channel-1]["notes"]
        song["notes"] = {f"{channel}:{n['index']}": n for n in notes if
                         (not args.slot or n["slot"] == args.slot) and
                         (not args.range or n["baseStart"] < args.range[1] and n["baseEnd"] > args.range[0])}
    return song


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    try:
        print(json.dumps(main(), ensure_ascii=False, indent=2))
    except urllib.error.HTTPError as e:
        sys.exit(e.read().decode("utf-8", "replace"))
    except urllib.error.URLError as e:
        sys.exit(f"Local studio unavailable. Run VGM Studio.cmd. {e.reason}")
