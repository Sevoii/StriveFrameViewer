#pragma once

#include <string>
#include <vector>

class AREDGameState_Battle;

/*
  Situation Library, v1 (build plan Phases 2 and 3, hotkey-only until the overlay exists).

  Capture (replay or training mode):
    The mod keeps the last ~11 s of the round in memory: each character's state (the fields the rebuild restores),
    the camera, both sides' RECFLG and input history. Nothing is written until you tag.
    T        Tag start: the situation starts here (moved back if a character is mid-action or just pressed a button).
    I        While tagging: you take control here (default: at the tag start). Press again to move it.
    T again  Tag end (or it ends by itself 6 s / 360 frames after the tag start).
    Y        Switch which side is "you" (default P1). Used for tagging (who you practise as) and for loading.
    On tag end the start moves back to the latest frame (same round, at most 5 s) where both characters are in neutral
    or a reaction (the "no half actions" rule), and the situation is written to
      <Win64>/StriveFrameViewer_library/situations/<your character>/<opponent>/<time>_<id>/
        situation.json   start state, input history, both sides' inputs (facing-relative, run-length encoded)
        context.csv      per-frame state for the span (+ up to 1 s before) for checking playback
    The replay is not needed after that.

  Playback (training mode, same two characters loaded, either slots):
    L        Open or close the library: the situations for <your character> vs <opponent>, newest first
             (Up/Down choose, Enter loads; files that can't be loaded are listed with the reason). Left/Right switch
             between All and the decks (made in the companion app) that hold situations for this matchup.
    V        Reveal on/off: after each rep, say which option each mixup picked.
    F9       Reset: start the rep again (re-reads situation.json if it was edited since it was loaded).
    H        Close the situation.
    A rep rebuilds the start frame, plays both sides' recorded inputs up to the takeover frame (you watch), then hands
    your side to the pad while the opponent keeps playing their option, then its "then" behaviour. Once the span runs
    out (+0.5 s) the rep resets by itself. Every rep is appended to StriveFrameViewer_library/reps.jsonl.
    Drift check: each frame is compared with context.csv; "DRIFT" shows if the playback stops matching the recording
    for a reason other than you playing differently or an edit (see checkDrift in situation.cpp).

  Editing (Phase 5): the inputs are Eddienput playback files (eddie.h) next to situation.json, edited in a text editor;
  F9 reloads them. opponent.txt is the opponent's script from the start frame (startmix / option <weight> / endmix
  gives a random mixup per rep, logged in reps.jsonl); "then" in situation.json says what follows it: idle, block,
  crouch_block, or dummy (the training dummy's own settings). you_lead_in.txt is played before you take over;
  you_reference.txt is what you did in the original. as_recorded keeps the original inputs for the drift check.
*/
namespace situation {

// After every simulated frame in training or replay mode (offline): capture, tag progress, auto-reset
void afterFrame(AREDGameState_Battle *GameState);
// At the start of each training-mode tick, before keys: runs a due auto-reset
void beforeTick();

// T / Y (training and replay)
void toggleTag();
// I while tagging: you take control at this frame instead of at the tag start
void markTakeover();
void toggleYouSide();
int youSide();

// L / F9 / H (training only); each returns a one-line notice ("" for none)
std::wstring toggleLibrary();
std::wstring reset();
std::wstring close();
bool active();

// match start, mode change: cancel a tag, close the situation, drop the capture buffer
void stop();

// a notice raised outside a key press (tag ended by itself, auto-reset errors); "" if none
std::wstring pollNotice();

// status line for the HUD ("" for none)
std::wstring statusLine();

// Library overlay (Phase 4). While it is open it takes Up / Down / Enter (the F5 menu must be closed).
bool libraryOpen();
std::wstring libraryKeys(bool up, bool down, bool left, bool right, bool select);
// V (training): after each rep, show which option each mixup in opponent.txt picked (off by default)
std::wstring toggleReveal();
struct LibraryRow {
  std::wstring text;
  bool loaded = false; // the situation currently being drilled
  bool broken = false;
};
struct LibraryView {
  std::wstring title;
  std::vector<LibraryRow> rows; // the visible window
  int cursor = -1;              // index into rows
  std::wstring footer;
};
LibraryView libraryView();

} // namespace situation
