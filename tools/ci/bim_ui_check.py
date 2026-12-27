"""bim_ui_check.py <unpacked bim folder> <out folder>: opens the add-on's own window, draws in it and presses every tool."""
import json, os, pathlib, re, subprocess, sys, time, traceback
from playwright.sync_api import sync_playwright

exe = pathlib.Path(sys.argv[1]).resolve() / "Lapin" / "Lapin.exe"
out = pathlib.Path(sys.argv[2]); out.mkdir(exist_ok=True)
log = open(out / "log.txt", "w", encoding="utf-8")
def say(*a):
    print(*a, flush=True); print(*a, file=log, flush=True)

env = dict(os.environ, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--remote-debugging-port=9222")
proc = subprocess.Popen([str(exe)], env=env, cwd=str(exe.parent))

NODES = """async () => new Promise((done) => {
  const ws = new WebSocket('ws://127.0.0.1:14912/ws'); const types = {}; const seen = new Set();
  const take = (ns) => (ns || []).forEach((n) => { if (!seen.has(n.id)) { seen.add(n.id); types[n.type] = (types[n.type] || 0) + 1; } });
  ws.onopen = () => ws.send(JSON.stringify({ id: 1, method: 'doc.nodes', params: {} }));
  ws.onmessage = async (e) => { if (typeof e.data !== 'string') return; const m = JSON.parse(e.data);
    if (m.event === 'diff') take(m.data && m.data.nodes); else if (m.id === 1) { take(m.result && m.result.nodes); ws.close(); done(m.error || types); } };
  ws.onerror = () => done('no engine'); setTimeout(() => done({ timeout: types }), 8000); })"""

def shot(page, name):
    page.screenshot(path=str(out / f"{name}.jpg"), type="jpeg", quality=55, scale="css")

def press(page, name):
    b = page.get_by_role("button", name=re.compile("^" + name, re.I)).first
    if b.count() and b.is_visible():
        b.click(); time.sleep(1.5); return True
    return False

def close_all(page):
    for _ in range(3):
        page.keyboard.press("Escape"); time.sleep(0.15)
    for _ in range(3):
        d = page.locator("[data-dialog]")
        if not d.count():
            return
        x = d.first.locator("button[aria-label='Close'], button:has-text('Cancel'), button:has-text('Close')")
        if x.count():
            try: x.first.click(timeout=2000)
            except Exception: break
        else:
            page.keyboard.press("Escape")
        time.sleep(0.3)

VISIBLE_TOOLS = "b => b.filter(x => x.offsetParent && !x.disabled).map(x => x.dataset.tipTool)"
SKIP = re.compile(r"(?i:import|export|print|publish|feedback|forum)|\.(open|save|share|help)([A-Z]|$)|(Open|Save)(File|Project|Folder)|\.link(Ifc|File|Cad|Dwg|Dxf)")
ELEMENTS = lambda page: re.findall(r"(\d+) elements?", page.evaluate("() => document.body.innerText"))[-1:]

try:
    with sync_playwright() as p:
        browser = None
        for _ in range(120):
            try:
                browser = p.chromium.connect_over_cdp("http://127.0.0.1:9222")
                if any("tauri.localhost" in x.url for c in browser.contexts for x in c.pages):
                    break
            except Exception:
                pass
            time.sleep(1)
        page = next(x for c in browser.contexts for x in c.pages if "tauri.localhost" in x.url)
        page.set_default_timeout(8000)
        errors = []
        page.on("pageerror", lambda e: errors.append("page: " + str(e)[:300]))
        page.on("console", lambda m: m.type == "error" and errors.append("console: " + m.text[:300]))
        page.on("dialog", lambda d: d.dismiss())
        time.sleep(12)
        shot(page, "01-first-run")
        press(page, "AutoCAD-like"); press(page, "Use this style"); press(page, "All disciplines")
        shot(page, "02-start")
        press(page, "New project"); time.sleep(6)
        shot(page, "03-project")
        say("dialogs:", page.eval_on_selector_all("[data-dialog]", "d => d.map(x => x.dataset.dialog)"))
        say("nodes new:", ELEMENTS(page))

        # Draw: a wall, then a floor, as a person would, with the mouse in the view.
        size = page.evaluate("() => [innerWidth, innerHeight]")
        cx, cy = size[0] * 0.5, size[1] * 0.55
        say("window:", size)
        arch = page.locator(".tab-strip > .tab[data-tab*='arch' i]").first
        say("tabs:", page.eval_on_selector_all(".tab-strip > .tab[data-tab]", "t => t.map(x => x.dataset.tab)"))
        arch.click(); time.sleep(1)
        shot(page, "04-architecture-tab")
        say("architecture tools:", page.eval_on_selector_all("[data-tip-tool]", VISIBLE_TOOLS))
        for label, tool, points in [("wall", "architecture.wall", [(-200, -80), (120, -80), (120, 90)]),
                                    ("floor", None, [(-220, 40), (-60, 40), (-60, 160), (-220, 160)])]:
            close_all(page); arch.click(); time.sleep(0.5)
            b = page.locator(f"[data-tip-tool='{tool}']") if tool else page.locator("button[data-tip-tool][aria-label^='Floor'], button[data-tip-tool]:has-text('Floor')")
            if not b.count():
                say(label, "tool not found"); continue
            b.first.click(); time.sleep(0.8)
            for dx, dy in points:
                page.mouse.click(cx + dx, cy + dy); time.sleep(0.6)
            shot(page, f"05-{label}-drawing")
            page.keyboard.press("Enter"); time.sleep(1.5); page.keyboard.press("Escape"); time.sleep(1)
            say(f"nodes after {label}:", ELEMENTS(page))
            shot(page, f"06-{label}-drawn")

        def open_tab(title):
            exact = re.compile("^\\s*" + title + "\\s*$", re.I)
            page.locator(".tab-strip > .tab[data-tab]").filter(has_text=exact).first.click(timeout=4000); time.sleep(0.8)
        for title, sel, label in [("Studio", "button[data-pulldown='studio.more.domes']", "Dome…"), ("View", "[data-split-arrow='view.sectionBoxTools']", "Section box")]:
            close_all(page); open_tab(title)
            page.locator(sel).first.click(timeout=3000); time.sleep(0.8)
            items = page.locator(".context-menu button")
            say(f"{label}: entries", [(items.nth(i).inner_text(), items.nth(i).is_enabled()) for i in range(items.count())])
            shot(page, "list-" + title)
            before = len(errors)
            try:
                items.first.click(timeout=5000); time.sleep(2)
                say(f"ok {label}", page.eval_on_selector_all("[data-dialog]", "d => d.map(x => x.dataset.dialog)"), errors[before:])
            except Exception as e:
                say(f"{label} FAILED: {str(e)[:1200]}")
            shot(page, "after-" + title)
        say("nodes at the end:", ELEMENTS(page))
        say("all errors:", json.dumps(errors[:80], indent=1))
        browser.close()
except Exception:
    say("CRASH", traceback.format_exc()[-4000:], f"Lapin running={proc.poll() is None}")
finally:
    subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)], capture_output=True)
