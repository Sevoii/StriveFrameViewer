#pragma once

#include <string>
#include <vector>

class AREDGameState_Battle;

/*
  Situation Library (build plan Phases 2 to 7).

  Capture (replay or training mode):
    The mod keeps the last ~11 s of the round in memory: each character's state (the fields the rebuild restores),
    the camera, both sides' RECFLG and input history. Nothing is written until you tag.
    T        Tag start: the situation starts here (moved back if a character is mid-action or just pressed a button).
    I        While tagging: the player takes control here (default: at the tag start). Press again to move it.
    T again  Tag end (or it ends by itself 6 s / 360 frames after the tag start).
    On tag end the start moves back to the latest frame (same round, at most 5 s) where both characters are in neutral
    or a reaction (the "no half actions" rule). A situation is neutral (schema 4, 17 Dec 2026): both characters are
    saved as P1 / P2, as recorded, and either can be practised later. It is written to
      <Win64>/StriveFrameViewer_library/situations/<P1 character>/<P2 character>/<time>_<id>/
        situation.json   start state, input history, both sides' recorded inputs, settings
        p1_<Chara>.txt   P1's inputs as an Eddienput script; p2_<Chara>.txt the same for P2
        context.csv      per-frame state for the span (+ up to 1 s before) for checking playback
    The replay is not needed after that.

  Playback (training mode, same two characters loaded, either slots):
    Y        Switch which side you play (default: the side of the character you practised as last, else P1).
    L        Open or close the library: the situations for this matchup, either character on either side, newest
             first (Up/Down choose, Enter loads; files that can't be loaded are listed with the reason). Left/Right
             switch between All and the decks (made in the companion app). Situations saved before schema 4 are
             converted when it opens.
    V        Reveal on/off: after each rep, say which option each mixup picked.
    F9       Reset: start the rep again (re-reads the files if they were edited since it was loaded).
    H        Close the situation.
    Loading makes your character "you" and the other the CPU. A rep rebuilds the start frame, plays both scripts up to
    the takeover frame (you watch), then hands your side to the pad while the CPU's script keeps playing, then its
    "then" behaviour. Once the span runs out (+0.5 s, or later if a grading window is still open) the rep resets by
    itself. Every rep is appended to StriveFrameViewer_library/reps.jsonl, with "as" saying which side you played.
    Drift check: each frame is compared with context.csv; "DRIFT" shows if the playback stops matching the recording
    for a reason other than you playing differently or an edit (see checkDrift in situation.cpp).

  Editing: the scripts are Eddienput playback files (eddie.h), edited in a text editor or the companion app; F9
  reloads them. When a character is the CPU its whole script plays (startmix / option <weight> / endmix gives a random
  option per rep, logged in reps.jsonl), then situation.json "scripts" -> that character -> "then": idle, block,
  crouch_block, or dummy (the training dummy's own settings); "mixup_names" names its options for grading. When you
  practise as a character, the first frames_before_tag frames of its script are played for you (the lead-in).
  "practise" -> a character -> "success" holds the grading conditions for practising as it (grading.h).
  as_recorded keeps the original inputs for the drift check.
*/
namespace situation {

// After every simulated frame in training or replay mode (offline): capture, tag progress, auto-reset
void afterFrame(AREDGameState_Battle *GameState);
// At the start of each training-mode tick, before keys: runs a due auto-reset
void beforeTick();

// T (training and replay); Y (training: which side you play)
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
// V (training): after each rep, show which option each mixup in the CPU's script picked (off by default)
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
