"""Says what is in a BIM add-on zip, as GitHub notices. Used to find why the module files go missing."""
import collections
import sys
import zipfile

with zipfile.ZipFile(sys.argv[1]) as z:
    info = z.infolist()
lines = [f"entries={len(info)} systems={dict(collections.Counter(i.create_system for i in info))}"]
tops = collections.Counter()
for i in info:
    parts = i.filename.replace("\\", "/").split("/")
    tops["/".join(parts[:4])] += 1
lines += [f"{n} {k}" for k, n in sorted(tops.items())][:60]
odd = [i.filename for i in info if "modules" in i.filename or "python" in i.filename]
lines.append(f"module or python entries={len(odd)}")
lines += [repr(n) for n in odd[:12]]
print("::notice title=add-on zip::" + "%0A".join(lines))
