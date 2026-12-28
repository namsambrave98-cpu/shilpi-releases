#!/usr/bin/env python3
"""Design Studio BIM Library: the licence list and the pack builder.

    python3 library/build.py --check                 check every item's author, source and licence
    python3 library/build.py --out dist              also write CREDITS.md
    python3 library/build.py --out dist --models     also fetch and convert the furniture and fixture models
    python3 library/build.py --out dist --port 47810 also build the packs with a running Lapin engine
                                                     (needs Lapin's python/ folder on PYTHONPATH)

The packs are made by the engine itself, from the catalogue's plain descriptions, so a pack is
exactly what Lapin writes. Each pack is then read back into an empty project. With --models and an
engine, every converted model is also imported into it (models.py does the converting).
"""
import argparse
import base64
import hashlib
import json
import pathlib
import sys

import models

ROOT = pathlib.Path(__file__).resolve().parent

# What each catalogue kind needs besides a name.
NEEDS = {
    "wall": ("layers",),
    "floor": ("layers", "predefinedType"),
    "ceiling": ("spec",),
    "door": ("spec",),
    "window": ("spec",),
    "stair": ("spec",),
    "column": ("section",),
    "beam": ("section",),
    "footing": ("steps", "bottom"),
    "profile": ("kind", "h", "b", "tw", "tf", "mass"),
    "mep": ("make",),
}
STEEL_DENSITY = 7850.0


class Refused(Exception):
    """The catalogue cannot be built: every reason, one a line."""


def load(root=ROOT):
    register = json.loads((root / "sources.json").read_text(encoding="utf-8"))
    packs = [json.loads(p.read_text(encoding="utf-8")) for p in sorted((root / "catalogue").glob("*.json"))]
    return register, packs


def _sizes(item):
    """Every length an item states, for the positive-size check."""
    for layer in item.get("layers", []):
        yield layer.get("thickness")
    spec = item.get("spec", {})
    for key in ("width", "depth", "height", "thickness", "tileWidth", "tileLength"):
        if key in spec:
            yield spec[key]
    for key, value in item.get("section", {}).items():
        if key != "kind":
            yield value
    for step in item.get("steps", []):
        yield from step.values()
    if "size" in item.get("defaults", {}):
        yield item["defaults"]["size"]
    for sizes in item.get("settings", {}).values():
        yield from sizes
    for key in ("h", "b", "tw", "tf", "mass", "width", "height", "diameter"):
        if key in item:
            yield item[key]


def check(register, packs):
    """Refuses an item without an author, a source and an allowed licence, or with impossible sizes."""
    problems = []
    allowed = set(register.get("allowedLicences", []))
    sources = register.get("sources", {})
    references = register.get("references", {})
    for key, source in sources.items():
        for field in ("title", "author", "url", "licence"):
            if not str(source.get(field, "")).strip():
                problems.append(f"source {key}: no {field}")
        if source.get("licence") and source["licence"] not in allowed:
            problems.append(f"source {key}: licence {source['licence']} is not on the allowed list")
    for key, reference in references.items():
        for field in ("title", "url"):
            if not str(reference.get(field, "")).strip():
                problems.append(f"reference {key}: no {field}")
    seen_packs = set()
    for pack in packs:
        pid, kind = pack.get("pack", "?"), pack.get("kind")
        if pid in seen_packs:
            problems.append(f"pack {pid}: listed twice")
        seen_packs.add(pid)
        if kind not in NEEDS:
            problems.append(f"pack {pid}: unknown kind {kind}")
            continue
        names = set()
        for item in pack.get("items", []):
            name = str(item.get("name", "")).strip()
            where = f"{pid} / {name or '(no name)'}"
            if not name:
                problems.append(f"{where}: no name")
            if name.lower() in names:
                problems.append(f"{where}: name used twice")
            names.add(name.lower())
            source = item.get("source", pack.get("source"))
            if source not in sources:
                problems.append(f"{where}: no source in the register ({source})")
            for ref in item.get("refs", []):
                if ref not in references:
                    problems.append(f"{where}: unknown reference {ref}")
            for field in NEEDS[kind]:
                if field not in item:
                    problems.append(f"{where}: no {field}")
            if any(not isinstance(v, (int, float)) or v <= 0 for v in _sizes(item)):
                problems.append(f"{where}: a size is missing or not above zero")
            elif kind == "profile" and all(k in item for k in NEEDS[kind]):
                # A mistyped dimension shows as a mass that does not match the listed one.
                area = 2 * item["b"] * item["tf"] + (item["h"] - 2 * item["tf"]) * item["tw"]
                ratio = item["mass"] / (area * STEEL_DENSITY)
                if not 0.97 <= ratio <= 1.08:
                    problems.append(f"{where}: its sizes give {area * STEEL_DENSITY:.1f} kg/m, listed {item['mass']}")
        if not names:
            problems.append(f"pack {pid}: no items")
    if problems:
        raise Refused("\n".join(problems))


def check_models(register, config):
    """Refuses a model library that is not pinned to one file, or states a licence off the allowed list."""
    allowed = set(register.get("allowedLicences", []))
    problems = []
    for library in config["libraries"]:
        for field in ("title", "author", "page", "url", "sha256"):
            if not str(library.get(field, "")).strip():
                problems.append(f"model library {library.get('id')}: no {field}")
        if not library.get("licences"):
            problems.append(f"model library {library.get('id')}: no licences")
        for licence in library.get("licences", {}).values():
            if licence not in allowed:
                problems.append(f"model library {library.get('id')}: licence {licence} is not on the allowed list")
    if problems:
        raise Refused("\n".join(problems))


def credits(register, packs):
    lines = ["# Design Studio BIM Library: credits", "", "Each pack's items, who made them and on what terms.", ""]
    for key, source in register["sources"].items():
        used = [(p["title"], sum(1 for i in p["items"] if i.get("source", p.get("source")) == key)) for p in packs]
        used = [(title, n) for title, n in used if n]
        if not used:
            continue
        lines += [f"## {source['title']}", "", f"- Author: {source['author']}", f"- Licence: {source['licence']}", f"- From: {source['url']}",
                  "- In: " + ", ".join(f"{title} ({n})" for title, n in used), ""]
    lines += ["## Where the sizes come from", "",
              "Only the dimensions are used; no document is copied. Items with no reference use common sizes that have not been checked against a standard.", ""]
    for key, reference in register.get("references", {}).items():
        lines.append(f"- {reference['title']}: {reference['url']} {reference.get('note', '')}".rstrip())
    return "\n".join(lines) + "\n"


# ------------------------------------------------------------ with the engine

def make_type(lapin, kind, item):
    """One type made in the open project; its id."""
    name = item["name"]
    if kind == "mep":
        return make_mep(lapin, item)
    if kind == "wall":
        made = lapin.execute("architecture.createWallType", {"name": name, "layers": item["layers"]})
    elif kind == "floor":
        made = lapin.execute("architecture.createSlabType", {"name": name, "layers": item["layers"], "predefinedType": item["predefinedType"]})
    elif kind == "ceiling":
        made = lapin.execute("architecture.createCeilingType", {"spec": {"name": name, **item["spec"]}})
    elif kind in ("door", "window"):
        made = lapin.execute("architecture.createJoineryType", {"spec": {"name": name, **item["spec"]}})
    elif kind == "stair":
        made = lapin.execute("architecture.createStairType", {"spec": {"name": name, **item["spec"]}})
    elif kind == "column":
        made = lapin.execute("structure.createColumnType", {"name": name, "section": item["section"]})
    elif kind == "beam":
        made = lapin.execute("structure.createBeamType", {"name": name, "section": item["section"]})
    elif kind == "footing":
        made = lapin.execute("structure.createPadType", {"name": name, "steps": item["steps"], "bottom": item["bottom"]})
    else:
        raise ValueError(kind)
    return made["id"]


def make_mep(lapin, item):
    """A pipe or cable system with its size lists, a device or fixture with its ports, or a conduit or tray."""
    name, make = item["name"], item["make"]
    if make == "system":
        made = lapin.execute("mep.createSystem", {"service": item["service"], "name": name, "defaults": item["defaults"]})
        if "settings" in item:
            lapin.execute("mep.setPlumbingSettings", {"systemId": made["id"], "settings": item["settings"]})
    elif make == "device":
        made = lapin.execute("mep.createDeviceType", {"kind": item["kind"], "name": name, "spec": item.get("spec", {})})
    elif make == "carrier":
        sizes = {k: item[k] for k in ("width", "height", "diameter") if k in item}
        made = lapin.execute("mep.createCarrierType", {"kind": item["kind"], "name": name, **sizes})
    else:
        raise ValueError(make)
    return made["id"]


def check_kept(pack, text):
    """A MEP pack must carry what makes it useful: every fixture's ports and every system's sizes."""
    kept = {t["name"]: t.get("attrs", {}) for t in json.loads(text)["types"]}
    for item in pack["items"]:
        attrs = kept.get(item["name"], {})
        for port in item.get("spec", {}).get("ports", []):
            there = {p["key"]: p for p in attrs.get("spec", {}).get("ports", [])}.get(port["key"])
            if not there or there["service"] != port["service"] or abs(there.get("size", 0) - port.get("size", 0)) > 1e-6:
                raise Refused(f"{pack['pack']} / {item['name']}: port {port['key']} is not in the pack as listed")
        for key, sizes in item.get("settings", {}).items():
            if attrs.get("plumbing", {}).get(key) != sizes:
                raise Refused(f"{pack['pack']} / {item['name']}: {key} is not in the pack as listed: {attrs.get('plumbing')}")


def new_project(lapin):
    lapin.call("project.new", {"plain": True})


def build_types(lapin, pack):
    new_project(lapin)
    ids = []
    for item in pack["items"]:
        try:
            ids.append(make_type(lapin, pack["kind"], item))
        except Exception as error:
            raise Refused(f"{pack['pack']} / {item['name']}: Lapin refused it: {error}") from error
    text = lapin.query("types.export", {"ids": ids, "name": pack["title"]})["text"]
    # Read back into an empty project: every item must arrive under its own name.
    new_project(lapin)
    lapin.execute("library.import", {"text": text, "ext": "lapintypes"})
    there = {t["name"] for t in lapin.query("types.list")["types"]}
    missing = [i["name"] for i in pack["items"] if i["name"] not in there]
    if missing:
        raise Refused(f"{pack['pack']}: did not come back after import: {', '.join(missing)}")
    if pack["kind"] == "mep":
        check_kept(pack, text)
    return text


def profile_library(pack):
    keys = ("name", "family", "kind", "h", "b", "tw", "tf")
    return {"format": "lapin-profiles", "version": 1, "name": pack["title"], "material": "steel", "standard": "IS",
            "description": "ISMB and ISMC sizes. Check against IS 808 before design use.",
            "profiles": [{**{k: item[k] for k in keys}, "standard": "IS", "material": "steel"} for item in pack["items"]]}


def build_profiles(lapin, pack):
    library = profile_library(pack)
    # Lapin works out each section's mass itself: it must agree with the listed one.
    summaries = lapin.query("profiles.summaries", {"profiles": library["profiles"]})
    if len(summaries) != len(pack["items"]):
        raise Refused(f"{pack['pack']}: Lapin read {len(summaries)} of {len(pack['items'])} profiles")
    for item, summary in zip(pack["items"], summaries):
        mass = find_mass(summary)
        if mass is None or abs(mass / item["mass"] - 1) > 0.08:
            raise Refused(f"{pack['pack']} / {item['name']}: Lapin works out {mass} kg/m, listed {item['mass']}")
    return json.dumps(library, indent=2) + "\n"


def find_mass(summary):
    """The mass per metre in a profile summary, wherever the engine puts it."""
    if isinstance(summary, dict):
        if isinstance(summary.get("mass"), (int, float)):
            return float(summary["mass"])
        for value in summary.values():
            found = find_mass(value)
            if found is not None:
                return found
    return None


def import_models(lapin, out, index, batch=40):
    """Every converted model taken by the engine, a fresh project now and then so none grows large."""
    for n, model in enumerate(index["models"]):
        if n % batch == 0:
            new_project(lapin)
        args = {"data": base64.b64encode((out / model["file"]).read_bytes()).decode("ascii"), "name": model["name"],
                "licence": model["licence"], "source": f"{model['author']}, {model['source']}", "group": model["category"],
                "predefined": model["predefined"], "size": model["size"], "slots": model["slots"]}
        try:
            lapin.execute("furniture.importModel", args)
        except Exception as error:
            raise Refused(f"model {model['file']}: Lapin refused it: {error}") from error
        if n % 100 == 99:
            print(f"imported {n + 1} models", flush=True)
    print(f"Lapin took all {len(index['models'])} models")


def main(argv=None):
    args = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    args.add_argument("--check", action="store_true", help="only check the catalogue")
    args.add_argument("--out", help="folder to write the credits and packs into")
    args.add_argument("--port", type=int, help="port of a running Lapin engine")
    args.add_argument("--models", action="store_true", help="also build the furniture and fixture models")
    args.add_argument("--cache", default=str(ROOT.parent / ".library-cache"), help="where the model libraries are downloaded to")
    a = args.parse_args(argv)
    register, packs = load()
    try:
        check(register, packs)
        check_models(register, models.settings())
        total = sum(len(p["items"]) for p in packs)
        print(f"{total} items in {len(packs)} packs: every one has an author, a source and an allowed licence.")
        if a.check or not a.out:
            return 0
        out = pathlib.Path(a.out)
        out.mkdir(parents=True, exist_ok=True)
        files = {"CREDITS.md": credits(register, packs)}
        if a.port:
            from lapinbim import Lapin

            lapin = Lapin(port=a.port)
            for pack in packs:
                if pack["kind"] == "profile":
                    files[f"design-studio-{pack['pack']}.lapinprofiles"] = build_profiles(lapin, pack)
                else:
                    files[f"design-studio-{pack['pack']}.lapintypes"] = build_types(lapin, pack)
                print(f"built {pack['pack']}: {len(pack['items'])}")
        if a.models:
            index = models.build(out, pathlib.Path(a.cache))
            files["CREDITS-models.md"] = models.credits(index)
            print(f"{len(index['models'])} models converted, {len(index['leftOut'])} left out")
            if a.port:
                import_models(lapin, out, index)
        sums = []
        for name, text in files.items():
            data = text.encode("utf-8")
            (out / name).write_bytes(data)
            sums.append(f"{hashlib.sha256(data).hexdigest()}  {name}")
        if a.models:
            for path in sorted((out / "models").rglob("*")):
                if path.is_file():
                    sums.append(f"{hashlib.sha256(path.read_bytes()).hexdigest()}  {path.relative_to(out).as_posix()}")
        (out / "SHA256SUMS").write_text("\n".join(sums) + "\n", encoding="utf-8")
        print(f"wrote {len(files)} files to {out}")
        return 0
    except Refused as why:
        print(f"Refused:\n{why}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
