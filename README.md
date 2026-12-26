# Far Cry 5 VR: TrueGamerzOnly Edition

> **This does not work on its own. You need the original mod, [Far Cry 5 VR 1.1.4 nightly](https://github.com/Homflattovr/FarcryVVR_Release/releases/tag/v1.1.4-nightly), installed first.**
> Stay on 1.1.4: this version has not been tested with any newer original, and updating the original removes this version.

An unofficial modified version of [Far Cry 5 VR by Homflattovr](https://github.com/Homflattovr/FarcryVVR_Release). All credit for the original mod goes to them. You can [support them on Ko-fi](https://ko-fi.com/homard47885).

This version adds more things to do with your hands: climbing ladders and ropes, vaulting, throwing the grappling hook, flying the wingsuit and parachute with your arms, passing your gun from hand to hand, and more. See the [full change list](CHANGELIST.md).

## You need
The original mod, [version 1.1.4 nightly](https://github.com/Homflattovr/FarcryVVR_Release/releases/tag/v1.1.4-nightly), installed and working first. This version only replaces one of its files, `dxgi.dll`, and does nothing without the original.

## Install
1. Download the zip from this page's **Releases** section. Don't use the green Code button, that only gives you the source.
2. Close the game.
3. In the game's `bin` folder, copy `dxgi.dll` and `fc5vr_settings.txt` somewhere safe.
4. Extract the zip's `bin` folder into the game folder and replace `dxgi.dll`.

To uninstall, close the game and put your two copies back. Installing or updating the original mod also replaces this version.

## Settings
Everything new is on by default. Press **F11** in the game to change it.

## Reporting bugs
Please open an issue here, not with the original author. Include:
- What you were doing, and what happened
- Your headset, and how it connects to your PC
- The file `fc5vr_log.txt` from the game's `bin` folder, copied before you start the game again

Tested on a Quest 3S with Virtual Desktop. Other setups may behave differently.

## Source and licence
The mod's code is under the [MIT licence](LICENSE). `source/changes.patch` has every code change against the original 1.1.4 nightly source, and `source/changed-files` has the full files. [ACKNOWLEDGMENTS.txt](ACKNOWLEDGMENTS.txt) lists everyone the original mod builds on, and the `licences` folder has the licences of the libraries built in.

This software contains source code provided by NVIDIA Corporation. The DLSS runtime (`nvngx_dlss.dll`) is not included.

Far Cry 5 is a trademark of Ubisoft. Not made or endorsed by Ubisoft, NVIDIA or Homflattovr.
