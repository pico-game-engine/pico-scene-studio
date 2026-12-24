"""Run from the world-tests output folder under the Picoware simulator."""
import sys
import os
import time
import gc
sys.path.insert(0,sys.argv[1]+"/src/MicroPython")
sys.path.insert(0,sys.argv[1]+"/simulator/hardware")
import sim_runtime
sim_runtime.configure(sys.argv[1],".","",1,"picocalc-pico2w",0,True,False,False,False,"")
from picoware.gui.draw import Draw

class VM:
    draw = Draw()
    button = -1
    audio = None

vm = VM()
now = 10000

def frame(k=-1):
    global now
    now += 50
    vm.button = k
    g.run(vm)

def tap(k):
    frame(k)
    frame()

def stage(n):
    print(g._room, g._x, g._message, g._counters, g._inventory)
    assert g._counters["$beacon"]==n

import Beacon as g
g.ticks_ms = lambda:now
assert g.start(vm)
stage(1)
assert g._music.startswith("HomePort|")
tap(g.BUTTON_CENTER)
assert g._room.endswith("Lookout.picoscene") and g._music.startswith("Watch|")
for _ in range(18):
    frame(g.BUTTON_UP)
stage(2)
assert 1 in g._invisible and g._rt.machines[1][1]=="taken"
tap(g.BUTTON_DOWN)
tap(g.BUTTON_CENTER)
assert g._message=="Game saved"
path = g.__file__
g.stop(vm)

import BeaconPatch as g
g.ticks_ms = lambda:now
assert g.start(vm)
assert g._events[0]["prompt"]=="Depart"
# Same app path after installing the exported patch.
os.rename(path+".voyage.sav",g.__file__+".voyage.sav")
tap(g.BUTTON_DOWN)
tap(g.BUTTON_DOWN)
tap(g.BUTTON_CENTER)
stage(2)
assert g._restored or g._message=="Game loaded"
assert 1 in g._invisible and g._rt.machines[1][1]=="taken"
tap(g.BUTTON_CENTER)
stage(3)
assert g._music.startswith("Kindle|")
for _ in range(34):
    frame()
assert g._music.startswith("FirstLight|")
assert g._rt.camera[0]=="eye" and not g._rt.keys
assert abs(g._scale[1]-1.2)<.01 and g._message=="Beacon lit"
tap(g.BUTTON_CENTER)
stage(4)
assert g._music.startswith("HomePort|")
assert g._quantity(g._inventory,"Medal")==1
g._trigger(vm,"revisit")
assert g._quantity(g._inventory,"Medal")==1
tap(g.BUTTON_CENTER)
assert g._ending=="You restored the light"
g.stop(vm)

import LoadProbe as g
g.ticks_ms = lambda:now
assert g.start(vm)
assert len(g._timers)==12 and len(g._logic)==136
for i in range(400):
    g._counters["world_state_%06d"%i] = i
for i in range(10):
    frame(g.BUTTON_UP)
gc.collect()
before = minimum = gc.mem_free()
worst = 0
start = time.ticks_us()
for i in range(60):
    t = time.ticks_us()
    frame(g.BUTTON_UP)
    worst = max(worst,time.ticks_diff(time.ticks_us(),t))
    minimum = min(minimum,gc.mem_free())
elapsed = time.ticks_diff(time.ticks_us(),start)
print("Simulator only. 60 updates, 50 ms game clock step. Mean us",elapsed//60,
      "max us",worst,"heap before",before,"minimum sampled",minimum)
assert all(g._counters["tick%d"%i]==70 for i in range(12))
tap(g.BUTTON_DOWN)
assert g._message=="Game saved"
g._counters.clear()
tap(g.BUTTON_LEFT)
assert g._message=="Game loaded"
assert all(g._counters["world_state_%06d"%i]==i for i in range(400))
print("Probe",len(g._logic),"actions",len(g._timers),"timers",os.stat(g.__file__+".probe.sav")[6],"save bytes")
g.stop(vm)
g.stop(vm)

# Use the exported player to exercise typed returns and streamed road heights.
import RoadProbe as g
g.ticks_ms = lambda:now
assert g.start(vm)
assert g._counters["points"]==10 and g._counters["rich"]==1
for z,active,height in ((0,1,0),(42,1,2),(84,2,4),(210,1,2),(0,1,0)):
    g._z = z
    g._stream()
    assert len(g._pages.roads)==active
    assert abs(g._ground_at(0,z)-height)<.01
    assert not g._blocked(0,z)
    frame()
assert len(g._pages)==1003
for x,z,slot in ((-406.5,-406.5,3),(349.5,349.5,993),(-406.5,-406.5,3)):
    g._x,g._z = x,z
    g._stream()
    assert slot in g._pages.live and len(g._pages.live)<10
    assert (993 if slot==3 else 3) not in g._pages.live
    assert g._blocked(x,z)
print("Typed reward, 3 road segments and 1,000 streamed lots passed")
g.stop(vm)
