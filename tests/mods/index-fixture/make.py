#!/usr/bin/env python3
"""Writes a small mod list and its made-up mods, to try the mod browser without a network:

  python tests/mods/index-fixture/make.py <output folder>
  MPPM_MOD_INDEX_URL=<output folder>/index.json ./mppm --mods-dir <a scratch folder>

The mods only add a text file the game never reads.
"""
import hashlib
import json
import sys
import zipfile
from pathlib import Path


def make(out, mod_id, version, name, zip_version=None, digest=None, extra=None, **entry):
    path = f"files/user/mppm/{mod_id}.txt"
    manifest = {"id": mod_id, "version": zip_version or version, "name": name, "files": [path]}
    file = out / f"{mod_id}-{version}.zip"
    with zipfile.ZipFile(file, "w", zipfile.ZIP_DEFLATED) as archive:
        archive.writestr(f"{mod_id}/mod.json", json.dumps(manifest, indent=2))
        archive.writestr(f"{mod_id}/{path}", f"{name} {version}\n")
        for extra_name in extra or []:
            archive.writestr(extra_name, "must not be unpacked\n")
    data = file.read_bytes()
    return {"id": mod_id, "name": name, "version": version, "download": file.name, "size": len(data),
            "sha256": digest or hashlib.sha256(data).hexdigest(), **entry}


def main():
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    mods = [
        make(out, "fixture-arena", "1.2.0", "Fixture Arena", author="Test Author", mppm=">=0.1",
             description="A made-up mod. <b>This markup</b> must show as text.", homepage="https://example.com/"),
        make(out, "fixture-looks", "1.0.0", "Fixture Looks", affects="cosmetic", extra=["../../escape.txt", "readme.txt"]),
        make(out, "fixture-future", "3.0.0", "Needs a Newer Game", mppm=">=99"),
        make(out, "fixture-damaged", "1.0.0", "Wrong Checksum", digest="0" * 64),
        make(out, "fixture-mislabelled", "2.0.0", "Wrong Version Inside", zip_version="1.0.0"),
        {"id": "../bad", "version": "1.0.0"},
    ]
    (out / "index.json").write_text(json.dumps({"format": 1, "mods": mods}, indent=2) + "\n", encoding="utf-8")
    print(out / "index.json")


if __name__ == "__main__":
    main()
