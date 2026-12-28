"""Exercise registry path selection without opening any registry keys."""
import argparse
import os
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("work", type=Path)
    parser.add_argument("--source", type=Path, default=Path(__file__).resolve().parents[1])
    args = parser.parse_args()
    args.work.mkdir(parents=True, exist_ok=True)
    work = args.work.resolve()
    include = args.source.resolve() / "engine" / "audiopassthru" / "include"
    source = Path(__file__).resolve().with_name("registry_redirect.cpp")
    vcvars = Path(r"C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat")
    build = work / "registry-redirect-build.cmd"
    build.write_text(f'@call "{vcvars}" >nul\n@if errorlevel 1 exit /b 1\n'
                     f'@cl /nologo /EHsc /std:c++17 /I"{include}" "{source}" /Fe:registry-redirect.exe\n',
                     encoding="ascii")
    env = dict(os.environ, TEMP=str(work), TMP=str(work))
    subprocess.run(f'call "{build}"', shell=True, cwd=work, env=env, check=True, timeout=120)
    exe = work / "registry-redirect.exe"
    env.pop("EZSOUND_DATA_DIR", None)
    release = subprocess.run([exe], env=env, timeout=10)
    env["EZSOUND_DATA_DIR"] = str(work)
    redirected = subprocess.run([exe, "redirected"], env=env, timeout=10)
    return release.returncode or redirected.returncode


if __name__ == "__main__":
    raise SystemExit(main())
