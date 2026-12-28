"""Windows boundaries for the outside-in Public acceptance checks."""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time
from contextlib import contextmanager
from dataclasses import dataclass

from comtypes import CLSCTX_ALL, COMMETHOD, GUID, HRESULT, IUnknown, CoCreateInstance, COMError
from ctypes import c_int, c_wchar_p
from pycaw.api.audiopolicy import ISimpleAudioVolume
from pycaw.constants import AudioDeviceState
from pycaw.pycaw import AudioUtilities, IAudioClient, IAudioSessionControl2, IAudioSessionManager2
from pywinauto import Desktop
from pywinauto.controls.hwndwrapper import HwndWrapper
from pywinauto.uia_defines import NoPatternInterfaceError


def until(probe, deadline, reason):
    while time.monotonic() < deadline:
        result = probe()
        if result and time.monotonic() <= deadline:
            return result
        time.sleep(min(.05, max(0, deadline - time.monotonic())))
    raise AssertionError(reason)


class IPolicyConfig(IUnknown):
    """Windows PolicyConfig client ABI. Only SetDefaultEndpoint is called."""

    _iid_ = GUID("{f8679f50-850a-41cf-9c72-430f290290c8}")
    _methods_ = [
        *(COMMETHOD([], HRESULT, method) for method in (
            "GetMixFormat", "GetDeviceFormat", "ResetDeviceFormat", "SetDeviceFormat",
            "GetProcessingPeriod", "SetProcessingPeriod", "GetShareMode", "SetShareMode",
            "GetPropertyValue", "SetPropertyValue")),
        COMMETHOD([], HRESULT, "SetDefaultEndpoint",
                  (["in"], c_wchar_p, "device_id"), (["in"], c_int, "role")),
    ]


class RestoreError(RuntimeError):
    """Fail the device-switch check and stop subsequent live checks."""


@dataclass
class Session:
    endpoint: str
    instance: str
    pid: int
    active: bool
    volume: object

    @property
    def state(self):
        return self.volume.GetMasterVolume(), bool(self.volume.GetMute())


class Audio:
    def __init__(self):
        self.devices = AudioUtilities.GetDeviceEnumerator()

    def outputs(self):
        collection = self.devices.EnumAudioEndpoints(0, 1)  # eRender, DEVICE_STATE_ACTIVE
        return [collection.Item(i).GetId() for i in range(collection.GetCount())]

    def output_names(self):
        """(friendly name, mix channel count) of each active playback output."""
        rows = []
        for endpoint in self.outputs():
            device = self.devices.GetDevice(endpoint)
            client = device.Activate(IAudioClient._iid_, CLSCTX_ALL, None).QueryInterface(IAudioClient)
            rows.append((AudioUtilities.CreateDevice(device).FriendlyName, client.GetMixFormat().contents.nChannels))
        return rows

    def default(self, role=1):
        return self.devices.GetDefaultAudioEndpoint(0, role).GetId()

    def sessions(self):
        for endpoint in self.outputs():
            device = self.devices.GetDevice(endpoint)
            manager = device.Activate(IAudioSessionManager2._iid_, CLSCTX_ALL, None)
            sessions = manager.QueryInterface(IAudioSessionManager2).GetSessionEnumerator()
            for index in range(sessions.GetCount()):
                control = sessions.GetSession(index).QueryInterface(IAudioSessionControl2)
                state = control.GetState()
                if state != 2:  # expired
                    yield Session(endpoint, control.GetSessionInstanceIdentifier(),
                                  control.GetProcessId(), state == 1,
                                  control.QueryInterface(ISimpleAudioVolume))

    @staticmethod
    def policy():
        return CoCreateInstance(GUID("{870af99c-171d-4f9e-af0d-e63df40c2bc9}"),
                                interface=IPolicyConfig)

    def restore_defaults(self, original):
        message = "Windows default output restore failed; see original-defaults.json"
        try:
            policy = self.policy()
            for role, device in original.items():
                try:
                    current = self.default(role)
                except (OSError, COMError):
                    current = None
                if current != device:
                    try:
                        policy.SetDefaultEndpoint(device, role)
                    except (OSError, COMError):
                        # Try the other roles even when one device has gone away.
                        continue
            until(lambda: all(self.default(role) == device for role, device in original.items()),
                  time.monotonic() + 5, message)
        except Exception as exc:
            raise RestoreError(message) from exc

    @contextmanager
    def default_on(self, endpoint, work):
        original = {role: self.default(role) for role in (0, 1, 2)}
        journal = work / "original-defaults.json"
        journal.write_text(json.dumps(original, indent=2), encoding="utf-8")
        with (work / "default-restore.log").open("wb") as log:
            # The child reads EOF even when the runner is terminated before finally.
            guardian = subprocess.Popen(
                [sys.executable, "-B", str(Path(__file__).resolve()), "--restore-on-eof", str(journal)],
                stdin=subprocess.PIPE, stdout=log, stderr=subprocess.STDOUT,
                creationflags=subprocess.CREATE_NEW_PROCESS_GROUP | subprocess.CREATE_NO_WINDOW,
            )
        try:
            policy = self.policy()
            for role in (0, 1):  # console and multimedia
                policy.SetDefaultEndpoint(endpoint, role)
            until(lambda: all(self.default(role) == endpoint for role in (0, 1)),
                  time.monotonic() + 5, "Windows did not switch the default output to B")
            yield
        finally:
            guardian.stdin.close()
            try:
                restored = guardian.wait(timeout=15) == 0
            except subprocess.TimeoutExpired:
                guardian.kill()
                guardian.wait(timeout=5)
                restored = False
            if not restored:
                self.restore_defaults(original)


def fxsound_driver(endpoint_id):
    """True when the endpoint's device or a parent of it is the FxSound driver (ezEndpointIdentity.h). Names do not
    count: fxvad.inf proves none. Reads the device tree only; opens no audio device."""
    config = ctypes.WinDLL("cfgmgr32")
    handle, pointer = wintypes.DWORD, ctypes.POINTER
    config.CM_Locate_DevNodeW.argtypes = [pointer(handle), wintypes.LPCWSTR, wintypes.ULONG]
    config.CM_Get_Device_IDW.argtypes = [handle, wintypes.LPWSTR, wintypes.ULONG, wintypes.ULONG]
    config.CM_Get_DevNode_Registry_PropertyW.argtypes = [
        handle, wintypes.ULONG, pointer(wintypes.ULONG), ctypes.c_void_p, pointer(wintypes.ULONG), wintypes.ULONG]
    config.CM_Get_Parent.argtypes = [pointer(handle), handle, wintypes.ULONG]
    node = handle()
    if config.CM_Locate_DevNodeW(ctypes.byref(node), "SWD\\MMDEVAPI\\" + endpoint_id, 0):
        return False
    for _ in range(32):
        instance, service = ctypes.create_unicode_buffer(201), ctypes.create_unicode_buffer(201)
        if config.CM_Get_Device_IDW(node, instance, 200, 0):
            return False
        size = wintypes.ULONG(200 * ctypes.sizeof(ctypes.c_wchar))
        if config.CM_Get_DevNode_Registry_PropertyW(node, 5, None, service, ctypes.byref(size), 0):   # 5 = service
            service.value = ""
        if service.value.casefold() == "fxvad" or instance.value.casefold().startswith("root\\fxvad\\"):
            return True
        parent = handle()
        if config.CM_Get_Parent(ctypes.byref(parent), node, 0):
            return False
        node = parent
    return False


def fxsound_endpoint():
    """True when an active playback endpoint of the FxSound driver exists. An installed app alone does not count."""
    return any(device and device.state == AudioDeviceState.Active and device.id.startswith("{0.0.0.")
               and fxsound_driver(device.id)
               for device in AudioUtilities.GetAllDevices())


def words(text):
    """Lower case with one space between words; punctuation and spacing do not count."""
    return " ".join(re.findall(r"[^\W_]+", text.casefold()))


def read_text(image, box):
    """The words Windows OCR reads in `box` (left, top, right, bottom) of a PIL image. The guide dims the
    window, so the crop is made grey, contrast-stretched, dark on light and four times larger."""
    from PIL import Image, ImageOps
    crop = ImageOps.autocontrast(image.crop(box).convert("L"), cutoff=1)
    crop = ImageOps.invert(crop).resize((crop.width * 4, crop.height * 4), Image.LANCZOS)
    crop = ImageOps.expand(crop, border=40, fill=crop.getpixel((0, 0)))
    with tempfile.TemporaryDirectory() as folder:
        path = os.path.join(os.path.realpath(folder), "ocr.png")
        crop.save(path)
        # -ExecutionPolicy applies to this one process. Windows PowerShell 5.1 can call the built-in OCR.
        done = subprocess.run(["powershell.exe", "-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass",
                               "-File", str(Path(__file__).with_name("windows_ocr.ps1")), "-Image", path],
                              capture_output=True, text=True, errors="replace", timeout=60,
                              creationflags=subprocess.CREATE_NO_WINDOW)
    if done.returncode:
        raise AssertionError(f"Windows OCR did not run (exit {done.returncode}): {done.stderr.strip()[:300]}")
    return words(done.stdout)


def shows(read, phrase):
    return bool(words(phrase)) and f" {words(phrase)} " in f" {read} "


class MixerUI:
    """Use UI Automation patterns scoped to the process we launched."""

    def __init__(self, pid):
        self.pid = pid
        self.desktop = Desktop(backend="uia")
        self.main = until(self.main_window, time.monotonic() + 15, "EZ Sound window did not open")

    def windows(self):
        return self.desktop.windows(process=self.pid, visible_only=True)

    def main_window(self):
        return next((window for window in self.windows()
                     if window.window_text().strip().casefold() == "ez sound"), None)

    def elements(self):
        for window in self.windows():
            yield window
            yield from (item for item in window.descendants() if item.is_visible())

    def find(self, names, types):
        for name in names:
            matches = [item for item in self.elements()
                       if item.element_info.control_type in types
                       and name.casefold() in (item.window_text().casefold(),
                                               (item.element_info.automation_id or "").casefold())]
            if len(matches) > 1:
                raise AssertionError(f"Ambiguous UI Automation control: {name}")
            if matches:
                return matches[0]
        return None

    def list_rows(self):
        """Every ListItem and MenuItem in every window of the app, by runtime id."""
        return {tuple(item.element_info.runtime_id): item for item in self.elements()
                if item.element_info.control_type in ("ListItem", "MenuItem")}

    def open_list(self, box, folder):
        """Open a combo box and return the names of the rows that this added. Disabled rows are not listed."""
        # The page fills its list on a 4 Hz timer and never refills an open list, so wait before opening.
        time.sleep(1)
        before = self.list_rows()
        try:
            expand = box.iface_expand_collapse
        except Exception:
            self.invoke(box)
        else:
            expand.Expand()
        try:
            rows = until(lambda: {key: row for key, row in self.list_rows().items() if key not in before},
                         time.monotonic() + 5, "The equalizer output list did not open")
        except AssertionError:
            tree = [f"{window.window_text()!r}: {item.element_info.control_type} {item.window_text()!r} "
                    f"enabled={bool(item.is_enabled())}"
                    for window in self.windows() for item in (window, *window.descendants())]
            (folder / "ui-tree.log").write_text("\n".join(tree), encoding="utf-8")
            self.press_escape()  # an open popup ignores the close message and would hide this reason
            raise
        return [row.window_text() for row in rows.values()]

    def control(self, names, *types):
        return until(lambda: self.find(names, types), time.monotonic() + 5,
                     f"Missing UI Automation control: {', '.join(names)}")

    @staticmethod
    def invoke(control):
        try:
            invoke = control.iface_invoke
        except NoPatternInterfaceError:
            control.iface_toggle.Toggle()
        else:
            invoke.Invoke()

    def page(self, *names):
        item = self.control(names, "Button", "TabItem", "RadioButton")
        if item.element_info.control_type == "TabItem":
            item.iface_selection_item.Select()
        else:
            self.invoke(item)

    def enter_text(self, edit, text):
        """Set an Edit. JUCE 6.1.6 editors have only the Text pattern, so type into the focused editor."""
        try:
            edit.iface_value.SetValue(text)
            return
        except NoPatternInterfaceError:
            edit.element_info.element.SetFocus()
        window = HwndWrapper(self.main.handle)
        for char in text:
            window.send_message(0x0102, ord(char))  # WM_CHAR
        until(lambda: edit.iface_text.DocumentRange.GetText(-1).strip() == text, time.monotonic() + 3,
              "The app file name did not reach its field")

    def assign_apps(self, names, channel="Music"):
        app_field = ("public-app-name", "addApp", "App file")
        if self.find(app_field, ("Edit",)) is None:
            self.page("Mixer")
            self.invoke(self.control(("Add by file name",), "Button"))
        for name in names:
            self.enter_text(self.control(app_field, "Edit"), name)
            selector = self.control(("public-app-channel", "addChannel", "Channel"), "ComboBox")
            try:
                expand = selector.iface_expand_collapse
            except NoPatternInterfaceError:
                self.invoke(selector)
            else:
                expand.Expand()
            choice = self.control((channel,), "ListItem", "MenuItem")
            try:
                selection = choice.iface_selection_item
            except NoPatternInterfaceError:
                self.invoke(choice)
            else:
                selection.Select()
            self.invoke(self.control(("public-assign", "Add app to channel", "Assign"), "Button"))
            self.control((f"strip.app.{name}",), "Button")
        self.invoke(self.control(("Add by file name",), "Button"))
        self.show_mix()

    @staticmethod
    def level_names(channel):
        return (f"public-{channel.lower()}-level", f"{channel} level", f"{channel} Personal level")

    def show_mix(self):
        if self.find(self.level_names("Music"), ("Slider",)) is None:
            self.page("public-mixer", "App levels", "Mixer")

    def level_action(self, percent, channel="Music"):
        slider = self.control(self.level_names(channel), "Slider").iface_range_value
        minimum, maximum = slider.CurrentMinimum, slider.CurrentMaximum
        if minimum != 0 or maximum not in (1, 100):
            raise AssertionError(f"{channel} level must expose a 0 to 1 or 0 to 100 range")
        return lambda: slider.SetValue(percent * maximum / 100)

    def mute_action(self, channel="Music"):
        control = self.control((f"public-{channel.lower()}-mute", f"{channel} mute", f"Mute {channel}",
                                f"Unmute {channel}", f"{channel} unmute"), "Button", "CheckBox")
        return lambda: self.invoke(control)

    def minimize(self):
        HwndWrapper(self.main.handle).minimize()
        until(self.is_minimized, time.monotonic() + 3, "EZ Sound window did not minimize")

    def is_minimized(self):
        return HwndWrapper(self.main.handle).is_minimized()

    def close(self):
        HwndWrapper(self.main.handle).post_message(0x0010)  # WM_CLOSE

    def send(self, message, wparam, seconds=5):
        """Send one window message to the main window only and wait for its answer."""
        send = ctypes.WinDLL("user32", use_last_error=True).SendMessageTimeoutW
        send.argtypes = (wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM,
                         wintypes.UINT, wintypes.UINT, ctypes.POINTER(ctypes.c_size_t))
        send.restype = wintypes.LPARAM
        result = ctypes.c_size_t()
        if not send(self.main.handle, message, wparam, 0, 0x0002, int(seconds * 1000),  # SMTO_ABORTIFHUNG
                    ctypes.byref(result)):
            raise AssertionError(f"EZ Sound did not answer window message 0x{message:04X}")
        return result.value

    def guide_opens(self, seconds=5):
        """True when the first-start guide shows within `seconds`."""
        try:
            until(lambda: self.find(("Skip guide",), ("Button",)), time.monotonic() + seconds, "")
        except AssertionError:
            return False
        return True

    def guide_closes(self, reason):
        until(lambda: self.find(("Skip guide",), ("Button",)) is None, time.monotonic() + 5, reason)

    def press_guide(self, name):
        self.invoke(self.control((name,), "Button"))

    def skip_guide(self):
        self.press_guide("Skip guide")
        self.guide_closes("Skip did not close the first-start guide")

    def drawn_text(self, path, boxes, hidden=None):
        """Save the window picture to `path` and OCR each screen box. `hidden` is painted out first."""
        from PIL import Image, ImageDraw
        time.sleep(.3)  # the window repaints after UI Automation already shows the new text
        self.screenshot(path)
        window = HwndWrapper(self.main.handle).rectangle()
        with Image.open(path) as saved:
            picture = saved.convert("RGB")

        def local(box):
            return (box[0] - window.left, box[1] - window.top, box[2] - window.left, box[3] - window.top)

        if hidden is not None:
            ImageDraw.Draw(picture).rectangle(local(hidden), fill="black")
        return [read_text(picture, local(box)) for box in boxes]

    def check_guide_step(self, step, total, named, picture):
        """The step shows, its controls are inside the window and clear of the guide card, and the text it
        quotes is drawn at them. Returns the quoted phrases that none of these controls draws."""
        def texts():
            return [item.element_info.name for item in self.elements()
                    if item.element_info.control_type == "Text"]

        until(lambda: any(text.startswith(f"Step {step} of {total}:") for text in texts()),
              time.monotonic() + 5, f"The guide did not show step {step}")
        shown = texts()
        window = HwndWrapper(self.main.handle).rectangle()
        card = self.control(("Guide card",), "Group").rectangle()
        areas = []
        for name, types, *above in named:
            box = self.control((name,), *types).rectangle()
            require_step = f"Guide step {step}"
            if not (window.left <= box.left < box.right <= window.right
                    and window.top <= box.top < box.bottom <= window.bottom):
                raise AssertionError(f"{require_step} points at a control outside the window: {name}")
            if card.left < box.right and box.left < card.right and card.top < box.bottom and box.top < card.bottom:
                raise AssertionError(f"{require_step} covers the control it points at: {name}")
            if above:  # the words are the strip title over the slider
                areas.append((box.left - box.width() // 3, box.top - box.width() * 5 // 4,
                              box.right + box.width() // 3, box.top))
            else:
                areas.append((box.left, box.top, box.right, box.bottom))
        card_text = [item.element_info.name for item in self.elements()
                     if item.element_info.control_type == "Text"
                     for box in [item.rectangle()]
                     if card.left <= box.left and box.right <= card.right
                     and card.top <= box.top and box.bottom <= card.bottom]
        if any(".exe" in line.casefold() for line in card_text):
            raise AssertionError(f"Guide step {step} shows a file extension")
        phrases = [phrase for line in card_text for phrase in re.findall(r'"([^"]+)"', line)]
        read = self.drawn_text(picture, areas, hidden=(card.left, card.top, card.right, card.bottom))
        for (name, *_), text in zip(named, read):
            if not any(shows(text, phrase) for phrase in phrases):
                raise AssertionError(f"Guide step {step} does not name the control: {name} (OCR read: {text!r})")
        return [phrase for phrase in phrases if not any(shows(text, phrase) for text in read)]

    def check_focus(self, name, reason):
        HwndWrapper(self.main.handle).set_focus()
        until(lambda: self.control((name,), "Button").element_info.element.CurrentHasKeyboardFocus,
              time.monotonic() + 3, reason)

    def focused(self):
        """The accessible name of the control that has the keyboard, or None when another program has it."""
        from pywinauto.uia_defines import IUIA
        element = IUIA().iuia.GetFocusedElement()
        return element.CurrentName if element.CurrentProcessId == self.pid else None

    def press(self, keys):
        """Real keys, sent only while EZ Sound is in front."""
        import win32gui
        import win32process
        from pywinauto.keyboard import send_keys
        window = win32gui.GetForegroundWindow()
        if not window or win32process.GetWindowThreadProcessId(window)[1] != self.pid:
            raise AssertionError("EZ Sound is not the foreground window; no key was sent")
        send_keys(keys, pause=.05)
        time.sleep(.25)

    def set_front(self):
        HwndWrapper(self.main.handle).set_focus()  # brings the window forward; no click

    def press_escape(self):
        window = HwndWrapper(self.main.handle)
        window.set_focus()
        time.sleep(.5)  # the app returns keyboard focus to the guide
        window.type_keys("{ESC}")

    def messages(self):
        texts = set()
        for item in self.elements():
            texts.add(item.window_text())
            if item.element_info.control_type in ("Text", "Edit"):
                try:
                    texts.add(item.iface_value.CurrentValue)
                except NoPatternInterfaceError:
                    pass
        return {text for text in texts if text}

    def screenshot(self, path):
        window = HwndWrapper(self.main.handle)
        window.set_focus()
        window.capture_as_image().save(path)


if __name__ == "__main__":
    if len(sys.argv) != 3 or sys.argv[1] != "--restore-on-eof":
        raise SystemExit("Expected --restore-on-eof and the original-defaults.json path")
    sys.stdin.buffer.read()
    original = json.loads(Path(sys.argv[2]).read_text(encoding="utf-8"))
    Audio().restore_defaults({int(role): device for role, device in original.items()})
    print("Windows playback defaults restored and verified")
