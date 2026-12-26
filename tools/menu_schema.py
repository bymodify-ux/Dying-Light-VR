"""menu_schema.py - the launcher's settings list from src/ovr2xr/menu_list.h (the in-game menu's own rows and words).

    python tools/menu_schema.py <base-release>/settings_schema.json <in patch.json> <out patch.json>

Merges into a make_local_release.py schema patch: every row of menu_list.h gets its words and its place, every other row of the VR Comfort and
HUD tabs is hidden. The graphics' rows and the wrist HUD's (but for each piece's place) stay. Refuses a key the schema (or the patch's "add") does not have.
"""
import json
import os
import re
import sys

HERE = os.path.dirname(os.path.abspath(__file__))


def rows():
    text = open(os.path.join(HERE, "..", "src", "ovr2xr", "menu_list.h"), encoding="utf-8").read()
    s = r'"((?:[^"\\]|\\.)*)"'
    out = re.findall(r"^\s*\{ %s, k(\w+), %s, (true|false), %s, %s \}," % (s, s, s, s), text, re.M)
    if len(out) != len(re.findall(r'^\s*\{ "', text, re.M)):
        sys.exit("refusing: a row of menu_list.h is not on one line in the known form")
    return out


def place(key, page, section):
    if page == "Hud":
        return "hud", "menu_panel" if section == "Menus" else "hud_panel"
    if section == "Hand position" or section == "Hands" and "steady" not in key:
        return "comfort", "hands_arms"
    return "comfort", "hand_steady" if "steady" in key else "main"


def main():
    base, pin, pout = sys.argv[1:4]
    schema = {r["key"]: r for r in json.load(open(base, encoding="utf-8"))["settings"]}
    patch = json.load(open(pin, encoding="utf-8"))
    added = {r["key"]: r for r in patch.get("add", [])}
    put = patch.setdefault("set", {})
    listed = set()
    for key, page, section, _, label, text in rows():
        if key in listed:
            sys.exit("refusing: %s is in menu_list.h twice" % key)
        listed.add(key)
        tab, sec = place(key, page, section)
        new = {"tab": tab, "section": sec, "label": label, "help": text}
        if key in added:
            added[key].update(new)
        elif key in schema and not schema[key]["locked"]:
            put.setdefault(key, {}).update(new)
        else:
            sys.exit("refusing: the schema has no %s that a player can change" % key)
    for key, r in list(schema.items()) + list(added.items()):
        wrist = r["section"] == "wrist" and not re.search(r"_(x|y|z|pitch|yaw|roll)$", key)   # a piece's place: by hand, in the headset
        if key not in listed and r["tab"] in ("comfort", "hud") and not wrist:
            (r if key in added else put.setdefault(key, {})).update({"tab": "hidden", "section": ""})
    json.dump(patch, open(pout, "w", encoding="utf-8", newline="\n"), indent=1)
    print("%d rows shown by menu_list.h" % len(listed))


if __name__ == "__main__":
    main()
