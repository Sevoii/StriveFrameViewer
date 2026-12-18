#include "framedump.h"

#include "arcsys.h"
#include "framebar.h"
#include "takeover.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <UnrealDef.hpp>

#include <Windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;

namespace {

// Regions copied into the raw capture. Sizes stop short of anything known to be variable-sized:
// asw_player's move table starts at 0x109A0 (MoveDataCollection). The engine region was 0x4000 (GameFrame is at 0x3E84);
// widened to 0x10000 and the scene added on 12 Dec 2026 to find the camera position (method D needs to restore it:
// characters placed outside the training camera's view get pushed back in on the next frame).
struct Region {
  uint8_t id;
  uint32_t size;
  const char *name;
};
constexpr Region REGIONS[] = {
    {0, 0x109A0, "p1_player"},
    {1, 0x109A0, "p2_player"},
    {2, 0x1000, "state"},
    {3, 0x10000, "engine"},
    {4, 0x4000, "scene"},
};
constexpr int REGION_COUNT = sizeof(REGIONS) / sizeof(REGIONS[0]);
constexpr uint32_t RECORD_MAGIC = 0x52465246;

bool safe_copy(void *dst, const void *src, size_t n) {
  if (!src) return false;
#ifdef _MSC_VER
  __try {
    memcpy(dst, src, n);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
#else
  memcpy(dst, src, n);
  return true;
#endif
}

struct Recorder {
  bool active = false;
  std::ofstream csv;
  std::ofstream raw;
  std::filesystem::path csv_path;
  std::string stamp;
  int rows = 0;
  int last_frame = INT32_MIN;
  bool first_record = true;
  std::vector<uint32_t> prev[REGION_COUNT];
  std::vector<uint32_t> cur[REGION_COUNT];
  bool prev_ok[REGION_COUNT] = {};
} rec;

std::string timestamp() {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);
  return buf;
}

// fixed-size char arrays in game memory are not always terminated
std::string fixed(const char *s, size_t max) {
  if (!s) return "";
  return std::string(s, strnlen(s, max));
}

void writeHeader() {
  rec.csv << "row,game_frame,round,timer_frames,game_mode,takeover_side,cam_center,cam_left,cam_right,stage_left,stage_right";
  for (const char *p : {"p1", "p2"}) {
    rec.csv << ',' << p << "_chara_id"
            << ',' << p << "_sprite"
            << ',' << p << "_state"
            << ',' << p << "_move"
            << ',' << p << "_hp"
            << ',' << p << "_tension"
            << ',' << p << "_burst"
            << ',' << p << "_risc"
            << ',' << p << "_cmn_action_id"
            << ',' << p << "_action_time"
            << ',' << p << "_pos_x"
            << ',' << p << "_pos_y"
            << ',' << p << "_vel_x"
            << ',' << p << "_vel_y"
            << ',' << p << "_pushback"
            << ',' << p << "_facing"
            << ',' << p << "_airborne"
            << ',' << p << "_can_act"
            << ',' << p << "_in_hitstun"
            << ',' << p << "_in_blockstun"
            << ',' << p << "_hitstun"
            << ',' << p << "_blockstun"
            << ',' << p << "_hitstop"
            << ',' << p << "_counterhit"
            << ',' << p << "_strike_invuln"
            << ',' << p << "_throw_invuln"
            << ',' << p << "_landed_hit"
            << ',' << p << "_enable_flag"
            << ',' << p << "_attack_flag"
            << ',' << p << "_input"
            << ',' << p << "_flags1b4"
            << ',' << p << "_flags1b8"
            << ',' << p << "_flags1c8"
            << ',' << p << "_flags398"
            << ',' << p << "_flags3a0";
  }
  // the frame bar's active test (14 Dec 2026), appended so the columns above keep their positions
  for (const char *p : {"p1", "p2"}) rec.csv << ',' << p << "_hitbox_active," << p << "_projectile_active," << p << "_old_projectile_active";
  rec.csv << '\n';
}

void writePlayer(asw_engine *engine, int side) {
  asw_player *p = engine->players[side].entity;
  if (!p) {
    for (int i = 0; i < 35; ++i) rec.csv << ',';
    return;
  }
  const MoveData *move = p->get_current_move();
  const char *state = p->get_BB_state();
  const auto *inputs = reinterpret_cast<const asw_inputs *>(reinterpret_cast<const char *>(engine) + 0x3868) + side * 3;
  char flags[48];
  std::snprintf(flags, sizeof(flags), "0x%08X,0x%08X", static_cast<unsigned>(p->enable_flag), static_cast<unsigned>(p->attack_flag));

  rec.csv << ',' << static_cast<int>(p->chara_id)
          << ',' << fixed(p->get_sprite_name(), 32)
          << ',' << fixed(state, 32)
          << ',' << (move ? fixed(&move->move_name[0], 32) : std::string())
          << ',' << p->hp
          << ',' << engine->players[side].tension
          << ',' << engine->burst[side]
          << ',' << p->risc
          << ',' << static_cast<unsigned>(p->cur_cmn_action_id)
          << ',' << p->action_time
          << ',' << p->pos_x
          << ',' << p->pos_y
          << ',' << p->vel_x
          << ',' << p->vel_y
          << ',' << p->pushback
          << ',' << static_cast<int>(p->facing)
          << ',' << (p->airborne ? 1 : 0)
          << ',' << (p->can_act() ? 1 : 0)
          << ',' << (p->is_in_hitstun() ? 1 : 0)
          << ',' << (p->is_in_blockstun() ? 1 : 0)
          << ',' << p->hitstun
          << ',' << p->blockstun
          << ',' << p->hitstop
          << ',' << (p->counterhit ? 1 : 0)
          << ',' << (p->strike_invuln ? 1 : 0)
          << ',' << (p->throw_invuln ? 1 : 0)
          << ',' << (p->landed_hit ? 1 : 0)
          << ',' << flags
          << ',' << inputs->m_CurRecFlg;
  // action-state flag words: rebuilt actions never ended until these were restored (12 Dec 2026)
  const auto *raw = reinterpret_cast<const char *>(p);
  for (int off : {0x1B4, 0x1B8, 0x1C8, 0x398, 0x3A0}) {
    char hex[16];
    std::snprintf(hex, sizeof(hex), "0x%08X", *reinterpret_cast<const unsigned *>(raw + off));
    rec.csv << ',' << hex;
  }
}

template <class T> void put(std::ofstream &f, const T &v) { f.write(reinterpret_cast<const char *>(&v), sizeof(T)); }

void writeRaw(asw_engine *engine, int frame) {
  const void *sources[REGION_COUNT] = {
      engine->players[0].entity,
      engine->players[1].entity,
      asw_state::get(),
      engine,
      asw_scene::get(),
  };

  put(rec.raw, RECORD_MAGIC);
  put(rec.raw, static_cast<int32_t>(frame));
  put(rec.raw, static_cast<uint32_t>(rec.rows));

  for (int r = 0; r < REGION_COUNT; ++r) {
    auto &cur = rec.cur[r];
    auto &prev = rec.prev[r];
    const bool ok = safe_copy(cur.data(), sources[r], REGIONS[r].size);
    const bool full = rec.first_record || !rec.prev_ok[r];

    put(rec.raw, REGIONS[r].id);
    put(rec.raw, static_cast<uint8_t>(ok ? 1 : 0));
    if (!ok) {
      put(rec.raw, static_cast<uint32_t>(0));
      rec.prev_ok[r] = false;
      continue;
    }

    // count, then write the changed (or, on a full record, non-zero) dwords
    uint32_t count = 0;
    const size_t n = cur.size();
    for (size_t i = 0; i < n; ++i) {
      if (full ? cur[i] != 0 : cur[i] != prev[i]) ++count;
    }
    put(rec.raw, count);
    for (size_t i = 0; i < n; ++i) {
      if (full ? cur[i] != 0 : cur[i] != prev[i]) {
        put(rec.raw, static_cast<uint32_t>(i * 4));
        put(rec.raw, cur[i]);
      }
    }
    prev.swap(cur);
    rec.prev_ok[r] = true;
  }
  rec.first_record = false;
}

bool start() {
  const std::filesystem::path dir = std::filesystem::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_dumps";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::string stamp = timestamp();
  rec.stamp = stamp;
  rec.csv_path = dir / ("dump_" + stamp + ".csv");
  rec.csv.open(rec.csv_path, std::ios::out | std::ios::trunc);
  rec.raw.open(dir / ("raw_" + stamp + ".bin"), std::ios::out | std::ios::trunc | std::ios::binary);
  if (!rec.csv || !rec.raw) {
    send<LogLevel::Warning>(STR("[framedump] could not open files in {}\n"), dir.wstring());
    rec.csv.close();
    rec.raw.close();
    return false;
  }

  writeHeader();
  rec.raw.write("SFVRAW1\0", 8);
  put(rec.raw, static_cast<uint32_t>(REGION_COUNT));
  for (const auto &region : REGIONS) {
    char name[32] = {};
    std::strncpy(name, region.name, sizeof(name) - 1);
    put(rec.raw, region.id);
    put(rec.raw, region.size);
    rec.raw.write(name, sizeof(name));
  }
  for (int r = 0; r < REGION_COUNT; ++r) {
    rec.prev[r].assign(REGIONS[r].size / 4, 0);
    rec.cur[r].assign(REGIONS[r].size / 4, 0);
    rec.prev_ok[r] = false;
  }

  rec.active = true;
  rec.rows = 0;
  rec.last_frame = INT32_MIN;
  rec.first_record = true;
  send<LogLevel::Verbose>(STR("[framedump] recording to {}\n"), rec.csv_path.wstring());
  return true;
}

} // namespace

void framedump::toggle(AREDGameState_Battle *) {
  if (rec.active) stop();
  else start();
}

bool framedump::recording() { return rec.active; }

int framedump::rowsWritten() { return rec.rows; }

std::string framedump::currentStamp() { return rec.active ? rec.stamp : std::string(); }

void framedump::stop() {
  if (!rec.active) return;
  rec.csv.close();
  rec.raw.close();
  rec.active = false;
  send<LogLevel::Verbose>(STR("[framedump] stopped after {} frames\n"), rec.rows);
}

void framedump::afterUpdate(AREDGameState_Battle *) {
  if (!rec.active) return;
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return;

  const int frame = engine->GameFrame;
  if (frame == rec.last_frame) return; // paused or skipped update
  rec.last_frame = frame;

  const auto *state = asw_state::get();
  rec.csv << rec.rows << ',' << frame << ',' << (state ? state->RoundCount : -1) << ',' << (state ? state->TimerFrames : -1) << ','
          << static_cast<int>(getGameMode()) << ','
          << takeover::side();
  if (const auto *scene = asw_scene::get()) {
    rec.csv << ',' << scene->camera_center << ',' << scene->camera_left << ',' << scene->camera_right << ','
            << scene->stage_left << ',' << scene->stage_right;
  } else {
    rec.csv << ",,,,,";
  }
  writePlayer(engine, 0);
  writePlayer(engine, 1);
  const auto &active = framebar::lastActive();
  const bool sampled = active.game_frame == frame;
  for (int side = 0; side < 2; ++side) {
    rec.csv << ',' << (sampled && active.hitbox[side] ? 1 : 0) << ',' << (sampled && active.projectile[side] ? 1 : 0) << ','
            << (sampled && active.old_projectile[side] ? 1 : 0);
  }
  rec.csv << '\n';

  writeRaw(engine, frame);
  ++rec.rows;

  // keep files readable if the game crashes mid-recording
  if ((rec.rows % 600) == 0) {
    rec.csv.flush();
    rec.raw.flush();
  }
}
