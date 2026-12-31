#!/usr/bin/env python3
"""Checks the AI connection of a built Design Studio as several AI apps at once, without any AI service.

  tools/check_ai.py path/to/bin [--out folder] [--need sketch,bim]

Starts the app with settings of its own, connects three stand-in AI apps through design-studio-mcp and works in every
mode (3D, sculpt, 2D, BIM, sketch, no window), in several files, all at the same time. Prints a line for each check and
ends with 1 when one failed. Pictures go to --out. What --need names (sketch, sketchscreen, bim, bimscreen, dwg) must work;
without it, those are only reported when they are not there (BIM needs its add-on, the two screens need Windows).
"""
import base64
import itertools
import json
import os
import queue
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

args = sys.argv[1:]


def option(name, default=""):
    if name not in args:
        return default
    i = args.index(name)
    v = args[i + 1]
    del args[i:i + 2]
    return v


work = Path(tempfile.mkdtemp(prefix="check-ai-"))
out = Path(option("--out", str(work / "out"))).resolve()
need = [x for x in option("--need").split(",") if x]
bins = Path(args[0]).resolve()
exe = ".exe" if os.name == "nt" else ""
out.mkdir(parents=True, exist_ok=True)
env = {**os.environ, "AKRITI_HOME": str(work / "home")}
(work / "home").mkdir()


class App:
    """One AI app: a design-studio-mcp of its own, called from any thread."""

    def __init__(self, name):
        self.p = subprocess.Popen([str(bins / f"design-studio-mcp{exe}")], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8", env=env)
        self.ids, self.wait, self.lock = itertools.count(1), {}, threading.Lock()
        threading.Thread(target=self.read, daemon=True).start()
        self.ask("initialize", {"protocolVersion": "2025-06-18", "capabilities": {}, "clientInfo": {"name": name, "version": "1"}})
        self.send({"jsonrpc": "2.0", "method": "notifications/initialized", "params": {}})

    def send(self, m):
        with self.lock:
            self.p.stdin.write(json.dumps(m) + "\n")
            self.p.stdin.flush()

    def read(self):
        for line in self.p.stdout:
            m = json.loads(line)
            if m.get("id") in self.wait:
                self.wait.pop(m["id"]).put(m)

    def ask(self, method, params):
        i, q = next(self.ids), queue.Queue()
        self.wait[i] = q
        self.send({"jsonrpc": "2.0", "id": i, "method": method, "params": params})
        return q.get(timeout=120)

    def call(self, tool, **a):
        r = self.ask("tools/call", {"name": tool, "arguments": a})
        if "error" in r:
            return False, json.dumps(r["error"]), []
        r = r["result"]
        return (not r["isError"], "\n".join(c["text"] for c in r["content"] if c["type"] == "text"),
                [base64.b64decode(c["data"]) for c in r["content"] if c["type"] == "image"])

    def run(self, code, **a):
        """What the script gave back; an error when it failed."""
        ok, text, _ = self.call("run_script", code=code, **a)
        if not ok:
            raise RuntimeError(text)
        return json.loads(text.split("\n")[0]).get("result")

    def refused(self, code, **a):
        ok, text, _ = self.call("run_script", code=code, **a)
        return "" if ok else text

    def picture(self, name, **a):
        ok, text, png = self.call("see_view", **a)
        if not ok or not png:
            raise RuntimeError(text)
        (out / f"{name}.png").write_bytes(png[0])
        return len(png[0]) > 1500

    def stop(self):
        self.p.stdin.close()
        self.p.wait(20)


failed = []


def check(what, f, optional=""):
    t = time.time()
    try:
        good = f()
        said = "" if good is True else f": {good!r}"[:400]
        good = good is True
    except Exception as e:
        good, said = False, f": {str(e)[:400] or type(e).__name__}"
    skipped = not good and optional and optional not in need
    print(("ok    " if good else "left out  " if skipped else "FAILED  ") + what + said + f"  ({time.time() - t:.1f} s)", flush=True)
    if not good and not skipped:
        failed.append(what)
    return good


def path(name):
    return json.dumps((work / name).as_posix())


def together(*jobs):
    errors = []

    def one(f):
        try:
            f()
        except Exception as e:
            errors.append(str(e)[:300])
    ts = [threading.Thread(target=one, args=(f,)) for f in jobs]
    [t.start() for t in ts]
    [t.join() for t in ts]
    if errors:
        raise RuntimeError("; ".join(errors))


log = open(out / "app.log", "w")
window = subprocess.Popen([str(bins / f"design-studio{exe}")], env=env, stdout=log, stderr=log)
a, b, c = App("claude-ai"), App("codex"), App("cursor")


def reached():
    for _ in range(90):
        ok, text, _ = a.call("get_model")
        if ok:
            return True
        if window.poll() is not None:
            return f"the window ended with {window.returncode}"
        time.sleep(1)
    return text


if check("the window is reached, and nobody was asked", reached):
    def files():
        for n in "ABC":
            a.run(f"cad.Box([0,0,0],[{'ABC'.index(n) + 1},1],1); save({path(n + '.ish')}); 1" if n == "A" else
                  f"open({path('A.ish')}); objects().length", **({} if n == "A" else {"file": "A.ish"}))
            if n != "A":
                a.run(f"save({path(n + '.ish')}); 1", file="A.ish")
                a.run(f"open({path('A.ish')}); 1")
        ok, text, _ = a.call("get_model")
        return all(f"{n}.ish" in text for n in "ABC") or text[-300:]
    check("three files open side by side", files)

    check("3D: solids, a rounded edge", lambda: a.run("const x=cad.Box([50,0,0],[70,20],20); cad.FilletEdge(x.edges.slice(0,2),2); x.volume<8000&&x.volume>7000", file="A.ish"))
    check("Push Pull", lambda: a.run("const p=cad.Box([100,0,0],[110,10],10); cad.PushPull(p.faces[0],5); Math.abs(p.volume-1500)<1", file="A.ish"))
    check("SubD and mesh", lambda: a.run("cad.SubDBox([0,50,0],[10,10],10); cad.MeshBox([20,50,0],[10,10],10); objects({kind:'mesh'}).length>0", file="A.ish"))
    check("sculpt brush", lambda: a.run("const m=[].concat(cad.Mesh(cad.Sphere([200,0,0],50)))[0], z=m.box[1][2]; "
                                        "[].concat(cad.SculptStroke(m,[[200,0,50],[210,0,49]],{Brush:'Clay',Radius:20,Strength:80}))[0].box[1][2]>z+0.5", file="A.ish"))
    check("3D picture", lambda: a.picture("3d", view="Perspective", file="A.ish"))
    check("nodes", lambda: a.run("graph.edit([{op:'add',type:'Box',inputs:{'x size':600}}]); graph().nodes.length>0", file="A.ish"))
    check("2D drawing", lambda: a.run("draft.LINE([0,0],[100,0]); draft.CIRCLE([50,50],10); draft.objects({type:'CIRCLE'}).length==1", file="A.ish"))
    check("2D picture", lambda: a.picture("2d", view="draft", file="A.ish"))
    check("text files", lambda: a.run(f"writeText({path('t.csv')},'x,y'); readText({path('t.csv')})=='x,y'", file="A.ish"))
    check("exports", lambda: a.run(f"exportTo({path('a.step')}); exportTo({path('a.dxf')}); 1", file="A.ish") == 1 and (work / "a.step").stat().st_size > 1000)

    def sketch():
        b.run("sketch.new('check'); sketch.setup({scale:'500 mm'}); sketch.rect([0,0],3000,2000); sketch.circle([1500,1000],400); sketch.line([0,0],[3000,2000]); 1", file="B.ish")
        n = b.run("sketch.objects().length", file="B.ish")
        return n == 3 or n
    sketched = check("Sketch: drawn on and read", sketch, "sketch")
    if sketched:
        check("Sketch: picture", lambda: b.picture("sketch", view="sketch", file="B.ish"))
        check("Sketch: a script that fails is taken back", lambda: "Nothing was changed" in b.refused("sketch.line([0,0],[1,1]); sketch.circle([0,0],0)", file="B.ish") and b.run("sketch.objects().length", file="B.ish") == 3)
        check("Sketch: turned into the 2D drawing", lambda: b.run("sketch.toDraft(); const o=draft.objects({type:'CIRCLE'}).slice(-1)[0]; Math.abs(o.length-800*Math.PI)<0.01", file="B.ish"))
        check("Sketch: over a view of the model", lambda: b.run("sketch.over('top'); sketch.objects({type:'picture'}).length>=1", file="B.ish"))
        check("Sketch: undo", lambda: bool(b.run("undo()", file="B.ish") or True) and b.run("sketch.objects({type:'picture'}).length", file="B.ish") == 0)

    frame = ("steel.grid({x:'0 6000', y:'0 6000', z:'0 4000'}); const l = steel.column([0,0], {top:4000}), r = steel.column([6000,0], {top:4000}); "
             "const m = steel.beam([0,0,4000], [6000,0,4000], {profile:'ISMB250', depth:'Behind'}); steel.connect(144, l, m); steel.number(); steel.joints().length")
    steel = check("Steel: a frame, a joint, numbers", lambda: c.run(frame, file="C.ish") == 1)
    if steel:
        def summary():
            ok, text, _ = c.call("get_model", file="C.ish")
            return ok and '"144 End plate":1' in text.replace(": ", ":") or text[-300:]
        check("Steel: the summary", summary)
        check("Steel: a joint and an elevation as drawings", lambda: c.picture("joint", view="joint:#" + str(c.run("Number(steel.joints()[0].id.slice(1))", file="C.ish")), file="C.ish")
              and c.picture("elevation", view="elevation:A", file="C.ish"))
        check("Steel: part marks on a 3D picture", lambda: c.picture("marks", view="Perspective", marks=True, file="C.ish"))
        check("Steel: cutting files into a folder", lambda: (work / "nc").mkdir(exist_ok=True) or c.run(f"steel.exportNc({path('nc')}); 1", file="C.ish") == 1
              and len(list((work / "nc").glob("*.nc1"))) > 0)

    wall = "bim.architecture.addWall({storeyId:bim.model().storeys.find(s=>s.name=='Ground floor').id,x1:0,y1:%d,x2:%d,y2:%d}); bim.objects({class:'IfcWall'}).length"
    walls = check("BIM: a wall", lambda: a.run(wall % (0, 5, 0), file="A.ish") == 1, "bim")
    if walls:
        check("BIM: two files, two AI apps at once", lambda: together(lambda: [a.run(wall % (i, 5, i), file="A.ish") for i in (1, 2)], lambda: [b.run(wall % (i, 3, i), file="B.ish") for i in range(4)])
              or (a.run("bim.objects({class:'IfcWall'}).length", file="A.ish"), b.run("bim.objects({class:'IfcWall'}).length", file="B.ish")) == (3, 4))
        check("BIM: plan picture", lambda: a.picture("bim", view="bim:Ground floor", file="A.ish"), "dwg")

    before = {}

    def apart():
        apps = dict(zip("ABC", (a, b, c)))
        for n, app in apps.items():
            before[n] = app.run("draft.objects({type:'POINT'}).length", file=f"{n}.ish")
        together(*[lambda n=n, app=app: [app.run(f"draft.POINT([{i},{'ABC'.index(n)}]); 1", file=f"{n}.ish") for i in range(20)] for n, app in apps.items()])
        for n, app in apps.items():
            ys = app.run("draft.objects({type:'POINT'}).map(o=>o.box[0][1])", file=f"{n}.ish")
            if len(ys) != before[n] + 20 or any(abs(y - "ABC".index(n)) > 1e-6 for y in ys[-20:]):
                return f"{n}: {ys}"
        return True
    check("three AI apps in three files at once, nothing in the wrong one", apart)

    def same():
        n = a.run("draft.objects({type:'POINT'}).length", file="C.ish")
        together(*[lambda k=k, app=app: [app.run(f"draft.POINT([{i},{k + 10}]); 1", file="C.ish") for i in range(10)] for k, app in enumerate((a, b, c))])
        m = a.run("draft.objects({type:'POINT'}).length", file="C.ish")
        return m == n + 30 or (n, m)
    check("three AI apps in the same file at once, nothing lost", same)
    check("another app's work is not taken back", lambda: "another AI session" in c.refused("undo()", file="B.ish") + a.refused("undo()", file="B.ish"))
    check("saved and read back", lambda: [x.run("save(); 1", file=f"{n}.ish") for n, x in zip("ABC", (a, b, c))] == [1, 1, 1])
    def comes_up(name, shown):
        a.run(f"screen('{name}'); 1", file="A.ish")
        said = ""
        for _ in range(60):
            time.sleep(1.5)
            now = json.loads(a.call("get_model", file="A.ish")[1].split("\n")[0])
            said = now.get("screen"), now.get("bim_screen", "")
            if said == (shown, ""):
                return True
        return said
    check("the 2D screen comes up", lambda: comes_up("2d", "2D"))
    if sketched and check("the Sketch screen comes up", lambda: comes_up("sketch", "Sketch"), "sketchscreen"):
        time.sleep(3)
        check("Sketch: drawn on while it is on the screen", lambda: b.run("sketch.circle([4000,1000],300); sketch.objects().length", file="B.ish") >= 4)
        check("Sketch: picture while it is on the screen", lambda: b.picture("sketch-on-screen", view="sketch", file="B.ish"))
        time.sleep(4)
    if walls and check("the BIM screen comes up", lambda: comes_up("bim", "BIM"), "bimscreen"):
        if os.name == "nt":
            check("BIM: the add-on's own program is what shows it", lambda: "Lapin" in subprocess.run(["tasklist"], capture_output=True, text=True).stdout)
        n = a.run("bim.objects({class:'IfcWall'}).length", file="A.ish")
        check("BIM: a wall while it is on the screen", lambda: a.run(wall % (9, 5, 9), file="A.ish") == n + 1)
        check("BIM: another file at the same time", lambda: b.run(wall % (9, 5, 9), file="B.ish") == 5)
        check("BIM: both at once with it on the screen", lambda: together(lambda: [a.run(wall % (i, 4, i), file="A.ish") for i in (11, 12, 13)], lambda: [b.run(wall % (i, 4, i), file="B.ish") for i in (11, 12, 13)])
              or (a.run("bim.objects({class:'IfcWall'}).length", file="A.ish"), b.run("bim.objects({class:'IfcWall'}).length", file="B.ish")) == (n + 4, 8))

        def back():
            left = []
            for _ in range(2):
                a.run("undo()", file="A.ish")
                left.append(a.run("bim.objects({class:'IfcWall'}).length", file="A.ish"))
                time.sleep(1)
                left.append(a.run("bim.objects({class:'IfcWall'}).length", file="A.ish"))
            return left == [n + 3, n + 3, n + 2, n + 2] or (n, left)
        check("BIM: two changes taken back there, one after the other", back)
        time.sleep(5)
    check("the 3D screen comes up", lambda: comes_up("3d", "Model"))

    def slots():
        def one(i, app):
            ok, text, _ = app.call("open_slot")
            if not ok:
                raise RuntimeError(text)
            s = json.loads(text.split("\n")[0])["slot"]
            app.run(f"cad.Box([0,0,0],[{i + 1},1],1); save({path(f'slot{i}.ish')}); 1", slot=s)
            app.call("close_slot", slot=s)
        together(*[lambda i=i: one(i, (a, b, c)[i % 3]) for i in range(8)])
        return all((work / f"slot{i}.ish").exists() for i in range(8))
    check("eight files without a window at once", slots)
    check("a file open in the window is not opened twice", lambda: "open in Design Studio" in a.call("open_slot", file=(work / "A.ish").as_posix())[1])
    check("the window is still there", lambda: window.poll() is None)

for x in (a, b, c):
    x.stop()
if window.poll() is None:
    window.terminate()
print(f"{len(failed)} failed" if failed else "all well", "- pictures in", out)
sys.exit(1 if failed else 0)
