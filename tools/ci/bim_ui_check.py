"""bim_ui_check.py <unpacked bim folder> <stage>: opens the add-on's own window and clicks through it."""
import base64, json, os, pathlib, subprocess, sys, time, traceback
from playwright.sync_api import sync_playwright

exe = pathlib.Path(sys.argv[1]).resolve() / "Lapin" / "Lapin.exe"
stage = sys.argv[2]
env = dict(os.environ, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS="--remote-debugging-port=9222")
proc = subprocess.Popen([str(exe)], env=env, cwd=str(exe.parent))

def note(title, text):
    text = text.replace("%", "%25").replace("\r", "").replace("\n", "%0A")
    print(f"::notice title={title}::{text[:60000]}", flush=True)

sys.excepthook = lambda t, v, tb: note("crash", "".join(traceback.format_exception(t, v, tb))[-3000:] + f"\nLapin running={proc.poll() is None}")

def shot(page, name):
    data = page.screenshot(type="jpeg", quality=30, scale="css")
    note(f"shot {name}", "B64" + base64.b64encode(data).decode())

with sync_playwright() as p:
    browser = None
    for _ in range(90):
        try:
            browser = p.chromium.connect_over_cdp("http://127.0.0.1:9222")
            if any("tauri.localhost" in x.url for c in browser.contexts for x in c.pages):
                break
        except Exception:
            pass
        time.sleep(1)
    note("window", f"pages={[x.url for c in browser.contexts for x in c.pages]} running={proc.poll() is None}" if browser else f"no debugging port, Lapin running={proc.poll() is None}")
    page = next(x for c in browser.contexts for x in c.pages if "tauri.localhost" in x.url)
    page.set_default_timeout(8000)
    errors = []
    page.on("pageerror", lambda e: errors.append("page: " + str(e)[:200]))
    page.on("console", lambda m: m.type == "error" and errors.append("console: " + m.text[:200]))
    time.sleep(12)
    buttons = lambda: page.eval_on_selector_all("button", "b => b.filter(x => x.offsetParent).map(x => x.getAttribute('data-tab') || x.getAttribute('data-tip-tool') || x.innerText.trim() || x.title).filter(Boolean)")
    note("start screen", " | ".join(buttons())[:3000])
    if stage == "probe":
        shot(page, "start")
        page.get_by_role("button", name="New project").click()
        time.sleep(8)
        shot(page, "project")
        note("after new project", " | ".join(buttons())[:4000])
        for tab in page.eval_on_selector_all(".tab-strip > .tab[data-tab]", "t => t.map(x => x.dataset.tab)"):
            page.click(f".tab-strip > .tab[data-tab='{tab}']")
            time.sleep(1)
            note(f"tab {tab}", " | ".join(page.eval_on_selector_all("[data-tip-tool]", "b => b.filter(x => x.offsetParent).map(x => x.dataset.tipTool + (x.disabled ? ' (off)' : ''))")))
    note("errors", "\n".join(errors[:40]) or "none")
    browser.close()
subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)], capture_output=True)
