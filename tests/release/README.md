# Public edition release checks

Run from this directory on an interactive Windows 10 or 11 test PC with Python 3.10 or newer and Windows PowerShell 5.1. Use the Public edition executable. Close other EZ Sound instances before starting. Each script launch gets an absolute scratch directory in the child environment as **EZSOUND_DATA_DIR**. The scripts read system state and leave Windows settings alone. Keep all output files outside the folders being checked.

## Speed

Run in an interactive terminal on the Windows desktop.

~~~powershell
python measure_speed.py --exe 'C:\QA\EZSound\ezSound.exe' --output 'C:\QA\speed.tsv'
~~~

Press Enter for each of five launches. Leave the app alone for idle and minimized sampling. At the slider cue, focus EZ Sound and continuously move the same unassigned channel slider until the stop cue. Use a channel with no app assignments so the drag leaves Windows app volumes alone. Use the same gesture in each run. The script checks that the window stays foreground during the slider phase. The tester supplies and verifies the movement.

The TSV contains raw runs and the median and maximum across all five runs for each metric. Startup runs from immediately before process launch until the first visible EZ Sound main window responds to a Win32 message. CPU is average process CPU as a percent of total logical-CPU capacity for the phase. RAM is the highest working set sampled at roughly 200 ms intervals. Startup and resource measurements cover the EZ Sound process. CPU speed limits, maximum and current MHz per logical CPU, AC or battery state, charge and battery-saver state are recorded before and after each run. Compare results under the same power conditions. Use **--seconds** to set the phase length and **--timeout** to set the window wait limit.

## Removal

Run both snapshots on the same PC, as the same interactive user. Use the same access level for both. Use an elevated terminal for snapshot collection if scheduled tasks are inaccessible in the ordinary terminal. Keep the same audio apps and streams open across both snapshots so Core Audio exposes comparable sessions. Use the ordinary desktop terminal to run the app.

~~~powershell
python removal_check.py snapshot --install-root 'C:\QA\EZSound' --output 'C:\QA\before.json'
~~~

Extract the ZIP into the recorded directory. Start `ezSound.exe` directly as the test user so the ordinary settings paths and registry branch are used. In **Settings**, enable **Start with Windows**. Verify that the `EZ Sound` value in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run` is the quoted path to the extracted executable followed by `--minimized`. Turn it off, verify that the value is gone, then close the main window with **X**.

For an isolated launch smoke check, the following command redirects application data into a temporary directory. Use the direct launch above for removal evidence.

~~~powershell
python removal_check.py run --exe 'C:\QA\EZSound\ezSound.exe'
~~~

Remove EZ Sound using the Public package's removal procedure, then take the second snapshot and compare.

~~~powershell
python removal_check.py snapshot --install-root 'C:\QA\EZSound' --output 'C:\QA\after.json'
python removal_check.py compare 'C:\QA\before.json' 'C:\QA\after.json'
~~~

Supply one **--install-root** per package directory. Missing roots are valid. The snapshot inventories files and folders in those roots and the EZSound and EZ Sound folders under Roaming and Local AppData. It records Run and RunOnce entries including the policy Run keys in HKCU and HKLM, both Windows registry views, and files in both Windows Startup folders. The engine registry inventory records subkeys and hashed values under HKCU Software\EZSound and under Software\DFX in both HKCU and HKLM, in both registry views. It captures task definitions, service and driver commands, start modes and current states, default playback and recording devices for all three Windows roles, and volume and mute for existing sessions on active playback endpoints. Volume is a scalar from 0 to 1. Apps without an enumerated session have no reading. A process image path is used where Windows provides one, with a name and PID fallback. File contents, command values, and task definitions are represented by hashes.

Each changed entry appears as a JSON line with its old and new values. Exit 0 means the snapshots match. Exit 1 means at least one entry differs, including normal background changes. Exit 2 means the check could not complete. Use the same version of the snapshot script for both captures. Keep the snapshots on the test PC because they contain local paths and system inventory.

## Network

Run the control and then the app check.

~~~powershell
python network_check.py --control
python network_check.py --exe 'C:\QA\EZSound\ezSound.exe' --seconds 30
~~~

The control opens one TCP connection from a Python child to a listener on 127.0.0.1 and succeeds only when the sampler finds the child's PID and exact TCP endpoint pair. The app check samples **netstat -ano** and the Windows process tree, including observed descendants, from launch. It prints observed TCP listeners, including wildcard bindings, and any UDP bindings. A listener's bind address is local to the test PC. A remote TCP peer outside the test PC produces FAIL and exit 1. An observed UDP socket produces INCONCLUSIVE and exit 2 when there is no observed remote TCP peer, because netstat reports the UDP binding but omits its peer. PASS and exit 0 require no remote TCP peer and no unverified UDP peer in the samples. Polling can miss short-lived sockets and processes between snapshots. Use **--interval** to set the delay between polls.

## Offline tests

These commands use fake data and run on Linux or Windows.

~~~text
python -m unittest -v test_release
python measure_speed.py --selftest
python removal_check.py --selftest
python network_check.py --selftest
~~~
