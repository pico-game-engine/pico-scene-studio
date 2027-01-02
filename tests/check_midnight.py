"""Exercise the bundled campaign, editor graph and exported PicoCalc app."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import zipfile

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "examples"))
from play_examples import Studio


def verify(s, work):
    s.call("project.create", path="MidnightRun", example="midnightRun")
    assert len(s.call("build.check")["includedRooms"]) == 9
    graph = s.call("graph.list")
    effect = next(n for n in graph["nodes"] if n.get("op") == "parallax")
    target = dict(index=effect["index"])
    for value in ("101,0", "50,49", "-1,1", "40", "40,2,1"):
        try:
            s.edit("graph.update_node", **target, value=value)
        except RuntimeError as err:
            assert "rain" in str(err)
        else:
            raise AssertionError(value)
    s.edit("graph.update_node", **target, value="100,0", preview=True)
    assert graph["nodes"] == s.call("graph.list")["nodes"]
    s.edit("graph.update_node", **target, value="100,0")
    assert any(n.get("value") == "100,0" for n in s.call("graph.list")["nodes"])
    s.edit("studio.undo")
    assert graph["nodes"] == s.call("graph.list")["nodes"]
    s.call("build.package", path="midnight.zip")
    with zipfile.ZipFile(work / "midnight.zip") as archive:
        archive.extractall(work / "sd")
    data = (work / "sd/picoware/apps/games/Game_MidnightRun.dat").read_bytes()
    assert 0 < data.rindex(b"#@tile ") < data.index(b"#@img ")
    pico = Path(sys.argv[2]).resolve()
    sim = Path(sys.argv[3]).resolve() if sys.argv[3] else pico / "builds/MicroPython/desktop/micropython"
    if sim.is_file() and (pico / "src/MicroPython").is_dir():
        subprocess.run([sim, "-X", "heapsize=768k", HERE / "midnight_sim.py", pico],
                       cwd=work / "sd", check=True, timeout=90)


with tempfile.TemporaryDirectory() as work:
    env = dict(os.environ, HOME=work, XDG_CONFIG_HOME=work, XDG_DATA_HOME=work, QT_QPA_PLATFORM="offscreen")
    with subprocess.Popen([sys.argv[1], "--mcp-ui", work], env=env, text=True,
                          stdin=subprocess.PIPE, stdout=subprocess.PIPE) as process:
        try:
            verify(Studio(process), Path(work))
        finally:
            process.stdin.close()
