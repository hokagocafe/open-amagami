<p align="center">
  <img src="mascot.svg" alt="The project's mascot, a girl in a teacup holding a welcome sign" width="200">
</p>

<h1 align="center">open-amagami</h1>

<p align="center">
  Play <i>Amagami</i> (PS Vita) on your Windows or Linux PC, or your Android phone, from your own copy of the game.<br>
  A free, non-profit fan project · <a href="https://hokagocafe.com">hokagocafe.com</a>
</p>

<p align="center">
  <a href="https://github.com/hokagocafe/open-amagami/releases/latest/download/open-amagami-windows-x64.zip"><b>⬇ Download for Windows</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/hokagocafe/open-amagami/releases/latest/download/open-amagami-linux-x64.zip"><b>⬇ Download for Linux</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/hokagocafe/open-amagami/releases/latest/download/open-amagami-android.apk"><b>⬇ Android (preview)</b></a>
  &nbsp;·&nbsp;
  <a href="https://github.com/hokagocafe/open-amagami/releases">All versions</a>
  &nbsp;·&nbsp;
  <a href="#how-to-play">How to play</a>
  &nbsp;·&nbsp;
  <a href="#questions">Questions</a>
</p>

<p align="center">
  <img src="https://hokagocafe.com/media/open-amagami/en_title.webp" alt="The title screen, running in open-amagami" width="32%">
  <img src="https://hokagocafe.com/media/open-amagami/en_dialogue.webp" alt="A conversation, running in open-amagami" width="32%">
  <img src="https://hokagocafe.com/media/open-amagami/en_map.webp" alt="The map, running in open-amagami" width="32%">
</p>
<p align="center"><sub>Screenshots of the program running with the English fan translation. More on <a href="https://hokagocafe.com">hokagocafe.com</a>.</sub></p>

---

**open-amagami** runs the PS Vita version of *Amagami ebKore+* natively on Windows, Linux and (as a preview) Android: no emulator, sharp at any window size, with a
gamepad, the keyboard or the mouse. It is a new program that reads the game's own files from **your copy** of the game.

> **Nothing of the game is included here or in the download** (no pictures, sound, script or text). You need your own copy of the
> PS Vita game. This is an unofficial fan project, not affiliated with or endorsed by the game's makers or publishers; *Amagami* and
> everything in it belong to their owners.

## What you need

- A PC with **Windows 10 or 11**, or **Linux** (64-bit, glibc 2.35 or newer: Ubuntu 22.04, Fedora 36, Debian 12, Arch and later)
  with OpenGL 3.3. Or a 64-bit **Android** 8 phone or newer: see [Android](#android).
- **Your own copy of *Amagami ebKore+* for PS Vita** (`PCSG00291`), decrypted: the game's folder as a decrypted dump has it
  (`AMAGAMI.IMG`, `SCENARIO.CPK`, `graph`, `sound` and the executable), or a Vita3K install. The Japanese original and the English
  fan translation v1.1 both work, including the executable supplied with that translation. The program checks the copy and tells
  you what is wrong; it cannot decrypt one for you.

Nothing has to be installed: no runtimes, no emulator.

## How to play

**1. Download and unpack.** Get the zip with the [download link](https://github.com/hokagocafe/open-amagami/releases/latest/download/open-amagami-windows-x64.zip)
above, then right-click it, choose *Extract All...* and pick any folder (your Desktop is fine).

**2. Start `amagami.exe` and choose your game.** The launcher opens and looks for your copy by itself (a Vita3K install, your Desktop,
your Downloads and the folders of the last run). If it finds one, press the big button to use it. Otherwise press **Choose game
folder...** and pick your copy's folder (or the folder above it: the program looks a few levels down), or simply drop the folder on
the launcher. Answer **Yes** to copy it into the program's own folder. Each check turns green when it is fine; the version check may
only warn about a build it does not know. When something is missing, the launcher says in plain words what and what to do (in
English, Spanish or Japanese, following Windows):

<p align="center"><img src="media/launcher.png" alt="The launcher: every check of the game folder is green" width="520"></p>

**3. Press Start game.** That is all. Once the game is loaded, the program leaves a shortcut called *Amagami* next to `amagami.exe`
with the game's own icon (the icon inside the `.exe` cannot change, so this is the file that carries the game's picture); it is made
again at each start, so it follows the folder if you move it. For a shortcut on the desktop press **Game files → Create desktop
shortcut** (or run `amagami.exe shortcut`). Nothing else is put on the desktop or in the Start menu.

> Windows may say *"Windows protected your PC"* the first time, because the program is new and not signed. Press **More info**, then
> **Run anyway**.

## Android

An early preview, tried on a single phone (Android 16) so far. Please [tell us](https://github.com/hokagocafe/open-amagami/issues) how it
does on yours, with the model and the Android version.

1. Download [open-amagami-android.apk](https://github.com/hokagocafe/open-amagami/releases/latest/download/open-amagami-android.apk) on the phone and open it. Android asks you to allow installs from
   your browser, and may warn that it does not know the developer: the app is not on Google Play.
2. Put your copy's folder on the phone, for example inside *Download*. If you want English, use a copy that already has the translation.
3. In the app press **Choose the game folder**. It makes its own copy (about 3 GB); you can delete yours afterwards.
4. Press **Start game**. The app can also put a shortcut with the game's icon on the home screen.

A tap chooses and advances the text; two fingers, or Android's Back, go back. There is a d-pad at the side too: slide your finger on it to change direction. The gear beside the picture opens the settings, where you
choose which buttons stand at the sides, their size and their opacity. If you play with a gamepad or a keyboard you can hide them all there
(**Buttons on the screen**); touching the screen then shows the gear for a moment.

**Uninstalling the app deletes your saves**: use **Export saves** first. To update, install the new `.apk` over the old one.

### Coming from v0.4.2

The app's signing key was lost, so a newer package cannot update v0.4.2: it is a separate app, installed beside it. Nothing is deleted,
but the saves have to be carried over once. The new app shows these steps while the earlier one is installed.

1. Install the new package. It appears as a second *Open Amagami*; leave the earlier one where it is.
2. In the earlier app, press **Export saves**.
3. In the new app, press **Import saves** and choose that file, then **Choose the game folder** again (about 3 GB more while both are installed).
4. Start the game in the new app and check that your saves are in the Load list.
5. Only then uninstall the earlier app. **Uninstalling it first deletes your saves.**

## Playing in English

If your copy already has the English fan translation (*Amagami EbKore+ English v1.1*), including its own executable, the launcher
says so and the game is in English. If your copy is the original Japanese one and you have the translation's files, open the **Game files** tab, press
**Add English patch...** and pick the translation's folder; the program copies what it needs and switches to English. You can switch
back in **Game files → Language** at any time.

## Controls

A gamepad (PlayStation, Xbox and most others) works as soon as it is plugged in, and the button pictures in the game follow the pad
you use. The mouse works like the game's own cursor: hover an entry and it lights at once, click chooses, right click goes back, the wheel moves
entry by entry. It works on the title, in every menu (including the main-menu Port options entry), in the Settings screen (rows, sliders, tabs), in the name entry, on the day map
and in the gallery, and the game's own arrow is the pointer. On the keyboard:

| Game button | Key | | Game button | Key |
|---|---|---|---|---|
| Confirm (circle) | Z | | Directions | Arrow keys |
| Cancel (cross) | X | | Start | Enter |
| Square / Triangle | A / S | | Select | Backspace |
| L / R | Q / W | | L2 / R2 | E / R |

Every key, and every pad button, can be changed in the launcher's **Controls** tab (**Controls...**). A pad the program does not recognise can be added with a
`gamecontrollerdb.txt` (SDL's mapping format, one line per pad) placed next to `amagami.exe`. **F8** opens the settings (picture options, keyboard and pad buttons, pad mapping) over the game, which waits. **F11** (or Alt+Enter) switches full screen, **Esc** quits.

## The program's options

The picture options are in the game's own menu too: the last entry of the main menu, **Port options**, opens them as pages
(left and right turn the pages; they are also in the **Misc** tab of Settings as **Port options 1 / 5**). There are fifteen options in all, among them window mode, the screen filter
(smooth, sharp, pixels, bicubic, Lanczos, sharpen), brightness, gamma, vertical sync and a frame counter. Each change applies at once
and is remembered.

<p align="center">
  <img src="media/settings.png" alt="The Settings window" width="45%">
  <img src="media/controls.png" alt="The keyboard controls window" width="52%">
</p>

## Questions

**Where are my saves?** In the `portable-data` folder next to `amagami.exe` (**Game files → Open saves folder** opens it). The
program writes nothing else outside its own folder (the only exception is the desktop shortcut, and only when you ask for it), so it
needs a folder you can write to: not `Program Files`. Updating the program keeps them.
If you used an earlier version, the first start copies your saves, settings and game copy from the old folders
(`%APPDATA%\open-amagami`, `%LOCALAPPDATA%\open-amagami`) into `portable-data` and then asks whether to delete the old ones
(the default answer is No).

**How do I update?** When a new version is out, the launcher shows a **Get the new version** button (the version you have is written
beside the title; **General → Check for updates** turns the check off). Press it and answer Yes: the program downloads the new
version, checks it against its published SHA-256, replaces itself and restarts, or, if anything goes wrong, leaves everything as it
was and opens the download page. You can also unpack the new zip over the old folder, or into a new one. Either way your saves,
settings and copied game stay where they are, and the shortcut next to the program is made again by the new one. A shortcut you put on the desktop points at the old folder: make it again from the launcher.

**The game says a save is unreadable.** If a save file is damaged, or comes from another version of the program, it is moved
aside into a folder called `unreadable-...` inside the saves folder (nothing is deleted) and the next start is clean.

**The program stopped or would not start.** A window says what happened and where the report (`crash.txt`) is saved. After a
failure at start-up, the launcher opens the next time so you can check the game folder. Send the report with what you were doing.
Folders with accents or Japanese letters in their names work.

**Can I delete my original copy after it is copied?** Yes. The program keeps its own copy in `portable-data`;
**Game files → Delete copy of the game...** removes it again.

**Can I keep everything in one folder (a USB stick)?** That is how it works now: saves, settings and the game copy are all in
`portable-data` beside `amagami.exe`, so moving or copying the folder moves everything.

**Can I use it from a terminal, without the launcher window?** Yes; the launcher is only one way in. Run `amagami.exe help` for the
list. The commands are `status`, `check [FOLDER]`, `settings list|get|set`, `find`, `use FOLDER [--import|--in-place]`,
`add-variant [FOLDER]` (the English patch), `delete-copy [--yes]`, `shortcut`, `update check|install [--yes]` and `start`. They exit with 0 when done,
1 when the answer is no or the step failed, 2 when the command was used wrongly. Whatever the window would ask, the terminal asks, or
takes `--yes`, `--no`, `--import` or `--in-place` for it.

**Can I have the launcher dark?** It follows the system's light or dark setting; **General → Window colours** forces light or dark.

**How do I play on Linux?** Unpack `open-amagami-linux-x64.zip` and run `./amagami` in its folder (it carries its own SDL3). The
steps are the same as on Windows, with `amagami` for `amagami.exe`. Saves, settings and the game copy stay in `portable-data` beside the
program, as on Windows; v0.4.0 kept them in `~/.local/share/open-amagami`, and the first start of a later version copies them
over and asks whether to delete the old folder. The shortcut it makes is an `Amagami.desktop` file. The update check and the download use the
system's `curl`. The text window (an option in the launcher) needs a Japanese font: Noto Sans CJK, which most distributions
package (`noto-fonts-cjk`, `fonts-noto-cjk` or `google-noto-sans-cjk-fonts`); `AMG_TEXTWIN_FONT=FILE` names another one.

**The launcher window does not open or looks wrong.** It draws with SDL3. The game needs OpenGL 3.3; on an old or virtual machine
without it, the program says so and stops. Please open an issue with the message.

**A check is red.** Read the line under it: it says what is missing or unreadable. The most common case is a copy that is still
encrypted; the program can only use a decrypted one. If the sound line warns, part of the copy's sound files are missing and the
game will play with that part silent. If it says the executable is the English patch's, put the original game's `eboot.bin` in its
place (the translated data files can stay): the patch's own executable has its tables moved and the program cannot use it.

**Something looks or sounds wrong.** Please [open an issue](https://github.com/hokagocafe/open-amagami/issues) with what you did and
what you saw (a screenshot of the program helps). Never attach files of the game.

## Status

Early: these are the **v0.x** releases. The game's own scripts run unchanged, every scene of the story is run by automatic tests, the
drawing is compared with the console version scene by scene (and corrected where reading the console's code showed a difference), and
sound, saves, gamepads, the mouse and the English translation work. The program is 64-bit and has a portable mode (see above). Expect
rough edges, and tell us about them.

## For developers

The engine is C++17, with SDL3 for the window, sound and gamepads and OpenGL 3.3 for drawing; Linux is the main platform and the
Windows program is cross-built from it with MinGW-w64. On Linux, with SDL3, CMake and Ninja installed:

```sh
cmake -S port -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build                  # build/amagami
cmake -S port -B build-win -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE="$PWD/port/cmake/mingw-x64.cmake" && cmake --build build-win             # build-win/amagami.exe
```

The Linux program finds `skins/`, `script/`, `art/` and `data/` in `port/`. For Windows, CMake downloads SDL3 (checked against a
fixed SHA-256) the first time and copies those folders and `SDL3.dll` beside `amagami.exe`; Visual Studio's tools also build it. Every release zip is built by the workflow in `.github/workflows` from the tagged source, and its
SHA-256 is published with it. The Android package is built and signed by us from the same source.

| Folder | What |
|---|---|
| `port/src` | the engine, the window, the launcher |
| `port/script` | our own classes that hook into the game's Settings screen (source and compiled) |
| `port/android` | the Android app's own screens; `sh tools/android.sh` builds it |
| `port/skins` | our button pictures |
| `port/art`, `port/data` | the splash picture and the program's icon; the table of known versions of the game's files |
| `tools/hokago` | the part of the shared tools needed to compile `port/script` |
| `docs` | notes on how the engine and its formats work |

Bug reports and ideas are welcome as issues; see [CONTRIBUTING.md](CONTRIBUTING.md).

## Licence

The code and our own art are under the [MIT licence](LICENSE). The libraries in `port/src/third_party` keep their own licences,
listed in [NOTICE.md](NOTICE.md).
