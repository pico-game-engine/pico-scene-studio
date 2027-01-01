"""Gameplay and paging checks for the SD runtime without an LCD."""
import math
from pathlib import Path
from types import SimpleNamespace
import sys
import types

root = Path(__file__).resolve().parents[1] / "scene"
now = 0
env = dict(vars(math), ticks_ms=lambda:now, ticks_diff=lambda a,b:a-b, ticks_add=lambda a,b:a+b,
           _inventory=set(), _events={}, _done=set(), _inside=set(), _hidden=set(), _room="room",
           _billboards={}, _ending="", _failed=False, _message="", _x=4, _z=0, collect=lambda:None,
           _ground_at=lambda x,z:0, Vector=lambda x,y:(x,y))
exec((root/"gameplay.py").read_text(),env)
exec((root/"actors.py").read_text().replace("from gc import mem_free",""),env)
objects = [(x,0,(-.5,0,-.5),(.5,1,.5),0,None) for x in (0,2)]
env.update(_objects=objects,_models={0:0,1:0},_buffers={0:(None,objects[0])})
env["_clear_actors"]()
env["_models"].update({0:0,1:0})
env["_buffers"][0] = (None,objects[0])
env["_pairs"].append(("collision:0|1",0,1))
env["_logic"] = [["collision:0|1","always","","hurtPlayer","15"],
                 ["hurt","healthBelow","90","add","hits=1"]]
act = env["_actor"]
act("patrol",0,"3,0,2")
for _ in range(5):
    now += 100
    env["_advance_actors"]()
assert objects[0][:2]==(1,0)
assert env["_collisions"](None) and env["_hp"]==85 and env["_counters"]["hits"]==1
assert not env["_collisions"](None)
act("idle",0,"")
act("move",0,"-1,0")
assert not env["_collisions"](None)
act("move",0,"1,0")
assert env["_collisions"](None) and env["_hp"]==70
act("rotate",0,"90")
assert math.isclose(env["_yaw"][0],math.pi/2)
act("duplicate",0,"-2,1")
assert objects[2][:2]==(-1,1) and env["_copies"]=={2:0}
act("destroy",2,"")
assert 2 in env["_hidden"]
act("spawn",0,"3,2")
assert len(objects)==3 and objects[2][:2]==(3,2) and 2 not in env["_hidden"]
for op in ("follow","chase","flee","wander"):
    old = objects[0][:2]
    act(op,0,"1" if op=="follow" else "10,1")
    now += 100
    env["_advance_actors"]()
    assert old!=objects[0][:2]
env["_rules"](None,"contact:0",[["contact:0","always","","destroy",[0,""]]],0,set(),instance=2)
assert 2 in env["_hidden"] and 0 not in env["_hidden"]

# Reuse the firing copy itself, without the optional room tools.
env["_timers"].update({"global":(100,100),"@2.tick":(100,100),"@20.tick":(100,100)})
env["_counters"]["@2.calls"] = 1
act("duplicate",2,"1,0")
assert env["_copies"]=={2:0} and env["_models"][2]==0 and 2 not in env["_hidden"]
assert "@2.calls" not in env["_counters"] and set(env["_timers"])=={"global","@20.tick"}
env["_timers"].clear()
items=set()
for n in (1,2):
    env["_timers"]["@2.tick"]=(100,100)
    env["_strike"](2,"1,1,Coin,-",items,[],[32,32,True])
    assert 2 in env["_destroyed"] and not env["_timers"] and env["_quantity"](items,"Coin")==n
    act("spawn",1,"1,0")
    assert "@2.$hp" not in env["_counters"] and env["_copies"][2]==1
env["_billboards"][1] = [0,2,0,0,0,1,1,1]
env["_events"][1] = {"id":"source"}
act("destroy",2,"")
act("spawn",1,"0,0")
for _ in range(31):
    act("duplicate",0,"1,0")
for _ in range(3):
    act("destroy",2,"")
    act("spawn",2,"4,3")
    assert len(env["_copies"])==32 and env["_billboards"][2][1:3]==[4,3]
    assert env["_events"][2]["id"]=="source@2"
env["_billboards"].clear()
env["_events"].clear()

# A note is scheduled once per deadline. Effects briefly take precedence.
audio = types.ModuleType("picoware.system.audio")
audio.AudioNote = lambda hz,unused,ms:(hz,ms)
sys.modules[audio.__name__] = audio
notes=[]
vm=SimpleNamespace(audio=SimpleNamespace(play_note=notes.append))
rules=[["start","always","","music","test|80|440,0,660"],
       ["pickup","always","","sound","coin|50|880"],
       ["step","always","","stopMusic",""]]
for event in ("start","pickup"):
    env["_rules"](vm,event,rules,0,set())
assert notes==[(440,80),(880,50)]
for _ in range(3):
    now+=80
    env["_tick_audio"](vm)
assert notes[-2:]==[(660,80),(440,80)]
env["_rules"](vm,"step",rules,0,set())
assert not env["_tracks"]
rows = [["start","always","","health","8"],["start","always","","hurtPlayer","20"],
        ["death","always","","fail","Down"]]
assert not env["_rules"](vm,"start",rows,0,set()) and env["_ending"]=="Down" and env["_failed"]

# A patrol must detour around the crate before responding to recall.
env["_clear_actors"]()
objects[:] = [(3,0,(-.2,0,-.2),(.2,1,.2),0,None)]
env["_models"][0] = 0
env["_buffers"][0] = (None,objects[0])
env["_obstacles"].append((-1,-1,1,1))
env["_x"],env["_z"] = -5,0
act("route",0,"2;-3,0;-3,3;3,3;3,0")
for _ in range(75):
    now += 50
    env["_advance_actors"]()
    x,z = objects[0][:2]
    assert abs(x)>1 or abs(z)>1
assert x<-2.9 and env["_motions"][0][7]==1
act("navigate",0,"3")
for _ in range(25):
    now += 50
    env["_advance_actors"]()
assert objects[0][0]<-4.45

# Compare packed pages to a full scan, including negative cells and a round trip.
pages = env["_PageGrid"]()
positions = [(i*4+2,j*4+2) for i in range(-12,13) for j in range(-12,13)]
for i,(x,z) in enumerate(positions):
    pages.add(i,(x,z,0,0))
assert len(pages)==625 and sum(len(data) for column in pages.cells.values() for data in column.values())==625*16
for cx,cz in [(0,0),(22.8,0),(-8,-8),(0,0)]:
    expected = {i for i,(x,z) in enumerate(positions) if (cx-x)**2+(cz-z)**2<=49}
    assert {row[0] for row in pages.nearby(cx,cz,7)}==expected
pages.clear()
assert not pages and not pages.cells

# Adjacent cells share a reader with model loads. A dense cell spans
# multiple bounded blocks and must not enter the small-cell cache.
from base64 import b64encode
from binascii import a2b_base64
from io import BytesIO
from struct import pack
env["a2b_base64"] = a2b_base64
def block(first,count):
    return b"#@block "+b64encode(b"".join(pack("<HfffH",i,i,0,0,1) for i in range(first,first+count)))+b"\n"
data = block(0,24)+block(24,7)
pages.source = BytesIO(data+block(31,1))
pages.pitch = 84
pages.index(pages.source,False,0,0,31,len(data))
pages.index(pages.source,True,0,0,1,len(block(31,1)))
assert {row[0] for row in pages.nearby(0,0,12)}==set(range(13))|{31}
assert list(pages.cache)==[len(data)]
pages.source = BytesIO(data[:-2])
try:
    list(pages.nearby(0,0,12))
    raise AssertionError("Truncated placement accepted")
except ValueError:
    pass
pages.clear()

exec((root/"frame_profile.py").read_text().replace("from time import ticks_us",""),env)
exec((root/"room_tools.py").read_text(),env)
env.update(_heading=0,_eye_height=1.4,_eye_offset=1.4,_x=0,_z=0,_blocked=lambda x,z:False,
           _hidden=set(),_solid={},_copies={},_counters={},_ending="",_hp=100,
           BUTTON_UP=1,BUTTON_DOWN=2,BUTTON_LEFT=3,BUTTON_RIGHT=4,
           ticks_us=lambda:now*1000,mem_free=lambda:81920,_frame_cost=7)
rt = env["_rt"] = env["_RoomTools"]()
objects[:] = [(2,0,(-1,0,-1),(1,.5,1),0,None)]
rt.attach("box",0,"2,1,3,0.55,2,0,platform")
rt.attach("machine",0,"idle;idle,touch,ready,reward,2")
rules = [["start","always","","invoke",[0,"count"]],
         ["start","always","","invoke",[1,"count"]],
         ["function:count","always","","add","self.calls=1"],
         ["function:reward","inState","ready","call","count"]]
assert env["_rules"](vm,"start",rules,0,set())
for _ in range(2):
    assert env["_rules"](vm,"contact:0",rules,0,set(),instance=0)
assert env["_counters"]=={"@0.calls":2,"@1.calls":1}
assert rt.machines[0][2]==2
env["_copies"][1]=0
objects.append(objects[0])
act("destroy",1,"")
act("duplicate",0,"0,0")
assert rt.machines[1][1]=="idle" and "@1.calls" not in env["_counters"]
act("destroy",1,"")
act("duplicate",1,"0,0")
assert rt.machines[1][1]=="idle" and rt.boxes[1]==rt.boxes[0]
rt.attach("machine",1,"idle;idle,use,active,missing,0")
env["_rules"](vm,"start",[["start","always","","notify",[1,"use"]]],0,set())
assert env["_message"]=="Missing handler for function:missing"
rt.boxes.pop(1)
rt.command("body","18,4,22,18")
rt.command("leap","7")
rt.tick(-1)
assert rt.vy==7 and not rt.grounded
for i in range(20):
    now += 50
    rt.tick(1 if i<11 else -1)
assert rt.grounded and rt.ride==0 and math.isclose(rt.feet,.55)
rt.command("particles","sparks,12,100,150,150")
rt.command("rig","fixed,4,2,1,90,100")
now += 100
rt.tick(-1)
assert not rt.effect and rt.view()==(4,2,1,math.pi/2)
assert env["_rules"](vm,"start",[["start","always","","profile","on"]],0,set())
profile = env["_profile"]
profile.action(2,now*1000-75)
screen = SimpleNamespace(len=lambda text:len(text)*6,fill_rectangle=lambda *a:None,text=lambda *a:None)
for i in range(25):
    now += 40
    profile.show(screen)
assert profile.hot==2 and profile.history==[(40,80)]*24
restored = env["_RoomTools"]()
restored.restore(rt.snapshot())
assert restored.ride==0 and restored.machines==rt.machines
env["_leave_room"]()
assert env["_profile"] is None

# Pursuit records the last visible point. A lost target cannot steer the guard.
exec((root/"adventure.py").read_text(),env)
env.update(_x=2,_z=0,_obstacles=[],_legs={},_cues=[],_objects=objects)
env["_begin_motion"]("guard",0,"4,90,0,1,seen,lost,1;0,2;2,2",0,0)
guard=env["_motions"][0]
watch=env["_watch"]
assert watch(0,guard,0,0,2,now,.2)==(2,0)
env.update(_x=-3,_z=0)
assert watch(0,guard,0,0,3,now+200,.2)==(2,0)
assert env["_cues"]==["seen","lost"]
watch(0,guard,0,0,3,now+1000,.8)
assert watch(0,guard,0,0,3,now+1200,.2)==(0,2)
assert env["_cues"]==["seen","lost"]

# The late contact test uses current counters. Changing a lane mid-flight
# changes the outcome without changing the sampled path.
env["_clear_actors"]()
env["_models"].update({0:0,1:0})
objects[:] = [(x,0,(-.5,0,-.5),(.5,1,.5),0,None) for x in (0,2)]
env["_buffers"][0] = (None,objects[0])
env["_children"][0]=[1]
env["_counters"].update(Lane=2, Ball=1)
env["_lob"](0,"Lane*100,300,0,100,1000,60,Lane==Ball,hit,miss",None,None)
flight=env["_motions"][0]
assert not env["_animate"](0,flight,.3)
assert math.isclose(objects[0][4],1) and math.isclose(objects[1][4],1)
assert not env["_animate"](0,flight,.3) and math.isclose(objects[0][4],0)
env["_counters"]["Ball"]=2
assert env["_animate"](0,flight,.4)
test,hit,miss=env["_cues"].pop()[1:].split("~")
assert (hit if env["_expression"](test,True) else miss)=="hit"
assert objects[0][:2]==(2,3) and objects[1][:2]==(4,3)
env["_pose"](0,2,3,math.pi/2)
assert math.isclose(objects[1][0],2) and math.isclose(objects[1][1],5)

# The mask is MSB first. A scaled transparent gap must never reach the LCD.
env["Vector"]=lambda x,y:SimpleNamespace(x=x,y=y)
runs=[]
screen=SimpleNamespace(image_bytearray=lambda p,size,data:runs.append((p.x,p.y,bytes(data))))
env["_blit_mask"](screen,(0,0,4,4,2,bytes([1,2,3,4,0x90])),0,0,4,4)
assert runs==[(0,0,b'\1\1'),(0,1,b'\1\1'),(2,2,b'\4\4'),(2,3,b'\4\4')]
# Enlarged billboards can use native solid rectangles. Compare fractional
# scales, crop edges and holes against the original per-pixel mask sampling.
for left,top,w,h in [(-2.2,-1.7,11.3,9.2),(0,0,9,10),(-1.5,0,13,12)]:
    pixels={}
    def fill_rect(p,size,rgb):
        for y in range(p.y,p.y+size.y):
            for x in range(p.x,p.x+size.x):
                assert (x,y) not in pixels
                pixels[x,y]=rgb
    screen.fill_rectangle=fill_rect
    env["_blit_mask"](screen,(left,top,w,h,2,bytes([0xe0,0,0,3,0x90])),1,1,8,7)
    assert pixels=={(x,y):0xf800 if x+.5<left+w/2 else 31
                    for y in range(1,7) for x in range(1,8)
                    if (x+.5<left+w/2)==(y+.5<top+h/2)}
profile.render(1,now*1000-13)
profile.render(1,now*1000-10)
assert profile.draws=={1:23}

# A cutscene holds its own elapsed time. Skipping seeks the final pose
# without replaying past cues or firing pending cues.
for skip_at,expected in [(0,0),(900,1),(None,1)]:
    now=0
    env["_clear_actors"]()
    env["_rt"]=env["_RoomTools"]()
    objects[0]=(2,0,(-.5,0,-.5),(.5,1,.5),0,None)
    env.update(_objects=objects,_models={0:0},_buffers={0:(None,objects[0])},_counters={},_audio_clock={},_timers={})
    events=[]
    env["_trigger"]=lambda vm,event:events.append(event)
    env["_audio_action"]=lambda vm,op,arg:events.append(op)
    path="0,0,0,0,0,1,-;1500,0,0,1,0,1,-"
    env["_start_cut"](["Tower",1500,[[0,path],[-1,path]],[[750,"sound","Bell|120|880"]]])
    if skip_at!=0:
        now=900
        env["_step_cut"](None,False)
        assert math.isclose(objects[0][4],.6)
    now=skip_at if skip_at is not None else 1800
    env["_step_cut"](None,skip_at is not None)
    assert events==["sound"]*expected+["signal:TowerDone"]
    assert objects[0][4]==1 and env["_rt"].cut is None
    assert env["_counters"]["TowerSkipped"]==int(skip_at is not None)

# A cutaway must never run the set's logic, replace caller objects, or
# leak visibility changes. Exercise the regular SD reader with a tiny set.
import ast
import io
import json
runtime = root/"picocalc_app.py"
source = ast.parse(runtime.read_text())
source.body = [f for f in source.body if isinstance(f,ast.FunctionDef)
               and f.name in ("_read_room","_draw","_swap_scenery","_draw_set")]
exec(compile(source,str(runtime),"exec"),env)
records = (b'#@start [17,22,45,2,1]\n#@rules [["start","always","","add","wrong=1"]]\n'
           b'#@sprite [0,16,1,1,0,false,0]\n#@billboard [0,1,0,0,0,1,1,1]\n#@end\n')
def render_set(draw):
    assert env["_billboards"][0][1]==1 and not env["_hidden"]
    assert not env["_models"] and not env["_invisible"]
    assert env["_rt"] is None and env["_x"]==0

env.update(_DATA_FILE="data",ROOMS={"@set/room":0},open=lambda *_:io.BytesIO(records),
           _mesh_cache={},_batches=[],_sprites={},_frames={},_terrain=[],_ground=None,
           _hidden={0},_invisible={0},_eye_height=2,_heading=.2,_render_room=render_set,json=json)
caller = {k:env[k] for k in ("_rt","_objects","_logic","_models","_sprites","_hidden","_invisible","_x","_z","_heading")}
for skip in (False,True):
    events.clear()
    env["_start_cut"](["Set",1500,[[-1,path]],[],"@set/room"])
    env["_draw"](None)
    env["_draw"](None)
    now+=100 if skip else 1501
    env["_step_cut"](None,skip)
    assert events==["signal:SetDone"] and env["_counters"]["SetSkipped"]==int(skip)
    assert all(env[k] is value for k,value in caller.items())
