"""Temporary: pictures of the BIM library's items in BIM's own type lists, taken on a GitHub test machine.

Shilpi's own code puts the library into a Lapin engine; Lapin's window (with the add-on's patches) is shown
in a browser. A browser's picture does not include an open drop-down, so each list is drawn open by copying
the real drop-down's entries.
"""
import base64, io, json, os, subprocess, time, traceback, pathlib
from PIL import Image
from lapinbim import Lapin
from playwright.sync_api import sync_playwright

out = pathlib.Path("out"); out.mkdir(exist_ok=True)
ctl = pathlib.Path("/tmp/demo/cmd"); ctl.parent.mkdir(exist_ok=True)
log = pathlib.Path("app.log")


def emit(name, data):
    img = Image.open(io.BytesIO(data)).convert("P", palette=Image.ADAPTIVE, colors=256)
    buf = io.BytesIO(); img.save(buf, "PNG", optimize=True)
    text = base64.b64encode(buf.getvalue()).decode()
    print(f"=== PICTURE {name}")
    for i in range(0, len(text), 2000):
        print(text[i:i + 2000])
    print("=== END", flush=True)


lp = Lapin(port=47810)
lp.call("project.new", {})
floor = lp.model.storey().id
for x1, y1, x2, y2 in [(-3, -2.5, 3, -2.5), (3, -2.5, 3, 2.5), (3, 2.5, -3, 2.5), (-3, 2.5, -3, -2.5)]:
    lp.execute("architecture.addWall", {"storeyId": floor, "x1": x1, "y1": y1, "x2": x2, "y2": y2})

subprocess.Popen("Xvfb :99 -screen 0 1600x1000x24 >/dev/null 2>&1", shell=True)
time.sleep(2)
os.environ["DISPLAY"] = ":99"
os.environ["AKRITI_HOME"] = str(pathlib.Path("demo-home").resolve())
pathlib.Path("demo-home").mkdir(exist_ok=True)
app = next(p for p in pathlib.Path("build/linux-x64/bin").iterdir() if p.name in ("shilpi", "akriti"))
env = dict(os.environ, SHILPI_DEMO_PORT="47810", SHILPI_DEMO_CTL=str(ctl), AKRITI_SCREENSHOT_FRAMES="100000000", AKRITI_ECHO_LOG="1")
shilpi = subprocess.Popen([str(app.resolve())], env=env, stdout=log.open("w"), stderr=subprocess.STDOUT)

OPEN = """([sel, rows]) => {
  const s = sel; const r = s.getBoundingClientRect(); const c = s.cloneNode(true);
  c.id = 'pic-list'; c.removeAttribute('data-testid'); c.value = s.value;
  c.size = Math.min(rows, c.querySelectorAll('option,optgroup').length);
  const w = Math.max(r.width, 300);
  const up = r.bottom > innerHeight / 2;
  Object.assign(c.style, { position: 'fixed', left: Math.min(r.left, innerWidth - w - 8) + 'px', top: up ? 'auto' : (r.bottom + 2) + 'px',
    bottom: up ? (innerHeight - r.top + 2) + 'px' : 'auto', width: w + 'px', height: 'auto', maxHeight: (up ? r.top - 12 : innerHeight - r.bottom - 12) + 'px', zIndex: 99999, background: '#fff', color: '#222', font: '13px sans-serif',
    border: '1px solid #888', boxShadow: '0 6px 18px rgba(0,0,0,.25)' });
  document.body.appendChild(c);
}"""
CLOSE = "() => document.getElementById('pic-list')?.remove()"

try:
    time.sleep(45)
    ctl.write_text("load\n")
    time.sleep(25)
    print("\n".join(l for l in log.read_text(errors="replace").splitlines() if "demo:" in l or "BIM library" in l))
    with sync_playwright() as pw_:
        browser = pw_.chromium.launch(args=["--use-gl=angle", "--use-angle=swiftshader", "--enable-unsafe-swiftshader", "--ignore-gpu-blocklist"])
        page = browser.new_page(viewport={"width": 1400, "height": 900})
        page.on("console", lambda m: m.type == "error" and print("console:", m.text[:200]))
        page.add_init_script("localStorage.setItem('lapin.onboarding.dismissed','1')")
        page.goto("http://127.0.0.1:4173/")
        time.sleep(15)
        # A window just opened shows the start screen; go back into the project.
        back = page.get_by_role("button", name="Back to the new project")
        if back.count():
            back.first.click(); time.sleep(5)

        def shot(name):
            data = page.screenshot()
            (out / f"{name}.png").write_bytes(data)
            emit(name, data)

        def start(letters, expect):
            """Types a tool's letters; the drop-down on screen that lists `expect`, or None."""
            for l in letters:
                page.keyboard.press("Escape"); page.keyboard.press("Escape")
                box = page.locator("svg.plan-svg").first.bounding_box()
                page.mouse.move(box["x"] + 40, box["y"] + box["height"] - 40)
                page.keyboard.type(l, delay=80); time.sleep(3)
                found = page.locator("select:visible").filter(has=page.locator("option", has_text=expect))
                if found.count():
                    sel = found.last
                    print(l, "->", expect, "options:", sel.locator("option").count())
                    return sel
                print("no list with", expect, "after", l, [s[:60] for s in page.locator("select:visible").all_inner_texts()])
            return None

        def listed(name, letters, expect, rows=30, scroll_to=None):
            try:
                sel = start(letters, expect)
                if not sel:
                    shot(name + "-missing"); return None
                page.evaluate(OPEN, [sel.element_handle(), rows])
                if scroll_to:
                    page.evaluate("t => { const c = document.getElementById('pic-list'); const o = [...c.options].find(o => o.text === t); if (o) c.scrollTop = Math.max(0, o.offsetTop - 40); }", scroll_to)
                time.sleep(1)
                shot(name)
                page.evaluate(CLOSE)
                return sel
            except Exception:
                traceback.print_exc(); page.evaluate(CLOSE)

        listed("1-wall-list", ["WA"], "Brick 230 external")
        listed("2-door-list", ["DR", "DO"], "Timber door 900 x 2100")
        listed("3-pipe-list", ["DV"], "Wash basin, counter 550 x 450", rows=36)
        bed = listed("4-bed-list", ["BD"], "Bed 2")
        try:
            sel = start(["BD"], "Bed 2")
            things = len(lp.model.of("IfcFurniture"))
            sel.select_option(label="Bed")
            time.sleep(15)
            box = page.locator("svg.plan-svg").first.bounding_box()
            x, y = box["x"] + box["width"] / 2 + 30, box["y"] + box["height"] / 2 - 40
            page.mouse.move(x - 3, y); page.mouse.move(x, y); time.sleep(3)
            page.mouse.click(x, y); time.sleep(5)
            page.keyboard.press("Escape"); page.keyboard.press("Escape")
            page.mouse.move(box["x"] + 30, box["y"] + box["height"] - 30); time.sleep(3)
            print("furniture", things, "->", len(lp.model.of("IfcFurniture")))
            shot("5-bed-placed")
        except Exception:
            traceback.print_exc(); shot("5-failed")
        browser.close()
except Exception:
    traceback.print_exc()
finally:
    shilpi.kill()
    print("---- app.log"); print("\n".join(log.read_text(errors="replace").splitlines()[-40:]))
