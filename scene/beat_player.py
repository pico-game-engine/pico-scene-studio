# Included only for a project with rhythm levels. One byte per judgement.
from picoware.system.buttons import BUTTON_9, BUTTON_O, BUTTON_0
_lanes = (BUTTON_LEFT, BUTTON_DOWN, BUTTON_UP, BUTTON_RIGHT, BUTTON_9, BUTTON_O, BUTTON_0)
_lane_labels = "<v^>9o0"


def _beat_reset():
    global _beat
    chart = GAME["beatmap"]
    if _sd_stream and chart["notes"]:
        # Only the two stage frames and the shift clip are needed during play.
        # Warm them before establishing the start time, never mid-note.
        with open(_DATA_FILE,"rb") as source:
            for i in range(2):
                _sprite_spans(i,[source])
            for rule in GAME.get("rules",()):
                if rule[0]=="signal:Shift":
                    for i in range(3,len(rule),2):
                        if rule[i] in ("music","musicOnce") and type(rule[i+1])==int:
                            rule[i+1] = _read_tone(source,rule[i+1])
    # Decode the incoming score before play. Only the first unconditional
    # music rule is predictable. Other rules still use normal dispatch.
    prepared = None
    if chart.get("shift") and chart["notes"]:
        for rule in GAME.get("rules",()):
            if rule[0]=="signal:Shift" and rule[1]=="always":
                for i in range(3,len(rule),2):
                    if rule[i] in ("music","musicOnce"):
                        clip = rule[i+1]
                        if isinstance(clip,str) and "|T1|" in clip:
                            prepared = (clip,_score_data(clip))
                        break
                if prepared:
                    break
    _beat = dict(prepared=prepared, start=ticks_ms(), now=0, flash=-500, seen=-1, last="", held=0,
                 hits=0, best=0, combo=0, points=0, perfect=0, misses=0, first=0,
                 marks=bytearray(len(chart["notes"])), shifted=False)


def _beat_time(t):
    c = GAME["beatmap"]
    step = c.get("stepMs",125)
    shift = c.get("shift",0)
    if shift and t>shift:
        return shift*step+(t-shift)*c.get("fastMs",step)
    return t*step


def _beat_judge(vm, i, grade):
    global _score
    b = _beat
    b["marks"][i] = 3
    b["flash"] = b["now"]
    b["last"] = ("Miss","Good","Perfect")[grade]
    if grade:
        b["hits"] += 1
        b["perfect"] += int(grade==2)
        b["combo"] += 1
        b["best"] = max(b["best"],b["combo"])
        b["points"] += (100 if grade==2 else 60)*(1+min(3,b["combo"]//8))
    else:
        b["misses"] += 1
        b["combo"] = 0
    _counters["Combo"] = b["combo"]
    _counters["Hits"] = b["hits"]
    _counters["Accuracy"] = b["hits"]*100//len(b["marks"])
    _trigger(vm,"signal:"+b["last"])
    if b["combo"] and not b["combo"]%8:
        _trigger(vm,"signal:Combo")
    _score = b["points"]+_counters.get("Bolts",0)*10


def _beat_run(vm,key,now):
    global _mode, _failed
    b = _beat
    c = GAME["beatmap"]
    notes = c["notes"]
    elapsed = ticks_diff(now,b["start"])
    b["now"] = elapsed
    shift = c.get("shift",0)
    if shift and not b["shifted"] and elapsed>=_beat_time(shift):
        b["shifted"] = True
        _trigger(vm,"signal:Shift")
        b["prepared"] = None
    _tick_audio(vm)
    _tick_timers(vm)
    if not notes:
        return
    held = 0
    for i in range(c.get("lanes",4)):
        if key==_lanes[i] or (_held_codes and _lanes[i] in _held_codes.values()):
            held |= 1<<i
    down = held & ~b["held"]
    b["held"] = held
    window = c.get("window",120)
    at = elapsed+c.get("offset",0)
    for i in range(b["first"],len(notes)):
        tick,lane,length = notes[i]
        diff = at-_beat_time(tick)
        if diff < -window:
            break
        mark = b["marks"][i]
        bit = 1<<lane
        if mark==3:
            continue
        if mark:
            remain = _beat_time(tick+length)-at
            if remain<=0 or not held&bit:
                _beat_judge(vm,i,mark if remain<=window//2 else 0)
        elif diff>window:
            _beat_judge(vm,i,0)
        elif down&bit:
            down &= ~bit
            grade = 2 if abs(diff)<=window//2 else 1
            if length:
                b["marks"][i] = grade
                b["last"],b["flash"] = "Hold",elapsed
            else:
                _beat_judge(vm,i,grade)
    while b["first"]<len(notes) and b["marks"][b["first"]]==3:
        b["first"] += 1
    if b["first"]==len(notes) and elapsed-b["flash"]>=500:
        _failed = _counters["Accuracy"]<c.get("goal",60)
        _trigger(vm,"signal:Broken" if _failed else "signal:Clear")
        _mode = "won"
        _begin_music("")
    # Keep polling input instead of starting another LCD transfer in the
    # final frame before the tempo switch. Shift must run before the draw.
    if _mode=="walking" and shift and not b["shifted"] and _beat_time(shift)-elapsed<=35:
        return
    if _mode=="won" or elapsed-b["seen"]>=32 or b["flash"]==elapsed:
        b["seen"] = elapsed
        _draw(vm)


def _beat_draw(vm,files):
    b = _beat
    c = GAME["beatmap"]
    draw = _DisplayInk(vm.draw) if _levels else vm.draw
    left,top,w,h = _safe
    draw.fill_screen(0)
    notes = c["notes"]
    if not notes:
        draw.swap()
        return
    power = b["hits"]*100//len(notes)
    gold,steel = 0xfe8e,0x2188
    if _mode=="won":
        _center(draw,"TRY AGAIN" if _failed else "ONLINE",top+h//2-30,gold)
        _center(draw,"%d pts  %d perfect  %d missed"%(_score,b["perfect"],b["misses"]),top+h//2-9,0xffff)
        _center(draw,"Enter to continue",top+h//2+12,gold)
        draw.swap()
        return
    compact = h<150
    _center(draw,GAME["title"] if not compact else str(_score),top,gold)
    if not compact:
        _center(draw,"%d pts  %d chain  x%d"%(_score,b["combo"],1+min(3,b["combo"]//8)),top+18,0xffff)
    start = top+(14 if compact else 42)
    strike = top+h-(18 if compact else 70)
    lanes = c.get("lanes",4)
    dx = w//(lanes+2)
    left += (w-dx*(lanes+2))//2
    colors = (0x4f19,0xfcc9,0xcd1f,0x7e3f,0xfc13,0xa6ee,0xfead)
    elapsed = b["now"]
    tick = elapsed//c.get("stepMs",125)
    if b["shifted"]:
        tick = c["shift"]+(elapsed-_beat_time(c["shift"]))//c.get("fastMs",c.get("stepMs",125))
    # Native LCD coordinates avoid two Vector allocations per rectangle.
    # Palette adapters and alternate displays still use the public API.
    rect = getattr(draw, "_fill_rectangle", None)
    if not rect:
        rect = lambda x,y,w,h,color: draw.fill_rectangle(Vector(x,y),Vector(w,h),color)
    for x in (left,left+(lanes+1)*dx):
        size = min(dx-4,h//6)
        _draw_sprite(draw,files,x+2,start+tick%4,size,(tick//2)%2)
        if not compact:
            for j in range(6):
                rect(x+5,strike-10-j*13,dx-10,8,gold if j*16<power else steel)
    for i in range(lanes):
        x = left+(i+1)*dx
        rect(x,start,dx-2,strike-start+8,steel)
        rect(x,start,dx-2,2+tick%4,colors[i])
        draw.text(Vector(x+dx//2-4,strike-7),_lane_labels[i],0xffff)
    at = elapsed+c.get("offset",0)
    for i in range(b["first"],len(notes)):
        t,lane,length = notes[i]
        delta = _beat_time(t)-at
        if delta>1350:
            break
        mark = b["marks"][i]
        if mark==3:
            continue
        y = strike if mark else strike-delta*(strike-start)//1350
        x = left+(lane+1)*dx
        if length:
            y0 = max(start,strike-(_beat_time(t+length)-at)*(strike-start)//1350)
            if y>y0:
                rect(x+dx//3,y0,dx//3,y-y0,colors[lane])
        rect(x+2,y-7,dx-6,16,colors[lane])
        draw.text(Vector(x+dx//2-4,y-7),_lane_labels[lane],0)
    rect(left+dx,strike+9,dx*lanes,2,gold)
    if not compact:
        if elapsed-b["flash"]<420:
            _center(draw,b["last"],strike+16,gold)
        _center(draw,"Power %d%%  Target %d%%  Best %d"%(power,c.get("goal",60),b["best"]),top+h-21,0xffff)
    # Poll again before the LCD transfer so a due attack does not wait
    # for both the drawing work and the full display swap.
    _tick_audio(vm)
    draw.swap()
