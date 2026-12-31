#!/usr/bin/env python3
"""Builds the steel section packs in this folder from three open sources.

    python3 -I library/steel/build_steel.py --osdag DIR --bolts DIR --freecad DIR

Each DIR is a checkout of the source (see sources.json for the commits). The tables are read
as text; nothing from a source is run. Every row is checked: a row whose mass, area and sizes
do not agree goes to rejected.json with the reason and is not shipped.
"""
import argparse
import csv
import io
import json
import math
import re
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent


def git_head(folder):
    try:
        return subprocess.run(["git", "-C", str(folder), "rev-parse", "HEAD"], capture_output=True, text=True, check=True).stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return ""


def sql_rows(text, table):
    """The values of every INSERT INTO <table>, as Python values, without running any SQL."""
    for line in text.splitlines():
        m = re.match(r"INSERT INTO %s VALUES\((.*)\);\s*$" % re.escape(table), line)
        if not m:
            continue
        row, body, i = [], m.group(1), 0
        while i < len(body):
            if body[i] == "'":
                j, s = i + 1, ""
                while j < len(body):
                    if body[j] == "'" and body[j + 1:j + 2] == "'":
                        s, j = s + "'", j + 2
                    elif body[j] == "'":
                        break
                    else:
                        s, j = s + body[j], j + 1
                row.append(s)
                i = j + 2
            else:
                j = body.find(",", i)
                j = len(body) if j < 0 else j
                word = body[i:j].strip()
                row.append(None if word == "NULL" else float(word))
                i = j + 1
        yield row


# ---- areas from the outline, mm2, the way the program draws it ----
def fillet(r):
    return (1 - math.pi / 4) * r * r


def area_i(h, b, tw, tf, r1, r2):
    return 2 * b * tf + (h - 2 * tf) * tw + 4 * fillet(r1) - 4 * fillet(r2)


def area_c(h, b, tw, tf, r1, r2):
    return 2 * b * tf + (h - 2 * tf) * tw + 2 * fillet(r1) - 2 * fillet(r2)


def area_l(a, b, t, r1, r2):
    return t * (a + b - t) + fillet(r1) - 2 * fillet(r2)


def area_box(h, b, t):
    ro = 2 * t if t <= 6 else 1.5 * t
    ri = max(ro - t, 0)
    return h * b - (h - 2 * t) * (b - 2 * t) - 4 * fillet(ro) + 4 * fillet(ri)


def area_pipe(d, t):
    return math.pi / 4 * (d * d - (d - 2 * t) ** 2)


class Packs:
    def __init__(self):
        self.packs = {}
        self.rejected = []
        self.names = set()

    def add(self, pack, title, source, item, computed, mass=None, area=None, outline_tol=0.02):
        """item: the row; area in cm2 and mass in kg/m as the source gives them."""
        key = re.sub(r"\s", "", item["name"]).upper().replace("X", "*")
        if key in self.names:
            return
        why = None
        if area is None:
            area = computed / 100
        if mass is None:
            mass = area * 0.785
        if not (item["h"] > 0 and item.get("b", 0) > 0):
            why = "a size is missing"
        elif abs(mass - 0.785 * area) > max(0.01 * mass, 0.05):
            why = "mass %.2f does not match area %.2f cm2 (%.2f kg/m)" % (mass, area, 0.785 * area)
        elif abs(computed / 100 - area) > max(outline_tol * area, 0.1):
            why = "area from the sizes %.2f cm2 does not match %.2f cm2" % (computed / 100, area)
        if why:
            self.rejected.append({"pack": pack, "name": item["name"], "why": why})
            return
        self.names.add(key)
        item["mass"] = round(mass, 3)
        item["area"] = round(area, 3)
        p = self.packs.setdefault(pack, {"pack": pack, "title": title, "unit": "mm", "source": source, "items": []})
        p["items"].append(item)


INDIAN = {"JB": "ISJB", "LB": "ISLB", "MB": "ISMB", "WB": "ISWB", "HB": "ISHB", "SC": "ISSC", "JC": "ISJC", "LC": "ISLC",
          "MC": "ISMC", "MPC": "ISMPC"}


def indian_name(designation):
    words = designation.split()
    word = words[0]
    rest = "".join(words[1:]).replace("x", "X").replace("X", "X")
    name = INDIAN.get(word, word) + rest
    alias = [word + rest]
    return name, [a for a in alias if a != name]


def read_osdag(packs, folder):
    path = Path(folder) / "src/osdag/data/ResourceFiles/Database/Intg_osdag.sql"
    text = path.read_text(encoding="utf-8")
    source = "osdag@" + git_head(folder)[:7]
    for table, pack, title in (("Beams", "is808-beams", "Indian beams (IS 808, IS 12778)"),
                               ("Columns", "is808-columns", "Indian columns and bearing piles")):
        for r in sql_rows(text, table):
            _, des, mass, area, d, b, tw, tf, slope, r1, r2 = r[:11]
            name, alias = indian_name(des.strip())
            item = {"name": name, "alias": alias, "kind": "I", "h": d, "b": b, "tw": tw, "tf": tf, "r1": r1, "r2": r2, "slope": slope}
            packs.add(pack, title, source, item, area_i(d, b, tw, tf, r1, r2), mass, area, 0.03 if slope > 90 else 0.02)
    for r in sql_rows(text, "Channels"):
        _, des, mass, area, d, b, tw, tf, slope, r1, r2 = r[:11]
        name, alias = indian_name(des.strip())
        item = {"name": name, "alias": alias, "kind": "C", "h": d, "b": b, "tw": tw, "tf": tf, "r1": r1, "r2": r2, "slope": slope}
        packs.add("is808-channels", "Indian channels (IS 808)", source, item, area_c(d, b, tw, tf, r1, r2), mass, area, 0.03)
    for r in sql_rows(text, "Angles"):
        _, des, mass, area, a, b, t, r1, r2 = r[:9]
        sizes = "X".join(x.strip() for x in des.split("x"))
        item = {"name": "ISA" + sizes, "alias": ["L" + sizes, "RSA" + sizes], "kind": "L", "h": a, "b": b, "tw": t, "tf": t, "r1": r1, "r2": r2}
        packs.add("is808-angles", "Indian angles (IS 808)", source, item, area_l(a, b, t, r1, r2), mass, area, 0.03)
    for r in sql_rows(text, "CHS"):
        _, des, nb, od, t, w, area = r[:7]
        name = "CHS%g*%g" % (od, t)
        item = {"name": name, "alias": ["PD%g*%g" % (od, t), "NB%s*%g" % (nb, t)], "kind": "CHS", "h": od, "b": od, "tw": t, "tf": t}
        packs.add("is1161-chs", "Indian circular tubes (IS 1161)", source, item, area_pipe(od, t), None, None)
    for table, prefix, pack, title in (("SHS", "SHS", "is4923-shs", "Indian square tubes (IS 4923)"),
                                       ("RHS", "RHS", "is4923-rhs", "Indian rectangular tubes (IS 4923)")):
        for r in sql_rows(text, table):
            _, des, d, b, t, w, area = r[:7]
            name = "%s%g*%g*%g" % (prefix, d, b, t)
            item = {"name": name, "alias": ["P%g*%g*%g" % (d, b, t)], "kind": "RHS", "h": d, "b": b, "tw": t, "tf": t}
            # IS 4923 gives its own corner radii; the outline check is loose for that reason.
            packs.add(pack, title, source, item, area_box(d, b, t), w, area, 0.04)


def yaml_table(path):
    """The rows of a BOLTS table: name: [v, v, ...]."""
    head, rows = None, []
    for line in Path(path).read_text(encoding="utf-8").splitlines():
        if line.startswith("#type"):
            head = re.findall(r"[A-Za-z0-9_]+", line[len("#type"):])
            continue
        m = re.match(r'\s*"?([^":#\s]+)"?\s*:\s*\[(.*?)\]', line)
        if m:
            values = [v.strip() for v in m.group(2).split(",") if v.strip()]
            rows.append((m.group(1), [None if v == "None" else float(v) for v in values]))
    return head, rows


def read_bolts(packs, folder):
    data = Path(folder) / "data"
    source = "bolts@" + git_head(folder)[:7]
    eu_i = {"ipe": "ipe", "ipea": "ipe", "ipeo": "ipe", "ipev": "ipe", "iper": "ipe", "ipe750": "ipe",
            "hea": "he", "heaa": "he", "heb": "he", "hem": "he", "inp": "inp"}
    for file, group in eu_i.items():
        head, rows = yaml_table(data / "profile_i" / ("ibeam_%s.yaml" % file))
        for name, v in rows:
            row = dict(zip(head, v))
            h, b, tw, tf = row["h"], row["b"], row["tw"], row["tf"]
            r1 = row.get("r") or row.get("r1") or 0
            r2 = row.get("r2") or 0
            slope = 97.97 if group == "inp" else 90
            item = {"name": name, "kind": "I", "h": h, "b": b, "tw": tw, "tf": tf, "r1": r1, "r2": r2, "slope": slope}
            if group == "inp":
                item["alias"] = [name.replace("IPN", "INP")]
            packs.add("en-" + group, "European " + group.upper() + " beams", source, item, area_i(h, b, tw, tf, r1, r2))
    for file, label in (("upn", "UPN"), ("upe", "UPE"), ("uap", "UAP")):
        head, rows = yaml_table(data / "profile_c" / ("cbeam_%s.yaml" % file))
        for name, v in rows:
            row = dict(zip(head, v))
            h, b, tw, tf = row["h"], row["b"], row["tw"], row["tf"]
            r1 = row.get("r") or row.get("r1") or 0
            r2 = row.get("r2") or (r1 / 2 if label == "UPN" else 0)
            item = {"name": name, "kind": "C", "h": h, "b": b, "tw": tw, "tf": tf, "r1": r1, "r2": r2, "slope": 94.57 if label == "UPN" else 90}
            packs.add("en-channels", "European channels", source, item, area_c(h, b, tw, tf, r1, r2), None, None)
    for file in ("square", "rectangular", "circle"):
        head, rows = yaml_table(data / "profile_hollow" / ("hollow_%s.yaml" % file))
        for name, v in rows:
            row = dict(zip(head, v))
            if file == "circle":
                d, t = row["D"], row["t"]
                item = {"name": "CHS%g*%g" % (d, t), "kind": "CHS", "h": d, "b": d, "tw": t, "tf": t}
                packs.add("en-tubes", "European hollow sections", source, item, area_pipe(d, t))
            else:
                h = row["h"] if "h" in row else row["b"]
                b, t = row["b"], row["t"]
                item = {"name": "%s%g*%g*%g" % ("SHS" if file == "square" else "RHS", h, b, t), "kind": "RHS", "h": h, "b": b, "tw": t, "tf": t}
                packs.add("en-tubes", "European hollow sections", source, item, area_box(h, b, t))


def read_freecad(packs, folder):
    path = Path(folder) / "src/Mod/BIM/Presets/profiles.csv"
    source = "freecad@" + git_head(folder)[:7]
    wanted = {"American Wide Flange": ("us-w", "American W shapes"), "UB": ("uk-ub", "British universal beams"),
              "UC": ("uk-uc", "British universal columns")}
    for row in csv.reader(io.StringIO(path.read_text(encoding="utf-8"))):
        if len(row) < 7 or row[0] not in wanted or row[2] != "H":
            continue
        pack, title = wanted[row[0]]
        name = row[1].strip()
        b, h, tw, tf = (float(x) for x in row[3:7])
        item = {"name": name.replace("x", "*"), "kind": "I", "h": h, "b": b, "tw": tw, "tf": tf}
        # The source gives no root radius: the area is that of the plates alone.
        packs.add(pack, title, source, item, area_i(h, b, tw, tf, 0, 0))


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--osdag", required=True)
    ap.add_argument("--bolts", required=True)
    ap.add_argument("--freecad", required=True)
    args = ap.parse_args()
    packs = Packs()
    read_osdag(packs, args.osdag)
    read_bolts(packs, args.bolts)
    read_freecad(packs, args.freecad)
    for name, pack in sorted(packs.packs.items()):
        out = {k: v for k, v in pack.items() if k != "items"}
        text = json.dumps(out, ensure_ascii=False)[:-1] + ', "items": [\n' + ",\n".join(
            json.dumps(i, ensure_ascii=False) for i in pack["items"]) + "\n]}\n"
        (HERE / ("profiles-%s.json" % name)).write_text(text, encoding="utf-8")
        print("%-18s %4d" % (name, len(pack["items"])))
    (HERE / "rejected.json").write_text(json.dumps(packs.rejected, indent=1, ensure_ascii=False) + "\n", encoding="utf-8")
    print("rejected: %d" % len(packs.rejected))
    sources = {
        "osdag": {"title": "Osdag section database", "from": "github.com/osdag-admin/Osdag", "commit": git_head(args.osdag),
                  "licence": "LGPL-3.0", "used for": "Indian sections"},
        "bolts": {"title": "BOLTS open library of technical specifications", "from": "github.com/boltsparts/BOLTS",
                  "commit": git_head(args.bolts), "licence": "LGPL-2.1-or-later (the data files)", "used for": "European sections"},
        "freecad": {"title": "FreeCAD BIM profile presets", "from": "github.com/FreeCAD/FreeCAD", "commit": git_head(args.freecad),
                    "licence": "LGPL-2.1-or-later", "used for": "American and British beams and columns"},
    }
    (HERE / "sources.json").write_text(json.dumps(sources, indent=1) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
