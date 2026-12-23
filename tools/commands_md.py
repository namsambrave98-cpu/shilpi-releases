"""Writes docs/COMMANDS.md from the commands themselves: commands_md.py path/to/akriti-cli"""
import os, subprocess, sys
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
rows = []
for line in subprocess.run([sys.argv[1], 'commands', 'table'], capture_output=True, text=True).stdout.splitlines():
    name, aliases, group, persona, text = line.split('\t')
    rows.append((name, aliases, persona, text.replace('|', '\\|')))
rows.sort(key=lambda r: r[0].lower())
head = '''# Commands

Every command can be typed (with its arguments on the same line), picked from a tool palette or the radial menu, or run from Python with `ak.run("...")`. Aliases are listed with each command. Commands about the screen itself (views, panels, windows) are in the user guide.

| Command | Aliases | Persona | What it does |
|---|---|---|---|
'''
open(root + '/docs/COMMANDS.md', 'w').write(head + ''.join('| `%s` | %s | %s | %s |\n' % r for r in rows))
print(len(rows), 'commands')
