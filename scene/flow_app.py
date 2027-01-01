# Included only for projects with a saved Game Flow.
from gc import collect

_level_start, _level_run, _level_stop = start, run, stop
_screen = _outcome = None
_adventure_flags = []
_engines = globals().get("_engines")
_flow_status = ""
_protect_slot = False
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


def _flow_path(slot="flow"):
    suffix = "" if slot=="flow" else "."+slot
    return __file__.rsplit(".", 1)[0]+".flow"+suffix+".sav"


def _checkpoint_record():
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
        return [FLOW_ID, LEVELS[_screen["scene"]], _previous_level,
                list(_adventure_flags), counts, flags, bag, journal, tracked]
    except (OSError, ValueError, MemoryError):
        _flow_status = "Checkpoint failed"


def _continue_route(fallback,slot="flow"):
    global _flow_status, _previous_level, _adventure_flags, _outcome, _journal, _protect_slot
    # Failed Continue can follow the same wire as New Game. Do not let its
    # fallback level or later checkpoints overwrite the rejected save.
    _protect_slot = True
    _flow_status = "No compatible checkpoint"
    try:
        schema, node, source, story, counts, flags, bag, journal, tracked = _read_save(_flow_path(slot))
        if (schema != FLOW_ID or not isinstance(node, str) or node not in FLOW
                or not isinstance(source, str) or (source and source not in LEVELS and source not in globals().get("ROOMS", ()))
                or not isinstance(story, list) or not isinstance(flags, list)
                or not isinstance(tracked, str) or not isinstance(journal, dict)
                or not isinstance(bag, dict) or not isinstance(counts, dict)
                or any(not isinstance(s, str) or not s for s in story+flags)
                or any(type(v)!=int or not 1<=v<=999999 for v in bag.values())
                or any(type(v)!=int for v in counts.values())
                or any(not isinstance(v,str) for v in journal.values())):
            return fallback
        level = _flow_node(node)
        if not level.get("checkpoint"):
            return fallback
        carry = level.get("carry", "")
        names = [entry.strip() for entry in carry.split(",")]
        if (counts or flags or bag or journal or tracked) and (not source or source == level["scene"]):
            return fallback
        if (any("item:"+key not in names for key in bag)
                or any("flag:"+key not in names for key in flags)
                or any(("quest:"+key[1:] if key.startswith("$") else "counter:"+key) not in names for key in counts)
                or any("$"+key not in counts for key in journal)
                or (tracked and tracked not in journal)):
            return fallback
        _protect_slot = False
        _outcome = (counts, set(flags), bag)
        _journal = (journal, tracked)
        _previous_level, _adventure_flags = source, story
        _flow_status = "Resumed"
        return node
    except OSError as error:
        if error.args and error.args[0] == 2:
            _protect_slot = False
        return fallback
    except (ValueError, TypeError, KeyError, IndexError, MemoryError):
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


def _flow_header(source,tag=b"#@flow"):
    if source.read(len(tag))!=tag or source.read(1)!=b" ":
        raise ValueError("Incomplete Game Flow record")


def _flow_json(source):
    _flow_header(source)
    line = source.readline()
    if not line.endswith(b"\n"):
        raise ValueError("Incomplete Game Flow record")
    return json.loads(a2b_base64(line))


def _flow_stream(source):
    # A long run can leave enough total heap but no contiguous allocation
    # for the next map. Feed the JSON parser base64 groups on demand.
    import io
    class Record(getattr(io,"RawIOBase",io.IOBase)):
        def __init__(self):
            self.data = b""
            self.at = 0
            self.done = False
        def readinto(self,buf):
            if self.at==len(self.data):
                if self.done:
                    return 0
                chunk = source.read(256)
                end = chunk.find(b"\n")
                if end>=0:
                    self.done = True
                    chunk = chunk[:end]
                elif len(chunk)!=256:
                    raise ValueError("Incomplete Game Flow record")
                self.data = a2b_base64(chunk)
                self.at = 0
                if not self.data:
                    return 0
            if len(buf)==1:
                buf[0] = self.data[self.at]
                self.at += 1
                return 1
            count = min(len(buf),len(self.data)-self.at)
            buf[:count] = self.data[self.at:self.at+count]
            self.at += count
            return count
    _flow_header(source)
    return json.load(Record())


def _record(offset):
    with open(_DATA_FILE, "rb") as source:
        source.seek(offset)
        try:
            data = _flow_json(source)
        except MemoryError:
            collect()
            source.seek(offset)
            data = _flow_stream(source)
        if not isinstance(data, dict):
            raise ValueError("Invalid Game Flow record")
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


def _small_artwork(draw,source,x,y,side,rows):
    # A previous level can leave too little contiguous heap for a whole
    # encoded four-row strip. Each 256 base64 bytes give up to 192 pixels.
    for row in range(0,rows,4):
        _flow_header(source,b"#@img")
        size = side*min(4,rows-row)
        at = 0
        while at<size:
            count = min(192,size-at)
            pixels = a2b_base64(source.read(4*((count+2)//3)))
            if len(pixels)!=count:
                raise ValueError("Incomplete artwork strip")
            start = 0
            while start<count:
                width = min(count-start,side-at%side)
                draw.image_bytearray(Vector(x+at%side,y+row+at//side),Vector(width,1),pixels[start:start+width])
                start += width
                at += width
        if source.read(1)!=b"\n":
            raise ValueError("Invalid artwork strip")


def _artwork(draw,panel=None):
    # Automatic packages carry one source image. Keep only a strip and one resized row.
    source_side = _screen["side"]
    width,height = int(draw.size.x),int(draw.size.y)
    side = min(width,height)
    x,y = (width-side)//2,(height-side)//2
    pos = _screen["image"]
    rows = side
    if panel:
        x,y,side,pose = panel
        rows = side//2
        if pose:
            pos = _screen["second"]
    else:
        draw.fill_screen(0)
    with open(_DATA_FILE,"rb") as source:
        source.seek(pos)
        if source_side==side and not _levels:
            try:
                for row in range(0,rows,4):
                    # Avoid a byte-at-a-time readline on SD. Each record is
                    # the six-byte header, padded base64 and one newline.
                    height = min(4,rows-row)
                    size = 7+4*((side*height+2)//3)
                    pixels = a2b_base64(memoryview(source.read(size))[6:])
                    draw.image_bytearray(Vector(x,y+row),Vector(side,height),pixels)
                    del pixels
            except MemoryError:
                collect()
                source.seek(pos)
                _small_artwork(draw,source,x,y,side,rows)
            return
        pixels = bytearray(side*2 if _levels else side)
        if _levels:
            from array import array
            palette = array("H")
            for c in range(256):
                palette.append(_gray(((c>>5)*31//7<<11) | (((c>>2)&7)*9<<5) | ((c&3)*31//3)))
        strip = -1
        for row in range(rows):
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
    if "story" in _screen:
        # Stack two landscape frames in the ordinary square splash asset.
        # Read only the current half. The next level is still unloaded.
        side = max(0,min(w,2*(h-5*line-14)))
        y = top+line+6
        bottom = y+side//2
        gold = 0xffff if _mono else 0xff51
        if buttons_only:
            # Keep the last pose in the framebuffer while changing dialogue.
            draw.fill_rectangle(Vector(left,bottom+2),Vector(w,top+h-bottom-2),0x10e4)
        else:
            draw.fill_screen(0x10e4)
            if side and "image" in _screen:
                _artwork(draw,(left+(w-side)//2,y,side,elapsed//600%2))
            _caption(draw,_screen.get("title",""),top+3,gold)
            draw.fill_rectangle(Vector(left,bottom),Vector(w,2),gold)
        gap = max(0,(top+h-bottom-4*line)//5)
        pages = _screen["story"].split("\n\n")
        for i,text in enumerate(pages[_choice].split("\n")):
            _caption(draw,text,bottom+gap+i*(line+gap//2),0xffff if i else gold)
        label = "%d / %d"%(_choice+1,len(pages))
        if _screen.get("skip",True):
            label += "   Enter/J next   I skip"
        _caption(draw,label,top+h-line-3,0xffff if _mono else 0x86d7)
        draw.swap()
        return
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


def _branch(node, outcome=None):
    test,value = node["test"],node["value"]
    counters,flags,bag = _outcome if outcome is None else outcome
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


def _flow_node(target):
    if target not in FLOW:
        raise ValueError("Missing Game Flow destination")
    node = _record(FLOW[target])
    kind = node.get("kind")
    if kind == "level":
        scene = node.get("scene")
        if LEVELS.get(scene) != target or ("map" not in node and "adventure" not in node and scene not in globals().get("ROOMS", ())):
            raise ValueError("Missing Game Flow level")
    elif node.get("checkpoint") or kind not in ("menu","over","exit","sound","splash","credits","fade","music","stopMusic","branch","save","load","deleteSave","setSetting","deleteSetting","settingIs"):
        raise ValueError("Invalid Game Flow destination")
    return node


def _resolve(target, outcome, vm):
    global _flow_status
    # Check the whole automatic chain before retiring a playable level.
    audio = []
    slot,loaded = "flow",None
    for _ in range(len(FLOW)):
        node = _flow_node(target)
        kind = node["kind"]
        if kind == "branch":
            port = 0 if _branch(node, outcome) else 1
        elif kind in ("music","stopMusic"):
            audio.append((kind, node.get("clip","")))
            port = 0
        elif kind=="load":
            target = _continue_route(node["to"][0],node["value"])
            if _flow_status=="Resumed":
                loaded = (_outcome,_previous_level,_journal,_adventure_flags)
            continue
        elif kind=="save":
            slot,port = node["value"],0
        elif kind=="deleteSave":
            try:
                _delete_save(_flow_path(node["value"]))
                _flow_status = "Save deleted"
            except OSError:
                _flow_status = "Delete failed"
            port = 0
        elif kind=="settingIs":
            key,value = node["value"].split("=")
            port = 0 if _setting(key)==int(value) else 1
        elif kind in ("setSetting","deleteSetting"):
            _flow_status = "Settings saved" if _change_setting(vm,kind,node["value"]) else "Settings failed"
            port = 0
        else:
            return node, audio, slot, loaded
        if len(node.get("to", ())) <= port:
            raise ValueError("Missing Game Flow output")
        target = node["to"][port]
    raise ValueError("Game Flow cycle")


def _visit(vm, target, key=None):
    global _previous_level, _carry_next, _journal, _entry_carry
    global _choice, _since, _frame_time, _previous, _failed, _mode, _center_held, _held, ENTRY, GAME
    global _outcome, _flow_status, _screen
    outcome = _outcome
    if _screen and "adventure" in _screen:
        outcome = ({}, set(adv_game.flags), {name:1 for name in adv_game.items()})
    elif _screen and _screen["kind"]=="level":
        items = _items if TILES else _inventory
        outcome = (dict(_counters),set(_flags),{name:_quantity(items,name) for name in items})
    screen, audio, slot, loaded = _resolve(target, outcome, vm)
    _outcome = outcome
    retry = (_screen and _screen["kind"]=="level" and _failed and
             _screen.get("checkpoint") and target==LEVELS[_screen["scene"]])
    post = _motion.get("post") if retry and TILES and _motion else None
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
        adv_stop(vm)
    elif _screen and _screen["kind"]=="level":
        _previous_level = "" if _failed else (_screen["scene"] if TILES else _room)
        _journal = (dict(_objectives),_tracked)
        _level_stop(vm)
        _apply_idle(vm)
        if TILES:
            GAME = None
        collect()
        _tracks.clear()
        _audio_clock.clear()
    if loaded:
        _outcome,_previous_level,_journal,_adventure_flags = loaded
        _flow_status = "Resumed"
    _screen = screen
    for action, clip in audio:
        _audio_action(vm, action, clip)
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
        checkpoint = None
        if _screen.get("checkpoint") and not retry:
            if _flow_status=="Resumed":
                _entry_carry = _carry_next
            else:
                checkpoint = _checkpoint_record()
        if _engines and "adventure" not in _screen:
            _select_engine("map" in _screen)
        _journal = ({},"")
        _outcome = ({},set(),{})
        _failed = False
        if "adventure" in _screen:
            _story_carry()
            if not adv_start(vm, ADVENTURE_OFFSET, _screen["adventure"], _adventure_flags, _previous):
                vm.back()
                return
        elif TILES:
            GAME = _record(_screen["map"])
            _level_start(vm, True)
            if post:
                _retry_at(post)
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
        # A missing map or a failed first frame must not replace a good save.
        if checkpoint and not _protect_slot:
            try:
                _write_save(_flow_path(slot), checkpoint)
                _flow_status = "Saved"
            except (OSError, ValueError, MemoryError):
                _flow_status = "Checkpoint failed"
    else:
        if kind!="sound":
            _screen_draw(vm.draw)
        _since = _frame_time = ticks_ms()


def start(vm):
    global _adventure_flags, _flow_status, _journal, _protect_slot
    _protect_slot = False
    _journal, _flow_status = ({}, ""), ""
    _adventure_flags = []
    global _screen, _outcome, _previous_level, _carry_next
    _previous_level, _carry_next = "", None
    _outcome = ({},set(),{})
    _configure_display(vm.draw)
    _apply_idle(vm)
    _screen = None
    _visit(vm, _record(FLOW["start"])["to"][0])
    return True


def run(vm, key=None):
    global _choice, _previous, _frame_time, _protect_slot, _since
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
            if TILES and not confirm and _motion and "finale" in _motion:
                _tracks.pop("music",None)
                _tick_audio(vm)
                _finish_frame(vm)
            else:
                _quiet(vm)
        if not done:
            if "skipKey" in _screen:
                if key==_screen["skipKey"]:
                    key = -1
                else:
                    del _screen["skipKey"]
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
            elif kind=="menu":
                _protect_slot = False
            _visit(vm,dest,key)
        elif press and key in (BUTTON_UP,BUTTON_DOWN):
            _choice = (_choice+(1 if key==BUTTON_DOWN else -1)) % len(_screen["to"])
            _screen_draw(vm.draw,0,True)
    elif kind!="exit":
        now = ticks_ms()
        elapsed = ticks_diff(now,_since)
        if "story" in _screen:
            from picoware.system.buttons import BUTTON_I, BUTTON_J
            advance = press and _screen.get("skip",True) and key in (BUTTON_CENTER,BUTTON_J,BUTTON_I)
            if advance or elapsed>=_screen["ms"]:
                if (advance and key==BUTTON_I) or _choice>=_screen["story"].count("\n\n"):
                    _visit(vm,_screen["to"][0],key)
                    if _screen["kind"]=="level" and key>=0:
                        _screen["skipKey"] = key
                else:
                    _choice += 1
                    _screen_draw(vm.draw,0,True)
                    _since = ticks_ms()
            elif "image" in _screen and ticks_diff(now,_frame_time)>=600:
                _screen["pose"] = 1-_screen.get("pose",0)
                _screen_draw(vm.draw,600*_screen["pose"])
                _frame_time = now
        elif elapsed>=_screen["ms"] or (confirm and _screen.get("skip",True)):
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
    _screen = None
    _restore_power()
    _tracks.clear()
    _audio_clock.clear()
    collect()
