#pragma once

#include <cstdint>

class asw_inputs;

/*
  Scripted dummy (Phase 1, step 1 of the Situation Library plan). Training mode only.

  O records P1's per-frame RECFLG (the same 16-bit value takeover swaps in) for up to 6 s.
  P plays that recording back on P2 through UpdateBattleInput, starting on the next simulated frame. When the
  script runs out, P2 goes back to the game's own dummy behaviour. Overrides the dummy in its dummy states (stand,
  crouch, ...); the CPU setting overrides the script instead.

  RECFLG directions are absolute on screen, so scripts are stored facing-relative (as if facing right: bit 3 is
  forward) and converted back with each side's facing on the frame the input is fed.

  Each recording is also written to <Win64>/StriveFrameViewer_dumps/script_<time>.csv (frame index, facing-relative RECFLG in hex),
  so the RECFLG bit layout and whether directions are facing-relative can be worked out from known inputs.

  Frames are indexed by asw_engine::GameFrame, not by call count, so several UpdateBattleInput calls in one frame
  (or none, while paused) record and play back correctly.
*/
namespace dummyscript {

// set every tick by the caller: true only in offline training mode
void setAllowed(bool allowed);

// O: start recording P1 (clears the old script), or stop and save
void toggleRecord();
// P: start playing the script on P2, or stop
void togglePlay();
// stop recording / playing, keep the script (mode change, match start)
void stop();

// from UpdateBattleInput: the RECFLG to feed this analyzer (unchanged unless P2 is playing a script)
uint16_t onInput(const asw_inputs *analyzer, uint16_t rec_flag);

bool recording();
bool playing();
int scriptFrames();
int playFrame();

} // namespace dummyscript
