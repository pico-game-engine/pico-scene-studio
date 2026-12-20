# Included only for projects with a saved Game Flow.
from gc import collect

_level_start, _level_run, _level_stop = start, run, stop
_screen = None


def _record(offset):
    with open(__file__, "rb") as source:
        source.seek(offset)
        return json.loads(a2b_base64(source.readline()[7:]))


def _caption(draw, text, y, color=0xffff):
    if not text:
        return
    left,top,w,h = _safe
    text = _fit_text(draw,text,w-6)
    x = left+(w-int(draw.len(text)))//2
    draw.text(Vector(x+1,y+1),text,0)
    draw.text(Vector(x,y),text,color)


def _artwork(draw):
    # Automatic packages carry one source image. Keep only a strip and one resized row.
    source_side = _screen["side"]
    width,height = int(draw.size.x),int(draw.size.y)
    side = min(width,height)
    x,y = (width-side)//2,(height-side)//2
    draw.fill_screen(0)
    with open(__file__,"rb") as source:
        source.seek(_screen["image"])
        if source_side==side and not _levels:
            for row in range(0,side,4):
                draw.image_bytearray(Vector(x,y+row),Vector(side,min(4,side-row)),a2b_base64(source.readline()[6:]))
            return
        pixels = bytearray(side*2 if _levels else side)
        if _levels:
            from array import array
            palette = array("H")
            for c in range(256):
                palette.append(_gray(((c>>5)*31//7<<11) | (((c>>2)&7)*9<<5) | ((c&3)*31//3)))
        strip = -1
        for row in range(side):
            sy = (2*row+1)*source_side//(2*side)
            while strip<sy//4:
                data = source.readline()
                strip += 1
                if strip==sy//4:
                    data = a2b_base64(data[6:])
            offset = sy%4*source_side
            for i in range(side):
                c = data[offset+(2*i+1)*source_side//(2*side)]
                if _levels:
                    value = palette[c]
                    pixels[i*2],pixels[i*2+1] = value&255,value>>8
                else:
                    pixels[i] = c
            draw.image_bytearray(Vector(x,y+row),Vector(side,1),pixels)


def _screen_draw(draw, elapsed=0, buttons_only=False):
    if _levels:
        draw = _DisplayInk(draw)
    kind = _screen["kind"]
    left,top,w,h = _safe
    line = 10 if h<100 else 17
    if not buttons_only:
        if "image" in _screen:
            _artwork(draw)
        else:
            draw.fill_screen(0x10e4)
    title = _screen.get("title","")
    if kind in ("menu","over"):
        choices = _screen["choices"]
        count = len(choices)
        row = max(line,min(32,(h-line-6)//count))
        visible = min(count,(h-line-4)//row)
        start = max(0,_choice-visible+1)
        first = (h+line-visible*row)//2
        if not buttons_only:
            _caption(draw,title,top+(first-line)//2,0xffff if _mono else 0xff51)
        for i in range(start,start+visible):
            y = top+first+row*(i-start)
            selected = i==_choice
            bg = (0xffff if _mono else 0x2410) if selected else 0x1926
            draw.fill_rectangle(Vector(left+2,y),Vector(w-4,row-1),bg)
            _caption(draw,choices[i],y+(row-line)//2,(0 if _mono else 0xff51) if selected else 0xffff)
    elif kind=="credits":
        lines = title.split("\n")
        y = h-(h+len(lines)*(line+6))*elapsed//_screen["ms"]
        for text in lines:
            if 0<=y<=h-line:
                _caption(draw,text,top+y)
            y += line+6
    elif kind=="fade":
        t = min(31,62*elapsed//_screen["ms"])
        t = min(t,62-62*elapsed//_screen["ms"])
        draw.fill_screen(0)
        _caption(draw,title,top+(h-line)//2,t*0x0841)
    else:
        _caption(draw,title,top+(h-line-4 if "image" in _screen else (h-line)//2))
    draw.swap()


def _visit(vm, target):
    global _screen, _choice, _since, _frame_time, _previous, _failed, _mode, _center_held, _held, ENTRY, GAME
    if _screen and _screen["kind"]=="level":
        _level_stop(vm)
        if TILES:
            GAME = None
        collect()
    _screen = _record(FLOW[target])
    _choice = 0
    kind = _screen["kind"]
    _previous = vm.button
    if kind=="exit":
        vm.back()
        return
    if kind=="level":
        _failed = False
        if TILES:
            GAME = _record(_screen["map"])
            _level_start(vm)
            _mode = "walking"
            _center_held = True
            _trigger(vm,"start")
            _draw(vm)
        else:
            ENTRY = _screen["scene"]
            _level_start(vm)
            _held = True
    else:
        _screen_draw(vm.draw)
        _since = _frame_time = ticks_ms()


def start(vm):
    global _screen
    _configure_display(vm.draw)
    _screen = None
    _visit(vm, _record(FLOW["start"])["to"][0])
    return True


def run(vm):
    global _choice, _previous, _frame_time
    key = vm.button
    press = key != _previous
    _previous = key
    if key==BUTTON_BACK:
        vm.back()
        return
    kind = _screen["kind"]
    confirm = press and key==BUTTON_CENTER
    if kind=="level":
        done = _mode=="won" if TILES else bool(_ending)
        if not done:
            _level_run(vm)
        elif confirm:
            level = LEVELS.get(_room) if not TILES else None
            node = _record(FLOW[level]) if level else _screen
            target = node["to"][1 if _failed else 0]
            _visit(vm,target or LEVELS[node["scene"]])
    elif kind in ("menu","over"):
        if confirm:
            _visit(vm,_screen["to"][_choice])
        elif press and key in (BUTTON_UP,BUTTON_DOWN):
            _choice = (_choice+(1 if key==BUTTON_DOWN else -1)) % len(_screen["to"])
            _screen_draw(vm.draw,0,True)
    elif kind!="exit":
        now = ticks_ms()
        elapsed = ticks_diff(now,_since)
        if elapsed>=_screen["ms"] or (confirm and _screen.get("skip",True)):
            _visit(vm,_screen["to"][0])
        elif kind in ("credits","fade") and ticks_diff(now,_frame_time)>=40:
            _screen_draw(vm.draw,elapsed)
            _frame_time = now


def stop(vm):
    global _screen, GAME
    if _screen and _screen["kind"]=="level":
        _level_stop(vm)
        if TILES:
            GAME = None
    _screen = None
    collect()
