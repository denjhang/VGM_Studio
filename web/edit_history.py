"""Transactional per-song history. One JSON baseline, then changed paths only."""
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import tempfile
import zlib


def changes(old, new, path=()):
    # A path alone means delete. A second entry assigns even a JSON null.
    if old is new:
        return
    if isinstance(old, dict) and isinstance(new, dict):
        for key in old.keys() - new.keys():
            yield [path + (key,)]
        for key, value in new.items():
            if key not in old:
                yield [path + (key,), value]
            elif old[key] != value or type(old[key]) is not type(value):
                yield from changes(old[key], value, path + (key,))
    elif isinstance(old, list) and isinstance(new, list):
        for i, value in enumerate(new):
            if i >= len(old):
                yield [path + (i,), value]
            elif old[i] != value or type(old[i]) is not type(value):
                yield from changes(old[i], value, path + (i,))
        for i in range(len(old)-1, len(new)-1, -1):
            yield [path + (i,)]
    elif old != new or type(old) is not type(new):
        yield [path, new]


def restore(base, delta):
    # Copy only containers along modified paths. Loaded states are immutable.
    result = base.copy()
    for path, *value in delta:
        src, dest = base, result
        for key in path[:-1]:
            if dest[key] is src[key]:
                dest[key] = src[key].copy()
            src, dest = src[key], dest[key]
        if value and isinstance(dest, list) and path[-1] == len(dest):
            dest.append(value[0])
        elif value:
            dest[path[-1]] = value[0]
        else:
            del dest[path[-1]]
    return result


def encode(obj):
    return zlib.compress(json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode(), 1)


def decode(data):
    return json.loads(zlib.decompress(data))


def record(item, previous):
    row = {k:v for k,v in item.items() if k != "state"}
    if previous is None:
        row["state"] = item["state"]
    else:
        row["delta"] = list(changes(previous, item["state"]))
    return encode(row)


def expand(data, previous):
    item = decode(data)
    if "delta" in item:
        item["state"] = restore(previous, item.pop("delta"))
    return item


def write_header(db, h):
    header = {k:v for k,v in h.items() if k not in ("items", "proposal")}
    proposal = record(h["proposal"], h["items"][h["cursor"]]["state"]) if "proposal" in h else None
    db.execute("INSERT OR REPLACE INTO project VALUES(1,?,?,?)",
               (h["revision"], encode(header), proposal))


def load(path):
    with closing(sqlite3.connect(path)) as db:
        db.execute("BEGIN")
        header, proposal = db.execute("SELECT header, proposal FROM project WHERE id=1").fetchone()
        h = decode(header)
        items = h["items"] = []
        for version, data in db.execute("SELECT version, payload FROM edits ORDER BY version"):
            item = expand(data, items[-1]["state"] if items else None)
            if item["version"] != version:
                raise ValueError("Version number mismatch")
            items.append(item)
        if proposal is not None:
            h["proposal"] = expand(proposal, items[h["cursor"]]["state"])
        return h


def create(path, h):
    """Publish a new database only after verifying every reconstructed state."""
    path.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=path.parent) as d:
        out = Path(d) / path.name
        with closing(sqlite3.connect(out)) as db, db:
            db.execute("PRAGMA page_size=1024")
            db.execute("CREATE TABLE project(id INTEGER PRIMARY KEY, revision INTEGER, header BLOB, proposal BLOB)")
            db.execute("CREATE TABLE edits(version INTEGER PRIMARY KEY, payload BLOB NOT NULL)")
            previous = None
            for item in h["items"]:
                db.execute("INSERT INTO edits VALUES(?,?)", (item["version"], record(item, previous)))
                previous = item["state"]
            write_header(db, h)
        if load(out) != h:
            raise ValueError("History verification failed. Original file retained.")
        out.rename(path)


def save(path, h):
    if not path.exists():
        create(path, h)
        return
    with closing(sqlite3.connect(path)) as db, db:
        db.execute("BEGIN IMMEDIATE")
        revision, = db.execute("SELECT revision FROM project WHERE id=1").fetchone()
        if revision + 1 != h["revision"]:
            raise ValueError("Project changed during save")
        item = h["items"][-1]
        if not db.execute("SELECT 1 FROM edits WHERE version=?", (item["version"],)).fetchone():
            # An edit after Undo replaces the redo branch. The patch always
            # refers to the preceding visible version, even for baseVersion.
            prev = h["items"][-2]
            db.execute("DELETE FROM edits WHERE version>?", (prev["version"],))
            db.execute("INSERT INTO edits VALUES(?,?)", (item["version"], record(item, prev["state"])))
        write_header(db, h)
