# The existing overlay is authored on a 320-unit canvas. Keep native glyph sizes.
class _OverlayCanvas:
    def __init__(self, draw):
        self.draw = draw
        self.x, self.y, self.w, self.h = _safe

    def point(self, p):
        return Vector(self.x+int(p.x)*self.w//320,self.y+int(p.y)*self.h//320)

    def fill_rectangle(self, pos, size, color):
        self.draw.fill_rectangle(self.point(pos),Vector(max(1,int(size.x)*self.w//320),max(1,int(size.y)*self.h//320)),color)

    def line(self, a, b, color):
        self.draw.line(self.point(a),self.point(b),0xffff if _mono else color)

    def len(self, text):
        return self.draw.len(text)*320//self.w

    def text(self, pos, text, color):
        pt = self.point(pos)
        x = max(self.x,min(int(pt.x),self.x+self.w-int(self.draw.len(text))))
        y = max(self.y,min(int(pt.y),self.y+self.h-(8 if self.h<100 else 14)))
        self.draw.text(Vector(x,y),_fit_text(self.draw,text,self.w),0xffff if _mono else color)


# Pulse Circuit. Only arena projects include this code.
class Arena:
    def __init__(self, row):
        rules, starts, self.cover, human, pulse = row
        self.names = rules.get("names",[])
        self.magazine = self.ammo = rules.get("magazine",0)
        self.damage = rules.get("damage",1)
        self.delay = rules.get("cooldown",240)
        self.reload = rules.get("reload",900)
        self.hp = rules["enemyHP"]
        self.maximum = self.shield = rules["shield"]
        self.interval = rules["interval"]
        self.human = _mesh(human)
        self.pulse = _mesh(pulse)
        self.human.set_depth_sort_enabled(True)
        self.pulse.set_depth_sort_enabled(True)
        # Spawn X/Z, size, elevation, HP, current Z, visibility.
        self.rivals = [r + [self.hp, r[1], False] for r in starts]
        self.time = self.cooldown = self.hurt = self.score = 0
        self.flash = 0
        self.started = False
        self.hit_rival = -1
        self.hit_ms = 0
        self.attacker = self.target = self.shooter = -1
        self.last = ticks_ms()

    def clear(self, x, z, tx, tz):
        dx, dz = tx-x, tz-z
        for left, top, right, bottom in self.cover:
            if max(x,tx)<left or min(x,tx)>right or max(z,tz)<top or min(z,tz)>bottom:
                continue
            if abs(dx)<1e-6 or abs(dz)<1e-6:
                return False
            a, b = (left-x)/dx, (right-x)/dx
            c, d = (top-z)/dz, (bottom-z)/dz
            if max(min(a,b), min(c,d)) <= min(max(a,b), max(c,d)):
                return False
        return True

    def occupied(self, x, z):
        for r in self.rivals:
            if r[4] and (r[0]-x)**2+(r[5]-z)**2 < (.32+.35*r[2])**2:
                return True
        return False

    def update(self, fire, vm):
        global _ending, _failed
        now = ticks_ms()
        dt = max(0, min(250, ticks_diff(now, self.last)))
        self.last = now
        self.started |= fire
        if self.started:
            self.time += dt
        self.cooldown = max(0, self.cooldown-dt)
        self.hurt = max(0, self.hurt-dt)
        self.flash = max(0,self.flash-dt)
        self.hit_ms = max(0, self.hit_ms-dt)
        fx, fz = cos(_heading), sin(_heading)
        self.target = -1
        best = 1e9
        for i, r in enumerate(self.rivals):
            x, home, size, height, hp, z, visible = r
            if not hp:
                continue
            p = home+.62*sin(self.time*.001*(1.1+.12*i))*(-1 if i%2 else 1)
            if (x-_x)**2+(p-_z)**2 >= (.32+.35*size)**2 and self.clear(x,home,x,p):
                r[5] = z = p
            r[6] = self.clear(_x,_z,x,z)
            dx, dz = x-_x, z-_z
            depth, side = dx*fx+dz*fz, dz*fx-dx*fz
            if r[6] and 0<depth<best and abs(side)<=.35*size+.032*depth:
                best = depth
                self.target = i
        if fire and not self.cooldown and self.magazine and not self.ammo:
            self.ammo = self.magazine
            self.cooldown = self.reload
            _trigger(vm,"reload")
        elif fire and not self.cooldown:
            if self.magazine:
                self.ammo -= 1
            self.flash = 140
            self.cooldown = self.delay
            self.hit_rival = self.target
            self.hit_ms = 550 if self.hit_rival>=0 else 0
            if self.hit_rival>=0:
                _play_chime(vm)
                r = self.rivals[self.target]
                r[4] = max(0,r[4]-self.damage)
                if not r[4]:
                    self.score += 1
                    self.target = -1
            _trigger(vm,"fire")
            if self.hit_rival>=0:
                name = self.names[self.hit_rival] if self.names else "Rival"+str(self.hit_rival+1)
                _trigger(vm,"hit")
                _trigger(vm,"rivalHit:"+name)
                if not r[4]:
                    _trigger(vm,"out")
                    _trigger(vm,"rivalOut:"+name)
            else:
                _trigger(vm,"miss")
        if not self.started or _ending:
            return
        i = self.attacker
        if i<0 or not self.rivals[i][4] or not self.rivals[i][6]:
            self.attacker = -1
            for j in range(len(self.rivals)):
                n = (i+j+1)%len(self.rivals)
                if self.rivals[n][4] and self.rivals[n][6]:
                    self.attacker = n
                    break
            self.due = self.time+self.interval
        elif self.time>=self.due:
            self.shooter = self.attacker
            self.shield -= 1
            _trigger(vm,"damage")
            self.hurt = 280
            self.attacker = -1
        if _ending:
            return
        if self.score==len(self.rivals):
            _ending = "Arena cleared!"
        elif self.shield<=0:
            _failed = True
            _ending = "Shield depleted"
        if _ending:
            _timers.clear()

    def draw(self, draw, eye, direction):
        draw = _OverlayCanvas(draw)
        def rect(x,y,w,h,color):
            if w>0 and h>0:
                draw.fill_rectangle(Vector(x,y),Vector(w,h),color)
        def model(mesh,x,z,y,yaw,scale):
            mesh.set_position(Vector(x,z,y))
            mesh.set_rotation_y(yaw)
            mesh.set_scale(scale)
            _level.render_3d_sprite(mesh,eye,direction,_eye_height)
        fx, fz = direction.x, direction.y
        actors = []
        for i, r in enumerate(self.rivals):
            x, _, size, y, hp, z, visible = r
            if not hp or not visible:
                continue
            dx, dz = x-_x, z-_z
            depth, side = dx*fx+dz*fz, dz*fx-dx*fz
            if depth>.1 and abs(side)<depth*.5+size*.6:
                actors.append((depth,i,side))
        actors.sort(reverse=True)
        for depth,i,side in actors:
            x, _, size, y, hp, z, visible = self.rivals[i]
            yaw = atan2(_z-z,_x-x)
            a, b = cos(yaw), sin(yaw)
            model(self.human,x,z,y,yaw-pi/2,size)
            model(self.pulse,x+(.32*a-.29*b)*size,z+(.32*b+.29*a)*size,y+1.08*size,yaw,.67*size)
            sx = int(160+320*side/depth)
            sy = max(36,int(160-320*(y+1.8*size-_eye_height)/depth)-13)
            if self.hurt and self.shooter==i:
                draw.line(Vector(int(sx-93*size/depth),int(160+320*(_eye_height-y-1.08*size)/depth)),Vector(160,238),0xfa8d)
            if 0<=sx<320:
                rect(sx-16,sy,32,7,0x1082)
                if self.hit_ms and self.hit_rival==i:
                    rect(sx-15,sy+1,30*(hp+1)//self.hp,5,0xffff)
                rect(sx-15,sy+1,30*hp//self.hp,5,0xfde9 if self.attacker==i else 0xfa8d)
        flash = .035 if self.flash else 0
        self.pulse.set_position(Vector(.86-flash,.203,-.277+flash))
        self.pulse.set_rotation_y(0)
        self.pulse.set_scale(1)
        _level.render_3d_sprite(self.pulse,Vector(0,0),Vector(1,0),0)
        if self.hurt:
            for n in (0,315):
                rect(n,0,5,320,0xfa8d)
                rect(0,n,320,5,0xfa8d)
        _label(draw,"SHIELD %d"%self.shield,6,6,92)
        _label(draw,"OUT %d/%d"%(self.score,len(self.rivals)),221,6,92)
        rect(108,6,104,16,0x1082)
        rect(159,7,2,14,0x47ff)
        for x,_,size,y,hp,z,visible in self.rivals:
            if hp:
                dx, dz = x-_x, z-_z
                sx = int(160+14*atan2(dz*fx-dx*fz,dx*fx+dz*fz))
                rect(sx-2,12,5,5,0xfa8d if visible else 0xfde9)
        if self.attacker>=0:
            rect(108,22,104*(self.interval-self.due+self.time)//self.interval,3,0xfde9)
        ink = 0x47ff if self.target>=0 else 0xffff
        for sign in (-1,1):
            rect(156+sign*10,158,9,5,0x1082)
            rect(158,156+sign*10,5,9,0x1082)
            rect(157+sign*10,159,7,3,ink)
            rect(159,157+sign*10,3,7,ink)
        rect(159,159,3,3,ink)
        if flash:
            draw.line(Vector(199,201),Vector(167,168),0xfde9 if self.hit_rival>=0 else 0x47ff)
            rect(191,193,16,16,0xfde9)
            rect(195,197,8,8,0xffff)
        if self.hit_ms:
            hp = self.rivals[self.hit_rival][4]
            ink = 0xfde9 if hp else 0xfa8d
            for dx in (-1,1):
                for dy in (-1,1):
                    for n in (8,11,14,17):
                        rect(157+dx*n,157+dy*n,7,7,0x1082)
                    for n in (8,11,14,17):
                        rect(158+dx*n,158+dy*n,5,5,ink)
            text = "HIT %d HP"%hp if hp else "RIVAL OUT"
            rect(115,192,90,16,0x1082)
            draw.text(Vector(160-int(draw.len(text))//2,193),text,ink)
            rect(115,208,90,2,ink)
        if self.magazine:
            _label(draw,"Ammo %d/%d"%(self.ammo,self.magazine) if self.ammo else "Fire to reload",168,289,148)
        if not self.started:
            _label(draw,"Center to fire",9,289,136)
