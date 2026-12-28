import ctypes as C, ctypes.wintypes as W, os, subprocess, sys, tempfile, time, uuid
from pathlib import Path
u=C.WinDLL("user32",use_last_error=True)
k=C.WinDLL("kernel32",use_last_error=True)
class Startup(C.Structure):
    _fields_=[("cb",W.DWORD),("reserved",W.LPWSTR),("desktop",W.LPWSTR),("title",W.LPWSTR)]+[(n,W.DWORD) for n in ("x","y","cx","cy","cols","rows","fill","flags")]+[("show",W.WORD),("count",W.WORD),("reserved2",C.c_void_p)]+[(n,W.HANDLE) for n in ("stdin","stdout","stderr")]
class Process(C.Structure):
    _fields_=[("process",W.HANDLE),("thread",W.HANDLE),("pid",W.DWORD),("tid",W.DWORD)]
def sig(fn,ret,*args):
    fn.restype=ret; fn.argtypes=args; return fn
create=sig(u.CreateDesktopW,W.HANDLE,W.LPCWSTR,C.c_void_p,C.c_void_p,W.DWORD,W.DWORD,C.c_void_p)
close=sig(k.CloseHandle,W.BOOL,W.HANDLE)
close_desktop=sig(u.CloseDesktop,W.BOOL,W.HANDLE)
launch=sig(k.CreateProcessW,W.BOOL,W.LPCWSTR,W.LPWSTR,C.c_void_p,C.c_void_p,W.BOOL,W.DWORD,C.c_void_p,W.LPCWSTR,C.POINTER(Startup),C.POINTER(Process))
callback=C.WINFUNCTYPE(W.BOOL,W.HWND,W.LPARAM)
enum=sig(u.EnumDesktopWindows,W.BOOL,W.HANDLE,callback,W.LPARAM)
pidof=sig(u.GetWindowThreadProcessId,W.DWORD,W.HWND,C.POINTER(W.DWORD))
label=sig(u.GetWindowTextW,C.c_int,W.HWND,W.LPWSTR,C.c_int)
post=sig(u.PostMessageW,W.BOOL,W.HWND,W.UINT,W.WPARAM,W.LPARAM)
wait=sig(k.WaitForSingleObject,W.DWORD,W.HANDLE,W.DWORD)
end=sig(k.TerminateProcess,W.BOOL,W.HANDLE,W.UINT)
exitcode=sig(k.GetExitCodeProcess,W.BOOL,W.HANDLE,C.POINTER(W.DWORD))
gdi=C.WinDLL("gdi32",use_last_error=True)
class BMI(C.Structure):
    _fields_=[("size",W.DWORD),("w",C.c_long),("h",C.c_long),("planes",W.WORD),("bits",W.WORD),("comp",W.DWORD),("img",W.DWORD),("xp",C.c_long),("yp",C.c_long),("used",W.DWORD),("imp",W.DWORD)]
def capture(hwnd,png):
    """PrintWindow the window into a PNG. Returns a count of the banner colour (179,38,62) pixels."""
    from PIL import Image
    r=W.RECT(); u.GetWindowRect(hwnd,C.byref(r)); w,h=r.right-r.left,r.bottom-r.top
    dc=u.GetDC(None); mem=gdi.CreateCompatibleDC(dc); bmp=gdi.CreateCompatibleBitmap(dc,w,h); gdi.SelectObject(mem,bmp)
    u.PrintWindow(hwnd,mem,2)
    bi=BMI(); bi.size=C.sizeof(BMI); bi.w=w; bi.h=-h; bi.planes=1; bi.bits=32
    buf=C.create_string_buffer(w*h*4); gdi.GetDIBits(mem,bmp,0,h,buf,C.byref(bi),0)
    img=Image.frombuffer("RGBA",(w,h),buf.raw,"raw","BGRA",0,1).convert("RGB"); img.save(png)
    gdi.DeleteObject(bmp); gdi.DeleteDC(mem); u.ReleaseDC(None,dc)
    return sum(1 for px in img.getdata() if px==(179,38,62))
def splash_pixels(png):
    """Job 10: count near-white pixels in the bottom-right corner where the 'Made with JUCE' badge is drawn (JUCE 6 puts a 123x63 logo there, 6 px in)."""
    from PIL import Image
    img = Image.open(png).convert("RGB"); w, h = img.size
    box = img.crop((w - 6 - 123, h - 6 - 63, w - 6, h - 6))
    return sum(1 for r, g, b in box.getdata() if min(r, g, b) > 225)
def run(exe,png=None,banner=True,rack=False):
    deskname="BJSoundQA"+uuid.uuid4().hex
    desktop=create(deskname,None,None,0,0x1ff,None)
    assert desktop,C.get_last_error()
    p=Process()
    try:
        si=Startup(); si.cb=C.sizeof(si); si.desktop=deskname
        assert launch(str(exe),C.create_unicode_buffer(subprocess.list2cmdline([str(exe),"--isolated-panel-window"])),None,None,False,0,None,str(exe.parent),C.byref(si),C.byref(p)),C.get_last_error()
        windows=[]
        @callback
        def inspect(hwnd,_):
            pid=W.DWORD(); pidof(hwnd,C.byref(pid))
            if pid.value==p.pid:
                buf=C.create_unicode_buffer(256); label(hwnd,buf,256)
                if buf.value=="EZ Sound": windows.append(hwnd)
            return True
        deadline=time.monotonic()+12
        while not windows and time.monotonic()<deadline and wait(p.process,0)!=0:
            enum(desktop,inspect,0); time.sleep(.05)
        assert windows,"Native mixer window missing"
        message=sig(u.SendMessageW,W.LPARAM,W.HWND,W.UINT,W.WPARAM,W.LPARAM)
        # The icon must be present as soon as the window is visible (no polling grace).
        assert message(windows[0],0x7f,1,0) and message(windows[0],0x7f,0,0), "Missing window icon"
        if png:
            time.sleep(1.5)  # let the first paint and the banner layout finish
            hits=capture(windows[0],png)
            if rack:
                print("PASS: channel rack screenshot "+str(png))
                white = splash_pixels(png)
                assert white < 40, "Made with JUCE badge visible in bottom-right corner (white pixels: %d)" % white
                print("PASS: no Made with JUCE badge in the bottom-right corner (white pixels: %d)" % white)
            elif banner:
                assert hits>2000,"Echo banner not visible in the fixture state (banner pixels: %d)"%hits
                print("PASS: echo banner visible in fixture state, screenshot "+str(png))
            else:
                kids=children(p.pid,p.process)
                assert not kids,"EZS-002: the DSP tab started another process: %r"%kids
                print("PASS: DSP studio tab open in ONE process (no child process), screenshot "+str(png))
        assert post(windows[0],0x10,0,0)
        assert wait(p.process,8000)==0,"Mixer did not close"
        code=W.DWORD(); assert exitcode(p.process,C.byref(code)) and not code.value,code.value
        print("PASS: native EZ Sound window opened and closed on an isolated Windows desktop")
    finally:
        if p.process:
            if wait(p.process,0)!=0: end(p.process,1); wait(p.process,2000)
            close(p.thread); close(p.process)
        close_desktop(desktop)


class Entry(C.Structure):
    _fields_=[("size",W.DWORD),("usage",W.DWORD),("pid",W.DWORD),("heap",C.c_size_t),("module",W.DWORD),("threads",W.DWORD),("parent",W.DWORD),("prio",C.c_long),("flags",W.DWORD),("exe",W.WCHAR*260)]
def process_created(handle):
    times = [W.FILETIME() for _ in range(4)]
    get_times = sig(k.GetProcessTimes, W.BOOL, W.HANDLE, *([C.POINTER(W.FILETIME)] * 4))
    if not get_times(handle, *(C.byref(value) for value in times)):
        raise C.WinError(C.get_last_error())
    return (times[0].dwHighDateTime << 32) | times[0].dwLowDateTime


def children(pid, parent_handle=None):
    """Names of processes born after the parent instance (EZS-002 one-process check)."""
    open_process = sig(k.OpenProcess, W.HANDLE, W.DWORD, W.BOOL, W.DWORD)
    parent = parent_handle or open_process(0x1000, False, pid)
    if not parent:
        raise C.WinError(C.get_last_error())
    try:
        parent_created = process_created(parent)
    finally:
        if not parent_handle:
            close(parent)
    snap = sig(k.CreateToolhelp32Snapshot, W.HANDLE, W.DWORD, W.DWORD)(2, 0)
    if snap == W.HANDLE(-1).value:
        raise C.WinError(C.get_last_error())
    out = []
    entry = Entry()
    entry.size = C.sizeof(Entry)
    first = sig(k.Process32FirstW, W.BOOL, W.HANDLE, C.POINTER(Entry))
    next_entry = sig(k.Process32NextW, W.BOOL, W.HANDLE, C.POINTER(Entry))
    try:
        ok = first(snap, C.byref(entry))
        if not ok:
            raise C.WinError(C.get_last_error())
        while ok:
            if entry.parent == pid:
                handle = open_process(0x1000, False, entry.pid)
                if handle:
                    try:
                        if process_created(handle) > parent_created:
                            out.append(entry.exe)
                    finally:
                        close(handle)
                elif C.get_last_error() != 87:  # PID can exit between snapshot and open.
                    raise C.WinError(C.get_last_error())
            ok = next_entry(snap, C.byref(entry))
        return out
    finally:
        close(snap)
def run_check(exe,op):
    """EZS-002: run `ezSound.exe --mixer <op>` on an isolated desktop (its pop-out step opens a window). Returns the exit code."""
    deskname="BJSoundQA"+uuid.uuid4().hex
    desktop=create(deskname,None,None,0,0x1ff,None); assert desktop,C.get_last_error()
    p=Process()
    try:
        si=Startup(); si.cb=C.sizeof(si); si.desktop=deskname
        assert launch(str(exe),C.create_unicode_buffer(subprocess.list2cmdline([str(exe),"--mixer",op])),None,None,False,0,None,str(exe.parent),C.byref(si),C.byref(p)),C.get_last_error()
        assert wait(p.process,40000)==0,op+" did not finish in 40 s"
        code=W.DWORD(); assert exitcode(p.process,C.byref(code)); return code.value
    finally:
        if p.process:
            if wait(p.process,0)!=0: end(p.process,1); wait(p.process,2000)
            close(p.thread); close(p.process)
        close_desktop(desktop)

if __name__ == "__main__":
    fixture_data = tempfile.TemporaryDirectory(prefix="ezs-panel-")
    os.environ["EZSOUND_DATA_DIR"] = str(Path(fixture_data.name).resolve())
    exe=Path(sys.argv[1]).resolve()
    run(exe)
    # EZS-002: page 3 holds FxProView with the engine off, and the R12 names match.
    for op in ("dsp-tab-check","dsp-names-check"):
        code=run_check(exe,op)
        assert code==0,"%s exit %d"%(op,code)
        print("PASS: --mixer %s exit 0 on an isolated desktop"%op)
    # EZS-008: second run with the echo-guard fixture. The shot goes to the folder given as argv[2] (default: next to this script).
    shots=Path(sys.argv[2]) if len(sys.argv)>2 else Path(__file__).resolve().parent
    shots.mkdir(parents=True,exist_ok=True)
    # EZS-002: the window opened on the DSP studio tab. One process, engine off.
    os.environ["EZSOUND_OPEN_PAGE"]="studio"
    run(exe,shots/"panel-dsp-tab.png",banner=False)
    os.environ["EZSOUND_OPEN_PAGE"]="rack"
    run(exe,shots/"panel-channel-rack.png",rack=True)
    del os.environ["EZSOUND_OPEN_PAGE"]
