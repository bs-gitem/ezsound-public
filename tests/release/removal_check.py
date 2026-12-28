"""Capture and compare Windows state before installation and after removal."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import stat
import subprocess
import sys
import tempfile

from measure_speed import launch, powershell, stop


SCHEMA = 2
CATEGORIES = {
    "app_files", "appdata", "autostart", "tasks", "services", "drivers",
    "default_audio", "app_volume", "engine_registry",
}

# This reader uses ISimpleAudioVolume for the scalar and mute state.
AUDIO = r"""
using System;
using System.Collections.Generic;
using System.Runtime.InteropServices;

[ComImport, Guid("BCDE0395-E52F-467C-8E3D-C4579291692E")]
class DeviceEnumerator {}

[ComImport, Guid("A95664D2-9614-4F35-A746-DE8DB63617E6"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IDevices {
    [PreserveSig] int EnumAudioEndpoints(int flow, uint mask, out IDeviceList list);
    [PreserveSig] int GetDefaultAudioEndpoint(int flow, int role, out IDevice device);
}

[ComImport, Guid("0BD7A1BE-7A1A-44DB-8397-CC5392387B5E"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IDeviceList {
    [PreserveSig] int GetCount(out uint count);
    [PreserveSig] int Item(uint index, out IDevice device);
}

[ComImport, Guid("D666063F-1587-4E43-81F1-B948E807363F"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IDevice {
    [PreserveSig] int Activate(ref Guid iid, uint context, IntPtr activation,
                               [MarshalAs(UnmanagedType.IUnknown)] out object value);
    [PreserveSig] int OpenPropertyStore(uint mode, out IntPtr store);
    [PreserveSig] int GetId([MarshalAs(UnmanagedType.LPWStr)] out string id);
}

[ComImport, Guid("77AA99A0-1BD6-484F-8BC7-2C654C9A9B6F"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface ISessionManager {
    [PreserveSig] int GetAudioSessionControl(IntPtr id, uint flags, out IntPtr value);
    [PreserveSig] int GetSimpleAudioVolume(IntPtr id, uint flags, out IntPtr value);
    [PreserveSig] int GetSessionEnumerator(out ISessionList list);
}

[ComImport, Guid("E2F5BB11-0570-40CA-ACDD-3AA01277DEE8"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface ISessionList {
    [PreserveSig] int GetCount(out int count);
    [PreserveSig] int GetSession(int index, [MarshalAs(UnmanagedType.IUnknown)] out object session);
}

[ComImport, Guid("bfb7ff88-7239-4fc9-8fa2-07c950be9c6d"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface ISessionControl2 {
    [PreserveSig] int GetState(out int state);
    [PreserveSig] int GetDisplayName(out IntPtr name);
    [PreserveSig] int SetDisplayName(IntPtr name, IntPtr context);
    [PreserveSig] int GetIconPath(out IntPtr path);
    [PreserveSig] int SetIconPath(IntPtr path, IntPtr context);
    [PreserveSig] int GetGroupingParam(out Guid group);
    [PreserveSig] int SetGroupingParam(ref Guid group, IntPtr context);
    [PreserveSig] int RegisterAudioSessionNotification(IntPtr events);
    [PreserveSig] int UnregisterAudioSessionNotification(IntPtr events);
    [PreserveSig] int GetSessionIdentifier([MarshalAs(UnmanagedType.LPWStr)] out string id);
    [PreserveSig] int GetSessionInstanceIdentifier([MarshalAs(UnmanagedType.LPWStr)] out string id);
    [PreserveSig] int GetProcessId(out uint pid);
}

[ComImport, Guid("87CE5498-68D6-44E5-9215-6DA47EF883D8"),
 InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
interface IVolume {
    [PreserveSig] int SetMasterVolume(float level, IntPtr context);
    [PreserveSig] int GetMasterVolume(out float level);
    [PreserveSig] int SetMute([MarshalAs(UnmanagedType.Bool)] bool mute, IntPtr context);
    [PreserveSig] int GetMute([MarshalAs(UnmanagedType.Bool)] out bool mute);
}

public static class AudioSnapshot {
    public class DefaultDevice {
        public int flow, role;
        public string id;
    }
    public class Session {
        public string endpoint, identifier;
        public uint pid;
        public float volume;
        public bool mute;
    }
    public class Snapshot {
        public List<DefaultDevice> defaults = new List<DefaultDevice>();
        public List<Session> sessions = new List<Session>();
    }
    static void Check(int hr) {
        if (hr < 0) Marshal.ThrowExceptionForHR(hr);
    }
    public static Snapshot Read() {
        var state = new Snapshot();
        var devices = (IDevices)new DeviceEnumerator();
        for (int flow = 0; flow < 2; ++flow) {
            for (int role = 0; role < 3; ++role) {
                IDevice device;
                string id = null;
                int hr = devices.GetDefaultAudioEndpoint(flow, role, out device);
                if (hr != unchecked((int)0x80070490)) {  // No default endpoint
                    Check(hr);
                    Check(device.GetId(out id));
                }
                state.defaults.Add(new DefaultDevice { flow = flow, role = role, id = id });
            }
        }
        IDeviceList outputs;
        Check(devices.EnumAudioEndpoints(0, 1, out outputs));  // Active render endpoints
        uint count;
        Check(outputs.GetCount(out count));
        for (uint index = 0; index < count; ++index) {
            IDevice output;
            string endpoint;
            Check(outputs.Item(index, out output));
            Check(output.GetId(out endpoint));
            object manager;
            Guid iid = typeof(ISessionManager).GUID;
            Check(output.Activate(ref iid, 23, IntPtr.Zero, out manager));
            ISessionList sessions;
            Check(((ISessionManager)manager).GetSessionEnumerator(out sessions));
            int sessionCount;
            Check(sessions.GetCount(out sessionCount));
            for (int i = 0; i < sessionCount; ++i) {
                object session;
                Check(sessions.GetSession(i, out session));
                var control = (ISessionControl2)session;
                int sessionState;
                Check(control.GetState(out sessionState));
                if (sessionState == 2) continue;  // Expired
                uint pid;
                float level;
                bool mute;
                string identifier;
                Check(control.GetProcessId(out pid));
                Check(control.GetSessionIdentifier(out identifier));
                Check(((IVolume)session).GetMasterVolume(out level));
                Check(((IVolume)session).GetMute(out mute));
                state.sessions.Add(new Session {
                    endpoint = endpoint, identifier = identifier, pid = pid, volume = level, mute = mute,
                });
            }
        }
        return state;
    }
}
"""

INVENTORY = r"""
function Digest([string]$text) {
    $hasher = [Security.Cryptography.SHA256]::Create()
    try {
        return [BitConverter]::ToString($hasher.ComputeHash([Text.Encoding]::UTF8.GetBytes($text))).Replace('-','').ToLowerInvariant()
    } finally {
        $hasher.Dispose()
    }
}
$audio = [AudioSnapshot]::Read()
$processes = @{}
Get-CimInstance Win32_Process | ForEach-Object {
    $processes[[uint32]$_.ProcessId] = @{name=$_.Name; image=$_.ExecutablePath}
}
$tasks = @(Get-ScheduledTask | ForEach-Object {
    $xml = Export-ScheduledTask -TaskName $_.TaskName -TaskPath $_.TaskPath
    if (!$xml) { throw "Task definition unavailable: $($_.TaskPath)$($_.TaskName)" }
    @{id="$($_.TaskPath)$($_.TaskName)"; definition=(Digest $xml)}
})
$services = @(Get-CimInstance Win32_Service | ForEach-Object {
    @{id=$_.Name; start=$_.StartMode; state=$_.State; command=(Digest $_.PathName)}
})
$drivers = @(Get-CimInstance Win32_SystemDriver | ForEach-Object {
    @{id=$_.Name; start=$_.StartMode; state=$_.State; command=(Digest $_.PathName)}
})
$defaults = @($audio.defaults | ForEach-Object {
    $flow = @('playback','recording')[$_.flow]
    $role = @('console','multimedia','communications')[$_.role]
    @{id="$flow/$role"; device=$_.id}
})
$volumes = @($audio.sessions | ForEach-Object {
    $process = $processes[[uint32]$_.pid]
    $app = if ($_.pid -eq 0) {'System Sounds'} elseif ($process.image) {$process.image}
           elseif ($process.name) {"$($process.name) [PID $($_.pid)]"} else {"PID $($_.pid)"}
    @{app=$app; endpoint=$_.endpoint; session=(Digest $_.identifier); volume=$_.volume; mute=$_.mute}
})
ConvertTo-Json -InputObject @{
    tasks=$tasks; services=$services; drivers=$drivers
    default_audio=$defaults; app_volume=$volumes
    startup=@('Startup','CommonStartup' | ForEach-Object {
        $folder = [Environment]::GetFolderPath($_, 'DoNotVerify')
        if (!$folder) { throw "Startup folder unavailable: $_" }
        $folder
    })
} -Depth 5 -Compress
"""


def file_inventory(roots):
    entries = {}

    def visit(path):
        try:
            info = path.lstat()
        except FileNotFoundError:
            if path in roots:
                return
            raise
        key = str(path).casefold()
        if stat.S_ISLNK(info.st_mode) or (
            getattr(info, "st_file_attributes", 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT
        ):
            entries[key] = {"kind": "reparse_point", "target": os.readlink(path)}
        elif stat.S_ISDIR(info.st_mode):
            entries[key] = {"kind": "directory"}
            for child in path.iterdir():
                visit(child)
        elif stat.S_ISREG(info.st_mode):
            digest = hashlib.sha256()
            with path.open("rb") as stream:
                for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(chunk)
            entries[key] = {"kind": "file", "sha256": digest.hexdigest()}
        else:
            raise ValueError(f"Unsupported file type: {path}")

    for root in roots:
        visit(root)
    return entries


def autostart_registry():
    import winreg

    entries = {}
    paths = [
        rf"Software\Microsoft\Windows\CurrentVersion\{name}"
        for name in ("Run", "RunOnce", r"Policies\Explorer\Run")
    ]
    for label, hive in (("HKCU", winreg.HKEY_CURRENT_USER), ("HKLM", winreg.HKEY_LOCAL_MACHINE)):
        for bits, view in ((32, winreg.KEY_WOW64_32KEY), (64, winreg.KEY_WOW64_64KEY)):
            for path in paths:
                try:
                    key = winreg.OpenKey(hive, path, 0, winreg.KEY_READ | view)
                except FileNotFoundError:
                    continue
                with key:
                    for index in range(winreg.QueryInfoKey(key)[1]):
                        name, value, kind = winreg.EnumValue(key, index)
                        digest = hashlib.sha256(repr(value).encode("utf-8")).hexdigest()
                        identity = f"{label}:{bits}/{path}/{name}".casefold()
                        entries[identity] = {"kind": kind, "value_sha256": digest}
    return entries


def engine_registry():
    import winreg

    entries = {}

    def visit(label, hive, bits, view, path):
        try:
            key = winreg.OpenKey(hive, path, 0, winreg.KEY_READ | view)
        except FileNotFoundError:
            return
        with key:
            prefix = f"{label}:{bits}/{path}".casefold()
            entries[prefix] = {"kind": "key"}
            subkeys, values, _ = winreg.QueryInfoKey(key)
            for index in range(values):
                name, value, kind = winreg.EnumValue(key, index)
                digest = hashlib.sha256(repr(value).encode("utf-8")).hexdigest()
                entries[f"{prefix}/{name.casefold()}"] = {"kind": kind, "value_sha256": digest}
            children = [winreg.EnumKey(key, index) for index in range(subkeys)]
        for child in children:
            visit(label, hive, bits, view, f"{path}\\{child}")

    for label, hive, path in (
        ("HKCU", winreg.HKEY_CURRENT_USER, r"Software\EZSound"),
        ("HKCU", winreg.HKEY_CURRENT_USER, r"Software\DFX"),
        ("HKLM", winreg.HKEY_LOCAL_MACHINE, r"Software\DFX"),
    ):
        for bits, view in ((32, winreg.KEY_WOW64_32KEY), (64, winreg.KEY_WOW64_64KEY)):
            visit(label, hive, bits, view, path)
    return entries


def app_volumes(sessions):
    volumes = {}
    for row in sessions:
        identity = [row["endpoint"], row["app"].casefold(), row["session"]]
        key = json.dumps(identity, ensure_ascii=False)
        volumes.setdefault(key, []).append({"mute": row["mute"], "volume": row["volume"]})
    for settings in volumes.values():
        settings.sort(key=lambda item: (item["volume"], item["mute"]))
    return volumes


def snapshot(install_roots):
    appdata = [Path(os.environ[name]) / folder
               for name in ("APPDATA", "LOCALAPPDATA")
               for folder in ("EZSound", "EZ Sound")]
    observed = powershell("Add-Type -TypeDefinition @'\n" + AUDIO + "\n'@\n" + INVENTORY)
    startup_dirs = [Path(folder) for folder in observed["startup"]]
    settings = {
        key: {row["id"].casefold(): {field: value for field, value in row.items() if field != "id"}
              for row in observed[key]}
        for key in ("tasks", "services", "drivers", "default_audio")
    }
    return {
        "schema": SCHEMA,
        "install_roots": sorted(str(root).casefold() for root in install_roots),
        "appdata_roots": sorted(str(root).casefold() for root in appdata),
        "categories": {
            **settings,
            "app_volume": app_volumes(observed["app_volume"]),
            "autostart": {**autostart_registry(), **file_inventory(startup_dirs)},
            "app_files": file_inventory(install_roots),
            "appdata": file_inventory(appdata),
            "engine_registry": engine_registry(),
        },
    }


def differences(before, after):
    if before.get("schema") != after.get("schema"):
        raise ValueError("Snapshot schema changed. Use the same script for both snapshots.")
    schema = before.get("schema")
    categories = CATEGORIES - {"engine_registry"} if schema == 1 else CATEGORIES
    for capture in (before, after):
        if schema not in (1, SCHEMA) or set(capture.get("categories", {})) != categories:
            raise ValueError("Missing or unsupported snapshot categories")
        if not capture.get("install_roots") or not capture.get("appdata_roots"):
            raise ValueError("Missing snapshot file scope")
    for scope in ("install_roots", "appdata_roots"):
        if before[scope] != after[scope]:
            raise ValueError(f"Snapshot scope changed: {scope}")
    for category in sorted(categories):
        old, new = before["categories"][category], after["categories"][category]
        for key in sorted(old.keys() | new.keys()):
            if key not in old:
                yield category, key, "added", None, new[key]
            elif key not in new:
                yield category, key, "removed", old[key], None
            elif old[key] != new[key]:
                yield category, key, "changed", old[key], new[key]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--selftest", action="store_true")
    commands = parser.add_subparsers(dest="command")
    capture = commands.add_parser("snapshot")
    capture.add_argument("--install-root", action="append", required=True, type=Path)
    capture.add_argument("--output", required=True, type=Path)
    compare = commands.add_parser("compare")
    compare.add_argument("before", type=Path)
    compare.add_argument("after", type=Path)
    run = commands.add_parser("run")
    run.add_argument("--exe", required=True, type=Path)
    options = parser.parse_args()
    if options.selftest:
        from test_release import RemovalTests, selftest
        return selftest(RemovalTests)
    if options.command == "compare":
        before = json.loads(options.before.read_text(encoding="utf-8"))
        after = json.loads(options.after.read_text(encoding="utf-8"))
        changes = list(differences(before, after))
        for category, identity, kind, old, new in changes:
            print(json.dumps({"category": category, "identity": identity, "change": kind,
                              "before": old, "after": new}, ensure_ascii=True))
        print(f"{'FAIL' if changes else 'PASS'}: {len(changes)} difference(s).")
        return int(bool(changes))
    if os.name != "nt" or options.command is None:
        parser.error("snapshot and run require Windows")
    if options.command == "run":
        with tempfile.TemporaryDirectory(prefix="ezsound-removal-") as scratch:
            process = launch(options.exe, scratch)
            try:
                return process.wait()
            finally:
                stop(process)
    roots = sorted({Path(os.path.abspath(path)) for path in options.install_root})
    state = snapshot(roots)
    with options.output.open("x", encoding="utf-8") as stream:
        json.dump(state, stream, ensure_ascii=True, indent=2, sort_keys=True)
        stream.write("\n")
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(2)
