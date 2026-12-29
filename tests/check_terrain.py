"""Check the SD player's actual sampling, chunk assembly and movement without the LCD."""
import ast
import math
from pathlib import Path
from struct import pack, unpack_from
from types import SimpleNamespace

runtime = Path(__file__).resolve().parents[1] / "scene/picocalc_app.py"
source = ast.parse(runtime.read_text(encoding="utf-8"))
source.body = [f for f in source.body if
               (isinstance(f, ast.FunctionDef) and f.name in
                ("_ground_at", "_sample_grid", "_terrain_chunk", "_draw_terrain", "_blocked", "run"))
               or (isinstance(f, ast.Assign) and isinstance(f.targets[0], ast.Name)
                   and f.targets[0].id == "_LAND_SCALE")]


class Mesh:
    def __init__(self, _):
        self.faces = []

    def reserve_triangles(self, count):
        self.count = count
        return True

    def set_depth_sort_enabled(self, value):
        assert value

    def add_triangle(self, *face):
        self.faces.append(face)
        return True


# The two triangles in a cell are intentionally not coplanar.
samples = (0, 0, 0, 0, 400, 0, 0, 0, 0)
tile = [2, 8, 8, 1, 1, pack("<9H", *samples), []]
env = dict(_levels=0, _terrain=[[0, 0, 0, 1, 0, tile]],
           engine=SimpleNamespace(Sprite3D=Mesh), unpack_from=unpack_from,
           _objects=[], _events={}, _hidden=set(), _arena=None, _x=-3, _z=0,
           _heading=0, _held=False, _rt=None, _profile=None, _project_keys={}, _bindings={}, _down=None, _ending="", _eye_offset=1.4, _billboards={},
           _dialogue=[], _solid={}, _motions={}, _cues=[], _scale={}, _pages={}, _yaw={}, _tick_audio=lambda vm: None, _tick_timers=lambda vm: False, _feedback=lambda *args: False, _draw=lambda draw: None,
           BUTTON_UP=1, BUTTON_DOWN=2, BUTTON_LEFT=3, BUTTON_RIGHT=4, BUTTON_CENTER=5, BUTTON_BACK=6)
env.update(vars(math))
exec(compile(source, str(runtime), "exec"), env)
height = env["_ground_at"]
scale = env["_LAND_SCALE"]
assert height(-3, -3) == 0 and height(-1, -1) == 2 and height(0, 0) == 4
assert height(0, 1) == 3 and height(0, -1) == 3 and height(4, 0) == 0
for i in range(4):
    env["_terrain_chunk"](tile, pack("<HH", 11, 12))
    mesh = tile[6][-1][2]
    assert len(mesh.faces) == mesh.count == 2
    for face, color in zip(mesh.faces, (11, 12)):
        assert face[9] == color
        # Both halves must face up for the native back-face test.
        assert (face[5]-face[2])*(face[6]-face[0]) > (face[3]-face[0])*(face[8]-face[2])
        for k in (0, 3, 6):
            assert height(face[k]/scale, face[k+2]/scale) == face[k+1]/scale
env["run"](SimpleNamespace(button=1, draw=None))
assert -3 < env["_x"] < -2.81
assert abs(env["_eye_height"] - (1.4 + height(env["_x"], 0))) < 1e-6
tile[5] = pack("<9H", *(3*h for h in samples))
assert env["_blocked"](env["_x"]+.1, 0)
env["_terrain"].clear()
assert height(0, 0) == 0 and not env["_blocked"](env["_x"]+.1, 0)

# Look along +X from the foot of a 16-unit rise across a single 0.25-unit cell.
# The center ray must hit the first triangle beyond Level's fixed near plane.
calls = []
grid = [0]*1089
grid[16*33+19] = 1600
tile = [32, 8, 8, 8, 1, pack("<1089H", *grid), []]
env.update(_terrain=[[0, 0, 0, 1, 0, tile]],
           _x=.5, _z=.0625, _eye_height=.3, Vector=lambda x, z: (x, z),
           _level=SimpleNamespace(render_3d_sprite=lambda *args: calls.append(args)))
for _ in range(16):
    env["_terrain_chunk"](tile, pack("<HH", 11, 12)*64)
env["_draw_terrain"](SimpleNamespace(x=1, y=0))
target = tile[6][10][2]
mesh, eye, _, eye_y = next(call for call in calls if call[0] is target)
a, b, c = [mesh.faces[4][k:k+3] for k in (0, 3, 6)]
assert eye[0] == a[0] and eye[1] == (3*a[2]+b[2])/4 and eye_y == .3*scale
depth = (c[0]-a[0])*(eye_y-a[1])/(c[1]-a[1])
assert depth > .1
assert math.isclose(height(.5 + depth/scale, .0625), .3)


# Rotate and translate a copy. Both rendering and sampling must use its local axes.
env["_terrain"].append([10, -5, 2, 0, 1, tile])
assert height(10, -4.25) == 18 and height(10, -5) == 2
assert height(6, -5) == 2 and height(5.99, -5) == 0
assert height(.75, 0) == 16
env.update(_x=9.9375, _z=-4.5, _eye_height=2.3)
calls.clear()
env["_draw_terrain"](SimpleNamespace(x=0, y=1))
assert any(mesh is target and eye == (.5*scale, .0625*scale) and aim == (1, 0)
           and math.isclose(eye_y, .3*scale) for mesh, eye, aim, eye_y in calls)
# Overlapping grids use the highest layer regardless of their order.
env["_terrain"].append([0, 0, 1, 1, 0, [2, 4, 12, 1, 2, pack("<9H", *samples), []]])
for _ in range(2):
    assert height(0, 0) == 9 and height(.75, 0) == 16 and height(0, 3) == 5
    env["_terrain"].reverse()

# Compare every draw call when the grid holds only SD offsets. Two terrain
# instances share the same samples and must retain their own camera transforms.
from io import BytesIO
import json
records = BytesIO()
expected = [(m.faces, eye, aim, h) for m, eye, aim, h in calls]
env.update(json=json, _unpack=lambda data: pack("<HH", 11, 12)*64)
env["_terrain"] = env["_terrain"][:2]
tile[6].clear()
for i in range(16):
    env["_terrain_chunk"](tile, records.tell())
    records.write(b'#@land ["colors"]\n')
calls.clear()
env["_draw_terrain"](SimpleNamespace(x=0, y=1), records)
assert [(m.faces, eye, aim, h) for m, eye, aim, h in calls] == expected
assert all(type(item[2]) is int for item in tile[6])

# Force a fragmented heap. The fallback covers every cell with its original
# pair of face colors and draws the most distant row first in both directions.
class SmallMesh(Mesh):
    def reserve_triangles(self, count):
        assert count in (128, 16)
        return count == 16 and super().reserve_triangles(count)

colors = pack("<128H", *range(128))
reference = [env["_terrain_chunk"](tile, colors, i).faces for i in range(16)]
env.update(engine=SimpleNamespace(Sprite3D=SmallMesh), collect=lambda: None,
           Vector=lambda x,z: SimpleNamespace(x=x,y=z), _unpack=lambda data: colors,
           _terrain=[[0,0,0,1,0,tile]], _x=-3)
for sign in (1,-1):
    env["_z"] = -5*sign
    calls.clear()
    env["_draw_terrain"](SimpleNamespace(x=0,y=sign), records)
    assert len(calls) == 16*8
    chunks = []
    for start in range(0, len(calls), 8):
        strips = [m.faces for m, _, _, _ in calls[start:start + 8]]
        chunks.append(sum(strips[::-sign], []))
    assert sorted(chunks) == sorted(reference)
