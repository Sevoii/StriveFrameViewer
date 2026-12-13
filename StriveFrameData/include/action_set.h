#pragma once

#include <array>
#include <climits>
#include <cstdint>
#include <string>
#include <vector>

class asw_engine;
class asw_inputs;
class asw_player;

/*
  Method D building block (Phase 1, step 3 of the Situation Library plan): put a character into a named action now.

  Calls the game's own action-change method (RVA 0xC4C650 on the Dec 2026 "ragna" patch): virtual slot 14 of the
  player vtable (RVA 0x37F0290), argument = a 32-byte action name. Found by disassembly, 12 Dec 2026:
    - looks the action's script up by name (the same lookup bbscript.cpp's get_action_addr resolves) and makes it the
      current script (first_script_cmd, +0x1340)
    - resets the sprite timers (+0x1368/+0x1370/+0x1378) and clears the pending action request (action_info, +0x3984)
    - records the new action name (+0x38F8) and moves the old one to the previous-action slot (+0x38D8)
  The function is located by signature and only called if the player's vtable slot 14 is that same function, so a
  patch that reshuffles the vtable disables this instead of calling the wrong thing.

  One-frame script step (RVA 0xC77880, also found 12 Dec 2026): the per-object frame update calls it once per frame
  and then increments action_time (+0x1CC). It adds one to the sprite timer (+0x1368), runs the script on to the next
  sprite when that reaches the sprite length (+0x1370), and handles pending action requests. It does not move the
  object. Calling it N times after an action change puts that one character N frames into the action, with nothing
  else in the battle advancing.

  Debug key J (training mode only): reads "<side> <ActionName>" from StriveFrameViewer_dumps/action_test.txt
  (side 0 = P1, 1 = P2) and applies it. If the file is missing it is created with "1 CmnActFDownLoop".
*/
namespace actionset {

// signature scan; returns false (and logs) if the function was not found
bool init();
bool available();

// switch a player to a named action right now; false if unavailable, the name is too long, or the vtable check fails
bool change(asw_player *player, const char *action_name);

// advance one character's script by one frame (and action_time), nothing else
bool step(asw_player *player);

// change to an action and advance it to `action_time` frames in
bool setAction(asw_player *player, const char *action_name, int action_time);

// J in training mode: apply action_test.txt; returns a one-line result for the on-screen notice
std::wstring debugFromFile();

// ---- Shared rebuild state (used by K and by situation files, situation.h) ----

// One character's state on a frame, as the recorder and the situation capture read it
struct SideState {
  int chara = -1;
  std::string state;
  int input = 0; // RECFLG fed on this frame (screen-absolute directions)
  bool can_act = false;
  int action_time = 0, pos_x = 0, pos_y = 0, vel_x = 0, vel_y = 0, facing = 0, pushback = 0;
  bool has_pushback = false;
  int hp = 0, tension = 0, burst = 0, risc = 0, blockstun = 0, hitstun = 0;
  bool in_blockstun = false, in_hitstun = false;
  // action-state flag words (+0x1B4, +0x1B8, +0x1C8, +0x398, +0x3A0)
  bool has_flags = false;
  std::array<unsigned, 5> flags{};
  // allowed-action masks (asw_player +0x6370 / +0x636C)
  bool has_enable = false;
  unsigned enable_flag = 0, attack_flag = 0;
};

// Camera and stage on a frame, in camera units (1/1000 of position units)
struct CameraState {
  bool recorded = false;
  int center = 0, left = 0, right = 0;
  bool stage_recorded = false;
  int stage_mid = 0;
};

constexpr size_t HISTORY_BYTES = 3 * 0x7E; // one side's three input analyzers (asw_engine+0x3868, side * 3 + member)
using InputHistory = std::array<uint8_t, HISTORY_BYTES>;

// Everything a rebuild needs. "Spec sides" 0 and 1 are the file's order (recording P1/P2 for K, you/opponent for a
// situation); map0 says which loaded side plays spec side 0.
struct RebuildSpec {
  std::array<SideState, 2> side;   // the start frame, positions in world units on the recorded stage
  CameraState camera;              // the start frame's camera and stage middle
  bool has_history = false;
  std::array<InputHistory, 2> history{};
  int map0 = 0;
  std::vector<std::array<uint16_t, 2>> inputs; // RECFLG per frame from start + 1, per spec side
  bool inputs_relative = false;    // facing-relative (as if facing right: bit 3 = forward): converted with each side's live facing
  // per spec side: from this input frame on, the side gets the game's own input (the pad for you, the training
  // dummy's behaviour for the opponent) instead of the recording. INT_MAX: never.
  std::array<int, 2> live_from{INT_MAX, INT_MAX};
  std::wstring label;              // for the log
};

// read a loaded character's current state (the same fields the recorder writes)
SideState readSide(asw_engine *engine, int side);
CameraState readCamera();
// copy a loaded side's input history
InputHistory readHistory(asw_engine *engine, int side);

// Reactions can start partway, a character's own actions can't (see action_set.cpp)
bool rebuildable(const SideState &s);
constexpr int MAX_MOVE_BACK = 300; // 5 s

// Rebuild a moment and start input playback; returns "" on success, or a message
std::wstring rebuild(const RebuildSpec &spec);

// K in training mode: rebuild one recorder row. The start moves back to the latest frame where both characters are in
// neutral or a reaction, and the recorded inputs play from there. StriveFrameViewer_dumps/rebuild.txt holds
// "<dump csv file name> <row>". Both characters must match the row's characters (either slot order).
std::wstring rebuildFromFile();

// After every simulated frame (training mode). Safety net for rebuilt actions that reach their end without changing:
// request CmnActStand through the game's own request function (RVA 0xC47840).
void afterFrame();

// Input playback after a rebuild
bool playing();
void stopPlayback();
// frames simulated since the last rebuild (0 on the rebuilt frame), or -1 if nothing was rebuilt in this battle
int framesSinceRebuild();
// from UpdateBattleInput while playing(): the RECFLG for this analyzer
uint16_t onInput(const asw_inputs *analyzer, uint16_t rec_flag);

} // namespace actionset
