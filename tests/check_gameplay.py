"""Exercise the SD game's counter, switch and outcome code without an LCD."""
import ast
import json
from math import cos, sin
from pathlib import Path
from types import SimpleNamespace

root = Path(__file__).resolve().parents[1]
sample = json.loads((root / "examples/Timed Gate.picoscene").read_text())
switch = sample["objects"][0]["event"]
target = next(i for i, obj in enumerate(sample["objects"])
              if obj["objectId"] == switch["openTarget"])
switch["openTarget"] = target
now = 0
env = dict(cos=cos, sin=sin, _x=0, _z=0, _room="test", _terrain=[], _arena=None,
           _pairs=[], _pages={}, _destroyed=set(), _copies={}, _yaw={}, _logic=sample["rules"], _events={0: switch}, _inventory=set(),
           _hidden=set(), _inside=set(), _done=set(), _open_targets={},
           _objects=[(x, 0, (-.5, 0, -.5), (.5, 2, .5), 0, None) for x in (1, 3)],
           _billboards={target: [0, 3, 0, 0, 0, 1, 2, 1]},
           _prompt="", _message="", _ending="", ticks_ms=lambda: now,
           ticks_diff=lambda a, b: a-b, ticks_add=lambda a, b: a+b)
runtime = root / "scene/picocalc_app.py"
source = ast.parse(runtime.read_text())
source.body = [f for f in source.body if isinstance(f, ast.FunctionDef)
               and f.name in ("_feedback", "_trigger", "_close_targets", "_ground_at", "_blocked")]
exec(compile(source, str(runtime), "exec"), env)
exec((root / "scene/save_slot.py").read_text(), env)
exec((root / "scene/gameplay.py").read_text(), env)

# Exercise the SD player's actual board selection, aliases and legacy fallback.
import sys
from unittest.mock import patch
player=dict(_ending="",TARGET_BOARD=3,TARGET_SIZE=None,TARGET_GRAYS=0,
            BUTTON_UP=0,BUTTON_DOWN=1,BUTTON_RIGHT=2,BUTTON_LEFT=3,BUTTON_CENTER=4)
exec((root/"scene/gameplay.py").read_text(),player)
events=[]
player.update(_board_inputs=lambda board:{16:"Jump",43:"Jump"} if board==3 else {4:"Use"},
              _trigger=lambda vm,event:events.append(event))
draw=SimpleNamespace(size=SimpleNamespace(x=320,y=320))
boards=SimpleNamespace(BOARD_ID=3,is_circular=lambda board:False)
with patch.dict(sys.modules,{"picoware_boards":boards}):
    player["_configure_display"](draw)
    for code in (16,43,-1,-1):
        assert player["_input"](None,code)==(code!=-1)
    assert events==["pressed:Jump","held:Jump","held:Jump","released:Jump"],events
    boards.BOARD_ID=9
    player["_configure_display"](draw)
    player["_bindings"].update(Center="Legacy",Up="Move")
    for code in (4,0,-1):
        player["_input"](None,code)
    assert events[4:]==["pressed:Use","held:Use","released:Use","pressed:Move","held:Move","released:Move"]

# The PicoCalc FIFO has explicit press/hold/release edges. Its usual
# vm.button path discards key-up and returns -1 between driver polls.
def check_keyboard():
    events, polling, fifo, buttons, idle = [], [], [], [], []
    def frame(vm, button=None):
        if button is None: button=vm.button
        buttons.append(button)
        game["_input"](vm,button)
    game=dict(_ending="",BUTTON_BACK=5,BUTTON_CENTER=4,BUTTON_LEFT=3,BUTTON_RIGHT=2,
              BUTTON_UP=0,BUTTON_DOWN=1,run=frame,stop=lambda vm:None)
    exec((root/"scene/gameplay.py").read_text(),game)
    exec((root/"scene/picocalc_keys.py").read_text(),game)
    game.update(_project_keys={16:"Jump",43:"Jump",73:"Drop",107:"Menu"},
                _trigger=lambda vm,event:events.append(event))
    codes={ord("j"):16,32:43,0xd4:73,0x08:5,0xe7:107}
    vm=SimpleNamespace(input_manager=SimpleNamespace(key_to_button=lambda code:codes.get(code,-1)),button=-1)
    vm.set_low_power_mode_allowed=idle.append
    def play(*words):
        fifo.extend(words)
        for _ in range(len(fifo)):
            if fifo:game["run"](vm)
        assert not fifo
    modules={"picoware_boards":SimpleNamespace(BOARD_ID=3),
             "picoware_keyboard":SimpleNamespace(set_background_poll=polling.append),
             "picoware_southbridge":SimpleNamespace(read_keyboard=lambda:fifo.pop(0))}
    with patch.dict(sys.modules,modules):
        play(0x16a,0,0x26a,0,0x36a)
        assert events==["pressed:Jump"]+["held:Jump"]*3+["released:Jump"],events
        events.clear()
        play(0x16a,*([0x26a]*6),0x36a,0x16a,0x36a)
        assert events==["pressed:Jump","held:Jump","released:Jump"]*2,events
        events.clear()
        fifo.extend([0x26a]*9+[0x16a])
        game["run"](vm)
        assert fifo==[0x26a,0x16a] and not events
        play(0,0,0,0x36a)
        assert idle==[False]
        assert events==["pressed:Jump"]+["held:Jump"]*4+["released:Jump"],events
        events.clear()
        play(0x16a,0x120,0x36a,0,0x320)
        assert events==["pressed:Jump"]+["held:Jump"]*4+["released:Jump"],events
        events.clear()
        play(0x1d4,0x3d4,0x1a5,0x137,0x3a5,0x337)
        assert events==["pressed:Drop","held:Drop","released:Drop","pressed:Menu","held:Menu","held:Menu","released:Menu"]
        play(0x108)
        assert buttons[-1]==5 and polling==[False,True]
        game["stop"](vm)
        events.clear()
        for edge in ((1,16,16),(0,0,-1),(0,0,-1),(3,16,-1)):
            game["run"](vm,edge)
        assert events==["pressed:Jump"]+["held:Jump"]*3+["released:Jump"]
        assert polling==[False,True]
        assert idle==[False,True]
        play(0)
        game["stop"](vm)
        assert polling==[False,True,False,True]
        assert idle==polling
        try:
            game["run"](vm)  # Simulate a driver exception on an empty test FIFO.
        except IndexError:
            pass
        else:
            raise AssertionError("Driver error was swallowed")
        assert polling[-2:]==[False,True]
        assert idle==polling
        vm._stack_depth=0
        vm.low_power_mode_allowed=False
        codes[0x41]=80
        play(0x141)  # Home releases the FIFO and preserves a prior idle override.
        assert polling[-2:]==[False,True] and idle[-2:]==[False,False]
        modules["picoware_boards"].BOARD_ID=9
        vm.button=16
        game["run"](vm)
        assert buttons[-1]==16 and len(polling)==len(idle)==8
check_keyboard()

# Standalone adventure packages append the adapter without gameplay.py.
def check_adventure_keyboard():
    buttons=[]
    def frame(vm, button):
        buttons.append(button)
        game["_down"]=0 <= button < 4
    game=dict(_down=False, BUTTON_BACK=5, run=frame, stop=lambda vm:buttons.append("stop"))
    exec((root/"scene/picocalc_keys.py").read_text(),game)
    for edge in ((1,3,3),(0,0,-1),(3,3,-1),(1,4,4),(0,0,-1)):
        game["run"](None,edge)
    assert buttons==[3,3,-1,4,-1],buttons
    game["run"](None,(1,2,2))
    def disconnected(enabled):
        raise OSError("disconnected")
    game.update(_polling=disconnected,_ctrl_down=True)
    try:
        game["stop"](None)
    except OSError:
        pass
    else:
        raise AssertionError("Disconnect was swallowed")
    assert buttons[-1]=="stop"
    assert not game["_held_codes"] and not game["_ctrl_down"] and game["_polling"] is None
check_adventure_keyboard()

# Music and FX use independent clocks, even with no sound device.
audio_rules = [
    ["start","always","","musicOnce","Intro|100|262,330,392,0"],
    ["start","always","","sound","Pickup|50|784,1047"],
    ["start","fxPlaying","","soundIdle","Ignore|50|440"],
    ["fxEnd","musicPlaying","","add","effects=1"],
    ["musicEnd","always","","add","songs=1"],
    ["musicBeat","always","","add","beats=1"],
    ["pause","always","","pauseMusic",""],
    ["resume","always","","resumeMusic",""],
    ["stop","always","","stopSound",""],
]
notify = env["_trigger"]
def fire(vm,event):
    env["_rules"](vm,event,audio_rules,0,set())
env["_trigger"] = fire
fire(None,"start")
assert env["_tracks"]["sound"][1] == [784,1047]
now = 100
env["_tick_timers"](None)
assert env["_counters"]["effects"] == 1
fire(None,"pause")
now = 600
assert not env["_tick_timers"](None)
fire(None,"resume")
now = 900
env["_tick_timers"](None)
assert env["_counters"]["songs"] == env["_counters"]["beats"] == 1
assert not env["_music"]
fire(None,"start")
fire(None,"stop")
assert "sound" not in env["_tracks"] and "music" in env["_tracks"]
env["_reset_logic"]()
# One beat of intro, four bars repeated ten times, then a one-pass cue.
# Compare deadlines on either side of every fractional beat, including ties.
timed = "Test|T1|500123:1:5|0,1,1,1,1,2|441:480;330:1920;660:480"
env["_audio_action"](None,"music",timed)
track = env["_tracks"]["music"]
start = now
assert env["_score_note"](track,0,True)==(441,501)
for i in range(1,162):
    due = (i*500123+999)//1000
    now = start+due-1
    env["_tick_timers"](None)
    assert env["_counters"].get("beats",0)==i-1
    now += 1
    env["_tick_timers"](None)
    env["_tick_audio"](None)
    assert env["_counters"]["beats"]==i
    assert env["_score_note"](track,due,True)[0]==330
    if i%4==1:
        assert track[2]==((i+4)*500123+999)//1000
assert env["_score_note"](track,(17*500123+999)//1000,False)[0]==660
hold=env["_track_data"]("Tie|T1|500123:0:2|0,1|441:1920;-441:480")
assert env["_score_note"](hold,0,False)==env["_score_note"](hold,2001,False)==(441,2501)
env["_audio_action"](None,"musicOnce","End|T1|500123:0:1|0|660:480")
now+=500
env["_tick_timers"](None)
assert env["_music"]
now+=1
env["_tick_timers"](None)
assert not env["_music"] and env["_counters"]["songs"]==1
env["_reset_logic"]()
# The tile game polls audio during dialogue without advancing rule timers.
# A final fixed step owns the speaker until its deadline. A finished timeline
# must release it even when the fxEnd rule cannot run yet.
def mixed_audio():
    from unittest.mock import patch
    clock = 0
    calls, events = [], []
    vm = SimpleNamespace(audio=SimpleNamespace(play_note=lambda hz:calls.append((clock,hz))), button=0)
    player = dict(ticks_ms=lambda:clock, ticks_diff=lambda a,b:a-b, ticks_add=lambda a,b:a+b)
    exec((root/"scene/gameplay.py").read_text(),player)
    tile = ast.parse((root/"scene/tile_app.py").read_text())
    tile.body = [f for f in tile.body if isinstance(f,ast.FunctionDef) and f.name=="run"]
    exec(compile(tile,"tile_app.py","exec"),player)
    player.update(_pico_tones=True,_trigger=lambda vm,event:events.append(event),_mode="walking",_ending="",
                  _dialogue=["talk"],_choose=lambda *args:False,_center_held=False,BUTTON_CENTER=1,BUTTON_BACK=2)
    with patch.dict("sys.modules",{"picoware.system.audio":SimpleNamespace(AudioNote=lambda hz,*args:hz)}):
        for fx in ("Hit|200|880","Hit|T1|500000:0:1|0|880:192"):
            calls.clear()
            events.clear()
            player["_audio_action"](vm,"music","BG|T1|500000:0:1|0|441:480")
            clock+=50
            player["_audio_action"](vm,"sound",fx)
            start=clock
            for dt in (16,100,199):
                clock=start+dt
                player["run"](vm)
                assert calls[-1]==(start,880)
            clock=start+200
            player["run"](vm)
            assert calls[-1]==(clock,441) and "sound" not in player["_tracks"]
            assert not events
            player["_advance_audio_clock"](vm)
            player["_advance_audio_clock"](vm)
            assert events==["fxEnd"]
            player["_audio_action"](vm,"stopMusic","")
mixed_audio()

def playback_controls(speaker):
    clock=0
    events=[]
    game=dict(ticks_ms=lambda:clock,ticks_add=lambda a,b:a+b,ticks_diff=lambda a,b:a-b)
    exec((root/"scene/gameplay.py").read_text(),game)
    game.update(_ending="",_pico_tones=True,_trigger=lambda vm,key:events.append(key))
    vm=SimpleNamespace(audio=SimpleNamespace(volume=80,play_note=lambda note:None) if speaker else None)
    def advance(ms):
        nonlocal clock
        clock+=ms
        game["_advance_audio_clock"](vm)
        game["_tick_audio"](vm)
    def play(op,arg=""):
        return game["_audio_action"](vm,op,arg,"start")
    with patch.dict(sys.modules,{"picoware.system.audio":SimpleNamespace(AudioNote=lambda hz,*args:hz)}):
        play("music","A|100|440,330")
        play("keepMusic","on");play("musicMarker","2");play("fadeIn","400")
        play("queueMusic","B|100|220")
        advance(200)
        assert game["_mix"]["gain"]==50
        if speaker: assert vm.audio.volume==40
        play("pauseMusic");advance(1000)
        if speaker: assert vm.audio.volume==80
        game["_leave_room"]()
        play("music","A|100|440,330")
        assert game["_audio_clock"]["music"][1]==200
        play("resumeMusic");advance(600)
        assert events.count("musicCue")==1
        advance(800)
        assert game["_music"]=="B|100|220"
        play("fadeOut","200");advance(100);advance(100)
        assert not game["_music"] and events.count("musicCue")==1
        if speaker: assert vm.audio.volume==80
        play("musicOnce","A|100|440");play("queueMusic","B|100|220")
        advance(100)
        assert game["_music"]=="B|100|220" and events.count("musicEnd")==1
        play("fxPriority","5");play("fxCooldown","500");play("sound","Coin|200|880")
        assert play("sound","Step|100|110")=="fxSkipped"
        play("fxPriority","6")
        assert play("sound","Door|100|220")=="fxInterrupted"
        play("fxPriority","6");play("fxRepeat","ignore")
        assert play("sound","Door|100|220")=="fxSkipped"
        advance(200)
        assert play("sound","Coin|200|880")=="fxSkipped"
        advance(300)
        assert play("sound","Coin|200|880") is None
        play("stopSound");play("stopMusic")
        assert not game["_tracks"] and not game["_audio_clock"] and not game["_tone"]
for speaker in (False,True):
    playback_controls(speaker)

audio_calls = [
    ["pickup","always","","call","rewardAudio|music@Loop@125@262.0.330.392,fx@Coin@80@784.1047|local.played"],
    ["function:rewardAudio|theme:music,jingle:fx|bool","always","","music","arg.theme"],
    ["function:rewardAudio|theme:music,jingle:fx|bool","always","","call","ring|arg.jingle|local.rang"],
    ["function:rewardAudio|theme:music,jingle:fx|bool","always","","return","1"],
    ["function:ring|cue:fx|int","always","","sound","arg.cue"],
    ["function:ring|cue:fx|int","always","","return","2"],
]
assert env["_rules"](None,"pickup",audio_calls,0,set())
assert env["_tracks"]["sound"][1] == [784,1047] and env["_tracks"]["music"][1] == [262,0,330,392]
assert env["_counters"]["local.rang"] == 2 and env["_counters"]["local.played"] == 1
env["_reset_logic"]()
env["_trigger"] = notify
env["_logic"] = [["contact", "always", "", "after", "later=100"],
                 ["timer:later", "always", "", "add", "self.points=1"]]
for owner in (0, 1):
    notify(None, "contact", owner)
now += 101
env["_tick_timers"](None)
assert env["_counters"] == {"@0.points": 1, "@1.points": 1}
env["_logic"] = sample["rules"]
env["_reset_logic"]()
now = 0

feedback, blocked = env["_feedback"], env["_blocked"]
assert blocked(3, 0)
assert feedback(True, None) and not blocked(3, 0)
now = 4000
assert feedback(True, None) and env["_counters"]["uses"] == 2
assert env["_message"] == "Timer restarted"
assert env["_music"].startswith("GateTicks|") and env["_audio_clock"]["music"][4]
now = 5000
feedback(False, None)
assert not blocked(3, 0)
now = 9000
env["_x"] = 3
feedback(False, None)
assert not blocked(3, 0)
env["_x"] = 0
assert feedback(False, None) and blocked(3, 0)
assert not env["_open_targets"]
env["_rules"](None, "step", [
    ["step", "below", "coins=1", "set", "coins=2"],
    ["step", "equals", "coins=2", "add", "coins=-1"],
    ["step", "atleast", "coins=1", "finish", "Done"],
], 0, set())
assert env["_ending"] == "Done" and env["_counters"]["coins"] == 1

# An explicit finish at zero shield wins over the automatic defeat.
env.update(start=None, run=None, stop=None)
exec((root / "scene/flow_app.py").read_text(), env)
# Flow uses the same device track driver, without emitting scene events on menus.
flow_env = env.copy()
exec((root / "scene/flow_app.py").read_text(), flow_env)
flow_env.update(FLOW={"theme": {"kind":"music","clip":audio_rules[0][-1],"to":["menu"]},
                      "menu":{"kind":"menu","to":["click"]},
                      "click":{"kind":"sound","clip":audio_rules[1][-1],"to":["mute"]},
                      "mute":{"kind":"stopMusic","to":["menu"]}},
                _record=lambda n:n, _screen_draw=lambda *args:None,
                BUTTON_BACK=1, BUTTON_CENTER=2, BUTTON_UP=3, BUTTON_DOWN=4, TILES=False)
vm = SimpleNamespace(audio=None, button=0, draw=None)
flow_env["_visit"](vm, "theme")
assert flow_env["_screen"]["kind"]=="menu" and "music" in env["_tracks"]
vm.button=2
flow_env["run"](vm)
assert flow_env["_screen"]["kind"]=="sound" and "sound" in env["_tracks"]
now+=50
flow_env["run"](vm)
assert flow_env["_screen"]["kind"]=="sound"
now+=50
flow_env["run"](vm)
assert flow_env["_screen"]["kind"]=="menu" and not env["_tracks"]
# Capture state before level cleanup and keep it across a menu.
for tiles in (False, True):
    result = flow_env.copy()
    exec((root / "scene/flow_app.py").read_text(), result)
    result.update(TILES=tiles, _screen={"kind":"level","scene":"old"}, _level_stop=lambda vm:None,
                  _items={"Key"} if tiles else set(), _inventory=set() if tiles else {"Key"},
                  _counters={"score":3}, _flags={"won"}, _quantity=lambda items,key:2,
                  _record=lambda n:n, _screen_draw=lambda *args:None,
                  FLOW={"test":{"kind":"branch","test":"count","value":"Key=2","to":["win","lose"]},
                        "win":{"kind":"menu","title":"Win"},"lose":{"kind":"menu","title":"Lose"}})
    result["_visit"](vm,"test")
    assert result["_screen"]["title"] == "Win"
    for test,value,passed in [("has","Key",True),("lacks","Key",False),("equals","score=3",True),
                              ("below","score=3",False),("atleast","score=3",True),("flag","won",True)]:
        assert result["_branch"](dict(test=test,value=value)) == passed
    # Missing and cyclic destinations must leave the current engine running.
    stopped = []
    level = {"kind":"level","scene":"old"}
    result.update(_screen=level, _failed=False, _level_stop=stopped.append, LEVELS={"old":"old"})
    result["FLOW"].update(loop={"kind":"branch","test":"flag","value":"won","to":["loop","lose"]},
                          gone={"kind":"level","scene":"deleted"})
    for target in ("missing","loop","gone"):
        try:
            result["_visit"](vm,target)
        except ValueError as error:
            assert "Game Flow" in str(error)
        else:
            raise AssertionError(target)
        assert not stopped and result["_screen"] is level
    result.update(FLOW_ID="flow", _flow_path=lambda slot="flow":"slot" if slot=="flow" else slot)
    result["FLOW"]["old"] = dict(level,checkpoint=True,map=0)
    for source,counts in (("deleted",{}),("",{"score":0.5})):
        result["_read_save"] = lambda path:["flow","old",source,[],counts,[],{},{}, ""]
        assert result["_continue_route"]("fallback")=="fallback"
        assert result["_flow_status"]=="No compatible checkpoint"

# A failed first frame cannot replace a working checkpoint.
writes = []
def fail_draw(vm):
    raise OSError("Unusable map")
result.update(_screen=None, TILES=True, _level_start=lambda *args:None,
              _draw=fail_draw, _trigger=lambda *args:None, _record=lambda n:{} if n==0 else n,
              _write_save=lambda path,value:writes.append(value))
try:
    result["_visit"](vm,"old")
except OSError:
    pass
else:
    raise AssertionError("Expected failed first frame")
assert not writes
result.update(_screen=None, _draw=lambda vm:None)
result["_visit"](vm,"old")
assert not writes and result["_protect_slot"]
result.update(_screen=None, _protect_slot=False)
result["_visit"](vm,"old")
assert len(writes)==1 and writes[0][:2]==["flow","old"]

# The SD flow stores only the requested slot. Load falls back after deletion.
slots = {}
result.update(_screen=None, _read_save=slots.__getitem__, _write_save=slots.__setitem__,
              _delete_save=lambda key:slots.pop(key,None))
result["FLOW"].update(store=dict(kind="save",value="second",to=["old"]),
                      resume=dict(kind="load",value="second",to=["lose"]),
                      erase=dict(kind="deleteSave",value="second",to=["win"]))
result["_visit"](vm,"store")
assert list(slots)==["second"]
result["_visit"](vm,"resume")
assert result["_flow_status"]=="Resumed" and result["_screen"]["scene"]=="old"
result["_visit"](vm,"erase")
assert not slots and result["_screen"]["title"]=="Win"
result["_visit"](vm,"resume")
assert result["_screen"]["title"]=="Lose"

# Capture before cleanup and consume the transfer once, before start rules.
for tiles in (False,True):
    for failed,destination,carry,allowed in [
            (False,"new","item:Key, flag:ready, counter:gold, quest:watch",True),
            (True,"new","item:Key",False),(False,"old","item:Key",False),
            (False,"new","",False)]:
        session=dict(env)
        exec((root / "scene/gameplay.py").read_text(),session)
        exec((root / "scene/flow_app.py").read_text(),session)
        inventory={"Key"}
        session.update(TILES=tiles,_room="old",_failed=failed,_items=inventory,_inventory=inventory,
                       _screen={"kind":"level","scene":"old"},_record=lambda node:node,
                       _counters={"gold":3,"$watch":1},_flags={"ready","local.switch"},
                       _objectives={"watch":"Look out"},_tracked="watch",_quantities={"Key":2},
                       LEVELS={destination:"next"}, ROOMS={destination:0},
                       FLOW={"next":{"kind":"level","scene":destination,"carry":carry,"map":{}}},
                       _level_stop=lambda vm:inventory.clear(),_draw=lambda vm:None,_trigger=lambda *args:None)
        def load_level(vm, in_flow=False):
            session["_reset_logic"]()
            session["_inherit"](inventory)
        session["_level_start"]=load_level
        session["_visit"](vm,"next")
        if allowed:
            assert session["_quantity"](inventory,"Key")==2 and session["_flags"]=={"ready"}
            assert session["_tracked"]=="watch" and session["_counters"]["gold"]==3
            for _ in range(2):
                session["_advance_quest"]("watch|1|2|-|Medal",inventory)
            assert session["_quantity"](inventory,"Medal")==1 and not session["_objectives"]
        else:
            assert not inventory and not session["_flags"] and not session["_counters"]
        inventory.clear()
        load_level(vm)
        assert not inventory and not session["_tracked"]

exec((root / "scene/arena.py").read_text(), env)
env.update(_heading=0, BUTTON_BACK=1, BUTTON_CENTER=2,
           TILES=False, LEVELS={}, _screen={"kind": "level", "to": ["Completed", "Failed"]})
for action, expected in [("finish", "Completed"), ("fail", "Failed"), (None, "Failed")]:
    result = []
    arena = env["Arena"].__new__(env["Arena"])
    arena.__dict__.update(last=now, started=True, time=0, cooldown=0, flash=0, hurt=0, hit_ms=0,
                          rivals=[[3, 0, 1, 0, 1, 0, True]], cover=[], score=0, attacker=0,
                          due=0, shield=1)
    env.update(_arena=arena, _failed=False, _ending="", _previous=0,
               _logic=[["damage", "shield", "0", action, "Done"]] if action else [],
               _visit=lambda vm, choice, key: result.append(choice))
    vm = SimpleNamespace(button=2,audio=None)
    arena.update(False, vm)
    env["run"](vm)
    assert result == [expected], result

# Misses consume ammo. Cooldown blocks attempts, and reloading is not a shot.
shots = []
arena.__dict__.update(last=now, started=False, cooldown=0, magazine=1, ammo=1, damage=2,
                      reload=500, delay=120, shield=4, score=0, attacker=-1, interval=2000,
                      rivals=[[3,0,1,0,2,0,True]], names=["Ace"])
trigger = env["_trigger"]
env.update(_heading=3.14,_ending="",_trigger=lambda vm,event:shots.append(event),_play_chime=lambda vm:None)
arena.update(True,vm)
arena.update(True,vm)
assert shots==["fire","miss"] and arena.ammo==0
now+=120
arena.update(True,vm)
assert shots[-1]=="reload" and arena.cooldown==500
env["_heading"]=0
for i in range(2):
    now+=250
    arena.update(True,vm)
assert shots[3:]==["fire","hit","rivalHit:Ace","out","rivalOut:Ace"]
env["_trigger"]=trigger

# Test chained conditions, cancellation, replacement and the
# one-shot's running state inside its own event, including a tick wrap.
clock = [
    ["start", "always", "", "after", "a=20"],
    ["start", "always", "", "every", "b=20"],
    ["start", "always", "", "after", "c=20"],
    ["timer:a", "always", "", "cancel", "b"],
    ["timer:a", "always", "", "every", "c=10"],
    ["timer:c", "chain", [["AND NOT", "running", "a"], ["AND", "running", "c"],
                           ["OR", "has", "Key"]], "add", "steps=1", "fail", "Bad"],
    ["timer:c", "equals", "steps=2", "finish", "Good", "message", "Waiting"],
]
env.update(_arena=None, _logic=clock, _ending="", _failed=False,
           ticks_add=lambda a, b: (a+b) % 512,
           ticks_diff=lambda a, b: (a-b+256) % 512 - 256)
now = 500
env["_trigger"](vm, "start")
tick = env["_tick_timers"]
now = 7
assert not tick(vm)
now = 8
assert tick(vm) and env["_timers"] == {"c": (18, 10)}
now = 43
assert tick(vm) and env["_message"] == "Waiting" and env["_timers"]["c"] == (48, 10)
now = 48
assert tick(vm) and env["_ending"] == "Good" and not env["_timers"]

# Play the exported rule vocabulary with no display. Use the same samples as
# the desktop tests, including their prop ID to room index conversion.
from tempfile import TemporaryDirectory

# Fail each rename and simulate power loss between the two FAT renames.
import os
with TemporaryDirectory() as folder:
    path = str(Path(folder)/"save")
    write, read = env["_write_save"], env["_read_save"]
    rename = os.rename
    write(path, ["original"])
    for fail in (path, path+".tmp"):
        def interrupt(source, dest):
            if source == fail:
                raise OSError(5)
            rename(source, dest)
        for backup_only in ([False,True] if fail!=path else [False]):
            if backup_only:
                rename(path, path+".bak")
            with patch("os.rename", interrupt):
                try:
                    write(path, ["new"])
                except OSError:
                    pass
                else:
                    raise AssertionError("Rename failure ignored")
            assert read(path)==["original"] and not Path(path+".tmp").exists()
    write(path, ["new"])
    assert read(path)==["new"] and sorted(os.listdir(folder))==["save"]
    from unittest.mock import mock_open
    short = mock_open()
    short.return_value.write.return_value = 1
    with patch("builtins.open", short):
        try:
            write(path, ["partial"])
        except OSError:
            pass
        else:
            raise AssertionError("Short save reported success")
    assert read(path)==["new"]
    Path(path+".bak").write_bytes(Path(path).read_bytes())
    Path(path+".tmp").write_bytes(b"partial")
    env["_delete_save"](path)
    env["_delete_save"](path)
    assert not os.listdir(folder)

    # Real SD files, including a named scene slot and independent preferences.
    power = []
    device = SimpleNamespace(set_low_power_mode_allowed=power.append)
    with patch.dict(env, __file__=path+".mpy", _options=None, _counters={}):
        run = env["_option_action"]
        run(device,"lowPower","off")
        env["_restore_power"]()
        assert power==[False,True]
        for pair in ("music=0","sound=1","difficulty=-7","lowPower=0"):
            run(device,"setSetting",pair)
        env["_restore_power"]()
        env["_options"] = None
        env["_apply_idle"](device)
        assert power[-2:]==[True,False]
        env["_restore_power"]()
        run(device,"getSetting","difficulty")
        assert env["_counters"]["difficulty"]==-7 and env["_setting"]("music")==0
        assert not env["_change_setting"](device,"setSetting","sound=2")
        with patch("os.rename",side_effect=OSError(5)):
            assert not env["_change_setting"](device,"setSetting","difficulty=3")
        assert env["_setting"]("difficulty")==-7
        write(path+".py.first.sav", {"score":3})
        write(path+".py.second.sav", {"score":4})
        env["_progress"](device,"deleteSave","first",set())
        assert not Path(path+".py.first.sav").exists()
        assert read(path+".py.second.sav")=={"score":4}
        run(device,"deleteSetting","difficulty")
        assert env["_setting"]("difficulty")==0 and env["_setting"]("music")==0

locks = json.loads((root / "examples/Twin Locks.picoscene").read_text())
indices = {o["objectId"]: i for i,o in enumerate(locks["objects"])}
for row in locks["rules"]:
    if row[0].startswith("object:"):
        row[0] = "object:" + str(indices[row[0][7:]])
    if row[4] in indices:
        row[4] = indices[row[4]]
env.update(_ending="", _logic=locks["rules"], _events={0: locks["objects"][0]["event"]},
           _inventory=set(), _x=0, _prompt="", _message="", _arena=None)
env["_reset_logic"]()
env["_trigger"](vm,"start")
assert feedback(True,vm) and env["_flags"]=={"ready"} and blocked(3,0)
assert feedback(True,vm) and not blocked(3,0)
assert env["_invisible"]=={1} and env["_disabled"]=={0}
assert env["_message"]=="Gate unlocked"
items = env["_inventory"]
rules = env["_rules"]
assert rules(vm,"start",[["start","always","","toggleSolid",1],
                         ["start","always","","toggleVisible",1],
                         ["start","always","","toggleEnabled",0]],0,items)
assert blocked(3,0) and not env["_invisible"] and not env["_disabled"]
assert not rules(vm,"signal:s",[["signal:s","always","","emit","s"]],0,items)
ask=[["start","always","","call","prompt"],
     ["start","always","","add","skipped=1"],
     ["function:prompt","always","","emit","sent"],
     ["function:prompt","always","","ask","shop|Go?|Yes|No"],
     ["signal:sent","always","","add","delivered=1"]]
assert not rules(vm,"start",ask,0,items) and env["_dialogue"][0]=="shop"
assert env["_counters"]["delivered"]==1 and "skipped" not in env["_counters"]
env["_dialogue"].clear()
# Count signals separately from their trigger, and drain accepted work on overflow.
for burst in (31,32,33):
    rows=[["start","always","","emit","ping"]]*burst+[["signal:ping","always","","add","seen=1"]]
    env["_counters"]["seen"]=0
    assert rules(vm,"start",rows,0,items)==(burst<=32)
    assert env["_counters"]["seen"]==min(32,burst)
# All outputs of one gate share its first admission. Neither nested calls nor
# the next event may enter it again. A failed chain leaves the cooldown ready.
branches=[["start","once","paid","call","nested"],
          ["function:nested","once","paid","add","unexpected=1"],
          ["start","once","paid","add","award=1"],
          ["start","once","paid","add","bonus=1"]]
for _ in range(2):
    assert rules(vm,"start",branches,0,items)
assert env["_counters"]["award"]==env["_counters"]["bonus"]==1 and "unexpected" not in env["_counters"]
conditions=[["AND","flag","armed"],["AND","cooldown","delay=500"]]
retry=[["start","chain",conditions,"add","success=1"]]
assert rules(vm,"start",retry,0,items) and "delay" not in env["_timers"]
env["_flags"].add("armed")
assert rules(vm,"start",retry,0,items) and "delay" in env["_timers"]
assert rules(vm,"start",retry,0,items) and env["_counters"]["success"]==1
env["_flags"].remove("armed")
del env["_timers"]["delay"]
assert not rules(vm,"start",[["start","always","","trade","Key=2|Coin=3"]],0,items)
assert items=={"Key"} and env["_message"]=="Need Key=2"

# Two enemies execute the same nested definitions. Only the owner of the
# successful interaction should lose shield/HP, and a defeat only pays once.
practice = json.loads((root / "examples/Shield Practice.picoscene").read_text())
enemies = {obj["objectId"]: i for i,obj in enumerate(practice["objects"])}
combat = practice["rules"]
for row in combat:
    if row[0].startswith("success:"):
        row[0] = "success:"+str(enemies[row[0].split(":")[1]])
env["_reset_logic"]()
env.update(_events={i:obj["event"] for i,obj in enumerate(practice["objects"])},
           _logic=combat, _inventory=set(), _ending="", _play_chime=lambda vm: None,
           _x=0, _prompt="", _message="", _arena=None, _done=set(), _inside=set())
assert feedback(True,vm) and env["_message"]=="Blocked!"
assert feedback(True,vm) and env["_message"]=="Hit!"
env["_x"]=4
assert feedback(True,vm) and env["_message"]=="Blocked!"
assert env["_counters"]["@0.hp"]==1 and env["_counters"]["@1.hp"]==2
for i in (0,1):
    env["_x"]=4*i
    for _ in range(4):
        assert feedback(True,vm)
    assert env["_message"]=="Already defeated"
    assert env["_quantity"](env["_inventory"],"Coin")==i+1
    assert env["_counters"]["@%d.hp"%i]==0
env["_events"][1]["required"]="Pass"
combat.append(["denied:1","always","","set","self.locked=1"])
assert feedback(True,vm) and env["_counters"]["@1.locked"]==1
assert "@0.locked" not in env["_counters"]
gate=[["pickup","chain",[["AND","count","Coin=3"],["AND","once","local.paid"]],"give","Key"]]
items=env["_inventory"]
assert rules(vm,"pickup",gate,0,items) and "Key" not in items
env["_give"](items,"Coin")
for _ in range(2):
    assert rules(vm,"pickup",gate,0,items)
assert env["_quantity"](items,"Key")==1
assert rules(vm,"start",[["start","always","","set","local.paid=0"]],0,items)
assert rules(vm,"pickup",gate,0,items) and env["_quantity"](items,"Key")==2

tiles = root / "scene/tile_app.py"
source = ast.parse(tiles.read_text())
source.body = [f for f in source.body if isinstance(f, ast.FunctionDef)]
exec(compile(source,str(tiles),"exec"),env)
env.update(_pause_at=None,_pause_held=False,_wall_clock=None,_pause_offset=0)
# A clear Cinder Crown patrol must work even when no large heap block is
# available. Blocked routes still use the same breadth-first tie order.
allocations = []
def search_buffer(size):
    allocations.append(size)
    return bytearray(size)

patrol = [47,8]
with patch.dict(env, GAME=dict(rows=["."*144]*10), _actors=[patrol], bytearray=search_buffer):
    assert env["_detour"](patrol,49,8) == (1,0)
    assert env["_detour"](patrol,45,8) == (-1,0)
    assert not allocations
    env["_actors"].append([48,8])
    assert env["_detour"](patrol,49,8) == (0,1)
    assert sorted(allocations) == [180,768]
    env["_actors"][1] = [49,8]
    assert env["_detour"](patrol,49,8) == (0,0)

game = json.loads((root / "examples/Market Day.picoscene").read_text())["tiles"]
env.update(GAME=game, _glides={}, json=json, SAVE_ID="test", _mode="walking", BUTTON_UP=3, BUTTON_DOWN=4,
           BUTTON_LEFT=5, BUTTON_RIGHT=6, ticks_add=lambda a,b:a+b, ticks_diff=lambda a,b:a-b)
env["_validate_map"]()
# Optional layers may be absent. Bad cells must never select player or actor art.
minimal = dict(rows=["P..","...","..*"],frames=list(range(4)))
# The follow band lets the player jump or reverse without shifting the view.
axis = env["_follow_axis"]
assert axis(0,5.25,11,40,.27,.53,50)==0
scroll = axis(0,6,11,40,.27,.53,50)
assert 0 < scroll < .7
assert axis(scroll,4,11,40,.27,.53,50)==scroll
assert axis(3,5,10,20,.20,.83,50)==3
assert axis(scroll,39,11,40,.27,.53,50)==29
assert axis(0,0,1,1,.27,.53,50)==0
env.update(GAME=minimal)
env["_validate_map"]()
for change in (dict(rows=["...","...","..*"]), dict(rows=["PP.","...","..*"]),
               dict(layer0=["..."]*3), dict(layer2=["#..","...","..."]),
               dict(layer2=["..."]*2), dict(art=[0]*14,layer1=[".0."]*3),
               dict(art=[0]*14,layer0=["..9"]*3), dict(rows=["P..","...",".."])):
    env["GAME"] = dict(minimal,**change)
    try:
        env["_validate_map"]()
    except ValueError:
        pass
    else:
        raise AssertionError(change)

# A failed first frame and a failed incremental update must both retry in full.
class TileDisplay:
    fail = False
    clears = 0
    def fill_screen(self, color):
        self.clears += 1
    def swap(self):
        if self.fail:
            raise OSError("display unavailable")

display = TileDisplay()
tile_vm = SimpleNamespace(draw=display)
noop_tile = lambda *args:None
with patch.dict(env, GAME=minimal, _safe=(0,0,320,320), _levels=0, _message="", _tile_view=None, _motion=None, _sd_stream=False,
                _player=(0,0), _frame=0, _score=0, _hud=[], _actors=[], _dialogue=[], _tile_cut=None,
                _items=set(), _gems=set(), _window=lambda rows:(0,0,3,3), _score_text=lambda playing:"",
                _player_frame=lambda now:0, _cell=noop_tile, _center=noop_tile,
                _draw_hud=noop_tile, _draw_dialogue=noop_tile):
    for point in ((0,0),(1,0)):
        env["_player"] = point
        display.fail = True
        try:
            env["_draw"](tile_vm)
        except OSError:
            assert env["_tile_view"] is None
        else:
            raise AssertionError("failed swap ignored")
        display.fail = False
        previous = display.clears
        env["_draw"](tile_vm)
        env["_draw"](tile_vm)
        assert display.clears == previous + 1 and env["_tile_view"]
env["GAME"] = game
patrol = json.loads((root / "examples/Gem Patrol.picoscene").read_text())["tiles"]
route = json.loads((root / "examples/Gate Patrol.picoscene").read_text())["tiles"]
indexed = [["start","always","","call","twice|2|points"]]+[["pickup","always","","add","hits=1"]]*24
indexed.append(["function:twice|amount:int|int","always","","return","arg.amount*2"])
env.update(GAME=dict(route,rules=indexed), _mode="walking")
env["_restart"]()
env["_trigger"](vm,"start")
assert env["_indexed_rows"] is indexed and env["_counters"]["points"]==4
env.update(GAME=route, _mode="walking")
env["_restart"]()
assert env["_indexed_rows"] is not indexed and "twice" not in env["_function_signatures"]
for x,y in [(2,1),(2,2),(3,2)]:
    env["_move_cell"](vm,x,y)
assert env["_actors"][0][5] and "Pass" in env["_items"]
saved=env["_capture"]()
for x in range(4,10):
    env["_move_cell"](vm,x,2)
assert env["_actors"][0][4:]==[1,False]
env["_restore"](saved,vm)
assert env["_actors"][0][4:]==[0,True]
env.update(GAME=patrol, _mode="walking")
env["_restart"]()
env["_trigger"](vm,"start")
env["_sprites"]=[None]*(4+len(patrol["actors"]))
env["_motion"]["idle"]="3,120"
assert env["_player_frame"](now)==0
assert env["_move_cell"](vm,2,1)
saved = env["_capture"]()
assert env["_move_cell"](vm,3,1)
assert env["_hp"]==80 and env["_counters"]["hits"]==1
assert env["_tracks"]["sound"][1]==[330,220,165,110]
assert env["_actors"]==[[3,1,1,0],[1,3,1,0],[8,8,1,0]]
env["_restore"](saved,vm)
assert env["_actors"]==[[4,1,1,0],[1,3,1,0],[7,8,1,1]]
env["_actors"][2][0]=10
assert env["_move_cell"](vm,1,1)
assert env["_actors"][2]==[9,8,-1,0] and saved[4][2]==[7,8,1,1]
assert env["_move_cell"](vm,1,2) and env["_move_cell"](vm,1,3)
assert env["_hp"]==100 and env["_tracks"]["sound"][1]==[392,494,587,784]
patrol["actors"][0]["damage"]=100
env["_restart"]()
assert env["_move_cell"](vm,2,1) and not env["_move_cell"](vm,3,1)
assert env["_failed"] and env["_hp"]==0 and "hits" not in env["_counters"]
env.update(GAME=game,_mode="walking")
with TemporaryDirectory() as folder:
    env["__file__"] = str(Path(folder)/"Market.py")
    env["_restart"]()
    env["_trigger"](vm,"start")
    assert not env["_move_cell"](vm,2,1)
    assert env["_tracks"]["sound"][1]==[523,659]
    assert env["_dialogue"][1]=="Trade two coins?"
    env["_choose"](vm,3,False)
    env["_choose"](vm,2,True)
    assert env["_player"]==(1,1) and not env["_flags"]
    env["_player"] = (2,1)
    env["_trigger"](vm,"step")
    env["_timers"]["bell"] = (now+100,500)
    env["_check_zones"](vm)
    now += 500
    env["_choose"](vm,2,True)
    assert env["_quantities"]=={"Coin":1,"Pass":1,"Apple":1}
    assert env["_message"]=="Game saved"
    assert env["_tracks"]["sound"][1]==[587,740,880,1175]
    env["_restart"]()
    now += 1000
    env["_player"] = (1,2)
    env["_check_zones"](vm)
    assert env["_message"]=="Game loaded" and env["_player"]==(2,1)
    assert env["_timers"]=={"bell":(now+100,500)}
    assert env["_zones"]=={"2,1,1,1"} and "Pass" in env["_items"]
    env["_player"] = (3,1)
    env["_trigger"](vm,"step")
    env["_check_zones"](vm)
    assert env["_flags"]=={"paid"}
    env["_trigger"](vm,"pickup")
    assert env["_ending"]=="Market complete" and "Pass" not in env["_items"]
    slot = Path(env["__file__"]+".market.sav")
    valid = json.loads(slot.read_bytes())
    bad_motion = json.loads(slot.read_bytes())["level"]
    bad_motion[3] = {"zoom":100}
    for bad in (dict(level=bad_motion), dict(objectives=1), dict(visits={"removed":{}}), dict(bindings=["x"]),
                dict(musicMode=[]), dict(bag={"Pass":1.5}), dict(timers={"bad":[1.25,0]})):
        slot.write_text(json.dumps(dict(valid, **bad)))
        env["_progress"](vm,"load","market",env["_items"])
        assert env["_message"]=="No compatible save" and env["_player"]==(3,1)
        assert env["_flags"]=={"paid"} and "Pass" not in env["_items"]
    slot.write_text("{")
    env["_progress"](vm,"load","market",env["_items"])
    assert env["_message"]=="No compatible save" and env["_player"]==(3,1)
    env.update(_down="Jump", _pending_tile=["pickup"], _recent_frames={}, _backdrops={}, _checkpoint=valid)
    env["stop"](vm)
    assert env["_down"] is None and env["_checkpoint"] is None
    assert not any(env[k] for k in ("_items","_actors","_tracks","_timers","_pending_tile","_flags"))

env["_reset_logic"]()
env["_ending"] = ""
rows = [["start","always","","call","score"],
        ["start","compare","local.points == -3","add","passed=1"],
        ["function:score","always","","calc","local.points=(-5*2+1)/2+1"],
        ["pressed:use","cooldown","use=500","add","clicks=1"]]
for event in ("start","pressed:use","pressed:use"):
    assert env["_rules"](None,event,rows,0,set())
assert env["_counters"]=={"local.points":-3,"passed":1,"clicks":1}
assert env["_expression"]("-5%3")==-2 and env["_expression"]("5/0")==0
assert env["_expression"]("999999*123")==999999

# Run the platform course with one PicoCalc button per frame. Exercise
# both sides of the collision mask and a checkpoint with movement active.
cloud = json.loads((root / "examples/Cloud Run.picoscene").read_text())["tiles"]
env.update(GAME=cloud, _mode="walking", _sprites=[None]*18, _frame=0, BUTTON_CENTER=2,
           BUTTON_BACK=1, _center_held=False, _last_frame=now, _DIRECTIONS={},
           _draw=lambda vm:None)
env["_restart"]()
env["_trigger"](vm,"start")


def play_button(button,frames=1):
    global now
    for _ in range(frames):
        now += 50
        env["run"](SimpleNamespace(button=button,audio=None))


play_button(-1,24)
assert env["_motion"]["focus"] is None
play_button(2)
assert env["_player_frame"](now) in (4,5)
play_button(-1,16)
play_button(6,10)
assert env["_score"]==1 and env["_counters"]["points"]==10
play_button(-1,12)
assert env["_counters"]["stops"]==1
env["_progress"](vm,"checkpoint","",env["_items"])
play_button(6,12)
assert env["_player"]==(9,7)
env["_progress"](vm,"respawn","",env["_items"])
assert env["_player"][0]<9 and env["_bindings"]["Right"]=="east"
env["_counters"]["points"] = 99
env["_progress"](vm,"respawn","",env["_items"])
assert env["_counters"]["points"] == 10
for x in (9,20):
    for _ in range(50):
        if env["_player"][0]>=x:
            break
        play_button(6)
    assert env["_player"][0]==x
    play_button(3,3)
    assert env["_player"][1]<7
    play_button(6,14)
    assert env["_player"][0]>x+1
play_button(6,30)
assert env["_mode"]=="won" and env["_counters"]["points"]==40

# Drive the exported tile player's actual answer handling, including Center release.
last = dict(title="Last Gem", rows=["#####","#P*.#","#####"], sound=False, rules=[
    ["start","always","","checkpoint",""],
    ["pickup","always","","ask","end|Choose|Continue|Retry"],
    ["choice:end=2","always","","respawn",""],
    ["choice:end=1","always","","ask","confirm|Finish?|Yes|No"],
    ["choice:confirm=1","always","","add","answered=1"],
    ["choice:confirm=2","always","","fail","Declined"]])
for decline in (False, True):
    env.update(GAME=last, _mode="walking", _center_held=False)
    env["_restart"]()
    env["_trigger"](vm,"start")
    assert not env["_move_cell"](vm,2,1) and env["_mode"]=="walking"
    play_button(4)
    play_button(2)
    assert env["_mode"]=="walking" and env["_gems"]=={(2,1)} and env["_score"]==0
    assert not env["_move_cell"](vm,2,1)
    play_button(-1)
    play_button(2)
    assert env["_mode"]=="walking" and env["_dialogue"][0]=="confirm"
    env["_timers"]["pending"]=(now+1000,0)
    play_button(4 if decline else -1)
    play_button(2)
    assert env["_mode"]=="won" and not env["_timers"] and not env["_dialogue"]
    assert env["_failed"]==decline
    if decline:
        assert env["_ending"]=="Declined"
    else:
        assert env["_counters"]["answered"]==1

# A rules-driven exit can be reached with zero gems or after taking the last one.
exit_map = json.loads((root / "examples/Exit Run.picoscene").read_text())["tiles"]
for optional in ("none","collect","skip"):
    rows = exit_map["rows"][:]
    if optional=="collect":
        rows[1] = "#P*........#"
    if optional=="skip":
        rows[7] = "#*.........#"
    env.update(GAME=dict(exit_map,rows=rows), _mode="walking", _center_held=False,
               _DIRECTIONS={3:(0,-1),4:(0,1),5:(-1,0),6:(1,0)})
    env["_restart"]()
    env["_trigger"](vm,"start")
    assert env["_goal_text"]()=="Take the key to the gate"
    play_button(6,9)
    assert env["_score"]==int(optional=="collect") and env["_mode"]=="walking"
    assert env["_message"]=="Find the gold key"
    assert env["_score_text"](True)=={"collect":"Score 1","skip":"Score 0","none":env["_goal_text"]()}[optional]
    play_button(5,7)
    play_button(4,2)
    assert "Key" in env["_items"]
    play_button(3,2)
    play_button(6,7)
    assert env["_mode"]=="won" and env["_ending"]=="Gate unlocked"
    assert len(env["_gems"])==int(optional=="skip")

# A question may pause the step before the pickup or between overlapping zones.
for question in ("step", "pickup", "enter:2,1,1,1"):
    rules = [["start","always","","checkpoint",""],
             [question,"always","","ask","first|Ready?|Yes|Retry"],
             ["choice:first=2","always","","respawn",""],
             ["choice:first=1","always","","ask","next|Continue?|Yes|No"],
             ["choice:next=1","always","","give","Pass"],
             ["enter:2,1,2,1","has","Pass","finish","Through the gate"]]
    env.update(GAME=dict(last,goal="rules",rules=rules), _mode="walking", _center_held=False)
    env["_restart"]()
    env["_trigger"](vm,"start")
    play_button(6)
    assert env["_dialogue"][0]=="first"
    play_button(4)
    play_button(2)
    assert env["_player"]==(1,1) and not env["_pending_tile"] and env["_score"]==0
    play_button(6)
    play_button(2)
    assert env["_dialogue"][0]=="next" and env["_mode"]=="walking"
    play_button(-1)
    play_button(2)
    assert env["_mode"]=="won" and env["_ending"]=="Through the gate"
    assert env["_score"]==1 and not env["_pending_tile"] and env["_items"]=={"Pass"}

# Storage mode follows the running board and actual free heap. Exercise the
# player's seek, eviction and collision paths without requiring native drawing.
from binascii import a2b_base64, b2a_base64
from io import BytesIO

# Partial and exact 256-byte base64 groups must stop at the record boundary.
with patch.dict(env, json=json, a2b_base64=a2b_base64):
    for length in (32, 181, 182, 183, 184, 185, 186, 4096):
        obj = {"a": "x"*length}
        item = b"#@flow "+b2a_base64(json.dumps(obj).encode()).strip()+b"\n"
        for reader in (env["_flow_json"], env["_flow_stream"]):
            assert reader(BytesIO(item+item)) == obj
            try:
                reader(BytesIO(item[:-1]))
            except ValueError:
                pass
            else:
                raise AssertionError("truncated flow accepted")

# Compare strip fallback output even when a chunk crosses a row boundary.
for side in (65, 320):
    image = bytes(i%251 for i in range(side*side))
    data = b"".join(b"#@img "+b2a_base64(image[i:i+side*4])
                    for i in range(0,len(image),side*4))
    actual = bytearray()
    def paint(position, size, pixels):
        assert position == (2+len(actual)%side,3+len(actual)//side)
        assert size == (len(pixels),1) and position[0]+size[0] <= side+2
        actual.extend(pixels)
    with patch.dict(env, Vector=lambda x,y:(x,y), a2b_base64=a2b_base64):
        env["_small_artwork"](SimpleNamespace(image_bytearray=paint),BytesIO(data),2,3,side,side)
        assert actual == image
        if side == 320:
            actual.clear()
            env["_small_artwork"](SimpleNamespace(image_bytearray=paint),BytesIO(data[len(data)//2:]),2,3,side,160)
            assert actual == image[len(image)//2:]

from struct import pack, unpack_from
import gc

with patch.dict(sys.modules, {"picoware_boards": boards}):
    for capable,free,stream in [(False, 2000000, True),(True, 120000, True),(True, 2000000, False)]:
        boards.BOARD_HAS_PSRAM=capable
        with patch.object(gc,"mem_free",return_value=free,create=True):
            player["_configure_display"](draw)
            assert player["_sd_stream"] is stream

storage=dict(json=json, _mono=False, _sd_stream=True, _recent_frames=[], _PALETTE=(0,1,2,3))
for path in [tiles,runtime]:
    functions=ast.parse(path.read_text())
    functions.body=[f for f in functions.body if isinstance(f,ast.FunctionDef)]
    exec(compile(functions,str(path),"exec"),storage)
storage.update(_edges=(),mem_free=lambda:65536)
for size in (10, 11, 28, 32, 10):
    edges=storage["_pixel_edges"](size)
    assert edges==tuple(i*size//8 for i in range(9)) and storage["_pixel_edges"](size) is edges
# Decode a mixed frame both as a native blit and clipped rectangles. Include
# a high RGB565 bit, transparent edges and a cell size not divisible by 8.
storage.update(_PALETTE=(0,0xffff,0x1234,0xabcd),_sd_stream=False)
frame="01122003"*8
storage["_sprites"]=[storage["_spans"](frame)]
assert len(storage["_sprites"][0])==24
bank={}
data=storage["_backdrop"](bank,0,[],11,0)
assert len(data)==242
rects=[]
draw=SimpleNamespace(_fill_rectangle=lambda *args:rects.append(args))
for clip in (None,(2,1,10,9)):
    rects.clear()
    storage["_draw_sprite"](draw,[],0,0,11,0,clip)
    painted=bytearray(242)
    for x,y,w,h,ink in rects:
        for v in range(y,y+h):
            for u in range(x,x+w):
                pos=(v*11+u)*2
                painted[pos:pos+2]=ink.to_bytes(2,"little")
    assert painted==b"".join(storage["_PALETTE"][int(frame[(x*8+7)//11])].to_bytes(2,"little")
        if not clip or (2<=x<10 and 1<=y<9) else bytes(2) for y in range(11) for x in range(11))
    if not clip: assert painted==data
storage.update(_PALETTE=(0,1,2,3),_sd_stream=True)
# Scroll, reverse and seek to a retry point. The window stays the same size
# and every partial column is clipped to the map. Simulate load temporaries.
columns=storage["_paint_columns"]
collect=storage["_tile_collect"]
storage["mem_free"]=lambda:12000
storage["_tile_collect"]=lambda:storage.update(mem_free=lambda:63000)
window={10:1,11:2,12:3}
pattern="123"*16
for pixel in (0,1,7,8,10,31,43,30,300,1):
    rects.clear()
    assert columns(draw,None,window,[],["."*48]*2,[pattern]*2,8,
                   (2,1,26,17),2-pixel,pixel//8,(pixel+31)//8,36864)
    assert len(window["window"])==6
    strip=[]
    for x,y,w,h,ink in rects:
        assert (x,y,h)==(2+len(strip),1,16)
        strip.extend([ink]*w)
    assert strip==[int(pattern[(pixel+i)//8]) for i in range(24)]
# With no RGB565 buffer for slot 1, the ring keeps its decoded runs.
# The same column still paints after eviction from the SD frame cache.
spans=storage["_sprite_spans"]
reads=[]
def read_spans(index,files):
    reads.append(index)
    return storage["_spans"](str(index-9)*64)
storage["_sprite_spans"]=read_spans
mixed={10:None,11:2,12:bytearray(128),"edge":False}
for attempt in range(2):
    rects.clear()
    assert columns(draw,None,mixed,[],["..."],["123"],8,(0,0,16,8),-4,0,3,36864)
    assert rects==[(0,y,4,1,1) for y in range(8)]+[(4,0,8,8,2)]+[(12,y,4,1,3) for y in range(8)]
    assert len(mixed["window"])==5
assert reads==[10,12,12]
storage["_sprite_spans"]=spans
storage["_tile_collect"]=collect
fixed=storage["_fixed_background"]
picture=bytearray(128)
colors={9:0,10:picture}
assert fixed(colors,["00.11"],["....."],8,1,2)==[(1,2,16,0),(25,2,8,picture),(33,2,8,picture)]
for row in ["#....","....*","."*193]:
    assert fixed(colors,["0"*len(row)],[row],8,1,2) is None
assert fixed(colors,["2"],["."],8,1,2) is None
storage["mem_free"]=lambda:32000
assert fixed(colors,["0"],["."],8,1,2) is None
with TemporaryDirectory() as work:
    data=Path(work)/"demo.dat"
    frames=[str(i%3+1)*64 for i in range(18)]
    data.write_bytes(b"".join(b"#@tile "+frame.encode()+b"\n" for frame in frames))
    storage.update(_DATA_FILE=str(data),_backdrops={},_sprites=[i*72 for i in range(len(frames))],mem_free=lambda:65536)
    files=[]
    for invalid in (b"#@tile 0", b"#@tile "+b"8"*64+b"\n"):
        try:
            storage["_read_frame"](BytesIO(invalid),0)
        except ValueError:
            pass
        else:
            raise AssertionError("invalid SD frame accepted")
    for i in [0,1,2,3,4,0,5,1]:
        assert storage["_sprite_spans"](i,files)==storage["_spans"](frames[i])
        assert len(storage["_recent_frames"])<=4
    storage["mem_free"]=lambda:100000
    for i in range(18):
        assert storage["_sprite_spans"](i,files)==storage["_spans"](frames[i])
    assert [entry[0] for entry in storage["_recent_frames"]]==list(range(17,1,-1))
    storage["mem_free"]=lambda:50000
    storage["_sprite_spans"](0,files)
    assert [entry[0] for entry in storage["_recent_frames"]]==[0,17,16,15]
    # Actor-heavy platform scenes keep their visible frames in memory.
    storage["_sprites"].extend(range(16))
    storage["mem_free"]=lambda:55000
    for i in range(18):
        storage["_sprite_spans"](i,files)
    assert len(storage["_recent_frames"])==18
    bank={}
    assert storage["_backdrop"](bank,0,files,28)==1
    assert bank=={0:1}
    storage["mem_free"]=lambda:30000
    evicted=storage["_recent_frames"].pop()[0]
    storage["_sprite_spans"](evicted,files)
    assert len(storage["_recent_frames"])==17
    storage["mem_free"]=lambda:15000
    storage["_sprite_spans"](storage["_recent_frames"].pop()[0],files)
    assert len(storage["_recent_frames"])==4
    assert len(files)==1
    files[0].close()
    batches=b'#@batch [0,-1,"first"]\n#@batch [1,-1,"second"]\n'
    source=BytesIO(batches)
    span=storage["_geometry"](source,len(batches))
    assert span==(0,len(batches)) and source.tell()==len(batches)
    storage.update(_mesh=lambda s:s, _hidden={0}, _invisible=set(), _mesh_cache={}, _cache_left=512,
                   _unpack=lambda s:s, _mesh_from_data=lambda data:data, mem_free=lambda:100000)
    assert list(storage["_stream_batches"](source,span))==[(1,-1,"second")]
    # Only the visible batch is pinned. Revealing the first must still read it.
    assert list(storage["_mesh_cache"])==[batches.index(b"\n")+1]
    single=(0,batches.index(b"\n")+1)
    storage["_hidden"].clear()
    assert list(storage["_stream_batches"](source,single))==[(0,-1,"first")]
    assert list(storage["_stream_batches"](BytesIO(),single))==[(0,-1,"first")]
    assert list(storage["_stream_batches"](BytesIO(),span))==[(0,-1,"first"),(1,-1,"second")]
    storage["_mesh_cache"].clear()
    assert storage["_cache_left"]==0
    assert len(list(storage["_stream_batches"](source,span)))==2 and not storage["_mesh_cache"]
    storage.update(_cache_left=256,_unpack=lambda s:s*38)
    assert len(list(storage["_stream_batches"](source,span)))==2 and not storage["_mesh_cache"]
    # A fragmented heap can reject one decode even with space left in the
    # room budget. Replay that batch once without losing or doubling faces.
    recovered=[]
    def tight_heap(encoded):
        recovered.append(encoded)
        if encoded=="second" and storage["_mesh_cache"]:
            raise MemoryError("no contiguous block")
        return encoded
    storage.update(_cache_left=1024, _unpack=tight_heap, collect=gc.collect)
    assert list(storage["_stream_batches"](source,span))==[(0,-1,"first"),(1,-1,"second")]
    assert recovered==["first","second","second"]
    assert not storage["_mesh_cache"] and storage["_cache_left"]==0
    def exhausted(encoded):
        recovered.append(encoded)
        raise MemoryError("still full")
    storage.update(_unpack=exhausted, _mesh_cache={999:None})
    recovered.clear()
    source.seek(0)
    try:
        list(storage["_stream_batches"](source,span,False))
        raise AssertionError("an exhausted heap must fail")
    except MemoryError:
        assert recovered==["first","first"]
    storage["_sd_stream"]=False
    source.seek(0)
    assert storage["_geometry"](source,len(batches))==[(0,-1,"first"),(1,-1,"second")]
    # Two packed BSP blocks, a partial last block, one empty span and a
    # nonzero room offset. Walk the actual player in both storage modes.
    room = bytearray(b"other room\n#@nodes [17]\n")
    for first in (0, 16):
        block, payload = bytearray(), bytearray()
        for i in range(first, min(first+16, 17)):
            start = len(payload)
            if i != 7:
                payload.extend(('#@batch [%d,-1,"mesh%d"]\n' % (i, i)).encode())
            block.extend(pack("<ffffiiII", 1, 0, 0, 0, i+1 if i<16 else -1, -1, start, len(payload)))
        room.extend(b'#@tree ["'+b2a_base64(block).strip()+b'"]\n'+payload)
    data.write_bytes(room+b"#@end\n")
    drawn = []
    noop = lambda *a: None
    draw = SimpleNamespace(size=SimpleNamespace(x=320,y=320), fill_screen=noop,fill_rectangle=noop,swap=noop)
    storage.update(ROOMS={"room":11}, a2b_base64=a2b_base64, unpack_from=unpack_from,
                   _cache_left=0, _mesh_cache={}, _hidden={8}, _invisible=set(),
                   _unpack=lambda s:s, _mesh_from_data=lambda s:s, _level=SimpleNamespace(
                       render_3d_sprite=lambda mesh,*a:drawn.append(mesh)),
                   _x=1, _z=0, _heading=0, _eye_height=1, _levels=False, _arena=None,
                   _ground=None, _terrain=[], _models={}, _billboards={}, _inventory=set(),
                   _budget=False, _profile=None, _rt=None, _draw_hud=noop, _draw_dialogue=noop,
                   _overlay=noop, ticks_ms=lambda:0,ticks_diff=lambda a,b:a-b,cos=cos,sin=sin,
                   Vector=lambda x,y:SimpleNamespace(x=x,y=y))
    for streaming in (True,False):
        storage["_sd_stream"]=streaming
        storage["_read_room"]("room")
        assert len(storage["_batches"])==(2 if streaming else 17)
        drawn.clear()
        storage["_render_room"](draw)
        assert drawn==["mesh%d"%i for i in range(17) if i not in (7,8)]
    # Mesh-only actors need no per-frame SD open. A single paged shape
    # among them must still supply an open stream to the renderer.
    sources=[]
    with patch.dict(storage, _sd_stream=True, _batches=[], _models={0:0,1:1},
                    _buffers={0:("mesh",None),1:("other",None)},
                    _draw_scene=lambda draw,source=None:sources.append(source is not None and not source.closed)):
        storage["_render_room"](draw)
        storage["_buffers"][1]=(None,None)
        storage["_render_room"](draw)
        assert sources==[False,True]
    # The first chunk misses. Only the second intersects the player's radius.
    data.write_bytes(batches)
    faces={"first":pack("<9fH",4,0,4,5,1,4,4,1,5,0),"second":pack("<9fH",0,0,0,1,1,0,0,1,1,0)}
    storage.update(_unpack=faces.get,unpack_from=unpack_from,_hidden=set(),_arena=None,
                   _rt=None,_pages={},_terrain=[],_solid={},_events={},_scale={},_yaw={})
    for geometry in [span,b"".join(faces.values())]:
        storage["_objects"]=[(0,0,(0,0,0),(5,1,5),0,geometry)]
        assert storage["_blocked"](.3,.3) and not storage["_blocked"](2,2)
