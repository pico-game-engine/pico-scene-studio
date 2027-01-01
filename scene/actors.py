# Live props keep stable room indices. Page records retain only a small
# descriptor until the player reaches the mesh's activation radius.
from gc import mem_free

from struct import pack, unpack_from

class _PageGrid:
    # Preserve the room's stable indices. Keep each descriptor in 16 bytes
    # and decode just the cells that intersect the streaming circle.
    def __init__(self):
        self.clear()
    def clear(self):
        self.cells = {}
        self.roads = set()
        self.streets = {}
        self.pitch = 8
        self.live = set()
        self.fixed = []
        self.count = 0
        self.cache = {}
        self.source = None
    def reader(self):
        # The placement directory and all model data share the same file.
        if self.source is None:
            self.source = open(_DATA_FILE,"rb")
        return self.source
    def index(self,source,road,u,v,n,size):
        cells = self.streets if road else self.cells
        start = source.tell()
        if u not in cells:
            cells[u] = {}
        cells[u][v] = (start,n)
        self.count += n
        source.seek(start+size)
    def blocks(self,entry):
        if not isinstance(entry,tuple):
            yield entry
            return
        start,n = entry
        if start in self.cache:
            yield self.cache[start]
            return
        source = self.reader()
        source.seek(start)
        while n:
            count = min(n,24)
            line = source.read(9+4*((16*count+2)//3))
            if not line.startswith(b"#@block ") or line[-1:]!=b"\n":
                raise ValueError("Missing scenery block")
            data = a2b_base64(line[8:-1])
            if len(data)!=16*count:
                raise ValueError("Incomplete scenery block")
            # Cache small neighboring cells only. Large cells are
            # decoded one block at a time even at the largest radius.
            if entry[1]<=24 and len(self.cache)<8:
                self.cache[start] = data
            yield data
            n -= count
    def __len__(self):
        return self.count
    def add(self,i,row):
        x,z,y,shape = row
        # Roads need a larger search radius. Keep lot lookups local.
        cells,pitch = (self.streets,84) if shape&32768 else (self.cells,self.pitch)
        u,v = floor(x/pitch),floor(z/pitch)
        column = cells.get(u)
        if column is None:
            column = {}
            cells[u] = column
        if v not in column:
            column[v] = bytearray()
        column[v].extend(pack("<HfffH",i,x,z,y,shape))
        self.count += 1
    def buckets(self,cells,pitch,x,z,r):
        left,right = floor((x-r)/pitch),floor((x+r)/pitch)
        top,bottom = floor((z-r)/pitch),floor((z+r)/pitch)
        for u,column in cells.items():
            if left<=u<=right:
                for v,data in column.items():
                    if top<=v<=bottom:
                        yield data
    def nearby(self,x,z,r):
        if len(self.cache)>=8:
            self.cache.clear()
        yield from self.query(self.cells,self.pitch,x,z,r)
        # Include the far end of an 84-unit grid road and its shoulders.
        if self.streets:
            yield from self.query(self.streets,84,x,z,r+46)
    def query(self,cells,pitch,x,z,r):
        limit = r*r
        for entry in self.buckets(cells,pitch,x,z,r):
            for data in self.blocks(entry):
                for pos in range(0,len(data),16):
                    row = unpack_from("<HfffH",data,pos)
                    dx,dz = x-row[1],z-row[2]
                    if dx*dx+dz*dz<=limit:
                        yield row

_shapes, _pages, _models, _buffers = [], _PageGrid(), {}, {}
_motions, _copies, _yaw = {}, {}, {}
_destroyed, _contacts, _changed = set(), set(), set()
_pairs, _cues, _scale = [], [], {}
_children = {}
_pending_props, _edges, _instances_by_source = [], {}, {}
_pending_overflow = False
_sensor_time = 0


def _queue_prop(event,i):
    global _pending_overflow
    if len(_pending_props)>=512:
        _pending_overflow = True
        return False
    _pending_props.append((event,i))
    return True


def _instances(source):
    group = _instances_by_source.get(source)
    if group is None:
        group = [source]
        for j in _copies:
            if _copies[j]==source:
                group.append(j)
        _instances_by_source[source] = group
    return group

_obstacles,_legs = [],{}
_radius, _budget, _frame_cost, _actor_time = 0, None, 0, 0
_page_origin = None


def _clear_actors():
    global _pending_overflow
    _pending_overflow = False
    global _radius, _budget, _page_origin, _actor_time, _frame_cost
    if _sensors:
        _sensors.clear()
    for table in (_pending_props,_edges,_instances_by_source,_children,_scale,_cues,_obstacles,_legs,_shapes,_pages,_models,_buffers,_motions,_copies,_yaw,_destroyed,_contacts,_changed,_pairs):
        table.clear()
    _radius, _budget, _page_origin, _actor_time, _frame_cost = 0, None, None, ticks_ms(), 0


def _read_model(source, i, row):
    x,z,y,shape = row
    if shape not in _buffers:
        key = shape&32767
        source.seek(_shapes[key//64][key%64])
        line = source.readline()
        if line.startswith(b"#@paged "):
            low,high,size = json.loads(line[8:])
            collider = (0,0,low,high,0,_geometry(source,size,True))
        else:
            collider = _collider([0,0,0,json.loads(line[8:])[0]])
        mesh = None
        if not isinstance(collider[5],tuple):
            mesh = _mesh_from_data(collider[5])
            mesh.set_depth_sort_enabled(True)
        _buffers[shape] = (mesh,collider)
    _,_,low,high,_,data = _buffers[shape][1]
    if shape&32768:
        _pages.roads.add(i)
    _models[i] = shape
    _objects[i] = (x,z,low,high,y,data)


def _stream():
    global _page_origin
    if not _radius or not _pages:
        return
    if _page_origin and (_x-_page_origin[0])**2+(_z-_page_origin[1])**2<.25:
        return
    try:
        _update_pages()
        _page_origin = (_x,_z)
    finally:
        if _pages.source is not None:
            source,_pages.source = _pages.source,None
            source.close()


def _update_pages():
    load = []
    near = set()
    for row in _pages.nearby(_x,_z,_radius):
        i = row[0]
        near.add(i)
        if i not in _pages.live:
            load.append(row)
    if near==_pages.live:
        return
    evicted = False
    for i in _pages.live:
        if i not in near:
            evicted = True
            _pages.roads.discard(i)
            del _models[i]
            _objects[i] = None
    _pages.live.intersection_update(near)
    # Retain shared shapes across a page boundary even on a teleport.
    active = set(_models.values())
    for row in load:
        active.add(row[4])
    for shape in list(_buffers):
        if shape not in active:
            del _buffers[shape]
    # Reclaim discarded geometry and frame temporaries before the next mesh
    # allocation. On MicroPython these can otherwise fragment the free heap.
    if evicted and (load or mem_free()<32768):
        collect()
    for row in load:
        _read_model(_pages.reader() if row[4] not in _buffers else None,row[0],row[1:])
        _pages.live.add(row[0])
    if not evicted and mem_free()<max(32768,_budget[1]*1024 if _budget else 0):
        collect()


def _road_height(x,z,top):
    # Match ShadowLevel::roadHeight, including the higher of two crossings.
    for i in _pages.roads:
        cx,cz,lo,hi,h,data = _objects[i]
        px,pz = x-cx,z-cz
        if not (lo[0]<=px<=hi[0] and lo[2]<=pz<=hi[2]) or h+hi[1]<=top:
            continue
        if isinstance(data,tuple):
            with open(_DATA_FILE,"rb") as source:
                source.seek(data[0])
                while source.tell()<data[1]:
                    top = _road_top(px,pz,h,top,_unpack(_batch(source)[2]))
        else:
            top = _road_top(px,pz,h,top,data)
    return top


def _road_top(px,pz,h,top,data):
    for offset in range(0,len(data),38):
        ox,y,oz,x1,y1,z1,x2,y2,z2 = unpack_from("<9f",data,offset)
        ax,az,bx,bz = x1-ox,z1-oz,x2-ox,z2-oz
        det = ax*bz-az*bx
        if abs(det)<.0000001:
            continue
        u = ((px-ox)*bz-(pz-oz)*bx)/det
        v = (ax*(pz-oz)-az*(px-ox))/det
        if u>=-.00001 and v>=-.00001 and u+v<=1.00001:
            top = max(top,h+y+u*(y1-y)+v*(y2-y))
    return top


def _active_indices():
    if _pages:
        yield from _pages.fixed
        yield from _pages.live
    else:
        yield from range(len(_objects))


def _pose(i,x,z,turn=0,height=None,size=None,inherit=True):
    if inherit and i in _children:
        ox,oz,_,_,oh,_ = _objects[i]
        c,s = cos(turn),sin(turn)
        for child in _children[i]:
            if child not in _destroyed:
                cx,cz,_,_,ch,_ = _objects[child]
                dx,dz = cx-ox,cz-oz
                _pose(child,x+dx*c-dz*s,z+dx*s+dz*c,turn,ch if height is None else ch+height-oh)
    _,_,lo,hi,h,data = _objects[i]
    if height is not None:
        h = height
    old = _scale.get(i,1)
    if size is not None:
        _scale[i] = size
    if i in _billboards:
        b = _billboards[i]
        b[3] = h
        if size is not None:
            for j in (5,6,7):
                b[j] *= size/old
        b[1],b[2],b[4] = x,z,b[4]+turn
        rx = sqrt((b[5]*cos(b[4]))**2+(b[7]*sin(b[4]))**2)/2
        rz = sqrt((b[5]*sin(b[4]))**2+(b[7]*cos(b[4]))**2)/2
        lo,hi = (-rx,0,-rz),(rx,b[6],rz)
    elif turn or size is not None:
        # Keep collision vertices in mesh space, rotating the query instead.
        angle = _yaw.get(i,0)+turn
        _yaw[i] = angle
        _,_,a,b,_,_ = _buffers[_models[i]][1]
        c,s = cos(angle),sin(angle)
        xs = [u*c-v*s for u in (a[0],b[0]) for v in (a[2],b[2])]
        zs = [u*s+v*c for u in (a[0],b[0]) for v in (a[2],b[2])]
        lo,hi = (min(xs),a[1],min(zs)),(max(xs),b[1],max(zs))
        if i in _scale:
            k = _scale[i]
            lo,hi = tuple(v*k for v in lo),tuple(v*k for v in hi)
    _objects[i] = (x,z,lo,hi,h,data)
    _changed.add(i)


def _clear_owned(table,i):
    prefix = _timer_key("",i)
    for key in list(table):
        if key.startswith(prefix):
            del table[key]


def _copy_actor(i,x,z,slot=None):
    if slot is None:
        for j in _copies:
            if j in _destroyed:
                slot = j
                break
    if slot is None or slot==len(_objects):
        if len(_copies)>=32:
            return -1
        slot = len(_objects)
        _objects.append(None)
    elif slot not in _copies:
        raise ValueError()
    # A Destroy followed by Duplicate can reuse its own source slot.
    if slot!=i:
        for table in (_events,_models,_billboards,_yaw,_motions):
            table.pop(slot,None)
    _solid.pop(slot,None)
    for group in (_destroyed,_disabled,_invisible,_hidden):
        group.discard(slot)
    if slot in _copies:
        _clear_owned(_timers,slot)
        _clear_owned(_counters,slot)
        for key in list(_edges):
            if key[1]==slot or key[2]==slot:
                del _edges[key]
        for key in list(_contacts):
            if key[1]==slot or key[2]==slot:
                _contacts.discard(key)
        _pending_props[:] = [e for e in _pending_props if e[1]!=slot]
    _instances_by_source.clear()
    _copies[slot] = _copies.get(i,i)
    _legs.pop(slot,None)
    if _rt:
        _rt.copy(i,slot)
    if _pages and slot not in _pages.fixed:
        _pages.fixed.append(slot)
    _objects[slot] = _objects[i]
    _scale[slot] = _scale.get(i,1)
    if i in _billboards:
        _billboards[slot] = list(_billboards[i])
    else:
        _models[slot] = _models[i]
        _yaw[slot] = _yaw.get(i,0)
    if i in _events:
        event = dict(_events[i])
        event["id"] = _events[_copies[slot]]["id"]+"@"+str(slot)
        _done.discard((_room,event["id"]))
        _events[slot] = event
    if i in _motions:
        m = list(_motions[i])
        if m[0] not in ("guard","timeline"):
            m[3],m[4] = x+m[3]-m[1],z+m[4]-m[2]
        m[1],m[2] = x,z
        _motions[slot] = m
    _pose(slot,x,z)
    return slot


def _actor(action,i,arg):
    x,z = _objects[i][:2]
    _legs.pop(i,None)
    if action in ("guard","timeline"):
        if i not in _destroyed:
            _begin_motion(action,i,arg,x,z)
        return
    if action=="route":
        if i not in _destroyed:
            fields = arg.split(";")
            path = [tuple(map(float,s.split(","))) for s in fields[1:]]
            _motions[i] = [action,x,z,x,z,0,float(fields[0]),0,False,path]
            _changed.add(i)
        return
    args = [float(v) for v in arg.split(",")] if arg else []
    if action in ("spawn","duplicate"):
        a,b = args
        if action=="duplicate":
            a,b = a+x,b+z
        slot = _copy_actor(i,a,b)
        if slot<0:
            _notice("Instance limit reached")
        elif _sensors:
            _notify_prop("spawn",slot)
        return
    if i in _destroyed:
        return
    _changed.add(i)
    if action=="move":
        _pose(i,x+args[0],z+args[1])
        if _sensors:
            _notify_prop("moved",i)
    elif action=="rotate":
        _pose(i,x,z,radians(args[0]))
    elif action=="destroy":
        _clear_owned(_timers,i)
        _destroyed.add(i)
        if _sensors:
            _notify_prop("destroy",i)
        _hidden.add(i)
        _motions.pop(i,None)
    elif action=="idle":
        _motions.pop(i,None)
    else:
        _motions[i] = [action,x,z,x+args[0],z+args[1 if len(args)>1 else 0],args[0],args[-1],0,False]


def _advance_actors():
    global _actor_time
    now = ticks_ms()
    dt = max(0,min(250,ticks_diff(now,_actor_time)))/1000
    _actor_time = now
    _stream()
    finished = None
    for i,m in _motions.items():
        mode,hx,hz,ex,ez,radius,speed,phase,back = m[:9]
        x,z = _objects[i][:2]
        tx,tz = _x,_z
        d = sqrt((x-tx)**2+(z-tz)**2)
        if mode=="timeline":
            if _animate(i,m,dt):
                if finished is None:
                    finished = []
                finished.append(i)
                if _sensors:
                    _notify_prop("animated",i)
            continue
        if mode=="guard":
            tx,tz = _watch(i,m,x,z,d,now,dt)
        elif mode in ("route","navigate"):
            if mode=="route":
                tx,tz = m[9][phase]
                if (tx-x)**2+(tz-z)**2<.000001:
                    if _sensors:
                        _notify_prop("waypoint",i)
                    m[7] = (phase+1)%len(m[9])
                    tx,tz = m[9][m[7]]
                    _legs.pop(i,None)
            elif d<.45:
                continue
            leg = _legs.get(i)
            if not leg or ticks_diff(now,leg[2])>=500 or (leg[0]-x)**2+(leg[1]-z)**2<.000001:
                tx,tz = _next_leg((x,z),(tx,tz))
                _legs[i] = tx,tz,now
            else:
                tx,tz = leg[:2]
        elif mode=="patrol":
            tx,tz = (hx,hz) if back else (ex,ez)
            if (tx-x)**2+(tz-z)**2 <= (dt*speed)**2:
                m[8] = not back
                if _sensors:
                    _notify_prop("moved",i)
        elif mode=="wander":
            m[7] += dt*speed/radius
            tx,tz = hx+.7*radius*sin(m[7]),hz+.7*radius*sin(m[7]*1.73)
        elif mode=="flee":
            if d>=radius:
                continue
            tx,tz = (x+1,z) if d<.001 else (2*x-tx,2*z-tz)
        elif (mode=="chase" and d>radius) or d<=(1 if mode=="follow" else .3):
            continue
        length = sqrt((tx-x)**2+(tz-z)**2)
        if length>.0001:
            k = min(1,dt*speed/length)
            _pose(i,x+(tx-x)*k,z+(tz-z)*k)


    if finished:
        for i in finished:
            del _motions[i]


_poll_ground = None

def _intersects(i,j):
    global _poll_ground
    if _rt:
        x,z,a,b,h,layer,mask = _rt.bounds(i)
        if j>=0:
            u,v,c,d,y,other,bits = _rt.bounds(j)
            return bool(layer&bits and other&mask and x+a[0]<=u+d[0] and x+b[0]>=u+c[0] and
                        z+a[2]<=v+d[2] and z+b[2]>=v+c[2] and h+a[1]<=y+d[1] and h+b[1]>=y+c[1])
        if not (layer&255 and mask&1):
            return False
    else:
        x,z,a,b,h,_ = _objects[i]
    if j<0:
        if x+a[0]>_x+.25 or x+b[0]<_x-.25 or z+a[2]>_z+.25 or z+b[2]<_z-.25:
            return False
        if _poll_ground is None:
            _poll_ground = _rt.feet if _rt and _rt.gravity else _ground_at(_x,_z)
        return h+a[1]<=_poll_ground+1.4 and h+b[1]>=_poll_ground
    u,v,c,d,y,_ = _objects[j]
    return (x+a[0]<=u+d[0] and x+b[0]>=u+c[0] and z+a[2]<=v+d[2] and
            z+b[2]>=v+c[2] and h+a[1]<=y+d[1] and h+b[1]>=y+c[1])


# Only latches survive the poll. Bound scratch storage even for many copies.
def _overlap(i,j,hits):
    if hits is None:
        return _intersects(i,j)
    key = i*(len(_objects)+1)+j+1
    hit = hits.get(key)
    if hit is None:
        hit = _intersects(i,j)
        if len(hits)<512:
            hits[key] = hit
    return hit


def _collisions(vm):
    global _contacts, _pending_overflow, _poll_ground
    _poll_ground = None
    hits = {} if _sensors else None
    now = set()
    for name,left,right in _pairs:
        others = _instances(right) if right>=0 else None
        for i in _instances(left):
            if i in _hidden:
                continue
            if others is None:
                if _overlap(i,-1,hits):
                    key = (name,i,-1)
                    now.add(key)
                    if key not in _contacts:
                        _queue_prop(name,i)
                continue
            for j in others:
                if j in _hidden or not _overlap(i,j,hits):
                    continue
                key = (name,i,j)
                now.add(key)
                if key not in _contacts:
                    _queue_prop(name,i)
    _contacts = now
    if _sensors:
        _poll_props(hits)
    hits = None
    _poll_ground = None
    if _pending_overflow:
        _notice("Object event limit reached")
        _pending_overflow = False
    count = min(64,len(_pending_props))
    for _ in range(count):
        # A spawn can reuse a destroyed slot and retire its pending events.
        if not _pending_props:
            break
        name,i = _pending_props.pop(0)
        _rules(vm,name,_logic,0,_inventory,instance=i)
        if _ending or _dialogue or _restored or (_rt and _rt.panel):
            break
    return bool(count)


def _actor_snapshot():
    rows = []
    for i in sorted(_changed):
        x,z = _objects[i][:2]
        angle = _billboards[i][4] if i in _billboards else _yaw.get(i,0)
        rows.append([i,_copies.get(i,-1),x,z,angle,i in _destroyed,list(_motions.get(i,())),_objects[i][4],_scale.get(i,1)])
    return [rows,list(_contacts),[(key,list(l)) for key,l in _edges.items()],list(_pending_props)]


def _restore_actors(value):
    global _pending_overflow
    for row in value[0]:
        i,base,x,z,angle,dead,motion = row[:7]
        if base>=0:
            _copy_actor(base,x,z,i)
        current = _billboards[i][4] if i in _billboards else _yaw.get(i,0)
        _pose(i,x,z,angle-current,*row[7:],inherit=False)
        if dead:
            _actor("destroy",i,"")
        elif motion:
            _motions[i] = list(motion)
        if i in _events and _events[i]["remove"] and (_room,_events[i]["id"]) in _done:
            _hidden.add(i)
    _pending_props.clear()
    _pending_overflow = False
    _edges.clear()
    if len(value)>3:
        for key,latch in value[2]:
            _edges[tuple(key)] = list(latch)
        for event,i in value[3]:
            if not _queue_prop(event,i):
                break
    for key in value[1]:
        _contacts.add(tuple(key))
    _stream()


def _model_views(views,fx,fz):
    # Split the draw order at static BSP planes. A moving mesh stays in
    # one piece, assigned to the leaf containing its bounding-box centre.
    for i in _models:
        if i in _hidden or i in _invisible:
            continue
        x,z,low,high,h,_ = _objects[i]
        depth = (x-_x)*fx+(z-_z)*fz
        if depth+max(high[0]-low[0],high[2]-low[2])<0:
            continue
        views.append((depth,i,None))
    views.sort(key=lambda view: -view[0])


def _draw_model(i,eye,direction,source=None):
    x,z,_,_,h,data = _objects[i]
    mesh = _buffers[_models[i]][0]
    position = Vector(x,z,h)
    yaw = _yaw.get(i,0)
    # Scale the eye around the mesh pivot. Shared native buffers stay immutable.
    k = _scale.get(i,1)
    if k!=1:
        eye = Vector(x+(eye.x-x)/k,z+(eye.y-z)/k)
    height = h+(_eye_height-h)/k
    if mesh is None:
        # Paging evicts these shapes. Pinning their batches permanently
        # would fragment the heap and outlive their activation radius.
        for _,_,part in _stream_batches(source,data,False):
            part.set_depth_sort_enabled(True)
            part.set_position(position)
            part.set_rotation_y(yaw)
            _level.render_3d_sprite(part,eye,direction,height)
    else:
        mesh.set_position(position)
        mesh.set_rotation_y(yaw)
        _level.render_3d_sprite(mesh,eye,direction,height)


def _blit_mask(draw,info,x0,y0,x1,y1):
    left,top,w,h,side,frame = info[:6]
    # For enlarged sprites draw equal-color source runs once at display scale.
    # Pixel centers match the nearest-neighbor samples of the small-sprite path.
    if w >= side*2 and h >= side*2 and hasattr(draw,"fill_rectangle"):
        mask = side*side
        edges = [max(x0,min(x1,ceil(left+w*i/side-.5))) for i in range(side+1)]
        for row in range(side):
            start = max(y0,ceil(top+h*row/side-.5))
            end = min(y1,ceil(top+h*(row+1)/side-.5))
            if start>=end:
                continue
            x = 0
            while x<side:
                i = row*side+x
                if not frame[mask+i//8] & (128 >> (i%8)):
                    x += 1
                    continue
                color = frame[i]
                first = edges[x]
                x += 1
                while x<side:
                    i += 1
                    if frame[i]!=color or not frame[mask+i//8] & (128 >> (i%8)):
                        break
                    x += 1
                if edges[x]>first:
                    rgb = ((color>>5)*31//7<<11) | (((color>>2)&7)*9<<5) | ((color&3)*31//3)
                    draw.fill_rectangle(Vector(first,start),Vector(edges[x]-first,end-start),rgb)
        return
    # One byte per screen column, even close to a billboard on a fragmented heap.
    cols = bytearray(x1-x0)
    for x in range(x0,x1):
        cols[x-x0] = max(0,min(side-1,int((x+.5-left)*side/w)))
    mask = side*side
    y = y0
    while y<y1:
        row = max(0,min(side-1,int((y+.5-top)*side/h)))
        bottom = min(y1,max(y+1,ceil(top+(row+1)*h/side-.5)))
        run = bytearray()
        for x in range(x0,x1+1):
            if x<x1:
                i = row*side+cols[x-x0]
                if frame[mask+i//8] & (128 >> (i%8)):
                    run.append(frame[i])
                    continue
            if run:
                pos = Vector(x-len(run),y)
                size = Vector(len(run),1)
                for line in range(y,bottom):
                    pos.y = line
                    draw.image_bytearray(pos,size,run)
                run = bytearray()
        y = bottom


def _draw_budget(draw):
    free = mem_free()//1024
    fps,kb = _budget
    warn = free<kb or _frame_cost*fps>1000
    count = sum(1 for i in _active_indices() if _objects[i] is not None and i not in _destroyed)
    text = "%d/%d  %dms  %dKB free"%(count,len(_objects),_frame_cost,free)
    x,y,w,h = _safe
    draw.fill_rectangle(Vector(x,y+h-18),Vector(w,18),0x10e4)
    draw.text(Vector(x+2,y+h-16),_fit_text(draw,text,w-4),0xfac0 if warn and not _mono else 0xffff)


def _clear_segment(a,b,sight=False):
    x,z = a
    dx,dz = b[0]-x,b[1]-z
    for l,t,r,h in _obstacles:
        if sight and ((l<=x<=r and t<=z<=h) or (l<=b[0]<=r and t<=b[1]<=h)):
            continue
        lo,hi = 0,1
        if abs(dx)<1e-8:
            if x<l or x>r:
                continue
        else:
            u,v = (l-x)/dx,(r-x)/dx
            lo,hi = max(lo,min(u,v)),min(hi,max(u,v))
            if lo>hi:
                continue
        if abs(dz)<1e-8:
            if z<t or z>h:
                continue
        else:
            u,v = (t-z)/dz,(h-z)/dz
            lo,hi = max(lo,min(u,v)),min(hi,max(u,v))
        if lo<=hi:
            return False
    return True


def _next_leg(start,goal):
    if _clear_segment(start,goal):
        return goal
    x,z = start
    points = [start,goal]
    near = sorted(_obstacles,key=lambda b:(b[0]+b[2]-2*x)**2+(b[1]+b[3]-2*z)**2)
    for l,t,r,h in near[:10]:
        points.extend(((l-.04,t-.04),(r+.04,t-.04),(l-.04,h+.04),(r+.04,h+.04)))
    cost,first = [1e9]*len(points),[0]*len(points)
    cost[0] = 0
    while True:
        i,best = -1,1e9
        for j,c in enumerate(cost):
            if 0<=c<best:
                i,best = j,c
        if i<0:
            return start
        if i==1:
            return points[first[1]]
        cost[i] = -1
        x,z = points[i]
        for j,(u,v) in enumerate(points):
            if cost[j]<=best:
                continue
            alt = best+sqrt((x-u)**2+(z-v)**2)
            if alt<cost[j] and _clear_segment(points[i],points[j]):
                cost[j] = alt
                first[j] = first[i] if i else j
