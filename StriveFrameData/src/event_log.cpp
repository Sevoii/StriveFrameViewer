#include "event_log.h"

#include "action_set.h"
#include "arcsys.h"
#include "events.h"
#include "framebar.h"
#include "framedump.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <UnrealDef.hpp>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;
namespace fs = std::filesystem;

// events.cpp mirrors these common-action IDs so it can stay free of game headers
static_assert(ID_CmnActMidGuardPre == 0x52 && ID_CmnActHighGuardEnd == 0x57 && ID_CmnActCrouchGuardPre == 0x58 &&
              ID_CmnActAirGuardEnd == 0x5D);
static_assert(ID_CmnActBDownBound == 0x24 && ID_CmnActFDownLoop == 0x2B && ID_CmnActVDownLoop == 0x31 &&
              ID_CmnActFDown2Stand == 0x2C && ID_CmnActQuickDown == 0x91 && ID_CmnActQuickDown2Stand == 0x92);

namespace {

constexpr size_t ANALYZER_OFFSET = 0x3868; // asw_engine: asw_inputs[6], side * 3 + member
constexpr size_t FEED_LINES = 8;

events::Extractor extractor;
int last_game_frame = -1;
int last_round = -1;
std::vector<events::Event> fresh; // this frame's events

struct Rep {
  bool active = false;
  int you_side = 0;
  std::string id;
  std::vector<events::Event> events;
} rep;

struct DumpSink {
  std::string stamp; // the recording being written ("" none)
  std::ofstream file;
} dump;

bool feed_on = false;
std::deque<std::wstring> feed;

fs::path workingDir() { return fs::path(RC::UE4SSProgram::get_program().get_working_directory()); }

std::string localTime(const char *fmt) {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[40];
  std::strftime(buf, sizeof(buf), fmt, &tm);
  return buf;
}

std::wstring widen(const std::string &s) { return std::wstring(s.begin(), s.end()); }

events::EvFrame readFrame(asw_engine *engine) {
  events::EvFrame f;
  f.game_frame = engine->GameFrame;
  f.frame = engine->GameFrame;
  const auto camera = actionset::readCamera();
  const auto &active = framebar::lastActive();
  const bool sampled = active.game_frame == engine->GameFrame;
  for (int s = 0; s < 2; ++s) {
    auto &x = f.side[s];
    asw_player *p = engine->players[s].entity;
    if (!p) continue;
    const char *state = p->get_BB_state();
    x.chara = p->chara_id;
    x.state = state ? std::string(state, strnlen(state, 32)) : std::string();
    x.action_time = p->action_time;
    x.cmn_id = static_cast<int>(p->cur_cmn_action_id);
    x.can_act = p->can_act();
    x.in_hitstun = p->is_in_hitstun();
    x.in_blockstun = p->is_in_blockstun();
    x.blockstun = p->blockstun;
    x.hitstop = p->hitstop;
    x.counterhit = p->counterhit;
    x.hitbox_active = sampled && active.hitbox[s];
    x.projectile_active = sampled && active.projectile[s];
    x.old_projectile_active = sampled && active.old_projectile[s];
    x.pos_x = p->pos_x - camera.stage_mid * 1000;
    x.pos_y = p->pos_y;
    x.hp = p->hp;
    x.tension = engine->players[s].tension;
    x.input = reinterpret_cast<const asw_inputs *>(reinterpret_cast<const char *>(engine) + ANALYZER_OFFSET)[s * 3].m_CurRecFlg;
  }
  return f;
}

std::wstring feedText(const events::Event &e, const std::array<const char *, 2> &names) {
  const std::wstring who = widen(names[e.side]);
  std::wstring text = std::format(L"{:>6}  {}  {}", e.game_frame, who, widen(e.type));
  if (!e.move.empty()) text += L" " + widen(e.move);
  if (e.type == "hit" || e.type == "blocked") {
    text += std::format(L" #{}", e.hit);
    if (!e.stance.empty()) text += L" " + widen(e.stance);
    if (e.counter) text += L" COUNTER";
    if (e.via != "hitbox") text += L" (" + widen(e.via) + L")";
  }
  if (!e.state.empty() && e.type != "hit" && e.type != "blocked") text += L" " + widen(e.state);
  return text;
}

void writeDump(const std::vector<events::Event> &evs, int game_frame) {
  if (!framedump::recording()) {
    if (dump.file.is_open()) dump.file.close();
    dump.stamp.clear();
    return;
  }
  const std::string stamp = framedump::currentStamp();
  if (stamp != dump.stamp) {
    if (dump.file.is_open()) dump.file.close();
    dump.stamp = stamp;
    dump.file.open(workingDir() / "StriveFrameViewer_dumps" / ("events_" + stamp + ".jsonl"), std::ios::out | std::ios::trunc);
  }
  if (!dump.file) return;
  // the recorder has written this frame's row already: rowsWritten() - 1
  const int row = framedump::rowsWritten() - 1;
  for (auto e : evs) {
    e.frame = row - (game_frame - e.game_frame);
    dump.file << events::toJson(e, {"p1", "p2"}) << '\n';
  }
  if (!evs.empty()) dump.file.flush();
}

} // namespace

void event_log::afterFrame() {
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return;
  const int gf = engine->GameFrame;
  if (gf == last_game_frame) return; // nothing simulated
  const auto *state = asw_state::get();
  const int round = state ? state->RoundCount : -1;
  if (gf < last_game_frame || round != last_round) extractor.reset();
  last_game_frame = gf;
  last_round = round;

  fresh.clear();
  extractor.push(readFrame(engine), fresh);

  if (rep.active) {
    const int f = actionset::framesSinceRebuild();
    for (auto e : fresh) {
      e.frame = f - (gf - e.game_frame);
      rep.events.push_back(e);
    }
  }
  writeDump(fresh, gf);
  if (feed_on) {
    const std::array<const char *, 2> names =
        rep.active ? (rep.you_side == 0 ? std::array<const char *, 2>{"you", "opp"} : std::array<const char *, 2>{"opp", "you"})
                   : std::array<const char *, 2>{"P1", "P2"};
    for (const auto &e : fresh) {
      if (e.type == "active" || e.type == "active_end") continue; // too chatty for the screen
      feed.push_back(feedText(e, names));
      while (feed.size() > FEED_LINES) feed.pop_front();
    }
  }
}

void event_log::reset() {
  extractor.reset();
  last_game_frame = -1;
  last_round = -1;
  rep = Rep{};
  feed.clear();
  if (dump.file.is_open()) dump.file.close();
  dump.stamp.clear();
}

void event_log::beginRep(int you_side, const std::string &situation_id) {
  extractor.reset(); // the rebuild moved both characters: don't compare with the frame before it
  rep = Rep{};
  rep.active = true;
  rep.you_side = you_side;
  rep.id = situation_id;
  feed.clear();
}

void event_log::discardRep() { rep = Rep{}; }

std::string event_log::endRep(std::vector<events::Event> *events_out) {
  if (events_out) events_out->clear();
  if (!rep.active) return "";
  std::vector<events::Event> tail;
  extractor.finish(tail); // moves still open when the rep ends
  const int f = actionset::framesSinceRebuild();
  for (auto e : tail) {
    e.frame = f - (last_game_frame - e.game_frame);
    rep.events.push_back(e);
  }
  extractor.reset();
  auto evs = std::move(rep.events);
  const int you = rep.you_side;
  const std::string id = rep.id;
  rep = Rep{};
  std::stable_sort(evs.begin(), evs.end(), [](const events::Event &a, const events::Event &b) { return a.frame < b.frame; });
  if (events_out) *events_out = evs;

  static int counter = 0;
  const std::string rel = std::format("reps/{}_{}_{}.jsonl", localTime("%Y%m%d_%H%M%S"), id.empty() ? "rep" : id, ++counter);
  const fs::path path = workingDir() / "StriveFrameViewer_library" / rel;
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::out | std::ios::trunc);
  if (!out) {
    send<LogLevel::Warning>(STR("[events] could not write {}\n"), path.wstring());
    return "";
  }
  const std::array<const char *, 2> names = you == 0 ? std::array<const char *, 2>{"you", "opponent"}
                                                     : std::array<const char *, 2>{"opponent", "you"};
  for (const auto &e : evs) out << events::toJson(e, names) << '\n';
  return rel;
}

std::wstring event_log::toggleFeed() {
  feed_on = !feed_on;
  feed.clear();
  return feed_on ? L"Event feed on (N hides it)" : L"Event feed off";
}

bool event_log::feedOn() { return feed_on; }

std::vector<std::wstring> event_log::feedLines() { return {feed.begin(), feed.end()}; }
