#include "action_set.h"

#include "arcsys.h"
#include "sigscan.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <UnrealDef.hpp>

#include <array>
#include <cstring>
#include <exception>
#include <filesystem>
#include <format>
#include <fstream>
#include <map>
#include <sstream>
#include <vector>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;

namespace {

constexpr int ACTION_CHANGE_VTABLE_SLOT = 14;
constexpr size_t ACTION_NAME_SIZE = 32;

using action_change_t = void (*)(asw_player *player, const char *name32);
action_change_t action_change = nullptr;

using script_step_t = void (*)(asw_player *player);
script_step_t script_step = nullptr;

// What the game does right after looking up a requested action's script (inside the script step, RVA 0xC7804D):
//   next_script_cmd = <script>; register_request(obj, true); next_script_cmd = run_to_sprite(obj, next_script_cmd)
// The action-change method alone only sets first_script_cmd, leaving the script cursor in the old action, so the new
// action's script never runs (found 12 Dec 2026: the rebuilt characters kept their state name but never animated).
using register_request_t = void (*)(asw_player *player, bool flag); // RVA 0xC4F160
register_request_t register_request = nullptr;
using run_to_sprite_t = char *(*)(asw_player *player, char *script); // RVA 0xC55F30
run_to_sprite_t run_to_sprite = nullptr;

// The game's own "put the camera here" routine (RVA 0xBD0650; the round start calls it with (scene, 0, 0)).
// It centres the camera at stage middle + x, sets the edges, copies and zoom, and snaps the on-screen camera
// (the sub-object at scene+0x50) to it. Writing the camera fields directly (tried 12 Dec 2026) moved the game's
// camera but left the on-screen one behind for good.
using camera_reset_t = void (*)(asw_scene *scene, int x, int y);
camera_reset_t camera_reset = nullptr;

// The game's simple action request: clears any pending request and queues `name` (RVA 0xC47840)
using request_action_t = bool (*)(asw_player *player, const char *name32);
request_action_t request_action = nullptr;

// rebuilt characters watched by afterFrame
struct Watch {
  asw_player *player = nullptr;
  char state[32] = {};
  int frames = 0;
};
Watch watches[2];

// Recorded inputs for both characters, played from the rebuilt start frame (indexed by GameFrame, like dummy_script)
struct Playback {
  bool active = false;
  bool rebuilt = false;           // a rebuild happened in this battle (framesSinceRebuild)
  int start_frame = 0;            // GameFrame that gets inputs[0]
  int map0 = 0;                   // loaded side that plays spec side 0
  std::vector<std::array<uint16_t, 2>> inputs; // per frame, per spec side
  bool relative = false;          // inputs are facing-relative
  std::array<int, 2> live_from{INT_MAX, INT_MAX}; // per spec side: hand over to the game's input from this frame
} playback;
using actionset::MAX_MOVE_BACK;
constexpr int PLAY_PAST_TAG = 60;  // keep playing both sides this long after the tagged frame (comparison only)
constexpr int WATCH_FRAMES = 600;
constexpr int OPCODE_END_STATE = 1;

constexpr int MAX_STEP_FRAMES = 600;

std::wstring widen(const std::string &s) { return std::wstring(s.begin(), s.end()); }

} // namespace

bool actionset::init() {
  try {
    // prologue of the action-change method: saves rbx/rbp, 0x50 frame, stack cookie, then rbp = name, rbx = this
    action_change = reinterpret_cast<action_change_t>(sigscan::get().scan(
        "\x48\x89\x5C\x24\x18\x48\x89\x6C\x24\x20\x56\x57\x41\x56\x48\x83\xEC\x50\x48\x8B\x05\x00\x00\x00\x00\x48\x33\xC4\x48\x89\x44\x24\x40\x48\x8B\x05\x00\x00\x00\x00\x45\x33\xF6\x48\x8B\xEA\x48\x8B\xD9",
        "xxxxxxxxxxxxxxxxxxxxx????xxxxxxxxxxx????xxxxxxxxx"));
    // one-frame script step: 0xA0 frame, stack cookie, rax = this->next_script_cmd (+0x1338), compare opcode with 1
    script_step = reinterpret_cast<script_step_t>(sigscan::get().scan(
        "\x40\x53\x57\x41\x54\x48\x81\xEC\xA0\x00\x00\x00\x48\x8B\x05\x00\x00\x00\x00\x48\x33\xC4\x48\x89\x84\x24\x80\x00\x00\x00\x48\x8B\x81\x38\x13\x00\x00\x48\x8B\xD9\x8B\x38\x83\xFF\x01",
        "xxxxxxxxxxxxxxx????xxxxxxxxxxxxxxxxxxxxxxxxxx"));
    register_request = reinterpret_cast<register_request_t>(sigscan::get().scan(
        "\x40\x53\x48\x83\xEC\x20\x48\x8B\xD9\x84\xD2\x74\x46\x0F\x10\x81\x84\x39\x00\x00\x0F\x10\x89\x94\x39\x00\x00\x0F",
        "xxxxxxxxxxxxxxxxxxxxxxxxxxxx"));
    run_to_sprite = reinterpret_cast<run_to_sprite_t>(sigscan::get().scan(
        "\x48\x89\x5C\x24\x10\x48\x89\x6C\x24\x18\x48\x89\x74\x24\x20\x57\x41\x54\x41\x55\x41\x56\x41\x57\x48\x83\xEC\x30\x83\xA1\x08\x51\x00\x00\xE1\x4C\x8D\x3D\x66\xB9\xB9\x02",
        "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx????"));
    request_action = reinterpret_cast<request_action_t>(sigscan::get().scan(
        "\x48\x89\x5C\x24\x10\x57\x48\x83\xEC\x70\x48\x8B\x05\xD7\xBD\xE6\x03\x48\x33\xC4\x48\x89\x44\x24\x60\x48\x8B\xDA\x48\x8B\xF9\x48\x8D\x15\xBA\x8C\xA7\x02\x41\xB8\x20\x00\x00\x00",
        "xxxxxxxxxxxxx????xxxxxxxxxxxxxxxxxx????xxxxx"));
    camera_reset = reinterpret_cast<camera_reset_t>(sigscan::get().scan(
        "\x8B\x81\x38\x01\x00\x00\x4C\x8B\xD1\x03\x81\x34\x01\x00\x00\x44\x8B\xCA\x99\x44\x89\x81\x30\x01\x00\x00",
        "xxxxxxxxxxxxxxxxxxxxxxxxxx"));
  } catch (const std::exception &) {
    action_change = nullptr;
    script_step = nullptr;
    register_request = nullptr;
    run_to_sprite = nullptr;
    camera_reset = nullptr;
    request_action = nullptr;
    send<LogLevel::Warning>(STR("[actionset] action-change / script-step signature not found, method D disabled\n"));
    return false;
  }
  send<LogLevel::Verbose>(STR("[actionset] ready\n"));
  return true;
}

bool actionset::available() {
  return action_change && script_step && register_request && run_to_sprite && camera_reset && request_action;
}

bool actionset::step(asw_player *player) {
  if (!script_step || !player) return false;
  script_step(player);
  int next = player->action_time + 1; // non-const: FIELD setters take T&
  player->action_time = next;
  return true;
}

bool actionset::setAction(asw_player *player, const char *action_name, int action_time) {
  if (!register_request || !run_to_sprite || !change(player, action_name)) return false;

  // start the new script the way the game's request path does
  char *script = player->first_script_cmd;
  player->next_script_cmd = script;
  register_request(player, true);
  char *cursor = run_to_sprite(player, player->next_script_cmd);
  player->next_script_cmd = cursor;

  // that is the action's first frame (the recorder shows action_time 1 there); step the rest of the way
  int one = 1;
  player->action_time = one;
  if (action_time > MAX_STEP_FRAMES) action_time = MAX_STEP_FRAMES;
  for (int i = 1; i < action_time; ++i) step(player);
  return true;
}

bool actionset::change(asw_player *player, const char *action_name) {
  if (!action_change || !player || !action_name) return false;
  const size_t len = strnlen(action_name, ACTION_NAME_SIZE);
  if (len == 0 || len >= ACTION_NAME_SIZE) return false;

  // only call it through the slot the game itself uses for this object
  void **vtable = *reinterpret_cast<void ***>(player);
  if (vtable[ACTION_CHANGE_VTABLE_SLOT] != reinterpret_cast<void *>(action_change)) {
    send<LogLevel::Warning>(STR("[actionset] player vtable slot {} is not the action-change method, refusing\n"), ACTION_CHANGE_VTABLE_SLOT);
    return false;
  }

  char name[ACTION_NAME_SIZE] = {};
  std::memcpy(name, action_name, len);
  action_change(player, name);
  return true;
}

std::wstring actionset::debugFromFile() {
  if (!available()) return L"Action change unavailable on this game version (see UE4SS.log)";
  auto *engine = asw_engine::get();
  if (!engine) return L"No battle";

  const std::filesystem::path dir = std::filesystem::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_dumps";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const auto path = dir / "action_test.txt";
  if (!std::filesystem::exists(path)) {
    std::ofstream(path) << "1 CmnActFDownLoop\n";
  }

  std::ifstream f(path);
  int side = -1;
  std::string name;
  f >> side >> name;
  if ((side != 0 && side != 1) || name.empty()) return L"action_test.txt should read: <0|1> <ActionName>";

  auto *player = engine->players[side].entity;
  const char *before = player ? player->get_BB_state() : nullptr;
  const std::string before_name = before ? std::string(before, strnlen(before, ACTION_NAME_SIZE)) : std::string();
  if (!change(player, name.c_str())) return std::format(L"P{}: could not change to {}", side + 1, widen(name));

  const char *after = player->get_BB_state();
  const std::string after_name = after ? std::string(after, strnlen(after, ACTION_NAME_SIZE)) : std::string();
  send<LogLevel::Verbose>(STR("[actionset] P{}: {} -> {} (state now {})\n"), side + 1, widen(before_name), widen(name), widen(after_name));
  return std::format(L"P{}: {} -> {}", side + 1, widen(before_name), widen(after_name));
}

namespace {

constexpr int CAMERA_HALF_WIDTH = 640; // camera units (1/1000 of position units)
constexpr int CAMERA_CENTER_LIMIT = 960;

using SideRow = actionset::SideState;
using Camera = actionset::CameraState;

std::vector<std::string> splitCsv(const std::string &line) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : line) {
    if (c == ',') {
      out.push_back(cur);
      cur.clear();
    } else if (c != '\r') {
      cur += c;
    }
  }
  out.push_back(cur);
  return out;
}

int toInt(const std::string &s) {
  try {
    return s.empty() ? 0 : std::stoi(s, nullptr, 0);
  } catch (...) {
    return 0;
  }
}

struct Row {
  int row = -1;
  int round = 0;
  std::array<SideRow, 2> side;
  Camera camera;
};

// Reactions can be rebuilt partway through: they are timers the game counts down (blockstun, hitstun, knockdowns,
// get-ups matched the replay frame for frame, 12 Dec 2026). A character's own actions (attacks, specials, dashes,
// jumps, landing recovery, burst, RC) cannot: started partway they never end. So a rebuild starts at a frame where
// neither character is partway through their own action, and the recorded inputs play the rest.
// A start frame is never in the air: nothing a character does in the air (jump, air dash, air move, air block, air
// hitstun, launch) is restored reliably by setting it directly, so the start moves back until both are on the ground.
} // namespace

bool actionset::rebuildable(const SideState &s) {
  if (s.pos_y > 0) return false;
  if (s.in_hitstun || s.in_blockstun) return true;
  if (s.state.rfind("CmnAct", 0) == 0) {
    static const char *reactions[] = {"Down", "Bound", "2Stand", "Nokezori", "Guard", "Hajikare", "Ukemi", "Blow", "Kirimomi"};
    for (const char *r : reactions) {
      if (s.state.find(r) != std::string::npos) return true;
    }
  }
  // grounded and able to act, and not landing from a jump or dashing (those still carry the movement they started with)
  if (!s.can_act) return false;
  for (const char *own : {"Jump", "Landing", "Dash"}) {
    if (s.state.find(own) != std::string::npos) return false;
  }
  return true;
}

namespace {

// Input history at the start frame, from the raw capture recorded with the CSV (raw_<time>.bin, framedump.h).
// Without it the game's command recognition starts empty: a special whose motion was entered before the start frame
// comes out as a plain button press (found 12 Dec 2026: Sol's air Bandit Bringer replayed as air 5B). The history is
// asw_engine::inputs (plain data, no addresses; its first word is the current RECFLG on every captured frame).
constexpr size_t ANALYZER_OFFSET = 0x3868;     // asw_engine: asw_inputs[6], side * 3 + member
constexpr size_t ANALYZER_SIZE = 0x7E;

struct RawState {
  std::vector<uint8_t> engine;
};

// replay the delta-encoded raw capture up to `row` (its csv_row); false if the file or row is missing
bool readRawState(const std::filesystem::path &path, int row, RawState &out) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return false;
  char magic[8];
  f.read(magic, 8);
  if (!f || std::memcmp(magic, "SFVRAW1", 7) != 0) return false;
  uint32_t count = 0;
  f.read(reinterpret_cast<char *>(&count), 4);
  struct Region { uint8_t id; uint32_t size; std::vector<uint8_t> *data; };
  std::vector<Region> regions;
  for (uint32_t i = 0; i < count; ++i) {
    Region r{};
    char name[32];
    f.read(reinterpret_cast<char *>(&r.id), 1);
    f.read(reinterpret_cast<char *>(&r.size), 4);
    f.read(name, 32);
    name[31] = 0;
    const std::string n(name);
    if (n == "engine") r.data = &out.engine;
    if (r.data) r.data->assign(r.size, 0);
    regions.push_back(r);
  }
  while (f) {
    uint32_t rec_magic = 0, csv_row = 0;
    int32_t frame = 0;
    f.read(reinterpret_cast<char *>(&rec_magic), 4);
    f.read(reinterpret_cast<char *>(&frame), 4);
    f.read(reinterpret_cast<char *>(&csv_row), 4);
    if (!f || rec_magic != 0x52465246) return false;
    for (auto &r : regions) {
      uint8_t id = 0, ok = 0;
      uint32_t changes = 0;
      f.read(reinterpret_cast<char *>(&id), 1);
      f.read(reinterpret_cast<char *>(&ok), 1);
      f.read(reinterpret_cast<char *>(&changes), 4);
      for (uint32_t c = 0; c < changes; ++c) {
        uint32_t off = 0, value = 0;
        f.read(reinterpret_cast<char *>(&off), 4);
        f.read(reinterpret_cast<char *>(&value), 4);
        if (r.data && off + 4 <= r.data->size()) std::memcpy(r.data->data() + off, &value, 4);
      }
    }
    if (static_cast<int>(csv_row) == row) return true;
  }
  return false;
}

// read every row of a recorder CSV; false with a message if the file is unusable
bool readRows(const std::filesystem::path &path, std::vector<Row> &out, std::wstring &error) {
  std::ifstream f(path);
  if (!f) {
    error = L"Could not open " + path.filename().wstring();
    return false;
  }
  std::string line;
  std::getline(f, line);
  const auto header = splitCsv(line);
  std::map<std::string, size_t> col;
  for (size_t i = 0; i < header.size(); ++i) col[header[i]] = i;
  if (!col.count("row") || !col.count("p1_state")) {
    error = L"Not a recorder CSV: " + path.filename().wstring();
    return false;
  }
  while (std::getline(f, line)) {
    const auto v = splitCsv(line);
    if (v.size() < header.size()) continue;
    out.emplace_back();
    Row &r = out.back();
    r.row = toInt(v[col["row"]]);
    r.round = col.count("round") ? toInt(v[col["round"]]) : 0;
    Camera &camera = r.camera;
    // recordings from 12 Dec 2026 18:45 on carry the camera; older ones don't
    if (col.count("cam_center") && !v[col["cam_center"]].empty()) {
      camera.recorded = true;
      camera.center = toInt(v[col["cam_center"]]);
      camera.left = toInt(v[col["cam_left"]]);
      camera.right = toInt(v[col["cam_right"]]);
    }
    // recordings from 12 Dec 2026 19:25 on carry the stage bounds; older ones are assumed to be on a centred stage
    if (col.count("stage_left") && !v[col["stage_left"]].empty()) {
      camera.stage_recorded = true;
      camera.stage_mid = (toInt(v[col["stage_left"]]) + toInt(v[col["stage_right"]])) / 2;
    }
    for (int side = 0; side < 2; ++side) {
      const std::string p = side == 0 ? "p1_" : "p2_";
      auto get = [&](const char *name) -> std::string {
        auto it = col.find(p + name);
        return it == col.end() ? std::string() : v[it->second];
      };
      auto &s = r.side[side];
      s.chara = toInt(get("chara_id"));
      s.state = get("state");
      s.input = toInt(get("input"));
      s.can_act = toInt(get("can_act")) != 0;
      s.action_time = toInt(get("action_time"));
      s.pos_x = toInt(get("pos_x"));
      s.pos_y = toInt(get("pos_y"));
      s.vel_x = toInt(get("vel_x"));
      s.vel_y = toInt(get("vel_y"));
      // recordings from 12 Dec 2026 19:15 on carry pushback; without it, block/hitstun slides come out short
      s.has_pushback = col.count(p + "pushback") != 0;
      s.pushback = toInt(get("pushback"));
      s.facing = toInt(get("facing"));
      s.hp = toInt(get("hp"));
      s.tension = toInt(get("tension"));
      s.burst = toInt(get("burst"));
      s.risc = toInt(get("risc"));
      s.blockstun = toInt(get("blockstun"));
      s.in_blockstun = toInt(get("in_blockstun")) != 0;
      s.hitstun = toInt(get("hitstun"));
      if (col.count(p + "enable_flag") && col.count(p + "attack_flag")) {
        try {
          s.enable_flag = static_cast<unsigned>(std::stoul(get("enable_flag"), nullptr, 0));
          s.attack_flag = static_cast<unsigned>(std::stoul(get("attack_flag"), nullptr, 0));
          s.has_enable = true;
        } catch (...) {
          s.has_enable = false;
        }
      }
      s.has_flags = col.count(p + "flags1b4") != 0;
      if (s.has_flags) {
        const char *names[5] = {"flags1b4", "flags1b8", "flags1c8", "flags398", "flags3a0"};
        for (int i = 0; i < 5; ++i) {
          try {
            s.flags[i] = static_cast<unsigned>(std::stoul(get(names[i]), nullptr, 0));
          } catch (...) {
            s.has_flags = false; // an empty or broken cell: leave the flags as the script steps set them
          }
        }
      }
      s.in_hitstun = toInt(get("in_hitstun")) != 0;
    }
  }
  if (out.empty()) {
    error = L"No rows in " + path.filename().wstring();
    return false;
  }
  return true;
}

void applySide(asw_engine *engine, int side, const SideRow &s) {
  asw_player *p = engine->players[side].entity;
  if (!s.state.empty()) actionset::setAction(p, s.state.c_str(), s.action_time);

  // plain values last: the script steps above may have touched velocity
  int pos_x = s.pos_x, pos_y = s.pos_y, vel_x = s.vel_x, vel_y = s.vel_y, hp = s.hp, risc = s.risc;
  direction facing = s.facing ? direction::left : direction::right;
  p->pos_x = pos_x;
  p->pos_y = pos_y;
  p->vel_x = vel_x;
  p->vel_y = vel_y;
  if (s.has_pushback) {
    int pushback = s.pushback;
    p->pushback = pushback;
  }
  p->facing = facing;
  p->hp = hp;
  p->risc = risc;
  if (s.in_blockstun) {
    int blockstun = s.blockstun;
    p->blockstun = blockstun;
  }
  // Action-state flags, written after the script steps (which set some of them, but not all: without these the rebuilt
  // action never ends and frame advantage counts up forever)
  if (s.has_flags) {
    auto *raw = reinterpret_cast<char *>(p);
    const int offsets[5] = {0x1B4, 0x1B8, 0x1C8, 0x398, 0x3A0};
    for (int i = 0; i < 5; ++i) *reinterpret_cast<unsigned *>(raw + offsets[i]) = s.flags[i];
  }
  if (s.has_enable) {
    int enable = static_cast<int>(s.enable_flag), attack = static_cast<int>(s.attack_flag); // non-const: FIELD setters take T&
    p->enable_flag = enable;
    p->attack_flag = attack;
  }
  // the raw hitstun field is only meaningful while in hitstun (it counts down 15, 14, ... during knockback actions;
  // outside them it holds unrelated large values), so only write it then
  if (s.in_hitstun) {
    int hitstun = s.hitstun;
    p->hitstun = hitstun;
  }
  int tension = s.tension, burst = s.burst;
  engine->players[side].tension = tension;
  engine->burst[side] = burst;
}

// Put the camera where the row had it, so nobody is outside the screen and pushed back in on the next frame.
// Without a recorded camera: centre on the characters' midpoint, clamped at the walls (the real camera lags a little).
// rows' positions are already shifted onto the current stage (see rebuildFromFile); the recorded camera is shifted here
void applyCamera(const Camera &recorded, const std::array<SideRow, 2> &rows, int stage_shift) {
  auto *scene = asw_scene::get();
  if (!scene) return;
  Camera cam = recorded;
  cam.center += stage_shift;
  cam.left += stage_shift;
  cam.right += stage_shift;
  if (!cam.recorded) {
    const long long mid = (static_cast<long long>(rows[0].pos_x) + rows[1].pos_x) / 2;
    int center = static_cast<int>(mid / 1000);
    const int stage_mid = (scene->stage_left + scene->stage_right) / 2;
    if (center > stage_mid + CAMERA_CENTER_LIMIT) center = stage_mid + CAMERA_CENTER_LIMIT;
    if (center < stage_mid - CAMERA_CENTER_LIMIT) center = stage_mid - CAMERA_CENTER_LIMIT;
    cam.center = center;
    cam.left = center - CAMERA_HALF_WIDTH;
    cam.right = center + CAMERA_HALF_WIDTH;
  }
  // the routine takes x relative to the stage middle
  const int stage_mid = (scene->stage_left + scene->stage_right) / 2;
  camera_reset(scene, cam.center - stage_mid, 0);
}

} // namespace

std::wstring actionset::rebuildFromFile() {
  if (!available()) return L"Method D unavailable on this game version (see UE4SS.log)";
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";

  const std::filesystem::path dir = std::filesystem::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_dumps";
  const auto cfg = dir / "rebuild.txt";
  if (!std::filesystem::exists(cfg)) {
    // start from the newest recording, so the file is usable as created
    std::filesystem::path newest;
    std::filesystem::file_time_type newest_time{};
    std::error_code ec;
    for (const auto &entry : std::filesystem::directory_iterator(dir, ec)) {
      const auto name = entry.path().filename().string();
      if (name.rfind("dump_", 0) != 0 || entry.path().extension() != ".csv") continue;
      const auto t = entry.last_write_time(ec);
      if (newest.empty() || t > newest_time) {
        newest = entry.path();
        newest_time = t;
      }
    }
    if (newest.empty()) return L"No recordings yet: record one with F10, then press K again";
    std::ofstream(cfg) << newest.filename().string() << " 0\n";
    return std::format(L"Created rebuild.txt ({} row 0): edit the row number, then press K", newest.filename().wstring());
  }
  std::ifstream f(cfg);
  std::string file;
  int row = -1;
  f >> file >> row;
  if (file.empty() || row < 0) return L"rebuild.txt should read: <dump csv name> <row>, e.g. dump_20261212_172740.csv 942";
  if (file.find("YYYY") != std::string::npos) {
    return L"rebuild.txt still has the example line: replace it with a real dump name and row, e.g. dump_20261212_172740.csv 942";
  }

  std::vector<Row> all;
  std::wstring error;
  if (!readRows(dir / file, all, error)) return error;
  size_t tagged = all.size();
  for (size_t i = 0; i < all.size(); ++i) {
    if (all[i].row == row) {
      tagged = i;
      break;
    }
  }
  if (tagged == all.size()) return std::format(L"Row {} not found in {}", row, widen(file));

  // move the start back to the latest frame (same round, within MAX_MOVE_BACK) where neither character is partway
  // through their own action; the recorded inputs replay everything from there to the tagged frame
  size_t start = tagged;
  while (true) {
    const Row &r = all[start];
    if (rebuildable(r.side[0]) && rebuildable(r.side[1])) break;
    if (start == 0 || tagged - start >= MAX_MOVE_BACK || all[start - 1].round != all[tagged].round) {
      return std::format(L"Row {}: no frame in the last {} where both characters could be rebuilt", row, tagged - start);
    }
    --start;
  }
  RebuildSpec spec;
  spec.side = all[start].side;
  spec.camera = all[start].camera;
  spec.label = widen(file) + L" row " + std::to_wstring(row);

  // match characters to slots: either the same order or swapped (you can be on either side in training)
  const int c0 = engine->players[0].entity->chara_id, c1 = engine->players[1].entity->chara_id;
  if (c0 == spec.side[0].chara && c1 == spec.side[1].chara) spec.map0 = 0;
  else if (c0 == spec.side[1].chara && c1 == spec.side[0].chara) spec.map0 = 1;
  else return std::format(L"Characters don't match row {} (row has {} vs {}, loaded {} vs {})", row, spec.side[0].chara, spec.side[1].chara, c0, c1);

  // input history from the raw capture recorded alongside the CSV (dump_X.csv -> raw_X.bin)
  {
    std::string raw_name = file;
    if (raw_name.rfind("dump_", 0) == 0) raw_name.replace(0, 5, "raw_");
    const auto dot = raw_name.rfind(".csv");
    if (dot != std::string::npos) raw_name.replace(dot, 4, ".bin");
    RawState raw;
    if (readRawState(dir / raw_name, all[start].row, raw) && raw.engine.size() >= ANALYZER_OFFSET + 6 * ANALYZER_SIZE) {
      for (int side = 0; side < 2; ++side) {
        std::memcpy(spec.history[side].data(), raw.engine.data() + ANALYZER_OFFSET + side * 3 * ANALYZER_SIZE, HISTORY_BYTES);
      }
      spec.has_history = true;
    }
  }

  // both characters' recorded inputs from the next frame on, a little past the tagged row for comparison
  for (size_t i = start + 1; i < all.size() && i <= tagged + PLAY_PAST_TAG; ++i) {
    if (all[i].round != all[tagged].round) break;
    spec.inputs.push_back({static_cast<uint16_t>(all[i].side[0].input), static_cast<uint16_t>(all[i].side[1].input)});
  }

  if (const std::wstring failed = rebuild(spec); !failed.empty()) return failed;
  const int moved_back = static_cast<int>(tagged - start);
  return std::format(L"Row {}: started {} frames earlier (row {}), replaying inputs{}{}", row, moved_back, all[start].row,
                     spec.has_history ? L"" : L" (no input history!)", spec.map0 ? L" (slots swapped)" : L"");
}

std::wstring actionset::rebuild(const RebuildSpec &spec) {
  if (!available()) return L"Method D unavailable on this game version (see UE4SS.log)";
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  if (spec.map0 != 0 && spec.map0 != 1) return L"Bad side mapping";

  // Stages sit at different world offsets but are all the same width: move the moment onto this stage, keeping each
  // character's distance to the walls
  int stage_shift = 0; // camera units
  if (auto *scene = asw_scene::get()) {
    const int here = (scene->stage_left + scene->stage_right) / 2;
    stage_shift = here - (spec.camera.stage_recorded ? spec.camera.stage_mid : 0);
  }
  std::array<SideRow, 2> rows = spec.side;
  for (auto &s : rows) s.pos_x += stage_shift * 1000;

  applySide(engine, spec.map0, rows[0]);
  applySide(engine, 1 - spec.map0, rows[1]);
  applyCamera(spec.camera, rows, stage_shift);

  // Input history: without it the game's command recognition starts empty and a special whose motion was entered
  // before the start frame comes out as a plain button press (found 12 Dec 2026)
  if (spec.has_history) {
    auto *live = reinterpret_cast<uint8_t *>(engine);
    for (int s = 0; s < 2; ++s) {
      const int loaded = s == 0 ? spec.map0 : 1 - spec.map0;
      std::memcpy(live + ANALYZER_OFFSET + static_cast<size_t>(loaded) * 3 * ANALYZER_SIZE, spec.history[s].data(), HISTORY_BYTES);
    }
  } else {
    send<LogLevel::Warning>(STR("[actionset] {}: no input history, specials may come out as plain buttons\n"), spec.label);
  }

  // the next simulated frame reads its input while GameFrame still holds the current value (found 12 Dec 2026: with
  // + 1 every input arrived a frame late)
  playback.inputs = spec.inputs;
  playback.start_frame = engine->GameFrame;
  playback.map0 = spec.map0;
  playback.relative = spec.inputs_relative;
  playback.live_from = spec.live_from;
  playback.active = !playback.inputs.empty();
  playback.rebuilt = true;

  // safety net: watch both rebuilt characters until their actions end (see afterFrame)
  for (int side = 0; side < 2; ++side) {
    auto &w = watches[side];
    w.player = engine->players[side].entity;
    w.frames = 0;
    std::memset(w.state, 0, sizeof(w.state));
    if (const char *state = w.player->get_BB_state()) std::memcpy(w.state, state, strnlen(state, sizeof(w.state) - 1));
  }

  send<LogLevel::Verbose>(STR("[actionset] rebuilt {}: spec0 {}@{} on P{}, spec1 {}@{}; stage shift {}; playing {} frames{}\n"),
                          spec.label, widen(rows[0].state), rows[0].action_time, spec.map0 + 1, widen(rows[1].state),
                          rows[1].action_time, stage_shift, playback.inputs.size(),
                          spec.live_from[0] != INT_MAX ? std::format(L", live from frame {}", spec.live_from[0]) : std::wstring());
  return L"";
}

actionset::SideState actionset::readSide(asw_engine *engine, int side) {
  SideState s;
  asw_player *p = engine ? engine->players[side].entity : nullptr;
  if (!p) return s;
  const char *state = p->get_BB_state();
  const auto *inputs = reinterpret_cast<const asw_inputs *>(reinterpret_cast<const char *>(engine) + ANALYZER_OFFSET) + side * 3;
  s.chara = p->chara_id;
  s.state = state ? std::string(state, strnlen(state, ACTION_NAME_SIZE)) : std::string();
  s.input = inputs->m_CurRecFlg;
  s.can_act = p->can_act();
  s.action_time = p->action_time;
  s.pos_x = p->pos_x;
  s.pos_y = p->pos_y;
  s.vel_x = p->vel_x;
  s.vel_y = p->vel_y;
  s.has_pushback = true;
  s.pushback = p->pushback;
  s.facing = static_cast<int>(p->facing);
  s.hp = p->hp;
  s.tension = engine->players[side].tension;
  s.burst = engine->burst[side];
  s.risc = p->risc;
  s.blockstun = p->blockstun;
  s.in_blockstun = p->is_in_blockstun();
  s.hitstun = p->hitstun;
  s.in_hitstun = p->is_in_hitstun();
  s.has_enable = true;
  s.enable_flag = static_cast<unsigned>(p->enable_flag);
  s.attack_flag = static_cast<unsigned>(p->attack_flag);
  s.has_flags = true;
  const auto *raw = reinterpret_cast<const char *>(p);
  const int offsets[5] = {0x1B4, 0x1B8, 0x1C8, 0x398, 0x3A0};
  for (int i = 0; i < 5; ++i) s.flags[i] = *reinterpret_cast<const unsigned *>(raw + offsets[i]);
  return s;
}

actionset::CameraState actionset::readCamera() {
  CameraState c;
  if (const auto *scene = asw_scene::get()) {
    c.recorded = true;
    c.center = scene->camera_center;
    c.left = scene->camera_left;
    c.right = scene->camera_right;
    c.stage_recorded = true;
    c.stage_mid = (scene->stage_left + scene->stage_right) / 2;
  }
  return c;
}

actionset::InputHistory actionset::readHistory(asw_engine *engine, int side) {
  InputHistory h{};
  if (engine) std::memcpy(h.data(), reinterpret_cast<const uint8_t *>(engine) + ANALYZER_OFFSET + static_cast<size_t>(side) * 3 * ANALYZER_SIZE, HISTORY_BYTES);
  return h;
}

void actionset::afterFrame() {
  auto *engine = asw_engine::get();
  if (!engine || !request_action) return;
  for (int side = 0; side < 2; ++side) {
    auto &w = watches[side];
    if (!w.player) continue;
    // the battle changed under us, the action changed (ended or was cancelled normally), or we waited long enough
    const char *state = w.player->get_BB_state();
    if (w.player != engine->players[side].entity || !state || strncmp(state, w.state, sizeof(w.state)) != 0 ||
        ++w.frames > WATCH_FRAMES) {
      w.player = nullptr;
      continue;
    }
    const char *cursor = w.player->next_script_cmd;
    const int length = w.player->sprite_total_duration;
    if (!cursor || length == 0x7FFFFFFF || w.player->sprite_duration < length) continue;
    if (*reinterpret_cast<const int *>(cursor) != OPCODE_END_STATE) continue;

    char name[32] = "CmnActStand";
    request_action(w.player, name);
    send<LogLevel::Verbose>(STR("[actionset] P{}: rebuilt {} reached its end, requested CmnActStand\n"), side + 1,
                            std::wstring(w.state, w.state + strnlen(w.state, sizeof(w.state))));
    w.player = nullptr;
  }
}

bool actionset::playing() { return playback.active; }

void actionset::stopPlayback() {
  playback.active = false;
  playback.rebuilt = false;
}

int actionset::framesSinceRebuild() {
  if (!playback.rebuilt) return -1;
  auto *engine = asw_engine::get();
  return engine ? engine->GameFrame - playback.start_frame : -1;
}

uint16_t actionset::onInput(const asw_inputs *analyzer, uint16_t rec_flag) {
  if (!playback.active || !analyzer) return rec_flag;
  auto *engine = asw_engine::get();
  if (!engine) return rec_flag;
  // engine->inputs is asw_inputs[6] at +0x3868, index = side * 3 + team member (see takeover::owns)
  const auto *first = reinterpret_cast<const asw_inputs *>(reinterpret_cast<const char *>(engine) + ANALYZER_OFFSET);
  const auto index = analyzer - first;
  if (index < 0 || index >= 6) return rec_flag;
  const int side = static_cast<int>(index / 3);
  const int i = engine->GameFrame - playback.start_frame;
  if (i < 0) return rec_flag;
  if (i >= static_cast<int>(playback.inputs.size())) {
    if (index == 0) {
      playback.active = false;
      send<LogLevel::Verbose>(STR("[actionset] recorded input playback finished\n"));
    }
    return rec_flag;
  }
  const int spec_side = side == playback.map0 ? 0 : 1;
  // handed over: this side plays the pad (or the dummy's own behaviour) from here on
  if (i >= playback.live_from[spec_side]) return rec_flag;
  uint16_t flags = playback.inputs[i][spec_side];
  if (playback.relative) {
    // facing-relative (as if facing right): swap screen-left and screen-right when facing left
    const auto *player = engine->players[side].entity;
    if (player && player->facing == direction::left) {
      const uint16_t r = flags & (1 << 2), l = flags & (1 << 3);
      flags = static_cast<uint16_t>((flags & ~0xC) | (r ? (1 << 3) : 0) | (l ? (1 << 2) : 0));
    }
  }
  return flags;
}
