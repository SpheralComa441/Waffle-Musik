# Waffle-Musik — Apple Music Flicker Workaround for Windows

**Waffle-Musik** is a small native Windows launcher (~120 KB, no dependencies, no background process) that starts **Apple Music** in a way meant to stop the screen flickering on **G-Sync / VRR** displays. It is the sibling of [Cloudy](https://github.com/SpheralComa441/Cloudy), which does the same for Claude Desktop.

> **Status: not yet confirmed on real hardware.** The program is tested against a simulated NVIDIA driver (see [Tests](#tests)). Whether the flicker actually stops has to be checked on a PC with a GeForce card and Apple Music. Record the result in [Results](#results).

## Why not just Cloudy with another name

Cloudy passes Chromium switches (`--disable-gpu-compositing`) to Claude Desktop, which is an Electron app. Apple Music for Windows is a native WinUI app and has no such switches. Waffle-Musik therefore offers two other ways:

| Mode | What it does | Keeps | Costs |
| :--- | :--- | :--- | :--- |
| `driver` *(default)* | Forces **G-SYNC off in the NVIDIA driver profile of Apple Music only**, then starts the normal app. | The native app with all its features. G-SYNC stays on for games. | NVIDIA only. One administrator prompt the first time. |
| `web` | Opens [music.apple.com](https://music.apple.com/) in its own Edge (or Chrome) window with `--disable-gpu-compositing`, the switch Cloudy uses. | Works with any graphics card, never touches the driver. | It is the web player, not the app: expect fewer features and audio options. You sign in once. |

### Why the driver profile

The driver can treat an ordinary app as if it were a game and drive the display's refresh rate from it. When the app redraws irregularly, the refresh rate jumps and some displays, OLED ones above all, visibly change brightness. Other programs had the same problem and solved it in the same place:

- **Windows Terminal**: NVIDIA announced a driver profile that force-disables G-SYNC for it ([microsoft/terminal#649](https://github.com/microsoft/terminal/issues/649)).
- **Special K's launcher (SKIF)** registers itself in the driver with G-SYNC forced off ([NVIDIA developer forum](https://forums.developer.nvidia.com/t/gfe-and-g-sync-is-activated-by-a-regular-application/266188)).

### Why it may work where a manual setting did not

Apple Music comes from the Microsoft Store. For Store apps, [Special K](https://github.com/SpecialKO/SpecialK/blob/main/src/render/nvapi.cpp) adds the **package name** to the driver profile besides the `.exe`. A profile made by hand usually has only the `.exe`, or a folder path that contains the version and stops matching at the next update. Waffle-Musik registers both `AppleMusic.exe` and `AppleInc.AppleMusicWin_nzyj5cx40ttqa`, neither of which contains a version. `--status` shows what the driver has for each of them.

## Quick start

1. Put `Waffle-Musik.exe` in a folder of its own and run it.
2. Accept the administrator prompt. It appears only when there is something to write to the driver: the first time, and again if a driver reinstall wipes the profile.
3. If Apple Music was already open, let Waffle-Musik restart it: the driver reads the profile when an app starts.
4. *(Optional)* Run `Crea-Shortcut-Desktop.bat` for a Desktop shortcut.

The profile stays in the driver, so Apple Music started from the Start menu gets it too.

**Still flickering?** Create `Waffle-Musik.ini` next to the exe with this line and run it again:

```ini
mode=web
```

If the web window flickers as well, try the other Cloudy switch: `Waffle-Musik.exe --mode=web --disable-direct-composition` (close the window first).

## Options

| Command | Description |
| :--- | :--- |
| `Waffle-Musik.exe` | Applies the selected mode and opens Apple Music. |
| `--mode=driver\|web` | Mode for this launch. Overrides `Waffle-Musik.ini`. |
| `--status` | Shows the Apple Music version, the driver version and what the driver has for Apple Music. Changes nothing. |
| `--undo` | Deletes the Waffle-Musik profile and puts back any value it changed in your own profiles. |
| `--quiet` | Writes messages to standard output instead of showing dialogs. |

In `web` mode any other argument is passed to the browser.

## What it changes on the PC

- **NVIDIA driver settings**: the profile `Waffle-Musik (Apple Music)`, with two settings (`VRR_APP_OVERRIDE` and `VRR_APP_OVERRIDE_REQUEST_STATE`, both *force off*). If Apple Music is already in a profile of yours, that profile is used (so other programs in the same profile are affected too) and its previous values are saved first. Global settings are never changed.
- **Registry**: `HKLM\SOFTWARE\Waffle-Musik`, only when there are previous values to save. `--undo` removes it.
- **Disk**: `%LOCALAPPDATA%\Waffle-Musik\web`, the browser data of `web` mode. Delete the folder to remove it.

Apple Music's own files are not touched.

## Results

| GPU | Driver | Display | Windows | Apple Music | Mode | Result |
| :--- | :--- | :--- | :--- | :--- | :--- | :---: |
| — | — | — | — | — | — | *not tested yet* |

## Building

On Linux or WSL: `sudo apt install gcc-mingw-w64-x86-64`, then `./scripts/build.sh`. Every push is also built by GitHub Actions: the `Waffle-Musik` artifact of a run contains the exe and its SHA-256. Pushing a `v*` tag publishes a release.

## Tests

`tests/run.sh <NVIDIA/nvapi checkout>` runs the real `Waffle-Musik.exe` under Wine with a fake `nvapi64.dll` and fake `AppleMusic.exe` / `msedge.exe`. The fake driver is compiled against [NVIDIA's official headers](https://github.com/NVIDIA/nvapi), so wrong ids, layouts or versions fail. The tests cover profiles that already exist, entries left by old versions, refused writes, restoring, and both modes. They cannot cover the real driver, the administrator prompt, launching a Store app, or the flicker itself.

---

Not affiliated with Apple, NVIDIA or Microsoft. Apple Music is a trademark of Apple Inc.
