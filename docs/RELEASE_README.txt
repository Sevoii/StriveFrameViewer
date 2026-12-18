SITUATION LIBRARY for Guilty Gear -Strive-
==========================================

Tag a moment in a replay, then drill it in training mode. Both characters replay their inputs up to the point you
take over, and the opponent keeps playing a script you can edit, random mixups included. A companion app in your
browser lists, edits and organises your situations.

Built on Sevoii's StriveFrameViewer (frame bar, hitboxes, replay rewind) and includes WistfulHopes' replay takeover.
The move data included with the companion app comes from the Dustloop Wiki (https://www.dustloop.com/w/GGST).
Steam version, offline modes only. Tested on the December 2026 patch.


INSTALL
-------
1. Close the game.
2. Open the game's Win64 folder. In Steam: right-click Guilty Gear -Strive- > Manage > Browse local files, then open
   RED\Binaries\Win64.
3. Unzip everything into that folder. dwmapi.dll must end up next to GGST-Win64-Shipping.exe.

Upgrading from an earlier version, or from StriveFrameViewer: replace only UE4SS.dll,
Mods\StriveFrameViewer\dlls\main.dll and the StriveFrameViewer_companion folder. Keep your own mods.txt and
UE4SS-settings.ini if you've changed them. Your library is never touched.

To check it worked, start the game and open Win64\UE4SS.log. You should see
"Strive Frame Viewer Started (Situation Library <version>)" and "[actionset] ready".


BEFORE PLAYING ONLINE
---------------------
The mod switches itself off online, but using mods online can break Arc System Works' terms. Before ranked or any
online play, rename or remove dwmapi.dll in Win64 and restart the game. Put it back to use the mod again.


TRAINING SETTINGS (set once)
----------------------------
HP regeneration: Normal. Tension gauge regeneration: Normal. Burst gauge: Normal. Counter hit: Normal. RISC level: 0.
Each rep restores HP, tension, burst and RISC from the situation, and the automatic refills would overwrite them.


TAG A SITUATION (replay or training)
------------------------------------
Y      Switch which side is you (default P1)
T      Start the tag; press again to end it (ends by itself after 6 seconds)
I      While tagging: the frame where you take over (default: the start)

If someone is partway through a move at the start, the start moves back to the nearest clean frame by itself.


DRILL IT (training, same two characters, either side)
-----------------------------------------------------
L                     Library panel. Up/Down choose, Enter loads, Left/Right switch decks, L closes
F9                    Reset the rep (also picks up script edits)
H                     Close the situation
V                     Reveal on or off: after each rep, which mixup option came up

The status line shows WATCH while both sides replay, then GO when it's yours. DRIFT means playback stopped matching
the recording for a reason other than your inputs.


OTHER KEYS
----------
F1 frame bar, F2 hitboxes, F3 pause, F4 step a frame, F5 frame viewer menu
Replays: Q/W rewind 3s/1s, E/R forward 1s/3s
Replay takeover: F6 save this frame, F7/F8 control P1/P2, F9 load the save


THE COMPANION APP
-----------------
Needs Python 3.9 or newer: https://www.python.org/downloads/ (tick "Add python.exe to PATH" when installing).

Double-click StriveFrameViewer_companion\start_companion.bat. It opens http://127.0.0.1:8765 in your browser and only
listens on this computer. Use it to rename, tag and delete situations, edit the opponent's script (as text or on a
timeline), set what happens when the script ends, build decks for the L panel, and export or import situations as zip
files. The game can stay open: press F9 in game after editing a script.

Opponent scripts use the Eddienput format (https://github.com/nirgoren/Eddienput). Directions are relative to the
character's facing (6 = forward).


YOUR FILES
----------
Win64\StriveFrameViewer_library    Your situations, decks and rep log. Back this folder up.
Win64\UE4SS.log                    The mod's log, useful if something doesn't work.


AFTER A GAME UPDATE
-------------------
A patch can stop parts of the mod working. Features that can't find what they need switch themselves off and say so
in UE4SS.log; the rest keeps working. Check for a new release.


UNINSTALL
---------
Delete dwmapi.dll, UE4SS.dll, UE4SS-settings.ini, the Mods folder and StriveFrameViewer_companion from Win64.
Keep StriveFrameViewer_library if you want your situations later.


SOURCE AND SETUP FOR DEVELOPERS
-------------------------------
See docs/SETUP.md in the source repository.
