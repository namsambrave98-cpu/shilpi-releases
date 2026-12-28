#!/usr/bin/env python3
"""Draws nearly every kind of 2D object, saves it as DWG and DXF, opens those again and compares object by object.
With drawings after it, each is opened, everything in it is moved, and the saved file is compared the same way.

    python3 tools/dwg/check_save.py build/linux-x64/bin/design-studio-cli [drawing.dwg ...]

The same library writes and reads, so this shows that nothing is lost on our side, not that another program opens the file.
"""
import collections, difflib, os, re, subprocess, sys, tempfile
from concurrent.futures import ThreadPoolExecutor

DRAW = r"""
draft.layer('Walls',{color:1,linetype:'DASHED',lineweight:0.5})
draft.layer('Notes',{color:3})
const c=(n,...a)=>draft[n](...a)
c('LINE',[0,0],[1000,0],[1000,500]); c('CIRCLE',[200,200],60); const arc=draft.ARC([300,300],[350,350],[400,300]); c('ELLIPSE',[500,200],[600,200],30)
c('PLINE',[0,600],[300,600],[300,800]); c('RECTANG',[400,600],[700,800]); c('POLYGON',6,[850,700],'I',80); c('SPLINE',[0,900],[100,1000],[200,900],[300,1000]); c('SPLINE',[400,900],[500,1000],[600,900],'C')
c('POINT',[10,10]); c('XLINE',[0,0],[1,2]); c('RAY',[0,0],[3,1]); c('DONUT',20,40,[900,100],null); c('SOLID',[1100,0],[1200,0],[1100,100],[1200,100],null)
c('TEXT',[0,1200],25,0,'Left text'); c('TEXT','J','MC',[500,1200],25,30,'Middle Centre'); c('TEXT','J','TR',[900,1200],25,0,'Top Right 100%%d'); c('TEXT','J','R',[900,1300],25,0,'Right Ø12 ±0.5')
c('MTEXT',[0,1400],[400,1300],'A long note that wraps over\nmore lines {x} \\ back')
c('HATCH',[550,700]); c('HATCH','P','ANSI31',20,0,[200,200])
const circ=draft.CIRCLE([200,200],60); const rec=draft.RECTANG([400,600],[700,800]);
c('HATCH','P','ANSI31',20,0,[550,700]); c('HATCH','P','SOLID',[200,200])
c('GRADIENT',[200,200])
c('DIMLINEAR',[0,0],[1000,0],[500,-100]); c('DIMALIGNED',[0,600],[300,800],[100,900])
c('DIMRADIUS',circ.at([260,200]),[300,300]); c('DIMDIAMETER',circ.at([200,260]),[100,300]); c('DIMANGULAR',null,[0,0],[100,0],[100,100],[150,50])
c('DIMORDINATE',[400,600],[400,500]); c('DIMARC',arc.at([350,350]),[350,420])
c('DIMJOGGED',circ.at([140,200]),[50,200],[80,220],[100,200]); c('LEADER',[700,800],[800,900],[850,900],null,'Leader note'); c('MLEADER',[700,600],[800,500],null,'Multi leader'); c('TOLERANCE',[0,-300])
c('-TABLE',3,2,[0,-500]); c('MLINE',[1200,0],[1200,500],[1500,500],null)
c('REVCLOUD',[1600,0],[2000,300]); c('WIPEOUT',[1600,500],[1800,500],[1800,700],null)
c('ATTDEF','NO','Number?','7',[2100,100],25,0); c('RECTANG',[2080,80],[2200,200])
const os=draft.objects(); 
const last=os.slice(-2); c('BLOCK','desk',[2080,80],last,null); c('INSERT','desk',[2500,100],1,1,0,'42')
c('INSERT','desk',[2800,100],2,2,30,'43')

draft.space('Layout1'); c('MVIEW',[20,20],[200,150]); c('TEXT',[20,10],3,0,'Sheet words'); draft.space('')
c('SETVAR','TABLEOBJECTS',1)
"""
MOVE = "draft.MOVE(draft.objects(),[0,0],[100,50])"
# Told another way in the file, and drawn the same: where on its line a dimension is held, a leader's height that
# came from its style, the place of an attribute's own text, and the fit points of a closed curve.
SAME = {("DIMENSION", "v"), ("LEADER", "ht"), ("ATTDEF", "attributes"), ("SPLINE", "ft"), ("HATCH", "ft")}
SKIP = {"h", "bp", "so", "gr"}


def load(path):
    out, block = [], ""
    for line in open(path, encoding="utf-8").read().split("\n"):
        f = line.split("\t")
        if f[0] == "B": block = f[1]
        elif f[0] == "/B": block = ""
        elif f[0] == "E":
            d, loops = {}, []
            for q in f[2:]:
                k, _, v = q.partition("=")
                if k in ("lo", "pl"): loops.append(v)
                elif k not in SKIP: d[k] = v
            out.append((block, f[1], d, loops, []))
        elif f[0] == "A" and out: out[-1][4].append(f[1:6])
    # Blocks named *... are pictures and made anew. Objects are compared within their block or sheet.
    by = collections.defaultdict(list)
    for e in out:
        if not e[0].startswith("*"): by[(e[0], e[2].get("sp", ""))].append(e)
    return by


def numbers(s):
    try: return [float(x) for x in re.split("[;,|]", s)]
    except ValueError: return None


def alike(a, b):
    if a == b: return True
    if a is None or b is None: return False
    a, b = re.sub(r"^LINEAR\|", "", a), re.sub(r"^LINEAR\|", "", b)
    x, y = numbers(a), numbers(b)
    return x is not None and y is not None and len(x) == len(y) and all(abs(p - q) <= 1e-7 * (1 + abs(p) + abs(q)) for p, q in zip(x, y))


def compare(was, now):
    faults, a, b = collections.Counter(), load(was), load(now)
    total = sum(len(v) for v in a.values())
    key = lambda e: (e[1],) + tuple(round(x, 1) for x in (numbers(e[2].get("v", "")) or [0])[:2])
    for k in a.keys() | b.keys():
        p, q = a[k], b[k]
        pairs = []
        for op, i, j, m, n in difflib.SequenceMatcher(None, [key(e) for e in p], [key(e) for e in q], autojunk=False).get_opcodes():
            if op == "equal" or (op == "replace" and j - i == n - m): pairs += zip(p[i:j], q[m:n])
            else: faults[f"{op}: {[e[1] for e in p[i:j]][:8]} became {[e[1] for e in q[m:n]][:8]}"] += 1
        for e, g in pairs:
            why = ["kind"] if e[1] != g[1] else [x for x in e[2].keys() | g[2].keys() if not (x == "bl" and e[1] == "DIMENSION") and not alike(e[2].get(x), g[2].get(x))]
            if len(e[3]) != len(g[3]) or not all(map(alike, e[3], g[3])): why.append("loops")
            if len(e[4]) != len(g[4]) or not all(alike(x, y) for r, s in zip(sorted(e[4]), sorted(g[4])) for x, y in zip(r, s)): why.append("attributes")
            if e[2].get("dm") == "ArcLength": continue       # saved as its picture: the library cannot write that kind
            if now.endswith("dxf-back.akd") and "|" in e[2].get("bl", ""): why = [w for w in why if w != "bl"]   # blends lose their exact colours in DXF
            for w in why:
                if (e[1], w) not in SAME: faults[f"{e[1]} {w}: {str(e[2].get(w))[:80]} became {str(g[2].get(w))[:80]}"] += 1
    return total, faults


def run(*a):
    r = subprocess.run([cli, *a], capture_output=True, text=True)
    if r.returncode: raise SystemExit(f"{' '.join(a)}\n{r.stdout}{r.stderr}")


def one(job):
    name, script, source, ending = job
    base = os.path.join(folder, re.sub(r"\W", "_", name) + ending[1:])
    open(base + ".js", "w").write(script)
    run("script", base + ".js", *(["-i", source] if source else []), "-o", base + ".akd", "-o", base + ending)
    run("convert", base + ending, base + "-back.akd")
    return name, ending, *compare(base + ".akd", base + "-back.akd")


cli, folder = os.path.abspath(sys.argv[1]), tempfile.mkdtemp()
jobs = [("every kind", DRAW, None, ".dwg"), ("every kind", DRAW, None, ".dxf")] + [(os.path.basename(p), MOVE, os.path.abspath(p), ".dwg") for p in sys.argv[2:]]
bad = 0
with ThreadPoolExecutor(4) as pool:
    for name, ending, total, faults in pool.map(one, jobs):
        print(f"{name} as {ending[1:]}: {total} objects, {'all come back the same' if not faults else str(sum(faults.values())) + ' differ'}")
        for w, n in faults.most_common(12): print(f"   {n} x {w}")
        bad += len(faults)
sys.exit(1 if bad else 0)
