"""Temporary: pictures of how the BIM library works, taken on a GitHub test machine.

Shilpi's own library panel (Linux build) beside Lapin's own window (in a browser), both on one Lapin
engine. The two are taken separately and put side by side, as they sit on Windows.
"""
import base64, io, json, os, subprocess, time, traceback, pathlib
from PIL import Image
from lapinbim import Lapin
from playwright.sync_api import sync_playwright

out = pathlib.Path("out"); out.mkdir(exist_ok=True)
ctl = pathlib.Path("/tmp/demo/cmd"); ctl.parent.mkdir(exist_ok=True)
log = pathlib.Path("app.log")


def step(line, wait=3.0):
    ctl.write_text(line + "\n")
    time.sleep(wait)


def emit(name, img):
    buf = io.BytesIO()
    img.convert("P", palette=Image.ADAPTIVE, colors=256).save(buf, "PNG", optimize=True)
    text = base64.b64encode(buf.getvalue()).decode()
    print(f"=== PICTURE {name}")
    for i in range(0, len(text), 2000):
        print(text[i:i + 2000])
    print("=== END", flush=True)


# A room to put things in: four walls about the origin.
lp = Lapin(port=47810)
lp.call("project.new", {})
floor = lp.model.storey().id
for x1, y1, x2, y2 in [(-3, -2.5, 3, -2.5), (3, -2.5, 3, 2.5), (3, 2.5, -3, 2.5), (-3, 2.5, -3, -2.5)]:
    lp.execute("architecture.addWall", {"storeyId": floor, "x1": x1, "y1": y1, "x2": x2, "y2": y2})

index = json.loads(pathlib.Path(os.environ["SHILPI_LIBRARY"], "models", "index.json").read_text())
names = [m["name"] for m in index["models"]]
beds = [n for n in names if "double bed" in n.lower()] or [n for n in names if n.lower().startswith("bed")] or [n for n in names if "bed" in n.lower()]
bed = sorted(beds, key=len)[0]
print("models:", len(names), "bed:", bed, "others:", beds[:12])


def count(cls):
    time.sleep(0.4)
    return len(lp.model.of(cls))


subprocess.Popen("Xvfb :99 -screen 0 1600x1000x24 >/dev/null 2>&1", shell=True)
time.sleep(2)
os.environ["DISPLAY"] = ":99"
os.environ["AKRITI_HOME"] = str(pathlib.Path("demo-home").resolve())
pathlib.Path("demo-home").mkdir(exist_ok=True)
app = next(p for p in pathlib.Path("build/linux-x64/bin").iterdir() if p.name in ("shilpi", "akriti"))
env = dict(os.environ, SHILPI_DEMO_PORT="47810", SHILPI_DEMO_CTL=str(ctl), AKRITI_SCREENSHOT_FRAMES="100000000", AKRITI_ECHO_LOG="1")
shilpi = subprocess.Popen([str(app.resolve())], env=env, stdout=log.open("w"), stderr=subprocess.STDOUT)
panel = None
try:
    time.sleep(45)
    step("open", 8)
    rect = [l for l in log.read_text(errors="replace").splitlines() if l.startswith("demo: panel ")]
    px, py, pw, ph = map(int, rect[-1].split()[2:6])
    print("panel rect", px, py, pw, ph)

    def panel_now():
        subprocess.run(["import", "-window", "root", "/tmp/demo/shot.png"], check=True)
        return Image.open("/tmp/demo/shot.png").convert("RGB")

    whole = panel_now()
    emit("0-whole-shilpi", whole)

    with sync_playwright() as pw_:
        browser = pw_.chromium.launch(args=["--use-gl=angle", "--use-angle=swiftshader", "--enable-unsafe-swiftshader", "--ignore-gpu-blocklist"])
        page = browser.new_page(viewport={"width": px, "height": ph})
        page.on("console", lambda m: m.type == "error" and print("console:", m.text[:200]))
        page.add_init_script("localStorage.setItem('lapin.onboarding.dismissed','1')")
        page.goto("http://127.0.0.1:4173/")
        time.sleep(12)

        def both(name):
            left = Image.open(io.BytesIO(page.screenshot())).convert("RGB")
            right = panel_now().crop((px, py, px + pw, py + ph))
            img = Image.new("RGB", (px + pw, ph), "white")
            img.paste(left, (0, 0)); img.paste(right, (px, 0))
            img.save(out / f"{name}.png")
            emit(name, img)

        def say_buttons():
            print("buttons:", [t.strip()[:30] for t in page.locator("button:visible").all_inner_texts() if t.strip()][:90])

        say_buttons()
        both("1-library-open")

        step("s door"); step("c Timber door 900 x 2100")
        both("2-search-door")
        doors = count("IfcDoor")
        step("place", 8)
        box = page.locator("svg.plan-svg").first.bounding_box()
        print("plan box", box)
        cx, cy = box["x"] + box["width"] / 2, box["y"] + box["height"] / 2
        hit = None

        def try_click(x, y):
            page.mouse.move(x, y); page.mouse.click(x, y)
            return count("IfcDoor") > doors

        for y in range(int(cy) + 20, int(box["y"] + box["height"]) - 10, 7):
            if try_click(cx - 40, y):
                hit = (cx - 40, y); break
        if not hit:
            print("no door on the line below the middle; trying a grid")
            for y in range(int(box["y"]) + 60, int(box["y"] + box["height"]) - 30, 14):
                for x in range(int(box["x"]) + 120, int(box["x"] + box["width"]) - 60, 60):
                    if try_click(x, y):
                        hit = (x, y); break
                if hit:
                    break
        print("door hit", hit, "doors", count("IfcDoor"))
        if hit:
            lp.undo(); time.sleep(2)
            page.mouse.move(hit[0] + 2, hit[1]); page.mouse.move(*hit); time.sleep(2)
            both("3-door-on-pointer")
            page.mouse.click(*hit); time.sleep(2)
        page.keyboard.press("Escape"); page.keyboard.press("Escape")
        page.mouse.move(box["x"] + 30, box["y"] + box["height"] - 30); time.sleep(3)
        both("4-door-placed")

        step("s bed"); step("c " + bed)
        things = count("IfcFurniture") if hit else 0
        step("place", 15)
        mid = (cx + 30, (cy - (hit[1] - cy) * 0.2) if hit else cy)
        page.mouse.move(mid[0] - 3, mid[1]); page.mouse.move(*mid); time.sleep(3)
        both("5-bed-on-pointer")
        page.mouse.click(*mid); time.sleep(4)
        print("furniture", things, "->", count("IfcFurniture"))
        page.keyboard.press("Escape"); page.keyboard.press("Escape")
        page.mouse.move(box["x"] + 30, box["y"] + box["height"] - 30); time.sleep(3)
        both("6-bed-placed")

        try:
            three = page.get_by_text("3D", exact=True)
            print("3D entries", three.count())
            for i in range(three.count()):
                three.nth(i).dblclick(timeout=3000); time.sleep(6)
                if page.locator('[data-testid="view3d"]').count():
                    break
            say_buttons()
            time.sleep(6)
            both("7-in-3d")
        except Exception:
            traceback.print_exc()
        browser.close()
except Exception:
    traceback.print_exc()
finally:
    shilpi.kill()
    print("---- app.log"); print("\n".join(log.read_text(errors="replace").splitlines()[-60:]))
