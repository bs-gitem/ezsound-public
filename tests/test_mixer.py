"""Exercise the staged EZ Sound executable."""
import argparse
import atexit
import json
import math
import os
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

_DATA_DIR = None

def isolated_env():
    """EZS-050: env for every exe launch, so a test never reads or writes the real EZ Sound folder under APPDATA.
    EZSOUND_DATA_DIR must be absolute; setting APPDATA alone still writes the real folder."""
    global _DATA_DIR
    if _DATA_DIR is None:
        _DATA_DIR = Path(tempfile.mkdtemp(prefix="ezs-mixer-data-")).resolve()
        atexit.register(shutil.rmtree, _DATA_DIR, ignore_errors=True)
    return {**os.environ, "EZSOUND_DATA_DIR": str(_DATA_DIR)}

def real_data_snapshot():
    """File list and SHA-256 of the real EZ Sound folder under APPDATA (empty when it does not exist)."""
    import hashlib
    root = Path(os.environ.get("APPDATA", "")) / "EZ Sound"
    return {str(f.relative_to(root)): hashlib.sha256(f.read_bytes()).hexdigest()
            for f in sorted(root.rglob("*")) if f.is_file()} if root.is_dir() else {}

def check_data_dir_isolation(release):
    """EZS-050 positive control: an exe launch through isolated_env() leaves the real data folder unchanged."""
    before = real_data_snapshot()
    env = isolated_env()
    # data-paths-check refuses (exit 2) without an absolute EZSOUND_DATA_DIR and creates its folders under it.
    p = subprocess.run([str(release / "ezSound.exe"), "--mixer", "data-paths-check"], timeout=25, capture_output=True, env=env)
    assert p.returncode == 0, ("data-paths-check", p.returncode, p.stderr)
    data_dir = Path(env["EZSOUND_DATA_DIR"])
    assert data_dir.is_absolute() and any(data_dir.rglob("*")), "temp data folder was not used"
    assert real_data_snapshot() == before, "real EZ Sound data folder changed during a test launch"
    print("PASS EZS-050 temp data folder used; real data folder unchanged;", len(before), "files")

def check_exe_launches_isolated():
    """EZS-051/053: every subprocess launch of the exe passes env=, so none can reach the real data folder.
    A launch is a subprocess call with a "--mixer" argument, or any subprocess call inside run_exe().
    Inside run_exe() a literal env= that calls isolated_env() is required (**kw alone does not prove it); run_exe() callers then inherit it."""
    import ast
    tree = ast.parse(Path(__file__).read_text(encoding="utf-8"))
    inside_run_exe = {id(n) for f in ast.walk(tree) if isinstance(f, ast.FunctionDef) and f.name == "run_exe" for n in ast.walk(f)}
    bad = []
    run_exe_launches = 0
    for node in ast.walk(tree):
        is_launch = (isinstance(node, ast.Call) and isinstance(node.func, ast.Attribute)
                     and node.func.attr in ("run", "Popen", "check_output", "check_call")
                     and getattr(node.func.value, "id", "") == "subprocess")
        if not is_launch:
            continue
        in_run_exe = id(node) in inside_run_exe
        run_exe_launches += in_run_exe
        has_mixer = any(isinstance(n, ast.Constant) and n.value == "--mixer" for a in node.args for n in ast.walk(a))
        if in_run_exe:
            if not any(k.arg == "env" and any(isinstance(n, ast.Name) and n.id == "isolated_env" for n in ast.walk(k.value)) for k in node.keywords):
                bad.append(node.lineno)
        elif has_mixer and not any(k.arg in ("env", None) for k in node.keywords):
            bad.append(node.lineno)
    assert run_exe_launches == 1, "run_exe must hold exactly one subprocess launch"
    assert not bad, ("exe launch without env=isolated_env()", bad)
    print("PASS every mixer launch passes env=")

def check_retired_commands(exe):
    """Exercise removed dispatch paths in a scratch profile and check for writes."""
    import hashlib
    import winreg

    def registry_snapshot(path):
        try:
            key = winreg.OpenKey(winreg.HKEY_CURRENT_USER, path)
        except FileNotFoundError:
            return None
        with key:
            children, values, modified = winreg.QueryInfoKey(key)
            return (modified, tuple(winreg.EnumValue(key, i) for i in range(values)),
                    {name: registry_snapshot(path + "\\" + name)
                     for name in (winreg.EnumKey(key, i) for i in range(children))})

    mixer_commands = [
        ("app-route-apply", "fixture.exe", "--confirm-route-change"),
        ("app-route-restore", "fixture.exe", "--confirm-route-change"),
        ("app-route-assign", "fixture.exe", "music"),
        ("app-route-unassign", "fixture.exe"),
        ("set-output", "no-such-output-7f3a"),
        ("session-gain", "missing", "missing", "0.8"),
        ("session-mute", "missing", "missing", "true"),
    ]
    dsp_actions = [
        ("power", "true", "--approved"), ("preset", "Bass Boosted"),
        ("effect", "bass", "8"), ("eq", "master_gain", "2"),
        ("band", "1", "2"), ("output", "fixture", "--approved"),
        ("edit", "flat"), ("edit", "undo"), ("edit", "compare"),
        ("edit", "curve"), ("edit", "faders"), ("pad", "clear"),
        ("quick_preset", "Bass Boosted", ""), ("favorite", "toggle", ""),
        ("compact", "true"), ("window", "minimize", ""), ("fullscreen", "true"),
        ("panel", "equalizer", "true"), ("analyzer", "spectrum"), ("tv", "true"),
        ("relay_output", "personal", "Off", "--approved"),
        ("controller", "false"), ("quit",),
    ]
    mixer_commands.extend(("dsp-set", *action) for action in dsp_actions)
    launch_flags = [("--dsp",), ("--quit",), ("--studio=" + "0" * 32,), ("--control-preapproved",)]
    with tempfile.TemporaryDirectory(prefix="ezs-retired-") as directory:
        work = Path(directory).resolve()
        staged = work / exe.name
        shutil.copy2(exe, staged)
        env = isolated_env()
        for name, folder in (
            ("EZSOUND_DATA_DIR", "data"), ("EZ_DSP_CONTROL_DIR", "inbox"),
            ("APPDATA", "roaming"), ("LOCALAPPDATA", "local"),
            ("TMP", "tmp"), ("TEMP", "tmp"),
        ):
            env[name] = str(work / folder)
            Path(env[name]).mkdir(exist_ok=True)

        def snapshot():
            files = {}
            for path in work.rglob("*"):
                stat = path.stat()
                digest = hashlib.sha256(path.read_bytes()).digest() if path.is_file() and path != staged else None
                files[path.relative_to(work)] = (stat.st_mode, stat.st_size, stat.st_mtime_ns, digest)
            return files, registry_snapshot(r"SOFTWARE\EZSound\SelfTest")

        before = snapshot()
        for args in [*(("--mixer", *op) for op in mixer_commands), *launch_flags]:
            result = run_exe([staged, *args], cwd=work, env=env, encoding="utf-8")
            assert result.returncode == 2, (args, result.returncode, result.stdout, result.stderr)
            if args[0] == "--mixer":
                reply = json.loads(result.stdout)
                assert reply["ok"] is False and reply["error"] == "Unknown command. To use EZ Sound, run ezSound.exe with nothing after it. The mixer opens.", (args, reply)
            else:
                assert not result.stdout and not result.stderr, (args, result.stdout, result.stderr)
            assert snapshot() == before, (args, "fixture files or redirected registry changed")
    print("PASS retired commands refused without fixture or registry writes")
def check_release(release, offline=False):
    assert not (release / "control").exists(), "Unexpected Personal tools in package"
    exe = release / "ezSound.exe"
    def native(op, *args, success=True):
        p = subprocess.run([str(exe), "--mixer", op, *args], timeout=25, capture_output=True, env=isolated_env())
        data = json.loads(p.stdout)
        assert data["ok"] == success and p.returncode == (0 if success else 2), (op, data, p.returncode)
        return data

    reports = []
    check_retired_commands(exe)
    send = {"gain_percent":100, "routed":True, "muted":False}
    music = {"id":"music","samples":[.5,0,-.5,0],"routes":{"personal":send,"audience":send,
             "vod1":dict(send,routed=False),"vod2":dict(send,muted=True),"vod3":dict(send,gain_percent=50)}}
    microphone = {"id":"mic","samples":[0,.25,0,-.25],"routes":dict.fromkeys(("personal","audience","voice_chat","vod1","vod2","vod3"),send)}
    chat = {"id":"chat","samples":[.125,0,.125,0],"routes":{"personal":send,"audience":send}}
    spec={"channels":2,"sources":[music,microphone,chat]}
    result=native("render",json.dumps(spec))
    assert result["frames"]==2 and result["channels"]==2
    buses=result["outputs"]
    assert buses["personal"]==buses["audience"]==[.625,.25,-.375,-.25]
    assert buses["voice_chat"]==buses["vod1"]==buses["vod2"]==[0,.25,0,-.25]
    assert buses["vod3"]==[.25,.25,-.25,-.25]
    native("render",json.dumps(dict(spec,sources=[music,music])),success=False)
    native("render",json.dumps(dict(spec,channels=3)),success=False)
    native("render",json.dumps(dict(spec,sources=[dict(music,routes={"typo":send})])),success=False)

    echo = subprocess.run([str(exe), "--mixer", "echo-check"], timeout=25, capture_output=True, env=isolated_env())
    assert echo.returncode == 0, ("echo-check", echo.returncode, echo.stderr)  # EZS-008 truth table

    labels = subprocess.run([str(exe), "--mixer", "label-check"], timeout=25, capture_output=True, env=isolated_env())
    assert labels.returncode == 0, ("label-check", labels.returncode, labels.stderr)  # EZS-003 labels, icons, order

    if offline:
        return None, reports
    discovery = native("discover")
    assert len(discovery["audio"]["defaults"])==6 and discovery["audio"]["endpoints"]
    return discovery,reports

def run_exe(args, **kw):
    """GUI exe: subprocess.run waits for the exit code. Output is text for the reason line."""
    # EZS-053: every sidecar-mode exe launch gets the isolated data folder (a caller may still pass its own env=).
    return subprocess.run([str(a) for a in args], capture_output=True, text=True, timeout=120, env=kw.pop("env", None) or isolated_env(), **kw)


if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("release",type=Path)
    args=ap.parse_args()
    release=args.release.resolve()
    offline = os.environ.get("EZSOUND_OFFLINE_SUITE") == "1"
    check_data_dir_isolation(release)
    check_exe_launches_isolated()
    discovery, _ = check_release(release, offline)
    if discovery is not None:
        print(f"PASS native mixer discovery: {len(discovery['audio']['endpoints'])} endpoints")
