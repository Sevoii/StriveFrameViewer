#include "dummy_script.h"

#include "arcsys.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <UnrealDef.hpp>

#include <chrono>
#include <climits>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;

namespace {

constexpr int MAX_FRAMES = 6 * 60; // a situation is at most 6 s

enum class Mode { Idle, Recording, Playing };

bool allowed = false;
Mode mode = Mode::Idle;
std::vector<uint16_t> script;
int rec_last_frame = INT_MIN;
int play_start = 0;
int play_index = -1;

// RECFLG directions are absolute on screen (confirmed 12 Dec 2026 from a recorded forward dash / 5K / jump):
//   bit 0 up, bit 1 down, bit 2 screen-left, bit 3 screen-right; buttons above that (K = bit 6)
// (corrected 13 Dec 2026 from walk direction in two recordings; the mirror below is a swap, so it was never affected)
constexpr uint16_t RECFLG_LEFT_BIT2 = 1 << 2;
constexpr uint16_t RECFLG_RIGHT_BIT3 = 1 << 3;

// swap screen-left and screen-right
uint16_t mirror(uint16_t flags) {
  const uint16_t right = flags & RECFLG_RIGHT_BIT3;
  const uint16_t left = flags & RECFLG_LEFT_BIT2;
  return static_cast<uint16_t>((flags & ~(RECFLG_RIGHT_BIT3 | RECFLG_LEFT_BIT2)) | (right ? RECFLG_LEFT_BIT2 : 0) | (left ? RECFLG_RIGHT_BIT3 : 0));
}

// Scripts are stored facing-relative: as if the character faces right, so bit 3 means forward and bit 2 back.
// Converting either way is the same swap when the character faces left.
uint16_t toFacing(const asw_engine *engine, int side, uint16_t flags) {
  const auto *player = engine->players[side].entity;
  return (player && player->facing == direction::left) ? mirror(flags) : flags;
}

// engine->inputs is asw_inputs[6] at +0x3868, index = side * 3 + team member (see takeover::owns)
int analyzerIndex(const asw_engine *engine, const asw_inputs *analyzer) {
  const auto *first = reinterpret_cast<const asw_inputs *>(reinterpret_cast<const char *>(engine) + 0x3868);
  const auto index = analyzer - first;
  return (index >= 0 && index < 6) ? static_cast<int>(index) : -1;
}

std::string timestamp() {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);
  return buf;
}

void saveScript() {
  const std::filesystem::path dir = std::filesystem::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_dumps";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const auto path = dir / ("script_" + timestamp() + ".csv");
  std::ofstream f(path, std::ios::out | std::ios::trunc);
  if (!f) {
    send<LogLevel::Warning>(STR("[script] could not write {}\n"), path.wstring());
    return;
  }
  f << "frame,recflg_facing_relative\n";
  char hex[8];
  for (size_t i = 0; i < script.size(); ++i) {
    std::snprintf(hex, sizeof(hex), "0x%04X", static_cast<unsigned>(script[i]));
    f << i << ',' << hex << '\n';
  }
  send<LogLevel::Verbose>(STR("[script] saved {} frames to {}\n"), script.size(), path.wstring());
}

void finishRecording() {
  mode = Mode::Idle;
  send<LogLevel::Verbose>(STR("[script] recorded {} frames of P1\n"), script.size());
  if (!script.empty()) saveScript();
}

} // namespace

void dummyscript::setAllowed(bool value) {
  if (!value && allowed) stop();
  allowed = value;
}

void dummyscript::toggleRecord() {
  if (!allowed) return;
  if (mode == Mode::Recording) {
    finishRecording();
    return;
  }
  script.clear();
  rec_last_frame = INT_MIN;
  play_index = -1;
  mode = Mode::Recording;
  send<LogLevel::Verbose>(STR("[script] recording P1\n"));
}

void dummyscript::togglePlay() {
  if (!allowed) return;
  if (mode == Mode::Playing) {
    mode = Mode::Idle;
    send<LogLevel::Verbose>(STR("[script] playback stopped at frame {}\n"), play_index);
    return;
  }
  if (mode == Mode::Recording) finishRecording();
  if (script.empty()) {
    send<LogLevel::Verbose>(STR("[script] nothing recorded (O records P1)\n"));
    return;
  }
  auto *engine = asw_engine::get();
  if (!engine) return;
  play_start = engine->GameFrame + 1;
  play_index = -1;
  mode = Mode::Playing;
  send<LogLevel::Verbose>(STR("[script] playing {} frames on P2 from frame {}\n"), script.size(), play_start);
}

void dummyscript::stop() {
  if (mode == Mode::Recording) finishRecording();
  mode = Mode::Idle;
}

uint16_t dummyscript::onInput(const asw_inputs *analyzer, uint16_t rec_flag) {
  if (!allowed || mode == Mode::Idle || !analyzer) return rec_flag;
  auto *engine = asw_engine::get();
  if (!engine) return rec_flag;
  const int index = analyzerIndex(engine, analyzer);
  if (index < 0) return rec_flag;
  const int side = index / 3;
  const int member = index % 3;
  const int frame = engine->GameFrame;

  if (mode == Mode::Recording) {
    if (side == 0 && member == 0 && frame != rec_last_frame) {
      script.push_back(toFacing(engine, 0, rec_flag));
      rec_last_frame = frame;
      if (static_cast<int>(script.size()) >= MAX_FRAMES) finishRecording();
    }
    return rec_flag;
  }

  // Playing: every analyzer on P2's side gets the script, like takeover does for the controlled side
  if (side != 1) return rec_flag;
  const int i = frame - play_start;
  if (i < 0) return rec_flag;
  if (i >= static_cast<int>(script.size())) {
    if (member == 0) {
      mode = Mode::Idle;
      send<LogLevel::Verbose>(STR("[script] playback finished ({} frames)\n"), script.size());
    }
    return rec_flag;
  }
  play_index = i;
  return toFacing(engine, 1, script[i]);
}

bool dummyscript::recording() { return mode == Mode::Recording; }
bool dummyscript::playing() { return mode == Mode::Playing; }
int dummyscript::scriptFrames() { return static_cast<int>(script.size()); }
int dummyscript::playFrame() { return play_index; }
