# Pico Scene Studio SD app.
from binascii import a2b_base64
import json
import deflate
from io import BytesIO
from time import ticks_ms, ticks_diff, ticks_add
from struct import unpack_from
from math import cos, sin, radians, atan2, sqrt, floor, ceil, pi
from gc import collect
import engine
from picoware.engine.level import Level
from picoware.system.vector import Vector
from picoware.system.buttons import BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT, BUTTON_BACK, BUTTON_CENTER


class RoomGame(engine.Game):
    pass


_game = None
_arena = None
_logic = ()
_level = None
_objects = []
_open_targets = {}
_batches = []
_ground = None
_terrain = []
# Level clips at 0.1 render units. On the steepest legal grid a slope can
# rise 128 units in 0.025 after scaling, close enough to disappear even at normal eye height.
# Scale the mesh and eye together to move that cut inside the eye clearance.
# A power of two preserves shared edges and the projected screen positions.
_LAND_SCALE = 4096
_sprites, _frames, _billboards = {}, {}, {}


def _unpack(encoded):
    packed = BytesIO(a2b_base64(encoded))
    size = unpack_from(">I", packed.read(4))[0]
    bits = 5
    while bits < 15 and (1 << bits) < size:
        bits += 1
    with deflate.DeflateIO(packed, deflate.ZLIB, bits) as stream:
        return stream.read(size)


def _mesh(encoded):
    return _mesh_from_data(_unpack(encoded))


def _mesh_from_data(data):
    # Picoware drops the native wrapper without releasing PSRAM triangles.
    # Use GC-owned buffers so replacing a room can reclaim the entire mesh.
    mesh = engine.Sprite3D(False)
    if not mesh.reserve_triangles(len(data) // 38):
        raise MemoryError("Could not load a room mesh")
    mesh.set_depth_sort_enabled(False)
    for offset in range(0, len(data), 38):
        face = unpack_from("<9fH", data, offset)
        if _levels:
            face = face[:9]+(_gray(face[9]),)
        if not mesh.add_triangle(*face, False):
            raise MemoryError("Could not load a room mesh")
    return mesh


def _batch(source):
    line = source.readline()
    if not (line.startswith(b"#@batch ") or line.startswith(b"#@chunk ")):
        raise ValueError("Missing geometry batch")
    return json.loads(line[8:])


def _geometry(source, size, collision=False):
    # The partition tree and broad-phase bounds stay live. Each payload
    # consists of independent batches with at most a 512-byte inflate window.
    begin = source.tell()
    end = begin + size
    if _sd_stream:
        source.seek(end)
        return (begin, end)
    items = bytearray() if collision else []
    while source.tell() < end:
        owner, caster, encoded = _batch(source)
        if collision:
            items.extend(_unpack(encoded))
        else:
            items.append((owner, caster, _mesh(encoded)))
    return items


# Pin individual batches, including those in multi-batch partitions. A
# rotating cache misses on every frame when draw order exceeds capacity.
_mesh_cache = {}
_cache_left = 0


def _stream_batches(source, span, pin=True):
    global _cache_left
    at, end = span
    while at < end:
        cached = _mesh_cache.get(at)
        if cached is not None:
            at, batch = cached
            yield batch
            continue
        start = at
        batch = None
        try:
            if pin or start==span[0]:
                source.seek(start)
            owner, caster, encoded = _batch(source)
            at = source.tell()
            if owner in _hidden or caster in _hidden or owner in _invisible or caster in _invisible:
                continue
            data = _unpack(encoded)
            encoded = None
            batch = (owner, caster, _mesh_from_data(data))
            # Budget for native triangles, wrapper and dictionary overhead.
            cost = 256 + 64*(len(data)//38)
            data = None
            if pin and cost <= _cache_left:
                _mesh_cache[start] = (at, batch)
                _cache_left -= cost
        except MemoryError:
            # Drop optional meshes before retrying this exact SD span. Leave
            # caching off until the next room, so a second failure propagates.
            if not _mesh_cache:
                raise
            _mesh_cache.clear()
            _cache_left = 0
            data = encoded = batch = None
            collect()
            source.seek(start)
            at = start
            continue
        yield batch


def _collider(row):
    x, z, height, encoded = row
    data = _unpack(encoded)
    low = [float("inf")] * 3
    high = [-float("inf")] * 3
    for offset in range(0, len(data), 38):
        face = unpack_from("<9fH", data, offset)
        for i in range(9):
            axis = i % 3
            low[axis] = min(low[axis], face[i])
            high[axis] = max(high[axis], face[i])
    return x, z, low, high, height, data


def _ground_at(x, z):
    top = 0
    for ox, oz, base, cs, sn, grid in _terrain:
        dx, dz = x-ox, z-oz
        n, width, depth, _, sy, heights, _ = grid
        u = ((cs*dx+sn*dz)/width+.5)*n
        v = ((cs*dz-sn*dx)/depth+.5)*n
        if 0 <= u <= n and 0 <= v <= n:
            top = max(top, base+sy*_sample_grid(n, heights, u, v))
    return _road_height(x,z,top) if _pages and _pages.roads else top


def _sample_grid(n, heights, x, z):
    if x >= n or z >= n:
        return 0
    k = (int(z)*(n+1)+int(x))*2
    x, z = x-int(x), z-int(z)
    a, b = unpack_from("<HH", heights, k)
    c, d = unpack_from("<HH", heights, k+2*(n+1))
    if x+z <= 1:
        return .01*(a*(1-x-z)+b*x+c*z)
    return .01*(d*(x+z-1)+b*(1-z)+c*(1-x))


def _terrain_bytes(encoded, expected):
    try:
        data = _unpack(encoded)
    except (ValueError, OSError, TypeError, IndexError):
        raise ValueError("Damaged terrain data")
    if len(data) != expected:
        raise ValueError("Incomplete terrain data")
    return data


def _terrain_chunk(grid, colors, index=None, row=None):
    # Shared sample grid, native render mesh per chunk, no triangle colliders.
    n, width, depth, side, rise, heights, meshes = grid
    across = n//side
    slot = len(meshes) if index is None else index
    x0 = slot%across*side
    z0 = slot//across*side
    if isinstance(colors, int):
        meshes.append((((x0+side*.5)/n-.5)*width, ((z0+side*.5)/n-.5)*depth, colors))
        return
    mesh = engine.Sprite3D(False)
    rows = side if row is None else 1
    if not mesh.reserve_triangles(2*side*rows):
        if index is not None and row is None and side>1:
            return None
        raise MemoryError("Could not load terrain")
    mesh.set_depth_sort_enabled(True)
    sx, sy, sz = width*_LAND_SCALE, rise*.01*_LAND_SCALE, depth*_LAND_SCALE
    pos = 0
    if row is not None:
        z0 += row
        pos = row*side*4
    for j in range(z0, z0+rows):
        z, t = (j/n-.5)*sz, ((j+1)/n-.5)*sz
        for i in range(x0, x0+side):
            x, r = (i/n-.5)*sx, ((i+1)/n-.5)*sx
            k = 2*(j*(n+1)+i)
            a, b = unpack_from("<HH", heights, k)
            c, d = unpack_from("<HH", heights, k+2*(n+1))
            first, second = unpack_from("<HH", colors, pos)
            pos += 4
            if _levels:
                first, second = _gray(first), _gray(second)
            if not (mesh.add_triangle(x,a*sy,z, x,c*sy,t, r,b*sy,z, first,False)
                    and mesh.add_triangle(r,d*sy,t, r,b*sy,z, x,c*sy,t, second,False)):
                raise MemoryError("Could not create terrain triangles")
    if index is not None:
        return mesh
    meshes.append((((x0+side*.5)/n-.5)*width, ((z0+side*.5)/n-.5)*depth, mesh))


def _draw_terrain(direction, source=None, half_view=None):
    global _cache_left
    order = []
    for index, (ox, oz, base, cs, sn, grid) in enumerate(_terrain):
        n, width, depth, side, _, _, meshes = grid
        dx, dz = _x-ox, _z-oz
        x, z = cs*dx+sn*dz, cs*dz-sn*dx
        fx = cs*direction.x+sn*direction.y
        fz = cs*direction.y-sn*direction.x
        reach = .5*side/n*(abs(fx)*width+abs(fz)*depth)
        # Test the whole chunk against both side planes before any SD seek.
        # The native projection uses screen height as its focal length.
        if half_view is not None:
            span = .5*side/n*(abs(fz)*width+abs(fx)*depth)
            margin = span + reach*half_view
        eye = Vector(x*_LAND_SCALE, z*_LAND_SCALE)
        aim = Vector(fx, fz)
        height = (_eye_height-base)*_LAND_SCALE
        for i, (cx, cz, mesh) in enumerate(meshes):
            distance = (cx-x)*fx+(cz-z)*fz
            if distance+reach > 0:
                if half_view is not None and abs((cz-z)*fx-(cx-x)*fz) > distance*half_view+margin:
                    continue
                order.append((-distance, index, i, mesh, eye, aim, height))
    order.sort()
    for _, index, slot, mesh, eye, aim, height in order:
        if isinstance(mesh, int):
            # Copies use the same local mesh and a different camera. Room data
            # offsets are unique across terrain and other geometry batches.
            offset = mesh
            cached = _mesh_cache.get(offset)
            if cached is not None and not isinstance(cached, bytes):
                _level.render_3d_sprite(cached, eye, aim, height)
                continue
            grid = _terrain[index][5]
            side = grid[3]
            colors = cached
            if colors is None:
                source.seek(offset)
                line = source.readline()
                if not line.startswith(b"#@land ") or not line.endswith(b"\n"):
                    raise ValueError("Missing terrain chunk")
                colors = _terrain_bytes(json.loads(line[7:])[0], 4*side*side)
            mesh = _terrain_chunk(grid, colors, slot)
            if mesh is None and _mesh_cache:
                _mesh_cache.clear()
                _cache_left = 0
                collect()
                mesh = _terrain_chunk(grid, colors, slot)
            if mesh is None:
                # A fragmented heap may have room for a row but not a full
                # 128-triangle patch. Keep the SD colors and draw far rows first.
                collect()
                rows = range(side-1,-1,-1) if aim.y>0 else range(side)
                for row in rows:
                    strip = _terrain_chunk(grid, colors, slot, row)
                    _level.render_3d_sprite(strip, eye, aim, height)
                    del strip
                continue
            cost = 256 + 128*side*side
            if cost <= _cache_left:
                _mesh_cache[offset] = mesh
                _cache_left -= cost
        _level.render_3d_sprite(mesh, eye, aim, height)


def _game_id():
    return [SAVE_ID, ENTRY]


def _capture():
    now = ticks_ms()
    gates = [[i,max(0,ticks_diff(t,now))] for i,t in _open_targets.items()]
    return dict(room=_room, profile=_profile is not None, tools=_rt.snapshot() if _rt else None, gates=gates, dynamic=_actor_snapshot(),pose=[_x,_z,_heading], done=list(_done), inside=list(_inside),
                arena=[_arena.shield,_arena.score,[r[4] for r in _arena.rivals],_arena.ammo,_arena.cooldown] if _arena else None)


def _restore(data, vm):
    global _x, _z, _heading, _eye_height, _inside, _prompt, _profile
    from math import isfinite
    room = data["room"]
    x,z,angle = data["pose"]
    if not all(isfinite(n) for n in (x,z,angle)):
        raise ValueError()
    done = {tuple(p) for p in data["done"]}
    inside = set(data["inside"])
    gates = {int(i):max(0,min(int(t),300000)) for i,t in data["gates"]}
    arena = data["arena"]
    if room not in ROOMS or max(abs(x),abs(z))>100000:
        raise ValueError()
    dynamic = data.get("dynamic",[[],[]])
    if len(dynamic) not in (2,4) or any(type(rows)!=list for rows in dynamic):
        raise ValueError()
    for row in dynamic[0]:
        if (len(row) not in (7,8,9) or type(row[0])!=int or row[0]<0 or type(row[1])!=int
                or type(row[5])!=bool or type(row[6])!=list or not all(isfinite(n) for n in row[2:5]+row[7:])):
            raise ValueError()
    tools = data.get("tools")
    if tools is not None and (not _rt or len(tools) not in (19,21)):
        raise ValueError()
    if arena:
        shield, score, hp = arena[:3]
        if (not _arena or len(hp)!=len(_arena.rivals) or len(arena) not in (3,5)
                or not all(isfinite(n) for n in arena[:2]+hp+arena[3:])):
            raise ValueError()
    _done.clear()
    _done.update(done)
    _load_room(room,vm,True)
    now = ticks_ms()
    for i, duration in gates.items():
        _hidden.add(i)
        _open_targets[i] = ticks_add(now,duration)
    _x, _z, _heading, _inside, _prompt = x, z, angle, inside, ""
    _restore_actors(dynamic)
    if data.get("profile"):
        _profile = _Profile()
    if tools:
        _rt.restore(tools)
    _done.update(done)
    _eye_height = _eye_offset + (_rt.feet if _rt and _rt.gravity else _ground_at(_x,_z))
    if _rt and _rt.avatar>=0:
        _rt.sync_avatar()
    if arena:
        _arena.shield, _arena.score = shield, score
        _arena.ammo = max(0,min(_arena.magazine,int(arena[3]))) if len(arena)==5 else _arena.magazine
        _arena.cooldown = max(0,min(10000,int(arena[4]))) if len(arena)==5 else 0
        for i in range(len(hp)):
            _arena.rivals[i][4] = hp[i]


def _resume(elapsed):
    global _actor_time, _sensor_time
    _sensor_time = _actor_time = ticks_ms()
    if _profile:
        _profile.last = _actor_time
    if _rt:
        _rt.last = _actor_time
    for i in _open_targets:
        _open_targets[i] = ticks_add(_open_targets[i],elapsed)
    if _arena:
        _arena.last = ticks_ms()


def _remember_room():
    now = ticks_ms()
    dynamic = _actor_snapshot()
    dynamic[1] = []
    _visits[_room] = dict(dynamic=dynamic, tools=_rt.snapshot() if _rt else None,
        counts={k:v for k,v in _counters.items() if k.startswith(("@","local."))},
        flags=[f for f in _flags if f.startswith("local.")], bindings=dict(_bindings),
        timers={k:[max(1,ticks_diff(v[0],now)),v[1]] for k,v in _timers.items()},
        gates=[[i,max(0,ticks_diff(t,now))] for i,t in _open_targets.items()],
        hidden=list(_invisible), disabled=list(_disabled), solid=list(_solid.items()),
        profile=_profile is not None)


def _revisit(data):
    global _remember, _profile
    _remember = True
    _restore_actors(data["dynamic"])
    _counters.update(data["counts"])
    _flags.update(data["flags"])
    _bindings.update(data["bindings"])
    _invisible.update(data["hidden"])
    _disabled.update(data["disabled"])
    _solid.update(dict(data["solid"]))
    if _rt and data["tools"]:
        _rt.restore(data["tools"])
        _rt.feet = _ground_at(_x,_z)
        _rt.vx = _rt.vz = _rt.vy = 0
        _rt.grounded = True
        _rt.ride = -1
    now = ticks_ms()
    for k,(remaining,interval) in data["timers"].items():
        _timers[k] = (ticks_add(now,remaining),interval)
    for i,t in data["gates"]:
        _hidden.add(i)
        _open_targets[i] = ticks_add(now,t)
    if data["profile"]:
        _profile = _Profile()


def _read_room(name, scenery=False):
    global _ground, _x, _z, _heading, _eye_offset, _objects, _logic, _arena, _batches
    grids = []
    grid = None
    color_budget = None
    expected_objects = None
    pending_pages = 0
    # Seek directly to this room's records on SD.
    with open(_DATA_FILE, "rb") as source:
        source.seek(ROOMS[name])
        while True:
            offset = source.tell()
            line = source.readline()
            if not line.startswith(b"#@") or not line.endswith(b"\n"):
                raise ValueError("Missing or incomplete room data")
            if grid is not None and not line.startswith(b"#@heights ") and not line.startswith(b"#@land "):
                if filled != len(grid[5]) or len(grid[6]) != chunks or not line.startswith(b"#@terrain "):
                    raise ValueError("Incomplete terrain grid")
                grid = None
            if line == b"#@end\n":
                if pending_pages or (expected_objects is not None and next_object != expected_objects):
                    raise ValueError("Incomplete room object list")
                break
            tag, raw = line[2:].split(b" ", 1)
            if scenery and tag in (b"obstacle", b"event", b"rules"):
                continue
            if tag in (b"shape", b"paged"):
                # Avoid doubling a contiguous list of hundreds of offsets on
                # a fragmented heap. The high bit of the ID remains the road flag.
                if not _shapes or len(_shapes[-1])==64:
                    _shapes.append([])
                _shapes[-1].append(offset)
                if tag == b"paged":
                    source.seek(source.tell()+json.loads(raw)[2])
                continue
            if tag == b"frame":
                # Frames follow their sprite record in pose/direction order.
                _frames[sprite_id][2].append(offset)
                continue
            row = json.loads(raw)
            if tag in (b"terrain",b"rival",b"billboard",b"actor",b"page",b"mesh"):
                i = next_object
                next_object += 1
            if tag == b"start":
                next_object = 0
                expected_objects = row[4]
                if scenery:
                    continue
                _x, _z, degrees, _eye_offset, count = row
                # Reserve the exact object index before any grids or meshes
                # fragment the heap. Terrain, rivals and unloaded props keep slots.
                _objects = [None] * count
                # Wider cells limit the number of small bytearrays in cities.
                _pages.pitch = 84 if count>=1000 else 8
                _heading = radians(degrees)
            elif tag == b"slots":
                if not 0 < row[0] <= expected_objects-next_object:
                    raise ValueError("Invalid scenery slots")
                next_object += row[0]
                pending_pages += row[0]
            elif tag == b"cell":
                road,u,v,n,size = row
                if not 0 < n <= pending_pages or size != 9*((n+23)//24)+4*((16*n+2)//3):
                    raise ValueError("Invalid scenery block")
                pending_pages -= n
                _pages.index(source,road,u,v,n,size)
            elif tag == b"obstacle":
                _obstacles.append(row)
            elif tag == b"grid":
                if (len(row) != 5 or row[0] not in (8,16,32) or row[3] != 8 or
                        row[1] <= 0 or row[2] <= 0 or row[4] <= 0):
                    raise ValueError("Invalid terrain grid")
                grid = row + [bytearray(2*(row[0]+1)**2), []]
                grids.append(grid)
                filled = 0
                chunks = (row[0]//row[3])**2
                # Retain at most one full 32x32 color map from the validation
                # pass. Leave room for the rest of the scene and skip cutscene sets.
                if color_budget is None:
                    color_budget = 4096 if _sd_stream and not scenery and mem_free() >= 98304 else 0
            elif tag == b"heights":
                if grid is None or row[0] != filled or filled >= len(grid[5]):
                    raise ValueError("Invalid terrain height offset")
                data = _terrain_bytes(row[1], min(1024, len(grid[5])-filled))
                grid[5][filled:filled+len(data)] = data
                filled += len(data)
            elif tag == b"land":
                if grid is None or filled != len(grid[5]) or len(grid[6]) >= chunks:
                    raise ValueError("Unexpected terrain chunk")
                colors = _terrain_bytes(row[0], 4*grid[3]*grid[3])
                _terrain_chunk(grid, offset if _sd_stream else colors)
                if color_budget >= len(colors):
                    _mesh_cache[offset] = colors
                    color_budget -= len(colors)
            elif tag == b"terrain":
                if len(row) != 6 or not 0 <= row[5] < len(grids):
                    raise ValueError("Missing terrain grid")
                row[5] = grids[row[5]]
                _terrain.append(row)
            elif tag == b"rules":
                _room_tones(source, row)
                _logic = row
            elif tag == b"arena":
                _arena = Arena(row)
            elif tag == b"sprite":
                sprite_id = row[0]
                _sprites[sprite_id] = row[1:] + [0, 0]  # pose and fractional frame (thousandths)
                _frames[sprite_id] = [-1, None, []]
            elif tag == b"billboard":
                sprite, x, z, bottom, yaw, sx, sy, sz = row
                yaw = radians(yaw)
                row[4] = yaw
                _billboards[i] = row
                rx = sqrt((sx*cos(yaw))**2+(sz*sin(yaw))**2)/2
                rz = sqrt((sx*sin(yaw))**2+(sz*cos(yaw))**2)/2
                if not scenery:
                    _objects[i] = (x,z,(-rx,0,-rz),(rx,sy,rz),bottom,None)
            elif tag == b"actor" or tag == b"page":
                if tag==b"page":
                    _pages.add(i,row)
                else:
                    pos = source.tell()
                    _read_model(source,i,row)
                    source.seek(pos)
            elif tag == b"mesh":
                if scenery:
                    source.seek(source.tell()+row[5])
                    continue
                row[5] = _geometry(source, row[5], True)
                _objects[i] = row
            elif tag == b"event":
                _events[row[0]] = row[1]
            elif tag == b"nodes":
                _batches = [None] * ((row[0]+15)//16 if _sd_stream else row[0])
                node_index = 0
            elif tag == b"tree":
                # Keep the exported 32-byte records packed on low-memory
                # boards. A block has at most 16 nodes, including empty spans.
                block = a2b_base64(row[0])
                base = source.tell()
                if _sd_stream:
                    _batches[node_index] = (base, block)
                    node_index += 1
                    source.seek(base + unpack_from("<I", block, len(block)-4)[0])
                else:
                    for at in range(0, len(block), 32):
                        node = unpack_from("<ffffiiII", block, at)
                        data = _geometry(source, node[7]-node[6])
                        _batches[node_index] = node[:6] + (data,)
                        node_index += 1
            elif tag == b"ground":
                _ground = _geometry(source, row[0]) if row[0] else None


def _load_room(name, vm=None, restoring=False):
    global _room, _ground, _x, _z, _heading, _hidden, _inside, _radius, _budget
    global _cache_left
    _mesh_cache.clear()
    _cache_left = 0
    _clear_actors()
    if _rt:
        _rt.__init__()
    global _terrain, _eye_offset, _eye_height, _room_time, _batches, _arena, _logic, _objects
    _logic = ()
    _index_rules(())
    _arena = None
    _sprites.clear()
    _billboards.clear()
    _frames.clear()
    _objects.clear()
    _batches = []
    _events.clear()
    _open_targets.clear()
    if _mix.get("keep")==0:
        _audio_action(vm,"stopMusic","")
    _leave_room()
    _apply_idle(vm)
    _ground = None
    _terrain.clear()
    collect()
    _read_room(name)
    _index_rules(_logic)
    seen = set()
    for rule in _logic:
        trigger = rule[0]
        if rule[3]=="stream":
            _radius = int(rule[4])
        if rule[3]=="budget":
            _budget = tuple(map(int,rule[4].split(",")))
        for k in range(3,len(rule),2):
            if rule[k]=="attach":
                child,parent = rule[k+1]
                _children.setdefault(parent,[]).append(child)
            if rule[k]=="machine" and ",touch," in rule[k+1][1]:
                i = rule[k+1][0]
                name2 = "contact:"+str(i)
                if name2 not in seen:
                    seen.add(name2)
                    _pairs.append((name2,i,-1))
        if trigger not in seen and trigger.startswith("watch:"):
            seen.add(trigger)
            _subscribe(trigger)
        if trigger not in seen and (trigger.startswith("collision:") or trigger.startswith("contact:")):
            seen.add(trigger)
            ids = trigger.split(":")[1].split("|")
            _pairs.append((trigger,int(ids[0]),int(ids[1]) if len(ids)>1 else -1))
    if _pages:
        _pages.fixed = [i for i in range(len(_objects)) if _objects[i] is not None]
        # Release temporary JSON rows before decoding the first visible mesh.
        collect()
    if not restoring:
        _stream()
    global _sensor_time
    _sensor_time = _room_time = ticks_ms()
    _eye_height = _eye_offset + _ground_at(_x, _z)
    _room = name
    if _rt:
        _rt.feet = _ground_at(_x,_z)
        _rt.last = ticks_ms()
    _hidden = {i for i, e in _events.items() if e["remove"] and (name, e["id"]) in _done}
    _inside = set()
    collect()
    if _sd_stream:
        # A heap scan takes several milliseconds on PicoCalc. Size the
        # cache once per room and reserve space for scenery and gameplay.
        _cache_left = min(65536, max(0, mem_free()-65536))
    if not restoring:
        if name in _visits:
            _revisit(_visits.pop(name))
            _trigger(vm,"revisit")
        else:
            _trigger(vm, "start")


def _trigger(vm, event, instance=None):
    if _logic and not _ending:
        _rules(vm,event,_logic,_arena.score if _arena else 0,_inventory,_arena,instance)


def _restart(vm):
    global _ending, _message, _prompt, _failed
    _failed = False
    _inventory.clear()
    _quiet(vm)
    _reset_logic()
    _inherit(_inventory)
    _done.clear()
    _ending, _message, _prompt = "", "", ""
    _load_room(ENTRY, vm)
    if not _ending:
        _feedback(False, vm)
    if _arena:
        _arena.update(False, vm)


def start(vm):
    global _game, _level, _events, _inventory, _done, _message, _prompt, _held
    _configure_display(vm.draw)
    _events, _inventory, _done = {}, set(), set()
    _message, _prompt, _held = "", "", False
    try:
        if HAS_CHIME:
            _prepare_chime(vm)
        size = vm.draw.size
        _game = RoomGame("Room", size, 65535, 0, None, None, None, None, vm.draw)
        _level = Level("Room", size, _game)
        _restart(vm)
        _draw(vm.draw)
        return True
    except Exception:
        stop(vm)
        raise


def _close_targets():
    # Keep a doorway open while the player is standing in it.
    now = ticks_ms()
    closed = False
    for i in tuple(_open_targets):
        if ticks_diff(now, _open_targets[i]) < 0:
            continue
        event = _events.get(i)
        if event and event["remove"] and (_room, event["id"]) in _done:
            del _open_targets[i]
            continue
        _hidden.discard(i)
        if _blocked(_x, _z, i):
            _hidden.add(i)
            _open_targets[i] = now
        else:
            del _open_targets[i]
            closed = True
    return closed


def _feedback(interact, vm):
    global _ending
    global _message, _deadline, _prompt, _inside
    if _dialogue or _ending or (_rt and _rt.panel):
        return False
    previous = _prompt
    _prompt = ""
    dirty = bool(_open_targets) and _close_targets()
    if (_pairs or _sensors) and _collisions(vm):
        dirty = True
        if _restored or _ending or _dialogue or (_rt and _rt.panel):
            return True
    if _logic:
        for event in _zone_events(_logic,_x,_z):
            _trigger(vm,event)
            dirty = True
            if _restored or _ending or _dialogue or (_rt and _rt.panel):
                return True
    if not _events:
        if _message and ticks_diff(ticks_ms(),_deadline)>=0:
            _message = ""
            return True
        return dirty or bool(previous)
    nearby = set()
    closest = None
    best = float("inf")
    touched = None
    ground = _rt.feet if _rt and _rt.gravity else _ground_at(_x, _z)
    for i, rule in _events.items():
        if i in _destroyed or i in _disabled or i in _open_targets or (_room, rule["id"]) in _done:
            continue
        x, z, low, high, height, _ = _objects[i]
        if high[1]+height < ground or low[1]+height > ground+1.4:
            continue
        dx = max(0, low[0]+x-_x, _x-high[0]-x)
        dz = max(0, low[2]+z-_z, _z-high[2]-z)
        distance = dx*dx + dz*dz
        if rule["trigger"] == "touch" and distance <= .25**2:
            if i in _inside:
                nearby.add(i)
            elif touched is None:
                touched = i
        elif rule["trigger"] == "interact" and distance <= 1.4**2 and distance < best:
            closest, best = i, distance
    _inside = nearby
    if closest is not None:
        _prompt = "Center: " + (_events[closest]["prompt"] or "Interact")
    chosen = closest if interact and closest is not None else touched
    if chosen is not None:
        rule = _events[chosen]
        if chosen == touched:
            _inside.add(chosen)
        if _logic:
            suffix = ":"+str(_copies.get(chosen,chosen))
        if _logic and not _rules(vm,"object"+suffix,_logic,0,_inventory,instance=chosen):
            return True
        passed = not rule["required"] or rule["required"] in _inventory
        text = rule["message"] if passed else rule["otherwise"]
        if text:
            _notice(text)
        if passed:
            if rule.get("sound"):
                _play_chime(vm)
            if rule["give"]:
                _give(_inventory,rule["give"])
            if rule["once"] or rule["remove"]:
                _done.add((_room, rule["id"]))
                if chosen == closest:
                    _prompt = ""
            if rule["remove"]:
                _hidden.add(chosen)
                if _sensors:
                    _notify_prop("destroy",chosen)
            if "openTarget" in rule:
                target = rule["openTarget"]
                _hidden.add(target)
                _open_targets[target] = ticks_add(ticks_ms(), rule["openSeconds"] * 1000)
            if _logic and (not _rules(vm,"success"+suffix,_logic,0,_inventory,instance=chosen) or _restored):
                return True
            _trigger(vm,rule["trigger"])
            if rule["give"] and not _dialogue and not _restored:
                _trigger(vm,"pickup")
            if _ending or _dialogue or _restored or (_rt and _rt.panel):
                return True
            if rule.get("finish"):
                _timers.clear()
                _ending = _message or "Level complete"
                _prompt = ""
            elif rule["destination"]:
                if _remember:
                    _remember_room()
                _load_room(rule["destination"],vm)
                _prompt = ""
        elif _logic:
            _rules(vm,"denied"+suffix,_logic,0,_inventory,instance=chosen)
        dirty = True
    elif _message and ticks_diff(ticks_ms(), _deadline) >= 0:
        _message = ""
        dirty = True
    return dirty or previous != _prompt


def _label(draw, text, x, y, width):
    draw.fill_rectangle(Vector(x, y), Vector(width, 16), 0x1082)
    draw.text(Vector(x+3, y+1), text, 0xffff)


def _overlay(draw):
    left, top, width, height = _safe
    item, corner = HUD["item"], HUD["corner"]
    if item and item in _inventory:
        w = min(width-8, int(draw.len(item))+19)
        x = left+(width-w-4 if corner.endswith("right") else 4)
        y = top+(height-20 if corner.startswith("Bottom") else 4)
        _label(draw, "", x, y, w)
        draw.fill_rectangle(Vector(x+3,y+4),Vector(5,5),0xff40)
        draw.fill_rectangle(Vector(x+7,y+6),Vector(6,2),0xff40)
        draw.fill_rectangle(Vector(x+11,y+7),Vector(2,3),0xff40)
        draw.text(Vector(x+16,y+1),_fit_text(draw,item,w-19),0xffff)
    y = top+height-20
    if item in _inventory and corner.startswith("Bottom"):
        y -= 18
    if _ending:
        y = top+min(height-16,height//2+34)
        hint = _fit_text(draw,"Center to play again",width-6)
        w = int(draw.len(hint))+6
        _label(draw,hint,left+(width-w)//2,y,w)
        y -= min(28,height//3)
    for text in (_prompt, _ending if _ending else _message):
        if text:
            lines = []
            while int(draw.len(text)) > width-14:
                end = len(text)-1
                while end>1 and int(draw.len(text[:end])) > width-14:
                    end -= 1
                space = text[:end+1].rfind(" ")
                if space > 0:
                    end = space
                lines.append(text[:end])
                text = text[end:].lstrip()
            lines.append(text)
            for line in reversed(lines):
                w = int(draw.len(line))+6
                if y<top:
                    break
                _label(draw, line, left+(width-w)//2, y, w)
                y -= 18


def _blocked(x, z, only=None):
    if abs(x) > 420 or abs(z) > 420:
        return True
    if only is None and _arena and _arena.occupied(x,z):
        return True
    ground = _ground_at(x, z)
    if _terrain and ground-_ground_at(_x, _z) > sqrt((x-_x)**2+(z-_z)**2)+.00001:
        return True
    if _rt and _rt.gravity:
        ground = _rt.feet
    for i in (_active_indices() if _pages else range(len(_objects))):
        collider = _objects[i]
        if collider is None or (_pages and i in _pages.roads) or (only is not None and i != only):
            continue
        cx, cz, low, high, height, data = collider
        if i in _hidden or not _solid.get(i, i not in _events or _events[i]["trigger"] != "touch"):
            continue
        px, pz = x - cx, z - cz
        if _rt and i in _rt.boxes:
            layer,mask,w,h,d,y,kind = _rt.boxes[i]
            if (kind=="solid" and mask&1 and abs(px)<=w+.22 and abs(pz)<=d+.22 and
                    height+y+h>ground+.001 and height+y<ground+1.4):
                return True
            continue
        if high[1]+height <= ground or low[1]+height >= ground+1.4:
            continue
        if not (low[0]-.22 <= px <= high[0]+.22 and low[2]-.22 <= pz <= high[2]+.22):
            continue
        if data is None:
            _, _, _, _, yaw, sx, _, sz = _billboards[i]
            lx, lz = px*cos(yaw)+pz*sin(yaw), -px*sin(yaw)+pz*cos(yaw)
            if (lx/(sx/2+.22))**2 + (lz/(sz/2+.22))**2 <= 1:
                return True
            continue
        if i in _scale:
            px,pz = px/_scale[i],pz/_scale[i]
        if i in _yaw:
            c,s = cos(_yaw[i]),sin(_yaw[i])
            px,pz = c*px+s*pz,-s*px+c*pz
        if isinstance(data, tuple):
            with open(_DATA_FILE, "rb") as source:
                source.seek(data[0])
                while source.tell() < data[1]:
                    if _hits_faces(_unpack(_batch(source)[2]), px, pz):
                        return True
        elif _hits_faces(data, px, pz):
            return True
    return False


def _hits_faces(data, px, pz):
    for offset in range(0, len(data), 38):
        f = unpack_from("<9fH", data, offset)
        positive = negative = False
        for i in (0, 3, 6):
            j = (i+3) % 9
            dx, dz = f[j]-f[i], f[j+2]-f[i+2]
            ox, oz = px-f[i], pz-f[i+2]
            side = dx*oz - dz*ox
            positive |= side > 0
            negative |= side < 0
            square = dx*dx + dz*dz
            t = max(0, min(1, (ox*dx+oz*dz)/square)) if square else 0
            if (ox-t*dx)**2 + (oz-t*dz)**2 <= .22**2:
                return True
        if positive != negative:
            return True
    return False


def _clip(poly, a, b, c):
    """Keep the part of a convex screen polygon where a*x + b*y + c >= 0."""
    result = []
    x, y = poly[-1]
    d = a*x + b*y + c
    for u, v in poly:
        e = a*u + b*v + c
        if (d < 0) != (e < 0):
            t = d / (d - e)
            result.append((x + t*(u-x), y + t*(v-y)))
        if e >= 0:
            result.append((u, v))
        x, y, d = u, v, e
    return result


def _advance_sprites():
    # Keep one clock per asset. If a render took several frame periods, show the
    # next pose once instead of skipping a whole loop on a slow display.
    global _room_time
    now = ticks_ms()
    elapsed = max(0, ticks_diff(now, _room_time))
    _room_time = now
    changed = False
    for sprite in _sprites.values():
        count, fps, loop = sprite[2], sprite[3], sprite[4]
        if count == 1 or (not loop and sprite[6] == count-1):
            continue
        sprite[7] += elapsed * fps
        if sprite[7] >= 1000:
            sprite[7] %= 1000
            sprite[6] = (sprite[6] + 1) % count
            changed = True
    return changed


def _sprite_views(draw, fx, fz):
    width, height = int(draw.size.x), int(draw.size.y)
    views = []
    sampled = {}
    for index, obj in _billboards.items():
        if index in _hidden or index in _invisible:
            continue
        sprite, x, z, bottom, yaw, sx, sy, sz = obj
        dx, dz = x - _x, z - _z
        depth = fx*dx + fz*dz
        if depth <= .1:
            continue
        side, directions, _, _, _, zero, pose, _ = _sprites[sprite]
        if _rt and index in _rt.machines and _rt.machines[index][2]:
            pose = (_rt.machines[index][2]-1)%_sprites[sprite][2]
        angle = atan2(-dz, -dx)
        scale = height / depth
        local = angle - yaw
        w = scale * sqrt((sx*sin(local))**2 + (sz*cos(local))**2)
        h = scale * sy
        left = width*.5 + (fx*dz-fz*dx)*scale - w*.5
        top = height*.5 - (bottom+sy-_eye_height)*scale
        l, t = max(0,left), max(0,top)
        r, b = min(width,left+w), min(height,top+h)
        if r-l < 1 or b-t < 1:
            continue
        direction = floor((local-radians(zero))*directions/(2*pi)+.5) % directions
        frame = pose*directions + direction
        cached = _frames[sprite]
        # Repeated instances share a frame even when other directions intervene.
        # Only one frame per asset persists between draws.
        key = (sprite,frame)
        if key not in sampled:
            if cached[0] != frame:
                with open(_DATA_FILE, "rb") as source:
                    source.seek(cached[2][frame])
                    encoded = json.loads(source.readline()[8:])[1]
                cached[0], cached[1] = frame, _unpack(encoded)
            sampled[key] = cached[1]
        # World-space origin for the screen's (0,0) on this billboard plane.
        ox = _x + fx*depth + fz*width/(2*scale)
        oz = _z + fz*depth - fx*width/(2*scale)
        oy = _eye_height + height/(2*scale)
        views.append((depth, (left,top,w,h,side,sampled[key],ox,oy,oz,scale,index),
                      [(l,t),(r,t),(r,b),(l,b)]))
    views.sort(key=lambda view: -view[0])
    return views


def _draw_sprite_part(draw, info, poly):
    left, top, w, h, side, frame = info[:6]
    xmin, xmax = min(p[0] for p in poly), max(p[0] for p in poly)
    ymin, ymax = min(p[1] for p in poly), max(p[1] for p in poly)
    # An unclipped rectangle needs no polygon work. Send each opaque span
    # to the native RGB332 blitter. Never paint across a mask hole or BSP cut.
    if not _levels and len(poly)==4 and all(x in (xmin,xmax) and y in (ymin,ymax) for x,y in poly) and hasattr(draw,"image_bytearray"):
        _blit_mask(draw,info,int(xmin),int(ymin),int(xmax),int(ymax))
        return
    first = max(0, int((xmin-left)*side/w))
    last = min(side, ceil((xmax-left)*side/w))
    for row in range(max(0,int((ymin-top)*side/h)), min(side,ceil((ymax-top)*side/h))):
        y0, y1 = max(ymin,top+h*row/side), min(ymax,top+h*(row+1)/side)
        strip = _clip(poly, 0,1,-y0)
        if strip:
            strip = _clip(strip, 0,-1,y1)
        if len(strip)<3:
            continue
        x = first
        while x < last:
            pixel = row*side+x
            if not (frame[side*side+pixel//8] & (128 >> (pixel%8))):
                x += 1
                continue
            color = frame[pixel]
            end = x+1
            while end < last:
                i = row*side+end
                if frame[i]!=color or not frame[side*side+i//8] & (128 >> (i%8)):
                    break
                end += 1
            shape = _clip(strip, 1,0,-(left+w*x/side))
            if shape:
                shape = _clip(shape, -1,0,left+w*end/side)
            if len(shape)>=3:
                rgb = ((color>>5)*31//7<<11) | (((color>>2)&7)*9<<5) | ((color&3)*31//3)
                points = [Vector(int(u),int(v)) for u,v in shape]
                for n in range(2,len(points)):
                    draw.fill_triangle(points[0],points[n-1],points[n],rgb)
            x = end


def _split_views(views, node, fx, fz):
    # Clip camera-facing sprites on the same BSP planes as the fixed meshes.
    front, back = [], []
    nx, ny, nz, offset = node[:4]
    for depth, info, poly in views:
        if poly is None:
            x,z,a,b,h,_ = _objects[info]
            side = nx*(x+(a[0]+b[0])/2)+ny*(h+(a[1]+b[1])/2)+nz*(z+(a[2]+b[2])/2)-offset
            (front if side>=0 else back).append((depth,info,None))
            continue
        ox, oy, oz, scale = info[6:10]
        a, b, c = (-nx*fz+nz*fx)/scale, -ny/scale, nx*ox+ny*oy+nz*oz-offset
        distances = [a*x+b*y+c for x,y in poly]
        if min(distances) >= 0:
            front.append((depth,info,poly))
        elif max(distances) <= 0:
            back.append((depth,info,poly))
        else:
            front.append((depth,info,_clip(poly,a,b,c)))
            back.append((depth,info,_clip(poly,-a,-b,-c)))
    return front, back


def _swap_scenery(data):
    # Only the renderer changes. The live room retains its actors, events,
    # inventory, timers and collision geometry throughout the shot.
    global _ground, _terrain, _batches, _sprites, _billboards, _frames
    global _hidden, _invisible, _models, _rt
    previous = (_ground,_terrain,_batches,_sprites,_billboards,_frames,
                _hidden,_invisible,_models,_rt)
    (_ground,_terrain,_batches,_sprites,_billboards,_frames,
     _hidden,_invisible,_models,_rt) = data
    return previous


def _draw_set(draw,stage):
    if stage[1] is None:
        _mesh_cache.clear()
        collect()
    previous = _swap_scenery(stage[1] or (None,[],[],{},{},{},(),(),{},None))
    try:
        if stage[1] is None:
            _read_room(stage[0],True)
        _render_room(draw)
    finally:
        stage[1] = _swap_scenery(previous)


def _draw(draw):
    global _x,_z,_eye_height,_heading
    if not _rt:
        return _render_room(draw)
    player = _x,_z,_eye_height,_heading
    _x,_z,_eye_height,_heading = _rt.view()
    try:
        if _rt.cut and _rt.cut[7]:
            _draw_set(draw,_rt.cut[7])
        else:
            _render_room(draw)
    finally:
        _x,_z,_eye_height,_heading = player


def _render_room(draw):
    # A resident model already owns its native mesh. Only paged shapes
    # need the SD file when drawing a room made entirely of actors.
    if _sd_stream and (_ground or _batches or _terrain or
                       (_models and any(pair[0] is None for pair in _buffers.values()))):
        with open(_DATA_FILE, "rb") as source:
            _draw_scene(draw, source)
    else:
        _draw_scene(draw)


def _draw_scene(draw, source=None):
    global _last_draw, _frame_cost
    _last_draw = ticks_ms()
    if _levels:
        draw = _DisplayInk(draw)
    direction = Vector(cos(_heading), sin(_heading))
    eye = Vector(_x, _z)
    size = draw.size
    draw.fill_screen(0x10c5 if _arena else 0x5D9F)
    horizon = int(size.y * .52)
    draw.fill_rectangle(Vector(0, horizon), Vector(size.x, size.y-horizon), 0x31ec if _arena or _mono else 0xBDF7)
    def render_batches(groups):
        if source is not None:
            groups = _stream_batches(source, groups)
        for owner, caster, mesh in groups:
            if owner not in _hidden and caster not in _hidden and owner not in _invisible and caster not in _invisible:
                if _profile:
                    start = ticks_us()
                _level.render_3d_sprite(mesh, eye, direction, _eye_height)
                if _profile:
                    _profile.render(owner,start)
    if _ground:
        render_batches(_ground)
    if _terrain:
        _draw_terrain(direction, source, .5*size.x/size.y)
    views = _sprite_views(draw, direction.x, direction.y) if _billboards else []
    if _models:
        _model_views(views,direction.x,direction.y)
    # Leaves contain clipped billboard fragments and independent props.
    stack = [(0 if _batches else -1, views)]
    while stack:
        index, parts = stack.pop()
        if index == -1:
            for _, info, poly in parts:
                if _profile:
                    start = ticks_us()
                if poly is None:
                    _draw_model(info,eye,direction,source)
                else:
                    _draw_sprite_part(draw, info, poly)
                if _profile:
                    _profile.render(info if poly is None else info[10],start)
            continue
        if index < -1:
            slot = -index-2
            if _sd_stream:
                base, block = _batches[slot >> 4]
                begin, end = unpack_from("<II", block, (slot & 15)*32+24)
                render_batches((base+begin, base+end))
            else:
                render_batches(_batches[slot][6])
            continue
        if _sd_stream:
            node = unpack_from("<ffffii", _batches[index >> 4][1], (index & 15)*32)
            nx, ny, nz, offset, near, far = node
        else:
            node = _batches[index]
            nx, ny, nz, offset, near, far, _ = node
        front, back = _split_views(parts, node, direction.x, direction.y) if parts else ((),())
        if nx*_x + ny*_eye_height + nz*_z < offset:
            near, far, front, back = far, near, back, front
        if near >= 0 or front:
            stack.append((near, front))
        stack.append((-index-2, ()))
        if far >= 0 or back:
            stack.append((far, back))
    if _arena:
        _arena.draw(draw,eye,direction)
    _overlay(draw)
    _draw_hud(draw,_inventory)
    if _budget:
        _draw_budget(draw)
    if _profile:
        _profile.show(draw)
    if _rt:
        _rt.paint(draw)
    _draw_dialogue(draw)
    draw.swap()
    _frame_cost = max(0,ticks_diff(ticks_ms(),_last_draw))


def run(vm, button=None):
    global _x, _z, _heading, _held, _eye_height
    if button is None:
        button = vm.button
    if button == BUTTON_BACK:
        vm.back()
        return
    _tick_audio(vm)
    interact = button == BUTTON_CENTER and not _held
    _held = button == BUTTON_CENTER
    if _ending:
        if interact:
            _restart(vm)
            _draw(vm.draw)
        return
    if _rt and _rt.panel:
        _rt.choose(vm,button,interact)
        _draw(vm.draw)
        return
    if _dialogue:
        if _choose(vm,button,interact):
            _draw(vm.draw)
        return
    if _rt and _rt.cut:
        _step_cut(vm,interact)
        _draw(vm.draw)
        return
    timed = _tick_timers(vm)
    if _ending or _dialogue or (_rt and _rt.panel) or (timed and _restored):
        _draw(vm.draw)
        return
    if _project_keys or _bindings or _down:
        timed = bool(_down) or timed
        if _input(vm,button):
            timed = True
            button,interact = -1,False
        if _ending or _dialogue or _restored or (_rt and _rt.panel):
            _draw(vm.draw)
            return
    if button in (BUTTON_LEFT, BUTTON_RIGHT):
        _heading += .12 if button == BUTTON_RIGHT else -.12
    elif button in (BUTTON_UP, BUTTON_DOWN) and not (_rt and _rt.gravity):
        step = .19 if button == BUTTON_UP else -.19
        x, z = _x + step*cos(_heading), _z + step*sin(_heading)
        if _terrain:
            grade = (_ground_at(x,z)-_ground_at(_x,_z))/abs(step)
            step *= max(.85,min(1.15,1-.25*grade))
            x, z = _x + step*cos(_heading), _z + step*sin(_heading)
        if not _blocked(x, _z):
            _x = x
        if not _blocked(_x, z):
            _z = z
        _eye_height = _eye_offset + _ground_at(_x, _z)
    if _rt and _rt.panel:
        _draw(vm.draw)
        return
    moving = bool(_motions)
    if moving or _pages:
        ride = _rt.ride if _rt else -1
        if ride>=0:
            old = _objects[ride]
        _advance_actors()
        if ride>=0:
            x,z = _x+_objects[ride][0]-old[0],_z+_objects[ride][1]-old[1]
            if not _blocked(x,z):
                _x,_z = x,z
    if _rt:
        timed = _rt.tick(button) or timed
    if _cues:
        pending = list(_cues)
        _cues.clear()
        for cue in pending:
            if cue.startswith("?"):
                test,hit,miss = cue[1:].split("~")
                cue = hit if _expression(test,True) else miss
            _trigger(vm,"signal:"+cue)
            if _restored or _ending or _dialogue or (_rt and _rt.panel):
                _draw(vm.draw)
                return
    dirty = _feedback(interact, vm) or timed or moving
    if _arena and not _ending and not _dialogue:
        if interact or button in (BUTTON_UP,BUTTON_DOWN,BUTTON_LEFT,BUTTON_RIGHT) or ticks_diff(ticks_ms(),_last_draw)>=65:
            _arena.update(interact,vm)
            dirty = _arena.started or dirty
    animate = _billboards and _advance_sprites()
    if dirty or _profile or animate or button in (BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT):
        _draw(vm.draw)


def stop(vm):
    _quiet(vm)
    global _game, _level, _objects, _batches, _ground, _arena, _terrain, _logic
    _logic = ()
    _arena = None
    _objects = []
    _batches = []
    _ground = None
    _terrain.clear()
    _events.clear()
    _open_targets.clear()
    _timers.clear()
    _sprites.clear()
    _frames.clear()
    _billboards.clear()
    _done.clear()
    _inventory.clear()
    _reset_logic()
    _index_rules(())
    _level = None
    _game = None
    _mesh_cache.clear()
    _clear_actors()
    if _rt:
        _rt.__init__()
    collect()
