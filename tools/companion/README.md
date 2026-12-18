# Situation Library companion app

A local web app over the mod's library folder (`<Win64>\StriveFrameViewer_library`). Browse and search situations, edit
names, notes, tags and what each character does as the CPU after its script, edit the input scripts as Eddienput text or on a
frame timeline, build decks for the in-game L panel, and export or import situations as zip files.

## Start it

Double-click `start_companion.bat`, or run `python server.py`. It needs Python 3.9 or newer and nothing else. Your
browser opens at http://127.0.0.1:8765. It only listens on this computer.

The first time, if your game isn't in the default Steam folder, point it at the library once:

    python server.py --library "D:\SteamLibrary\steamapps\common\GUILTY GEAR STRIVE\RED\Binaries\Win64\StriveFrameViewer_library"

The path is remembered in `companion_config.json`.

## Working with the game

The app and the mod only share files, so the game can stay open:

- Script and end-behaviour changes: press F9 in training to play the edited version.
- Names and decks: the L panel shows them the next time it opens. Left/Right switch decks there.
- Deleting moves the situation to `StriveFrameViewer_library\_deleted`, so you can get it back.

## Neutral situations

A situation keeps both characters as recorded (P1 and P2) and you can practise it as either one; the in-game library
picks the side. Each character has its own script tab (`p1_<Character>.txt`, `p2_<Character>.txt`) with its own
"as the CPU, after this script" setting. The filters match a character on either side, and the list groups by matchup.
Situations in the old format show **Old format** and can't be edited until the game converts them: open the L panel in
training with that matchup.

## Grading

Under the scripts, add success conditions for the situation. **Conditions when you practise as** switches between
the two characters: each has its own conditions, and mixup names belong to the other character's script (the CPU's). the mod grades every rep against them and the notice in
game says PASS or FAIL and why. **Add from timeline selection** turns frames selected on the timeline into a
condition: the move recorded there, and the selected frames as the window (counted from your takeover). Name mixup
options to give a condition per option. Moves the app can't name in notation are listed under "Moves without
notation": pick the Dustloop move once and it's saved in `data/names/<character>.json`. Click a rep in Recent reps to see
each condition's result and the rep's events; the **As** column says who you played.

## Timeline keys

Drag across frames to select them, then:

| Key | Does |
| --- | --- |
| 1-9 | Set the direction (5 = neutral), relative to the character's facing |
| P K S H D | Toggle that button |
| Shift+D | Toggle Dash |
| R | Toggle RC |
| Delete | Clear the frames |
| Left/Right (Shift to extend) | Move the selection |
| Ctrl+Z | Undo |

Red underlines and outlined buttons show where the script differs from what was recorded. Scripts with loops or
mixups are edited as text; the timeline shows each mixup's first option.
