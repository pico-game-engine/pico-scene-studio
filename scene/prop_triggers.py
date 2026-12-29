# Optional 3D subscriptions. Decode operands once when entering the room.
def _subscribe(event):
    owner,kind,arg,cm,ms,wait,once,cone,yaw = event[6:].split("|")
    owner = int(owner)
    other = int(arg) if kind in ("collision","separate") else -1
    _instances(owner)
    if other>=0:
        _instances(other)
    spec = (event,owner,kind,arg,float(cm)/100,int(ms),int(wait),int(once),
            cos(radians(float(cone)/2)) if int(cone) else None,other,radians(float(yaw)))
    _sensors.setdefault(kind,[]).append(spec)


def _fire_prop(s,key,i):
    l = _edges.get(key)
    if l is None:
        l = _edges[key] = [False,False,0,0]
    if not l[3] and not (s[7] and l[1]):
        # A signal handler can emit its own signal more than once. Coalesce
        # repeats at saturation while retaining each distinct subscription.
        entry = (s[0],i)
        if l[1] and len(_pending_props)>=64 and entry in _pending_props:
            return
        l[1],l[3] = True,s[6]
        _pending_props.append(entry)


def _notify_prop(kind,i=None,arg=""):
    for s in _sensors.get(kind,()):
        if s[3]!=arg:
            continue
        if i is not None:
            if _copies.get(i,i)==s[1]:
                _fire_prop(s,(s[0],i,-1),i)
        else:
            for j in _instances(s[1]):
                if j not in _destroyed:
                    _fire_prop(s,(s[0],j,-1),j)


def _sense(s,i,j,dt):
    event,owner,k,arg,radius,ms,wait,once,limit,other,yaw = s
    key = event,i,j
    l = _edges.get(key)
    if not l:
        l = _edges[key] = [False,False,0,0]
    if once and l[1]:
        return
    if radius:
        x,z = _objects[i][0],_objects[i][1]
        dx,dz = x-_x,z-_z
        d2 = dx*dx+dz*dz
        if l[0]:
            radius += .05
        hit = d2<=radius*radius
        if hit and limit is not None:
            angle = _heading if k=="look" else (yaw+_yaw.get(i,0) if i not in _billboards else _billboards[i][4])+radians(180)
            hit = (dx*cos(angle)+dz*sin(angle)>=sqrt(d2)*limit-.0000001 and
                   _clear_segment((_x,_z),(x,z),True))
    else:
        hit = j not in _hidden and _intersects(i,j)
    fire = hit and not l[0]
    if k in ("leave","exit","lost","separate"):
        fire = not hit and l[0]
    if k in ("hold","release"):
        pressed = hit and _held
        if k=="release":
            fire = hit and l[0] and not pressed
        else:
            previous = l[2]
            l[2] = min(ms,previous+dt) if pressed else 0
            fire = previous<ms and l[2]>=ms
        hit = pressed
    elif ms:
        l[2] = l[2]+dt if hit else 0
        fire = hit and (not l[0] or l[2]>=ms)
        if fire:
            l[2] = 0
    l[0] = hit
    if fire:
        _fire_prop(s,key,i)


def _poll_props():
    global _sensor_time
    now = ticks_ms()
    dt = max(0,min(250,ticks_diff(now,_sensor_time)))
    _sensor_time = now
    for l in _edges.values():
        if l[3]:
            l[3] = max(0,l[3]-dt)
    for group in _sensors.values():
        for s in group:
            if not s[4] and s[9]<0 and s[2] not in ("contact","exit","stay"):
                continue
            for i in _instances(s[1]):
                if i in _hidden:
                    continue
                for j in _instances(s[9]):
                    _sense(s,i,j,dt)


_sensors = {}
