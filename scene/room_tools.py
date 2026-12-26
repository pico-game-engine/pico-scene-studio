# Optional 3D nodes. Appended only to exports that reference them.
class _RoomTools:
    def __init__(self):
        self.machines,self.boxes = {},{}
        self.avatar = self.ride = -1
        self.gravity = self.vx = self.vz = self.vy = self.feet = 0
        self.grounded = True
        self.speed,self.accel,self.drag = 3,15,15
        self.last = ticks_ms()
        self.camera,self.remaining,self.duration = ("eye",),0,0
        self.origin = (0,0,0,0)
        self.effect,self.panel = None,None
        self.age = 0
        self.keys,self.time = None,0
        self.cut = None

    def snapshot(self):
        return [list(self.boxes.items()),[[i]+m for i,m in self.machines.items()],
                self.avatar,self.ride,self.gravity,self.vx,self.vz,self.vy,self.feet,self.grounded,
                self.speed,self.accel,self.drag,self.camera,self.remaining,self.duration,self.origin,
                self.effect,self.age,self.keys,self.time]

    def restore(self,data):
        (boxes,machines,self.avatar,self.ride,self.gravity,self.vx,self.vz,self.vy,self.feet,self.grounded,
         self.speed,self.accel,self.drag,self.camera,self.remaining,self.duration,self.origin,
         self.effect,self.age) = data[:19]
        if len(data)>19:
            self.keys,self.time = data[19:]
        self.boxes = dict(boxes)
        self.machines = {row[0]:row[1:] for row in machines}
        self.last = ticks_ms()

    def copy(self,i,j):
        self.machines.pop(j,None)
        self.boxes.pop(j,None)
        if i in self.boxes:
            self.boxes[j] = self.boxes[i]
        if i in self.machines:
            self.attach("machine",j,self.machines[i][0])
        prefix = "@%d."%j
        for k in list(_counters):
            if k.startswith(prefix):
                del _counters[k]

    def attach(self,op,i,param):
        if op=="box":
            f = param.split(",")
            self.boxes[i] = (int(f[0]),int(f[1]),float(f[2])/2,float(f[3]),float(f[4])/2,float(f[5]),f[6])
        elif op=="machine":
            self.machines[i] = [param,param.split(";")[0],0]
            if _sensors:
                _notify_prop("stateIn",i,self.machines[i][1])
        elif op=="avatar":
            self.avatar = i
            _solid[i] = False
        elif op=="notify":
            return self.transition(i,param)
        elif op=="invoke":
            return param

    def transition(self,i,event):
        machine = self.machines.get(i)
        if machine:
            for row in machine[0].split(";")[1:]:
                old,when,new,fn,pose = row.split(",")
                if old==machine[1] and when==event:
                    machine[1],machine[2] = new,int(pose)
                    if _sensors and old!=new:
                        _notify_prop("stateOut",i,old)
                        _notify_prop("stateIn",i,new)
                    return None if fn=="-" else fn

    def command(self,op,arg):
        if op=="body":
            self.gravity,self.speed,self.accel,self.drag = map(float,arg.split(","))
        elif op=="leap" and self.gravity and self.grounded:
            self.vy,self.grounded,self.ride = float(arg),False,-1
        elif op=="rig":
            self.origin = self.view()
            self.keys = None
            self.camera = arg.split(",")
            self.remaining = self.duration = int(self.camera[-1])
        elif op=="particles":
            self.effect = None if arg.startswith("off,") else arg.split(",")
            self.age = 0
        elif op=="panel":
            self.panel = arg.split("|")
            self.selected,self.opened,self.button = 0,ticks_ms(),-1

    def start_camera(self,arg):
        self.keys,self.time = _keys(arg),0
        self.remaining = 0

    def view(self):
        if self.cut and self.cut[4]:
            x,z,y,yaw,_ = _sample(self.cut[4],0,max(0,self.cut[6]))
            return x,z,y,radians(yaw)
        if self.keys:
            x,z,y,yaw,_ = _sample(self.keys,self.time,self.time)
            return x,z,y,radians(yaw)
        x,z,h,yaw = _x,_z,_eye_height,_heading
        f = self.camera
        if f[0]=="follow":
            x -= cos(yaw)*float(f[1])
            z -= sin(yaw)*float(f[1])
            h += float(f[2])
        elif f[0]=="fixed":
            x,z,h,yaw = float(f[1]),float(f[2]),float(f[3]),radians(float(f[4]))
        if self.remaining:
            a,b,c,d = self.origin
            t = 1-self.remaining/self.duration
            t = t*t*(3-2*t)
            return a+t*(x-a),b+t*(z-b),c+t*(h-c),d+t*((yaw-d+pi)%(2*pi)-pi)
        return x,z,h,yaw

    def bounds(self,i):
        if i<0:
            return _x,_z,(-.25,0,-.25),(.25,1.4,.25),self.feet if self.gravity else _ground_at(_x,_z),1,255
        x,z,a,b,h,_ = _objects[i]
        box = self.boxes.get(i)
        if not box:
            return x,z,a,b,h,2,255
        layer,mask,w,height,d,y,kind = box
        return x,z,(-w,0,-d),(w,height,d),h+y,layer,mask

    def tick(self,button):
        global _x,_z,_eye_height
        now = ticks_ms()
        ms = max(0,min(200,ticks_diff(now,self.last)))
        self.last = now
        dt = ms*.001
        dirty = bool(self.effect or self.remaining)
        if self.keys and self.time<self.keys[-1][0]:
            _sample(self.keys,self.time,self.time+ms)
            self.time += ms
            dirty = True
        self.remaining = max(0,self.remaining-ms)
        if self.effect:
            self.age += ms
            limit = int(self.effect[2])
            if limit and self.age>=limit:
                self.effect = None
            if not limit:
                self.age %= 20000
        if self.gravity:
            speed = self.speed if button==BUTTON_UP else -self.speed if button==BUTTON_DOWN else 0
            dx,dz = speed*cos(_heading)-self.vx,speed*sin(_heading)-self.vz
            k = min(1,dt*(self.accel if speed else self.drag)/max(.0001,sqrt(dx*dx+dz*dz)))
            self.vx += dx*k
            self.vz += dz*k
            steps = max(1,ceil(dt*self.speed/.15))
            for _ in range(steps):
                x,z = _x+self.vx*dt/steps,_z+self.vz*dt/steps
                if x!=_x and not _blocked(x,_z):
                    _x = x
                if z!=_z and not _blocked(_x,z):
                    _z = z
            old = self.feet
            self.vy -= self.gravity*dt
            self.feet += self.vy*dt
            ground = _ground_at(_x,_z)
            self.ride = -1
            for i,box in self.boxes.items():
                if i in _hidden or box[6]=="sensor" or not box[1]&1 or not _solid.get(i,True):
                    continue
                x,z,_,_,h,_ = _objects[i]
                if abs(x-_x)>box[2]+.2 or abs(z-_z)>box[4]+.2:
                    continue
                bottom = h+box[5]
                if box[6]=="solid" and old+1.4<=bottom<=self.feet+1.4:
                    self.feet,self.vy = bottom-1.4,0
                top = bottom+box[3]
                if top>ground and old>=top-.001 and self.feet<=top:
                    self.ride,ground = i,top
            self.grounded = self.feet<=ground and self.vy<=0
            if self.grounded:
                self.feet,self.vy = ground,0
            _eye_height = _eye_offset+self.feet
            dirty = dirty or abs(self.vx)+abs(self.vz)+abs(self.vy)>.0001 or self.feet!=old
        self.sync_avatar()
        return dirty

    def sync_avatar(self):
        i = self.avatar
        if i>=0 and i not in _destroyed:
            current = _billboards[i][4] if i in _billboards else _yaw.get(i,0)
            _pose(i,_x,_z,_heading-current)
            h = _eye_height-_eye_offset
            x,z,a,b,_,data = _objects[i]
            _objects[i] = x,z,a,b,h,data
            if i in _billboards:
                _billboards[i][3] = h

    def choose(self,vm,key,confirm):
        global _down
        if key==self.button:
            return
        self.button = key
        bag = self.panel[0]=="inventory"
        count = max(1,len(_inventory) if bag else len(self.panel)-5)
        step = 2 if bag and key in (BUTTON_UP,BUTTON_DOWN) else 1
        if key in (BUTTON_UP,BUTTON_LEFT):
            self.selected = (self.selected-step)%count
        elif key in (BUTTON_DOWN,BUTTON_RIGHT):
            self.selected = (self.selected+step)%count
        elif confirm:
            name = "-" if bag else self.panel[self.selected+5].split("=")[1]
            self.panel = None
            self.last = ticks_ms()
            elapsed = ticks_diff(self.last,self.opened)
            for k,(deadline,repeat) in _timers.items():
                _timers[k] = (ticks_add(deadline,elapsed),repeat)
            _resume(elapsed)
            _down = None
            if name!="-":
                _trigger(vm,"signal:"+name)

    def paint(self,draw):
        left,top,width,height = _safe
        if self.effect:
            kind,n,_,ox,oy = self.effect
            age = self.age
            for i in range(int(n)):
                t = (age+i*193)%1000
                x,y = (i*83+age//24)%320,(i*137+age//3)%320
                size,h,color = 1,6,0x8e5f
                if kind=="snow":
                    x,y = (i*83+int(9*sin(i+age*.003)))%320,(i*137+age//18)%320
                    size,h,color = 3,3,0xffff
                elif kind in ("dust","sparks"):
                    spark = kind=="sparks"
                    x = int(ox)+int(((i*73)%151-75)*t/1000)
                    y = int(oy)-(270 if spark else 75)*t//1000+(3*t*t//10000 if spark else 0)
                    size = h = 2 if spark else 3
                    color = 0xfe28 if spark else 0xb555
                if 0<=x<320 and 0<=y<320:
                    px,py = x*width//320,y*height//320
                    draw.fill_rectangle(Vector(left+px,top+py),Vector(min(size,width-px),min(h,height-py)),0xffff if _mono else color)
        if not self.panel:
            return
        f = self.panel
        bag = f[0]=="inventory"
        x,y = int(f[2]),int(f[3])
        labels = sorted(_inventory) if bag else f[5:]
        if width<264 or height<218:
            draw.fill_rectangle(Vector(left,top),Vector(width,height),0x1126)
            row = min(32,height//6)
            draw.text(Vector(left+4,top),_fit_text(draw,f[1],width-8),0xffff)
            base = self.selected//4*4
            for i in range(base,min(base+4,len(labels))):
                py = top+row*(1+i-base)
                on = i==self.selected
                if on:
                    draw.fill_rectangle(Vector(left,py),Vector(width,row),0xffff)
                text = labels[i]+" x"+str(_quantity(_inventory,labels[i])) if bag else labels[i].split("=")[0]
                draw.text(Vector(left+3,py),_fit_text(draw,text,width-6),0 if on else 0xffff)
            draw.text(Vector(left+3,top+row*5),"Center to close" if bag else "Arrows + Center",0xffff)
            return
        x,y = left+x*(width-264)//56,top+y*(height-218)//102
        draw.fill_rectangle(Vector(x,y),Vector(264,218),0x1126)
        draw.fill_rectangle(Vector(x,y),Vector(264,3),0x5dd5)
        draw.text(Vector(x+14,y+18),f[1],0xff34)
        for i,c in enumerate(f[4]):
            if c in "123":
                draw.fill_rectangle(Vector(x+212+i%8*5,y+9+i//8*5),Vector(5,5),(0,0xff99,0xeda9,0x5dd5)[int(c)])
        cols = 2 if bag else 1
        base = self.selected//(4*cols)*(4*cols)
        for i in range(base,min(len(labels),base+4*cols)):
            px,py = x+10+i%cols*122,y+56+(i-base)//cols*34
            on = i==self.selected
            draw.fill_rectangle(Vector(px,py),Vector(244//cols-4,29),0x5ed5 if on else 0x220a)
            text = labels[i][:10]+" x"+str(_quantity(_inventory,labels[i])) if bag else labels[i].split("=")[0]
            draw.text(Vector(px+6,py+7),text,0x10e4 if on else 0xffff)
        draw.text(Vector(x+13,y+193),("Empty " if not labels else "")+"Center to close" if bag else "Arrows + Center",0xffff)


_rt = _RoomTools()
