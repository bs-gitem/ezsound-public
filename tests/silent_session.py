"""Verify session writes against a new, unstarted WASAPI session, without rendering samples."""
import ctypes
import json
import math
import os
import subprocess
import sys
import uuid
from pathlib import Path
from comtypes import CLSCTX_ALL, GUID
from pycaw.api.audioclient import IAudioClient
from pycaw.pycaw import AudioUtilities, IAudioSessionManager2, IAudioSessionControl2

exe=Path(sys.argv[1]).resolve()
def call(*args):
    proc=subprocess.run([str(exe),"--mixer",*args],capture_output=True,timeout=25,check=True)
    return json.loads(proc.stdout)

def main():
    dev=AudioUtilities.GetDeviceEnumerator().GetDefaultAudioEndpoint(0,1)
    key=GUID("{"+str(uuid.uuid4())+"}")
    client=dev.Activate(IAudioClient._iid_,CLSCTX_ALL,None).QueryInterface(IAudioClient)
    fmt=client.GetMixFormat()
    try:
        client.Initialize(0,0x80000,1000000,0,fmt,ctypes.byref(key))  # NOPERSIST
    finally:
        ctypes.windll.ole32.CoTaskMemFree(fmt)
    manager=dev.Activate(IAudioSessionManager2._iid_,CLSCTX_ALL,None).QueryInterface(IAudioSessionManager2)
    own=manager.GetAudioSessionControl(ctypes.byref(key),0).QueryInterface(IAudioSessionControl2)
    assert own.GetProcessId()==os.getpid()
    session=own.GetSessionInstanceIdentifier()
    volume=manager.GetSimpleAudioVolume(ctypes.byref(key),0)
    initial_gain=volume.GetMasterVolume()
    initial_mute=volume.GetMute()
    endpoint=dev.GetId()
    try:
        for op,value in (("session-gain","0.37"),("session-mute","true"),("session-mute","false")):
            response=call(op,endpoint,session,value)
            row=next(s for d in response["audio"]["endpoints"] if d["id"]==endpoint for s in d["sessions"] if s["id"]==session)
            assert row["pid"]==os.getpid()
            if op=="session-gain":
                assert math.isclose(volume.GetMasterVolume(),.37,abs_tol=1e-5) and math.isclose(row["gain"],.37,abs_tol=1e-5)
            else:
                assert bool(volume.GetMute())==row["muted"]==(value=="true")
    finally:
        volume.SetMasterVolume(initial_gain,None)
        volume.SetMute(initial_mute,None)
    print("PASS: native session gain to 37%, mute, unmute and independent WASAPI readback on a unique unstarted session")
if __name__=="__main__":
    main()

