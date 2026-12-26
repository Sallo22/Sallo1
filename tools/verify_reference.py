#!/usr/bin/env python3
"""Validate every configured method, field, export, and build identifier."""
import argparse
import hashlib
import json
from pathlib import Path
import plistlib
import re
from metadata29 import Metadata
from native_reference import Native

ROOT = Path(__file__).resolve().parents[1]


def verify(directory):
    config = json.loads((ROOT / "targets/0.27.2.json").read_text())
    with (directory / "Info.plist").open("rb") as file:
        info = plistlib.load(file)
    for key, field in [("bundle_id", "CFBundleIdentifier"), ("version", "CFBundleShortVersionString"), ("build", "CFBundleVersion")]:
        if str(info.get(field)) != config[key]:
            raise ValueError(f"Reference {field} does not match target configuration")
    metadata = Metadata(directory / "global-metadata.dat")
    native = Native(directory / "UnityFramework", metadata)
    if native.uuid != config["unity_uuid"]:
        raise ValueError("Reference UnityFramework UUID does not match target configuration")
    metadata.type_names = dict(enumerate(native.native_types()))
    types = {x["full_name"]: x for x in metadata.types}
    for key, owner, name, parameters, static, returns in config["methods"]:
        methods = metadata.methods(types[owner])
        matches = [x for x in methods if x["name"] == name and x["count"] == len(parameters)
                   and [p["type"] for p in x["parameters"]] == parameters
                   and bool(x["flags"] & 0x10) == static and x["return"] == returns]
        if len(matches) != 1:
            raise ValueError(f"Reference method mismatch: {key}: {owner}.{name}")
    fields = config["fields"] + [["bone_"+x, "Axlebolt.Standoff.Player.BipedMap", x, "UnityEngine.Transform"] for x in config["bones"]]
    for key, owner, name, expected in fields:
        matches = [x for x in metadata.fields(types[owner]) if x["name"] == name and x["type"] == expected]
        if len(matches) != 1:
            raise ValueError(f"Reference field mismatch: {key}")
    api_names = re.findall(r"AERO_API\([^,]+,([a-z0-9_]+),", (ROOT / "include/RuntimeApi.inc").read_text())
    for name in api_names:
        if "_il2cpp_" + name not in native.symbols:
            raise ValueError(f"Required API is not exported: il2cpp_{name}")
    hashes = {x: hashlib.sha256((directory / x).read_bytes()).hexdigest()
              for x in ["Info.plist", "UnityFramework", "global-metadata.dat"]}
    return {"target": config["version"], "build": config["build"], "unity_uuid": native.uuid,
            "methods_checked": len(config["methods"]), "fields_checked": len(fields),
            "exports_checked": len(api_names), "sha256": hashes,
            "scope": "static contract verification; no iOS compilation or target execution"}


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("directory", type=Path)
    parser.add_argument("--output", type=Path)
    args = parser.parse_args()
    result = json.dumps(verify(args.directory), indent=2) + "\n"
    if args.output:
        args.output.parent.mkdir(exist_ok=True, parents=True)
        args.output.write_text(result)
    print(result, end="")
