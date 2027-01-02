# Screen geometry comes from the live display, including custom firmware sizes.
_pico_tones = False
_beat = None
_tone = None
_mono = False
_levels = 0
_safe = (0, 0, 320, 320)
_board_inputs = None
_project_keys = {}
_sd_stream = False


_options = None
_idle_override = None


def _option_path():
    return __file__.rsplit(".",1)[0]+".settings"


def _settings():
    global _options
    if _options is None:
        _options = {}
        try:
            values = _read_save(_option_path())
            if type(values)==dict and len(values)<=64:
                for k,v in values.items():
                    if type(k)==str and type(v)==int and -999999<=v<=999999:
                        if k not in ("music","sound","lowPower") or v in (0,1):
                            _options[k] = v
        except (OSError,ValueError,MemoryError,NameError):
            pass
    return _options


def _setting(key):
    return _settings().get(key,1 if key in ("music","sound") else 0)


def _set_idle(vm,allowed):
    global _idle_override
    if hasattr(vm,"set_low_power_mode_allowed"):
        if _idle_override is None:
            prior = globals().get("_restore_idle")
            _idle_override = (vm.set_low_power_mode_allowed,
                              getattr(vm,"low_power_mode_allowed",True) if prior is None else prior)
        vm.set_low_power_mode_allowed(allowed)


def _restore_power():
    global _idle_override
    if _idle_override is not None:
        setter,previous = _idle_override
        _idle_override = None
        setter(bool(_setting("lowPower")) if globals().get("_polling") else previous)


def _apply_idle(vm):
    if not globals().get("_polling") and "lowPower" in _settings():
        _set_idle(vm,bool(_setting("lowPower")))


def _change_setting(vm,op,arg):
    global _options
    try:
        values = dict(_settings())
        key = arg.split("=")[0]
        if op=="deleteSetting":
            values.pop(key,None)
        else:
            value = int(arg.split("=")[1])
            if not -999999<=value<=999999 or (key in ("music","sound","lowPower") and value not in (0,1)):
                return False
            values[key] = value
        if values!=_options:
            if len(values)>64:
                return False
            _write_save(_option_path(),values)
            _options = values
        if key in ("music","sound") and not _setting(key):
            _quiet(vm,key)
        if key=="lowPower":
            _set_idle(vm,bool(_setting(key)))
        return True
    except (OSError,ValueError,MemoryError):
        return False


def _configure_display(draw):
    global _safe, _mono, _levels, _pico_tones, _project_keys, _sd_stream
    import picoware_boards as boards
    # A PSRAM-capable board may still be running with only internal RAM.
    # Use the actual MicroPython heap, without initializing a PSRAM allocator.
    _sd_stream = not getattr(boards, "BOARD_HAS_PSRAM", False)
    if not _sd_stream:
        from gc import mem_free
        _sd_stream = mem_free() < 512*1024
    w, h = int(draw.size.x), int(draw.size.y)
    if TARGET_SIZE and (w, h) != TARGET_SIZE:
        raise ValueError("Game needs %dx%d. Rebuild with Automatic for this screen." % TARGET_SIZE)
    _project_keys = _board_inputs(boards.BOARD_ID) if _board_inputs else {}
    _pico_tones = boards.BOARD_ID == 3
    board = boards.BOARD_ID if TARGET_BOARD < 0 else TARGET_BOARD
    # Flipper Zero and POOM always use their one-bit displays.
    _levels = 2 if board in (12,17) else TARGET_GRAYS
    _mono = _levels==2
    # CrowPanel Watch is reported as rectangular by older simulators.
    x, y = (w*15//100, h*15//100) if board==19 or boards.is_circular(board) else (0, 0)
    _safe = (x, y, w-2*x, h-2*y)


def _fit_text(draw, text, width):
    if int(draw.len(text)) <= width:
        return text
    left, right = 0, len(text)
    while left < right:
        middle = (left+right+1)//2
        if int(draw.len(text[:middle]+"..")) <= width:
            left = middle
        else:
            right = middle-1
    return text[:left]+".."


def _gray(rgb):
    # qGray weights, unpacked from RGB565. Preserve black and white exactly.
    light = ((rgb>>11)*255//31*11+((rgb>>5)&63)*255//63*16+(rgb&31)*255//31*5)//32
    shade = (light*(_levels-1)+127)//255
    v = shade*255//(_levels-1)
    return ((v>>3)<<11) | ((v>>2)<<5) | (v>>3)


class _DisplayInk:
    # Convert generated artwork and UI without mutating assets or the system palette.
    def __init__(self, draw):
        self.raw = draw
        self.size = draw.size
        self.swap = draw.swap
        self.len = draw.len
        self.image_bytearray = draw.image_bytearray

    def fill_screen(self, color):
        self.raw.fill_screen(_gray(color))

    def fill_rectangle(self, pos, size, color):
        self.raw.fill_rectangle(pos,size,_gray(color))

    def text(self, pos, text, color):
        self.raw.text(pos,text,_gray(color))

    def line(self, a, b, color):
        self.raw.line(a,b,_gray(color))

    def fill_triangle(self, a, b, c, color):
        self.raw.fill_triangle(a,b,c,_gray(color))


# Execute the same validated rows as the desktop rule editor.
_counters, _timers, _quantities, _solid = {}, {}, {}, {}
_flags, _zones, _invisible, _disabled = set(), set(), set(), set()
_dialogue, _checkpoint, _restored, _random = [], None, False, 1
_hp = _max_hp = 100
_hud = {}
_objectives = {}
_tracked = ""
_carry_next = None


def _track(name):
    global _tracked
    _tracked = name if name in _objectives else min(_objectives) if _objectives else ""
    if _tracked:
        _hud["Objective"] = "Objective|text|"+_objectives[_tracked]+"|4|28"
    else:
        _hud.pop("Objective",None)


def _inherit(items):
    global _carry_next
    if not _carry_next:
        return
    entries,(counts,flags,bag),journal,tracked = _carry_next
    _carry_next = None
    for entry in entries.split(","):
        if not entry:
            continue
        kind,name = entry.strip().split(":")
        if kind=="item" and name in bag:
            _give(items,name,bag[name])
        if kind=="flag" and name in flags:
            _flags.add(name)
        if kind=="counter" and name in counts:
            _counters[name] = counts[name]
        if kind=="quest" and "$"+name in counts:
            _counters["$"+name] = counts["$"+name]
            if name in journal:
                _objectives[name] = journal[name]
    if _objectives:
        _track(tracked)

_music = ""
_tracks = {}
# Logical audio state also advances on silent devices. Hardware tones may
# interrupt each other, but animation and reward rules use the game clock.
_audio_clock = {}
_mix = {}
_fx_until = {}
_original_volume = None


def _begin_music(value, once=False, paused=False, track=None):
    global _music
    for key in ("queued","marker","fade","gain"):
        _mix.pop(key,None)
    _music = value
    _tracks.pop("music", None)
    _audio_clock.pop("music", None)
    if value:
        prepared = _beat and _beat["shifted"] and _beat.get("prepared")
        if prepared and prepared[0]==value:
            track = prepared[1]
            track[3] = ticks_ms()
            _beat["prepared"] = None
        elif track is None:
            track = _track_data(value)
        _tracks["music"] = track
        _audio_clock["music"] = [track[3], 0, track[0], len(track[1]) if track[0] else track[4], once, paused]

_bindings, _down = {}, None
_sensors = _rt = _profile = _tile_cut = None
_visits = {}
_remember = False


def _leave_room():
    global _down, _profile, _remember, _beat
    _restore_power()
    _beat = None
    _remember = False
    _profile = None
    _down = None
    _bindings.clear()
    _timers.clear()
    _zones.clear()
    _invisible.clear()
    _disabled.clear()
    _solid.clear()
    for key in list(_counters):
        if key.startswith("local.") or key.startswith("@"):
            del _counters[key]
    for key in list(_flags):
        if key.startswith("local.") or key.startswith("@"):
            _flags.discard(key)


def _reset_logic():
    global _checkpoint, _restored, _random, _hp, _max_hp, _music
    _hp = _max_hp = 100
    global _tracked
    _tracked = ""
    _objectives.clear()
    _visits.clear()
    _hud.clear()
    _music = ""
    _mix.clear()
    _fx_until.clear()
    _tracks.clear()
    _audio_clock.clear()
    _flags.clear()
    _counters.clear()
    _quantities.clear()
    _dialogue.clear()
    _leave_room()
    _checkpoint, _restored, _random = None, False, ticks_ms() & 65535


def _roll(limit):
    global _random
    _random = (_random*25173+13849) & 65535
    return (_random*limit) >> 16


def _quantity(items, name):
    return _quantities.get(name, 1) if name in items else 0


def _give(items, name, count=1):
    number = min(999999, _quantity(items, name)+count)
    if number > 0:
        items.add(name)
        _quantities[name] = number
    else:
        items.discard(name)
        _quantities.pop(name, None)


# Keep original row numbers for profiling. Do not retain the previous room.
_indexed_rows = None
_by_trigger = {}
_function_signatures = {}
_zone_rows = []


def _index_rules(rows):
    global _indexed_rows
    _indexed_rows = None
    _by_trigger.clear()
    _function_signatures.clear()
    _zone_rows.clear()
    if len(rows)<24:
        return
    _indexed_rows = rows
    for i,row in enumerate(rows):
        event = row[0]
        if event not in _by_trigger:
            _by_trigger[event] = []
        _by_trigger[event].append(i)
        if event.startswith("function:") and "|" in event:
            _function_signatures[event.split("|",1)[0][9:]] = event
        if event.startswith(("enter:","leave:")):
            if len(_by_trigger[event])==1:
                _zone_rows.append(_zone_bounds(event))


def _zone_bounds(event):
    name = event[6:]
    a,b,w,h = map(float,name.split(","))
    return event,name,a,b,a+w,b+h


def _zone_events(rows, x, z, flight=None):
    global _zones
    if rows is _indexed_rows:
        bounds = _zone_rows
        if not bounds:
            return ()
    else:
        bounds = (_zone_bounds(row[0]) for row in rows if row[0].startswith(("enter:","leave:")))
    events, inside = [], set()
    for event,name,a,b,right,bottom in bounds:
        if flight and flight[0]<=a and flight[1]<=b and right<=flight[0]+flight[2] and bottom<=flight[1]+flight[3]:
            hit = a <= x-flight[4] < right and b <= z-flight[5] < bottom
        else:
            hit = a <= x < right and b <= z < bottom
        if hit:
            inside.add(name)
        if hit != (name in _zones) and hit == event.startswith("enter:") and event not in events:
            events.append(event)
    _zones = inside
    return events


def _choose(vm, button, confirm):
    global _answer
    if button in (BUTTON_UP, BUTTON_LEFT):
        _answer = (_answer-1) % (len(_dialogue)-2)
    elif button in (BUTTON_DOWN, BUTTON_RIGHT):
        _answer = (_answer+1) % (len(_dialogue)-2)
    elif confirm:
        event = "choice:" + _dialogue[0] + "=" + str(_answer+1)
        _dialogue.clear()
        elapsed = ticks_diff(ticks_ms(), _asked)
        for name in _timers:
            deadline, interval = _timers[name]
            _timers[name] = (ticks_add(deadline,elapsed), interval)
        _resume(elapsed)
        _trigger(vm, event)
    else:
        return False
    return True


def _draw_dialogue(draw):
    if not _dialogue:
        return
    x, y, w, h = _safe
    count = len(_dialogue)-2
    row = min(38, (h-4)//(count+1))
    top = y+(h-(count+1)*row)//2
    draw.fill_rectangle(Vector(x,top), Vector(w,(count+1)*row), 0x10e4)
    draw.text(Vector(x+4,top+2), _fit_text(draw,_dialogue[1],w-8), 0xffff)
    for i in range(count):
        line = top+(i+1)*row
        if i == _answer:
            draw.fill_rectangle(Vector(x+2,line),Vector(w-4,row),0xffff if _mono else 0x2410)
        color = (0 if _mono else 0xff51) if i==_answer else 0xffff
        draw.text(Vector(x+4,line+2), _fit_text(draw,_dialogue[i+2],w-8), color)


def _notice(text):
    global _message, _deadline
    _message, _deadline = text, ticks_add(ticks_ms(),2500)


def _progress(vm, action, slot, items):
    global _tracked
    global _checkpoint, _restored, _hp, _max_hp, _music, _remember
    from gc import collect
    collect()
    try:
        if slot:
            # Keep existing save slots when upgrading a .py game to bytecode.
            path = __file__.rsplit(".", 1)[0]+".py."+slot+".sav"
        if action=="deleteSave":
            _delete_save(path)
            _notice("Save deleted")
            return
        if action in ("checkpoint", "save"):
            now = ticks_ms()
            timers = {k:[max(1,ticks_diff(v[0],now)),v[1]] for k,v in _timers.items()}
            data = dict(version=1, objectives=dict(_objectives), tracked=_tracked, visits=dict(_visits), remember=_remember, bindings=dict(_bindings), hp=_hp, maximum=_max_hp, hud=dict(_hud), roomMusic=_mix.get("keep",-1), music=_music, musicMode=_audio_clock["music"][4:] if "music" in _audio_clock else [False,False], game=_game_id(), level=_capture(), seed=_random, timers=timers,
                        counters=dict(_counters) if action=="checkpoint" else _counters,
                        flags=list(_flags), zones=list(_zones),
                        bag={k:_quantity(items,k) for k in items}, hidden=list(_invisible),
                        disabled=list(_disabled), solid=list(_solid.items()))
            if action=="checkpoint":
                _checkpoint = data
                _notice("Checkpoint set")
            else:
                _write_save(path, data)
                _notice("Game saved")
            return
        data = _checkpoint if action=="respawn" else _read_save(path)
        if not data or data["version"]!=1 or data["game"]!=_game_id():
            raise ValueError()
        seed = data["seed"]
        if type(seed)!=int or not 0<=seed<=65535:
            raise ValueError()
        # A disk load owns its decoded dictionary. Keep checkpoints independent
        # so live changes cannot alter the next respawn.
        counts = data["counters"]
        if action=="respawn":
            counts = dict(counts)
        bag = data["bag"]
        if (any(type(v)!=int for v in counts.values())
                or any(type(v)!=int or not 1<=v<=999999 for v in bag.values())):
            raise ValueError()
        solid = {}
        for k,v in data["solid"]:
            if type(k)!=int or type(v)!=bool:
                raise ValueError()
            solid[k] = v
        values = []
        for field in ("flags","zones","hidden","disabled"):
            seq = data[field]
            kind = str if field in ("flags","zones") else int
            if type(seq)!=list or any(type(v)!=kind for v in seq):
                raise ValueError()
            values.append(set(seq))
        timers = data["timers"]
        for k, (remaining, interval) in timers.items():
            if k.startswith("@"):
                owner,event = k[1:].split(".",1)
                if not event or int(owner)<0:
                    raise ValueError()
            if type(remaining)!=int or type(interval)!=int or not (1<=remaining<=3600000 and 0<=interval<=3600000):
                raise ValueError()
        maximum = max(1,min(9999,int(data.get("maximum",100))))
        hp = max(0,min(maximum,int(data.get("hp",100))))
        widgets = data.get("hud",{})
        for widget in widgets.values():
            label,kind,key,x,y = widget.split("|")
            int(x),int(y)
        # A bad optional field must not leave the player in a new room
        # with the previous inventory, bindings or timers.
        visits = data.get("visits",{})
        bindings = data.get("bindings",{})
        objectives = data.get("objectives",{})
        tracked = data.get("tracked","")
        remember = data.get("remember",False)
        keep = data.get("roomMusic",-1)
        mode = data.get("musicMode",[False,False])
        music = data.get("music","")
        if (type(remember)!=bool or type(tracked)!=str or type(music)!=str
                or type(keep)!=int or keep not in (-1,0,1)
                or type(mode)!=list or len(mode)!=2 or any(type(v)!=bool for v in mode)
                or any(type(v)!=str for v in bindings.values())
                or any(type(v)!=str for v in objectives.values())
                or any(type(v)!=dict or "dynamic" not in v for v in visits.values())):
            raise ValueError()
        track = _track_data(music) if music else None
        _restore(data["level"],vm)
        _visits.clear()
        _visits.update(visits)
        _remember = remember
        _bindings.clear()
        _bindings.update(bindings)
        _hp, _max_hp, _music = hp,maximum,music
        _hud.clear()
        _hud.update(widgets)
        _objectives.clear()
        _objectives.update(objectives)
        _tracked = tracked
        _quiet(vm)
        _mix.clear()
        _fx_until.clear()
        _mix["keep"] = keep
        _tracks.clear()
        _audio_clock.clear()
        if music:
            _begin_music(music, mode[0], mode[1], track)
        _reset_after_load(items, seed, counts, bag, solid, values)
        now = ticks_ms()
        for k, (remaining, interval) in timers.items():
            _timers[k] = (ticks_add(now, remaining),interval)
        _restored = True
        _notice("Respawned" if action=="respawn" else "Game loaded")
    except MemoryError:
        _notice("Out of memory")
    except (OSError, ValueError, KeyError, TypeError, IndexError, AttributeError, OverflowError):
        _notice("Delete failed" if action=="deleteSave" else "Save failed" if action=="save" else
                "No checkpoint" if action=="respawn" else "No compatible save")


def _reset_after_load(items, seed, counts, bag, solid, values):
    global _random, _flags, _zones, _invisible, _disabled, _counters
    _random = seed
    _timers.clear()
    _flags, _zones, _invisible, _disabled = values
    _solid.clear()
    _solid.update(solid)
    _counters = counts
    items.clear()
    _quantities.clear()
    for name in bag:
        _give(items, name, bag[name])




def _cut_cues(vm,name,cues,before,at,skip):
    if not skip:
        for t,op,value in cues:
            if before<t<=at:
                if op=="message":
                    _notice(value)
                else:
                    _audio_action(vm,op,_rule_operand(op,value,None))
                    if op=="sound":
                        key = name+"Sounds"
                        _counters[key] = _counters.get(key,0)+1


def _complete_cut(vm,name,skip,delay):
    # Freeze gameplay timers during the sequence, including an early skip.
    for key,(when,interval) in _timers.items():
        _timers[key] = (ticks_add(when,delay),interval)
    _counters[name+"Skipped"] = int(skip)
    _trigger(vm,"signal:"+name+"Done")


def _advance_audio_clock(vm):
    now = ticks_ms()
    events = []
    end = _audio_clock.get("sound")
    if end is not None and ticks_diff(now,end)>=0:
        del _audio_clock["sound"]
        _mix.pop("active",None)
        _mix.pop("priority",None)
        if "sound" in _tracks:
            del _tracks["sound"]
            _quiet(vm,"sound")
        events.append("fxEnd")
    music = _audio_clock.get("music")
    if music and not music[5]:
        last, elapsed, step, count, once, paused = music
        length = step*count if step else _tracks["music"][5]
        quarter = step*4000 if step else count
        delta = max(0,ticks_diff(now,last))
        fade = _mix.get("fade")
        faded = False
        if fade:
            left, duration, initial, target = fade
            if not target:
                delta = min(delta,left)
            left = max(0,left-delta)
            fade[0] = left
            _mix["gain"] = (initial*left+target*(duration-left))//duration
            if _tone and _tone[0]=="music":
                _gain(vm,_mix["gain"])
            if not left:
                del _mix["fade"]
                faded = not target
        end = elapsed+delta
        if once:
            end = min(end,length)
        before, after = elapsed*1000//quarter, end*1000//quarter
        bar = before-before%4+4
        queued = _mix.get("queued","")
        change = queued and after>=bar
        last_beat = bar if change else after
        for beat in range(before+1,last_beat+1):
            if len(events)>=16:
                break
            events.append("musicBeat")
            if beat%4==0:
                events.append("musicBar")
        if "marker" in _mix:
            _mix["marker"] -= last_beat-before
            if _mix["marker"]<=0:
                del _mix["marker"]
                events.append("musicCue")
        music[0], music[1] = now, end%(length*16) if step else end
        finished = once and end==length
        if finished:
            events.append("musicEnd")
        if change or finished or faded:
            _quiet(vm,"music")
            _begin_music(queued)
            if queued:
                _tick_audio(vm)
    if _tile_cut or (_rt and getattr(_rt,"cut",None)):
        return bool(events)
    for event in events:
        _trigger(vm,event)
        if _ending or _dialogue or _restored or (_rt and _rt.panel):
            break
    return bool(events)


def _tick_timers(vm):
    changed = bool(_audio_clock) and _advance_audio_clock(vm)
    if changed and (_ending or _dialogue or _restored or (_rt and _rt.panel)):
        return True
    if not _timers:
        return changed
    now = ticks_ms()
    due = None
    for name in _timers:
        delta = ticks_diff(_timers[name][0], now)
        if delta <= 0:
            if due is None:
                due = []
            due.append((delta, name))
    if due is None:
        return changed
    due.sort()
    for _, name in due:
        if name not in _timers:
            continue
        deadline, interval = _timers[name]
        late = ticks_diff(now, deadline)
        if late < 0:
            continue  # replaced by an earlier event
        if interval:
            _timers[name] = (ticks_add(now, interval - late % interval), interval)
        else:
            del _timers[name]
        if name.startswith("@"):
            owner,event = name[1:].split(".",1)
            _trigger(vm,"timer:"+event,int(owner))
        else:
            _trigger(vm, "timer:" + name)
        if _ending or _dialogue or _restored or (_rt and _rt.panel):
            break
    return bool(due)


def _scoped(key,i):
    return "@%d."%i+key[5:] if i is not None and key.startswith("self.") else key


def _timer_key(name,instance):
    return name if instance is None else "@%d."%instance+name


def _matches(test, value, score, items, arena, instance=None, args=None):
    if test=="stage":
        key,stage = value.split("=")
        return _counters.get("$"+key,0)==int(stage)
    if test=="inState":
        return bool(_rt and instance in _rt.machines and _rt.machines[instance][1]==value)
    if test=="compare":
        return _expression(value,True,instance,args)
    if test=="once":
        return not _counters.get(_scoped(value,instance),0)
    if test=="cooldown":
        return _timer_key(value.split("=")[0],instance) not in _timers
    if test=="always":
        return True
    if test=="healthBelow":
        return _hp<int(value)
    if test=="flag":
        return value in _flags
    if test=="chance":
        return _roll(100)<int(value)
    if test=="count":
        name, amount = value.split("=")
        return _quantity(items,name)>=int(amount)
    if test=="musicPlaying":
        return "music" in _audio_clock and not _audio_clock["music"][5]
    if test=="fxPlaying":
        return "sound" in _audio_clock
    if test=="running":
        return _timer_key(value,instance) in _timers or value in _timers
    if test=="has":
        return value in items
    if test=="lacks":
        return value not in items
    if test=="score":
        return score==int(value)
    if test=="shield":
        return arena is not None and arena.shield==int(value)
    if test=="chain":
        passed = None
        cooldowns = None
        for join, op, arg in value:
            result = _matches(op, arg, score, items, arena,instance,args)
            if join.endswith("NOT"):
                result = not result
            elif op=="cooldown" and result and not (passed and join.startswith("OR")):
                if cooldowns is None:
                    cooldowns = []
                cooldowns.append(arg)
            if passed is None:
                passed = result
            elif join.startswith("OR"):
                passed = passed or result
            else:
                passed = passed and result
            if not passed:
                cooldowns = None
        if cooldowns:
            for timer in cooldowns:
                _arm_cooldown(timer,instance)
        return passed
    name, number = value.split("=")
    count, limit = _counters.get(_scoped(name,instance), 0), int(number)
    if test=="equals":
        return count==limit
    return count>=limit if test=="atleast" else count<limit


def _arm_cooldown(value,instance):
    name,ms = value.split("=")
    _timers[_timer_key(name,instance)] = (ticks_add(ticks_ms(),int(ms)),0)


def _enqueue(events, budget, event):
    if len(events)<budget[1]:
        events.append(event)
    else:
        budget[2] = False  # drain accepted work before reporting overflow


def _rules(vm, trigger, rows, score, items, arena=None, instance=None):
    global _restored, _ending, _failed, _dialogue, _asked, _answer
    _restored = False
    if _dialogue or (_rt and _rt.panel):
        return False
    events = [trigger]
    if _rt and instance is not None and trigger.startswith(("contact:","collision:","object:")):
        name = "touch" if trigger.startswith("contact:") else "hit" if trigger.startswith("collision:") else "use"
        fn = _rt.transition(instance,name)
        if fn:
            events.insert(0,"function:"+fn)
    allowed = True
    # Ask stops its call chain, but earlier events still run before the pause.
    initial = len(events)-1
    question = None
    budget = [32,len(events)+32,True,None]
    for n,event in enumerate(events):
        if n==initial and question is not None:
            continue
        result = _dispatch(vm,event,rows,score,items,arena,events,instance,budget)
        if result is False:
            if budget[3] is None:
                return False
            if question is None:
                question = budget[3]
            else:
                _notice("Question already pending")
            budget[3] = None
        if result is None:
            allowed = False
    if question is not None:
        _dialogue, _answer, _asked = question.split("|"), 0, ticks_ms()
        return False
    if not _hp and not _ending:
        _ending, _failed = "Game over", True
        _timers.clear()
        return False
    return allowed and budget[2]


def _call(vm,arg,rows,score,items,arena,events,instance,budget,args):
    budget[0] -= 1
    if not budget[0]:
        return False
    if "|" not in arg:
        if _dispatch(vm,"function:"+arg,rows,score,items,arena,events,instance,budget) is False:
            return False
    else:
        name,values,target = arg.split("|")
        if rows is _indexed_rows:
            signature = _function_signatures[name]
        else:
            head = "function:"+name+"|"
            signature = next(r[0] for r in rows if r[0].startswith(head))
        params = {}
        for spec,expr in zip(signature.split("|")[1].split(","),values.split(",")):
            key,kind = spec.split(":")
            if kind=="item":
                params[key] = args[expr[4:]] if expr.startswith("arg.") else expr[5:]
                continue
            if kind in ("music","fx"):
                params[key] = args[expr[4:]] if expr.startswith("arg.") else expr.split("@",1)[1].replace("@","|").replace(".",",")
                continue
            value = _expression(expr,False,instance,args)
            params[key] = int(value!=0) if kind=="bool" else value
        result = _dispatch(vm,signature,rows,score,items,arena,events,instance,budget,params)
        if result is False:
            return False
        _counters[_scoped(target,instance)] = int(result!=0) if signature.endswith("|bool") else result
    return True


_AUDIO_ACTIONS = ("music","musicOnce","stopMusic","pauseMusic","resumeMusic","stopSound","sound","soundIdle",
                  "queueMusic","keepMusic","musicMarker","fadeIn","fadeOut","fxPriority","fxRepeat","fxCooldown")


def _audio_action(vm, action, arg, trigger=""):
    if action=="queueMusic" and _music:
        _mix["queued"] = arg
    elif action=="keepMusic":
        _mix["keep"] = int(arg=="on")
    elif action=="musicMarker":
        if _music:
            _mix["marker"] = int(arg)
    elif action in ("fxPriority","fxCooldown","fxRepeat"):
        _mix[action] = arg
    elif action in ("fadeIn","fadeOut"):
        if _music:
            level = 0 if action=="fadeIn" else _mix.get("gain",100)
            _mix["gain"] = level
            _mix["fade"] = [int(arg),int(arg),level,100 if action=="fadeIn" else 0]
            if _tone and _tone[0]=="music":
                _gain(vm,level)
    elif action in ("music","musicOnce","queueMusic","stopMusic"):
        if (trigger=="start" and _mix.get("keep")==1 and arg and arg==_music
                and "music" in _audio_clock and _audio_clock["music"][4]==(action=="musicOnce")):
            return
        _quiet(vm,"music")
        _begin_music(arg,action=="musicOnce")
        if arg:
            # Establish the shift origin before the first note is played.
            # Score and chart use the same deadline even on a late poll.
            if _beat and trigger=="signal:Shift" and _beat["shifted"]:
                _audio_clock["music"][0] = ticks_add(_beat["start"],_beat_time(GAME["beatmap"]["shift"]))
            _tick_audio(vm)
    elif action in ("pauseMusic","resumeMusic"):
        music = _audio_clock.get("music")
        if music and music[5] != (action=="pauseMusic"):
            _quiet(vm,"music")
            music[0],music[5] = ticks_ms(),action=="pauseMusic"
            if not music[2]:
                _tracks["music"][2] = 0
    elif action=="stopSound":
        for key in ("active","priority","fxPriority","fxCooldown","fxRepeat"):
            _mix.pop(key,None)
        _quiet(vm,"sound")
        _tracks.pop("sound",None)
        _audio_clock.pop("sound",None)
        if "music" in _tracks and not _tracks["music"][0]:
            _tracks["music"][3] = None
    elif action in ("sound","soundIdle"):
        now = ticks_ms()
        priority = int(_mix.pop("fxPriority",0))
        cooldown = int(_mix.pop("fxCooldown",0))
        ignore = _mix.pop("fxRepeat","")=="ignore"
        for key in list(_fx_until):
            if ticks_diff(now,_fx_until[key])>=0:
                del _fx_until[key]
        busy = "sound" in _audio_clock and ticks_diff(now,_audio_clock["sound"])<0
        if arg in _fx_until or (busy and (action=="soundIdle" or priority<_mix.get("priority",0)
                or (ignore and arg==_mix.get("active")))):
            return "fxSkipped"
        _mix["priority"], _mix["active"] = priority,arg
        if cooldown:
            _fx_until[arg] = ticks_add(now,cooldown)
        _quiet(vm)
        if "music" in _tracks and not _tracks["music"][0]:
            _tracks["music"][2] = 0
        track = _track_data(arg)
        _tracks["sound"] = track
        _audio_clock["sound"] = ticks_add(track[3],track[0]*len(track[1]) if track[0] else track[5])
        _tick_audio(vm)
        if busy:
            return "fxInterrupted"


def _advance_quest(arg,items):
    name,previous,stage,label,item = arg.split("|")
    key = "$"+name
    if _counters.get(key,0)==int(previous):
        _counters[key] = int(stage)
        if label=="-":
            _objectives.pop(name,None)
        else:
            _objectives[name] = label
        _track(_tracked)
        if item!="-":
            _give(items,item)


def _strike(i,params,items,events,budget):
    maximum,damage,drop,signal = params.split(",")
    key = "@"+str(i)+".$hp"
    hp = _counters.get(key,int(maximum))
    if hp>0:
        _counters[key] = max(0,hp-int(damage))
        if _sensors:
            _notify_prop("damage",i)
        if not _counters[key]:
            if _sensors:
                _notify_prop("defeat",i)
            _actor("destroy",i,"")
            if drop!="-":
                _give(items,drop)
            if signal!="-":
                _enqueue(events,budget,"signal:"+signal)


def _rule_operand(action, arg, instance):
    # Clip offsets and prop indices are both integers, including offset zero.
    if type(arg)==int:
        if action in ("music","musicOnce","queueMusic","sound","soundIdle"):
            with open(_DATA_FILE,"rb") as source:
                return _read_tone(source,arg)
        if instance is not None and arg==_copies.get(instance,instance):
            return instance
    return arg


def _inventory_action(action,arg,items,args):
    parts = arg.split("|")
    name, number = parts[0].split("=")
    if action=="grant" and number.startswith("arg."):
        name,count = args[name[4:]],args[number[4:]]
        if not 1<=count<=9999:
            return True
    else:
        count = int(number)
    if action=="grant":
        _give(items,name,count)
    elif _quantity(items,name)<count:
        _notice("Need "+parts[0])
        return False
    else:
        _give(items,name,-count)
        if action=="trade":
            name, number = parts[1].split("=")
            _give(items,name,int(number))
    return True


def _option_action(vm,action,arg):
    if action=="lowPower":
        _set_idle(vm,arg=="on")
    elif action=="getSetting":
        _counters[arg] = _setting(arg)
    elif not _change_setting(vm,action,arg):
        _notice("Settings failed")


def _bind_button(arg):
    name,key = arg.split("=")
    for k in list(_bindings):
        if _bindings[k]==name:
            del _bindings[k]
    _bindings[key] = name


def _dispatch(vm, trigger, rows, score, items, arena, events, instance, budget, args=None):
    global _hp, _max_hp, _music, _profile, _remember
    global _ending, _failed, _random
    allowed = True
    admitted = None
    if _sensors:
        if trigger in ("start","revisit"):
            _notify_prop(trigger)
        elif trigger.startswith(("timer:","signal:")):
            kind,name = trigger.split(":",1)
            _notify_prop(kind,instance if kind=="timer" else None,name)
    indices = _by_trigger.get(trigger,()) if rows is _indexed_rows else range(len(rows))
    matched = False
    for index in indices:
        row = rows[index]
        if trigger != row[0]:
            continue
        matched = True
        gate = None
        if row[1]=="once":
            gate = _scoped(row[2],instance)
        elif row[1]=="chain" and row[2][-1][1]=="once":
            gate = _scoped(row[2][-1][2],instance)
        if gate and admitted and admitted.get(gate)==row[2]:
            action, arg = row[3], row[4]
        elif _matches(row[1], row[2], score, items, arena,instance,args):
            if gate:
                _counters[gate] = 1
                if admitted is None:
                    admitted = {}
                admitted[gate] = row[2]
            if row[1]=="cooldown":
                _arm_cooldown(row[2],instance)
            action, arg = row[3], row[4]
        else:
            if trigger.startswith("object:"):
                allowed = None  # veto this prop's built-in event
            if len(row)!=7:
                continue
            action, arg = row[5], row[6]
        arg = _rule_operand(action,arg,instance)
        profile = _profile
        if profile:
            started = ticks_us()
        try:
            if action in ("machine","box","avatar","notify","invoke"):
                i,param = arg
                if instance is not None and _copies.get(instance,instance)==i:
                    i = instance
                fn = _rt.attach(action,i,param)
                if fn:
                    budget[0] -= 1
                    if not budget[0] or _dispatch(vm,"function:"+fn,rows,score,items,arena,events,i,budget) is False:
                        return False
            elif action=="quest":
                _advance_quest(arg,items)
            elif action=="trackQuest":
                if arg in _objectives:
                    _track(arg)
            elif action=="remember":
                _remember = True
            elif action=="cutscene":
                _start_cut(arg)
            elif action=="cameraPath":
                _rt.start_camera(arg)
            elif action in ("lowPower","getSetting","setSetting","deleteSetting"):
                _option_action(vm,action,arg)
            elif action=="profile":
                _profile = _Profile() if arg=="on" else None
            elif action in ("body","leap","rig","particles","panel"):
                _rt.command(action,arg)
                if action=="panel":
                    return False
            elif action=="bind":
                _bind_button(arg)
            elif action=="return":
                return _expression(arg,False,instance,args)
            elif action=="call":
                if not _call(vm,arg,rows,score,items,arena,events,instance,budget,args):
                    return False
            elif action=="calc":
                name,expression = arg.split("=")
                _counters[_scoped(name,instance)] = _expression(expression,False,instance,args)
            elif action in ("gravity","velocity","acceleration","friction","jump","retryPost","travelPercent","parallax","stomp","stun","projectile","zoom","pan","flight","shake","cameraFollow","animation","pose"):
                _motion_command(action,arg)
            elif action=="health":
                _max_hp = _hp = int(arg)
            elif action in ("hurtPlayer","recover"):
                before = _hp
                _hp = max(0,min(_max_hp,_hp+(1 if action=="recover" else -1)*int(arg)))
                if _hp!=before:
                    _enqueue(events,budget,"death" if not _hp else "hurt" if _hp<before else "healed")
            elif action=="hud":
                _hud[arg.split("|")[0]] = arg
            elif action=="clearHud":
                _hud.pop(arg,None)
            elif action in _AUDIO_ACTIONS:
                outcome = _audio_action(vm, action, args[arg[4:]] if arg.startswith("arg.") else arg,trigger)
                if outcome:
                    _enqueue(events,budget,outcome)
            elif action in ("lob","strike","guard","timeline","navigate","route","move","rotate","patrol","follow","idle","wander","chase","flee","spawn","duplicate","destroy"):
                i,params = arg
                if instance is not None and _copies.get(instance,instance)==i:
                    i = instance
                if action=="lob":
                    _lob(i,params,instance,args)
                elif action=="strike":
                    _strike(i,params,items,events,budget)
                else:
                    _actor(action,i,params)
            elif action in ("after", "every"):
                name, number = arg.split("=")
                ms = int(number)
                _timers[_timer_key(name,instance)] = (ticks_add(ticks_ms(), ms), ms if action=="every" else 0)
            elif action=="cancel":
                key = _timer_key(arg,instance)
                if key in _timers:
                    arg = key
                if arg in _timers:
                    del _timers[arg]
            elif action in ("set", "add"):
                name, number = arg.split("=")
                name = _scoped(name,instance)
                count = _counters.get(name, 0) if action=="add" else 0
                _counters[name] = max(-999999, min(999999, count + int(number)))
            elif action=="give":
                _give(items,arg)
            elif action=="take":
                _give(items,arg,-1)
            elif action=="setFlag":
                _flags.add(arg)
            elif action=="clearFlag":
                _flags.discard(arg)
            elif action=="emit":
                _enqueue(events,budget,"signal:"+arg)
            elif action=="ask":
                budget[3] = arg
                return False
            elif action=="seed":
                _random = int(arg)
            elif action=="loot":
                options = arg.split("|")
                _give(items, options[_roll(len(options))])
            elif action in ("grant","consume","trade"):
                if not _inventory_action(action,arg,items,args):
                    return False
            elif action in ("solid","passable","toggleSolid"):
                default = arg not in _events or _events[arg]["trigger"]!="touch"
                _solid[arg] = not _solid.get(arg,default) if action=="toggleSolid" else action=="solid"
            elif action in ("show","hide","toggleVisible","enable","disable","toggleEnabled"):
                group = _invisible if action in ("show","hide","toggleVisible") else _disabled
                if action in ("hide","disable") or (action.startswith("toggle") and arg not in group):
                    group.add(arg)
                else:
                    group.discard(arg)
            elif action in ("save","load","deleteSave","respawn","checkpoint"):
                _progress(vm,action,arg,items)
                return False
            elif action=="chime":
                _play_chime(vm)
            elif action=="heal" and arena:
                arena.shield = min(arena.maximum, arena.shield+int(arg))
            elif action=="message":
                _notice(arg)
            elif action in ("finish","fail"):
                _failed = action=="fail"
                _timers.clear()
                _ending = arg
                return False
        finally:
            if profile:
                profile.action(index+1,started)
    if not matched and trigger.startswith("function:"):
        _notice("Missing handler for "+trigger)
    return allowed


def _draw_wind(draw,x,y,w,up):
    phase = ticks_ms()//60%12
    blue = 0xffff if _mono else 0x56fd
    for i in range(5 if up else 3):
        if up:
            u,v = 6+20*i,y+11-(phase+5*i)%12
            if u+3<=w:
                draw.fill_rectangle(Vector(x+u,v+2),Vector(2,6),blue)
                draw.fill_rectangle(Vector(x+u-1,v),Vector(4,4),0xffff)
        else:
            u,v = (phase*4+i*17)%48,y+3+i*6
            if u+41<=w:
                draw.fill_rectangle(Vector(x+u,v),Vector(38,2),blue)
                draw.fill_rectangle(Vector(x+u+13,v),Vector(26,2),0xffff)
                draw.fill_rectangle(Vector(x+u+38,v-2),Vector(3,3),0xffff)
                draw.fill_rectangle(Vector(x+u+34,v-3),Vector(6,2),0xffff)


def _draw_hud(draw, items):
    for label in sorted(_hud):
        _,kind,key,x,y = _hud[label].split("|")
        left,top,w,h = _safe
        x = left+min(w-18,int(x)*w//320)
        y = top+min(h-19,int(y)*h//320)
        if kind=="wind":
            _draw_wind(draw,max(left,min(left+w-96,x)),y,w,key=="up")
        elif kind=="bar":
            x = min(left+w-104,x)
            draw.fill_rectangle(Vector(x,y),Vector(104,16),0x10e4)
            if _hp:
                draw.fill_rectangle(Vector(x+2,y+2),Vector(max(1,100*_hp//_max_hp),12),0xffff if _mono else 0x5ed5)
        elif kind=="icon":
            if key in items:
                draw.fill_rectangle(Vector(x,y),Vector(18,18),0x10e4)
                draw.fill_rectangle(Vector(x+4,y+4),Vector(10,10),0xff51)
        else:
            text = key
            if kind=="health":
                text += " %d/%d"%(_hp,_max_hp)
            if kind=="counter":
                text += " "+str(_counters.get(key,0))
            if kind=="item":
                text += " "+str(_quantity(items,key))
            text = _fit_text(draw,text,w-10)
            width = 10+int(draw.len(text))
            x = min(x,left+w-width)
            draw.fill_rectangle(Vector(x,y),Vector(width,19),0x10e4)
            draw.text(Vector(x+5,y+1),text,0xffff)


def _read_tone(source, offset):
    source.seek(offset)
    line = source.readline()
    if not line.startswith(b"#@clip "):
        raise ValueError("Missing game clip")
    return json.loads(line[7:])[0]


def _room_tones(source, row):
    # Resolve only the saved tones referenced by this room.
    if _sd_stream:
        return
    tones = {}
    resume = source.tell()
    for rule in row:
        for k in range(3, len(rule), 2):
            if rule[k] in ("music", "sound", "musicOnce", "queueMusic", "soundIdle"):
                at = rule[k+1]
                if isinstance(at, int):
                    if at not in tones:
                        tones[at] = _read_tone(source,at)
                    rule[k+1] = tones[at]
    if tones:
        source.seek(resume)
    del tones


def _track_data(value):
    if "|T1|" in value:
        return _score_data(value)
    name,ms,notes = value.split("|")
    return [int(ms),list(map(int,notes.split(","))),0,ticks_ms()]


def _score_data(value):
    # Keep one copy per pattern. Order entries point into the same table.
    if len(value)>4096:
        raise ValueError("Score size")
    _,version,timing,positions,body = value.split("|")
    tempo,first,end = map(int,timing.split(":"))
    order = list(map(int,positions.split(",")))
    if version!="T1" or not 150000<=tempo<=8000000 or not 0<=first<end<=len(order)<=64:
        raise ValueError("Score timing")
    patterns = []
    count = 0
    for row in body.split(";"):
        pattern = []
        for pair in row.split(","):
            hz,ticks = map(int,pair.split(":"))
            count += 1
            if count>256 or len(patterns)>=32 or (hz and not 40<=abs(hz)<=5000) or not 480000<=ticks*tempo or ticks>576000:
                raise ValueError("Score event")
            pattern.append((hz,ticks))
        patterns.append(pattern)
    total = start = stop = previous = count = 0
    for i, index in enumerate(order):
        if not 0<=index<len(patterns):
            raise ValueError("Score position")
        if i==first:
            start = total
            previous = 0
        for hz,ticks in patterns[index]:
            if hz<0 and previous!=-hz:
                raise ValueError("Score tie")
            previous = abs(hz)
            total += ticks
            count += 1
        if i+1==end:
            stop = total
    length = (total*tempo+479999)//480000
    if count>4096 or length>180000:
        raise ValueError("Score length")
    return [0,patterns,0,ticks_ms(),tempo,length,order,start,stop]


def _score_note(track,elapsed,loop):
    # Absolute ticks carry the fractional part through notes and loop jumps.
    _,patterns,_,_,tempo,_,order,start,stop = track
    tick = elapsed*480000//tempo
    local = start+(tick-start)%(stop-start) if loop and tick>=stop else tick
    edge = 0
    pitch = None
    for index in order:
        for hz,ticks in patterns[index]:
            if pitch is not None and (hz>=0 or (loop and edge==stop)):
                return pitch, ((tick-local+edge)*tempo+479999)//480000
            edge += ticks
            if edge>local:
                pitch = abs(hz)
    return pitch or 0, ((tick-local+edge)*tempo+479999)//480000


def _gain(vm, percent):
    # The PicoCalc PWM mixer exposes a single hardware volume. Restore it
    # before an effect, on silence and on every exit.
    global _original_volume
    if not _pico_tones or not vm or (percent==100 and _original_volume is None):
        return
    try:
        if _original_volume is None:
            _original_volume = vm.audio.volume
        vm.audio.volume = _original_volume*percent//100
        if percent==100:
            _original_volume = None
    except (AttributeError,RuntimeError,MemoryError,OSError,ValueError,TypeError):
        _original_volume = None


def _quiet(vm, channel=None):
    global _tone
    if _tone and (not channel or _tone[0]==channel):
        _tone = None
        try:
            from picoware.system.audio import AudioNote
            vm.audio.play_note(AudioNote(0,0,0))
        except (RuntimeError,MemoryError,OSError,ImportError,AttributeError):
            pass


    if channel!="sound":
        _gain(vm,100)


def _tick_audio(vm):
    global _tone
    now = ticks_ms()
    if _tone and ticks_diff(now,_tone[1])>=0:
        _quiet(vm)
    # Dialogue and panels keep polling audio while rule dispatch is suspended.
    # Release the physical channel here, leaving fxEnd for the logical clock.
    fx = _tracks.get("sound")
    if fx and not fx[0] and ticks_diff(now,fx[3])>=fx[5]:
        del _tracks["sound"]
        _quiet(vm,"sound")
    if not _tracks:
        return
    channel = "sound" if "sound" in _tracks else "music"
    track = _tracks[channel]
    if channel=="music":
        # A fixed-step effect leaves its final release deadline on the music
        # track. Timelines resume at the current song position after that step.
        if not track[0] and track[3] is not None:
            if ticks_diff(now,track[3])<0:
                return
            track[3] = None
        music = _audio_clock.get("music")
        if music and (music[5] or (music[2] and music[4] and music[1]+ticks_diff(now,music[0])>=music[2]*music[3])):
            return
    if not track[0]:
        loop = channel=="music" and not music[4]
        elapsed = music[1]+max(0,ticks_diff(now,music[0])) if channel=="music" else ticks_diff(now,track[3])
        if elapsed<track[2] or (not loop and elapsed>=track[5]):
            return
        hz,track[2] = _score_note(track,elapsed,loop)
        ms = track[2]-elapsed
    else:
        if ticks_diff(now,track[3])<0:
            return
        ms,notes,index,_ = track
        if channel=="sound":
            # Keep FX on the authored time grid even when the frame period
            # is just shorter than one pitch step. Never replay expired steps.
            late = ticks_diff(now,track[3])
            index += late//ms
            if index>=len(notes):
                del _tracks[channel]
                _quiet(vm,"sound")
                return
            track[2] = index
            ms -= late%ms
        elif music and _beat is not None:
            elapsed = music[1]+max(0,ticks_diff(now,music[0]))
            index = elapsed//ms%len(notes)
            track[2] = index
            ms -= elapsed%ms
        hz = notes[index]
    if hz and vm and _setting(channel):
        try:
            if vm.audio is None:
                if track[0]:
                    _advance_track(channel,track,now,ms)
                return
            from picoware.system.audio import AudioNote
            # RP2350 Picoware starts PWM immediately with duration zero.
            # The track clock owns release, rests and channel preemption.
            if _pico_tones:
                _gain(vm, _mix.get("gain",100) if channel=="music" else 100)
                vm.audio.play_note(AudioNote(hz,hz,0))
                _tone = (channel,ticks_add(now,ms))
            else:
                vm.audio.play_note(AudioNote(hz,hz,ms))
        except (RuntimeError,MemoryError,OSError,ImportError):
            _gain(vm,100)
    if track[0]:
        _advance_track(channel,track,now,ms)


def _advance_track(channel,track,now,ms):
    track[3] = ticks_add(now,ms)
    track[2] = (track[2]+1)%len(track[1])
    if channel=="sound" and not track[2]:
        if "music" in _tracks:
            _tracks["music"][3] = track[3]
        del _tracks[channel]

# Expressions have already passed the editor's bounded integer grammar.
# Parse the operators directly. No source code is evaluated.
def _expression(text, compare=False,instance=None,args=None):
    pos = 0

    def parse(priority):
        nonlocal pos
        if text[pos]=="-":
            pos += 1
            a = -parse(3)
        elif text[pos]=="(":
            pos += 1
            a = parse(0)
            pos += 1
        else:
            start = pos
            while pos<len(text) and text[pos] not in "()+-*/%<>=!":
                pos += 1
            key = text[start:pos]
            if key.startswith("arg."):
                a = args[key[4:]]
            else:
                a = int(key) if "0"<=key[0]<="9" else _counters.get(_scoped(key,instance),0)
        while pos<len(text):
            op = text[pos]
            level = 2 if op in "*/%" else 1 if op in "+-" else 0
            if level<=priority:
                break
            pos += 1
            b = parse(level)
            if op=="+":
                a += b
            elif op=="-":
                a -= b
            elif op=="*":
                a *= b
            elif not b:
                a = 0
            else:
                q = abs(a)//abs(b)
                if (a<0)!=(b<0):
                    q = -q
                a = q if op=="/" else a-q*b
            a = max(-999999,min(999999,a))
        return a

    text = text.replace(" ","").strip()
    a = parse(0)
    if not compare:
        return a
    op = text[pos]
    pos += 1
    eq = text[pos]=="="
    if eq:
        pos += 1
    b = parse(0)
    return a!=b if op=="!" else (eq and a==b) or (op=="<" and a<b) or (op==">" and a>b)


def _input(vm,button):
    global _down,_restored
    _restored = False
    name = _project_keys.get(button)
    if not name and _bindings:
        key = {BUTTON_UP:"Up",BUTTON_DOWN:"Down",BUTTON_LEFT:"Left",BUTTON_RIGHT:"Right",BUTTON_CENTER:"Center"}.get(button)
        name = _bindings.get(key)
    if _down!=name:
        old,_down = _down,name
        if old:
            _trigger(vm,"released:"+old)
        if name and not _ending and not _dialogue and not _restored:
            _trigger(vm,"pressed:"+name)
    if name and not _ending and not _dialogue and not _restored:
        _trigger(vm,"held:"+name)
    return bool(name)
