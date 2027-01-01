## Download

- **[open-amagami-windows-x64.zip](https://github.com/hokagocafe/open-amagami/releases/download/TAG/open-amagami-windows-x64.zip)**, for Windows 10 and 11. Nothing else to install.
- **[open-amagami-linux-x64.zip](https://github.com/hokagocafe/open-amagami/releases/download/TAG/open-amagami-linux-x64.zip)**, for 64-bit Linux (glibc 2.35 or newer, OpenGL 3.3). It carries its own SDL3; run `./amagami`.
- **[open-amagami-android.apk](https://github.com/hokagocafe/open-amagami/releases/download/TAG/open-amagami-android.apk)** (preview), for 64-bit phones with Android 8 or newer.

All are in *Assets* below. You need **your own copy** of *Amagami ebKore+* for PS Vita (`PCSG00291`), decrypted: the game's folder or a Vita3K install, Japanese or with the English fan translation v1.1. Nothing of the game is in these downloads.

## Android: if you have v0.4.2

**Do not uninstall it yet.** Its signing key was lost, so this package cannot update it and installs as a separate app. Carry your saves over once:

1. Install the new package. It appears as a second *Open Amagami*; leave the earlier one where it is.
2. In the earlier app, press **Export saves**.
3. In the new app, press **Import saves** and choose that file, then **Choose the game folder** again (about 3 GB more while both are installed).
4. Start the game in the new app and check that your saves are in the Load list.
5. Only then uninstall the earlier app. **Uninstalling it first deletes your saves.**

## What's new in v0.4.3

- **Android: hide the buttons.** If you play with a gamepad or a keyboard, Settings > *Buttons on the screen* takes them all away. Touching the screen brings the gear back for a moment, so the settings are always within reach.
- **Android: one d-pad**, on the screen from the start, in place of Start and R1. Slide your finger on it to change direction. Start and R1 can be put back in Settings.
- **Chance works as on the Vita.** Random numbers now come from the original game's own generator; before, some choices between two things simply took turns.

New in v0.4.2: the Android preview. It has been tried on a single phone so far, so please [tell us](https://github.com/hokagocafe/open-amagami/issues) how it does on yours. Steps are in the [README](https://github.com/hokagocafe/open-amagami#android).

Since v0.4.1, Linux keeps everything in `portable-data` beside the program. If you ran v0.4.0, the first start copies your data over.

## New in v0.4

- **Linux.** The program now runs natively on Linux too.
- One program on both systems, drawn with OpenGL through SDL3. The older Windows launcher and the Direct3D drawing are gone; the SDL launcher does everything they did, including rebinding keys and pad buttons in the **Controls** tab.
- Debug information (**F3**) is drawn over the picture instead of in the window title.
- **Text window** (launcher, General tab): a second window with the text on screen as plain text, to copy or look up a word (**Ctrl+L** opens jisho.org). Options > *Show history* adds the lines read so far, each with its voice to play again, and a search box.
- **Fast forward** with a speed (as fast as possible, 2x, 4x, 8x) and a toggle mode for **Tab**, in the Controls tab.
- The mouse cursor hides after a few seconds without moving, in menus too (Controls tab, *Hide idle cursor*).
- Fixed: a crash that could happen at any moment while playing with the mouse, and on changing the interface size.
- Fixed: with the English translation, the dialogue no longer advances by itself (already in v0.3.1).
- Since v0.3 also: the mouse reaches more screens (the gallery's pattern switch, Clear info, Favor check), and pieces of the interface no longer jump at a reduced interface size.

The Windows program has been checked under Wine, not yet on a real Windows PC: if something is wrong there, please [open an issue](https://github.com/hokagocafe/open-amagami/issues) and attach `crash.txt` if there is one.

## How to play

1. Unpack the zip anywhere (on Windows: right-click, *Extract All...*).
2. Run `amagami.exe` (`./amagami` on Linux). If the launcher found your copy, press the big button; otherwise press **Choose game folder...** (or drop the folder on the launcher) and pick the folder of your copy. Let it copy the game; required checks must pass. An unlisted version may show a warning.
3. Press **Start game**.

Windows may warn that the program is not recognised: press **More info**, then **Run anyway**.

Updating: unpack the new zip over the old one (keep the `portable-data` folder); saves and settings are kept. The launcher tells you when a new version is out. More help in the [README](https://github.com/hokagocafe/open-amagami#readme).

The zips' SHA-256 are in `SHA256SUMS.txt`, built by this repository's workflow from the tagged source. The Android package is built and signed by us from the same source; its SHA-256 is in `open-amagami-android.apk.sha256`.

---
