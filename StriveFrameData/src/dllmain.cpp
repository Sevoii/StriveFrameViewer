#include <polyhook2/Detour/x64Detour.hpp>

#include "arcsys.h"
#include "bind_watcher.h"
#include "draw_utils.h"
#include "framebar.h"
#include "hitboxes.h"
#include "menu.h"
#include "rewind.h"
#include "sigscan.h"
#include "takeover.h"
#include <chrono>
#include <format>
#include <string>
#include <thread>
using namespace std::chrono_literals;

#include <DynamicOutput/DynamicOutput.hpp>
#include <Mod/CppUserModBase.hpp>
#include <UE4SSProgram.hpp>
#include <Unreal/World.hpp>
#include <UnrealDef.hpp>

#define WIN32_LEAN_AND_MEAN
#include "Windows.h"

#define STRIVEFRAMEDATA_API __declspec(dllexport)

/* Definitions */

// Functions
using funcAHUDPostRender_t = void (*)(void *);
using funcMatchStart_t = void (*)(AREDGameState_Battle *);
using funcUpdateBattle_t = void (*)(AREDGameState_Battle *, float);
using funcUpdateBattleSub_t = void (*)(AREDGameState_Battle *, float, bool);
using funcUpdatePauseState_t = void (*)(AREDGameState_Battle *);
using funcUpdateReplay_t = void (*)(replay_manager *);               // red::btl::CReplayManager::Update
using funcUpdateBattleInput_t = void (*)(asw_inputs *, uint16_t);   // feeds one frame's RECFLG into an analyzer

// Hooks
void hook_AHUDPostRender(void *);
void hook_MatchStart(AREDGameState_Battle *);
void hook_UpdateBattle(AREDGameState_Battle *, float);
void hook_UpdateBattleSub(AREDGameState_Battle *, float, bool);
void hook_UpdatePauseState(AREDGameState_Battle *);
void hook_UpdateReplay(replay_manager *);
void hook_UpdateBattleInput(asw_inputs *, uint16_t);

/* Utilities */

const void *vtable_hook(const void **vtable, const int index, const void *hook) {
  DWORD old_protect;
  VirtualProtect(&vtable[index], sizeof(void *), PAGE_READWRITE, &old_protect);
  const auto *orig = vtable[index];
  vtable[index] = hook;
  VirtualProtect(&vtable[index], sizeof(void *), old_protect, &old_protect);
  return orig;
}

/* Variables */

// Functions
funcAHUDPostRender_t orig_AHUDPostRender;
funcMatchStart_t orig_MatchStart;
funcUpdateBattle_t orig_UpdateBattle;
funcUpdateBattleSub_t orig_UpdateBattleSub;
funcUpdatePauseState_t orig_UpdatePauseState;
funcUpdateReplay_t orig_UpdateReplay;
funcUpdateBattleInput_t orig_UpdateBattleInput;

// State Data
UE4SSProgram *Program;

// Trackers
class StateMgr {
  GAME_MODE last_mode = GAME_MODE_INVALID;
  bool in_allowed_mode = false;
  std::vector<GAME_MODE> allowed_modes = {GAME_MODE_TRAINING, GAME_MODE_REPLAY, GAME_MODE_MISSION, GAME_MODE_UNDECIDED};

public:
  bool checkMode() {
    if (GAME_MODE current_mode = getGameMode(); current_mode != last_mode) {
      //       RC::Output::send<LogLevel::Warning>(STR("Mode Change: {}\n"), current_mode);
      last_mode = current_mode;
      in_allowed_mode = (std::find(allowed_modes.begin(), allowed_modes.end(), current_mode) != allowed_modes.end());
    }
    return in_allowed_mode;
  }
  // Looks at the round events queued for the next simulated frame (each frame executes and clears the events the
  // previous one queued). Sets `resetting` if a round reset / end / start is queued and updates `roundActive`.
  void checkRound() {
    resetting = false;
    auto *events = asw_events::get();
    auto count = events->event_count;
    if (count > 10) count = 10;
    for (unsigned int idx = 0; idx < count; ++idx) {
      auto e_type = events->events[idx].type;
      // if(e_type < 41) RC::Output::send<LogLevel::Warning>(STR("Event {}: {}\n"), idx, (int)e_type);
      if (e_type == BOM_EVENT_RESET || e_type == BOM_EVENT_DECISION) {
        resetting = true;
        roundActive = false;
      }
      if (e_type == BOM_EVENT_BATTLE_START) {
        resetting = true;
        roundActive = true;
      };
    }
  }

  bool resetting = false;
  bool matchStarted = true;
  bool roundActive = false;

} game_state;

class Keybinds {
public:
  static const int BUTTON_COUNT = 17;

  int TOGGLE_FRAMEBAR_BUTTON = VK_F1;
  int TOGGLE_HITBOX_BUTTON = VK_F2;
  int PAUSE_BUTTON = VK_F3;
  int ADVANCE_BUTTON = VK_F4;
  int TOGGLE_MENU_BUTTON = VK_F5;

  int MENU_UP_BUTTON = VK_UP;
  int MENU_DOWN_BUTTON = VK_DOWN;
  int MENU_LEFT_BUTTON = VK_LEFT;
  int MENU_RIGHT_BUTTON = VK_RIGHT;

  // replay seek (replay mode only)
  int SEEK_BACK_LONG_BUTTON = 'Q';
  int SEEK_BACK_SHORT_BUTTON = 'W';
  int SEEK_FORWARD_SHORT_BUTTON = 'E';
  int SEEK_FORWARD_LONG_BUTTON = 'R';

  // replay takeover (replay mode only)
  int TAKEOVER_SAVE_BUTTON = VK_F6;
  int TAKEOVER_P1_BUTTON = VK_F7;
  int TAKEOVER_P2_BUTTON = VK_F8;
  int TAKEOVER_LOAD_BUTTON = VK_F9;

  int buttons[BUTTON_COUNT] = {TOGGLE_FRAMEBAR_BUTTON, TOGGLE_HITBOX_BUTTON, PAUSE_BUTTON, ADVANCE_BUTTON, TOGGLE_MENU_BUTTON, MENU_UP_BUTTON, MENU_DOWN_BUTTON, MENU_LEFT_BUTTON, MENU_RIGHT_BUTTON,
                               SEEK_BACK_LONG_BUTTON, SEEK_BACK_SHORT_BUTTON, SEEK_FORWARD_SHORT_BUTTON, SEEK_FORWARD_LONG_BUTTON,
                               TAKEOVER_SAVE_BUTTON, TAKEOVER_P1_BUTTON, TAKEOVER_P2_BUTTON, TAKEOVER_LOAD_BUTTON};

  // seek distance in frames (60/s, negative = back) requested this tick, 0 if none; the last listed bind wins
  int seekFrames() {
    int frames = 0;
    if (getButtonState(SEEK_BACK_LONG_BUTTON)) frames = -3 * 60;
    if (getButtonState(SEEK_BACK_SHORT_BUTTON)) frames = -1 * 60;
    if (getButtonState(SEEK_FORWARD_SHORT_BUTTON)) frames = 1 * 60;
    if (getButtonState(SEEK_FORWARD_LONG_BUTTON)) frames = 3 * 60;
    return frames;
  }

  int getButtonIndex(int input) {
    for (int i = 0; i < BUTTON_COUNT; i++) {
      if (buttons[i] == input) {
        return i;
      }
    }
    return -1;
  }

  bool setButtonState(int input, bool val) {
    int index = getButtonIndex(input);
    if (index != -1) {
      buttonStates[index] = val;
      return true;
    } else {
      return false;
    }
  }

  bool getButtonState(int input) {
    int index = getButtonIndex(input);
    if (index != -1) {
      return buttonStates[index];
    }
    return false;
  }

  void resetButtons() {
    for (int i = 0; i < BUTTON_COUNT; i++) {
      buttonStates[i] = false;
    }
  }

  void loadButtons() {
    for (int i = 0; i < BUTTON_COUNT; i++) {
      BindWatcherI::addToFilter(buttons[i]);
    }
  }

  void checkBinds() {
    auto inputs = BindWatcherI::getInputs(false);
    for (const auto &input : inputs) {
      setButtonState(input, true);
    }
  }

private:
  bool buttonStates[BUTTON_COUNT] = {};
} keybindings;

/*
  Pauses the battle through the engine's own pause path, the same one replay mode uses.

  Every tick UpdateOnPreTick calls AREDGameState_Battle::UpdatePauseState, which ends with
  PC->SetPause(pause || bPauseByFrameAdvantage). We set that flag right before UpdatePauseState runs, so the
  whole world pauses (UpdateBattleSub skips its simulation block, particles/animation/camera freeze) while the
  game state keeps ticking, since it is SetTickableWhenPaused. That keeps UpdateBattle (and our input handling)
  running while paused.

  A step lets exactly one tick through unpaused, like CReplayManager's m_StepPlay: F4 is read in UpdateBattle on
  tick N, the next UpdatePauseState (tick N+1) leaves the flag clear so that tick simulates one frame, and the
  flag is held again from tick N+2.
*/
class PauseManager {
  bool paused = false;
  bool step_requested = false;

public:
  void toggle() {
    paused = !paused;
    step_requested = false;
  }

  void step() {
    if (paused) step_requested = true;
  }

  // called once per UpdatePauseState; returns whether to hold the engine paused this tick
  bool consumeTick() {
    const bool hold = paused && !step_requested;
    step_requested = false;
    return hold;
  }

  void reset() {
    paused = false;
    step_requested = false;
  }
} pause_manager;

class UeTracker {
  bool renderingHooked = false;

  void hookFuncs() {
    if (renderingHooked) return;
    renderingHooked = true;

    /* HUD Rendering vtable hook*/
    const auto **AHUD_vtable = (const void **)get_rip_relative(sigscan::get().scan("\x48\x8D\x05\x00\x00\x00\x00\xC6\x83\x18\x03", "xxx????xxxx") + 3);
    orig_AHUDPostRender = (funcAHUDPostRender_t)vtable_hook(AHUD_vtable, 214, hook_AHUDPostRender);
  }

public:
  void setup() {
    hookFuncs();
  }
} tracker;

/* Hooks */

FrameBar the_bar;
ReplayRewind replay_rewind;

/* Replay takeover */

struct TakeoverKeys {
  bool save = false;
  bool p1 = false;
  bool p2 = false;
  bool load = false;
};

// short status line shown under the HUD after a takeover key, so it is clear what happened
std::wstring takeover_notice;
std::chrono::steady_clock::time_point takeover_notice_until{};

void takeoverNotice(std::wstring text) {
  takeover_notice = std::move(text);
  takeover_notice_until = std::chrono::steady_clock::now() + 3s;
}

void stopTakeover() {
  takeover::setSide(-1);
  replay_rewind.setControlled(false);
}

// F6 save, F7/F8 take/release P1/P2, F9 load. Runs before UpdateBattle during offline replay playback.
void handleTakeoverKeys(AREDGameState_Battle *GameState, const TakeoverKeys &keys) {
  if (!keys.save && !keys.p1 && !keys.p2 && !keys.load) return;
  if (!takeover::available()) {
    takeoverNotice(L"Takeover unavailable on this game version (see UE4SS.log)");
    return;
  }

  if (keys.save) {
    if (replay_rewind.saveUser(GameState)) takeoverNotice(std::format(L"Saved frame {}", replay_rewind.userSaveFrame()));
    else takeoverNotice(L"Could not save here (wait for the round to start, or for a seek to finish)");
  }

  if (keys.p1 || keys.p2) {
    const int wanted = keys.p2 ? 1 : 0;
    const int next = takeover::side() == wanted ? -1 : wanted;
    takeover::setSide(next);
    replay_rewind.setControlled(next >= 0);
    if (next >= 0) {
      // CReplayManager::Update is skipped while controlling, so its pause / speed / slow motion can't be changed:
      // start from normal playback (F3 / F4 still pause and step)
      auto *replay = GameState->ReplayManager;
      bool off = false; // non-const: FIELD setters take T&
      int zero = 0;
      replay->Pause = off;
      replay->StepPlay = off;
      replay->PlayScale = zero;
      replay->SkipFrame = zero;
      takeoverNotice(next == 0 ? L"Controlling P1" : L"Controlling P2");
    } else {
      takeoverNotice(L"Released: replay inputs again");
    }
  }

  if (keys.load) {
    if (replay_rewind.loadUser()) takeoverNotice(std::format(L"Loaded frame {}", replay_rewind.userSaveFrame()));
    else takeoverNotice(L"Nothing saved this round (F6 saves)");
  }
}

void drawTakeoverStatus() {
  if (getGameMode() != GAME_MODE_REPLAY) return;
  const bool notice = std::chrono::steady_clock::now() < takeover_notice_until;
  if (takeover::side() < 0 && !replay_rewind.hasUserSave() && !notice) return;

  static DrawContext ctx(0.0, 0.0); // top-left origin
  ctx.update();
  std::wstring line;
  if (takeover::side() >= 0) line = takeover::side() == 0 ? L"TAKEOVER P1" : L"TAKEOVER P2";
  else if (replay_rewind.isDiverged()) line = L"OFF SCRIPT";
  else line = L"REPLAY";
  if (replay_rewind.hasUserSave()) line += std::format(L"   save: frame {}", replay_rewind.userSaveFrame());
  line += L"   [F6 save  F7/F8 P1/P2  F9 load]";
  ctx.drawOutlinedText(60, 420, Unreal::FString(line.c_str()), 1.4);
  if (notice) ctx.drawOutlinedText(60, 470, Unreal::FString(takeover_notice.c_str()), 1.4);
}

// rewind only ever runs on offline replay playback
bool isReplayPlayback(const AREDGameState_Battle *GameState) {
  return getGameMode() == GAME_MODE_REPLAY && !GameState->bNetworkBattle && GameState->ReplayManager;
}

// Runs once per tick before UpdateBattle and again after every simulated frame: a tick can simulate many frames
// (replay fast forward, seeking), and a round event queued by one of them is executed by the next one, so a
// per-tick check alone would miss it. Re-seeing the same queued event on the next check is harmless.
void checkRoundEvents(const AREDGameState_Battle *GameState) {
  game_state.checkRound();
  if (!game_state.resetting) return;
  the_bar.reset();
  // snapshots are only valid within one round
  if (isReplayPlayback(GameState)) replay_rewind.invalidate();
}

void hook_MatchStart(AREDGameState_Battle *GameState) {
  game_state.matchStarted = true;
  game_state.roundActive = false;
  pause_manager.reset();
  replay_rewind.invalidate();
  stopTakeover();
  BindWatcherI::clearInputs();

  orig_MatchStart(GameState);
}
void hook_AHUDPostRender(void *hud) {
  if (!game_state.checkMode()) {
    orig_AHUDPostRender(hud);
    return;
  }

  // draw only on the battle's own HUD, and only once the battle has ticked since MatchStart (matchStarted is cleared
  // by the first UpdateBattle). other HUDs and the loading screen before the battle runs are left alone.
  const bool battle_hud = !game_state.matchStarted && hud == getBattleHUD();
  if (battle_hud && DrawTool::instance().update(hud)) {
    auto &menu = ModMenu::instance();
    menu.draw();
    if (menu.hitboxEnabled()) drawAllBoxes();
    if (menu.barEnabled()) the_bar.draw();
    drawTakeoverStatus();
  }

  orig_AHUDPostRender(hud);
}
void hook_UpdatePauseState(AREDGameState_Battle *GameState) {
  // never touch the flag online: there it is the engine's frame-advantage wait for rollback netcode
  if (game_state.checkMode() && !GameState->bNetworkBattle) {
    GameState->bPauseByFrameAdvantage = pause_manager.consumeTick();
  }

  orig_UpdatePauseState(GameState);
}
void hook_UpdateBattle(AREDGameState_Battle *GameState, float DeltaTime) {
  if (!game_state.checkMode()) {
    // drop keys pressed outside the supported modes so they do not fire on the next battle
    BindWatcherI::clearInputs();
    stopTakeover();
    takeover::setPlaybackAllowed(false);
    orig_UpdateBattle(GameState, DeltaTime);
    return;
  }

  // slow motion: stretch every tick by a fixed delay
  std::this_thread::sleep_for(std::chrono::milliseconds(ModMenu::instance().delayAmount()));

  // this still runs while the engine is paused (the battle game state ticks when paused)
  keybindings.checkBinds();
  if (keybindings.getButtonState(keybindings.PAUSE_BUTTON)) pause_manager.toggle();
  if (keybindings.getButtonState(keybindings.ADVANCE_BUTTON)) pause_manager.step();

  ModMenu::instance().update(PressedKeys{
      keybindings.getButtonState(keybindings.TOGGLE_FRAMEBAR_BUTTON),
      keybindings.getButtonState(keybindings.TOGGLE_HITBOX_BUTTON),
      keybindings.getButtonState(keybindings.TOGGLE_MENU_BUTTON),
      keybindings.getButtonState(keybindings.MENU_UP_BUTTON),
      keybindings.getButtonState(keybindings.MENU_DOWN_BUTTON),
      keybindings.getButtonState(keybindings.MENU_RIGHT_BUTTON),
      keybindings.getButtonState(keybindings.MENU_LEFT_BUTTON)});
  const int seek_frames = keybindings.seekFrames();
  const TakeoverKeys takeover_keys{
      keybindings.getButtonState(keybindings.TAKEOVER_SAVE_BUTTON),
      keybindings.getButtonState(keybindings.TAKEOVER_P1_BUTTON),
      keybindings.getButtonState(keybindings.TAKEOVER_P2_BUTTON),
      keybindings.getButtonState(keybindings.TAKEOVER_LOAD_BUTTON)};
  keybindings.resetButtons();

  checkRoundEvents(GameState);

  const bool playback = isReplayPlayback(GameState);
  takeover::setPlaybackAllowed(playback);
  if (!playback) {
    stopTakeover();
    orig_UpdateBattle(GameState, DeltaTime);
  } else {
    auto *replay = GameState->ReplayManager;

    handleTakeoverKeys(GameState, takeover_keys);

    // this tick simulates unless the replay's own pause or the mod pause (written by UpdatePauseState) holds it
    const bool simulating = !replay->holds_pause() && !GameState->bPauseByFrameAdvantage;

    // seeking re-simulates frames in one tick; with a side controlled every one of them would get the live input
    if (seek_frames) {
      if (takeover::active()) takeoverNotice(L"Release control (F7/F8) before seeking");
      else replay_rewind.seek(seek_frames);
    }

    const bool forward_tick = simulating && replay_rewind.forwardPending();
    if (forward_tick) replay_rewind.beginForwardTick(GameState);
    orig_UpdateBattle(GameState, DeltaTime);
    if (forward_tick) replay_rewind.endForwardTick(GameState);

    // a seek always ends by simulating; while paused, let exactly one tick through (it runs the whole distance)
    if (replay_rewind.forwardPending()) {
      if (replay->Pause) replay->StepPlay = true;
      pause_manager.step();
    }
  }

  if (game_state.matchStarted) {
    game_state.matchStarted = false;
    tracker.setup();
  }
}
void hook_UpdateBattleSub(AREDGameState_Battle *GameState, float DeltaTime, bool bSkip) {
  orig_UpdateBattleSub(GameState, DeltaTime, bSkip);

  if (!game_state.checkMode()) return;

  // sample after every battle sub-update; the history only records when GameFrame advanced,
  // so engine pauses and skipped updates need no special handling here
  if (game_state.roundActive) the_bar.addFrame();

  // a reset queued by this frame happens on the next one, so this frame still belongs to the old round
  checkRoundEvents(GameState);

  // snapshot every simulated replay frame (no-op when GameFrame did not advance), but not one from a round that is
  // about to end: its snapshots were just dropped
  if (!game_state.resetting && isReplayPlayback(GameState)) replay_rewind.afterUpdate(GameState);
}

void hook_UpdateReplay(replay_manager *Manager) {
  // The replay's pause / speed / round-skip handling reads the same pad we are playing with. Skip it while a side is
  // controlled, keeping only its first step (clearing the one-frame step flag).
  if (takeover::active()) {
    bool off = false; // non-const: FIELD setters take T&
    Manager->StepPlay = off;
    return;
  }
  orig_UpdateReplay(Manager);
}
void hook_UpdateBattleInput(asw_inputs *Analyzer, uint16_t RecFlag) {
  if (takeover::owns(Analyzer)) RecFlag = takeover::liveRecFlag();
  orig_UpdateBattleInput(Analyzer, RecFlag);
}

/* Mod Definition */
class StriveFrameData : public CppUserModBase {
public:
  PLH::x64Detour *UpdateBattle_Detour;
  PLH::x64Detour *UpdateBattleSub_Detour;
  PLH::x64Detour *UpdatePauseState_Detour;
  PLH::x64Detour *MatchStart_Detour;
  PLH::x64Detour *UpdateReplay_Detour;
  PLH::x64Detour *UpdateBattleInput_Detour;

  StriveFrameData()
  : CppUserModBase() {
    ModName = STR("Strive Frame Data");
    ModVersion = STR("1.04-takeover");
    ModDescription = STR("A tool to display frame advantage.");
    ModAuthors = STR("pbozai, Sevoi, WistfulHopes (replay takeover)");
    UpdateBattle_Detour = nullptr;
    UpdateBattleSub_Detour = nullptr;
    UpdatePauseState_Detour = nullptr;
    MatchStart_Detour = nullptr;
    UpdateReplay_Detour = nullptr;
    UpdateBattleInput_Detour = nullptr;
    // Do not change this unless you want to target a UE4SS version
    // other than the one you're currently building with somehow.
    // ModIntendedSDKVersion = STR("2.6");

    Output::send<LogLevel::Verbose>(STR("Strive Frame Viewer Started\n"));
  }

  ~StriveFrameData() override {}

  auto on_update() -> void override {}

  auto on_unreal_init() -> void override {
    Program = &UE4SSProgram::get_program();

    const uint64_t UpdateBattle_Addr = sigscan::get().scan("\x40\x53\x57\x41\x54\x41\x55\x48\x81\xEC\x88\x00\x00\x00", "xxxxxxxxxxxxxx");
    UpdateBattle_Detour = new PLH::x64Detour(UpdateBattle_Addr, reinterpret_cast<uint64_t>(&hook_UpdateBattle), reinterpret_cast<uint64_t *>(&orig_UpdateBattle));
    UpdateBattle_Detour->hook();

    // AREDGameState_Battle::UpdateBattleSub (RVA 0x113CB30), called from UpdateBattle (call at 0x113C8E4)
    const uint64_t UpdateBattleSub_Addr = sigscan::get().scan(
        "\x48\x8B\xC4\x48\x89\x58\x20\x41\x56\x48\x81\xEC\xA0\x00\x00\x00\x48\x89\x68\x08\x45\x33\xF6\x48\x89\x70\x10\x41\x0F\xB6\xE8\x48\x89\x78\x18\x48\x8B\xF9\x0F\x29\x70\xE8\x0F\x28\xF1",
        "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
    UpdateBattleSub_Detour = new PLH::x64Detour(UpdateBattleSub_Addr, reinterpret_cast<uint64_t>(&hook_UpdateBattleSub), reinterpret_cast<uint64_t *>(&orig_UpdateBattleSub));
    UpdateBattleSub_Detour->hook();

    // AREDGameState_Battle::UpdatePauseState (RVA 0x1140700), called from UpdateOnPreTick every tick.
    // SwitchPause is inlined in its tail, so this is the hookable entry.
    const uint64_t UpdatePauseState_Addr = sigscan::get().scan(
        "\x48\x89\x5C\x24\x08\x48\x89\x6C\x24\x10\x48\x89\x74\x24\x18\x57\x48\x83\xEC\x30\x48\x8B\xF9\x40\x32\xF6\x48\x8B\x0D\x00\x00\x00\x00",
        "xxxxxxxxxxxxxxxxxxxxxxxxxxxxx????");
    UpdatePauseState_Detour = new PLH::x64Detour(UpdatePauseState_Addr, reinterpret_cast<uint64_t>(&hook_UpdatePauseState), reinterpret_cast<uint64_t *>(&orig_UpdatePauseState));
    UpdatePauseState_Detour->hook();

    // https://github.com/TheLettuceClub/StriveSAMMI/blob/7292cc225bd4de2b389e92b227c1b2793609c4e1/GGSTSammi/src/dllmain.cpp#L435
    const uint64_t MatchStart_Addr = sigscan::get().scan("\x48\x89\x5c\x24\x10\x55\x56\x57\x41\x54\x41\x55\x41\x56\x41\x57\x48\x8d\x6c\x24\xf0\x48\x81\xec\x10\x01\x00\x00\x0f\x29\xb4\x24", "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx");
    MatchStart_Detour = new PLH::x64Detour(MatchStart_Addr, reinterpret_cast<uint64_t>(&hook_MatchStart), reinterpret_cast<uint64_t *>(&orig_MatchStart));
    MatchStart_Detour->hook();

    ASWInitFunctions();
    //    bbscript::BBSInitializeFunctions();

    // Replay takeover (WistfulHopes). Only hooked if every signature it needs is found on this game version.
    if (takeover::init()) {
      try {
        // red::btl::CReplayManager::Update (RVA 0xBD8880), called from UpdateBattle with GameState->ReplayManager
        const uint64_t UpdateReplay_Addr = sigscan::get().scan("\x40\x53\x41\x56\x48\x83\xEC\x68\x45\x32\xF6", "xxxxxxxxxxx");
        // UpdateBattleInput (RVA 0xD4F950): starts by rotating m_CurRecFlg (+2) into m_PreRecFlg (+0)
        const uint64_t UpdateBattleInput_Addr = sigscan::get().scan(
            "\x0F\xB7\x41\x02\x44\x0F\xB7\xD2\x66\x89\x01\x4C\x8B\xC9\x0F\xB7\x41\x7C", "xxxxxxxxxxxxxxxxxx");
        UpdateReplay_Detour = new PLH::x64Detour(UpdateReplay_Addr, reinterpret_cast<uint64_t>(&hook_UpdateReplay), reinterpret_cast<uint64_t *>(&orig_UpdateReplay));
        UpdateReplay_Detour->hook();
        UpdateBattleInput_Detour = new PLH::x64Detour(UpdateBattleInput_Addr, reinterpret_cast<uint64_t>(&hook_UpdateBattleInput), reinterpret_cast<uint64_t *>(&orig_UpdateBattleInput));
        UpdateBattleInput_Detour->hook();
      } catch (const std::exception &) {
        Output::send<LogLevel::Warning>(STR("[takeover] hook signature scan failed, takeover disabled\n"));
        takeover::disable();
      }
    }

    keybindings.loadButtons();
  }
};

extern "C" {
STRIVEFRAMEDATA_API CppUserModBase *start_mod() {
  return new StriveFrameData();
}

STRIVEFRAMEDATA_API void uninstall_mod(CppUserModBase *mod) {
  delete mod;
}
}
