# Picoware tile collection game. The editor embeds the map and indexed sprites below.
import json
from binascii import a2b_base64
from time import ticks_ms, ticks_diff, ticks_add
from picoware.system.vector import Vector
from picoware.system.buttons import BUTTON_UP, BUTTON_DOWN, BUTTON_LEFT, BUTTON_RIGHT, BUTTON_CENTER, BUTTON_BACK

_DIRECTIONS = {BUTTON_UP: (0, -1), BUTTON_DOWN: (0, 1),
               BUTTON_LEFT: (-1, 0), BUTTON_RIGHT: (1, 0)}
_PALETTE = (0, 0xff99, 0xeda9, 0x5dd5)


def _restart():
    global _player, _gems, _total, _score, _items, _message, _ending, _failed
    _failed = False
    _reset_logic()
    _items, _message, _ending = set(), "", ""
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


def _game_id():
    return [SAVE_ID, GAME["title"], GAME["rows"]]


def _capture():
    return [_player, list(_gems), _score, dict(_motion)]


def _restore(data, vm):
    global _player, _gems, _score
    global _motion,_last_motion
    player, gems, score, motion = data
    x, y = player
    rows = GAME["rows"]
    left = {tuple(p) for p in gems}
    if not (0<=y<len(rows) and 0<=x<len(rows[y])) or rows[y][x]=="#" or len(left)+score!=_total:
        raise ValueError()
    for a,b in left:
        if a<0 or b<0 or rows[b][a]!="*":
            raise ValueError()
    if not isinstance(motion,dict) or not 50<=motion.get("zoom",0)<=300 or _blocked_cell(x,y):
        raise ValueError()
    _motion = dict(motion)
    _last_motion = ticks_ms()
    _player, _gems, _score = (x,y), left, score


def _resume(elapsed):
    pass


def _check_zones(vm):
    if not _dialogue and _mode=="walking" and not _restored:
        for event in _zone_events(GAME.get("rules",()), *_player):
            _trigger(vm,event)
            if _dialogue or _ending or _restored:
                break


def _trigger(vm, event):
    global _mode
    if GAME.get("rules"):
        _rules(vm,event,GAME["rules"],_score,_items)
        if _ending:
            _mode = "won"
        elif event=="start":
            _check_zones(vm)


def _spans(frame):
    # Draw runs of identical pixels with one LCD call per run.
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


def _draw_sprite(draw, x, y, cell, sprite):
    for left, top, end, color in _sprites[sprite]:
        px, py = left * cell // 8, top * cell // 8
        draw.fill_rectangle(Vector(x + px, y + py), Vector(end * cell // 8 - px, (top+1)*cell//8-py), color)


def _center(draw, text, y, color):
    left,top,w,h = _safe
    text = _fit_text(draw,text,w-4)
    draw.text(Vector(left+(w-int(draw.len(text)))//2, y), text, 0xffff if _mono else color)


def _draw(vm):
    draw = _DisplayInk(vm.draw) if _levels else vm.draw
    left,top,width,height = _safe
    mid = top+height//2-(4 if height<100 else 7)
    gap = min(28,height//4)
    score_height = 12 if height<100 else 20
    draw.fill_screen(0x1146)
    if _mode != "walking":
        if _mode == "title":
            _center(draw, GAME["title"], mid-gap, 0xffff)
            _center(draw, "Collect every gem", mid, 0xff99)
            _center(draw, "Center to start", mid+gap, 0xffff)
        else:
            _center(draw, _ending or "All gems collected", mid-gap, 0xff99)
            _center(draw, "Score %d / %d" % (_score, _total), mid, 0xffff)
            _center(draw, "Center to restart", mid+gap, 0xffff)
    else:
        rows = GAME["rows"]
        sx,sy,w,h = _window(rows)
        cell = min((width-8)//w, (height-score_height-8)//h)
        ox = left+(width-cell*w)//2
        oy = top+(height+score_height-cell*h)//2
        if _message and ticks_diff(ticks_ms(),_deadline)<0:
            _center(draw,_message,top+2,0xffff)
        else:
            _center(draw, "Score  %d / %d" % (_score, _total), top+2, 0xffff)
        bg,fg = GAME.get("layer0"),GAME.get("layer1")
        for y in range(sy,sy+h):
            for x in range(sx,sx+w):
                tile = rows[y][x]
                px, py = ox+(x-sx)*cell, oy+(y-sy)*cell
                color = 0 if _levels else (0x2348 if (x+y)%2 else 0x29e8)
                draw.fill_rectangle(Vector(px,py), Vector(cell,cell), color)
                if bg and bg[y][x]!=".":
                    _draw_sprite(draw,px,py,cell,9+int(bg[y][x]))
                if tile == "#":
                    draw.fill_rectangle(Vector(px+1,py+1),Vector(cell-2,cell-2),0xffff if _mono else 0xad55 if _levels else 0x432d)
                    draw.fill_rectangle(Vector(px+1,py+1),Vector(cell-2,max(1,cell//8)),0xffff if _levels else 0x74b3)
                elif (x,y) in _gems:
                    _draw_sprite(draw,px,py,cell,2+_frame)
                if (x,y)==_player:
                    _draw_sprite(draw,px,py,cell,_player_frame(ticks_ms()))
                if fg and fg[y][x]!=".":
                    _draw_sprite(draw,px,py,cell,9+int(fg[y][x]))
    if _mode=="walking":
        _draw_hud(draw,_items)
    _draw_dialogue(draw)
    draw.swap()


def start(vm):
    global _mode, _frame, _last_frame, _center_held, _sprites
    _configure_display(vm.draw)
    _mode, _frame, _last_frame = "title", 0, ticks_ms()
    _center_held = False
    if GAME["sound"] or any(r[3] in ("chime","music","sound") or (len(r)==7 and r[5] in ("chime","music","sound")) for r in GAME.get("rules",())):
        _prepare_chime(vm)
    _sprites = [_spans(frame) for frame in GAME["frames"]+GAME.get("art",[])]
    _restart()
    _draw(vm)
    return True


def run(vm):
    global _mode, _frame, _last_frame, _center_held, _score, _player
    global _last_motion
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
            _tracks.pop("music", None)
            _tick_audio(vm)
        if confirm:
            _restart()
            _mode, _frame, _last_frame = "walking", 0, now
            _trigger(vm,"start")
            _draw(vm)
        return
    if _dialogue:
        _last_motion = now
        if _choose(vm,key,confirm):
            _draw(vm)
        return
    _tick_audio(vm)
    changed = _tick_timers(vm)
    if _mode != "walking" or _dialogue or (changed and _restored):
        _draw(vm)
        return
    dt = max(0,ticks_diff(now,_last_motion))
    _last_motion = now
    if _bindings or _down:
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
    global _sprites, _gems
    _timers.clear()
    _tracks.clear()
    _sprites = []
    _gems = set()


def _blocked_cell(x,y):
    rows = GAME["rows"]
    return (x<0 or y<0 or y>=len(rows) or x>=len(rows[y]) or rows[y][x]=="#" or
            ("layer2" in GAME and GAME["layer2"][y][x]=="#"))


def _move_cell(vm,x,y):
    global _player, _mode, _score
    _player = x,y
    _motion["stride"] = 180
    _trigger(vm,"step")
    if _mode=="walking" and not _restored and not _dialogue and _player in _gems:
        _gems.remove(_player)
        _score += 1
        if GAME["sound"]:
            _play_chime(vm)
        _trigger(vm,"pickup")
        if not _gems and not _dialogue and not _restored:
            _timers.clear()
            _mode = "won"
    _check_zones(vm)
    return _mode=="walking" and not _restored and not _dialogue


def _motion_command(action,arg):
    m = _motion
    parts = arg.split(",")
    if action=="animation":
        name,clip = arg.split("=")
        m[name] = clip
    elif action=="pose":
        m["pose"],m["poseTime"] = parts[0],int(parts[1])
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
    return dirty or _player!=before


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
    return i if i<2 else i+2 if i+2<len(_sprites) else 0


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
