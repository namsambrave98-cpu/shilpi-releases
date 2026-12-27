"""bim_engine_check.py <unpacked bim folder>: draws with the add-on's engine, with and without its modules."""
import json, pathlib, shutil, subprocess, sys

lapin = pathlib.Path(sys.argv[1]).resolve() / "Lapin"
res = lapin / "resources"
x = lambda c, **a: {"method": "doc.execute", "params": {"command": c, "args": a}}
square = [[0, 0], [6, 0], [6, 4], [0, 4]]
job = {"steps": [x("architecture.addWall", x1=0, y1=0, x2=6, y2=0), x("architecture.addSlab", points=square),
                 {"method": "session.catalogue", "params": {}}]}

def run(modules):
    p = subprocess.run([str(lapin / "lapin-host.exe"), "--product", str(res / "product.json"), "--modules-dir", str(modules), "--run", "-"],
                       input=json.dumps(job), capture_output=True, text=True, encoding="utf-8", timeout=300)
    try:
        answer = json.loads(p.stdout[p.stdout.index("{"):])
    except ValueError:
        return f"no answer, exit {p.returncode}: {p.stderr[-800:]}", None
    out = [f"modules loaded={len(answer.get('engine', {}).get('modules', []))}"]
    for step in answer.get("steps", []):
        out.append(f"{step['method']}: " + (step["error"] if step.get("error") else json.dumps(step.get("result"))[:160]))
    return "%0A".join(out), answer

whole, answer = run(res / "modules")
print("::notice title=engine with its modules::" + whole)
empty = lapin.parent / "no-modules"
empty.mkdir(exist_ok=True)
print("::notice title=engine as the setups had it::" + run(empty)[0])
if answer:
    cat = answer["steps"][-1].get("result")
    pathlib.Path("catalogue.json").write_text(json.dumps(cat), encoding="utf-8")
    shape = list(cat.keys()) if isinstance(cat, dict) else f"list of {len(cat)}: {json.dumps(cat[:1])[:600]}"
    print("::notice title=catalogue shape::" + str(shape)[:900])
    assert not any(s.get("error") for s in answer["steps"][:2]), "a wall or floor was refused"
