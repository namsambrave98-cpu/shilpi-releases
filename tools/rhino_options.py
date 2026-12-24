#!/usr/bin/env python3
"""Write docs/parity/RHINO_OPTIONS.md: a compact index of Rhino's commands and their option names.

    python3 -I tools/rhino_options.py PAGES_DIR

PAGES_DIR mirrors https://docs.mcneel.com/rhino/8/help/en-us/: every page of commands/ and the
pages their redirect stubs point to (options/, documentproperties/ and so on).
Only names are taken (menu path, toolbar, option and value names, linked commands), never
descriptions, steps, icons or other help content. Keep the pages out of the repository.
"""
import os, re, sys
from html.parser import HTMLParser

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
URL = 'https://docs.mcneel.com/rhino/8/help/en-us/'
VOID = {'br', 'img', 'col', 'source', 'meta', 'link', 'input', 'hr', 'area', 'wbr', 'base', 'embed', 'track', 'param'}


def clean(s):
    return re.sub(r'\s+', ' ', s.replace('\xa0', ' ').replace('\u2011', '-')).strip()


class Page(HTMLParser):
    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.stack = []            # (tag, attrs)
        self.title = ''
        self.toolbars, self.menus, self.related = [], [], []
        self.options = []          # [section, depth, name]
        self.history = False
        self.section = ''
        self.cap = None            # (kind, depth of stack, text parts)
        self.cell = 0
        self.table = False
        self.started = False

    def indent(self):
        n = 0
        for _, a in self.stack:
            m = re.search(r'Indent_Level_(\d)', a.get('class') or '')
            if m:
                n += 1
        return n

    def grids(self):
        """How many option tables (not the toolbar table) are open."""
        return sum(1 for t, a in self.stack if t == 'table' and 'ToolbarTable' not in (a.get('class') or ''))

    def column(self):
        """Count a new cell in the innermost row; True if it is that row's first."""
        for t, a in reversed(self.stack[:-1]):
            if t == 'tr':
                a['cells'] = a.get('cells', 0) + 1
                return a['cells'] == 1
        return False

    def handle_starttag(self, tag, attrs):
        a = dict(attrs)
        cls = a.get('class') or ''
        if tag == 'img' and 'history enabled' in (a.get('title') or '').lower():
            self.history = True
        if tag == 'br' and self.cap:
            self.cap[2].append(' ')
        if tag in VOID:
            return
        self.stack.append((tag, a))
        n = len(self.stack)
        if tag == 'h1':
            self.started = True
            self.cap = ('title', n, [])
        elif tag == 'table' and 'ToolbarTable' in cls:
            self.table = True
        elif self.table and tag == 'tr':
            self.cell = 0
        elif self.table and tag == 'td':
            self.cell += 1
        elif self.table and tag == 'a' and self.cell == 1:
            self.cap = ('toolbar', n, [])
        elif self.table and tag == 'p' and self.cell == 2:
            self.cap = ('menu', n, [])
        elif self.started and not self.table and tag == 'th' and self.grids():
            self.cap = ('th', n, [])
        elif self.started and not self.table and tag == 'td' and self.grids():
            if self.column():
                self.cap = ('cell', n, [])
        elif self.started and tag == 'p' and 'Dialog_Box_Title' in cls:
            self.cap = ('section', n, [])
        elif self.started and tag in ('h4', 'h5', 'h6'):
            self.cap = ('h' + tag[1], n, [])
        elif self.started and tag == 'a' and not self.table and self.cap is None:
            m = re.match(r'(?:\.\./commands/)?([a-z0-9_]+)\.htm(?:#.*)?$', a.get('href') or '')
            if m:
                self.related.append(m.group(1))

    def handle_endtag(self, tag):
        if tag in VOID:
            return
        for i in range(len(self.stack) - 1, -1, -1):
            if self.stack[i][0] == tag:
                if self.cap and self.cap[1] >= i + 1:
                    self.finish()
                del self.stack[i:]
                break
        if tag == 'table':
            self.table = False

    def handle_data(self, data):
        if self.cap:
            self.cap[2].append(data)

    def finish(self):
        kind, _, parts = self.cap
        self.cap = None
        text = clean(''.join(parts))
        if not text:
            return
        if kind == 'title':
            self.title = text
        elif kind == 'toolbar':
            self.toolbars.append(text)
        elif kind == 'menu':
            self.menus.append((self.indent(), text))
        elif kind == 'section':
            self.section = text
        elif kind == 'h4':
            # "Steps" and "To do x" head instructions; other h4s head a group of options.
            if re.search(r'options?\b', text, re.I) and not text.lower().startswith('to '):
                self.section = text
        elif kind in ('h5', 'h6') and len(text) <= 70 and not text.lower().startswith('to '):
            self.options.append([self.section, self.indent() + self.grids() + (kind == 'h6'), text])
        elif kind == 'th' and re.search(r'options?\b', text, re.I) and len(text) <= 60:
            self.section = text
        elif kind == 'cell' and len(text) <= 40 and len(text.split()) <= 5 and not text.endswith('.'):
            self.options.append([self.section, self.indent() + self.grids() - 1, text])


def menu_paths(menus):
    paths, chain = [], []
    for i, (depth, name) in enumerate(menus):
        chain = chain[:depth] + [name]
        if i + 1 >= len(menus) or menus[i + 1][0] <= depth:
            paths.append(' > '.join(chain))
    return paths


def option_lines(options):
    """One line per section: A; B{Yes, No}; C{D{E}}."""
    out, sections = [], []
    for s, d, n in options:
        if not sections or sections[-1][0] != s:
            sections.append((s, []))
        sections[-1][1].append((d, n))
    for name, items in sections:
        text, depths = '', []
        for d, n in items:
            if not depths:
                text = n
                depths = [d]
            elif d > depths[-1]:
                text += '{' + n
                depths.append(d)
            else:
                closed = False
                while len(depths) > 1 and d < depths[-1]:
                    depths.pop()
                    text += '}'
                    closed = True
                text += ('; ' if len(depths) == 1 else ', ') + n
        text += '}' * (len(depths) - 1)
        label = re.sub(r'\s*options?\s*', ' ', name, flags=re.I).strip()
        out.append('- ' + (label + ': ' if label else '') + text)
    return out


REDIRECT = re.compile(r'http-equiv="refresh" content="0; url=([^"#]+)(?:#([^"]*))?"')


def read(path):
    return open(path, encoding='utf-8-sig', errors='replace').read()


def anchor_at(html, anchor):
    """Where the element carrying this anchor starts, stepping back to its heading; -1 if absent."""
    m = re.search(r'<[a-zA-Z0-9]+\b[^>]*?\s(?:name|id)="' + re.escape(anchor) + '"', html, re.I)
    if not m:
        return -1
    head = None
    for head in re.finditer(r'<h[1-6]\b[^>]*>', html[:m.start()]):
        pass
    if head and not re.search(r'</h[1-6]>', html[head.end():m.start()]):
        return head.start()
    return m.start()


def load(folder):
    """Command key -> (parsed Page, relative URL). Follows the help's redirect stubs."""
    direct, stubs = {}, {}
    for name in sorted(os.listdir(os.path.join(folder, 'commands'))):
        if not name.endswith('.htm'):
            continue
        html = read(os.path.join(folder, 'commands', name))
        m = REDIRECT.search(html)
        if m:
            target = os.path.normpath('commands/' + m.group(1))
            stubs[name[:-4]] = (target, m.group(2) or '')
        else:
            direct[name[:-4]] = html
    # Sections of a shared page end where the next command's section starts.
    starts = {}
    for target, anchor in stubs.values():
        path = os.path.join(folder, target)
        if anchor and os.path.isfile(path):
            at = anchor_at(read(path), anchor)
            if at >= 0:
                starts.setdefault(target, set()).add(at)
    pages = {}
    for key, html in direct.items():
        p = Page()
        p.feed(html)
        p.close()
        if p.title:
            pages[key] = (p, 'commands/' + key + '.htm')
    missing = []
    for key, (target, anchor) in stubs.items():
        path = os.path.join(folder, target)
        at = anchor_at(read(path), anchor) if anchor and os.path.isfile(path) else -1
        if at < 0:
            # No section of its own: point at the page, take no options from it.
            p = Page()
            p.title = anchor or key
        else:
            html = read(path)
            end = min([x for x in starts[target] if x > at] + [len(html)])
            p = Page()
            p.started = True
            p.feed(html[at:end])
            p.close()
            p.title = anchor
            p.options = [o for o in p.options if o[2].lower() != anchor.lower()]
        if at < 0:
            missing.append(key)
        pages[key] = (p, target + ('#' + anchor if anchor else ''))
    return pages, missing


def status_table():
    """Command name -> (priority group, Shilpi status) from RHINO_COMMANDS.md."""
    out = {}
    for line in open(os.path.join(ROOT, 'docs/parity/RHINO_COMMANDS.md'), encoding='utf-8'):
        f = [x.strip() for x in line.split('|')]
        if len(f) > 6 and f[4] in ('has', 'partial', 'lacks', 'not applicable'):
            out[f[1].lower()] = (f[2], f[4])
    return out


def main(folder):
    status = status_table()
    loaded, missing = load(folder)
    pages = {k: v[0] for k, v in loaded.items()}
    urls = {k: v[1] for k, v in loaded.items()}
    names = {k: p.title for k, p in pages.items()}
    order = ['P1 surfaces', 'P2 modelling', 'everyday work', 'meshes', 'SubD', 'rendering',
             'display and interface', 'file and settings', 'hardware (digitizer arms)', 'not applicable', 'other']
    groups = {g: [] for g in order}
    for key, p in pages.items():
        g, s = status.get(p.title.lower(), ('other', '?'))
        groups.setdefault(g, []).append((p.title.lower(), key, p, s))
    out = [
        '# Rhino command options',
        '',
        'Generated by `tools/rhino_options.py` from the names in McNeel\'s public Rhino 8 help. It is an index',
        'to check Shilpi against, not a description of behaviour: read a command\'s page before building it,',
        'at `' + URL + 'commands/<name in lower case>.htm`, or at the path in `<...>` under `' + URL + '`.',
        'Write Shilpi\'s own code, icons and help text.',
        '',
        'Each entry: command, Shilpi status for the command name (from `RHINO_COMMANDS.md`; `?` means not',
        'listed there). A status of `has` does not mean the options below exist. **M** menu, **T** toolbars,',
        '**H** records history. Option lines read `name{values or sub-options}`; **See** is linked commands.',
        '',
        f'{len(pages)} command pages.',
    ]
    for g, items in groups.items():
        if not items:
            continue
        out += ['', f'## {g} ({len(items)})']
        for _, key, p, s in sorted(items, key=lambda x: x[0]):
            head = f'### {p.title} [{s}]'
            if urls[key] != 'commands/' + p.title.lower() + '.htm':
                head += f' <{urls[key]}>'
            out += ['', head]
            meta = []
            if p.menus:
                meta.append('M: ' + '; '.join(menu_paths(p.menus)))
            if p.toolbars:
                meta.append('T: ' + ', '.join(dict.fromkeys(p.toolbars)))
            if p.history:
                meta.append('H')
            if meta:
                out.append(' | '.join(meta))
            out += option_lines(p.options)
            see = [names[r] for r in dict.fromkeys(p.related) if r in names and r != key]
            if see:
                out.append('See: ' + ', '.join(see))
    path = os.path.join(ROOT, 'docs/parity/RHINO_OPTIONS.md')
    with open(path, 'w', encoding='utf-8') as f:
        f.write('\n'.join(out) + '\n')
    with_options = sum(1 for p in pages.values() if p.options)
    print(f'{len(missing)} without their own section: {missing[:12]}')
    print(f'{len(pages)} pages, {with_options} with options, {sum(len(p.options) for p in pages.values())} option names, '
          f'{os.path.getsize(path) // 1024} KiB')


if __name__ == '__main__':
    main(sys.argv[1])
