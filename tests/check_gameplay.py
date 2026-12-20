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
exec((root / "scene/gameplay.py").read_text(), env)

feedback, blocked = env["_feedback"], env["_blocked"]
assert blocked(3, 0)
assert feedback(True, None) and not blocked(3, 0)
now = 4000
assert feedback(True, None) and env["_counters"]["uses"] == 2
assert env["_message"] == "Timer restarted"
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
exec((root / "scene/arena.py").read_text(), env)
env.update(_heading=0, BUTTON_BACK=1, BUTTON_CENTER=2,
           TILES=False, LEVELS={}, _screen={"kind": "level", "to": ["Completed", "Failed"]})
for action, expected in [("finish", "Completed"), ("fail", "Failed"), (None, "Failed")]:
    result = []
    arena = env["Arena"].__new__(env["Arena"])
    arena.__dict__.update(last=now, started=True, time=0, cooldown=0, hurt=0, hit_ms=0,
                          rivals=[[3, 0, 1, 0, 1, 0, True]], cover=[], score=0, attacker=0,
                          due=0, shield=1)
    env.update(_arena=arena, _failed=False, _ending="", _previous=0,
               _logic=[["damage", "shield", "0", action, "Done"]] if action else [],
               _visit=lambda vm, choice: result.append(choice))
    vm = SimpleNamespace(button=2)
    arena.update(False, vm)
    env["run"](vm)
    assert result == [expected], result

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
game = json.loads((root / "examples/Market Day.picoscene").read_text())["tiles"]
env.update(GAME=game, json=json, SAVE_ID="test", _mode="walking", BUTTON_UP=3, BUTTON_DOWN=4,
           BUTTON_LEFT=5, BUTTON_RIGHT=6, ticks_add=lambda a,b:a+b, ticks_diff=lambda a,b:a-b)
with TemporaryDirectory() as folder:
    env["__file__"] = str(Path(folder)/"Market.py")
    env["_restart"]()
    env["_trigger"](vm,"start")
    env["_player"] = (2,1)
    env["_check_zones"](vm)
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
    Path(env["__file__"]+".market.sav").write_text("{")
    env["_progress"](vm,"load","market",env["_items"])
    assert env["_message"]=="No compatible save" and env["_player"]==(3,1)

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
        env["run"](SimpleNamespace(button=button))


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
