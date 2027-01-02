# Picoware tile collection game.
import json
from gc import mem_free
from binascii import a2b_base64
from time import ticks_ms, ticks_diff, ticks_add
from picoware.system.vector import Vector
from picoware.system.buttons import BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT, BUTTON_CENTER, BUTTON_BACK

_DIRECTIONS = {BUTTON_UP: (0, -1), BUTTON_DOWN: (0, 1),
               BUTTON_LEFT: (-1, 0), BUTTON_RIGHT: (1, 0)}
_PALETTE = (0, 0xff99, 0xeda9, 0x5dd5, 0x28e7, 0xfa89, 0xa244, 0xa77f)


def _start_cut(arg):
    global _tile_cut
    if not _tile_cut:
        _tile_cut = [arg,ticks_ms(),-1,_motion["focus"]]


def _tile_pose(keys,at):
    t,x,y = keys[0]
    for end,u,v in keys:
        if at<end:
            part = (at-t)/(end-t)
            return x+(u-x)*part,y+(v-y)*part
        t,x,y = end,u,v
    return x,y


def _step_cut(vm,skip):
    global _player,_tile_cut,_last_motion
    (name,duration,paths,cues),start,before,focus = _tile_cut
    now = _last_motion = ticks_ms()
    at = duration if skip else min(duration,max(0,ticks_diff(now,start)))
    _tile_cut[2] = at
    if _audio_clock:
        _advance_audio_clock(vm)
    for kind,keys in paths:
        x,y = _tile_pose(keys,at)
        if kind=="player":
            _player = int(x+.5),int(y+.5)
        else:
            _motion["focus"] = (x,y)
    _cut_cues(vm,name,cues,before,at,skip)
    if at>=duration:
        _motion["focus"] = focus
        _motion["ground"] = _blocked_cell(_player[0],_player[1]+1)
        _tile_cut = None
        _complete_cut(vm,name,skip,ticks_diff(now,start))


def _validate_map():
    rows = GAME.get("rows")
    if not isinstance(rows,list) or not 3 <= len(rows) <= 64 or not isinstance(rows[0],str):
        raise ValueError("Invalid tile map")
    width = len(rows[0])
    if not 3 <= width <= 192:
        raise ValueError("Invalid tile width")
    packed = GAME.get("tileBytes",False)
    slots = len(GAME.get("art",()))-6
    if len(GAME.get("frames",())) != 4 or (not 9<=slots<=255 if packed else "art" in GAME and slots!=8):
        raise ValueError("Invalid tile frame count")
    for key, marks in (("rows",".#*P"),("layer0",".12345678"),("layer1",".12345678"),("layer2",".#")):
        if key not in GAME:
            continue
        layer = GAME[key]
        if not isinstance(layer,list) or len(layer) != len(rows):
            raise ValueError("Invalid tile layer " + key)
        if key in ("layer0","layer1") and "art" not in GAME:
            raise ValueError("Missing tile art")
        if packed and key in ("layer0","layer1"):
            for y,row in enumerate(layer):
                # A restart may revisit the same already decoded map.
                if isinstance(row,str):
                    if len(row)!=4*((width+2)//3):
                        raise ValueError("Invalid byte row")
                    row = a2b_base64(row)
                if not isinstance(row,bytes) or len(row)!=width or max(row)>slots:
                    raise ValueError("Invalid tile ID")
                layer[y] = row
            continue
        for row in layer:
            if not isinstance(row,str) or len(row) != width or row.strip(marks):
                raise ValueError("Invalid tile data in " + key)
    if sum(row.count("P") for row in rows) != 1:
        raise ValueError("Expected one Player start")
    if "layer2" in GAME and not GAME.get("beatmap"):
        for y,row in enumerate(rows):
            if "P" in row and GAME["layer2"][y][row.index("P")] == "#":
                raise ValueError("Collision at Player start")


# Per-actor visual offsets in cells and remaining milliseconds. Neither
# collision nor checkpoint storage depends on the display refresh rate.
_glides = {}


def _restart():
    _glides.clear()
    global _tile_view, _tile_cut, _camera
    _camera = None
    _tile_view = None
    _tile_cut = None
    global _player, _gems, _total, _score, _items, _message, _ending, _failed
    global _actors, _pending_tile
    _pending_tile = []
    _actors = [[a["x"],a["y"],1,0]+([0,False] if a.get("route") else []) for a in GAME.get("actors",())]
    _failed = False
    _reset_logic()
    _index_rules(GAME.get("rules",()))
    _items, _message, _ending = set(), "", ""
    _inherit(_items)
    _gems = set()
    for y, row in enumerate(GAME["rows"]):
        for x, tile in enumerate(row):
            if tile == "P":
                _player = (x, y)
            elif tile == "*":
                _gems.add((x, y))
    global _motion,_last_motion
    _last_motion = ticks_ms()
    _motion = dict(physics=False,v0=0,v1=0,r0=0,r1=0,a0=0,a1=0,gravity=0,friction=0,
                   ground=_blocked_cell(_player[0],_player[1]+1),zoom=100,focus=None,pan=0,shake=0,stride=0,poseTime=0)
    _total = len(_gems)
    _score = 0
    if GAME.get("beatmap"):
        _beat_reset()


def _retry_at(post):
    global _player
    if post and not _blocked_cell(*post) and _supported(*post):
        _player = post
        _motion["post"] = post
        _motion["ground"] = True


def _game_id():
    return [SAVE_ID, GAME.get("levelId",""), GAME["rows"]]


def _capture():
    result = [_player, list(_gems), _score, dict(_motion)]
    result[3].pop("posts",None)
    result[3].pop("post",None)
    result[3].pop("pulse",None)
    result[3].pop("pulseMs",None)
    if "guns" in _motion:
        result[3]["emitters"] = [g[0] for g in _motion["guns"].values() if g[4]]
    for key in ("shots","guns","pop","popMs","shotGrace","finale","finished"):
        result[3].pop(key,None)
    if _actors:
        result.append([list(a) for a in _actors])
    return result


def _restore(data, vm):
    global _tile_view, _tile_cut, _camera
    if len(data) not in (4,5):
        raise ValueError()
    global _player, _gems, _score
    global _motion,_last_motion
    global _actors
    player, gems, score, motion = data[:4]
    actors = GAME.get("actors",())
    saved = data[4] if len(data)==5 else ()
    if len(saved)!=len(actors):
        raise ValueError()
    fresh = []
    for i,entry in enumerate(saved):
        route = actors[i].get("route")
        if len(entry)!=(6 if route else 4):
            raise ValueError()
        if route and (type(entry[4])!=int or not 0<=entry[4]<len(route) or type(entry[5])!=bool):
            raise ValueError()
        ax,ay,direction,phase = entry[:4]
        if (any(type(n)!=int for n in entry[:4]) or direction not in (-1,1) or not 0<=phase<actors[i]["pace"]):
            raise ValueError()
        if ax==ay==-1 and actors[i]["damage"] and actors[i]["behavior"]!="still":
            fresh.append(list(entry))
            continue
        if (_blocked_cell(ax,ay) or (actors[i]["behavior"]=="ground" and not _supported(ax,ay))
                or any(a[0]==ax and a[1]==ay for a in fresh)):
            raise ValueError()
        fresh.append(list(entry))
    x, y = player
    rows = GAME["rows"]
    left = {tuple(p) for p in gems}
    if (type(x)!=int or type(y)!=int or type(score)!=int or score<0 or _blocked_cell(x,y)
            or len(left)!=len(gems) or len(left)+score!=_total):
        raise ValueError()
    for a,b in left:
        if (type(a)!=int or type(b)!=int or not 0<=b<len(rows)
                or not 0<=a<len(rows[b]) or rows[b][a]!="*"):
            raise ValueError()
    from math import isfinite
    if (not isinstance(motion,dict) or not 50<=motion["zoom"]<=300
            or type(motion.get("backgroundSpeed",100))!=int or not 0<=motion.get("backgroundSpeed",100)<=100
            or type(motion.get("rain",0))!=int or not 0<=motion.get("rain",0)<=48
            or type(motion.get("travelPercent",100))!=int or not 1<=motion.get("travelPercent",100)<=100
            or type(motion.get("stomp",0))!=int or not 0<=motion.get("stomp",0)<=30
            or type(motion["physics"])!=bool or type(motion["ground"])!=bool
            or any(not isfinite(motion[k]) for k in ("v0","v1","r0","r1","a0","a1","gravity","friction"))
            or any(type(motion[k])!=int for k in ("zoom","pan","shake","stride","poseTime"))
            or (motion["shake"] and type(motion["power"])!=int)
            or (motion["poseTime"] and type(motion["pose"])!=str)
            or (motion["pan"] and not 0<motion["pan"]<=motion["duration"])):
        raise ValueError()
    if "flight" in motion:
        f=motion["flight"]
        if (len(f)!=11 or not all(isfinite(v) for v in f)
                or not all(type(f[i])==int for i in (0,1,2,3,6,7,8,9,10))
                or min(f[0],f[1])<0 or min(f[2],f[3])<1
                or f[0]+f[2]>len(rows[0]) or f[1]+f[3]>len(rows)
                or not 1<=f[8]<=60000 or not 0<=f[9]<=f[8] or not 0<=f[10]<960):
            raise ValueError()
    for key in ("focus","from","target") if motion["pan"] else ("focus",):
        point = motion[key]
        if point is None and key=="focus" and not motion["pan"]:
            continue
        if len(point)!=2 or not all(isfinite(n) for n in point):
            raise ValueError()
    _camera = _tile_view = _tile_cut = None
    _pending_tile.clear()
    _glides.clear()
    _actors = fresh
    old = _motion
    _motion = dict(motion)
    for name in ("posts","post"):
        if name in old:
            _motion[name] = old[name]
        else:
            _motion.pop(name,None)
    for key in ("shots","guns","pop","popMs","shotGrace","finale","finished"):
        _motion.pop(key,None)
    for spec in _motion.pop("emitters",()):
        if any(row[j]=="projectile" and row[j+1]==spec for row in GAME.get("rules",()) for j in range(3,len(row)-1,2)):
            _arm(_motion,spec)
    _motion.pop("pulse",None)
    _motion.pop("pulseMs",None)
    if "flight" in _motion:
        _motion["flight"] = tuple(_motion["flight"])
    _last_motion = ticks_ms()
    _player, _gems, _score = (x,y), left, score


def _resume(elapsed):
    pass


def _check_zones(vm):
    _pending_tile.append("zones")
    _resume_tile(vm)


def _trigger(vm, event):
    global _mode
    if event=="start":
        _apply_idle(vm)
    if GAME.get("rules"):
        _rules(vm,event,GAME["rules"],_score,_items)
        if _ending:
            _mode = "won"
        elif event=="start":
            _check_zones(vm)
    if event=="start" and _beat:
        # Tone lookup can take tens of milliseconds on SD.
        clock = _audio_clock.get("music")
        _beat["start"] = clock[0] if clock else ticks_ms()


def _spans(frame):
    # Draw runs of identical pixels with one LCD call per run.
    if len(frame) != 64 or frame.strip("01234567"):
        raise ValueError("Invalid tile pixels")
    spans = []
    for y in range(8):
        x = 0
        while x < 8:
            color = int(frame[y * 8 + x])
            end = x + 1
            while end < 8 and frame[y * 8 + end] == frame[y * 8 + x]:
                end += 1
            if color:
                # One MicroPython small integer per run. The three nibbles
                # above RGB565 store start column, row and exclusive end.
                ink = 0xffff if _mono else _PALETTE[color]
                spans.append((x<<24) | (y<<20) | (end<<16) | ink)
            x = end
    return spans


_recent_frames = []


def _read_frame(source, offset):
    source.seek(offset)
    line = source.read(72)
    if len(line)!=72 or line[-1]!=10 or not line.startswith(b"#@tile "):
        raise ValueError("Missing tile frame")
    return _spans(line[7:71].decode())


def _tile_collect():
    from gc import collect
    collect()


def _sprite_spans(sprite, files):
    if not _sd_stream:
        return _sprites[sprite]
    # A tuple for each entry visited can trigger a collection mid-flight.
    i = 0
    for entry in _recent_frames:
        if entry[0]==sprite:
            if i:
                _recent_frames.insert(0,_recent_frames.pop(i))
            return entry[1]
        i += 1
    # Frame temporaries can push free heap below the cutoff. Reclaim them
    # before discarding a warm bank and rereading it on every scroll.
    # When a scene has more than a full art bank, reserve the remaining
    # heap for compact spans ahead of the optional RGB565 blit buffers.
    crowded = len(_sprites)>18
    reserve = 32768 if crowded else 65536
    limit = 32 if crowded else 16
    if crowded and _backdrops and any(b.get("strips") or b.get("native") for b in _backdrops.values()):
        reserve,limit = 18432,36
    if len(_recent_frames)>=4 and mem_free()<=reserve:
        _tile_collect()
        free = mem_free()
        if free<=reserve:
            # At moderate pressure replace one frame instead of throwing
            # away a whole visible set. Keep the emergency four-frame cap.
            limit = len(_recent_frames) if crowded and free>=16384 else 4
    while len(_recent_frames)>=limit:
        _recent_frames.pop()
    if not files:
        files.append(open(_DATA_FILE,"rb"))
    spans = _read_frame(files[0],_sprites[sprite])
    _recent_frames.insert(0,(sprite,spans))
    return spans


_edges = ()


def _pixel_edges(cell):
    global _edges
    if not _edges or _edges[8]!=cell:
        _edges = tuple(i*cell//8 for i in range(9))
    return _edges


def _draw_sprite(draw, files, x, y, cell, sprite, clip=None):
    if clip:
        left,top,right,bottom = clip
        if x+cell<=left or y+cell<=top or x>=right or y>=bottom:
            return
        if x>=left and y>=top and x+cell<=right and y+cell<=bottom:
            clip = None
        else:
            l,t,r,b = left-x,top-y,right-x,bottom-y
    rect = getattr(draw, "_fill_rectangle", None)
    spans = sprite if type(sprite)==list else _sprite_spans(sprite, files)
    if rect and not clip:
        edges = _pixel_edges(cell)
        for run in spans:
            b = (run>>20)&15
            u,v = edges[run>>24],edges[b]
            rect(x+u,y+v,edges[(run>>16)&15]-u,edges[b+1]-v,run&65535)
        return
    for run in spans:
        left = run>>24
        top = (run>>20)&15
        end = (run>>16)&15
        color = run&65535
        px, py = left * cell // 8, top * cell // 8
        ex,ey = end*cell//8,(top+1)*cell//8
        if clip:
            if px>=r or py>=b or ex<=l or ey<=t:
                continue
            if px<l: px=l
            if py<t: py=t
            if ex>r: ex=r
            if ey>b: ey=b
        w,h = ex-px,ey-py
        if rect:
            rect(x+px, y+py, w, h, color)
        else:
            draw.fill_rectangle(Vector(x+px,y+py), Vector(w,h), color)


def _center(draw, text, y, color):
    left,top,w,h = _safe
    text = _fit_text(draw,text,w-4)
    draw.text(Vector(left+(w-int(draw.len(text)))//2, y), text, 0xffff if _mono else color)


def _goal_text():
    if GAME.get("goal") == "rules":
        return GAME.get("objective") or ("" if GAME.get("plain") else "Reach the goal")
    return "Collect every gem"


def _score_text(playing):
    health = playing and _actors
    if GAME.get("goal") == "rules":
        if not _total:
            return "HP %d" % _hp if health else _goal_text()
        return "Score %d" % _score + ("  HP %d" % _hp if health else "")
    if health:
        return "%d/%d  HP %d" % (_score,_total,_hp)
    return "Score %d / %d" % (_score,_total)


def _warm_platform(files):
    # The first swap has completed. Reuse its SD handle so pressing Jump
    # can use cached sounds and poses without reopening the file.
    _tile_collect()
    source = files[0]
    # Match the crowded sprite bank's lower reserve. Keep the 4 KiB
    # margin above its eviction threshold and cap reads per level.
    crowded = len(_sprites)>18
    strips = any(b.get("strips") or b.get("native") for b in _backdrops.values())
    floor = 22528 if strips else 36864 if crowded else 73728
    remaining = 8 if crowded else 4
    for rule in GAME.get("rules",()):
        for i in range(3,len(rule),2):
            if rule[i] not in ("sound","soundIdle") or type(rule[i+1])!=int:
                continue
            if mem_free()<floor:
                return
            source.seek(rule[i+1])
            data = source.read(128)
            end = data.find(b"\n")
            if end>7 and data.startswith(b"#@clip "):
                rule[i+1] = json.loads(data[7:end])[0]
            remaining -= 1
            if not remaining:
                break
        if not remaining:
            break
    if strips:
        # Animation frames, pickups, platforms and guards share a small
        # working set, separate from the distant scenery. Read in SD order.
        wanted = set(range(10))
        for row in GAME.get("layer1",()):
            if len(wanted)>36:
                break
            for i in row:
                if i:
                    wanted.add(9+i)
        for actor in range(len(_actors)):
            wanted.add(len(_sprites)-len(_actors)+actor)
        for shot in _motion.get("guns",{}).values():
            if shot[6]:
                wanted.add(9+shot[6])
        if len(wanted)<=36:
            _tile_collect()
            for i in sorted(wanted):
                if mem_free()<floor:
                    _tile_collect()
                    if mem_free()<floor:
                        break
                if _sprites[i]>=0:
                    _sprite_spans(i,files)
            return
    for name in ("run","interact","walk","idle"):
        if name in _motion:
            for digit in _motion[name].split(",")[0]:
                if mem_free()<floor+2048 or len(_recent_frames)>=(32 if crowded else 16):
                    return
                i = int(digit)-1
                if i<2 or GAME.get("art"):
                    _sprite_spans(i if i<2 else i+2,files)


def _draw(vm):
    # Open on the first miss only. Layered maps can need many different
    # tiles on the first frame, and opening each one on SD is expensive.
    files = []
    try:
        if GAME.get("beatmap") and _mode!="title":
            return _beat_draw(vm,files)
        cold = _sd_stream and not _recent_frames
        _paint_tiles(vm, files)
        if cold and files and _mode=="walking" and _motion["physics"] and _pico_tones:
            _warm_platform(files)
        # Both two-frame loops are packed together. While the SD file is
        # open, warm only the alternate frames of visible default sprites.
        if files and _tile_view and len(_recent_frames)<=2 and mem_free()>65536:
            for sprite, spans in tuple(_recent_frames):
                if 2<=sprite<4 or (sprite<2 and _motion["state"] not in _motion):
                    _sprite_spans(sprite^1,files)
    finally:
        if files:
            files[0].close()


_tile_view = None


def _cell(draw,files,x,y,sx,sy,ox,oy,cell,bg,fg,pose):
    rows = GAME["rows"]
    plain = GAME.get("plain")
    tile = rows[y][x]
    px, py = ox+(x-sx)*cell, oy+(y-sy)*cell
    color = 0 if plain or _levels else (0x2348 if (x+y)%2 else 0x29e8)
    draw.fill_rectangle(Vector(px,py), Vector(cell,cell), color)
    if bg and bg[y][x] not in (0,"."):
        _draw_sprite(draw,files,px,py,cell,9+int(bg[y][x]))
    if tile == "#":
        draw.fill_rectangle(Vector(px+1,py+1),Vector(cell-2,cell-2),0xffff if _mono else 0xad55 if _levels else 0x432d)
        draw.fill_rectangle(Vector(px+1,py+1),Vector(cell-2,max(1,cell//8)),0xffff if _levels else 0x74b3)
    elif (x,y) in _gems:
        _draw_sprite(draw,files,px,py,cell,2+_frame)
    if (x,y)==_player:
        _draw_sprite(draw,files,px,py,cell,pose)
    if fg and fg[y][x] not in (0,"."):
        _draw_sprite(draw,files,px,py,cell,9+int(fg[y][x]))


# Camera coordinates are in tiles, independent of collision and save state.
_camera = None
_backdrops = {}


def _follow_axis(old, pos, size, count, low, high, dt):
    limit = count-size
    if not limit:
        return 0
    if old is None:
        return min(limit,max(0,pos-size//2))
    # Keep a band of free travel. Ease toward its nearest edge and catch
    # up immediately if a fast move would take the player off screen.
    target = max(pos-(size-1)*high,min(pos-(size-1)*low,old))
    value = old+(target-old)*dt/(90+dt)
    return max(0,min(limit,max(pos-size+1,min(pos,value))))


def _scroll(m,rows,w,h,cell):
    global _camera
    now = ticks_ms()
    x,y = _player
    # The physics integrator changes cells at half a tile. Its remainder
    # keeps the sprite continuous over that change, except against a wall.
    rx,ry = m["r0"],m["r1"]
    if rx and _blocked_cell(x+(1 if rx>0 else -1),y):
        rx = 0
    if ry and _blocked_cell(x,y+(1 if ry>0 else -1)):
        ry = 0
    px,py = x+rx,y+ry
    if _mode=="won" and _camera:
        # The last playable frame owns the camera throughout the death arc.
        cx,cy = _camera[0],_camera[1]
    elif m["focus"] is None:
        dt = max(0,min(200,ticks_diff(now,_camera[2]))) if _camera else 0
        cx = _follow_axis(_camera[0] if _camera else None,px,w,len(rows[0]),.27,.53,dt)
        cy = _follow_axis(_camera[1] if _camera else None,py,h,len(rows),.20,.83,dt)
        _camera = cx,cy,now
    else:
        _camera = None
        cx,cy = m["focus"]
        cx,cy = cx-w//2,cy-h//2
    if m["shake"]:
        shift = m["power"] if m["shake"]//40%2 else -m["power"]
        cx,cy = cx+shift,cy-shift
    return (int(max(0,min(len(rows[0])-w,cx))*cell+.5),
            int(max(0,min(len(rows)-h,cy))*cell+.5),
            int(px*cell+.5),int(py*cell+.5))


def _clip_rect(draw,clip,x,y,w,h,color):
    l,t,r,b = clip
    right,bottom = min(x+w,r),min(y+h,b)
    x,y = max(x,l),max(y,t)
    if x<right and y<bottom:
        if hasattr(draw,"_fill_rectangle"):
            draw._fill_rectangle(x,y,right-x,bottom-y,color)
        else:
            draw.fill_rectangle(Vector(x,y),Vector(right-x,bottom-y),color)


def _backdrop(bank,sprite,files,cell,reserve=65536):
    if sprite not in bank:
        spans = _sprite_spans(sprite,files)
        # Eight full-width rows of one color, ignoring just the row bits.
        if len(spans)==8 and all((run&0xf0fffff)==(8<<16 | (spans[0]&65535)) for run in spans):
            bank[sprite] = spans[0]&65535
            return bank[sprite]
        if mem_free()<=reserve+cell*cell*2:
            _tile_collect()
            if mem_free()<=reserve+cell*cell*2:
                bank[sprite] = None
                return None
        # Native PicoCalc blits take packed little-endian RGB565.
        try:
            data = bytearray(cell*cell*2)
            for span in spans:
                a,b,c,color = span>>24,(span>>20)&15,(span>>16)&15,span&65535
                u = a*cell//8
                run = bytes((color&255,color>>8))*(c*cell//8-u)
                for v in range(b*cell//8,(b+1)*cell//8):
                    at = (u+v*cell)*2
                    data[at:at+len(run)] = run
            bank[sprite] = data
        except MemoryError:
            bank[sprite] = None
    return bank.get(sprite)


def _edge_tile(blit,bank,data,clip,x,y,cell):
    # The LCD accepts a packed rectangle, with no source stride or clipping.
    # Crop in native code into one reusable tile, never a screen-sized buffer.
    scratch = bank.get("edge")
    if scratch is False:
        return False
    try:
        if scratch is None:
            if mem_free()<24576+cell*cell*2:
                _tile_collect()
                if mem_free()<24576+cell*cell*2:
                    return False
            import framebuf
            scratch = bank["edge"] = (bytearray(cell*cell*2),framebuf.FrameBuffer,framebuf.RGB565)
        buf,frame,fmt = scratch
        left,top = max(x,clip[0]),max(y,clip[1])
        w,h = min(x+cell,clip[2])-left,min(y+cell,clip[3])-top
        if w>0 and h>0:
            frame(buf,w,h,fmt).blit(frame(data,cell,cell,fmt),x-left,y-top)
            blit(left,top,w,h,buf)
        return True
    except (MemoryError,ImportError,AttributeError):
        bank["edge"] = False
        return False


def _flight_offset(f):
    # Source rectangle, start and target displacements, duration, elapsed, phase.
    t=f[9]/f[8]
    t=t*t*(3-2*t)
    return f[4]+(f[6]-f[4])*t, f[5]+(f[7]-f[5])*t


def _flight_cells(f):
    dx,dy=_flight_offset(f)
    return f[:4]+(int(dx+(.5 if dx>=0 else -.5)),int(dy+(.5 if dy>=0 else -.5)))


def _carried(f,x,y,i):
    return (f and f[0]<=x<f[0]+f[2] and f[1]<=y<f[1]+f[3]
            and GAME["actors"][i]["behavior"]=="still")


def _paint_flight(draw,files,cell,left,top,clip,fg,f):
    dx,dy=_flight_offset(f)
    dy-=(1-abs(f[10]-480)/480)*.18
    left+=round(dx*cell)
    top+=round(dy*cell)
    for x,y,sprite,owner,opaque in GAME.get("pieces",()):
        if owner>=0 and _carried(f,_actors[owner][0],_actors[owner][1],owner):
            _draw_sprite(draw,files,left+x*cell,top+y*cell,cell,sprite,clip)
    for i,a in enumerate(_actors):
        x,y=a[0],a[1]
        if GAME["actors"][i]["pixels"]!=-1 and _carried(f,x,y,i):
            _draw_sprite(draw,files,left+x*cell,top+y*cell,cell,len(_sprites)-len(_actors)+i,clip)
    if not fg:
        return
    # Foreground pixels along the upper edge flex away from the centre.
    centre=f[0]+f[2]*.5
    beat=(1-abs(f[10]%320-160)/80)*.19
    y=f[1]
    rect = getattr(draw,"_fill_rectangle",None)
    edges = _pixel_edges(cell)
    for x in range(f[0],f[0]+f[2]):
        mark=fg[y][x]
        if mark in (0,"."):
            continue
        tx,ty=left+x*cell,top+y*cell
        # Wing deflection depends only on the horizontal span midpoint.
        # Avoid repeated float maths on identical runs in adjacent rows.
        last = -1
        for run in _sprite_spans(9+int(mark),files):
            a,b,c,color = run>>24,(run>>20)&15,(run>>16)&15,run&65535
            if last!=a+c:
                last=a+c
                shift=round(abs(x+last/16-centre)*cell*beat)
            u,v=edges[a],edges[b]
            px,py=tx+u,ty+v+shift
            w,h=edges[c]-u,edges[b+1]-v
            if rect and px>=clip[0] and py>=clip[1] and px+w<=clip[2] and py+h<=clip[3]:
                rect(px,py,w,h,color)
            else:
                _clip_rect(draw,clip,px,py,w,h,color)


def _fixed_background(bank,bg,rows,cell,ox,oy):
    # Reuse the native tile buffers already loaded for this view. A list
    # of positions is much smaller than a second full-screen framebuffer.
    if len(rows)*len(rows[0])>192 or any("#" in row or "*" in row for row in rows):
        return None
    if mem_free()<36864:
        return None
    commands = []
    try:
        for y,row in enumerate(bg):
            x = 0
            while x<len(row):
                mark = row[x]
                end = x+1
                if mark not in (0,"."):
                    data = bank.get(9+int(mark))
                    if data is None:
                        return None
                    if type(data)==int:
                        while end<len(row) and row[end]==mark:
                            end += 1
                    commands.append((ox+x*cell,oy+y*cell,(end-x)*cell,data))
                x = end
    except MemoryError:
        return None
    return commands


_PULSE_DURATION = 780


def _paint_pulse(draw,clip,x,y,cell,remaining):
    # Match TileBoard::drawPulse. Draw straight into the clipped map buffer.
    x,y = x+cell//2,y+cell//2
    u = max(1,cell//8)
    edge = max(1,u//3)
    for i in range(3):
        age = _PULSE_DURATION-remaining-i*150
        if age<0 or age>=480:
            continue
        r,h = cell*3//4+age*cell//320,u+age*cell//1600
        for side in (-1,1):
            for pad in (edge,0):
                ink = _PALETTE[4 if pad else 2 if i==1 else 1]
                a,b,w = x+side*r-u//2-pad,y-pad,u+2*pad
                _clip_rect(draw,clip,a,b-h,w,2*(h+pad),ink)
                a -= side*u
                _clip_rect(draw,clip,a,b-h-u,w,w,ink)
                _clip_rect(draw,clip,a,b+h,w,w,ink)
                a -= side*u
                _clip_rect(draw,clip,a,b-h-2*u,w,w,ink)
                _clip_rect(draw,clip,a,b+h+u,w,w,ink)


def _burst(draw,clip,x,y,u,age,duration,size):
    r = u+size*age//duration
    w = max(1,2*u*(duration-age)//duration)
    for i in range(9):
        if i!=4:
            _clip_rect(draw,clip,x+(i%3-1)*r-w//2,y+(i//3-1)*r+r*age//(2*duration)-w//2,
                       w,w,_PALETTE[1 if i%2 else 2])


def _paint_combat(draw,files,clip,left,top,cell,px,py,age):
    m = _motion
    u = max(1,cell//8)
    left += cell//2
    top += cell//2
    if age<800:
        if _failed:
            if age<380:
                _burst(draw,clip,left+px,top+py,u,age,380,cell)
        else:
            f = m["flight"]
            dx,dy = _flight_offset(f)
            x = left+round((f[0]+dx+(f[2]-1)*.5)*cell)
            y = top+round((f[1]+dy+(f[3]-1)*.5)*cell)
            _burst(draw,clip,x,y,u,age,800,cell*2)
            if age>=240:
                _burst(draw,clip,x-cell//2,y-cell//2,u,age-240,560,cell)
        return
    if m.get("popMs"):
        x,y,n = m["pop"]
        x,y = left+round(x*cell),top+round(y*cell)
        if m["popMs"]>260 and GAME["actors"][n]["pixels"]!=-1:
            for run in _sprite_spans(len(_sprites)-len(_actors)+n,files):
                a,b,c,color = run>>24,(run>>20)&15,(run>>16)&15,run&65535
                sx,sy = a*cell//8,b*cell//16
                _clip_rect(draw,clip,x-cell//2+sx,y+sy,c*cell//8-sx,(b+1)*cell//16-sy,color)
        _burst(draw,clip,x,y,u,380-m["popMs"],380,cell)
    if "shots" not in m:
        return
    for i in m["guns"]:
        g = m["guns"][i]
        if g[8] or g[9]:
            x,y = _muzzle(i)
            x,y = left+round(x*cell),top+round(y*cell)
            ink = _PALETTE[1 if g[8]//85%2 else 2]
            for side in (-1,1):
                a = x+side*5*u-u
                _clip_rect(draw,clip,a-1,y-u-1,2*u+2,2*u+2,_PALETTE[4])
                _clip_rect(draw,clip,a,y-u,2*u,2*u,ink)
            _clip_rect(draw,clip,x-u,y-8*u,2*u,3*u,ink)
    for s in m["shots"]:
        if s[4]:
            x,y = left+round(s[0]*cell),top+round(s[1]*cell)
            if s[6]:
                _draw_sprite(draw,files,x-cell//4,y-cell//4,cell//2,9+s[6],clip)
            else:
                _clip_rect(draw,clip,x-2*u,y-2*u,4*u,4*u,_PALETTE[4])
                _clip_rect(draw,clip,x-2*u,y-u,4*u,2*u,_PALETTE[2])
                _clip_rect(draw,clip,x-u,y-2*u,2*u,4*u,_PALETTE[2])
                _clip_rect(draw,clip,x-u,y-u,2*u,2*u,_PALETTE[1])


def _make_column(bank,files,rows,bg,x,cell,reserve):
    # Shared RGB565 buffers stay in the tile bank. Only small paint commands
    # move through the window. Combine consecutive rows of flat color.
    commands = []
    y = 0
    while y<len(bg):
        mark = bg[y][x]
        end = y+1
        if mark not in (0,"."):
            sprite = 9+int(mark)
            data = bank[sprite] if sprite in bank else _backdrop(bank,sprite,files,cell,reserve)
            if data is None:
                # Keep compact palette spans in the visible column. A dense
                # panorama can exceed the recent-frame cache on every draw.
                data = _sprite_spans(sprite,files)
            elif type(data)==int:
                while end<len(bg) and bg[end][x]==mark and (not rows or rows[end-1][x]!="*"):
                    end += 1
                data |= ((end-y)*cell)<<16
            commands.append((y*cell,data))
        if rows and rows[end-1][x]=="*":
            commands.append(((end-1)*cell,None))
        y = end
    return (x,commands)


def _native_planes(files,bg,fg):
    # Remap only the art used by this scene. Try a single bank first, then
    # split along row boundaries if the PicoCalc heap is fragmented.
    from engine import draw_tile_plane
    _tile_collect()
    cols = len(bg[0])
    if any(0 in row for row in bg):
        # Empty scenery cells need the strip renderer's black fill.
        return False

    def plane(rows,start,end,slots):
        data = bytearray((end-start)*cols)
        pos = 0
        for y in range(start,end):
            for mark in rows[y]:
                data[pos] = slots[mark]
                pos += 1
        return data

    def block(start,end,marks):
        pixels = bytearray(len(marks)*64)
        slots = bytearray(256)
        for i,mark in enumerate(marks):
            slots[mark] = i+1
        back = plane(bg,start,end,slots)
        front = plane(fg,start,end,slots) if fg else None
        return (start,pixels,back,front),slots

    pages = []
    tables = []
    pending = [(0,len(bg),None)]
    while pending:
        start,end,marks = pending.pop()
        if marks is None:
            ids = set()
            for y in range(start,end):
                ids.update(bg[y])
                if fg:
                    ids.update(fg[y])
            ids.discard(0)
            marks = bytes(ids)
            del ids
        try:
            page,slots = block(start,end,marks)
        except MemoryError:
            if end-start>1:
                mid = (start+end)//2
                pending.append((mid,end,None))
                pending.append((start,mid,None))
            elif len(marks)>1:
                # A single crowded row can exceed the largest free block.
                # Draw disjoint IDs in separate passes. Zero skips the rest.
                half = len(marks)//2
                pending.append((start,end,marks[half:]))
                pending.append((start,end,marks[:half]))
            else:
                return False
            _tile_collect()
            continue
        pages.append(page)
        tables.append(slots)
    _tile_collect()
    if mem_free()<18432:
        return False
    # A tile shared by several bands still requires just one SD read.
    palette = bytes(((c>>8)&224)|((c>>6)&28)|((c>>3)&3) for c in _PALETTE)
    if not files:
        files.append(open(_DATA_FILE,"rb"))
    source = files[0]
    offset = -1
    tile = bytearray(64)
    for mark in range(1,256):
        if not any(table[mark] for table in tables):
            continue
        at = _sprites[9+mark]
        if at!=offset:
            source.seek(at)
        record = source.read(72)
        if len(record)!=72 or record[-1]!=10 or not record.startswith(b"#@tile ") or record[7:71].strip(b"01234567"):
            raise ValueError("Invalid tile pixels")
        for i in range(64):
            tile[i] = palette[record[7+i]-48]
        for i,table in enumerate(tables):
            if table[mark]:
                pos = (table[mark]-1)*64
                pages[i][1][pos:pos+64] = tile
        offset = at+72
    return draw_tile_plane,cols,pages


def _scaled_columns(draw,blit,bank,files,bg,cell,clip,left):
    # Native scaling allocates a contiguous RGB565 output scanline per
    # call. Limit its width even on a fragmented heap after a scene change.
    ox,oy,right,bottom = clip
    columns = (right-ox)//cell
    group = min(columns,4)
    while columns%group:
        group -= 1
    width = group*8
    cache = bank.get("strips")
    if cache is False:
        return False
    if cache and len(cache[1])!=width*16:
        # Different zooms can share a cell size on a short display.
        del bank["strips"]
        cache = None
    if cache is None:
        if (not _sd_stream or _levels or not isinstance(bg[0],bytes) or
                not hasattr(draw,"set_scaling") or getattr(draw,"scale_set",False)):
            bank["strips"] = False
            return False
        try:
            import framebuf
            frame = framebuf.FrameBuffer
            _tile_collect()
            ids = set()
            for row in bg:
                ids.update(row)
            # Use ASCII palette indices directly. The shared palette maps
            # '0' to black, with the other seven colors in game order.
            if mem_free()<26000+len(ids)*144:
                bank["strips"] = False
                return False
            palette = frame(bytearray(112),56,1,framebuf.RGB565)
            for i,c in enumerate(_PALETTE):
                palette.pixel(48+i,0,c)
            data = bytearray(width*16)
            strip = frame(data,width,8,framebuf.RGB565)
            tiles = [None]*(max(ids)+1)
            if not files:
                files.append(open(_DATA_FILE,"rb"))
            source = files[0]
            offset = -1
            for mark in sorted(ids):
                if not mark:
                    continue
                at = _sprites[9+mark]
                if at!=offset:
                    source.seek(at)
                record = source.read(72)
                if len(record)!=72 or record[-1]!=10 or not record.startswith(b"#@tile ") or record[7:71].strip(b"01234567"):
                    raise ValueError("Invalid tile pixels")
                tiles[mark] = frame(bytearray(record[7:71]),8,8,framebuf.GS8)
                offset = at+72
            cache = bank["strips"] = (strip,data,palette,tiles,0 in ids)
        except (MemoryError,ImportError,AttributeError):
            bank["strips"] = False
            return False
    strip,data,palette,tiles,empty = cache
    # The distant plane advances in source pixels. Gameplay, foreground
    # and collision stay on the original smooth camera.
    scroll = ((ox-left)*8+cell//2)//cell
    inset = scroll%8
    start = scroll//8
    count = group+bool(inset)
    scale = cell/8
    draw.set_scaling(scale,scale,False)
    try:
        y = oy
        paint = strip.blit
        for row in bg:
            tx = ox
            for first in range(start,start+columns,group):
                if empty:
                    strip.fill(0)
                x = -inset
                for column in range(first,first+count):
                    mark = row[column]
                    if mark:
                        paint(tiles[mark],x,0,-1,palette)
                    x += 8
                blit(tx,y,width,8,data)
                tx += cell*group
            y += cell
    except MemoryError:
        # Repaint the entire background using the unscaled column path.
        bank["strips"] = False
        return False
    finally:
        draw.set_scaling(1,1,False)
    return True


def _paint_columns(draw,blit,bank,files,rows,bg,cell,clip,left,sx,ex,reserve):
    if not rows and _scaled_columns(draw,blit,bank,files,bg,cell,clip,left):
        return True
    # For single-height maps keep a ring covering the viewport plus a
    # column on each side. Tags also handle reversals and camera jumps.
    ox,oy,right,bottom = clip
    count = (right-ox)//cell+3
    key = "window" if rows else "scenery"
    ring = bank.get(key)
    if ring is False:
        return False
    if ring is None or len(ring)!=count:
        # Scene loading leaves the previous record and decode temporaries
        # awaiting collection. Measure once before disabling the whole ring.
        if mem_free()<reserve+16384:
            _tile_collect()
        if (rows and any("#" in row for row in rows)) or mem_free()<16384:
            bank[key] = False
            return False
        ring = bank[key] = [None]*count
    rect = draw._fill_rectangle
    for x in range(max(0,sx-1),min(len(bg[0]),ex+1)):
        i = x%count
        entry = ring[i]
        if not entry or entry[0]!=x:
            try:
                entry = _make_column(bank,files,rows,bg,x,cell,reserve)
            except MemoryError:
                entry = None
            if entry is None:
                bank[key] = False
                return False
            ring[i] = entry
        if x<sx or x>=ex:
            continue
        tx = left+x*cell
        edge = tx<ox or tx+cell>right
        if edge:
            start = max(ox,tx)
            width = min(tx+cell,right)-start
        else:
            start,width = tx,cell
        for offset,data in entry[1]:
            ty = oy+offset
            if data is None:
                if (x,offset//cell) in _gems:
                    _draw_sprite(draw,files,tx,ty,cell,2+_frame,clip)
            elif type(data)==int:
                rect(start,ty,width,data>>16,data&65535)
            elif type(data)==list:
                _draw_sprite(draw,files,tx,ty,cell,data,clip)
            elif not edge:
                blit(tx,ty,cell,cell,data)
            elif not _edge_tile(blit,bank,data,clip,tx,ty,cell):
                _draw_sprite(draw,files,tx,ty,cell,9+int(bg[offset//cell][x]),clip)
    return True


def _paint_posts(draw,clip,left,top,cell):
    u = max(1,cell//8)
    for col,row in _motion["posts"]:
        x = left+col*cell
        if x+cell<=clip[0] or x>=clip[2]:
            continue
        y = top+(row+1)*cell-12*u
        lit = "post" in _motion and _motion["post"][0]>=col
        dark = 0x1084
        _clip_rect(draw,clip,x+u,y,2*u,12*u,dark)
        _clip_rect(draw,clip,x,y+11*u,4*u,u,dark)
        _clip_rect(draw,clip,x+u,y+u,7*u,6*u,dark)
        _clip_rect(draw,clip,x+u,y,u,u,0xffff)
        if lit:
            _clip_rect(draw,clip,x+2*u,y+2*u,5*u,4*u,0x374f)
            for i,j in ((2,3),(3,4),(4,5),(5,4),(6,3)):
                _clip_rect(draw,clip,x+i*u,y+j*u,u,u,0xffff)
        else:
            for i in range(3):
                for j in range(2):
                    if (i+j)%2==0:
                        _clip_rect(draw,clip,x+(2+2*i)*u,y+(2+2*j)*u,2*u,2*u,0xffff)
            _clip_rect(draw,clip,x+u,y+7*u,2*u,u,0xff51)


def _paint_platform(draw,files,rows,bg,fg,pose,cell,ox,oy,w,h,view,age=800):
    cx,cy,px,py = view
    clip = ox,oy,ox+w*cell,oy+h*cell
    sx,sy = cx//cell,cy//cell
    ex,ey = sx+w+bool(cx%cell),sy+h+bool(cy%cell)
    left,top = ox-cx,oy-cy
    # On plain maps a transparent pixel over an empty cell is black.
    plain = GAME.get("plain") or _levels
    blit = getattr(draw,"_bytearray",None) if plain and _pico_tones and cell<=32 else None
    if _backdrops and cell not in _backdrops:
        _backdrops.clear()
    bank = _backdrops.setdefault(cell,{}) if blit else None
    reserve = 40960 if len(_sprites)>18 else 65536
    if w<len(rows[0]) and len(_sprites)>18:
        # Leave 4 KiB above the compact sprite bank's eviction threshold.
        reserve = 36864
    # Background can move independently. Keep solids, gems and enemies in
    # world coordinates even when the column cache is unavailable.
    rain = _motion.get("rain",0)
    speed = _motion.get("backgroundSpeed",100)
    # A configured plane also benefits from native scaling in a stationary
    # arena, including when a rule switches off rain and camera lag.
    scenery = "backgroundSpeed" in _motion or rain
    if scenery:
        world = left,sx,ex
        dx = cx*speed//100
        left,sx = ox-dx,dx//cell
        ex = sx+w+bool(dx%cell)
    fixed = blit and bg and w==len(rows[0]) and h==len(rows) and not scenery
    commands = bank.get("fixed") if fixed else None
    native = False
    if (blit and scenery and bg and _sd_stream and not _levels and 8<=cell<=32 and
            h==len(rows) and GAME.get("tileBytes") and not getattr(draw,"scale_set",False)):
        native = bank.get("native")
        if native is None:
            try:
                native = _native_planes(files,bg,fg)
            except (ImportError,MemoryError):
                native = False
            bank["native"] = native
    if native:
        render,cols,pages = native
        for y,pixels,back,front in pages:
            render(back,pixels,cols,cell,ox,oy+y*cell,w,ox-left,False)
    elif (blit and bg and (scenery or w<len(rows[0])) and h==len(rows) and hasattr(draw,"_fill_rectangle")
            and _paint_columns(draw,blit,bank,files,None if scenery else rows,bg,cell,clip,left,sx,ex,reserve)):
        pass
    elif commands is not None:
        rect = draw._fill_rectangle
        for tx,ty,width,data in commands:
            if type(data)==int:
                rect(tx,ty,width,cell,data)
            else:
                blit(tx,ty,cell,cell,data)
    else:
        for y in range(sy,ey):
            ty = top+y*cell
            row = rows[y]
            art = bg[y] if bg else None
            painted = sx
            for x in range(sx,ex):
                tx = left+x*cell
                if not plain:
                    _clip_rect(draw,clip,tx,ty,cell,cell,0x2348 if (x+y)%2 else 0x29e8)
                if art and x>=painted and art[x] not in (0,"."):
                    sprite = 9+int(art[x])
                    data = None
                    if blit:
                        data = bank[sprite] if sprite in bank else _backdrop(bank,sprite,files,cell,reserve)
                    if type(data)==int:
                        # A strip of solid sky needs only one clipped fill.
                        # Keep processing every cell for walls and pickups.
                        painted = x+1
                        while painted<ex and art[painted]==art[x]:
                            painted += 1
                        _clip_rect(draw,clip,tx,ty,cell*(painted-x),cell,data)
                    elif data and ox<=tx<=clip[2]-cell and oy<=ty<=clip[3]-cell:
                        blit(tx,ty,cell,cell,data)
                    elif not data or not _edge_tile(blit,bank,data,clip,tx,ty,cell):
                        _draw_sprite(draw,files,tx,ty,cell,sprite,clip)
                if scenery:
                    continue
                if row[x]=="#":
                    _clip_rect(draw,clip,tx+1,ty+1,cell-2,cell-2,0xffff if _mono else 0xad55 if _levels else 0x432d)
                    _clip_rect(draw,clip,tx+1,ty+1,cell-2,max(1,cell//8),0xffff if _levels else 0x74b3)
                elif row[x]=="*" and (x,y) in _gems:
                    _draw_sprite(draw,files,tx,ty,cell,2+_frame,clip)
        if fixed and "fixed" not in bank and hasattr(draw,"_fill_rectangle"):
            bank["fixed"] = _fixed_background(bank,bg,rows,cell,ox,oy)
    if scenery:
        left,sx,ex = world
        phase = ticks_ms()%720*h*cell//720
        for i in range(rain):
            tx = ox+(i*83+i*i*7)%(w*cell)
            ty = oy+(i*47+phase)%(h*cell)
            _clip_rect(draw,clip,tx,ty,1,max(2,cell//4),0xffff if _mono else 0x4455)
        for y in range(sy,ey):
            row = rows[y]
            if "#" not in row and "*" not in row:
                continue
            ty = top+y*cell
            for x in range(sx,ex):
                if row[x]=="#":
                    tx = left+x*cell
                    _clip_rect(draw,clip,tx+1,ty+1,cell-2,cell-2,0xffff if _mono else 0xad55 if _levels else 0x432d)
                    _clip_rect(draw,clip,tx+1,ty+1,cell-2,max(1,cell//8),0xffff if _levels else 0x74b3)
                elif row[x]=="*" and (x,y) in _gems:
                    _draw_sprite(draw,files,left+x*cell,ty,cell,2+_frame,clip)
    flight=_motion.get("flight")
    if flight and (age>=800 or _failed or (age<360 and age//70%2==0)):
        _paint_flight(draw,files,cell,left,top,clip,fg,flight)
    if "posts" in _motion:
        _paint_posts(draw,clip,left,top,cell)
    if age>=800 and _motion.get("pulseMs"):
        _paint_pulse(draw,clip,left+px,top+py,cell,_motion["pulseMs"])
    drop = 0
    if age<800 and _failed:
        t = age/800
        drop = int((3*t if _player[1]==len(rows)-1 else 12*t*t-8*t)*cell)
        pose = 0
    _draw_sprite(draw,files,left+px,top+py+drop,cell,pose,clip)
    if fg and native and not flight:
        for y,pixels,back,front in pages:
            render(front,pixels,cols,cell,ox,oy+y*cell,w,ox-left,True)
    elif fg:
        # A transparent foreground tile can also appear on Background.
        # Keep its opacity test separate from the backdrop blit cache.
        packed = scenery and bank and (native or bank.get("strips")) and h==len(rows)
        if packed:
            front = bank.setdefault("front",{})
        for y in range(sy,ey):
            row = fg[y]
            if packed and not any(row[sx:ex]):
                continue
            ty = top+y*cell
            for x in range(sx,ex):
                if flight and y==flight[1] and flight[0]<=x<flight[0]+flight[2]:
                    continue
                if row[x] not in (0,"."):
                    tx = left+x*cell
                    sprite = 9+int(row[x])
                    if packed and ox<=tx<=clip[2]-cell:
                        # Only opaque tiles may cover the player with a blit.
                        if sprite not in front:
                            spans = _sprite_spans(sprite,files)
                            if sum(((run>>16)&15)-(run>>24) for run in spans)==64:
                                _backdrop(front,sprite,files,cell,22528)
                            else:
                                front[sprite] = None
                        data = front[sprite]
                        if type(data)==int:
                            draw._fill_rectangle(tx,ty,cell,cell,data)
                            continue
                        if data:
                            blit(tx,ty,cell,cell,data)
                            continue
                    _draw_sprite(draw,files,tx,ty,cell,sprite,clip)
    pieces=GAME.get("pieces",())
    # Render the fixed commands first, followed by ordinary live actors.
    for i in range(-len(pieces),len(_actors)):
        if i<0:
            x,y,sprite,owner,opaque=pieces[i]
            if flight and owner>=0 and _carried(flight,_actors[owner][0],_actors[owner][1],owner):
                continue
        else:
            a = _actors[i]
            x,y = a[0],a[1]
            spec=GAME["actors"][i]
            if x<0 or spec["pixels"]==-1 or (flight and _carried(flight,x,y,i)):
                continue
            sprite = len(_sprites)-len(_actors)+i
            opaque = not pieces and spec["behavior"]=="still"
        if i>=0 and i in _glides:
            glide = _glides[i]
            # Continuous patrols can trail their destination by one cell.
            if len(glide)>3 and (x<sx-1 or x>ex or y<sy-1 or y>ey):
                continue
            if len(glide)>3 or (x,y)!=_player:
                tx,ty = left+x*cell+round(glide[0]*cell),top+y*cell+round(glide[1]*cell)
                if tx<clip[2] and ty<clip[3] and tx+cell>ox and ty+cell>oy:
                    _draw_sprite(draw,files,tx,ty,cell,sprite,clip)
                    if len(glide)>3 and glide[3]:
                        u=max(1,cell//8)
                        _clip_rect(draw,clip,tx+u,ty-2*u,2*u,u,_PALETTE[7])
                        _clip_rect(draw,clip,tx+5*u,ty-2*u,2*u,u,_PALETTE[7])
            continue
        if sx<=x<ex and sy<=y<ey and (x,y)!=_player:
            tx,ty = left+x*cell,top+y*cell
            # Stationary multipart scenery can use the same blit path.
            # Keep alpha when the player overlaps even a fraction of a cell.
            if (blit and opaque
                    and ox<=tx<=clip[2]-cell and oy<=ty<=clip[3]-cell
                    and (abs(x*cell-px)>=cell or abs(y*cell-py)>=cell)
                    and not scenery and (not bg or bg[y][x] in (0,".")) and (not fg or fg[y][x] in (0,"."))
                    and rows[y][x]=="."):
                data = bank[sprite] if sprite in bank else _backdrop(bank,sprite,files,cell,reserve)
                if type(data)==int:
                    _clip_rect(draw,clip,tx,ty,cell,cell,data)
                    continue
                if data:
                    blit(tx,ty,cell,cell,data)
                    continue
            _draw_sprite(draw,files,tx,ty,cell,sprite,clip)
    if age<800 or _motion.get("popMs") or "shots" in _motion:
        _paint_combat(draw,files,clip,left,top,cell,px,py,age)


def _tile_swap(draw):
    if _profile:
        _profile.show(draw,True)
    draw.swap()


def _paint_tiles(vm, files):
    global _tile_view
    # Commit the view only after a successful swap. A failed SD read or
    # display update must force a complete redraw on the next attempt.
    previous, _tile_view = _tile_view, None
    current = None
    draw = _DisplayInk(vm.draw) if _levels else vm.draw
    left,top,width,height = _safe
    mid = top+height//2-(4 if height<100 else 7)
    gap = min(28,height//4)
    score_height = 12 if height<100 else 20
    plain = GAME.get("plain")
    age = 800
    if _mode=="won" and _motion and _motion.get("stomp") and (_failed or _motion.get("flight")):
        now = ticks_ms()
        age = ticks_diff(now,_motion.setdefault("finale",now))
    if _mode != "walking" and age>=800:
        draw.fill_screen(0 if plain else 0x1146)
        if _mode == "title":
            _center(draw, GAME["title"], mid-gap, 0xffff)
            _center(draw, _goal_text(), mid, 0xff99)
            _center(draw, "Center to start", mid+gap, 0xffff)
        else:
            _center(draw, _ending or "All gems collected", mid-gap, 0xff99)
            _center(draw, _score_text(False), mid, 0xffff)
            _center(draw, "Center to restart", mid+gap, 0xffff)
    else:
        rows = GAME["rows"]
        sx,sy,w,h = _window(rows)
        cell = min((width-8)//w, (height-score_height-8)//h)
        ox = left+(width-cell*w)//2
        oy = top+(height+score_height-cell*h)//2
        label = _message if _message and ticks_diff(ticks_ms(),_deadline)<0 else _score_text(True)
        bg,fg = GAME.get("layer0"),GAME.get("layer1")
        pose = _player_frame(ticks_ms())
        if _motion and _motion["physics"]:
            view = _scroll(_motion,rows,w,h,cell)
            if "posts" in _motion:
                for point in _motion["posts"]:
                    if 0<point[0]-_player[0]<=4 and ("post" not in _motion or point[0]>_motion["post"][0]):
                        label = "CHECKPOINT"
            if not (_hud or _dialogue or _tile_cut or _profile or _glides or _motion.get("rain") or _motion.get("pulseMs") or "shots" in _motion or _motion.get("popMs") or age<800):
                current = (view,cell,label,_score,pose,_frame,_motion.get("flight"),tuple((a[0],a[1]) for a in _actors))
                if previous == current:
                    _tile_view = previous
                    return
            draw.fill_screen(0 if plain or _levels else 0x1146)
            _center(draw,label,top+2,0xffff)
            _paint_platform(draw,files,rows,bg,fg,pose,cell,ox,oy,w,h,view,age)
            _draw_hud(draw,_items)
            _draw_dialogue(draw)
            _tile_swap(draw)
            _tile_view = current
            return
        # In a stationary grid view a single pickup under the player only
        # invalidates the score strip and cells already touched by movement.
        # Avoid rereading a whole screen of distinct tiles from the SD card.
        if not (_hud or _dialogue or _tile_cut or _profile or _glides):
            layout = (sx,sy,w,h,cell,label,_score)
            actors = tuple((a[0],a[1]) for a in _actors)
            current = (layout,_player,pose,_frame,actors)
            pickup = (previous and len(previous)==5 and previous[0][0:5]==layout[0:5]
                      and _score==previous[0][6]+1 and rows[_player[1]][_player[0]]=="*")
            if previous and (previous[0] == layout or pickup):
                if pickup:
                    draw.fill_rectangle(Vector(left,top), Vector(width,score_height), 0 if plain else 0x1146)
                    _center(draw,label,top+2,0xffff)
                if previous == current:
                    _tile_view = previous
                    return
                dirty = {previous[1],_player}
                if previous[4] != actors:
                    dirty.update(previous[4])
                    dirty.update(actors)
                if previous[3] != _frame:
                    for x,y in _gems:
                        if sx<=x<sx+w and sy<=y<sy+h:
                            dirty.add((x,y))
                for x,y in dirty:
                    if sx<=x<sx+w and sy<=y<sy+h:
                        _cell(draw,files,x,y,sx,sy,ox,oy,cell,bg,fg,pose)
                for x,y,sprite,owner,opaque in GAME.get("pieces",()):
                    if (x,y) in dirty and sx<=x<sx+w and sy<=y<sy+h and (x,y)!=_player:
                        _draw_sprite(draw,files,ox+(x-sx)*cell,oy+(y-sy)*cell,cell,sprite)
                for i,(x,y) in enumerate(actors):
                    if GAME["actors"][i]["pixels"]==-1:
                        continue
                    if (x,y) in dirty and sx<=x<sx+w and sy<=y<sy+h and (x,y)!=_player:
                        _draw_sprite(draw,files,ox+(x-sx)*cell,oy+(y-sy)*cell,cell,len(_sprites)-len(actors)+i)
                _tile_swap(draw)
                _tile_view = current
                return
        draw.fill_screen(0 if plain else 0x1146)
        _center(draw,label,top+2,0xffff)
        for y in range(sy,sy+h):
            for x in range(sx,sx+w):
                _cell(draw,files,x,y,sx,sy,ox,oy,cell,bg,fg,pose)
        for x,y,sprite,owner,opaque in GAME.get("pieces",()):
            if sx<=x<sx+w and sy<=y<sy+h and (x,y)!=_player:
                _draw_sprite(draw,files,ox+(x-sx)*cell,oy+(y-sy)*cell,cell,sprite)
        for i,a in enumerate(_actors):
            if GAME["actors"][i]["pixels"]==-1:
                continue
            x,y = a[0],a[1]
            if sx<=x<sx+w and sy<=y<sy+h and (x,y)!=_player:
                _draw_sprite(draw,files,ox+(x-sx)*cell,oy+(y-sy)*cell,cell,len(_sprites)-len(_actors)+i)
    if _mode=="walking":
        _draw_hud(draw,_items)
    _draw_dialogue(draw)
    _tile_swap(draw)
    _tile_view = current


def start(vm, in_flow=False):
    global _mode, _frame, _last_frame, _center_held, _sprites
    _validate_map()
    _configure_display(vm.draw)
    _mode, _frame, _last_frame = "title", 0, ticks_ms()
    _center_held = False
    if GAME["sound"] or any(r[3] in ("cutscene","chime","music","sound","musicOnce","queueMusic","soundIdle") or (len(r)==7 and r[5] in ("cutscene","chime","music","sound","musicOnce","queueMusic","soundIdle")) for r in GAME.get("rules",())):
        _prepare_chime(vm)
    _backdrops.clear()
    _recent_frames.clear()
    _sprites = GAME["frames"]+GAME.get("art",[])
    if "bank" in GAME:
        _sprites.extend(GAME["bank"])
    for actor in GAME.get("actors",()):
        _sprites.append(actor["pixels"])
    if not _sd_stream:
        with open(_DATA_FILE,"rb") as source:
            _room_tones(source,GAME.get("rules",()))
            for i,offset in enumerate(_sprites):
                if offset!=-1:
                    _sprites[i] = _read_frame(source,offset)
    _restart()
    if in_flow:
        # Game Flow applies its carry state and draws the first frame.
        return True
    if GAME.get("plain") or GAME.get("beatmap"):
        _mode = "walking"
        _trigger(vm, "start")
    _draw(vm)
    return True


def _finish_frame(vm):
    if _motion and "finale" in _motion and not _motion.get("finished"):
        if ticks_diff(ticks_ms(),_motion["finale"])>=800:
            _motion["finished"] = True
        _draw(vm)


# Only projects with a Pause input opt in. Freeze the shared clock, including
# rule deadlines, music and projectile timers, without rewriting save data.
_pause_at = _wall_clock = None
_pause_offset = 0
_pause_held = False


def _play_clock():
    return ticks_add(_wall_clock() if _pause_at is None else _pause_at, -_pause_offset)


def _pause_game(vm,key):
    global _pause_at, _wall_clock, _pause_offset, _pause_held, ticks_ms, _tile_view
    pressed = _project_keys.get(key)=="Pause"
    edge = pressed and not _pause_held
    _pause_held = pressed
    if not edge:
        return pressed or _pause_at is not None
    if _pause_at is None:
        if _wall_clock is None:
            _wall_clock = ticks_ms
            ticks_ms = _play_clock
        _pause_at = _wall_clock()
        _quiet(vm)
        if _down:
            _input(vm,-1)
        draw = _DisplayInk(vm.draw) if _levels else vm.draw
        left,top,w,h = _safe
        mid = top+h//2
        draw.fill_rectangle(Vector(left,mid-27),Vector(w,54),0x10e4)
        _center(draw,"Paused",mid-21,0xff51)
        _center(draw,"Space to resume" if key==43 else "Press pause to resume",mid+3,0xffff)
        draw.swap()
    else:
        _pause_offset = ticks_diff(_wall_clock(),ticks_ms())
        _pause_at = None
        _tile_view = None
        _draw(vm)
    return True


def run(vm, key=None):
    global _mode, _frame, _last_frame, _center_held, _score, _player
    global _last_motion
    if key is None:
        key = vm.button
    if key == BUTTON_BACK:
        vm.back()
        return
    if _mode=="walking" and _project_keys and _pause_game(vm,key):
        return
    confirm = key == BUTTON_CENTER and not _center_held
    _center_held = key == BUTTON_CENTER
    now = ticks_ms()
    if _mode != "walking":
        # Let the final pickup finish while the score is visible.
        if _mode == "won" and not confirm:
            _begin_music("")
            _tick_audio(vm)
            _finish_frame(vm)
        if confirm:
            _quiet(vm)
            post = _motion.get("post") if _failed else None
            _restart()
            _retry_at(post)
            _mode, _frame, _last_frame = "walking", 0, now
            _trigger(vm,"start")
            _draw(vm)
        return
    if _beat and not _dialogue:
        return _beat_run(vm,key,now)
    _tick_audio(vm)
    if _dialogue:
        _last_motion = now
        if _choose(vm,key,confirm):
            _resume_tile(vm)
            _draw(vm)
        return
    if _tile_cut:
        _step_cut(vm,confirm)
        _draw(vm)
        return
    changed = _tick_timers(vm)
    if _mode != "walking" or _dialogue or (changed and _restored):
        _draw(vm)
        return
    dt = max(0,ticks_diff(now,_last_motion))
    _last_motion = now
    if _project_keys or _bindings or _down:
        changed = bool(_down) or changed
        if _input(vm,key):
            changed = True
            key = -1
        if _ending or _dialogue or _restored:
            _draw(vm)
            return
    if key in _DIRECTIONS and not _motion["physics"]:
        dx, dy = _DIRECTIONS[key]
        x, y = _player[0]+dx, _player[1]+dy
        if not _blocked_cell(x,y):
            _move_cell(vm,x,y)
            changed = True
    if _mode=="walking" and not _dialogue:
        changed = _motion_tick(vm,dt) or changed
        changed = changed or _player_frame(now)!=_motion.get("last")
        _motion["last"] = _player_frame(now)
    if ticks_diff(now, _last_frame) >= 240:
        _frame ^= 1
        _last_frame = now
        changed = True
    if changed:
        _draw(vm)


def stop(vm):
    global _wall_clock, _pause_at, _pause_offset, _pause_held, ticks_ms
    if _wall_clock is not None:
        ticks_ms = _wall_clock
    _wall_clock = _pause_at = None
    _pause_offset = 0
    _pause_held = False
    _glides.clear()
    global _tile_view,_camera
    _tile_view = _camera = None
    _quiet(vm)
    global _sprites, _gems, _actors, _motion, _tile_cut, _pending_tile, _items
    _actors, _motion, _tile_cut, _pending_tile, _items = [], None, None, [], set()
    _reset_logic()
    _index_rules(())
    _sprites = []
    _backdrops.clear()
    _recent_frames.clear()
    _gems = set()


def _blocked_cell(x,y):
    rows = GAME["rows"]
    return (x<0 or y<0 or y>=len(rows) or x>=len(rows[y]) or rows[y][x]=="#" or
            ("layer2" in GAME and GAME["layer2"][y][x]=="#"))


def _supported(x,y):
    # The out-of-map movement barrier is not solid ground.
    return y+1<len(GAME["rows"]) and _blocked_cell(x,y+1)


def _try_actor(a,dx,dy):
    x,y = a[0]+dx,a[1]+dy
    if (not dx and not dy) or _blocked_cell(x,y):
        return False
    for other in _actors:
        if other[0]==x and other[1]==y:
            return False
    a[0],a[1] = x,y
    return True


def _detour(a,tx,ty):
    if a[0]==tx and a[1]==ty:
        return (0,0)
    # A clear short patrol has a unique shortest path. Stay inside the
    # desktop search budget even on an open map and allocate no search grid.
    if ty==a[1] and abs(tx-a[0])<=8:
        dx = 1 if tx>a[0] else -1
        x = a[0]
        while x!=tx:
            x += dx
            if _blocked_cell(x,ty):
                break
            for other in _actors:
                if other[0]==x and other[1]==ty:
                    break
            else:
                continue
            break
        else:
            return (dx,0)
    # One bit per cell and three bytes per queued step. A wide tile map
    # need not fit a contiguous byte per cell on the PicoCalc heap.
    width = len(GAME["rows"][0])
    seen = bytearray((width*len(GAME["rows"])+7)//8)
    queue = bytearray(768)
    queue[0],queue[1] = a[0],a[1]
    for other in _actors:
        if other[0]>=0:
            cell = other[1]*width+other[0]
            seen[cell>>3] |= 1<<(cell&7)
    steps = ((1,0),(-1,0),(0,1),(0,-1))
    head,end = 0,3
    while head<end:
        for i,(dx,dy) in enumerate(steps):
            x,y = queue[head]+dx,queue[head+1]+dy
            cell = y*width+x
            if _blocked_cell(x,y) or seen[cell>>3] & (1<<(cell&7)):
                continue
            first = queue[head+2] if head else i
            if x==tx and y==ty:
                return steps[first]
            if end<768:
                seen[cell>>3] |= 1<<(cell&7)
                queue[end],queue[end+1],queue[end+2] = x,y,first
                end += 3
        head += 3
    return (0,0)


def _move_actor(a,spec,kind,px,py):
    if kind in ("route","navigate"):
        pursue = kind=="navigate" or (not a[5] and abs(a[0]-px)+abs(a[1]-py)<=spec.get("radius",0))
        tx,ty = (px,py) if pursue else spec["route"][a[4]]
        dx,dy = _detour(a,tx,ty)
        _try_actor(a,dx,dy)
        if not pursue and a[0]==tx and a[1]==ty:
            a[4] = (a[4]+1)%len(spec["route"])
            a[5] = False
    elif kind=="ground":
        for attempt in range(2):
            dx = a[2]
            if _supported(a[0]+dx,a[1]) and _try_actor(a,dx,0):
                break
            if not attempt:
                a[2] = -dx
    elif kind=="chase":
        dx,dy = px-a[0],py-a[1]
        x,y = (dx>0)-(dx<0),(dy>0)-(dy<0)
        if abs(dx)>=abs(dy):
            if not _try_actor(a,x,0):
                _try_actor(a,0,y)
        elif not _try_actor(a,0,y):
            _try_actor(a,x,0)
    else:
        dx,dy = (a[2],0) if kind=="horizontal" else (0,a[2])
        if not _try_actor(a,dx,dy):
            a[2] = -a[2]
            _try_actor(a,-dx,-dy)


def _actor_step(vm):
    # Match TileGame.advanceActors. Ties go to the earlier actor.
    px,py = _player
    contact = None
    flight=_motion.get("flight")
    if flight:
        flight=_flight_cells(flight)
    for i,a in enumerate(_actors):
        spec = GAME["actors"][i]
        kind = spec["behavior"]
        if a[0]<0 or (_motion.get("stomp") and spec["damage"] and kind!="still"):
            continue
        if flight and _carried(flight,a[0],a[1],i):
            if a[0]+flight[4]==px and a[1]+flight[5]==py:
                contact=spec
            continue
        if a[0]==px and a[1]==py:
            contact = spec
            if kind=="route":
                a[5] = True
            continue
        if kind=="still":
            continue
        a[3] += 1
        if a[3]<spec["pace"]:
            continue
        a[3] = 0
        x0,y0 = a[0],a[1]
        _move_actor(a,spec,kind,px,py)
        if _motion["physics"] and (a[0]!=x0 or a[1]!=y0):
            old = _glides.get(i)
            _glides[i] = [(old[0] if old else 0)+x0-a[0],(old[1] if old else 0)+y0-a[1],min(240,spec["pace"]*60)]
        if a[0]==px and a[1]==py:
            contact = spec
            if kind=="route":
                a[5] = True
    if contact:
        _actor_contact(vm,contact)


def _take_hit(vm,damage):
    global _hp,_mode,_failed,_ending
    _hp = max(0,_hp-damage)
    _trigger(vm,"hurt" if _hp else "death")
    if not _hp and not _ending:
        _failed,_ending,_mode = True,"Game over","won"
        _timers.clear()


def _actor_contact(vm,contact):
    if contact["damage"]:
        _take_hit(vm,contact["damage"])
    _pending_tile.insert(0,"signal:"+contact["name"])


def _finish_collection():
    global _mode
    if _mode=="walking" and not _gems and not _dialogue and not _restored and GAME.get("goal")!="rules":
        _timers.clear()
        _mode = "won"


def _resume_tile(vm):
    global _score
    # Keep only unfinished phases while a question is open. Never replay a
    # movement or pickup when the player confirms the answer.
    while _pending_tile and _mode=="walking" and not _restored and not _dialogue:
        part = _pending_tile.pop(0)
        if part=="actors":
            _actor_step(vm)
        elif part=="pickup":
            if _player in _gems:
                _gems.remove(_player)
                _score += 1
                if GAME["sound"]:
                    _play_chime(vm)
                _pending_tile.insert(0,"collection")
                _trigger(vm,"pickup")
        elif part=="collection":
            _finish_collection()
        elif part=="zones":
            f=_motion.get("flight")
            _pending_tile.extend(_zone_events(GAME.get("rules",()), _player[0],_player[1],_flight_cells(f) if f else None))
        else:
            _trigger(vm,part)
    if _mode!="walking" or _restored:
        _pending_tile.clear()


def _move_cell(vm,x,y):
    global _player
    if "posts" in _motion and x>_player[0]:
        for post in _motion["posts"]:
            if post[0]==x and ("post" not in _motion or x>_motion["post"][0]):
                _motion["post"] = post
                _notice("CHECKPOINT!")
    _player = x,y
    _motion["stride"] = 180
    if _actors:
        _pending_tile.append("actors")
    _pending_tile.extend(("pickup","zones"))
    _trigger(vm,"step")
    _resume_tile(vm)
    return _mode=="walking" and not _restored and not _dialogue


def _motion_command(action,arg):
    m = _motion
    parts = arg.split(",")
    if action=="animation":
        name,clip = arg.split("=")
        m[name] = clip
    elif action=="pose":
        m["pose"],m["poseTime"] = parts[0],int(parts[1])
    elif action=="flight":
        area=tuple(int(n) for n in parts[:4])
        old=m.get("flight")
        if old and old[:4]==area:
            origin,phase=_flight_offset(old),old[10]
        else:
            origin,phase=(0,0),0
        m["flight"]=area+origin+tuple(int(n) for n in parts[4:])+(0,phase)
        m["physics"]=True
    elif action=="pan":
        m["from"] = m["focus"] if m["focus"] is not None else _player
        m["focus"] = m["from"]
        m["target"] = int(parts[0]),int(parts[1])
        m["pan"] = m["duration"] = int(parts[2])
    elif action=="cameraFollow":
        m["focus"],m["pan"] = None,0
    elif action=="shake":
        m["power"],m["shake"] = int(parts[0]),int(parts[1])
    elif action=="parallax":
        m["backgroundSpeed"],m["rain"] = int(parts[0]),int(parts[1])
    elif action=="zoom":
        m["zoom"] = int(arg)
    elif action=="projectile":
        _arm(m,arg)
    elif action=="retryPost":
        point = int(parts[0]),int(parts[1])
        if not _blocked_cell(*point) and _supported(*point):
            posts = m.setdefault("posts",[])
            if point not in posts:
                posts.append(point)
    elif action=="travelPercent":
        m["travelPercent"] = int(arg)
    elif action=="stomp":
        m["physics"],m["stomp"] = True,int(arg)
    elif action=="stun":
        m["pulse"] = int(parts[0]),int(parts[1])
    elif action=="jump":
        if m["ground"]:
            m["v1"],m["ground"] = -int(arg),False
    else:
        m["physics"] = True
        if action in ("velocity","acceleration"):
            for i in range(2):
                if parts[i]!="*":
                    m[action[0]+str(i)] = int(parts[i])
        else:
            m[action] = int(arg)


# Reuse eight shot slots. Position, velocity, lifetime, damage, sprite.
def _arm(m,spec):
    name,pattern,speed,damage,interval,warning,sprite = spec.split(",")
    for i,actor in enumerate(GAME.get("actors",())):
        if actor["name"]!=name:
            continue
        if "guns" not in m:
            m["guns"] = {}
            m["shots"] = [[0]*7 for _ in range(8)]
        guns = m["guns"]
        if i not in guns or guns[i][0]!=spec:
            # Settings, then recharge, warning remaining, burst count and gap.
            guns[i] = [spec,pattern,int(speed),int(damage),int(interval),int(warning),int(sprite),0,0,0,0]
        m["physics"] = True
        return


def _muzzle(i):
    x,y = _actors[i][0],_actors[i][1]
    f = _motion.get("flight")
    if _carried(f,x,y,i):
        dx,dy = _flight_offset(f)
        return x+dx+.5,y+dy+.5
    g = _glides.get(i)
    return (x+g[0],y+g[1]) if g else (x,y)


def _fire(shots,g,x,y,dx,dy):
    for s in shots:
        if not s[4]:
            s[0],s[1] = x,y
            s[2],s[3] = dx*g[2],dy*g[2]
            s[4],s[5],s[6] = 2600,g[3],g[6]
            return True
    return False


def _projectiles(vm,m,ms,bx,by):
    # Sweep the shot against terrain and the bear's movement in this tick.
    x,y = _player[0]+m["r0"],_player[1]+m["r1"]
    shots = m["shots"]
    grace = max(0,m.get("shotGrace",0)-ms)
    hit = 0
    for s in shots:
        if not s[4]:
            continue
        sx,sy = s[2]*ms*.001,s[3]*ms*.001
        steps = 1+int(5*(abs(sx)+abs(sy)+abs(x-bx)+abs(y-by)))
        for j in range(1,steps+1):
            t = j/steps
            px,py = s[0]+sx*t,s[1]+sy*t
            if px<-.5 or py<-.5 or _blocked_cell(int(px+.5),int(py+.5)):
                s[4] = 0
                break
            dx,dy = px-bx-(x-bx)*t,py-by-(y-by)*t
            if dx*dx+dy*dy<.25:
                if not grace:
                    hit,grace = s[5],450
                s[4] = 0
                break
        s[0] += sx
        s[1] += sy
        s[4] = max(0,s[4]-ms)
    m["shotGrace"] = grace
    if hit:
        _take_hit(vm,hit)
        if _mode!="walking" or _restored or _dialogue:
            return
    guns = m["guns"]
    if not guns:
        return
    rows = GAME["rows"]
    _,_,w,h = _window(rows)
    if m["focus"] is None and _camera:
        left,top = _camera[0],_camera[1]
    else:
        cx,cy = m["focus"] if m["focus"] is not None else (bx,by)
        left = max(0,min(len(rows[0])-w,cx-w//2))
        top = max(0,min(len(rows)-h,cy-h//2))
    warn = launched = False
    for i in range(len(_actors)):
        g = guns.get(i)
        if not g:
            continue
        if _actors[i][0]<0:
            del guns[i]
            continue
        px,py = _muzzle(i)
        dx,dy = x-px,y-py
        dist = dx*dx+dy*dy
        glide = _glides.get(i)
        if ((glide and len(glide)>3 and glide[3]) or dist>49
                or not (left<=px<=left+w-1 and top<=py<=top+h-1)):
            g[8] = g[9] = 0
            if not g[4]:
                del guns[i]
            continue
        if g[7]:
            g[7] = max(0,g[7]-ms)
            continue
        if not g[8] and not g[9]:
            if dist>=2.25:
                g[8],warn = g[5],True
            continue
        if g[8]:
            g[8] = max(0,g[8]-ms)
            if g[8]:
                continue
            g[9] = 3 if g[1]=="burst" else 1
        else:
            g[10] -= ms
            if g[10]>0:
                continue
        if dist>=1:
            length = dist**.5
            dx,dy = dx/length,dy/length
            launched = _fire(shots,g,px,py,dx,dy) or launched
            if g[1]=="spread":
                for sine in (-.384,.384):
                    _fire(shots,g,px,py,dx*.92333-dy*sine,dy*.92333+dx*sine)
        g[10] = 200
        g[9] -= 1
        if not g[9]:
            g[7] = g[4]
            if not g[4]:
                del guns[i]
    if warn:
        _trigger(vm,"signal:Charge")
    if launched and _mode=="walking" and not _restored and not _dialogue:
        _trigger(vm,"signal:Launch")


def _patrols(vm,ms,bx,by):
    # Same continuous clock and swept top contact as TileBoard::patrols.
    m = _motion
    pulse = m.pop("pulse",None)
    if pulse:
        m["pulseMs"] = _PULSE_DURATION
        for shot in m.get("shots",()):
            if shot[4] and (shot[0]-bx)**2+(shot[1]-by)**2<=pulse[0]*pulse[0]:
                shot[4] = 0
    px,py = _player
    x,y = px+m["r0"],py+m["r1"]
    # A patrol can start two one-cell steps in a 200 ms tick. Allow one
    # more cell for its initial glide and one for the contact envelope.
    lo,hi = min(x,bx)-4,max(x,bx)+4
    for i,a in enumerate(_actors):
        spec = GAME["actors"][i]
        kind = spec["behavior"]
        if a[0]<0 or not spec["damage"] or kind=="still":
            continue
        g = _glides.get(i)
        if not g or len(g)==3:
            # Offset, travel time, stun time, contact latch. Reuse across frames.
            g = _glides[i] = [0,0,0,0,False]
        near = pulse or lo<=a[0]<=hi
        if near:
            sx,sy = bx-a[0]-g[0],by-a[1]-g[1]
        gun = m["guns"].get(i) if "guns" in m else None
        if pulse and sx*sx+sy*sy<=pulse[0]*pulse[0]:
            g[3] = pulse[1]
            if gun:
                gun[7] = gun[8] = gun[9] = 0
        left = 0 if gun and (gun[8] or gun[9]) else ms-g[3]
        g[3] = max(0,-left)
        while left>0:
            if not g[2]:
                x0,y0 = a[0],a[1]
                _move_actor(a,spec,kind,px,py)
                speed = m.get("travelPercent",100)
                g[0],g[1],g[2] = x0-a[0],y0-a[1],(spec["pace"]*16000+speed//2)//speed
            step = min(left,g[2])
            scale = (g[2]-step)/g[2]
            g[0] *= scale
            g[1] *= scale
            g[2] -= step
            left -= step
        if not near:
            # Keep patrol phase, stun and firing clocks in sync offscreen.
            g[4] = False
            continue
        dx,dy = x-a[0]-g[0],y-a[1]-g[1]
        if y>by and sy<=-.8 and dy>-.8 and abs(sx+(-.8-sy)/(dy-sy)*(dx-sx))<.8:
            m["pop"] = a[0]+g[0],a[1]+g[1],i
            m["popMs"] = 380
            if gun:
                del m["guns"][i]
            a[0],a[1] = -1,-1
            del _glides[i]
            m["v1"],m["ground"] = -m["stomp"],False
            _trigger(vm,"signal:Stomp")
            return
        hit = not g[3] and abs(dx)<.68 and abs(dy)<.72
        enter = hit and not g[4]
        g[4] = hit
        if enter:
            if kind=="route":
                a[5] = True
            _actor_contact(vm,spec)
            _resume_tile(vm)
            return


def _motion_tick(vm,ms):
    m = _motion
    dirty = m["shake"] or m["pan"] or m["poseTime"] or m["stride"]
    for k in ("shake","stride","poseTime","pan"):
        if m[k]:
            m[k] = max(0,m[k]-ms)
            if k=="pan":
                t = 1-m[k]/m["duration"]
                t = t*t*(3-2*t)
                m["focus"] = [a+(b-a)*t for a,b in zip(m["from"],m["target"])]
    f=m.get("flight")
    if f:
        m["flight"]=f[:9]+(min(f[8],f[9]+ms),(f[10]+ms)%960)
        dirty=True
    if not m["physics"]:
        return dirty
    if _glides:
        dirty = True
        for i in range(len(_actors)):
            glide = _glides.get(i)
            if not glide or len(glide)>3:
                continue
            if ms>=glide[2]:
                del _glides[i]
            else:
                scale = 1-ms/glide[2]
                glide[0] *= scale
                glide[1] *= scale
                glide[2] -= ms
    before = _player
    if m.get("stomp") or "shots" in m:
        bx,by = before[0]+m["r0"],before[1]+m["r1"]
    speed = m.get("travelPercent",100)*.01
    left = min(ms,200)
    while left>0:
        dt = min(left,10)*.001
        left -= 10
        for axis,vkey,rkey in ((0,"v0","r0"),(1,"v1","r1")):
            a = m["a1"]+m["gravity"] if axis else m["a0"]
            v = max(-30,min(30,m[vkey]+a*dt))
            if not axis and not a:
                drag = m["friction"]*dt
                v -= max(-drag,min(drag,v))
            m[vkey] = v
            m[rkey] += v*dt*speed if not axis and m["ground"] else v*dt
            rem = m[rkey]
            if axis and v:
                m["ground"] = False
            if abs(rem)<.5:
                if axis and rem>=0 and v>=0 and _blocked_cell(_player[0],_player[1]+1):
                    m[rkey] = m[vkey] = 0
                    m["ground"] = True
                continue
            step = -1 if rem<0 else 1
            x,y = _player[0]+(0 if axis else step),_player[1]+(step if axis else 0)
            if _blocked_cell(x,y):
                if axis and step>0:
                    m["ground"] = True
                m[rkey] = m[vkey] = 0
            else:
                m[rkey] -= step
                if not _move_cell(vm,x,y):
                    return True
    if m.get("popMs"):
        m["popMs"] = max(0,m["popMs"]-min(200,ms))
        dirty = True
    if m.get("pulseMs"):
        m["pulseMs"] = max(0,m["pulseMs"]-ms)
        dirty = True
    if m.get("stomp") and (_actors or "pulse" in m):
        _patrols(vm,min(ms,200),bx,by)
        dirty = True
        if _mode!="walking" or _restored or _dialogue:
            return True
    if "shots" in m:
        _projectiles(vm,m,min(ms,200),bx,by)
        dirty = True
        if _mode!="walking" or _restored or _dialogue:
            return True
    if f and _flight_cells(f)!=_flight_cells(m["flight"]):
        _check_zones(vm)
    return bool(dirty or _player!=before or m["v0"] or m["v1"] or _camera is not None)


def _player_frame(now):
    m = _motion
    name = (m["pose"] if m["poseTime"] else "run" if abs(m["v0"])>=5 else
            "walk" if m["stride"] or abs(m["v0"])>.1 else "idle")
    if name!=m.get("state"):
        m["state"],m["since"] = name,now
    if name not in m:
        return _frame
    seq,rate = m[name].split(",")
    i = int(seq[ticks_diff(now,m["since"])//int(rate)%len(seq)])-1
    # Actor sprites can follow the four base frames without a player art bank.
    return i if i<2 else i+2 if GAME.get("art") else 0


def _window(rows):
    m = _motion
    _,_,width,height = _safe
    cell = max(8,min(width,height)*m["zoom"]//1600)
    if (width,height)==(320,320):
        w = h = 1600//m["zoom"]
    else:
        w = max(1,(width-8)//cell)
        h = max(1,(height-(20 if height<100 else 28))//cell)
    w,h = min(w,len(rows[0])),min(h,len(rows))
    x,y = m["focus"] if m["focus"] is not None else _player
    shift = (m["power"] if m["shake"]//40%2 else -m["power"]) if m["shake"] else 0
    return max(0,min(len(rows[0])-w,int(x+.5)-w//2+shift)),max(0,min(len(rows)-h,int(y+.5)-h//2-shift)),w,h
