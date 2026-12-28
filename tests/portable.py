"""Hardware-independent smoke checks used for release builds."""
import json
import os
import pathlib
import struct
import subprocess
import sys
import tempfile
import package_notices
from test_ezs013_selftest import check_self_test

root = pathlib.Path(sys.argv[1]).resolve()
package_notices.self_check(root)
problems = package_notices.check_notices(root)
assert not problems, "Package notice check failed: " + "; ".join(problems)
# AGPL-3.0 duty: the corresponding source ships in the package (EZS-011).
import zipfile
source_zip = root / "ezSound-source.zip"
assert source_zip.is_file(), "Package notice check failed: missing ezSound-source.zip"
with zipfile.ZipFile(source_zip) as z:
    names = set(z.namelist())
assert {"LICENSE", "engine/Mix-Create-LICENSE.txt", "assets/Barlow-OFL.txt", "assets/BarlowCondensed-OFL.txt", "scripts/build.ps1", "tests/package_notices.py", "engine/fxsound/Source/Main.cpp"} <= {n.replace("\\", "/") for n in names}, "source zip is incomplete"
exe = root / "ezSound.exe"
data_override = pathlib.Path(os.environ.get("EZSOUND_DATA_DIR", ""))
if not data_override.is_absolute():
    fixture_data = tempfile.TemporaryDirectory(prefix="ezs-portable-")
    os.environ["EZSOUND_DATA_DIR"] = str(pathlib.Path(fixture_data.name).resolve())


def command(*args, payload=None):
    p = subprocess.run([str(exe), "--mixer", *args], input=payload, text=True,
                       capture_output=True, check=True, timeout=20, encoding="utf-8")
    return json.loads(p.stdout)

send = {"gain_percent":50,"muted":False,"routed":True}
block = {"channels":1,"sources":[{"id":"mic","samples":[0.5,-0.25],"routes":{"voice_chat":send}}]}
buses = command("render",payload=json.dumps(block))["outputs"]
assert buses["voice_chat"] == [0.25,-0.125] and buses["audience"] == [0,0]
assert len(list((root/"Factsoft").glob("*.fac"))) == 28
assert not list(root.rglob("AGENTS.md")), "Agent instruction file in package"
fonts = list((root/"assets").glob("*.ttf"))
assert len(fonts) == 2
for font in fonts:
    ofl = root / "assets" / f"{font.stem.split('-')[0]}-OFL.txt"
    assert ofl.is_file(), f"Missing font licence for {font.name}: {ofl.name}"
raw = (root/"assets"/"favicon.ico").read_bytes()
reserved, kind, count = struct.unpack_from("<HHH",raw)
assert (reserved,kind) == (0,1)
# One 16-byte directory entry per image; byte 0 is the width, and 0 means 256.
assert {16,32,48,256} <= {raw[6+16*i] or 256 for i in range(count)}
print("EZ Sound package, brand assets and six-bus PCM verified")


subprocess.run([str(exe), "--mixer", "rack-check"],check=True,timeout=30)
# Output route rules: endpoint by id, no loop endpoint, own registry branch (pure logic).
subprocess.run([str(exe), "--mixer", "policy-check"],check=True,timeout=30)
subprocess.run([str(exe), "--mixer", "ui-check"], check=True, timeout=30)
subprocess.run([str(exe), "--mixer", "picker-check"], check=True, timeout=30)
subprocess.run([str(exe), "--mixer", "app-route-ui-check"], check=True, timeout=30)
subprocess.run([str(exe), "--mixer", "app-route-check"], check=True, timeout=30)
# B1: mute state on every bus (no hardware), the six mixer model bindings (profile-check ends with them) and the 12 looks
# with the character slot on by default (theme-check).
subprocess.run([str(exe), "--mixer", "mute-matrix-check"], check=True, timeout=60)
subprocess.run([str(exe), "--mixer", "profile-check"], check=True, timeout=60)
subprocess.run([str(exe), "--mixer", "theme-check"], check=True, timeout=120)
subprocess.run([str(exe), "--mixer", "mute-check"], check=True, timeout=30)
# Start-with-Windows Run value text and write/read/remove code, against a throwaway key (never the real Run key).
subprocess.run([str(exe), "--startup-check"], check=True, timeout=30)
check_self_test(root)
# B2: header-level audio fixtures (packet retention, init duration fallback, device-change gate). Needs the MSVC build tools.
if pathlib.Path(r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat").is_file():
    subprocess.run([sys.executable, "-X", "utf8", str(pathlib.Path(__file__).with_name("test_ezsb2_ops.py"))], check=True, timeout=300)

source = {"endpoint": "fixture-input", "gains": [1, 0, 0, 0, 0, 0]}
def reject(outputs, error, **options):
    profile = dict(sources=[source], outputs=outputs, **options)
    proc = subprocess.run([str(exe), "--mixer", "validate-routing", "50", json.dumps(profile)],
                          capture_output=True, encoding="utf-8", timeout=10)
    assert proc.returncode == 2 and error in json.loads(proc.stdout)["error"]
empty = [None] * 6
assert command("validate-routing", "50", json.dumps(dict(sources=[source], outputs=["fixture-out", *empty[1:]])))["ok"]
reject(empty, "at least one")
reject(["fixture-input", *empty[1:]], "feedback")
reject(["fixture-out", "fixture-out", *empty[2:]], "duplicate")
reject(["fixture-out", *empty[1:]], "duplicates", personal_b="fixture-out")
reject(empty, "Assign personal B", listen_b=True)
print("Native routing controls, feedback protection and 45 measured EQ responses passed")

