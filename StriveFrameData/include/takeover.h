#pragma once

#include <cstdint>

class asw_inputs;
class replay_manager;

/*
  Replay takeover: play one side of a replay with your own controller.

  Ported from WistfulHopes' "GGST Frame Viewer + Replay Takeover" (UE4SSMods/StriveFrameData) onto this fork's
  current-patch offsets. Saving/loading the start position goes through ReplayRewind (rewind.h), so it uses the
  mod's own rollback manager instead of borrowing slot 18 of the game's netplay one.

  How the input override works:
    - The battle feeds each side's per-frame RECFLG into asw_inputs through UpdateBattleInput (RVA 0xD4F950 on the
      Dec 2026 patch). In replay mode that RECFLG comes from the replay key stream.
    - For the controlled side we swap it for the live pad: read the main pad's key controller the same way the
      game's own replay code does (system->GetKeyControler(pad)->vfunc), then convert it with GameKeyToRecFlag
      while the "key mapping is battle" flag is forced on, so the buttons map to attacks instead of replay controls.
    - CReplayManager::Update (the replay pause/speed/round-skip handler) is skipped while taking over, so pressing
      buttons does not also drive the replay menu.
  The other side keeps reading the replay, so it plays back exactly what the opponent did, blind to your changes.
*/
namespace takeover {

// resolve signatures; returns false (and logs) if anything is missing, which disables takeover
bool init();
bool available();
// turn takeover off for the session (e.g. a hook could not be installed)
void disable();

// -1: nobody, 0: P1, 1: P2
int side();
void setSide(int side);

// replay playback is running and a side is controlled
bool active();
// set by the caller each tick: only override inputs during offline replay playback
void setPlaybackAllowed(bool allowed);

// is this input analyzer one of the controlled side's (side * 3 + team member)
bool owns(const asw_inputs *analyzer);

// RECFLG for the main pad right now, mapped with the battle button layout
uint16_t liveRecFlag();

} // namespace takeover
