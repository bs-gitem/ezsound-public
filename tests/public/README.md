# EZ Sound Public acceptance tests

Use a dedicated Windows test PC with an interactive desktop. Close both editions of EZ Sound. Keep other apps and Windows sound settings stable during the run. Run AT-09 on one image without FxSound and on one image with FxSound. Connect two active playback outputs for AT-04. The runner uses all active playback outputs for AT-01 and AT-08.

## Prepare the test PC

Use 64-bit Python 3.12 or later and the Visual Studio C++ x64 developer command prompt. Install the Python packages and build the player on the test PC. Put the fixture executable outside the package and source export.

```cmd
py -3.12 -m pip install pycaw comtypes pywinauto pillow
cl /nologo /EHsc /std:c++17 /MT /Fe:ez-silent-player.exe path\to\tests\public\silent_player.cpp ole32.lib uuid.lib
```

AT-12 reads the window with the built-in Windows OCR, so the test PC needs the en-US OCR engine. It runs `tests/public/windows_ocr.ps1` in Windows PowerShell 5.1. Without the engine, AT-12 fails.

Keep the sibling Python files in `tests/` available. Unzip the Public release into an empty folder. Use its matching source export for AT-11. Put evidence in a new folder outside both scan inputs.

```cmd
py -3.12 -B tests\public\run_public.py C:\qa\public C:\qa\evidence --test-machine --player C:\qa\ez-silent-player.exe --package-zip C:\qa\public.zip --source-export C:\qa\public-source.zip --allow-list C:\qa\allow-list.json --commit COMMIT --exe-sha256 EXE_SHA256 --zip-sha256 ZIP_SHA256
```

Add `--test AT-04` to run just that test. Repeat `--test` to select several IDs. AT-10 needs the package and an unobstructed interactive desktop for its screenshot. AT-11 needs the package, source export and reviewed allow-list. Both can run without the player.

Read `results.tsv` in the evidence folder. Each selected test gets one row with its ID, result, reason and any commit and SHA-256 values supplied on the command line. Exit code 1 means at least one row recorded FAIL, SKIP or UNPROVEN. Read the test folder for the process logs or failure details. The runner uses a separate scratch `EZSOUND_DATA_DIR` for each test. It keeps the scratch data with the evidence.

AT-04 changes the console and multimedia default output. The runner records all three original playback defaults in `AT-04/original-defaults.json` before the change. A separate process restores and verifies each role when its runner pipe closes, including after termination of the runner process alone. Check `AT-04/default-restore.log` after a forced stop. Keep both devices connected until this check ends. If the process tree or machine stops, or restoration fails, use the saved IDs to restore the outputs on the test PC before continuing.

## Product UI Automation contract

The harness uses the name or AutomationId of each control. Prefer the IDs below. The runner also recognizes the listed names. Use a release with these controls on one EZ Sound process and no competing instance.

| Action | Preferred ID | Recognized names and required UI Automation pattern |
| --- | --- | --- |
| Open assignments | `public-assignments` | Assignments, or the assignment controls already visible in Mixer. Use Invoke or SelectionItem for navigation. |
| Set app file name | `public-app-name` | addApp or App file. Set the Edit through Value. |
| Pick a channel | `public-app-channel` | addChannel or Channel. Expand the ComboBox and select the requested channel from the list or menu. |
| Assign the app | `public-assign` | Add app to channel or Assign. Use Invoke. Show a row or chip named with the executable name or prefixed with `chip:`. Accept an executable name before it has a Windows session. |
| Open the mixer | `public-mixer` | App levels or Mixer. Use Invoke or SelectionItem. |
| Set a channel slider | `public-<name>-level` | `<Name> level` or `<Name> Personal level`. Use writable RangeValue, 0 to 1 or 0 to 100. |
| Toggle a channel mute | `public-<name>-mute` | `<Name> mute`, `Mute <Name>`, `Unmute <Name>` or `<Name> unmute`. Use Invoke or Toggle. |
| Open the equalizer | `public-equalizer` | Equalizer or Sound Enhancer. Use Invoke or SelectionItem. |
| Equalizer Power | `public-equalizer-power` | Power. Shown when the FxSound playback endpoint exists. AT-09 does not press it. |
| Output list | | `Equalizer output`, a ComboBox. Shown when the FxSound playback endpoint exists. |
| Install the driver | `equalizer-driver-install` | Visible text `Install the FxSound driver`. Shown without the endpoint. AT-09 does not press it. |

The runner uses the original player executable as a template. A new executable name and new session GUIDs keep each test app independent. WASAPI creates no-persistence sessions and submits silent buffers. When a test needs a fresh Windows session, the player leaves the Windows gain and mute at their defaults. Core Audio reads sessions on each playback endpoint and matches the fixture PID and session count.

## First-start guide

A new profile opens the guide. For AT-01 to AT-10 the runner presses Skip, as a user does. There is no hidden switch. AT-12 checks the five steps, including that each step points at a visible control clear of the card. It clicks Sound Enhancer while the guide stays open. It then restarts, opens the guide from Settings and presses Esc. It saves `AT-12/step-1.png` through `step-5.png`. AT-12b starts with a settings file from before the guide. The runner uses these names.

| Control | Accessible name | Required UI Automation pattern |
| --- | --- | --- |
| Guide buttons | `Previous guide step`, `Next guide step`, `Finish guide`, `Skip guide` | Invoke |
| Guide card | `Guide card` | A group with a bounding rectangle |
| Open the guide again | `Show the guide` on the Settings page | Invoke |

`output-list` opens the **Equalizer output** list and compares its names with the active Windows playback outputs that can be chosen. It records SKIP without an FxSound playback endpoint. A blocked row is disabled and UI Automation does not list it, so the FxSound output and one-channel outputs are expected to be absent. Row `output-check` covers the grey FxSound row. The row does not prove that the FxSound row shows on this PC. `output-list.json` records both lists.

AT-12c uses the keyboard alone. It checks that the first mixer control has the focus when the window opens and when Esc closes the guide. It then presses Tab, Enter and the Down arrow, and reads the level and mute from Windows. Look at `AT-12c/focus-at-start.png`: it must show the focus mark on the System header.

`session-end` sends `WM_QUERYENDSESSION` and `WM_ENDSESSION` to the EZ Sound main window. The messages are simulated; the row does not sign out or shut down Windows. It checks an ending session twice, right after a change and after the autosave wrote it (the process is ended as soon as the message returns, and the next start changes the level once more), a cancelled shutdown and a normal close. `session-end.json` records the replies and times.

`py -3.12 -B tests\run_cpp_test.py test_first_start_mark.cpp` checks the first-start decision without a window.

## Closing EZ Sound

On orderly close, EZ Sound restores the levels and mutes it changed for sessions that are still reachable. It preserves fields that Windows changed after EZ Sound last wrote them. Apps that closed or whose sessions disappeared may be unavailable for restoration. A crash or forced stop can leave the last levels and mutes in Windows. The next start reads its session journal, and a normal close then restores them. If you do not start EZ Sound again, check those apps in Windows Volume mixer.

## AT-08 walkthrough

Use a fresh Windows user without the mixer hardware or its driver. Give a person or agent the final ZIP and its shipped README. Using only that README, they should start EZ Sound and repeat AT-01 with two Music apps. Record their result in the release evidence. The harness records UNPROVEN after it verifies fresh ZIP extraction and AT-01 in an isolated data folder.

## AT-10 visible icons

Open `AT-10/mixer.png` next to `AT-10/label-check.log` and verify that the shown System, Browser, Music, Game and Chat strips each display the icon for that channel ID. Keep the screenshot with the label-check output for review.

## AT-11 allow-list

Scan the actual Public exports. Keep control executables and source variants outside them. The scanner reads bytes and paths in both inputs, including members of ZIPs in either tree. It checks case-insensitive ASCII and both UTF-16 byte orders. Include the pinned standalone license notice and the scanner's term definitions in the reviewed allow-list when those files occur in either scan input.

Generate the occurrence list from a clean release and its matching source export. Keep the JSON outside both inputs. Supply `--allow-list` to AT-11.

`reviewed_names.json` pins what a reviewed file may hold. For `ezSound.exe` it lists each whole printable string with its encoding, count and reason. For every other file it lists each whole line and its count; the reason covers the file. A UTF-16 hit in such a file has no pinned line, so it fails. Offsets and file hashes come from the build.

The generator exits 1 and writes no list when a string or line is not pinned, or occurs more often than pinned. It prints the file, encoding and text. A pinned entry that occurs less often is printed as stale and does not fail. CRLF and LF text compare equal. A string ends at the first byte that is not printable ASCII, tab or line end. If other printable bytes touch a string, the run changes and the generator fails; review it before you change the list. Do not pin a path, hash or address that changes between builds. Do not pin a string that the Public window shows and that names retired hardware.

The pinned list holds the retired names itself. The generator accepts its exported copy only when it equals the list the generator reads, apart from line ends. Use `--reviewed` to read another list. Change the list in a reviewed commit.

```cmd
py -3.12 -B tests\public\make_allow_list.py --package C:\qa\public --source-export C:\qa\public-source.zip --out C:\qa\allow-list.json
```

Each object identifies one occurrence and includes a `reason` for its file. AT-11 uses these keys.

| Key | Value |
| --- | --- |
| `scope` | `source` or `package` |
| `path` | Exact path from `name-scan.json`. Nested members use `archive.zip!/member`. |
| `encoding` | `ascii`, `utf-16-le`, `utf-16-be` or `path` |
| `offset` | The reported zero-based byte offset |
| `sha256` | Lowercase SHA-256 of the exact file or ZIP member containing the occurrence |
| `purpose` | `required notice`, `loop protection` or `scanner terms` |
| `reason` | Reason the exact occurrence is allowed |

Review each match before adding it. File changes invalidate its entries. AT-11 always copies a text file and the release executable, appends one marker to each and requires the scanner to find both at their exact offsets.

## Control tests

Use an unmodified Windows package to verify the acceptance row first (AT-08 should record UNPROVEN with the automated steps completed). Use a disposable Public tree for each planted fault. Apply one patch with `git apply <path-to-patch>`, rebuild to an empty output folder, and rerun only the matching row with fresh evidence. Use the same player and environment. Compare the exact reason column of `results.tsv`, then discard the patched copy. For CT-08, create a new ZIP from the faulty staging folder and provide it with `--package-zip`. For CT-11, use the two planted copies and the allow-list from the clean inputs. The self-test also requires the exact offsets of one ASCII marker in a copied source file and one UTF-16 marker in a copied executable.

| Control | Acceptance row | Exact FAIL reason |
| --- | --- | --- |
| CT-01 | AT-01 | Music sessions did not reach 50% within 2 s |
| CT-02 | AT-02 | New Music app did not reach 50% within 3 s (visible) |
| CT-03 | AT-03 | Startup without a saved level changed a session |
| CT-04 | AT-04 | Music did not reach 50% on device B within 3 s |
| CT-05 | AT-05 | Mute did not reach every session within 2 s |
| CT-06 | AT-06 | Restart did not restore both assignments, levels and mutes |
| CT-07 | AT-07 | Close did not restore original session volumes and mutes |
| CT-08 | AT-08 | Fresh ZIP did not set every Music session to 50% within 2 s |
| CT-09 | AT-09 on the image without FxSound | Equalizer did not show the text 'Install the FxSound driver' |
| CT-10 | AT-10 | label-check rejected the channel icons; see label-check.log |
| CT-11 | AT-11 | Retired name found outside the allow-list; see name-scan.json |
| CT-12 | AT-12 | The guide opened again at the second start |
