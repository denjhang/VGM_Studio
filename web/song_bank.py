"""Song-local YM2413 instruments. Slot routing and track mix stay in the arrangement."""
import re


LINK = re.compile(r"(?:-|\s)link[:_]ch[1-8]ins[1-9]\d*")
TAGS = re.compile(r"(?:-|\s)(?:noteoff|note|vol|link)[:_].*?(?=\s|-(?:noteoff|note|vol|link)[:_]|$)")
SLOT = re.compile(r"ch([1-9])ins([1-9]\d*)")
PREFIX = re.compile(r"^(?:ch\d+ins\d+|fm\s*\d+)(?:[-_ ·]+|$)", re.I)


def split_name(name):
    return PREFIX.sub("", TAGS.sub("", name)).strip(), "".join(TAGS.findall(name))


def unique(bank, name, current=None):
    used = {split_name(v.get("alias", v["target"]["name"]))[0].casefold()
            for key, v in bank.items() if key != current}
    base, tags = split_name(name)
    base = base or "Instrument"
    label = base
    n = 2
    while label.casefold() in used:
        label = f"{base} {n}"
        n += 1
    return label + tags


def slot_order(slot):
    match = SLOT.fullmatch(slot)
    if not match:
        raise ValueError("Invalid instrument slot")
    return tuple(map(int, match.groups()))


def allocate(state, slot, target):
    bank = state["instrumentBank"]
    row = state["voices"].setdefault(slot, {})
    item = {key:row.pop(key) for key in ("holdArp", "primeSilentTick") if key in row}
    row.pop("target", None)
    name = target["name"]
    link = LINK.search(name)
    if link:
        row["layerLink"] = link.group()
    name = unique(bank, LINK.sub("", name))
    item["target"] = dict(target, name=name)
    ident = str(max(map(int, bank), default=0) + 1)
    bank[ident] = item
    row["instrumentId"] = ident
    return ident


def initialize(state, voices):
    """Materialize old slot patches only on first assignment. Never merge similar sounds."""
    if "instrumentBank" in state:
        return
    state["instrumentBank"] = {}
    for slot in sorted(voices, key=slot_order):
        target = voices[slot].get("target")
        if not target:
            continue
        names = state.get("names", {}).get(slot, {})
        if "target" in names:
            target = dict(target, name=names.pop("target"))
            if not names:
                del state["names"][slot]
        allocate(state, slot, target)
    if not state.get("names"):
        state.pop("names", None)


def assign(state, slot, ident):
    bank = state["instrumentBank"]
    row = state["voices"].get(slot, {})
    if "instrumentId" not in row:
        raise ValueError("Select an existing target slot")
    if ident == "copy":
        item = bank[row["instrumentId"]]
        target = item["target"]
        ident = allocate(state, slot, dict(target, name=item.get("alias", target["name"])))
        bank[ident].update({k:item[k] for k in ("holdArp", "primeSilentTick") if k in item})
    if not isinstance(ident, str) or ident not in bank:
        raise ValueError("Unknown song instrument")
    row["instrumentId"] = ident


def expand(state):
    """Adapt bank references to the native compiler without changing saved history."""
    if "instrumentBank" not in state:
        return state
    result = state.copy()
    bank = result.pop("instrumentBank")
    voices = result["voices"] = {}
    for slot, original in state["voices"].items():
        row = voices[slot] = original.copy()
        ident = row.pop("instrumentId", None)
        if ident is None:
            continue
        if ident not in bank:
            raise ValueError("Missing song instrument")
        item = bank[ident]
        row.update({k:v for k,v in item.items() if k != "alias"})
        link = row.pop("layerLink", "")
        if link:
            row["target"] = dict(item["target"], name=item["target"]["name"] + link)
    return result


def describe(state, view):
    # A virtual bank gives legacy projects the same picker without a migration write.
    if "instrumentBank" not in state:
        state = {"voices": {}}
        initialize(state, view["voices"])
    bank = {key:dict(name=item.get("alias", item["target"]["name"]), slots=[])
            for key,item in state["instrumentBank"].items()}
    voices = view["voices"].copy()
    for slot, row in voices.items():
        ident = state["voices"].get(slot, {}).get("instrumentId")
        if not ident:
            continue
        entry = bank[ident]
        entry["slots"].append(slot)
        data = dict(row, instrumentId=ident)
        if "alias" in state["instrumentBank"][ident]:
            data["target"] = dict(row["target"], name=entry["name"] + state["voices"][slot].get("layerLink", ""))
        voices[slot] = data
    return dict(view, voices=voices, instrumentBank=bank)
