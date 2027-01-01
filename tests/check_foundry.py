"""Round-trip playable charts, mixed levels and virtual MIDI transport."""
from pathlib import Path
import tempfile
import time
import sys
import subprocess
import zipfile
from check_integrity import editor, reject, HERE


def rhythm(work):
    with editor(work) as s:
        c = s.call
        c("project.create", path="Empty", preset="rhythm")
        blank = c("tiles.inspect")["map"]
        assert blank["beatmap"] == {"lanes":7,"notes":[]} and not blank.get("rules")
        assert all(set(pic) == {"0"} for pic in blank["frames"])
        assert c("play.start")["tile"]["mode"] == "playing"
        assert not c("play.inspect")["tile"]["beatmap"]["hits"]
        c("play.stop")
        for bad in ([[0, 4, 0]], [[0, 0, 3], [3, 0, 0]], [[1, 0, 0], [0, 1, 0]]):
            reject(s, "tiles.edit", revision=c("studio.status")["revision"], beatmap={"notes": bad})
        for bad in (dict(lanes=6, notes=[]), dict(lanes=7,notes=[[0,7,0]]),
                    dict(lanes=7,notes=[],keys=[60,62,64,65]),
                    dict(lanes=7,notes=[],keys=[60,62,64,65,67,69,69])):
            reject(s,"tiles.edit",revision=c("studio.status")["revision"],beatmap=bad)
        # Notes, both score nodes and their layout travel as one edit.
        pattern = dict(lanes=7, notes=[[2,0,0],[6,4,3],[16,6,0]], shift=16, stepMs=140,fastMs=90)
        preview = s.edit("tiles.edit",beatmap=pattern,preview=True)
        assert preview["linked"] and "262:120" in preview["startClip"] and "392:360" in preview["startClip"]
        assert "494:120" in preview["shiftClip"] and not c("tiles.inspect")["startClip"]
        first=s.edit("tiles.edit",beatmap=pattern)
        assert first["startClip"]==preview["startClip"]
        reject(s,"tiles.edit",revision=c("studio.status")["revision"],beatmap=dict(pattern,shift=7))
        rules=c("graph.list")["rules"]
        assert len(rules)==2
        music=next(n for n in c("graph.list")["nodes"] if n.get("value")==first["startClip"])
        changed="Custom|130|262,0,330,0"
        s.edit("graph.update_node",nodeId=music["nodeId"],value=changed)
        assert not c("tiles.inspect")["linked"]
        assert s.edit("tiles.edit",beatmap=pattern,preview=True)["startClip"]==changed
        s.edit("studio.undo")
        assert c("tiles.inspect")["linked"]
        derived=s.edit("tiles.edit",fromMusic=True,preview=True)
        assert not derived["linked"] and derived["map"]["beatmap"]["notes"]==pattern["notes"]
        assert c("tiles.inspect")["linked"]
        edits=dict(pattern,notes=[[1,1,0]],shift=0,stepMs=130)
        second=s.edit("tiles.edit",beatmap=edits)
        assert second["startClip"].startswith("Beat|T1|520000:") and not second["shiftClip"]
        assert len(c("graph.list")["rules"])==1
        s.edit("studio.undo")
        assert c("graph.list")["rules"]==rules
        assert not s.edit("tiles.edit",beatmap={})["startClip"]
        assert not c("graph.list")["rules"]
        s.edit("studio.undo")
        manual="Test|130|0,262,294,0,494"
        reject(s,"tiles.edit",revision=c("studio.status")["revision"],startClip="broken")
        track=s.edit("tiles.edit",startClip=manual,beatmap=edits,fromMusic=True)
        assert not track["linked"] and track["map"]["beatmap"]["notes"]==[[1,0,0],[2,1,0],[4,6,0]]
        reject(s,"tiles.edit",revision=c("studio.status")["revision"],beatmap=dict(edits,linked=True))
        assert s.edit("tiles.edit",beatmap=dict(edits,linked=True),replaceMusic=True,preview=True)["linked"]
        assert s.edit("tiles.edit",beatmap=dict(edits,linked=False),preview=True)["startClip"]==manual
        s.edit("studio.undo")
        s.edit("studio.undo")
        assert c("tiles.inspect")["map"]==blank and not c("graph.list")["rules"]
        extra = dict(format=0, division=480, tracks=[[
            [0,"904364"],[0,"904564"],[0,"904764"],[120,"804300"],[120,"804500"],[120,"804700"]]])
        assert s.edit("tiles.edit",song=extra,preview=True)["map"]["beatmap"]["notes"]==[[0,4,0],[0,5,0],[0,6,0]]
        for lane, key in enumerate(("9","O","0"),4):
            s.edit("tiles.edit",beatmap=dict(lanes=7,notes=[[0,lane,0]],window=240))
            c("play.start")
            assert c("play.input",key=key)["tile"]["beatmap"]["hits"]==1
            c("play.stop")
            s.edit("studio.undo")
            assert c("tiles.inspect")["map"]==blank
        song = dict(format=0, division=480, tracks=[[
            [0,"ff5107a120"], [0,"903c64"], [120,"803c00"], [480,"904040"], [840,"804000"]]])
        draft = s.edit("tiles.edit", song=song, preview=True)["map"]["beatmap"]
        assert draft["notes"] == [[0,0,0], [4,2,3]] and draft["stepMs"] == 125
        assert c("tiles.inspect")["map"] == blank
        s.edit("tiles.edit", song=song, track=0)
        s.edit("studio.undo")
        assert c("tiles.inspect")["map"] == blank
        s.edit("tiles.edit", beatmap=dict(notes=[[0,0,0]],window=240))
        c("play.start")
        state = c("play.input", key="Left")["tile"]
        assert state["beatmap"]["hits"] == 1
        time.sleep(.6)
        assert c("play.inspect")["tile"]["mode"] == "finished"
        c("play.stop")
        s.edit("scene.save", overwrite=True)
        s.edit("project.create_level", kind="room", name="Lobby")
        s.edit("project.create_level", kind="rhythm", name="Band")
        assert c("tiles.inspect")["map"]["beatmap"] == {"lanes":7,"notes":[]}
        s.edit("project.open_level", room="scenes/main.picoscene")
        reopened=c("tiles.inspect")
        assert reopened["map"]["beatmap"]["notes"] == [[0,0,0]]
        assert reopened["linked"] and "262:120" in reopened["startClip"]
        dashboard=c("project.dashboard")
        assert "Rhythm game" in dashboard["subtitle"] and "4 lanes" in dashboard["mapSize"]
        assert "60%" in dashboard["pages"][0]["tasks"][3]["detail"]
        c("project.create", path="Foundry", example="beatFoundry")
        rooms = c("project.inspect")["rooms"]
        assert len(rooms) == 5
        for index, room in enumerate(sorted(rooms)):
            s.edit("project.open_level",room=room)
            data = c("tiles.inspect")
            assert data["linked"] and "%" in data["goalText"]
            assert not c("studio.problems")["issues"]
            chart = data["timing"]
            assert chart["lanes"]==7 and {row[1] for row in chart["notes"]}==set(range(7))
            assert chart["machine"] == index and not data["playError"]
            assert chart["stepMs"] == [166,150,136,125,118][index]
            assert len(chart["notes"]) == [42,56,69,93,104][index]
            assert any(r[0]=="signal:Combo" for r in c("graph.list")["rules"])
        assert chart["fastMs"] == 94 and chart["shift"] == 160
        preview=c("tiles.inspect",bar=11,speed=50)["practice"]
        assert preview["stepMs"] == 188 and preview["clip"].startswith("Motor6|T1|752000:") and preview["startTick"]==0
        c("midi.render",clip=preview["clip"],path="practice.wav")
        assert (work/"practice.wav").read_bytes()[:4]==b"RIFF"
        reject(s,"tiles.inspect",bar=129)
        c("build.package", path="BF.zip")
        with zipfile.ZipFile(work/"BF.zip") as z:
            module=next(n for n in z.namelist() if n.endswith(("/Game_Foundry.py","/Game_Foundry.mpy")))
            assert b"_beat_judge" in z.read(module)
            guide=z.read("README.txt")
            assert b"9, the letter O and zero" in guide and b"move with the arrows in tile levels" not in guide.lower()
            z.extractall(work)
        pico = HERE.parent.parent/"Picoware"
        sim = pico/"builds/MicroPython/desktop/micropython"
        if sys.platform=="linux" and sim.is_file():
            subprocess.run([sim, "-X", "heapsize=4m", HERE/"foundry_sim.py", pico],
                           cwd=work, check=True, timeout=30)
        # Sharing a score makes it unavailable to automatic replacement,
        # even when the caller can replace an independent local score.
        room=c("project.inspect")["currentRoom"]
        node=next(n for n in c("audio.shared")["nodes"] if n["room"]==room and n["clip"]==data["startClip"])
        details=dict(operation="create",room=room,nodeId=node["nodeId"])
        plan=s.edit("audio.shared",preview=True,**details)
        s.edit("audio.shared",confirm=True,digest=plan["digest"],**details)
        reject(s,"tiles.edit",revision=c("studio.status")["revision"],
               beatmap=dict(data["map"]["beatmap"],stepMs=180),replaceMusic=True)
        assert c("tiles.inspect")["startClip"]==data["startClip"]
        assert not c("studio.coverage")["gaps"]


def midi(work):
    with editor(work) as s:
        def live(op, **args):
            return s.call("midi.live",operation=op,**args)
        def event(msg):
            return live("event",hex=msg)
        live("open", input="virtual", thru=True, receiveSysEx=True, confirm=True)
        reject(s,"midi.live",operation="sendSysEx",device="silent",hex="f07d01f7",confirm=True)
        assert event("f07d01f7")["sysEx"] == "f07d01f7"
        live("learn",target="Loop",confirm=True)
        assert event("b0127f")["bindings"]
        event("b01200")
        assert event("b0127f")["loop"]
        live("learn",target="Clear",confirm=True)
        live("record",clock=True,confirm=True)
        event("fa")
        assert event("f20800")["tick"] == 960
        assert event("fb")["tick"] == 960
        event("903c70")
        event("904070")
        event("b0407f")
        event("b00b50")
        event("992870")
        assert event("f8")["tick"] == 980
        paused = event("fc")
        assert not paused["held"] and not paused["sustain"] and paused["transportStopped"]
        assert event("f8")["tick"] == 980
        event("fb")
        resume = event("f8")
        assert resume["tick"] == 1000 and resume["echoesBlocked"] == 5
        result=live("stop")
        assert result["song"]["tracks"][-1][0][0] == 960
        live("close",confirm=True)
        live("open",input="virtual",confirm=True)
        reject(s,"midi.live",operation="event",hex="f07d01f7")
        live("close",confirm=True)


with tempfile.TemporaryDirectory() as tmp:
    midi(Path(tmp))
    rhythm(Path(tmp))
