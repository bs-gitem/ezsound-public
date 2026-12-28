"""Check the offline DSP self-test against a packaged executable."""
import os
import pathlib
import shutil
import subprocess
import sys
import tempfile
import winreg


def check_no_presets_fails(root):
    """A package whose presets the self-test cannot find must not pass."""
    with tempfile.TemporaryDirectory(prefix="ezs-nopresets-") as temp:
        bare = pathlib.Path(temp)
        shutil.copy2(root / "ezSound.exe", bare)
        (bare / "Factsoft").mkdir()
        ran = subprocess.run([str(bare / "ezSound.exe"), "--self-test"], cwd=bare, timeout=30)
        assert ran.returncode != 0, "Self-test passed with no preset files"
        report = (bare / "self-test.txt").read_text(encoding="utf-8-sig")
        assert "FAIL preset files: found 0" in report, "Self-test did not report the missing presets"


def check_self_test(root):
    check_no_presets_fails(root)
    report_path = root / "self-test.txt"
    try:
        old_timestamp = report_path.stat().st_mtime_ns if report_path.exists() else None
        subprocess.run([str(root / "ezSound.exe"), "--self-test"], cwd=root, check=True, timeout=180)
        assert report_path.stat().st_mtime_ns != old_timestamp, "Self-test report was not rewritten"
        report = report_path.read_text(encoding="utf-8-sig")
        assert report.count("PASS EQ ") == 45 and "FAIL " not in report
        assert "Presets passed: 16; failed: 0" in report
        assert "Analyzer center tones: 31/31" in report
        for channels in (2, 6, 8):
            assert f"PASS {channels}-channel synthetic PCM processing" in report
    finally:
        report_path.unlink(missing_ok=True)  # Never ship the report in the package.

    registry_root = r"SOFTWARE\EZSound\SelfTest" if os.environ.get("EZSOUND_DATA_DIR") else r"SOFTWARE\EZSound"
    key_path = registry_root + r"\ezSoundSelfTestDSP\13\23\date_last_used"
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, key_path) as key:
        value, kind = winreg.QueryValueEx(key, "")
    assert kind == winreg.REG_SZ and int(value) > 0, "Self-test did not record its private DSP session"


if __name__ == "__main__":
    check_self_test(pathlib.Path(sys.argv[1]).resolve())
    print("EZ Sound offline DSP self-test rewrote its report and used its private registry branch")
