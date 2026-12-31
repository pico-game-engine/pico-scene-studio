"""Run the same overlapping props on CPython and Picoware desktop MicroPython.
Run from the checkout root. --profile reports median cost per sensor poll.
"""
import sys
import gc
import math
from math import cos,sin,radians,sqrt
if sys.implementation.name=="micropython":
    from time import ticks_us,ticks_diff
else:
    import time
    ticks_us = lambda:int(time.perf_counter()*1000000)
    ticks_diff = lambda a,b:a-b

now = 0
ticks_ms = lambda:now
ticks_add = lambda a,b:a+b
for unit in ("gameplay","actors","prop_triggers","adventure","room_tools"):
    with open("scene/"+unit+".py") as f:
        source = f.read()
    if sys.implementation.name!="micropython":
        source = source.replace("from gc import mem_free","")
    exec(source)
    del source
    gc.collect()

_rt = None
_x,_z,_heading,_held = 0,0,0,False
_ground_at = lambda x,z:0
_objects = [(1,0,(-.5,0,-.5),(.5,1,.5),0,None)]*2
_hidden,_inventory,_open_targets,_billboards = set(),set(),{},{}
_ending,_room,_events,_inside,_done = "","test",{},set(),set()
_logic = []
def listen(kind,arg="",cm=0,ms=0,angle=0,once=0,wait=0):
    event = "watch:0|"+kind+"|"+arg+"|"+str(cm)+"|"+str(ms)+"|"+str(wait)+"|"+str(once)+"|"+str(angle)+"|180"
    _subscribe(event)
    _logic.append([event,"always","","add",kind+"=1"])

def poll():
    global now
    now += 100
    _collisions(None)

def count(k):
    return _counters.get(k,0)

for k in ("enter","leave","near","hold","release","look","seen","lost"):
    listen(k,cm=200,ms=200 if k in ("near","hold") else 0,angle=60 if k in ("look","seen","lost") else 0,once=int(k=="enter"))
for k in ("contact","exit","stay"):
    listen(k,ms=200 if k=="stay" else 0)
for k in ("collision","separate"):
    listen(k,"1")
for k in ("start","revisit","spawn","destroy","damage","defeat","moved","animated","waypoint"):
    listen(k)
for k in ("timer","signal","stateIn","stateOut"):
    listen(k,"bell")
_index_rules(_logic)
assert len(_logic)==26
_rules(None,"start",_logic,0,_inventory)
_rules(None,"signal:bell",_logic,0,_inventory)
_rules(None,"timer:bell",_logic,0,_inventory,instance=0)
poll()
for k in ("collision","enter","near","look","seen","start","timer","signal"):
    assert count(k)==1,k
_held = True
poll()
assert count("hold")==0
poll()
assert count("hold")==1 and count("near")==2
_held = False
poll()
assert count("release")==1
_x = 1
poll()
assert count("contact")==count("stay")==1
poll()
poll()
assert count("stay")==2
_x = -5
_actor("move",1,"5,0")
poll()
assert count("exit")==count("leave")==count("lost")==count("separate")==1
_x = 0
poll()
assert count("enter")==1 and count("seen")==2
_rules(None,"revisit",_logic,0,_inventory)
_rt = _RoomTools()
_rt.attach("machine",0,"bell;bell,use,off,-,0")
_rt.transition(0,"use")
_rt = None
_models[0] = 0
_buffers[0] = (None,_objects[0])
_actor("duplicate",0,"10,0")
_actor("route",0,"1;1,0;2,0")
_advance_actors()
_actor("timeline",0,"0,0,0,0,0,1,-;100,1,0,0,0,1,-")
now += 150
_advance_actors()
poll()
for kind in ("revisit","stateIn","stateOut","waypoint","animated","spawn"):
    assert count(kind)==1,kind
_actor("move",0,"1,0")
_strike(0,"1,1,-,-",_inventory,[],[32,32,True])
poll()
assert count("damage")==count("defeat")==count("destroy")==count("moved")==1

# A question suspends the rest of the batch. Continuing delivers each edge exactly once.
_clear_actors()
_x = 0
_objects = [(0,0,(-.5,0,-.5),(.5,1,.5),0,None)]*2
_hidden.clear()
_pairs.extend([("contact:0",0,-1),("contact:1",1,-1)])
_logic = [["contact:0","always","","ask","first|Ready?|Yes|No"],["contact:1","always","","add","reward=1"]]
poll()
assert _dialogue and not count("reward")
_dialogue.clear()
poll()
poll()
assert count("reward")==1
# Deliberate signal feedback must not grow the backlog on each poll.
_clear_actors()
_logic = []
listen("signal","echo")
_logic[0][3:] = ["emit","echo"]
_logic.append(list(_logic[0]))
_rules(None,"signal:echo",_logic,0,_inventory)
for _ in range(10):
    poll()
assert len(_pending_props)==64
# Bound old snapshots and new bursts at ingestion, retaining FIFO order.
_clear_actors()
_logic = [["contact:0","always","","add","accepted=1"]]
_restore_actors([[],[],[],[["contact:0",0]]*512+[["extra",0]]])
assert len(_pending_props)==512 and _pending_overflow
assert not _queue_prop("extra",0)
for _ in range(8):
    poll()
assert count("accepted")==512 and not _pending_props and not _pending_overflow
assert _message=="Object event limit reached"
assert _queue_prop("contact:0",0)
poll()
assert count("accepted")==513
# Multiple subscriptions share geometry only within the current poll.
_clear_actors()
_rt = _RoomTools()
_logic = []
_x = 5
_pairs.append(("contact:0",0,-1))
listen("exit")
listen("stay",ms=200)
samples = []
def _ground_at(x,z):
    samples.append(x)
    return 0
poll()
assert not samples
_x = 0
poll()
assert samples==[0]
poll()
assert samples==[0,0]
_rt.gravity = 1
_rt.feet = 3
before = count("exit")
poll()
assert count("exit")==before+1 and len(samples)==2
_rt = None
_ground_at = lambda x,z:0
print("Object trigger branches and simultaneous contacts passed")
if "--profile" in sys.argv:
    _clear_actors()
    _objects = [(10,0,(-.5,0,-.5),(.5,1,.5),0,None)]*132
    for copies in (0,32):
        _instances_by_source.clear()
        _copies.clear()
        _pairs.clear()
        for i in range(copies):
            _copies[i+100] = i
        for i in range(100):
            _pairs.append(("contact:"+str(i),i,-1))
        poll()
        times = []
        for _ in range(7):
            gc.collect()
            start = ticks_us()
            for j in range(100):
                poll()
            times.append(ticks_diff(ticks_us(),start)/100)
        print("100 contact misses,",copies,"copies,",sorted(times)[3],"us/poll")
