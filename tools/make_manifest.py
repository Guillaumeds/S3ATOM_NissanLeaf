#!/usr/bin/env python3
"""Collect ESPHome build outputs and write the ESP Web Tools / ESPHome update manifest.

Usage: make_manifest.py <esphome build dir> <out dir> <version> <base url>
Writes <out>/leaf-logger.factory.bin, <out>/leaf-logger.ota.bin and <out>/manifest.json.
The manifest serves both the browser install page (builds[].parts) and on-device
updates (builds[].ota), per https://esphome.io/components/update/http_request/.
"""
import hashlib
import json
import pathlib
import shutil
import sys


def find_one(root: pathlib.Path, pattern: str) -> pathlib.Path:
    hits = sorted(root.rglob(pattern), key=lambda p: p.stat().st_mtime, reverse=True)
    if not hits:
        sys.exit(f"no {pattern} under {root}")
    return hits[0]


def main() -> None:
    build_dir, out_dir, version, base_url = sys.argv[1:5]
    build, out = pathlib.Path(build_dir), pathlib.Path(out_dir)
    out.mkdir(parents=True, exist_ok=True)
    factory = shutil.copy(find_one(build, "firmware.factory.bin"), out / "leaf-logger.factory.bin")
    ota = shutil.copy(find_one(build, "firmware.ota.bin"), out / "leaf-logger.ota.bin")
    md5 = hashlib.md5(pathlib.Path(ota).read_bytes()).hexdigest()
    manifest = {
        "name": "Leaf Logger",
        "version": version,
        "home_assistant_domain": "esphome",
        "new_install_prompt_erase": True,
        "builds": [
            {
                "chipFamily": "ESP32-S3",
                "ota": {
                    "path": f"{base_url}/firmware/leaf-logger.ota.bin",
                    "md5": md5,
                    "summary": f"Leaf Logger {version}",
                },
                "parts": [{"path": "leaf-logger.factory.bin", "offset": 0}],
            }
        ],
    }
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
