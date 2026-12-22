# Text window

A second window that shows, as plain selectable text, whatever the game draws with its own font, with a history of the lines, so a word can be copied or looked up. For a player who reads the game in Japanese. In every build since D-061 (2026-11-30), on Linux and Windows; off until the launcher turns it on.

Status: extraction and tracker checked headless; the window checked on a virtual X screen (2026-11-30: it opens beside the game, fills its history with the prologue's lines, and the game's window keeps drawing); not yet used by hand.

## How it works

Confirmed by running it:

- Every character the scripts draw is an object made by `Graphics::new_char` and named `char XXXX` (the Shift-JIS code). `CharObject::fill_all` copies that code into `DrawItem::char_code` (-1 for anything else), so a `Scene` carries it.
- `extract_text(scene)` (`textwin/text_extract.cpp`) takes the character items with alpha >= 0.9 (a page fading in or out is not counted), converts each code with code page 932 (Windows' own table there, glibc's `CP932` through iconv on Linux: the same mapping), and builds the text per layer (layers top to bottom, blank line between them): lines by `y` (tolerance 8 script units), characters by `x`, a space where the gap is over 1.5 cells. Items at scale below 0.75 are ruby.
- Speaker names are padded with ideographic spaces to three cells in the game (`　橘　「...`, `七　咲「...`); the padding is removed when an opening bracket comes within the first six characters, so the text reads `七咲「...」`. Full-width letters and digits are kept as they are; `to_halfwidth` gives the half-width form and is what "Look up" sends to the dictionary.
- Ruby (`TextWindow.rubi`) is spread evenly over the width of the word below it, starting at its left edge, at `curY - fontH * 3 / 4`, scale 0.5. So each ruby character is given to the word under it (a run of kanji side by side, or one other character; adjacent kana/katakana units that all have ruby are joined) and printed in brackets after it: `漢字(かんじ)`. Ruby over no word goes on its own line after `ルビ: `. **Limit:** two kanji words side by side with ruby on both are one run, so their rubies are joined in one bracket.
- `TextTracker` follows the text per frame. The live pane gets every change. The history gets lines, not pages: every line of a page but the last after 20 frames without change, the last after 120 frames (and only if it is longer than two characters), everything when the page is replaced or the text goes away. A line among the last 8 kept is not kept again, so scrolling or fading narration does not repeat. Typing only lengthens the text, so a text that is not an extension of the previous one means the previous one was finished. **Known noise:** if the game pauses in the middle of a line for over 120 frames, the half line is kept and then the whole line again; a scrolling narration can keep lines in a different order than read.
- **Voices (2026-12-01).** The window keeps the voice line that went with each piece of the history: `AudioEngine::last_voice` counts the lines started on a speaker's channel; when one starts, `TextTracker::mark` ties it to the first line that showed in the last 60 frames (a voice starts a few frames after its text begins), else to the next line to show within 60 frames (a line with no text, such as a sigh between scenes, gets none). A mark covers its line and the following ones up to the line that closes the speech (」 or ）), so the protagonist's answer in the same box (he has no voice) is a separate entry without one. Pieces of one page with the same voice make one entry. Checked on a virtual screen 2026-12-01 through the prologue into the first morning: Miya's and Umehara's lines each carry their own voice (consecutive numbers), the protagonist's lines none (confirmed for that stretch). Pressing confirm every 45 frames, faster than anyone reads, can give a voice to the end of the line before (seen once); at a reading pace the line before is older than 60 frames. `AMG_TEXTWIN_LOG=1` prints each entry with its voice and each voice start, for checking.
- Headless: `AMG_TEXT_DUMP=1 amagami_vm ...` prints `TEXT tick N: ...` when lines go to the history (line breaks shown as ` / `). Confirmed on Linux 2026-11-30 with the `prologue_dialogue` replay's presses (the name entry, the prologue's lines). The harness's `--scene` runs draw the text at alpha 0.25 or less (no player), so they give no lines.

## The window

`textwin/text_window.cpp`: an SDL window with its own ImGui context and SDL's software renderer, made and drawn on the main thread (the one that polls events) by `textwin::pump()` each turn of the game loop; `textwin::event()` takes the events of its window first. The game thread only pushes strings into a mutex-protected queue (`feed`), drained in `pump`. It is drawn when something changes and at most every 100 ms otherwise.

- Two read-only areas (live above, history below, Noto Sans CJK or Yu Gothic at 20 px), selectable with the mouse; Ctrl+C copies, Ctrl+A selects all. Japanese has no spaces, so the panes break lines at any character; those breaks are `\r\n` (ImGui draws no `\r`) and are taken out again when copying. The history is a list, one read-only pane per entry with a `>` button that plays the entry's voice again (on the second voice channel, as the game's own backlog does with `play2`: the mouths do not move and a line on the first channel goes on), and a search box (Ctrl+F; any text, case-insensitive for Latin letters). It follows the newest line unless the reader scrolled up or is searching.
- **History pane off by default (2026-12-21).** The owner found the growing history unneeded: by default the window shows only the live text, filling the window. Options > Show history (`textwin_history=on` in `config.ini`) brings the history pane back; the history is collected either way. Not yet seen drawn: the window's software renderer does not start under xvfb (pending, by hand).
- Menu: Options (Always on top, Show history, Copy current text, Clear history) and "Look up (Ctrl+L)": the selection, else the live text, in half-width, opened at `https://jisho.org/search/` with the default browser.
- In the game window: F7 shows or hides it, F6 copies the live text. Closing it hides it; the game goes on.
- **Two traps found on X11**, both handled: SDL backs a software renderer's window surface with an OpenGL context of its own unless `SDL_HINT_FRAMEBUFFER_ACCELERATION` is 0, and that left the game's context unbound (the game's window froze, this one showed a stretched corner); and `pump` puts the game's context back if anything changed it. On Wayland the window's position is not known, so only its size is remembered there.
- Settings it writes: `textwin_x`, `textwin_y`, `textwin_w`, `textwin_h`, `textwin_top` (`off` when Always on top is unchecked). A saved place on no screen any more is dropped.
- Test aid: `AMG_TEXTWIN_SHOT=FILE.bmp` saves each frame of the window as drawn.

## Turn it on

- The launcher's General tab, **Text window**: On (`textwin=on` in `config.ini`; `amagami settings set textwin on` from a terminal). The row is launcher-only (`ProjectSpec::launcher_only_keys`): it is left out when F8 opens the launcher's window over the running game (`in_game`), because the window is made at the game's start. `AMG_TEXT_WINDOW=1` turns it on for one run.
- Off, nothing is made: no window, no tracker; the only cost is the `char_code` field in each draw item.
- A playing folder (`tools/build.sh linux --copy DIR`) gets `amagami`, `libSDL3.so.0` and the folders; it keeps its data in its own `portable-data` (since v0.4.1 on Linux too). A remembered game folder that is not on this system (a `C:\` path read on Linux) falls back to the program's own copy in `portable-data/game`, so one folder serves the Windows and the Linux program.

## What to try by hand

1. Turn it on in the launcher and start: the window appears beside the game without taking its focus.
2. Advance a dialogue: the live pane shows the line being typed; the history gets lines about 20 frames after they stop changing. Select with the mouse, Ctrl+C, paste elsewhere; Ctrl+L with and without a selection.
3. Scroll the history up, then advance: it must stay where you are.
4. Press `>` on a voiced line in the history: the voice plays again, the game's own voice is not cut and no mouth moves. Search a name (梅原) or a word: only those entries stay.
4. F6 and F7 in the game window; the close button hides it.
5. Move and resize it, quit, start again: same size (and place, on X11 and Windows).
6. Press F8: the options have no Text window row.
7. Menus, choices and the map labels: is the text readable? Ruby: do the brackets land on the right word (only a synthetic layout has been checked)?
