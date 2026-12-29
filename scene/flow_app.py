# Included only for projects with a saved Game Flow.
from gc import collect

_level_start, _level_run, _level_stop = start, run, stop
_screen = None
_adventure_flags = []
_engines = globals().get("_engines")
_flow_status = ""
_entry_carry = None


def _select_engine(tile):
    global TILES, _level_start, _level_run, _level_stop, _restart, _draw, _trigger
    global _game_id, _capture, _restore, _resume, _start_cut, _step_cut, _rt, _sprites
    TILES = tile
    (_level_start, _level_run, _level_stop, _restart, _draw, _trigger, _game_id,
     _capture, _restore, _resume, _start_cut, _step_cut, _rt) = _engines[int(tile)]
    if tile:
        _rt = None
    else:
        _sprites = {}


def _flow_path():
    return __file__.rsplit(".", 1)[0]+".flow.sav"


def _save_entry():
    global _flow_status, _entry_carry
    try:
        # Keep the save small even if the previous renderer had hundreds of
        # local variables. Only named imports can affect the next level.
        counts, flags, bag, journal, tracked = {}, [], {}, {}, ""
        if _carry_next:
            values, marks, items = _outcome
            for part in _carry_next[0].split(","):
                if not part:
                    continue
                kind, name = part.strip().split(":")
                if kind=="item" and name in items:
                    bag[name] = items[name]
                elif kind=="flag" and name in marks:
                    flags.append(name)
                elif kind=="counter" and name in values:
                    counts[name] = values[name]
                elif kind=="quest" and "$"+name in values:
                    counts["$"+name] = values["$"+name]
                    if name in _journal[0]:
                        journal[name] = _journal[0][name]
                        if name == _journal[1]:
                            tracked = name
            # Keep only the selected imports for a direct checkpoint retry.
            _entry_carry = (_carry_next[0], (counts, flags, bag), journal, tracked)
        _write_save(_flow_path(), [FLOW_ID, LEVELS[_screen["scene"]], _previous_level,
                                  _adventure_flags, counts, flags, bag, journal, tracked])
        _flow_status = "Saved"
    except (OSError, ValueError, MemoryError):
        _flow_status = "Checkpoint failed"


def _continue_route(fallback):
    global _flow_status, _previous_level, _adventure_flags, _outcome, _journal
    _flow_status = "No compatible checkpoint"
    try:
        schema, node, source, story, counts, flags, bag, journal, tracked = _read_save(_flow_path())
        if (schema != FLOW_ID or not isinstance(node, str) or node not in FLOW
                or not _record(FLOW[node]).get("checkpoint") or not isinstance(source, str)
                or not isinstance(story, list) or not isinstance(flags, list)
                or not isinstance(tracked, str) or not isinstance(journal, dict)
                or not isinstance(bag, dict) or not isinstance(counts, dict)
                or any(not isinstance(s, str) or not s for s in story+flags)
                or any(type(v)!=int or not 1<=v<=999999 for v in bag.values())
                or any(type(v) not in (int,float) for v in counts.values())
                or any(not isinstance(v,str) for v in journal.values())):
            return fallback
        _outcome = (counts, set(flags), bag)
        _journal = (journal, tracked)
        _previous_level, _adventure_flags = source, story
        _flow_status = "Resumed"
        return node
    except (OSError, ValueError, TypeError, MemoryError):
        return fallback


def _story_carry():
    global _carry_next
    if not _carry_next:
        return
    entries, (_, flags, bag), journal, tracked = _carry_next
    _carry_next = None
    for part in entries.split(","):
        if not part:
            continue
        kind, name = part.strip().split(":")
        if kind in ("item", "flag"):
            has = name in (bag if kind=="item" else flags)
            if has and name not in _adventure_flags:
                _adventure_flags.append(name)
            if not has and name in _adventure_flags:
                _adventure_flags.remove(name)


def _release_engine():
    global _actors, _motion, _tile_cut, _pending_tile, _items
    if TILES:
        _actors, _motion, _tile_cut, _pending_tile, _items = [], None, None, [], set()
        _reset_logic()
        _index_rules(())
    elif _rt:
        _rt.__init__()


def _record(offset):
    with open(_DATA_FILE, "rb") as source:
        source.seek(offset)
        data = json.loads(a2b_base64(source.readline()[7:]))
        if "rules" in data:
            _room_tones(source, data["rules"])
        return data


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
    with open(_DATA_FILE,"rb") as source:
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


def _branch(node):
    test,value = node["test"],node["value"]
    counters,flags,bag = _outcome
    if test=="flag":
        return value in flags
    if test in ("has","lacks"):
        return (value in bag)==(test=="has")
    key,limit = value.split("=")
    if test=="stage":
        return counters.get("$"+key,0)==int(limit)
    number = (bag if test=="count" else counters).get(key,0)
    limit = int(limit)
    return number==limit if test=="equals" else number<limit if test=="below" else number>=limit


_previous_level = ""
_journal = ({}, "")


def _visit(vm, target, key=None):
    global _previous_level, _carry_next, _journal, _entry_carry
    global _choice, _since, _frame_time, _previous, _failed, _mode, _center_held, _held, ENTRY, GAME
    global _outcome, _flow_status, _screen
    retry = (_screen and _screen["kind"]=="level" and _failed and
             _screen.get("checkpoint") and target==LEVELS[_screen["scene"]])
    if not retry:
        _entry_carry = None
        if _screen and _screen["kind"]=="level":
            _flow_status = ""
    if _screen and _screen["kind"]=="sound":
        _audio_action(vm,"stopSound","")
    global _adventure_flags
    if _screen and "adventure" in _screen:
        _adventure_flags = list(adv_game.flags)
        _previous_level = _screen["scene"]
        _journal = ({},"")
        _outcome = ({},set(_adventure_flags),{key:1 for key in adv_game.items()})
        adv_stop(vm)
    elif _screen and _screen["kind"]=="level":
        items = _items if TILES else _inventory
        _previous_level = "" if _failed else (_screen["scene"] if TILES else _room)
        _journal = (dict(_objectives),_tracked)
        _outcome = (dict(_counters),set(_flags),{key:_quantity(items,key) for key in items})
        _level_stop(vm)
        if TILES:
            GAME = None
        if _engines:
            _release_engine()
        collect()
        _tracks.clear()
        _audio_clock.clear()
    _screen = _record(FLOW[target])
    while _screen["kind"] in ("music","stopMusic","branch"):
        port = 0
        if _screen["kind"]=="branch":
            port = 0 if _branch(_screen) else 1
        else:
            _audio_action(vm,_screen["kind"],_screen.get("clip",""))
        _screen = _record(FLOW[_screen["to"][port]])
    _choice = 0
    kind = _screen["kind"]
    _previous = vm.button if key is None else key
    if kind in ("exit","level"):
        _quiet(vm)
        _tracks.clear()
        _audio_clock.clear()
    if kind=="sound":
        _audio_action(vm,"sound",_screen["clip"])
        _screen["skip"] = False
        _screen["ms"] = ticks_diff(_audio_clock["sound"],ticks_ms())
    if kind=="exit":
        vm.back()
        return
    if kind in ("start","menu","over","exit"):
        _previous_level = ""
        _adventure_flags = []
    if kind=="level":
        _carry_next = _entry_carry
        if _previous_level and _previous_level!=_screen["scene"] and _screen.get("carry"):
            _carry_next = (_screen["carry"],_outcome,_journal[0],_journal[1])
        if _screen.get("checkpoint") and not retry:
            if _flow_status=="Resumed":
                _entry_carry = _carry_next
            else:
                _save_entry()
        if _engines and "adventure" not in _screen:
            _select_engine("map" in _screen)
        _journal = ({},"")
        _outcome = ({},set(),{})
        _failed = False
        if "adventure" in _screen:
            _story_carry()
            if not adv_start(vm, ADVENTURE_OFFSET, _screen["adventure"], _adventure_flags):
                vm.back()
        elif TILES:
            GAME = _record(_screen["map"])
            _level_start(vm, True)
            _mode = "walking"
            _center_held = True
            if GAME.get("goal")=="rules" and _goal_text():
                _notice(_goal_text())
            _trigger(vm,"start")
            _draw(vm)
        else:
            ENTRY = _screen["scene"]
            _level_start(vm)
            _held = True
    else:
        if kind!="sound":
            _screen_draw(vm.draw)
        _since = _frame_time = ticks_ms()


def start(vm):
    global _adventure_flags, _flow_status, _journal
    _journal, _flow_status = ({}, ""), ""
    _adventure_flags = []
    global _screen, _outcome, _previous_level, _carry_next
    _previous_level, _carry_next = "", None
    _outcome = ({},set(),{})
    _configure_display(vm.draw)
    _screen = None
    _visit(vm, _record(FLOW["start"])["to"][0])
    return True


def run(vm, key=None):
    global _choice, _previous, _frame_time
    if key is None:
        key = vm.button
    press = key != _previous
    _previous = key
    if key==BUTTON_BACK:
        vm.back()
        return
    kind = _screen["kind"]
    if kind!="level":
        _tick_audio(vm)
    confirm = press and key==BUTTON_CENTER
    if "adventure" in _screen:
        adv_run(vm,key)
        if adv_game.completed:
            _visit(vm,_screen["to"][0] or LEVELS[_screen["scene"]],key)
    elif kind=="level":
        done = _mode=="won" if TILES else bool(_ending)
        if done:
            _quiet(vm)
        if not done:
            _level_run(vm,key)
        elif confirm:
            level = LEVELS.get(_room) if not TILES else None
            node = _record(FLOW[level]) if level else _screen
            target = node["to"][1 if _failed else 0]
            _visit(vm,target or LEVELS[node["scene"]],key)
    elif kind in ("menu","over"):
        if confirm:
            dest = _screen["to"][_choice]
            if _screen.get("resume")==_choice+1:
                dest = _continue_route(dest)
            _visit(vm,dest,key)
        elif press and key in (BUTTON_UP,BUTTON_DOWN):
            _choice = (_choice+(1 if key==BUTTON_DOWN else -1)) % len(_screen["to"])
            _screen_draw(vm.draw,0,True)
    elif kind!="exit":
        now = ticks_ms()
        elapsed = ticks_diff(now,_since)
        if elapsed>=_screen["ms"] or (confirm and _screen.get("skip",True)):
            _visit(vm,_screen["to"][0],key)
        elif kind in ("credits","fade") and ticks_diff(now,_frame_time)>=40:
            _screen_draw(vm.draw,elapsed)
            _frame_time = now


def stop(vm):
    _quiet(vm)
    global _screen, GAME, _outcome, _journal, _adventure_flags, _carry_next, _entry_carry
    _entry_carry = None
    _journal, _adventure_flags, _carry_next = ({}, ""), [], None
    _outcome = None
    if _screen and "adventure" in _screen:
        adv_stop(vm)
    elif _screen and _screen["kind"]=="level":
        _level_stop(vm)
        if TILES:
            GAME = None
        if _engines:
            _release_engine()
    _screen = None
    _tracks.clear()
    _audio_clock.clear()
    collect()
