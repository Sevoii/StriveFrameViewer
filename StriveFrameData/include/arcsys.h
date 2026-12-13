#pragma once

#include <Unreal/AActor.hpp>
#include "struct_util.h"
#include "bbscript.h"

void ASWInitFunctions();

// I have no fucking idea what UE4SS is doing with their FVector, but it breaks stuff
struct SimpleFVector {
  float x, y, z;
};

class AGameState : public RC::Unreal::AActor {};

enum GAME_MODE : int32_t {
  GAME_MODE_DEBUG_BATTLE = 0x0,
  GAME_MODE_ADVERTISE = 0x1,
  GAME_MODE_MAINTENANCEVS = 0x2,
  GAME_MODE_ARCADE = 0x3,
  GAME_MODE_MOM = 0x4,
  GAME_MODE_SPARRING = 0x5,
  GAME_MODE_VERSUS = 0x6,
  GAME_MODE_VERSUS_PREINSTALL = 0x7,
  GAME_MODE_TRAINING = 0x8,
  GAME_MODE_TOURNAMENT = 0x9,
  GAME_MODE_RANNYU_VERSUS = 0xA,
  GAME_MODE_EVENT = 0xB,
  GAME_MODE_SURVIVAL = 0xC,
  GAME_MODE_STORY = 0xD,
  GAME_MODE_MAINMENU = 0xE,
  GAME_MODE_TUTORIAL = 0xF,
  GAME_MODE_LOBBYTUTORIAL = 0x10,
  GAME_MODE_CHALLENGE = 0x11,
  GAME_MODE_KENTEI = 0x12,
  GAME_MODE_MISSION = 0x13,
  GAME_MODE_GALLERY = 0x14,
  GAME_MODE_LIBRARY = 0x15,
  GAME_MODE_NETWORK = 0x16,
  GAME_MODE_REPLAY = 0x17,
  GAME_MODE_LOBBYSUB = 0x18,
  GAME_MODE_MAINMENU_QUICK_BATTLE = 0x19,
  GAME_MODE_UNDECIDED = 0x1A,
  GAME_MODE_INVALID = 0x1B,
};

// the game's UGameInstance
class UREDGameCommon : public RC::Unreal::UObject {
public:
  // TEnumAsByte<GAME_MODE> m_GameMode; UREDGameCommon::GetGameMode() is just `movzx eax, byte [rcx+2F0h]; ret`
  FIELD(0x2F0, uint8_t, GameMode);
  // PAD_ID of the main controller (the one driving menus). Read as `movzx r13d, byte [GameCommon+2F3h]` right before
  // a GameKeyToRecFlag call in the game's own input code (RVA 0xCB3D11, Dec 2026 patch).
  FIELD(0x2F3, uint8_t, MainQuadrant);
};

class UWorld : public RC::Unreal::UObject {
public:
  FIELD(0x130, AGameState*, GameState);
  FIELD(0x188, UREDGameCommon*, OwningGameInstance);
};

class AREDHUD_Battle : public RC::Unreal::AActor {};

class AREDPlayerController : public RC::Unreal::AActor {
public:
  FIELD(0x2B8, AREDHUD_Battle*, MyHUD); // APlayerController::MyHUD (CXXHeaderDump Engine.hpp)
};

class AREDGameState_Battle : public AGameState {
public:
  FIELD(0x378, AREDPlayerController*, PrimaryPC); // GetPC() / GetHUD() == PrimaryPC->MyHUD

  FIELD(0xC20, class asw_rollback*, Rollback);
  FIELD(0xC38, class asw_engine*, Engine);
  FIELD(0xC40, class asw_scene*, Scene);
  FIELD(0xC50, class asw_state*, State);
  FIELD(0xC58, class asw_events*, Events);
  FIELD(0xC60, class battle_bg_location*, BGLocation); // red::btl::GetBGLocation()
  FIELD(0xC70, class replay_manager*, ReplayManager); // TUniquePtr<red::btl::CReplayManager>

  FIELD(0xF24, bool, bNetworkBattle);
  // UpdatePauseState ends with PC->SetPause(pause || bPauseByFrameAdvantage). The game only writes this flag at
  // battle setup and on the network path, so offline it is free for the mod to hold the battle paused.
  FIELD(0x25E5, bool, bPauseByFrameAdvantage);
};

class asw_rollback
{
public:
  static asw_rollback *get();

  // A separate BATTLE_CRollbackManager owned by the mod, built with the engine's own constructor so it snapshots
  // exactly what netplay rollback does. The game's instance (GameState->Rollback) is never touched.
  // Must be created during a battle: the constructor sizes its buffers from the live object manager.
  static constexpr size_t OBJECT_SIZE = 0x4D0; // `new` size at the game's construction site
  static constexpr size_t SLOT_SIZE = 0x8760;     // sizeof(SBackupData): SaveBackup/Rollback stride
  static constexpr size_t SLOT_AUX_SIZE = 0x1850; // auxiliary allocation per slot, made in the constructor
  static bool owned_available();               // all engine functions were found
  static asw_rollback *create_owned(int max_frames);
  static void destroy_owned(asw_rollback *instance);

  void save_backup(); // SaveBackup(): advance CurrentBackupDataIndex, snapshot the battle into that slot
  bool rollback();    // Rollback(): restore slot CurrentBackupDataIndex - RollbackFrame, invalidate newer slots
  bool slot_set(int index) const;
  void set_slot_flag(int index, bool set); // write a slot's bSet (Rollback() clears it on slots it considers newer)
  // Kill cached particles / return cached effect pawns. Netplay calls these on the game's instance after resimulating,
  // to drop whatever the resimulation did not reclaim.
  void clear_psc_cache();
  void clear_pawn_cache();

  FIELD(0x8, int, MaxBackupFrame);
  FIELD(0x10, char *, BackupData); // SLOT_SIZE-strided SBackupData array; each slot's first byte is bSet
  FIELD(0x20, int, CurrentBackupDataIndex);
  FIELD(0x28, RC::Unreal::uint64, ObjVectorBufferSize);
  FIELD(0x30, RC::Unreal::uint64, CharVectorBufferSize);
  FIELD(0x38, int, TotalRollbackFrames);
  FIELD(0x3C, int, TotalRollbackCount);
  FIELD(0x40, bool, bDoingRollbackProcess);
  FIELD(0x4A8, int, RollbackFrame);
  FIELD(0x4AC, int, InputSameFrames);
  FIELD(0x4B0, int, InputSkipFrames);
  FIELD(0x4B4, int, InputPredictionSkipFrames);
  FIELD(0x4B8, int, HalfFrames);
  FIELD(0x4BC, int, RemainingFastForwardFrames);
  FIELD(0x4C0, bool, SkippedHudDraw);
  FIELD(0x4C1, bool, InputMismatch);
  FIELD(0x4C2, bool, IsRollBackFinish);
  FIELD(0x4C3, bool, IsFastUpdateFinish);
  FIELD(0x4C4, bool, IsFastUpdateDoing);
  FIELD(0x4C5, bool, IsAppearAnimEnd);
  FIELD(0x4C6, bool, IsRestoreAndResim);
  FIELD(0x4C7, bool, bSaveLimitReached);
  FIELD(0x4C8, int, SavedFrameCountThisFrame);
};

// red::replay key stream read position (ReplayPeer::m_ReadHead). Keys are RLE: m_Cursor indexes the key array,
// m_Count is how far into that key's run we are, m_SolidPosition is the number of frames consumed.
struct replay_head {
  uint32_t cursor;
  uint32_t count;
  uint32_t solid_position;
};

// ReplayManager_Internal::m_Replaybuffer[6] (2 sides x 3 members), a static global in the exe
class replay_peer {
public:
  static constexpr int COUNT = 6;
  static constexpr size_t STRIDE = 0x28;
  enum OPERATION : int { OP_NONE = 0, OP_WRITE = 1, OP_READ_ONCE = 2, OP_READ_LOOP = 3, OP_NETWORK = 4, OP_NETWORK_ONESHOT = 5 };

  static replay_peer *get(int index); // nullptr if the global was not found

  FIELD(0x8, replay_head, ReadHead);
  FIELD(0x20, int, OperationType);

  bool is_reading() const { return OperationType == OP_READ_ONCE || OperationType == OP_READ_LOOP; }
};

// red::btl::CReplayManager (battle_Replay.h, REPLAY_GG4 == 1), the game's replay pause / step / speed state.
// Per tick: UpdateOnPreTick -> UpdatePauseState reads these to decide PC->SetPause, then UpdateBattle calls
// Update(), which clears StepPlay first and sets it again on the step button. So a StepPlay written after
// UpdateBattle returns lets exactly one frame through on the next tick, like pressing the replay step button.
class replay_manager {
public:
  FIELD(0x0, bool, Pause);
  FIELD(0x1, bool, StepPlay);
  FIELD(0x8, int, PlayScale); // <0 slow, >0 fast
  FIELD(0xC, int, SkipFrame); // slow motion: ticks left to hold before the next frame

  // UpdatePauseState's replay branch: (m_Pause || m_SkipFrame > 0) && !m_StepPlay. Before Update() runs in
  // UpdateBattle, StepPlay still holds the value UpdatePauseState saw, so this tells whether this tick simulates.
  bool holds_pause() const { return (Pause || SkipFrame > 0) && !StepPlay; }
};

class player_block {
  char pad[0x198];

public:
  FIELD(0x8, class asw_player*, entity);
  // Tension, 0..10000 (100%). Found with the F10 recorder (12 Dec 2026): +8/frame walking forward, -5000 per RC.
  FIELD(0x60, int, tension);
};

static_assert(sizeof(player_block) == 0x198);

enum BOM_EVENT {
  BOM_EVENT_ENTRY = 0,
  BOM_EVENT_ONLYDRAMA_BATTLE_SETUP = 1,
  BOM_EVENT_ARCADE_EVENT_SETUP = 2,
  BOM_EVENT_ARCADE_EVENT_FINISH = 3,
  BOM_EVENT_ENTRY_EVENT_SETUP = 4,
  BOM_EVENT_ENTRY_EVENT_FINISH = 5,
  BOM_EVENT_ENTRY_BG = 6,
  BOM_EVENT_ENTRY_CHARA = 7,
  BOM_EVENT_RESULT_CHARA = 8,
  BOM_EVENT_RESET = 9,
  BOM_EVENT_SET_KEY_FLAG = 10,
  BOM_EVENT_BATTLE_START = 11,
  BOM_EVENT_RESULT_SCREEN_SETUP_FOR_STORY = 12,
  BOM_EVENT_WIN_ACTION = 13,
  BOM_EVENT_MATCH_WIN_ACTION = 14,
  BOM_EVENT_MATCH_RESULT_WAIT = 15,
  BOM_EVENT_DECISION = 16,
  BOM_EVENT_BATTLE_START_CAMERA = 17,
  BOM_EVENT_REQUEST_FINISH_STOP = 18,
  BOM_EVENT_REQUEST_FINISH_CAMERA = 19,
  BOM_EVENT_ENTRY_SCREEN_CONTROL = 20,
  BOM_EVENT_WIN_SCREEN_CONTROL = 21,
  BOM_EVENT_RESET_REMATCH = 22,
  BOM_EVENT_MAIN_MEMBER_CHANGE = 23,
  BOM_EVENT_RESET_ON_MEMBER_CHANGE = 24,
  BOM_EVENT_MATCH_START_EFFECT = 25,
  BOM_EVENT_FINISH_SLOW = 26,
  BOM_EVENT_DESTRUCTION_FINISH_START = 27,
  BOM_EVENT_DRAMATIC_FINISH_START = 28,
  BOM_EVENT_SHENLONG_SYSTEM = 29,
  BOM_EVENT_RESULT_VOICE_COMMON = 30,
  BOM_EVENT_RESULT_VOICE_SPECIAL = 31,
  BOM_EVENT_STOP_RESULT_VOICE = 32,
  BOM_EVENT_DRAMATIC_FINISH_UI_AND_STOP = 33,
  BOM_EVENT_HUD_TUTORIAL_START = 34,
  BOM_EVENT_ENTRY_START = 35,
  BOM_EVENT_ADV_DISP_BATTLE = 36,
  BOM_EVENT_RANNYU_SAVER = 37,
  BOM_EVENT_BBS_EVENT_SETUP = 38,
  BOM_EVENT_BBS_EVENT_FINISH = 39,
  BOM_EVENT_ROUND_RESET_FOR_BG = 40,
  BOM_EVENT_INVALID = 41,
  BOM_EVENT_MAX = 42,
};

class asw_events {
public:
  struct event_info {
    BOM_EVENT type;
    long p0;
    long p1;
    long p2;
  };

  static asw_events *get();

  ARRAY_FIELD(0x8, event_info[10], events);
  FIELD(0xA8, unsigned long, event_count);
};

// BattleBGLocation: which stage box (area) the battle is in. Wall breaks move to another box; the stage blueprint
// shows/loads that box's background from level events, which rollback snapshots do not cover (see stage_sync.h).
// Offset from BattleBGLocation::ApplyRollbackData (RVA 0xBD99A0).
class battle_bg_location {
public:
  FIELD(0xA8, int, BoxIndex);
};

class asw_inputs {
public:
  unsigned short m_PreRecFlg; // 0x0
  unsigned short m_CurRecFlg; // 0x2
  unsigned short m_RecFlgList[30]; // 0x4
  unsigned short m_RecFlgTime[30]; // 0x40
  unsigned short m_CurIndex; // 0x7C
};
// the battle indexes engine->inputs with `imul rax, rcx, 0x7E` (RVA 0xBAF62C), index = side * 3 + team member
static_assert(sizeof(asw_inputs) == 0x7E);

// Used by the shared GG/BB/DBFZ engine code
class asw_engine {
public:
  static constexpr auto COORD_SCALE = .458f;

  static asw_engine *get();

  ARRAY_FIELD(0x0, player_block[2], players);
  FIELD(0x910, int, entity_count);
  ARRAY_FIELD(0xC80, class asw_entity* [107], entities);
  ARRAY_FIELD(0x3868, asw_inputs[6], inputs);
  FIELD(0x3E84, int, GameFrame);
  // Burst gauge per side, 0..15000, and its maximum. P1 confirmed (15000 -> 0 on burst); P2 is the next int.
  ARRAY_FIELD(0x14C8, int[2], burst);
  ARRAY_FIELD(0x1510, int[2], burst_max);
};

class asw_scene {
public:
  static asw_scene *get();

  // "delta" is the difference between input and output position
  // position gets written in place
  // position/angle can be null
  void camera_transform(SimpleFVector *delta, SimpleFVector *position, SimpleFVector *angle) const;
  void camera_transform(SimpleFVector *position, SimpleFVector *angle) const;

  // Battle camera, in 1/1000 of character position units. Found with the F10 recorder (12 Dec 2026): the centre is
  // always (left + right) / 2, the screen is 1280 wide outside zooms, and the centre stops at +-960 at the walls.
  // Characters outside [left, right] are pushed back in on the next frame.
  FIELD(0xA0, int, camera_left);
  FIELD(0xA4, int, camera_right);
  FIELD(0xA8, int, camera_center);
  FIELD(0xB4, int, camera_target); // where the camera is heading (the characters' midpoint, unclamped)
  // copies the camera update fills from the fields above about a frame later
  FIELD(0xE0, int, camera_center_prev);
  FIELD(0xEC, int, camera_left_prev);
  FIELD(0x120, int, camera_left_prev2);
  FIELD(0x124, int, camera_right_prev2);
  FIELD(0x12C, int, camera_center_prev2);
  // Stage bounds in camera units. Every stage seen is 3200 wide, but they sit at different world offsets
  // (-1600..1600, 1600..4800, 6400..9600 seen 12 Dec 2026), so positions only make sense relative to the stage centre.
  // Walls are at centre +-1515000 in position units.
  FIELD(0x134, int, stage_left);
  FIELD(0x138, int, stage_right);
  // These are read-only for the mod: move the camera with the game's reset routine (action_set.cpp), not by writing
  // them, or the on-screen camera stops following.
};

class asw_state {
public:
  static asw_state *get();

  // Round timer in frames remaining (5940 = 99 s); counts down 1 per frame. Found with the F10 recorder.
  FIELD(0xC, int, TimerFrames);
  FIELD(0x118, int, RoundCount);
};

// lower left corner is where things are drawn
//  ^+
//  |   +
//  o___>
// like normal coordinate plane
// 0, 0 is center of collision box at the bottom
class hitbox {
public:
  enum class box_type : int {
    hurt = 0,
    hit = 1,
    grab = 2, // Not used by the game
    followup_hit = 18,
  };

  box_type type;
  float x, y;
  float w, h;
};

enum class direction : int {
  right = 0,
  left = 1
};

class event_handler {
  char pad[0x58];

public:
  FIELD(0x0, char*, script);
  FIELD(0x8, char*, action_name);
  FIELD(0x28, int, trigger_value);
  FIELD(0x2C, int, trigger_value_2);
  FIELD(0x30, char*, label);
  FIELD(0x50, unsigned int, int_flag);
};

static_assert(sizeof(event_handler) == 0x58);

class atk_param {
  char pad[0x440];

public:
  FIELD(0x0, int, atk_type);
  FIELD(0x4, int, atk_level);
  FIELD(0x8, int, atk_level_clash);
  FIELD(0xC, int, damage);
  BIT_FIELD(0x18, 0x1, locks_target);
  FIELD(0x24, int*, hitstop_enemy_addition);
  FIELD(0x30, int, hitstop);
  FIELD(0x34, int, grab_wait_time);
  FIELD(0x38, int, guard_time);
  FIELD(0x12C, int, pushback);
  FIELD(0x130, int, fd_min_pushback);
  FIELD(0x134, int, guard_break_pushback);
  FIELD(0x138, int, hit_pushback);
  FIELD(0x13C, int, wall_pushback);
  FIELD(0x14C, int, stagger_time);
  FIELD(0x254, int, atk_level_guard);
  FIELD(0x258, int, risc);
  FIELD(0x25C, int, proration);
  FIELD(0x260, int, proration_rate_first);
  FIELD(0x264, int, proration_rate_once);
  FIELD(0x268, int, proration_first);
  FIELD(0x26C, int, proration_once);
  FIELD(0x270, int, chip_damage);
  FIELD(0x274, int, chip_damage_rate);
  FIELD(0x278, int, unburst_time);
  FIELD(0x304, int, guard_crush_time);
};

static_assert(sizeof(atk_param) == 0x440);

class atk_param_ex {
  char pad[0xC4];

public:
  FIELD(0x0, int, air_pushback_x);
  FIELD(0x4, int, air_pushback_y);
  FIELD(0x8, int, atk_gravity);
  FIELD(0x14, int, atk_hitstun);
  FIELD(0x18, int, atk_untech);
  FIELD(0x24, int, atk_knockdown_time);
  FIELD(0x30, int, atk_wallstick_time);
  FIELD(0x38, int, atk_roll_time);
  FIELD(0x3C, int, atk_slide_time);
  FIELD(0x48, int, atk_soft_knockdown);
};

static_assert(sizeof(atk_param_ex) == 0xC4);

class ActionReqInfo {
  char pad[0x50];

public:
  FIELD(0x44, int, skill_id);
};

enum SKILL_ACTIVE_FLAG {
  SAF_CHAIN = 1,
  SAF_FLEX_CHAIN = 16,
  SAF_PD_CHAIN = 32,
  SAF_CONDITION_READY = 64,
  SAF_REQUESTED = 128,
  SAF_LOW_ESTIMATION = 256,
  SAF_ARENDA_CHAIN = 512,
  SAF_ARENDA_FLEX_CHAIN = 1024,
  SAF_ARENDA_CHAIN_PD = 2048,
  SAF_BRENDA_CHAIN = 4096,
  SAF_BRENDA_FLEX_CHAIN = 8192,
  SAF_BRENDA_CHAIN_PD = 16384,
  SAF_CRENDA_CHAIN = 32768,
  SAF_CRENDA_FLEX_CHAIN = 65536,
  SAF_CRENDA_CHAIN_PD = 131072,
  SAF_REQUEST_RESERVE = -2147483648,
};

class MoveData {
  char pad[0x230];
public:
  ARRAY_FIELD(0x4, char[32], move_name); // m_SkillName (live names at +4; next name at +0x24)
  FIELD(0x1CC, SKILL_ACTIVE_FLAG, active_flag); // m_SkillActiveFlag

  const char *get_name() const { return &move_name[0]; }
};

class MoveDataCollection {
  char pad[0x1ABF8]; // extends through move_count; moves (180 * 0x230 = 0x189C0) come first

public:
  ARRAY_FIELD(0x0, MoveData[180], moves); // m_SkillInfo
  FIELD(0x1ABF6, uint16_t, move_count); // m_SkillInfoCount
};

class asw_entity {
public:
  FIELD(0x18, bool, active);
  FIELD(0x20, bool, is_player);
  FIELD(0x4C, unsigned char, player_index);
  // Character ID in roster order (Sol 0, Ky 1, Potemkin 5, Johnny 24, Ragna 34). Found with the F10 recorder:
  // constant per character, matched Potemkin/Johnny in a replay. The byte at 0x4F holds the same value.
  FIELD(0x4E, unsigned char, chara_id);
  FIELD(0x78, hitbox*, hitboxes);
  ARRAY_FIELD(0x114, int[19], box_counts);
  FIELD(0x114, int, hurtbox_count);
  FIELD(0x118, int, hitbox_count);
  FIELD(0x15C, int, followup_hitbox_count);
  BIT_FIELD(0x1B0, 0x4000000, cinematic_counter);
  BIT_FIELD(0x1B8, 0x20, self_attack_collision_disabled);
  FIELD(0x1CC, int, action_time);
  FIELD(0x1E8, int, act_reg_0);
  FIELD(0x288, int, hitstop);
  FIELD(0x2B4, int, ground_height);
  FIELD(0x2B8, asw_entity*, parent_ply);
  FIELD(0x2C0, asw_entity*, parent_obj);
  FIELD(0x2C8, asw_player*, opponent);
  FIELD(0x320, asw_entity*, attached);
  BIT_FIELD(0x398, 1, airborne);
  BIT_FIELD(0x398, 256, counterhit);
  BIT_FIELD(0x39C, 16, strike_invuln);
  BIT_FIELD(0x39C, 32, throw_invuln);
  BIT_FIELD(0x39C, 64, wakeup);
  BIT_FIELD(0x3A0, 32, landed_hit);
  FIELD(0x3AC, direction, facing);
  FIELD(0x3B0, int, pos_x);
  FIELD(0x3B4, int, pos_y);
  FIELD(0x3B8, int, pos_z);
  FIELD(0x3BC, int, angle_x);
  FIELD(0x3C0, int, angle_y);
  FIELD(0x3C4, int, angle_z);
  FIELD(0x3CC, int, scale_x);
  FIELD(0x3D0, int, scale_y);
  FIELD(0x3D4, int, scale_z);
  FIELD(0x4D0, int, vel_x);
  FIELD(0x4D4, int, vel_y);
  // Hit/block pushback. Found with the F10 recorder (12 Dec 2026): while in block/hitstun with vel_x 0 the character
  // still slides about 15x this value per frame, and it decays (-750, -645, -554, ...). Correlation 0.999.
  FIELD(0x4F4, int, pushback);
  FIELD(0x4D8, int, gravity);
  FIELD(0x510, int, pushbox_front_offset);
  FIELD(0x768, atk_param, atk_param_hit);
  FIELD(0x7A8, int, activation_range_x_max);
  FIELD(0x7AC, int, activation_range_y_max);
  FIELD(0x7B0, int, activation_range_x_min);
  FIELD(0x7B4, int, activation_range_y_min);
  FIELD(0x7B8, int, throw_range);
  FIELD(0xBA8, atk_param_ex, atk_param_ex_normal);
  FIELD(0xC6C, atk_param_ex, atk_param_ex_counter);
  FIELD(0xD50, atk_param, atk_param_defend);
  FIELD(0x1190, atk_param_ex, atk_param_ex_defend);
  FIELD(0x126C, int, throw_invuln_time);
  FIELD(0x1270, int, strike_invuln_time);
  // bbscript
  FIELD(0x12D8,bbscript::event_bitmask, event_handler_bitmask);
  FIELD(0x1328, char*, bbs_file);
  FIELD(0x1330, char*, script_base);
  FIELD(0x1338, char*, next_script_cmd);
  FIELD(0x1340, char*, first_script_cmd);

  ARRAY_FIELD(0x1348, char[32], sprite_name);
  FIELD(0x1368, int, sprite_duration);
  FIELD(0x1370, int, sprite_total_duration);
  //    FIELD(0x3740, int, sprite_changes);
  //    ARRAY_FIELD(0x13bc, event_handler[(size_t)bbscript::event_type::MAX], event_handlers);
  //    ARRAY_FIELD(0x37a4, char[20], state_name); // m_CurActionName (old: 0x3628, 0x118 offset)

  FIELD(0x3984, ActionReqInfo, action_info);
  FIELD(0x39D4,ActionReqInfo, action_info_reg);

  bool is_active() const;
  bool is_pushbox_active() const;
  bool is_strike_invuln() const;
  bool is_throw_invuln() const;
  int get_pos_x() const;
  int get_pos_y() const;
  int pushbox_width() const;
  int pushbox_height() const;
  int pushbox_bottom() const;
  void get_pushbox(int *left, int *top, int *right, int *bottom) const;

  const char *get_sprite_name() const { return &sprite_name[0]; }
  const char *get_BB_state() const;
};

enum PLAYER_ENABLE_FLAG : uint32_t {
  ENABLE_STANDING = 0x1,
  ENABLE_CROUCHING = 0x2,
  ENABLE_FORWARDWALK = 0x4,
  ENABLE_FORWARDDASH = 0x8,
  ENABLE_FORWARDCROUCHWALK = 0x10,
  ENABLE_BACKWALK = 0x20,
  ENABLE_BACKDASH = 0x40,
  ENABLE_BACKCROUCHWALK = 0x80,
  ENABLE_JUMP = 0x100,
  ENABLE_BARRIER_CANCEL = 0x200,
  ENABLE_AIRJUMP = 0x400,
  ENABLE_AIRFORWARDDASH = 0x800,
  ENABLE_NORMALATTACK = 0x1000,
  ENABLE_SPECIALATTACK = 0x2000,
  ENABLE_STANDTURN = 0x4000,
  ENABLE_DEAD = 0x8000,
  ENABLE_GUARD = 0x10000,
  ENABLE_AIRBACKDASH = 0x40000,
  ENABLE_CROUCHTURN = 0x80000,
  ENABLE_AIRTURN = 0x200000,
  ENABLE_ROMANCANCEL = 0x800000,
  ENABLE_NAMA_FAULT = 0x1000000,
  ENABLE_BARRIER = 0x2000000,
  ENABLE_LOCKREJECT = 0x4000000,
  ENABLE_AUTOLOCKREJECT = 0x8000000,
  ENABLE_DEMO = 0x10000000,
  ENABLE_PRE_GUARD = 0x20000000,
  ENABLE_AUTO_GUARD = 0x40000000,
  ENABLE_BURST = 0x80000000,
};

enum ID_CMNACT : uint32_t {
  ID_CmnActStand = 0x0,
  ID_CmnActStandTurn = 0x1,
  ID_CmnActStand2Crouch = 0x2,
  ID_CmnActCrouch = 0x3,
  ID_CmnActCrouchTurn = 0x4,
  ID_CmnActCrouch2Stand = 0x5,
  ID_CmnActJumpPre = 0x6,
  ID_CmnActJump = 0x7,
  ID_CmnActJumpLanding = 0x8,
  ID_CmnActLandingStiff = 0x9,
  ID_CmnActFWalk = 0xA,
  ID_CmnActBWalk = 0xB,
  ID_CmnActFDash = 0xC,
  ID_CmnActFDashStop = 0xD,
  ID_CmnActBDash = 0xE,
  ID_CmnActBDashStop = 0xF,
  ID_CmnActAirFDash = 0x10,
  ID_CmnActAirBDash = 0x11,
  ID_CmnActNokezoriHighLv1 = 0x12,
  ID_CmnActNokezoriHighLv2 = 0x13,
  ID_CmnActNokezoriHighLv3 = 0x14,
  ID_CmnActNokezoriHighLv4 = 0x15,
  ID_CmnActNokezoriHighLv5 = 0x16,
  ID_CmnActNokezoriLowLv1 = 0x17,
  ID_CmnActNokezoriLowLv2 = 0x18,
  ID_CmnActNokezoriLowLv3 = 0x19,
  ID_CmnActNokezoriLowLv4 = 0x1A,
  ID_CmnActNokezoriLowLv5 = 0x1B,
  ID_CmnActNokezoriCrouchLv1 = 0x1C,
  ID_CmnActNokezoriCrouchLv2 = 0x1D,
  ID_CmnActNokezoriCrouchLv3 = 0x1E,
  ID_CmnActNokezoriCrouchLv4 = 0x1F,
  ID_CmnActNokezoriCrouchLv5 = 0x20,
  ID_CmnActBDownUpper = 0x21,
  ID_CmnActBDownUpperEnd = 0x22,
  ID_CmnActBDownDown = 0x23,
  ID_CmnActBDownBound = 0x24,
  ID_CmnActBDownLoop = 0x25,
  ID_CmnActBDown2Stand = 0x26,
  ID_CmnActFDownUpper = 0x27,
  ID_CmnActFDownUpperEnd = 0x28,
  ID_CmnActFDownDown = 0x29,
  ID_CmnActFDownBound = 0x2A,
  ID_CmnActFDownLoop = 0x2B,
  ID_CmnActFDown2Stand = 0x2C,
  ID_CmnActVDownUpper = 0x2D,
  ID_CmnActVDownUpperEnd = 0x2E,
  ID_CmnActVDownDown = 0x2F,
  ID_CmnActVDownBound = 0x30,
  ID_CmnActVDownLoop = 0x31,
  ID_CmnActBlowoff = 0x32,
  ID_CmnActBlowoffUpper90 = 0x33,
  ID_CmnActBlowoffUpper60 = 0x34,
  ID_CmnActBlowoffUpper30 = 0x35,
  ID_CmnActBlowoffDown30 = 0x36,
  ID_CmnActBlowoffDown60 = 0x37,
  ID_CmnActBlowoffDown90 = 0x38,
  ID_CmnActKirimomiUpper = 0x39,
  ID_CmnActWallBound = 0x3A,
  ID_CmnActWallBoundDown = 0x3B,
  ID_CmnActWallHaritsuki = 0x3C,
  ID_CmnActWallHaritsukiLand = 0x3D,
  ID_CmnActWallHaritsukiGetUp = 0x3E,
  ID_CmnActJitabataLoop = 0x3F,
  ID_CmnActKizetsu = 0x40,
  ID_CmnActHizakuzure = 0x41,
  ID_CmnActKorogari = 0x42,
  ID_CmnActZSpin = 0x43,
  ID_CmnActFuttobiFinish = 0x44,
  ID_CmnActFuttobiBGTrans = 0x45,
  ID_CmnActUkemi = 0x46,
  ID_CmnActLandUkemi = 0x47,
  ID_CmnActVUkemi = 0x48,
  ID_CmnActFUkemi = 0x49,
  ID_CmnActBUkemi = 0x4A,
  ID_CmnActKirimomiLand = 0x4B,
  ID_CmnActKirimomiLandEnd = 0x4C,
  ID_CmnActSlideDown = 0x4D,
  ID_CmnActRushFinishDown = 0x4E,
  ID_CmnActKirimomiVert = 0x4F,
  ID_CmnActKirimomiVertEnd = 0x50,
  ID_CmnActKirimomiSide = 0x51,
  ID_CmnActMidGuardPre = 0x52,
  ID_CmnActMidGuardLoop = 0x53,
  ID_CmnActMidGuardEnd = 0x54,
  ID_CmnActHighGuardPre = 0x55,
  ID_CmnActHighGuardLoop = 0x56,
  ID_CmnActHighGuardEnd = 0x57,
  ID_CmnActCrouchGuardPre = 0x58,
  ID_CmnActCrouchGuardLoop = 0x59,
  ID_CmnActCrouchGuardEnd = 0x5A,
  ID_CmnActAirGuardPre = 0x5B,
  ID_CmnActAirGuardLoop = 0x5C,
  ID_CmnActAirGuardEnd = 0x5D,
  ID_CmnActHajikareStand = 0x5E,
  ID_CmnActHajikareCrouch = 0x5F,
  ID_CmnActHajikareAir = 0x60,
  ID_CmnActAirTurn = 0x61,
  ID_CmnActLockWait = 0x62,
  ID_CmnActLockReject = 0x63,
  ID_CmnActAirLockWait = 0x64,
  ID_CmnActAirLockReject = 0x65,
  ID_CmnActItemUse = 0x66,
  ID_CmnActBurst = 0x67,
  ID_CmnActRomanCancel = 0x68,
  ID_CmnActEntry = 0x69,
  ID_CmnActRoundWin = 0x6A,
  ID_CmnActMatchWin = 0x6B,
  ID_CmnActLose = 0x6C,
  ID_CmnActResultWin = 0x6D,
  ID_CmnActResultLose = 0x6E,
  ID_CmnActEntryWait = 0x6F,
  ID_CmnActSubEntry = 0x70,
  ID_CmnActSpecialFinishWait = 0x71,
  ID_CmnActExDamage = 0x72,
  ID_CmnActExDamageLand = 0x73,
  ID_CmnActHide = 0x74,
  ID_CmnActChangeEnter = 0x75,
  ID_CmnActChangeEnterCutscene = 0x76,
  ID_CmnActChangeEnterCutsceneRecv = 0x77,
  ID_CmnActChangeEnterAttack = 0x78,
  ID_CmnActChangeEnterStiff = 0x79,
  ID_CmnActChangeLeave = 0x7A,
  ID_CmnActEnterAfterDestruction = 0x7B,
  ID_CmnActEnterAfterBGTransLeftIn = 0x7C,
  ID_CmnActEnterAfterBGTransRightIn = 0x7D,
  ID_CmnActRushStart = 0x7E,
  ID_CmnActRushRush = 0x7F,
  ID_CmnActRushFinish = 0x80,
  ID_CmnActRushFinishChaseLand = 0x81,
  ID_CmnActRushFinishChaseAir = 0x82,
  ID_CmnActRushFinishChaseEnd = 0x83,
  ID_CmnActRushFinishChange = 0x84,
  ID_CmnActRushSousai = 0x85,
  ID_CmnActRushSousaiPrimary = 0x86,
  ID_CmnActHomingDash = 0x87,
  ID_CmnActHomingDashCurve = 0x88,
  ID_CmnActHomingDashBrake = 0x89,
  ID_CmnActMikiwameMove = 0x8A,
  ID_CmnActShotHajiki = 0x8B,
  ID_CmnActGuardCancelAttack = 0x8C,
  ID_CmnActLimitBurst = 0x8D,
  ID_CmnActSparkingBurst = 0x8E,
  ID_CmnActRushRejectWait = 0x8F,
  ID_CmnActRushFinishDamage = 0x90,
  ID_CmnActQuickDown = 0x91,
  ID_CmnActQuickDown2Stand = 0x92,
  ID_CmnActNokezoriBottomLv1 = 0x93,
  ID_CmnActNokezoriBottomLv2 = 0x94,
  ID_CmnActNokezoriBottomLv3 = 0x95,
  ID_CmnActNokezoriBottomLv4 = 0x96,
  ID_CmnActNokezoriBottomLv5 = 0x97,
  ID_CmnActFloatDamage = 0x98,
  ID_CmnActEntryToStand1P = 0x99,
  ID_CmnActEntryToStand2P = 0x9A,
  ID_CmnActGuardLanding = 0x9B,
  ID_CmnAct_NUM = 0x9C,
  ID_CmnAct_NULL = 0xFFFFFFFF,
};

enum PLATTACK_FLAG {
  PLATK_CHAINCANCEL = 1,
  PLATK_FLEXCANCEL = 2,
  PLATK_SPECIALCANCEL = 4,
  PLATK_JUMPCANCEL = 8,
  PLATK_SPECIALCANCEL_PD = 16,
  PLATK_JUMPCANCEL_PD = 32,
  PLATK_DASHCANCEL = 64,
  PLATK_DASHCANCEL_PD = 128,
  PLATK_FLEXCANCEL_NEXT = 256,
  PLATK_ULTIMATECANCEL = 512,
  PLATK_ULTIMATECANCEL_PD = 1024,
  PLATK_TENSION_PENALTY = 2048,
  PLATK_AIRDASHCANCEL = 4096,
  PLATK_AIRBDASHCANCEL = 8192,
  PLATK_FLG_21 = 2097152,
  PLATK_ULTIMATECHANGE_CANCEL = 4194304,
  PLATK_ULTIMATECHANGE_CANCEL_PD = 8388608,
  PLATK_MIKIWAMEMOVE_CANCEL = 16777216,
  PLATK_MIKIWAMEMOVE_CANCEL_PD = 33554432,
  PLATK_A_RENDA_CANCEL_DISABLE = 67108864,
  PLATK_B_RENDA_CANCEL_DISABLE = 134217728,
  PLATK_C_RENDA_CANCEL_DISABLE = 268435456,
  PLATK_GUARDCANCEL = 536870912,
  PLATK_ULTIMATESKILL = 1073741824,
  PLATK_ULTIMATECHANGESKILL = -2147483648,
};

class asw_player : public asw_entity {

public:
  // Health, 0..420. Found with the F10 recorder (12 Dec 2026): drops on every hit, chip on block.
  FIELD(0x12A4, int, hp);
  // RISC gauge, max 12800. Found with the F10 recorder (12 Dec 2026): +400..1400 per blocked hit, decays ~960/s,
  // -2500 when hit; seen negative after hits in matches.
  FIELD(0xCAF4, int, risc);
  FIELD(0x6370, int, enable_flag);
  FIELD(0x636C, int, attack_flag);
  FIELD(0x6390, int, blockstun);
  FIELD(0x9B58, int, hitstun); // not pure hitstun: holds ~8000-10000 while idle/blocking; prefer is_in_hitstun()

  FIELD(0x9C28, int, pushboxYUpperAir);
  FIELD(0x9C2C, int, pushboxYLowerAir);

  FIELD(0xC55C, ID_CMNACT, cur_cmn_action_id);
  FIELD(0xD298, int, slowdown_timer);
  FIELD(0x109A0, MoveDataCollection, move_datas);

  FIELD(0x103F0, int, afro); // m_IsAfro
  FIELD(0x10428, int, afroW);
  FIELD(0x1042C, int, afroH);

  int calc_advantage();
  bool is_in_hitstun() const;
  bool is_in_blockstun() const;
  bool can_act() const;
  bool is_down_bound() const;
  bool is_quick_down_1() const;
  bool is_quick_down_2() const;
  bool is_down_loop() const;
  bool is_down_2_stand() const;
  bool is_knockdown() const;
  bool is_roll() const;
  bool is_stagger() const;
  bool is_guard_crush() const;
  bool is_stunned() const;
  bool is_jump_recovery() const;
  bool is_stance_idle() const;
  bool is_fdash() const;
  bool is_move(std::string_view moveId) const;

  MoveData *get_current_move() const;

  bool can_whiff_cancel() const { return attack_flag & PLATK_FLEXCANCEL; }
  bool can_gatling_cancel() const { return (attack_flag & PLATK_CHAINCANCEL) && landed_hit; }
};

extern UWorld** GWorld;

// current game mode, or GAME_MODE_INVALID before the world / game instance exist
GAME_MODE getGameMode();

// the current battle's HUD (AREDGameState_Battle::GetHUD), read fresh; nullptr outside a battle world.
// compare against, don't cache: the game can recreate it.
AREDHUD_Battle* getBattleHUD();
