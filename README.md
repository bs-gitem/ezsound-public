# EZ Sound Public

I made EZ Sound so I could turn down several Windows apps with one slider. Group your apps into channels and give each group its own volume and mute. Use **Sound Enhancer** if you also want to change how your speakers or headphones sound.

## What you need

- A 64-bit Windows PC and a working sound output. Setup requires Windows 10 or later. See [Known problems](KNOWN-PROBLEMS.md#not-tested-on-this-release) for what I have tested.
- Administrator rights to install EZ Sound and, if you use the equalizer, its FxSound driver. The mixer works without that driver.

## Install

1. From [Releases](https://github.com/bs-gitem/ezsound-public/releases), download `EZSound-Setup-0.4.1.exe`.
2. Run Setup and accept the Windows prompt.
3. Open **EZ Sound** from the Start menu.

Setup puts EZ Sound in the `EZ Sound` folder under Program Files.

### Optional: check the download

You can [check that your download matches the published file](KNOWN-PROBLEMS.md#check-the-download).

### Windows SmartScreen warning

Windows SmartScreen may show a warning when you run Setup. See the [Code signing policy](#code-signing-policy).

## First use

1. Open **Mixer** and play sound in an app. Look for the app under **Applications** below the channels.
2. Drag the app onto a channel such as **Music**. You can also select **Move to** on the app's row and pick a channel.
3. Move the slider under **Music** to change the volume of the apps there. **Mute** silences that channel. Press **Muted** to restore sound.

The first time you open EZ Sound with fresh settings, a guide opens. Use **Next** and **Back** to move through it. Select **Done** or **Skip** to close it. To open it again, go to **Settings** and select **Show the guide**.

![The Mixer page with channels and the Applications list](docs/images/mixer.png)

## Use the equalizer

1. Open **Sound Enhancer**. If you see **Install the FxSound driver**, select it and follow the Windows prompts. Restart if EZ Sound asks you to.
2. Open **Choose output** and pick your speakers or headphones. If you already picked an output, the list shows its name.
3. The equalizer is off. Select the **Equalizer off** button to turn it on. With sound playing, pick a preset in **Playback** to hear the change. Select **Equalizer on** to turn it off.

![Sound Enhancer with Playback, Effects and the equalizer](docs/images/sound-enhancer.png)

While the equalizer runs, Windows uses **FxSound** as its default output. If the sound stops or the equalizer cannot start, see [Known problems](KNOWN-PROBLEMS.md#the-equalizer).

## Update

Run the newer installer. Setup asks EZ Sound to close before it replaces the program files. Your settings stay. If Setup cannot close the app, close it with the window's **X** and try again.

## Remove the app

Open Windows **Settings**, then **Apps**. Find **EZ Sound** in the installed apps list and select **Uninstall**. The uninstaller keeps your settings and presets. See [Removal details](KNOWN-PROBLEMS.md#removal-details) for what happens to the driver and where to find your saved data.

## Privacy

The mixer uses the Windows audio controls on your PC. EZ Sound saves assignments, settings, presets and recovery records locally. The records can include program paths and Windows audio session and output IDs. See [Local files and settings](KNOWN-PROBLEMS.md#local-files-and-settings).

The EZ Sound app code has no automatic update check or code that uploads app names, usage data or crash reports. This covers the app source. JUCE and the driver have their own code. The driver's **What is this?** link opens the FxSound website in your browser. Building from source can download dependencies.

## Code signing policy

EZ Sound is not signed yet. I plan to apply to SignPath Foundation for free code signing. They decide if they accept it.

- Committer, reviewer and approver: [bs-gitem](https://github.com/bs-gitem)
- Privacy: This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it.

## Credits and license

I built EZ Sound from the [FxSound app source](https://github.com/fxsound2/fxsound-app). The equalizer uses the [FxSound audio driver](https://github.com/fxsound2/fxsound-driver/tree/v14.1.0.0). I ship the driver unchanged. The FxSound project made both. EZ Sound also uses JUCE, Power Technology DSP code, Microsoft runtime files, Barlow fonts and Lucide icons.

EZ Sound Public uses the [GNU Affero General Public License, version 3](LICENSE). See [Third-party notices](THIRD-PARTY-NOTICES.txt) for the terms and credits for the other components.

## Build from source

Use a clone of the public repository, or extract `ezSound-source.zip` from the installed Program Files folder. Install Visual Studio 2022 or Build Tools with the x64 C++ tools (v143) and a Windows SDK. Have Python 3 and Git on your path. In Windows PowerShell, from the folder that contains `scripts`, run:

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\build.ps1
```

The build checks pinned dependencies and puts the x64 app and source archive in `dist\ezSound`. For the installer and offline build options, see [Build details](KNOWN-PROBLEMS.md#build-details).

## Report a problem

Open [Issues](https://github.com/bs-gitem/ezsound-public/issues) in the project's GitHub repository. Tell me your EZ Sound version, your Windows version and the shortest steps that show the problem. See [Contributing](CONTRIBUTING.md) for more. For a security issue, use the [private reporting instructions](SECURITY.md).
