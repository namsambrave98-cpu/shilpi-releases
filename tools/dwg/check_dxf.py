# Old and new DXF files with the same contents must open the same. Needs ezdxf (pip install ezdxf).
#   python3 check_dxf.py path/to/akriti-dwg
import subprocess, sys, tempfile, os
import ezdxf
from ezdxf.enums import TextEntityAlignment

tool, folder = sys.argv[1], tempfile.mkdtemp()

def make(version):
    d = ezdxf.new(version, setup=True)
    m, on = d.modelspace(), {'layer': 'CUT'}
    d.layers.add('CUT', color=1)
    m.add_line((0, 0), (100, 0), on)
    m.add_circle((50, 50), 10, on)
    m.add_arc((50, 50), 20, 10, 90, dxfattribs=on)
    m.add_arc((5, 5), 2, 300, 30, dxfattribs=on)
    m.add_polyline2d([(0, 0), (9, 0), (9, 9)], close=True, dxfattribs=on)
    m.add_text('Left', dxfattribs=on | {'height': 3}).set_placement((5, 5))
    m.add_text('Mid', dxfattribs=on | {'height': 3, 'rotation': 30}).set_placement((50, 5), align=TextEntityAlignment.MIDDLE_CENTER)
    m.add_point((7, 8), on)
    m.add_solid([(0, 0), (5, 0), (0, 5), (5, 5)], on)
    b = d.blocks.new('TAG', base_point=(1, 1))
    b.add_circle((1, 1), 4)
    b.add_arc((3, 3), 5, 0, 45)
    b.add_attdef('NO', (0, 0), '-', dxfattribs={'height': 2})
    m.add_blockref('TAG', (200, 200), on | {'xscale': 2, 'yscale': 2, 'rotation': 45}).add_auto_attribs({'NO': 'D12'})
    m.add_linear_dim(base=(0, -10), p1=(0, 0), p2=(100, 0)).render()
    f = os.path.join(folder, version + '.dxf')
    d.saveas(f)
    return f

def objects(f):
    subprocess.run([tool, 'read', f, f + '.akd'], check=True)
    keep, inside = [], ''
    for l in open(f + '.akd', encoding='utf-8'):
        if l.startswith('B\t'):
            inside = l.split('\t')[1]
        if l[0] in 'EA' and not inside.startswith(('*', '_')) or l.startswith('E') and 'la=CUT' in l:
            keep.append('\t'.join(p for p in l.strip().split('\t') if not p.startswith(('h=', 'rw=<>', 'bl=*'))))
    return keep

want = objects(make('R2000'))
bad = 0
for v in ('R12', 'R2004', 'R2010', 'R2018'):
    got = objects(make(v))
    for a, b in zip(want + [''] * len(got), got):
        if a != b:
            bad += 1
            print(v, '\n  R2000:', a, '\n  ', b)
print(len(want), 'objects compared in 5 versions,', bad, 'differ')
sys.exit(bad != 0)
