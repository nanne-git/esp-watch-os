#!/usr/bin/env python3
"""
Build examples/apps/index.json - the App Store catalogue the watch downloads.

Every app folder listed in STORE below goes into the store with the files in it
(main.lua, manifest.json, any other .lua / icon.png). Name, version and description
come from its manifest.json. Run this after changing an app, bump "version" in its
manifest so watches offer the update, then commit and push to main.

    python3 tools/make_store_index.py
"""
import json
import os

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "examples", "apps")
STORE = ["pairs", "tictactoe", "reflex", "pop", "flip", "snake"]   # order shown on the watch
FILE_TYPES = (".lua", ".json", ".png")

apps = []
for app_id in STORE:
    folder = os.path.join(ROOT, app_id)
    with open(os.path.join(folder, "manifest.json")) as f:
        m = json.load(f)
    files = sorted(n for n in os.listdir(folder)
                   if n.endswith(FILE_TYPES) and not n.startswith(".") and n != "data.json")
    assert "main.lua" in files, f"{app_id}: no main.lua"
    assert len(files) <= 8, f"{app_id}: the watch takes at most 8 files"
    apps.append({
        "id": app_id,
        "name": m.get("name", app_id)[:31],
        "version": m.get("version", "1.0"),
        "description": m.get("description", "")[:95],
        "files": files,
    })

out = os.path.join(ROOT, "index.json")
with open(out, "w") as f:
    json.dump({"apps": apps}, f, indent=2)
    f.write("\n")
print(f"{out}: {len(apps)} apps")
