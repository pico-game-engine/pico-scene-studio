# Picoware tile collection game.
import json
from gc import mem_free
from binascii import a2b_base64
from time import ticks_ms, ticks_diff, ticks_add
from picoware.system.vector import Vector
from picoware.system.buttons import BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT, BUTTON_CENTER, BUTTON_BACK

_DIRECTIONS = {BUTTON_UP: (0, -1), BUTTON_DOWN: (0, 1),
               BUTTON_LEFT: (-1, 0), BUTTON_RIGHT: (1, 0)}
_PALETTE = (0, 0xff99, 0xeda9, 0x5dd5)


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
    if not 3 <= width <= 64:
        raise ValueError("Invalid tile width")
    if len(GAME.get("frames",())) != 4 or ("art" in GAME and len(GAME["art"]) != 14):
        raise ValueError("Invalid tile frame count")
    for key, marks in (("rows",".#*P"),("layer0",".12345678"),("layer1",".12345678"),("layer2",".#")):
        if key not in GAME:
            continue
        layer = GAME[key]
        if not isinstance(layer,list) or len(layer) != len(rows):
            raise ValueError("Invalid tile layer " + key)
        if key in ("layer0","layer1") and "art" not in GAME:
            raise ValueError("Missing tile art")
        for row in layer:
            if not isinstance(row,str) or len(row) != width or row.strip(marks):
                raise ValueError("Invalid tile data in " + key)
    if sum(row.count("P") for row in rows) != 1:
        raise ValueError("Expected one Player start")
    if "layer2" in GAME and not GAME.get("beatmap"):
        for y,row in enumerate(rows):
            if "P" in row and GAME["layer2"][y][row.index("P")] == "#":
                raise ValueError("Collision at Player start")


def _restart():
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


def _game_id():
    return [SAVE_ID, GAME.get("levelId",""), GAME["rows"]]


def _capture():
    result = [_player, list(_gems), _score, dict(_motion)]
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
        if (any(type(n)!=int for n in entry[:4]) or _blocked_cell(ax,ay) or direction not in (-1,1)
                or (actors[i]["behavior"]=="ground" and not _supported(ax,ay))
                or not 0<=phase<actors[i]["pace"] or any(a[0]==ax and a[1]==ay for a in fresh)):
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
    _actors = fresh
    _motion = dict(motion)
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
    if len(frame) != 64 or frame.strip("0123"):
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
                spans.append((x, y, end, 0xffff if _mono else _PALETTE[color]))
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
    if len(_recent_frames)>=4 and mem_free()<=reserve:
        _tile_collect()
    # A tile bank can be followed by up to 16 actor frames. Avoid cycling
    # the whole visible set through SD on each frame in crowded scenes.
    limit = 4 if len(_recent_frames)>=4 and mem_free()<=reserve else (32 if crowded else 16)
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
        if x>=left and y>=top and x+cell<=right and y+cell<=bottom:
            clip = None
        else:
            l,t,r,b = left-x,top-y,right-x,bottom-y
    rect = getattr(draw, "_fill_rectangle", None)
    spans = _sprite_spans(sprite, files)
    if rect and not clip:
        edges = _pixel_edges(cell)
        for a,b,c,color in spans:
            u,v = edges[a],edges[b]
            rect(x+u,y+v,edges[c]-u,edges[b+1]-v,color)
        return
    for left, top, end, color in spans:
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
    floor = 36864 if crowded else 73728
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
    if bg and bg[y][x]!=".":
        _draw_sprite(draw,files,px,py,cell,9+int(bg[y][x]))
    if tile == "#":
        draw.fill_rectangle(Vector(px+1,py+1),Vector(cell-2,cell-2),0xffff if _mono else 0xad55 if _levels else 0x432d)
        draw.fill_rectangle(Vector(px+1,py+1),Vector(cell-2,max(1,cell//8)),0xffff if _levels else 0x74b3)
    elif (x,y) in _gems:
        _draw_sprite(draw,files,px,py,cell,2+_frame)
    if (x,y)==_player:
        _draw_sprite(draw,files,px,py,cell,pose)
    if fg and fg[y][x]!=".":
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
    if m["focus"] is None:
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
        if len(spans)==8 and all(a==0 and c==8 and color==spans[0][3] for a,b,c,color in spans):
            bank[sprite] = spans[0][3]
            return bank[sprite]
        if mem_free()<=reserve+cell*cell*2:
            _tile_collect()
            if mem_free()<=reserve+cell*cell*2:
                bank[sprite] = None
                return None
        # Native PicoCalc blits take packed little-endian RGB565.
        try:
            data = bytearray(cell*cell*2)
            for a,b,c,color in spans:
                u = a*cell//8
                run = bytes((color&255,color>>8))*(c*cell//8-u)
                for v in range(b*cell//8,(b+1)*cell//8):
                    at = (u+v*cell)*2
                    data[at:at+len(run)] = run
            bank[sprite] = data
        except MemoryError:
            bank[sprite] = None
    return bank.get(sprite)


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
        if mark==".":
            continue
        tx,ty=left+x*cell,top+y*cell
        # Wing deflection depends only on the horizontal span midpoint.
        # Avoid repeated float maths on identical runs in adjacent rows.
        last = -1
        for a,b,c,color in _sprite_spans(9+int(mark),files):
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
                if mark!=".":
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


def _paint_platform(draw,files,rows,bg,fg,pose,cell,ox,oy,w,h,view):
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
    reserve = 40960 if len(_actors)+len(GAME.get("pieces",()))>8 else 65536
    fixed = blit and bg and w==len(rows[0]) and h==len(rows)
    commands = bank.get("fixed") if fixed else None
    if commands is not None:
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
                if art and x>=painted and art[x]!=".":
                    sprite = 9+int(art[x])
                    data = None
                    if blit:
                        data = _backdrop(bank,sprite,files,cell,reserve)
                    if type(data)==int:
                        # A strip of solid sky needs only one clipped fill.
                        # Keep processing every cell for walls and pickups.
                        painted = x+1
                        while painted<ex and art[painted]==art[x]:
                            painted += 1
                        _clip_rect(draw,clip,tx,ty,cell*(painted-x),cell,data)
                    elif data and ox<=tx<=clip[2]-cell and oy<=ty<=clip[3]-cell:
                        blit(tx,ty,cell,cell,data)
                    else:
                        _draw_sprite(draw,files,tx,ty,cell,sprite,clip)
                if row[x]=="#":
                    _clip_rect(draw,clip,tx+1,ty+1,cell-2,cell-2,0xffff if _mono else 0xad55 if _levels else 0x432d)
                    _clip_rect(draw,clip,tx+1,ty+1,cell-2,max(1,cell//8),0xffff if _levels else 0x74b3)
                elif row[x]=="*" and (x,y) in _gems:
                    _draw_sprite(draw,files,tx,ty,cell,2+_frame,clip)
        if fixed and "fixed" not in bank and hasattr(draw,"_fill_rectangle"):
            bank["fixed"] = _fixed_background(bank,bg,rows,cell,ox,oy)
    flight=_motion.get("flight")
    if flight:
        _paint_flight(draw,files,cell,left,top,clip,fg,flight)
    _draw_sprite(draw,files,left+px,top+py,cell,pose,clip)
    if fg:
        for y in range(sy,ey):
            for x in range(sx,ex):
                if flight and y==flight[1] and flight[0]<=x<flight[0]+flight[2]:
                    continue
                if fg[y][x]!=".":
                    _draw_sprite(draw,files,left+x*cell,top+y*cell,cell,9+int(fg[y][x]),clip)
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
            if spec["pixels"]==-1 or (flight and _carried(flight,x,y,i)):
                continue
            sprite = len(_sprites)-len(_actors)+i
            opaque = not pieces and spec["behavior"]=="still"
        if sx<=x<ex and sy<=y<ey and (x,y)!=_player:
            tx,ty = left+x*cell,top+y*cell
            # Stationary multipart scenery can use the same blit path.
            # Keep alpha when the player overlaps even a fraction of a cell.
            if (blit and opaque
                    and ox<=tx<=clip[2]-cell and oy<=ty<=clip[3]-cell
                    and (abs(x*cell-px)>=cell or abs(y*cell-py)>=cell)
                    and (not bg or bg[y][x]==".") and (not fg or fg[y][x]==".")
                    and rows[y][x]=="."):
                data = _backdrop(bank,sprite,files,cell,reserve)
                if type(data)==int:
                    _clip_rect(draw,clip,tx,ty,cell,cell,data)
                    continue
                if data:
                    blit(tx,ty,cell,cell,data)
                    continue
            _draw_sprite(draw,files,tx,ty,cell,sprite,clip)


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
    if _mode != "walking":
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
            if not (_hud or _dialogue or _tile_cut or _profile):
                current = (view,cell,label,_score,pose,_frame,_motion.get("flight"),tuple((a[0],a[1]) for a in _actors))
                if previous == current:
                    _tile_view = previous
                    return
            draw.fill_screen(0 if plain or _levels else 0x1146)
            _center(draw,label,top+2,0xffff)
            _paint_platform(draw,files,rows,bg,fg,pose,cell,ox,oy,w,h,view)
            _draw_hud(draw,_items)
            _draw_dialogue(draw)
            _tile_swap(draw)
            _tile_view = current
            return
        # Only reuse a stable view with no overlays. A change to the score
        # can remove a gem, so repaint the entire board on a pickup.
        if not (_hud or _dialogue or _tile_cut or _profile):
            layout = (sx,sy,w,h,cell,label,_score)
            actors = tuple((a[0],a[1]) for a in _actors)
            current = (layout,_player,pose,_frame,actors)
            if previous and previous[0] == layout:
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


def run(vm, key=None):
    global _mode, _frame, _last_frame, _center_held, _score, _player
    global _last_motion
    if key is None:
        key = vm.button
    if key == BUTTON_BACK:
        vm.back()
        return
    confirm = key == BUTTON_CENTER and not _center_held
    _center_held = key == BUTTON_CENTER
    now = ticks_ms()
    if _mode != "walking":
        # Let the final pickup finish while the score is visible.
        if _mode == "won" and not confirm:
            _begin_music("")
            _tick_audio(vm)
        if confirm:
            _quiet(vm)
            _restart()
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
    # Three bytes per queued cell, bounded like the desktop search.
    width = len(GAME["rows"][0])
    seen = bytearray(width*len(GAME["rows"]))
    queue = bytearray(768)
    queue[0],queue[1] = a[0],a[1]
    seen[a[1]*width+a[0]] = 1
    for other in _actors:
        seen[other[1]*width+other[0]] = 1
    steps = ((1,0),(-1,0),(0,1),(0,-1))
    head,end = 0,3
    while head<end:
        for i,(dx,dy) in enumerate(steps):
            x,y = queue[head]+dx,queue[head+1]+dy
            if _blocked_cell(x,y) or seen[y*width+x]:
                continue
            first = queue[head+2] if head else i
            if x==tx and y==ty:
                return steps[first]
            if end<768:
                seen[y*width+x] = 1
                queue[end],queue[end+1],queue[end+2] = x,y,first
                end += 3
        head += 3
    return (0,0)


def _actor_step(vm):
    global _hp,_mode,_failed,_ending
    # Match TileGame.advanceActors. Ties go to the earlier actor.
    px,py = _player
    contact = None
    flight=_motion.get("flight")
    if flight:
        flight=_flight_cells(flight)
    for i,a in enumerate(_actors):
        spec = GAME["actors"][i]
        kind = spec["behavior"]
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
        if a[0]==px and a[1]==py:
            contact = spec
            if kind=="route":
                a[5] = True
    if contact:
        if contact["damage"]:
            _hp = max(0,_hp-contact["damage"])
            _trigger(vm,"hurt" if _hp else "death")
            if not _hp and not _ending:
                _failed,_ending,_mode = True,"Game over","won"
                _timers.clear()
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
    elif action=="zoom":
        m["zoom"] = int(arg)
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
    before = _player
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
            m[rkey] += v*dt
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
