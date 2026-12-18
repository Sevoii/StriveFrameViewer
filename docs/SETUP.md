# Situation Library: setup guide

This fork of [Sevoii's StriveFrameViewer](https://github.com/Sevoii/StriveFrameViewer) adds a situation library to
Guilty Gear Strive's training mode. You tag a moment in a replay or in training, and it's saved as a situation you can
drill in training without the replay: the start is rebuilt, both characters' inputs play up to the moment you take
over, and the opponent keeps playing their script after that. The opponent's script is an
[Eddienput](https://github.com/nirgoren/Eddienput) file you can edit, including random mixups, and a companion web app
browses and edits the library.

It also keeps everything the base mod does: frame bar, hitboxes, pause and frame step, replay rewind (Q/W/E/R) and
replay takeover (F6-F9).

Windows and the Steam version only. Offline only: see [Online play](#online-play).

## Contents

1. [What gets installed](#what-gets-installed)
2. [Build from source](#build-from-source)
3. [Install into the game](#install-into-the-game)
4. [Check that it loaded](#check-that-it-loaded)
5. [Training settings](#training-settings)
6. [Using it](#using-it)
7. [The companion app](#the-companion-app)
8. [Where things are saved](#where-things-are-saved)
9. [Online play](#online-play)
10. [After a game update](#after-a-game-update)
11. [Version control](#version-control)
12. [Making a release](#making-a-release)

## What gets installed

Everything goes into the game's `Win64` folder, by default
`C:\Program Files (x86)\Steam\steamapps\common\GUILTY GEAR STRIVE\RED\Binaries\Win64`.

| File | From | What it is |
| --- | --- | --- |
| `dwmapi.dll` | build output | UE4SS's loader: the game loads it, it loads UE4SS |
| `UE4SS.dll` | build output | [UE4SS](https://github.com/UE4SS-RE/RE-UE4SS), the modding framework the mod runs in |
| `UE4SS-settings.ini` | `prereqs/` in this repo | UE4SS settings |
| `Mods\mods.txt` | `prereqs/` in this repo | Which UE4SS mods are on (`StriveFrameViewer : 1`) |
| `Mods\StriveFrameViewer\dlls\main.dll` | build output (`StriveFrameData.dll`, renamed) | This mod |

If Sevoii's StriveFrameViewer (or WistfulHopes' Replay Takeover build) is already installed, you already have the first
four. Updating to this fork only replaces `UE4SS.dll` and `main.dll`. Keep the existing `dwmapi.dll`.

There's no prebuilt download for this fork yet, so it's built from source.

## Build from source

Tested 13 Dec 2026 on the Steam build of the Dec 2026 "ragna" patch (`GGST-Win64-Shipping.exe`, 83,527,752 bytes).

### What you need

- **Git**, with **Git Bash** (comes with Git for Windows).
- **Visual Studio 2026** with the *Desktop development with C++* workload. Its CMake and Ninja are used. VS 2022 should
  also work, but this was built with 2026 (v18, toolset 14.51).
- **Rust**, installed with [rustup](https://rustup.rs) (UE4SS builds a Rust part, patternsleuth).
- **Python 3.9+** for the companion app (nothing to install beyond Python itself).
- **Access to UE4SS's Unreal headers.** They're in a private repository (UEPseudo) that only Epic Games org members can
  read:
  1. Link your GitHub account to your Epic Games account (Epic account settings, Apps and Accounts).
  2. Accept the invite to the EpicGames GitHub organisation that arrives by email.
  3. Add an SSH key to GitHub: the submodule URL is `git@github.com:...`.

  Without this, cloning the submodules fails with "Repository not found".

### Get the code

```bash
git clone git@github.com:<you>/StriveFrameViewer.git StriveFrameViewer-git
cd StriveFrameViewer-git
git checkout replay-takeover
git submodule update --init --recursive
```

RE-UE4SS is pinned at commit `69732ea` (UE4SS 3.0.1; it logs itself as "v4.0.0 Experimental"), the same as upstream.

If the first submodule run fails part-way (usually the UEPseudo access above), it can leave patternsleuth broken. Clean
it up and run the update again:

```bash
git submodule deinit -f RE-UE4SS/deps/first/patternsleuth
rm -rf .git/modules/RE-UE4SS/modules/deps/first/patternsleuth
git submodule update --init --recursive
```

### Build

Open **Developer PowerShell for VS 2026** in the repo folder:

```powershell
cmake -B build -G "Visual Studio 18 2026"
cmake --build build --config Game__Shipping__Win64 --target StriveFrameData
```

Run the first line again whenever a source file is added (it regenerates the project). The build produces:

- `build\Game__Shipping__Win64\bin\UE4SS.dll`
- `build\Game__Shipping__Win64\bin\dwmapi.dll`
- `build\StriveFrameData\Game__Shipping__Win64\StriveFrameData.dll`

Upstream's `Scripts/build_project.ps1` is written for VS 2022, and the README's "Manual Build" steps
(`VS_Solution/generate_vs_solution.bat`) are out of date for this UE4SS version, so use the two commands above.

## Install into the game

Close the game (the DLLs are locked while it runs), then from Git Bash in the repo:

```bash
./tools/install.sh
```

It copies `UE4SS.dll` and `main.dll` every time, and also `dwmapi.dll`, `UE4SS-settings.ini` and `Mods/mods.txt` when
they're missing (a fresh install). If your game isn't in the default Steam folder:

```bash
GGST_WIN64="/d/SteamLibrary/steamapps/common/GUILTY GEAR STRIVE/RED/Binaries/Win64" ./tools/install.sh
```

If it says it can't write, run Git Bash as administrator (Program Files is protected).

To copy by hand instead, use the table in [What gets installed](#what-gets-installed).

## Check that it loaded

Start the game and open `Win64\UE4SS.log`. These lines mean it's working:

- `[takeover] ready (key getter at vtable +…)`
- `[actionset] ready`
- `[rewind] manager created: 32 slots…` once a replay starts

Lines saying "PS scan failed" at startup are normal: UE4SS scans while the game is still decrypting itself.

If a signature isn't found (usually after a game update), that feature turns itself off with a warning in the log,
and the rest keeps working.

## Training settings

The mod doesn't change your training settings. Set these once for match-like reps:

| Setting | Value |
| --- | --- |
| HP regeneration | Normal |
| Tension gauge regeneration | Normal |
| Burst gauge | Normal |
| Counter hit | Normal |
| RISC level | 0 |

Each rep restores HP, tension, burst and RISC from the situation. The refill settings would overwrite those mid-rep, so they're the ones that matter.

## Using it

### Keys

| Key | Where | Does |
| --- | --- | --- |
| F1 / F2 | Training, replays | Frame bar / hitboxes on or off |
| F3 / F4 | Training, replays | Pause / step one frame |
| F5 | Training, replays | Frame viewer menu (arrow keys) |
| Q W E R | Replays | Rewind 3 s / 1 s, forward 1 s / 3 s |
| F6 | Replays | Takeover: save this frame |
| F7 / F8 | Replays | Takeover: control P1 / P2 |
| F9 | Replays | Takeover: load the save |
| F10 | Training, replays | Frame recorder on or off (CSV + raw capture) |
| T | Training, replays | Tag start; press again to end the tag (ends by itself after 6 s) |
| I | While tagging | You take over here (default: at the tag start) |
| Y | Training | Switch which character you practise as (default: the one you practised as last, else P1) |
| L | Training | Library panel: Up/Down choose, Enter loads, Left/Right switch decks, L closes |
| F9 | Training | Reset the rep (re-reads edited scripts) |
| H | Training | Close the situation |
| V | Training | Reveal on or off: after each rep, which mixup option came up |
| N | Training, replays | Event feed on or off: the last few events (move, hit, blocked, whiff, dash...) on screen |

Debug keys from development, safe to ignore: K (rebuild a recorder row from `rebuild.txt`), J (set an action from
`action_test.txt`), O / P (record P1 and play it on P2), U (rollback slot dump, replays), G (training object dump).

### Tag a situation

Situations are neutral: both characters are saved as they were (P1 and P2), and you pick which one to practise as when
you drill it. The name is the matchup and where it came from, like "Elphelt vs Johnny - round 2, 0:41" (P1 first, the
round clock at the takeover) or "Sol vs Johnny - training 14:05"; rename it in the app.

1. In a replay (or training), press **T** where the situation should start. A status line counts frames.
2. Press **I** at the moment you want to take control. Skip it to take control at the start.
3. Press **T** again to end it.

If a character is partway through their own move at the start, or pressed a button just before it, the start moves
back to the nearest clean frame (up to 5 s), and the inputs in between are replayed. A tag inside the "Let's Rock"
round-start lock moves to the end of the lock. If there's no clean frame in reach, nothing is saved and the notice says
why.

### Drill it

1. In training mode, with the same two characters (either side), press **L**. The title says who you practise as;
   **Y** switches (in a mirror match, Y picks the side). It remembers your choice for next time.
2. Pick a situation and press **Enter**. Every situation for the matchup is listed, newest first, whichever side the
   characters were on when it was recorded.
3. The status line shows **WATCH n** while both sides replay, then **GO** when you have control.

The first time L opens on a library with situations from before this format, they're converted (the notice says how
many). Script edits, "then", mixup names and grading conditions carry over to the character you were practising as.

The rep resets by itself half a second after the situation's length runs out. **F9** resets it early. Each rep is
logged in `reps.jsonl`, and what happened in it (moves, hits, blocks, whiffs, movement) is written to its own events
file under `reps\`.

### Grade it

Give a situation **success conditions** in the companion app (Grading, under the scripts) and every rep is graded:
the notice after the rep says **PASS 2/2**, or **FAIL** with the first failed condition and why (for example
"blocked crouching, needed standing" or "hit 4f after the window closed"). `reps.jsonl` records the result of each
condition. Conditions are kept per character you practise as, so practising as either side can have its own. Each
condition is one event (blocked, hit, whiff, dash, jump...), by you or the opponent, optionally a move,
a guard stance, a counter hit, a frame window, or "must not happen". Windows count from when you take over unless you
pick another anchor: the rep start, a mixup in the CPU's script, a named mixup option, or an earlier condition. For a
mixup, name its options and add one condition per option with "Applies when ... comes up". The rep keeps running until
the last window closes. The format is described in `StriveFrameData/include/grading.h`.

**DRIFT** on the status line means the playback stopped matching the recording for some reason other than you playing
differently or an edit. It's logged too.

### Edit the scripts

Each situation has one Eddienput playback file per character, `p1_<Character>.txt` and `p2_<Character>.txt`. When
you practise as a character, its script plays for you until the takeover; when it's the CPU, all of it plays. Edit
them in a text editor or in the companion app, save, and press F9 in game. For example, a random mixup after a fixed
start:

```
configs\ggst.json
[4] W12
startmix
  option 2
    [2] W1 K W10
  option 1
    6 W1 [6] W8 S
endmix
```

Directions are relative to the character's facing (6 = forward). Buttons are P K S H D, plus Dash and RC. When the
script runs out, its `"then"` in `situation.json` (under `scripts`) decides what that character does as the CPU:
`idle`, `block`, `crouch_block`, or `dummy` (your training dummy settings).

## The companion app

A local web app for browsing and editing the library. From the repo:

```bash
python tools/companion/server.py
```

Or double-click `tools/companion/start_companion.bat`. It opens http://127.0.0.1:8765 and only listens on this
computer. If the game isn't in the default Steam folder, pass `--library "<Win64>\StriveFrameViewer_library"` once; it's
remembered.

It searches and filters situations, edits names, notes, tags and the end behaviour, edits scripts as text or on a frame
timeline, builds decks for the L panel, and exports or imports situations as zip files. See
`tools/companion/README.md` for the timeline keys. The game can stay open: F9 picks up script changes, and the L panel
shows new names and decks next time it opens.

## Where things are saved

Under `Win64\`:

| Path | What |
| --- | --- |
| `StriveFrameViewer_library\situations\<P1>\<P2>\<time>_<id>\` | One situation: `situation.json`, `p1_<Character>.txt`, `p2_<Character>.txt`, `context.csv` |
| `StriveFrameViewer_library\decks\*.json` | Decks (made in the app) |
| `StriveFrameViewer_library\reps.jsonl` | One line per rep: when, who you played as, how it ended, drift, mixup picks, grading, its events file |
| `StriveFrameViewer_library\reps\*.jsonl` | One file per rep: the events in it, one per line (see `include/event_log.h`) |
| `StriveFrameViewer_library\_deleted\` | Situations deleted from the app |
| `StriveFrameViewer_library\settings.json` | The characters you practised as, most recent first (the library starts on their side) |
| `StriveFrameViewer_dumps\` | F10 recordings (`dump_`, `raw_`, and `events_` with the events found) and debug output |
| `UE4SS.log` | The mod's log |

Back up `StriveFrameViewer_library`: it's the long-term archive, and situations keep working after the replays they
came from are gone.

## Online play

The mod turns itself off in network modes, but Arc System Works treats mod-based advantages as a EULA violation.
Before ranked or any online play, rename or remove `dwmapi.dll` in `Win64` and restart the game. Without it, nothing
loads. Put it back to use the mod again.

## After a game update

A balance patch can move what the mod looks for in the game's code and memory.

- **If a feature reports "unavailable" or is missing from the log,** its byte signature no longer matches. The rest
  keeps working.
- **If tagging or rebuilding gives wrong positions or states,** a memory offset moved. Take an F10 recording and
  compare it with known values.
- **Situations may still load after an update:** `game_build` in `situation.json` only produces a warning.
- **Re-verifying properly** means decrypting the new exe (it's SteamStub-protected) and re-scanning the signatures. The
  steps are in the investigation notes ("Technical Details for getting character data out of GGST", section B5) and
  the handover notes ("GGST game internals").

Upstream (Sevoii) usually updates the frame viewer within a day or two of a patch. Merging that helps with the shared
parts.

## Version control

This repository is a fork of `Sevoii/StriveFrameViewer`; the work is on the `replay-takeover` branch. To save your
local changes to your fork, from Git Bash in the repo:

```bash
./tools/push_fork.sh <your GitHub username>
```

It commits everything in `StriveFrameData/`, `tools/`, `docs/`, `tests/`, `prereqs/`, `README.md`, `.gitignore` and
`CMakeLists.txt`, adds your fork as the `fork` remote if it's missing, and pushes the branch. Create the fork on GitHub
first (Fork button on [Sevoii/StriveFrameViewer](https://github.com/Sevoii/StriveFrameViewer)). The first push asks you
to sign in to GitHub (Git for Windows opens a browser window).

The RE-UE4SS submodule stays pinned at upstream's commit, so the fork clones the same way. Changes made inside
RE-UE4SS aren't saved by this push.

To get upstream fixes later:

```bash
git fetch origin
git merge origin/master
```

## Making a release

1. Bump the version in both `StriveFrameData/include/version.h` and `VERSION` in `tools/companion/server.py`. The
   packaging script refuses to run if they differ.
2. If the game patched, update the move data from Dustloop:

   ```bash
   python tools/update_dustloop.py
   ```

   It writes `tools/companion/data/dustloop/MoveData_GGST.json` and prints which moves were added, removed or changed
   per character since the last run. Look over the changes, then commit the file. If nothing changed, the file is left
   alone. It checks Dustloop's robots.txt first and stops if automated access is disallowed. The data ships in the
   release with the companion app; the file credits Dustloop, and check Dustloop's licence terms before the first
   release that includes it.
3. Build (see [Build](#build)) and test in game.
4. Package:

   ```bash
   python tools/package_release.py
   ```

   This writes `Packages/SituationLibrary-<version>.zip` and a `.sha256` file next to it. It refuses if `main.dll`
   is older than the source, so a stale build can't be shipped by mistake. The zip unpacks straight into `Win64` and
   holds the loader, UE4SS, settings, `mods.txt`, the mod, the companion app (users need Python 3.9+) and
   `Situation Library README.txt`, which is `docs/RELEASE_README.txt`.
5. Commit and push (`./tools/push_fork.sh <username>`), then tag and publish on your fork's Releases page:

   ```bash
   git tag v0.1.0
   git push fork v0.1.0
   ```

   On GitHub, open Releases > Draft a new release, pick the tag, and attach the zip and `.sha256`.
