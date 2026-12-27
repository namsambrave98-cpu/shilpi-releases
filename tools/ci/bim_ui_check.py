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

        # Every tab and every enabled tool on it.
        def names():
            got = page.eval_on_selector_all(".tab-strip > .tab[data-tab]", "t => t.map(x => x.innerText.trim())")
            if page.locator("[data-testid='tabs-more']").count():
                page.click("[data-testid='tabs-more']"); time.sleep(0.6)
                got += page.eval_on_selector_all("[role='menu'] [role='menuitem'], .context-menu button", "m => m.map(x => x.innerText.trim())")
                page.keyboard.press("Escape")
            return list(dict.fromkeys(x for x in got if x))
        def open_tab(title):
            exact = re.compile("^\\s*" + re.escape(title) + "\\s*$", re.I)
            tab = page.locator(".tab-strip > .tab[data-tab]").filter(has_text=exact)
            if tab.count():
                tab.first.click(timeout=4000)
            else:
                page.click("[data-testid='tabs-more']", timeout=4000); time.sleep(0.4)
                page.locator("[role='menu'] [role='menuitem'], .context-menu button").filter(has_text=exact).first.click(timeout=4000)
            time.sleep(0.6)
        done_entries = set()
        NEVER = re.compile(r"new project|new from|^new…|open|save|close|exit|quit|import|export|print|publish|link |server|share|join|update|help|forum|feedback|restart|safe mode|reset|recover|extension|store|check for|website|community|python|connect|browse|folder|\.\.\.pdf|pdf|dxf|ifc|bcf", re.I)
        def items_now():
            got = []
            top = page.locator(".context-menu:not(.context-sub)")
            if not top.count():
                return got
            buttons = top.last.locator(":scope > button.context-item, :scope > .context-row > button")
            for i in range(buttons.count()):
                b = buttons.nth(i)
                if b.is_disabled():
                    continue
                label = b.inner_text().split("\n")[0].strip() or b.inner_text().strip()
                if b.get_attribute("aria-haspopup"):
                    b.hover(); time.sleep(0.3)
                    subs = page.locator(".context-sub button:not([disabled])")
                    for j in range(subs.count()):
                        got.append([label, subs.nth(j).inner_text().split("\n")[0].strip() or subs.nth(j).inner_text().strip()])
                else:
                    got.append([label])
            return got
        def run_entry(reopen, path, scope=None):
            name = " > ".join(x.replace("\n", " ") for x in path)
            if any(NEVER.search(x) for x in path):
                say(f"    skipped (files or the internet) {name}"); return
            before = len(errors)
            try:
                reopen()
                if scope:
                    page.locator(f"{scope} [role='menuitem']").filter(has_text=path[0]).first.click(timeout=3000)
                else:
                    top = page.locator(".context-menu:not(.context-sub)").last
                    first = top.locator(":scope > button.context-item, :scope > .context-row > button").filter(has_text=path[0]).first
                    if len(path) == 1:
                        first.click(timeout=3000)
                    else:
                        first.hover(timeout=3000); time.sleep(0.3)
                        page.locator(".context-sub button").filter(has_text=path[1]).first.click(timeout=3000)
                time.sleep(0.7)
                dialogs = page.eval_on_selector_all("[data-dialog]", "d => d.map(x => x.dataset.dialog)")
                inner = []
                if dialogs:
                    tabs = page.locator("[data-dialog] [role='tab'], [data-dialog] nav button")
                    for i in range(min(tabs.count(), 30)):
                        try:
                            tabs.nth(i).click(timeout=1500); time.sleep(0.2); inner.append(tabs.nth(i).inner_text().strip()[:20])
                        except Exception:
                            pass
                else:
                    page.mouse.click(cx - 60, cy - 80); time.sleep(0.3)
                text = page.evaluate("() => document.body.innerText")
                bad = [l for l in text.splitlines() if re.search(r"Unknown (command|method)|went wrong", l, re.I)]
                new = errors[before:]
                say(f"    ok {name}" + (f" dialog={dialogs}" if dialogs else "") + (f" pages={len(inner)}" if inner else "") + (f" SAYS={bad[:3]}" if bad else "") + (f" ERR={new[:2]}" if new else ""))
                close_all(page)
                if page.locator("[data-dialog]").count():
                    say(f"    could not close {dialogs}, reloading"); page.reload(); time.sleep(8); press(page, "Back to")
            except Exception as e:
                say(f"    {name} PRESS FAILED: {str(e).splitlines()[0][:200]}")
        all_tabs = names()
        say("every tab:", all_tabs)
        for title in all_tabs:
            close_all(page)
            try:
                open_tab(title)
                tools = list(dict.fromkeys(page.eval_on_selector_all("[data-tip-tool]", VISIBLE_TOOLS)))
            except Exception as e:
                say(f"TAB {title}: could not open: {str(e).splitlines()[0][:200]}"); continue
            arrows = page.eval_on_selector_all("[data-split-arrow], [data-testid='group-more'], button[data-pulldown]:not(.tool-split > button)",
                "b => b.filter(x => x.offsetParent && !x.disabled).map(x => x.dataset.splitArrow ? `[data-split-arrow='${x.dataset.splitArrow}']` : x.dataset.groupMore ? `[data-group-more='${x.dataset.groupMore}']` : `button[data-pulldown='${x.dataset.pulldown}']`)")
            say(f"TAB {title}: {len(arrows)} drop-down lists")
            for sel in dict.fromkeys(arrows):
                def listed():
                    close_all(page)
                    b = page.locator(sel).first
                    if not b.count() or not b.is_visible():
                        open_tab(title)
                    b.click(timeout=3000); time.sleep(0.4)
                    return items_now()
                try:
                    entries = listed()
                except Exception as e:
                    say(f"  LIST {sel} PRESS FAILED: {str(e).splitlines()[0][:200]}"); continue
                say(f"  LIST {sel}: {len(entries)} entries" + ("" if entries else " (NOTHING OPENED)"))
                for path in entries:
                    if tuple([sel, *path]) in done_entries:
                        continue
                    done_entries.add(tuple([sel, *path]))
                    run_entry(listed, path)
        # The menus at the top and every dialog they open.
        menus = page.eval_on_selector_all(".menu-host[data-menu-of]", "m => m.map(x => x.dataset.menuOf)")
        say("menus:", menus)
        for menu in menus:
            def opened():
                close_all(page)
                page.locator(f".menu-host[data-menu-of='{menu}'] > button").click(timeout=3000); time.sleep(0.5)
                return page.eval_on_selector_all(f".menu-host[data-menu-of='{menu}'] [role='menuitem']:not([disabled])", "m => m.map(x => [x.innerText.split('\\n')[0].trim()])")
            try:
                entries = opened()
            except Exception as e:
                say(f"MENU {menu} PRESS FAILED: {str(e).splitlines()[0][:200]}"); continue
            say(f"MENU {menu}: {len(entries)} entries")
            for path in entries:
                run_entry(opened, path, f".menu-host[data-menu-of='{menu}']")
            if proc.poll() is not None:
                say("Lapin closed"); break
        say("nodes at the end:", ELEMENTS(page))
        say("all errors:", json.dumps(errors[:80], indent=1))
        browser.close()
except Exception:
    say("CRASH", traceback.format_exc()[-4000:], f"Lapin running={proc.poll() is None}")
finally:
    subprocess.run(["taskkill", "/T", "/F", "/PID", str(proc.pid)], capture_output=True)
