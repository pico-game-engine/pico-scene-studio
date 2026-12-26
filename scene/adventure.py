# Loaded only for rooms with perception or keyframes.
def _keys(text):
    rows = []
    for row in text.split(";"):
        f = row.split(",")
        rows.append([int(f[0])]+[float(v) for v in f[1:6]]+[f[6]])
    return rows


def _lob(i,params,instance,args):
    if i in _destroyed:
        return
    f = params.split(",")
    x,z,y,arc,ms,b = [_expression(v,False,instance,args) for v in f[:6]]
    ms = max(100,min(ms,60000))
    arc = max(0,min(arc,5000))
    b = max(10,min(90,b)) if b>0 else 100
    keys = []
    for start,end,h in ((0,b,arc),(b,100,arc*.35)):
        if start==end:
            break
        for j in range(1 if start else 0,5):
            t = j/4
            p = (start+(end-start)*t)/100
            keys.append([int(ms*p+.5),max(-42000,min(x,42000))*p/100,max(-42000,min(z,42000))*p/100,
                         (max(-5000,min(y,5000))*p+4*t*(1-t)*h)/100,0,1,"-"])
    keys[-1][6] = "?"+"~".join(f[6:])
    _begin_motion("timeline",i,keys,*_objects[i][:2])


def _sample(keys, before, now):
    a = keys[0]
    for b in keys:
        if now < b[0]:
            t = (now-a[0])/(b[0]-a[0])
            return [a[j]+(b[j]-a[j])*t for j in range(1,6)]
        if before < b[0] and b[6]!="-":
            _cues.append(b[6])
        a = b
    return a[1:6]


def _watch(i,m,x,z,d,now,dt=0):
    _,hx,hz,fx,fz,radius,speed,limit,was,found,lost = m[:11]
    seen = (d<=radius and (_x-x)*fx+(_z-z)*fz>=d*limit-.0000001 and
            _clear_segment((x,z),(_x,_z)))
    if seen!=was:
        _cues.append(found if seen else lost)
        m[8] = seen
        _legs.pop(i,None)
    expires = False
    goal = hx,hz
    if seen:
        if len(m)>11:
            m[12],m[13],m[14] = m[11],_x,_z
        if d<=.45:
            return x,z
        goal = _x,_z
    elif len(m)>11 and m[12]>0:
        goal = m[13],m[14]
        m[12] = max(0,m[12]-dt)
        expires = not m[12]
    elif len(m)>11 and m[15]:
        goal = m[15][m[16]]
        if (x-goal[0])**2+(z-goal[1])**2<.000001:
            if _sensors:
                _notify_prop("waypoint",i)
            m[16] = (m[16]+1)%len(m[15])
            goal = m[15][m[16]]
            _legs.pop(i,None)
    if expires:
        _legs.pop(i,None)
    if goal==(x,z):
        return goal
    leg = _legs.get(i)
    if not leg or ticks_diff(now,leg[2])>=500 or (leg[0]-x)**2+(leg[1]-z)**2<.000001:
        a,b = _next_leg((x,z),goal)
        if not expires:
            _legs[i] = a,b,now
        return a,b
    return leg[:2]


def _begin_motion(action,i,arg,x,z):
    if action=="guard":
        steps = arg.split(";")
        fields = steps[0].split(",")
        radius,cone,facing,speed,found,lost = fields[:6]
        yaw = radians(float(facing))
        _motions[i] = [action,x,z,cos(yaw),sin(yaw),float(radius),float(speed),
                       cos(radians(float(cone))/2),False,found,lost]
        if len(fields)>6 or len(steps)>1:
            path = [tuple(map(float,s.split(","))) for s in steps[1:]]
            _motions[i].extend([float(fields[6]) if len(fields)>6 else 0,0,x,z,path,0])
    else:
        yaw = _billboards[i][4] if i in _billboards else _yaw.get(i,0)
        _motions[i] = [action,x,z,0,0,0,0,0,False,arg if isinstance(arg,list) else _keys(arg),_objects[i][4],yaw,_scale.get(i,1)]
    _changed.add(i)


def _animate(i,m,dt):
    t = min(m[9][-1][0],m[7]+round(dt*1000))
    dx,dz,dy,angle,scale = _sample(m[9],m[7],t)
    m[7] = t
    current = _billboards[i][4] if i in _billboards else _yaw.get(i,0)
    _pose(i,m[1]+dx,m[2]+dz,m[11]+radians(angle)-current,m[10]+dy,m[12]*scale)
    return t==m[9][-1][0]


def _start_cut(arg):
    if _rt.cut:
        return
    name,duration,paths,cues = arg[:4]
    camera = None
    props = []
    for i,keys in paths:
        if i<0:
            camera = _keys(keys)
        elif i not in _destroyed:
            _actor("timeline",i,keys)
            props.append((i,_motions.pop(i)))
    stage = [arg[4],None] if len(arg)>4 else None
    _rt.cut = [name,duration,props,cues,camera,ticks_ms(),-1,stage]


def _step_cut(vm,skip):
    global _actor_time
    name,duration,props,cues,camera,start,before,stage = _rt.cut
    now = ticks_ms()
    at = duration if skip else min(duration,max(0,ticks_diff(now,start)))
    _rt.cut[6] = at
    if _audio_clock:
        _advance_audio_clock(vm)
    for i,motion in props:
        _animate(i,motion,(at-motion[7])/1000)
    _cut_cues(vm,name,cues,before,at,skip)
    if at>=duration:
        _rt.cut = None
        _rt.last = _actor_time = now
        _complete_cut(vm,name,skip,ticks_diff(now,start))
