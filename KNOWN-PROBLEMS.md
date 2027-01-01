# Known problems

I would rather tell you what is wrong up front than have you find out on your own.

## The equalizer

- It needs the FxSound audio driver. Without it, the **Sound Enhancer** page shows **Install the FxSound driver**.
- It can add a delay. In a computer simulation, sound data that Windows delivers late could still leave a gap of about 4 ms.
- I heard no delay or gap in a short test on one more Windows 11 PC with one TV output. I did not measure the delay in that listening test.
- Call apps that use the Windows communications device bypass the equalizer. Apps that use a specific output keep that output.
- Sound can briefly drop while the device format changes or you adjust the equalizer. If it keeps happening, turn the equalizer off.

## The equalizer does not start

Find the message on the **Sound Enhancer** page.

- **Choose a playback output in EZ Sound.** Choose your speakers or headphones in the output list marked **Choose output** when it is empty.
- **The selected playback output is inactive.** or **The selected playback output is missing.** The saved output is not connected, so the list does not show it and the box reads **Saved output not connected**. Connect the device, or choose another output.
- **The selected output returns audio to the EZ Sound input.** The saved output sends the sound back to the equalizer. Choose your real speakers or headphones.
- **Close FxSound first, then press Power again.** Quit the FxSound app. You can leave it installed.
- **Another audio processor is running. DSP stays off.** Quit the other audio processing program.
- **Check that the FxSound playback device is enabled, then try the equalizer again.** Turn on that device in Windows sound settings.

The equalizer is off. Select the **Equalizer off** button to turn it on and try again. You can keep using **Mixer** while you work on the equalizer.

## Your output did not come back

If Windows still plays to **FxSound** and you hear nothing, start EZ Sound again, or choose your speakers or headphones in Windows **Settings** → **System** → **Sound**. If the old output was unplugged, EZ Sound waits a few seconds and then moves Windows to another output. It stays there when you plug the old one back in. Choose your output again in Windows and on the **Sound Enhancer** page before you turn the equalizer on. After a crash, also check that device’s volume and mute.

## No sound after the driver install

- **You closed EZ Sound during the install, or it was forced to stop.** Windows can stay on the **FxSound** output, and you hear nothing. Cure: choose your speakers or headphones in Windows **Settings** → **System** → **Sound**.
- **Windows changed your output late, after the install.** You hear nothing. Cure: choose your speakers or headphones in the same Windows sound settings.

## An output is quieter than before

An output that EZ Sound used can stay quieter than before, or stay muted. EZ Sound never makes it louder when it lets go. Cure: turn it up, or unmute it, in Windows.

## Controls that this version does not have

No button or shortcut mutes all channels at the same time, so you have to mute each channel. EZ Sound also shows no icon in the notification area. It minimizes to the taskbar.

## Not tested on this release

- Broader Windows and hardware coverage is still untested. The earlier checks used Windows build 26300. The short Windows 11 listening test above used one TV output.
- The start at Windows sign-in is not tested.
- A real sign-out, shutdown and restart of Windows are not tested. Only simulated messages are.
- A download from the release page, then an install and a first start on a clean PC, are not tested.
- The Windows warning for a downloaded copy is not tested.
- The build from the released source worked on one laptop. It is not tested on other PCs.
- I don’t give check counts for the final release installer.
- An update, a removal of the app, and a removal of the driver are not tested on a clean PC.
- An install or removal with the password of a different administrator account is not tested.
- A PC without an audio output, an output that is unplugged while EZ Sound runs, and a full disk are not tested.
- The GitHub bug report form and private vulnerability reporting are not tested.

## Image library

JUCE 6.1.6 contains libjpeg 6b, and there are known reports about that library. CVE-2018-11813 is in the Targa reader of the cjpeg tool, and that file is not in the JUCE copy. CVE-2020-14152 means the memory limit option is ignored, so a crafted JPEG can use a lot of memory. CVE-2020-14153 is listed for libjpeg 8 to 9c, but Ubuntu also marks its 6b package. The last two need a crafted JPEG.

EZ Sound loads its own image files from its own folder and has no image picker. The **Applications** list also reads the icon and display name from the local program files of apps that play sound. For a program on a network drive or share, the list uses the file name and a default icon without opening the file.

## Windows warns when you open EZ Sound

Windows SmartScreen can warn you about unsigned programs. EZ Sound and its installer are not signed. Read the [SmartScreen section](README.md#windows-smartscreen-warning) before you run the installer.

## Updates replace program folders

An update replaces the `assets` and `Factsoft` folders under the EZ Sound program folder, so keep your own files elsewhere.

## The installer or uninstaller says that EZ Sound is still running

EZ Sound can be waiting for you in a box named **Unsaved mixer changes**. Answer the box, close EZ Sound with the main window’s **X**, then try again.

## An app does not appear in the mixer

Open **Mixer** and scroll to **Applications**. Play sound in the app through the current output so that Windows gives EZ Sound a session it can control. If you switched outputs while the app was playing, play sound through the new output and look again.

A relay program that carries sound from other apps can appear under **Applications**. Leave the relay program unassigned.

## Two programs share one row

EZ Sound identifies an app by its file name. Two programs with the same file name share one row, channel, volume and mute setting.

## An app is too loud or too quiet after EZ Sound stops

When you close the main window, EZ Sound normally puts back the old level and mute of each session it can reach, as long as those values still match what EZ Sound wrote last. After a crash or forced stop, start EZ Sound again and then close it with the main window’s **X**. The old volume and mute come back at a close of EZ Sound only if the app is running at that close, within 30 days, on the same output, and Windows still holds the value that EZ Sound wrote last. If several windows or copies of one app had different old volumes, EZ Sound can leave them alone. EZ Sound also can’t do it if its notes file is damaged or could not be written, and it may not be able to if Windows itself crashed or lost power. If an app is still wrong, close EZ Sound and fix it in Windows **Volume mixer**. EZ Sound can mistake a volume you set for its own if the values are identical. A channel slider can also show 100 while an app stays at the lower volume from before the crash.

## A mixer change did not save

A crash can lose recent mixer changes, and damaged mixer settings can fall back to defaults. If the file `EZ Sound.settings` is damaged, EZ Sound first keeps a copy named `EZ Sound.invalid.settings` in the same folder, then starts with default settings. A later damaged file gets a number in the name, such as `EZ Sound.invalid2.settings`. If it can’t make that copy, it leaves the file alone, shows a message, and doesn’t save those settings until you fix it. If your changes disappear, check that the drive has free space, open EZ Sound again, and make the changes again.

## EZ Sound does not open a second window

It is already open. Look for the window on the Windows taskbar and select it to bring it back.

## Windows tries to start EZ Sound after you remove it

The uninstaller removes this entry for every signed-in user. If a copy of EZ Sound that you ran from an extracted folder is gone, check the per-user Run entry under `HKEY_CURRENT_USER\Software\Microsoft\Windows\CurrentVersion\Run`. For an installed copy, see [Removal details](#removal-details).


## Check the download

Open Windows PowerShell in your download folder. Run `Get-FileHash .\EZSound-Setup-0.4.1.exe -Algorithm SHA256`. Compare the result with the value in the `.sha256` file. Letter case does not matter. A match checks that the download matches the checksum. Get both files from the project's release page.

## Driver and output changes

The driver install needs administrator rights and runs from the installed copy of EZ Sound. Declining the Windows prompt cancels the install. Keep EZ Sound open while the install runs. EZ Sound sets a new driver device to 30% volume when it can. If Windows needs a restart first, the device can start at full volume. Turn the Windows volume down before you play sound.

When you turn off the equalizer or close EZ Sound, the app tries to restore your previous Windows output. After a forced stop, open EZ Sound again if your output did not return. If you select a different output in Windows while the equalizer runs, the equalizer turns off and keeps your Windows choice. To use that output with the equalizer, pick it in **Sound Enhancer** and turn the equalizer on again.

For manual changes to the equalizer, select **Show faders** to use sliders or **Draw curve** to return to the graph.

## Local files and settings

The mixer stores assignments and channel levels in `assignments.json` and `channel-state.json` under `%APPDATA%\EZSound`. It applies saved levels and mutes to assigned apps when you start it again. Close EZ Sound before you rename `channel-state.json` to reset levels and mutes. It keeps the assignments.

The mixer writes old levels and mutes to `session-journal.txt` before it changes an app. The journal can hold app names and session and output IDs that include program paths. The app also saves output IDs for recovery while the equalizer runs.

Closing EZ Sound normally attempts to restore volume and mute separately. It leaves a value alone if you changed it after EZ Sound wrote it. Windows can keep the changed level if you close the app whose level you changed first. Minimizing EZ Sound keeps it running.

If EZ Sound cannot save your channel levels at close, **Unsaved mixer changes** asks whether to quit. **Yes** closes without saving. **No** keeps EZ Sound open and leaves its current volume changes in place. During Windows sign-out, shutdown or restart, EZ Sound tries to save and restore without showing the box. It can lose the latest levels if the save fails.

## Removal details

The uninstaller closes EZ Sound before removing it. It removes the **Start with Windows** entry for this installed copy from signed-in users. If EZ Sound installed a driver device, the uninstaller tries to remove that device. It leaves the device alone while the FxSound app is installed. Windows keeps the driver files. If device removal fails, Setup asks whether to remove the app anyway.

To clear your data after uninstalling, remove `%APPDATA%\EZSound` and `%APPDATA%\EZ Sound`. Some values also stay under `HKEY_CURRENT_USER\Software\EZSound`. If you set `EZSOUND_DATA_DIR` to an absolute path, EZ Sound uses that folder for its files instead. Other copies under the same Windows account can share these locations. Each Windows user has their own settings.

## Build details

The script uses pinned sources for [FxSound](https://github.com/fxsound2/fxsound-app) and [JUCE](https://github.com/juce-framework/JUCE). It also checks the SHA-256 of the zlib and libpng archives. The default build directory is `.build`. Use `-Output` to stage the package in a different, empty folder. The script clears a previous default staging folder.

Install Inno Setup 7 and add `-InnoCompiler <path to ISCC.exe>` to the build command to make the installer and checksum in `dist`. For an offline build, provide the pinned dependency archives with `-OfflineDependencies`. See `scripts/build.ps1` and the lock files under `dependencies`.
