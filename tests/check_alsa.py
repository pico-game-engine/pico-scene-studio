"""Opt-in Linux ALSA sequencer integration test. Needs cc, libasound headers and /dev/snd/seq."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "examples"))
from play_examples import Studio

def stamp():
    return time.monotonic_ns()//1000

def test(work, editor):
    env=dict(os.environ,QT_QPA_PLATFORM="offscreen",HOME=work,XDG_CONFIG_HOME=work,XDG_DATA_HOME=work)
    helper = Path(work) / "ports"
    subprocess.run(["cc", HERE / "alsa_ports.c", "-lasound", "-o", helper], check=True)
    pipes = dict(text=True, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    with subprocess.Popen([helper], **pipes) as ports, subprocess.Popen(
            [editor, "--mcp-device", work], env=env, **pipes) as studio:
        s=Studio(studio)
        client,src,dst=map(int,ports.stdout.readline().split())
        a=f"{client}:{src} · Beat Foundry source"
        b=f"{client}:{dst} · Beat Foundry sink"
        available=s.call('midi.ports')
        assert available["backend"]=="ALSA" and a in available["inputs"] and b in available["outputs"]
        def io(msg):
            print(msg,file=ports.stdin,flush=True)
            return ports.stdout.readline().strip()
        def live(op,**args):
            return s.call("midi.live",operation=op,**args)
        def wait(target):
            start=stamp()
            while stamp()-start<1800000:
                st=live("status")
                if target(st):return st
                time.sleep(.001)
            raise AssertionError(str(st)[:740])
        try:
            live("open", input=a,output=b,confirm=True,thru=True)
            live("record",confirm=True,clock=True)
            for msg in ("fa","f20800","fb"):
                io(msg)
                time.sleep(.01)
            wait(lambda st:st["tick"]==960)
            events=["903c58","904070","b0407f","b00b1e","992870"]
            delays=[]
            for count,hexmsg in enumerate(events,1):
                sent=int(io(hexmsg))
                st=wait(lambda st:st["received"]>=count)
                delays.append(stamp()-sent)
            assert len(st["held"])==3 and st["sustain"]==[0],st
            echoes=io("read").split()
            assert echoes==events,echoes
            for msg in echoes:
                io(msg)
            st=wait(lambda st:st["echoesBlocked"]==5)
            assert st["received"]==5 and not io("read")
            print("Isolated ALSA MIDI response upper bounds us",delays,"echoes",st["echoesBlocked"])
            for i in range(6):
                io("f8")
                time.sleep(.02)
            io("fc")
            st=wait(lambda st:st["transportStopped"])
            assert st["tick"]==1080 and not st["held"] and not st["sustain"],st
            io("fb")
            time.sleep(.02)
            io("f8")
            st=wait(lambda st:st["tick"]==1100)
            io("904569")
            wait(lambda st:len(st["held"])==1)
            assert io("drop")=="removed"
            st=wait(lambda st:st["inputDisconnected"])
            assert not st["held"] and st["inputDisconnected"]
            print("ALSA position, stop, continue and held-key disconnect passed")
            result=live("stop")
            print("Stopped take",len(result["song"]["tracks"][-1]),"events")
            live("close",confirm=True)
            src=int(io("restore"))
            a=f"{client}:{src} · Beat Foundry source"
            assert a in s.call("midi.ports")["inputs"]
            io("read")
            live("open", input=a,output=b,confirm=True,receiveSysEx=True,song=result["song"])
            io("f07d01f7")
            wait(lambda st:st.get("sysEx")=="f07d01f7" and not st["inputDisconnected"])
            live("sendSysEx",device=b,hex="f07d02f7",confirm=True)
            assert io("read").split()==["f07d02f7"]
            live("play",startTick=960,clockOut=True,confirm=True)
            wait(lambda st:not st["playing"])
            data=io("read").split()
            assert data[:2]==["f20800","fb"] and "f8" in data and "fc" in data,data
            print("Isolated reconnect, SysEx, SPP, Continue, clock and Stop passed")
            live("close",confirm=True)
        finally:
            studio.stdin.close()
            ports.stdin.close()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("editor", type=Path)
    parser.add_argument("--isolated-alsa", action="store_true", required=True,
                        help="Enable MIDI access for this test's temporary source and sink")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as work:
        test(work, args.editor.resolve(strict=True))
