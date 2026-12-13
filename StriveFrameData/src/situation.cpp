#include "situation.h"

#include "action_set.h"
#include "arcsys.h"
#include "json_lite.h"
#include "eddie.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <UnrealDef.hpp>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <random>
#include <sstream>
#include <vector>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;
namespace fs = std::filesystem;
using actionset::CameraState;
using actionset::InputHistory;
using actionset::RebuildSpec;
using actionset::SideState;

namespace {

constexpr int SCHEMA = 3; // 3 (13 Dec 2026): scripts are Eddienput files. 2: direction labels fixed, round-start lock.
constexpr int OLDEST_SCHEMA = 2; // schema 2 (inputs inline in the JSON) still loads
constexpr const char *GAME_BUILD = "ragna-83527752"; // Steam, Dec 2026 patch (exe size); checked on load, warns only
constexpr int MAX_TAG_FRAMES = 6 * 60;               // a situation runs at most 6 s past the tagged frame
constexpr int CONTEXT_BEFORE = 60;                   // context.csv starts up to 1 s before the start frame
constexpr size_t BUFFER_FRAMES = actionset::MAX_MOVE_BACK + MAX_TAG_FRAMES + CONTEXT_BEFORE + 4;
constexpr int RESET_GRACE = 30;                      // auto-reset this long after the span ends
// A button pressed this recently before the start frame may still be waiting in the game's input buffer. The rebuild
// can't restore that wait (found 13 Dec 2026: a 5C pressed during the round-start lock came out 5 frames late), so a
// start frame needs this many press-free frames before it, and the press is replayed as a recorded input instead.
constexpr int PRESS_WINDOW = 6;
constexpr uint16_t BUTTON_BITS = 0xFFF0;
constexpr int ROUND_TIMER_FULL = 99 * 60; // asw_state::TimerFrames at the start of a round

// Roster order of chara_id. Confirmed in recordings: Sol 0, Ky 1, Potemkin 5, Johnny 24, Ragna 34. The rest follow
// the game's internal character order; unconfirmed IDs fall back to "Chara<id>". Folder names only: files store the
// ID, and the lookup uses this same table, so a wrong name here is cosmetic.
const char *charaName(int id) {
  static const char *names[] = {
      "Sol", "Ky", "May", "Axl", "Chipp", "Potemkin", "Faust", "Millia", "Zato", "Ramlethal",
      "Leo", "Nagoriyuki", "Giovanna", "Anji", "Ino", "Goldlewis", "Jack-O", "Happy Chaos", "Baiken", "Testament",
      "Bridget", "Sin", "Bedman", "Asuka", "Johnny", "Elphelt", "ABA", "Slayer", "Dizzy", "Venom",
      "Unika", "Lucy"};
  if (id == 34) return "Ragna";
  if (id >= 0 && id < static_cast<int>(sizeof(names) / sizeof(names[0]))) return names[id];
  return nullptr;
}

std::string charaFolder(int id) {
  const char *n = charaName(id);
  return n ? std::string(n) : "Chara" + std::to_string(id);
}

// UTF-8 to wide (names and notes edited in the companion app can hold any character)
std::wstring widen(const std::string &s) {
  std::wstring out;
  for (size_t i = 0; i < s.size();) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    unsigned cp = c, extra = 0;
    if (c >= 0xF0) { cp = c & 0x07; extra = 3; }
    else if (c >= 0xE0) { cp = c & 0x0F; extra = 2; }
    else if (c >= 0xC0) { cp = c & 0x1F; extra = 1; }
    else if (c >= 0x80) { out += L'?'; ++i; continue; }
    if (i + extra >= s.size() + (extra ? 0 : 1) && extra) { out += L'?'; break; }
    for (unsigned k = 1; k <= extra; ++k) cp = (cp << 6) | (static_cast<unsigned char>(s[i + k]) & 0x3F);
    i += 1 + extra;
    if (cp >= 0x10000 && sizeof(wchar_t) == 2) {
      cp -= 0x10000;
      out += static_cast<wchar_t>(0xD800 + (cp >> 10));
      out += static_cast<wchar_t>(0xDC00 + (cp & 0x3FF));
    } else {
      out += static_cast<wchar_t>(cp);
    }
  }
  return out;
}

fs::path libraryDir() {
  return fs::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_library";
}

std::string localTime(const char *fmt) {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[40];
  std::strftime(buf, sizeof(buf), fmt, &tm);
  return buf;
}

std::string randomId() {
  static std::mt19937 rng(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
  char buf[8];
  std::snprintf(buf, sizeof(buf), "%06x", static_cast<unsigned>(rng() & 0xFFFFFF));
  return buf;
}

// ---- RECFLG text form ----
// RECFLG directions are screen-absolute: bit 0 up, bit 1 down, bit 2 screen-left, bit 3 screen-right (checked 13 Dec
// 2026 against walk direction in two recordings; earlier notes had 2 and 3 the wrong way round).
// Inputs are stored facing-relative (as if facing right: bit 3 forward, bit 2 back), run-length encoded as
// [frames, direction, buttons]: direction in numpad notation (5 = neutral), buttons = the other bits in hex.
// A direction no stick can make (up+down, forward+back) is written as "d<hex of bits 0-3>" so nothing is lost.
constexpr uint16_t UP = 1, DOWN = 2, BACK = 4, FWD = 8; // as if facing right

uint16_t mirror(uint16_t f) {
  const uint16_t r = f & FWD, l = f & BACK;
  return static_cast<uint16_t>((f & ~(FWD | BACK)) | (r ? BACK : 0) | (l ? FWD : 0));
}

std::string dirText(uint16_t f) {
  const uint16_t d = f & 0xF;
  static const struct { uint16_t bits; const char *pad; } table[] = {
      {0, "5"}, {UP, "8"}, {DOWN, "2"}, {FWD, "6"}, {BACK, "4"},
      {UP | FWD, "9"}, {UP | BACK, "7"}, {DOWN | FWD, "3"}, {DOWN | BACK, "1"}};
  for (const auto &t : table) {
    if (t.bits == d) return t.pad;
  }
  char buf[8];
  std::snprintf(buf, sizeof(buf), "d%X", d);
  return buf;
}

bool parseDir(const std::string &s, uint16_t &out) {
  static const uint16_t pads[10] = {0, DOWN | BACK, DOWN, DOWN | FWD, BACK, 0, FWD, UP | BACK, UP, UP | FWD};
  if (s.size() == 1 && s[0] >= '1' && s[0] <= '9') {
    out = pads[s[0] - '0'];
    return true;
  }
  if (s.size() == 2 && (s[0] == 'd' || s[0] == 'D')) {
    try {
      out = static_cast<uint16_t>(std::stoul(s.substr(1), nullptr, 16) & 0xF);
      return true;
    } catch (...) {
    }
  }
  return false;
}

std::string hex(unsigned v, int digits) {
  char buf[16];
  std::snprintf(buf, sizeof(buf), "0x%0*X", digits, v);
  return buf;
}

// Buttons (checked 13 Dec 2026 against the normals that came out in recordings): P 0x10, K 0x20, S 0x40, H 0x80,
// D 0x100. Written as letters ("S", "PK", "" for none); any other bit makes the whole value hex ("0x0230").
constexpr struct { char letter; uint16_t bit; } BUTTONS[] = {{'P', 0x10}, {'K', 0x20}, {'S', 0x40}, {'H', 0x80}, {'D', 0x100}};
constexpr uint16_t NAMED_BUTTONS = 0x1F0;

std::string buttonText(uint16_t f) {
  const uint16_t b = f & 0xFFF0;
  if (b & ~NAMED_BUTTONS) return hex(b, 4);
  std::string out;
  for (const auto &x : BUTTONS) {
    if (b & x.bit) out += x.letter;
  }
  return out;
}

bool parseButtons(const std::string &s, uint16_t &out) {
  out = 0;
  if (s.rfind("0x", 0) == 0 || s.rfind("0X", 0) == 0) {
    try {
      out = static_cast<uint16_t>(std::stoul(s, nullptr, 16) & 0xFFF0);
      return true;
    } catch (...) {
      return false;
    }
  }
  for (char c : s) {
    if (c == ' ' || c == '+' || c == '-') continue;
    bool found = false;
    for (const auto &x : BUTTONS) {
      if (std::toupper(static_cast<unsigned char>(c)) == x.letter) {
        out |= x.bit;
        found = true;
      }
    }
    if (!found) return false;
  }
  return true;
}

std::string rleJson(const std::vector<uint16_t> &frames) {
  std::string out = "[";
  size_t i = 0;
  bool first = true;
  while (i < frames.size()) {
    size_t j = i;
    while (j < frames.size() && frames[j] == frames[i]) ++j;
    out += first ? "" : ", ";
    first = false;
    out += std::format("[{}, \"{}\", \"{}\"]", j - i, dirText(frames[i]), buttonText(frames[i]));
    i = j;
  }
  return out + "]";
}

bool parseRle(const jsonlite::Value &v, std::vector<uint16_t> &out, std::string &error) {
  out.clear();
  if (!v.isArray()) {
    error = "inputs are not a list";
    return false;
  }
  for (const auto &run : v.arr) {
    const int64_t n = run.at(0).asInt(-1);
    uint16_t dir = 0;
    if (n < 0 || n > 100000 || !parseDir(run.at(1).asString(), dir)) {
      error = "bad input run";
      return false;
    }
    uint16_t buttons = 0;
    if (!parseButtons(run.at(2).asString(""), buttons)) {
      error = "bad buttons \"" + run.at(2).asString("") + "\" (use letters P K S H D, or hex)";
      return false;
    }
    out.insert(out.end(), static_cast<size_t>(n), static_cast<uint16_t>(dir | buttons));
  }
  return true;
}

std::string historyHex(const InputHistory &h) {
  std::string out;
  out.reserve(h.size() * 2);
  char buf[3];
  for (uint8_t b : h) {
    std::snprintf(buf, sizeof(buf), "%02x", b);
    out += buf;
  }
  return out;
}

bool parseHistory(const std::string &s, InputHistory &out) {
  if (s.size() != out.size() * 2) return false;
  for (size_t i = 0; i < out.size(); ++i) {
    try {
      out[i] = static_cast<uint8_t>(std::stoul(s.substr(i * 2, 2), nullptr, 16));
    } catch (...) {
      return false;
    }
  }
  return true;
}

// ---- side state <-> JSON ----
// Positions and the camera are stored relative to the stage middle (stages sit at different world offsets).

std::string sideJson(const SideState &s, int stage_mid, const char *indent) {
  std::string flags;
  for (size_t i = 0; i < s.flags.size(); ++i) flags += (i ? ", " : "") + jsonlite::quote(hex(s.flags[i], 8));
  return std::format(
      "{{\n{0}  \"state\": {1}, \"action_time\": {2},\n"
      "{0}  \"pos\": [{3}, {4}], \"vel\": [{5}, {6}], \"pushback\": {7}, \"facing\": \"{8}\",\n"
      "{0}  \"hp\": {9}, \"tension\": {10}, \"burst\": {11}, \"risc\": {12},\n"
      "{0}  \"can_act\": {13}, \"in_hitstun\": {14}, \"hitstun\": {15}, \"in_blockstun\": {16}, \"blockstun\": {17},\n"
      "{0}  \"enable_flag\": \"{18}\", \"attack_flag\": \"{19}\", \"flags\": [{20}]\n{0}}}",
      indent, jsonlite::quote(s.state), s.action_time, s.pos_x - stage_mid * 1000, s.pos_y, s.vel_x, s.vel_y, s.pushback,
      s.facing ? "left" : "right", s.hp, s.tension, s.burst, s.risc, s.can_act ? "true" : "false",
      s.in_hitstun ? "true" : "false", s.hitstun, s.in_blockstun ? "true" : "false", s.blockstun, hex(s.enable_flag, 8),
      hex(s.attack_flag, 8), flags);
}

unsigned hexValue(const jsonlite::Value &v) {
  try {
    return static_cast<unsigned>(std::stoul(v.asString("0"), nullptr, 0));
  } catch (...) {
    return 0;
  }
}

bool parseSide(const jsonlite::Value &v, int chara, SideState &s, std::string &error) {
  if (!v.isObject() || v["state"].asString().empty()) {
    error = "start state is missing";
    return false;
  }
  s.chara = chara;
  s.state = v["state"].asString();
  s.action_time = static_cast<int>(v["action_time"].asInt(1));
  s.pos_x = static_cast<int>(v["pos"].at(0).asInt());
  s.pos_y = static_cast<int>(v["pos"].at(1).asInt());
  s.vel_x = static_cast<int>(v["vel"].at(0).asInt());
  s.vel_y = static_cast<int>(v["vel"].at(1).asInt());
  s.has_pushback = true;
  s.pushback = static_cast<int>(v["pushback"].asInt());
  s.facing = v["facing"].asString("right") == "left" ? 1 : 0;
  s.hp = static_cast<int>(v["hp"].asInt(420));
  s.tension = static_cast<int>(v["tension"].asInt());
  s.burst = static_cast<int>(v["burst"].asInt());
  s.risc = static_cast<int>(v["risc"].asInt());
  s.can_act = v["can_act"].asBool();
  s.in_hitstun = v["in_hitstun"].asBool();
  s.hitstun = static_cast<int>(v["hitstun"].asInt());
  s.in_blockstun = v["in_blockstun"].asBool();
  s.blockstun = static_cast<int>(v["blockstun"].asInt());
  s.has_enable = v["enable_flag"].isString();
  s.enable_flag = hexValue(v["enable_flag"]);
  s.attack_flag = hexValue(v["attack_flag"]);
  s.has_flags = v["flags"].size() == s.flags.size();
  for (size_t i = 0; s.has_flags && i < s.flags.size(); ++i) s.flags[i] = hexValue(v["flags"].at(i));
  return true;
}

// ---- capture buffer ----

struct Frame {
  int frame = 0;
  int round = 0;
  int timer = 0; // round timer in frames (asw_state); frozen during the round-start lock
  std::array<SideState, 2> side;
  CameraState camera;
  std::array<InputHistory, 2> history;
};

std::deque<Frame> buffer;
int you_side = 0;

struct Tag {
  bool active = false;
  int frame = 0;      // T: the situation starts here (moved back if needed, see finishTag)
  int takeover = -1;  // I: you take control here (-1: at the start)
  bool replay = false;
} tag;

std::wstring pending_notice;

void notice(std::wstring text) { pending_notice = std::move(text); }

void capture(asw_engine *engine) {
  const int frame = engine->GameFrame;
  const auto *state = asw_state::get();
  const int round = state ? state->RoundCount : 0;
  if (!buffer.empty()) {
    if (frame == buffer.back().frame) return; // paused or skipped update
    if (round != buffer.back().round) buffer.clear();
    // replay seek or rewind: drop everything from this frame on (it is being simulated again)
    while (!buffer.empty() && buffer.back().frame >= frame) buffer.pop_back();
  }
  Frame f;
  f.frame = frame;
  f.round = round;
  f.timer = state ? state->TimerFrames : 0;
  for (int s = 0; s < 2; ++s) {
    f.side[s] = actionset::readSide(engine, s);
    f.history[s] = actionset::readHistory(engine, s);
  }
  f.camera = actionset::readCamera();
  buffer.push_back(std::move(f));
  while (buffer.size() > BUFFER_FRAMES) buffer.pop_front();
}

std::wstring finishTag();

// ---- training session ----

struct Loaded {
  fs::path folder;
  std::string id, name, created, option_name = "As played";
  int you_chara = -1, opp_chara = -1;
  int lead_in = 0;    // frames played from the start frame to the tagged frame
  int length = 0;     // frames after the tagged frame
  bool auto_reset = true;
  bool build_mismatch = false;
  RebuildSpec spec;
  // drift check: the recorded state per frame (context.csv, offset 0 = start frame; [0] = you, [1] = opponent), and the
  // first input frame that differs from the recording (edited option or trimmed script)
  struct Pose {
    std::string state;
    int action_time = 0, pos_x = 0, pos_y = 0;
    bool operator==(const Pose &) const = default;
  };
  std::vector<std::array<Pose, 2>> context;
  fs::file_time_type mtime{}; // newest of situation.json and its scripts (F9 reloads when it changes)
  // inputs: your lead-in and reference (fixed), the opponent's script (Eddienput, may hold mixups: chosen per rep)
  std::vector<uint16_t> lead, reference;
  bool opp_scripted = false;
  eddie::Script opp_script;
  std::vector<uint16_t> opp_fixed;   // schema 2: inputs inline in the JSON
  uint16_t then_input = 0;
  bool then_dummy = false;
  std::vector<uint16_t> rec_you, rec_opp; // as recorded (for finding where edits start)
};

// context.csv rows with offset >= 0, indexed by offset ("" when the file is missing: no drift check)
void loadContext(const fs::path &path, std::vector<std::array<Loaded::Pose, 2>> &out) {
  out.clear();
  std::ifstream f(path);
  std::string line;
  if (!f || !std::getline(f, line)) return;
  auto split = [](const std::string &l) {
    std::vector<std::string> v;
    std::string cur;
    for (char c : l) {
      if (c == ',') {
        v.push_back(cur);
        cur.clear();
      } else if (c != '\r') cur += c;
    }
    v.push_back(cur);
    return v;
  };
  const auto header = split(line);
  auto col = [&](const char *name) {
    for (size_t i = 0; i < header.size(); ++i) {
      if (header[i] == name) return static_cast<int>(i);
    }
    return -1;
  };
  const int c_off = col("offset");
  const int c[2][4] = {{col("you_state"), col("you_action_time"), col("you_pos_x"), col("you_pos_y")},
                       {col("opp_state"), col("opp_action_time"), col("opp_pos_x"), col("opp_pos_y")}};
  if (c_off < 0) return;
  for (const auto &cc : c) {
    for (int x : cc) {
      if (x < 0) return;
    }
  }
  while (std::getline(f, line)) {
    const auto v = split(line);
    if (v.size() < header.size()) continue;
    int offset = 0;
    try {
      offset = std::stoi(v[c_off]);
    } catch (...) {
      continue;
    }
    if (offset < 0) continue;
    if (static_cast<size_t>(offset) != out.size()) break; // gaps: stop here
    std::array<Loaded::Pose, 2> row;
    for (int s = 0; s < 2; ++s) {
      try {
        row[s] = {v[c[s][0]], std::stoi(v[c[s][1]]), std::stoi(v[c[s][2]]), std::stoi(v[c[s][3]])};
      } catch (...) {
        return;
      }
    }
    out.push_back(row);
  }
}

struct Session {
  bool active = false;
  Loaded sit;
  int reps = 0;
  // drift check for the current rep
  bool checking = false;  // still comparing with context.csv
  int edit_from = INT_MAX; // first input frame that differs from the recording this rep
  std::vector<int> chosen; // mixup options picked this rep (opponent.txt)
  int drift_frame = -1;   // first frame that didn't match while it should have
  std::wstring drift_text;
} session;

// Library overlay: one matchup folder, read when opened (so 100+ situations elsewhere cost nothing)
struct Entry {
  fs::path folder;
  std::string name, created;
  int lead_in = 0, length = 0;
  std::string error; // why it can't be loaded ("" if fine)
};
struct Library {
  bool open = false;
  int you = -1, opp = -1;
  std::vector<Entry> all;                // every situation for the matchup
  struct View {
    std::string name;                    // "All" or a deck's name
    std::vector<size_t> items;           // indices into all, in the deck's order
  };
  std::vector<View> views;               // All, then each deck holding at least one of these situations
  int view = 0;
  std::vector<Entry> entries;            // the current view
  int cursor = 0;
} library;

// Decks (Phase 7): StriveFrameViewer_library/decks/<name>.json = {"name": "...", "situations": ["You/Opp/folder", ...]},
// written by the companion app. In game only the situations for the loaded matchup are shown.
void loadDecks() {
  std::error_code ec;
  std::vector<std::pair<std::string, std::vector<std::string>>> decks;
  for (const auto &entry : fs::directory_iterator(libraryDir() / "decks", ec)) {
    if (entry.path().extension() != ".json") continue;
    std::ifstream f(entry.path(), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    jsonlite::Value v;
    std::string error;
    if (!jsonlite::Parser(ss.str()).parse(v, error)) continue;
    std::vector<std::string> items;
    for (const auto &x : v["situations"].arr) items.push_back(x.asString());
    decks.emplace_back(v["name"].asString(entry.path().stem().string()), std::move(items));
  }
  std::sort(decks.begin(), decks.end());
  const fs::path base = libraryDir() / "situations";
  for (const auto &[name, items] : decks) {
    Library::View view{name, {}};
    for (const auto &rel : items) {
      for (size_t i = 0; i < library.all.size(); ++i) {
        if (library.all[i].folder.lexically_relative(base).generic_string() == rel) view.items.push_back(i);
      }
    }
    if (!view.items.empty()) library.views.push_back(std::move(view));
  }
}

std::string last_view = "All"; // the panel reopens on the deck used last

void showView(int view) {
  library.view = view;
  last_view = library.views[view].name;
  library.entries.clear();
  for (size_t i : library.views[view].items) library.entries.push_back(library.all[i]);
  library.cursor = 0;
  for (size_t i = 0; i < library.entries.size(); ++i) {
    if (session.active && library.entries[i].folder == session.sit.folder) library.cursor = static_cast<int>(i);
  }
}

// which option each mixup picked last rep, for the optional reveal (V)
bool reveal = false;
std::wstring revealText() {
  if (!session.active || !session.sit.opp_scripted) return L"";
  std::wstring out;
  const auto &parts = session.sit.opp_script.parts;
  int mix = 0;
  for (size_t i = 0; i < parts.size() && i < session.chosen.size(); ++i) {
    if (parts[i].size() < 2) continue;
    ++mix;
    const int c = session.chosen[i];
    out += std::format(L"{}mixup {}: {}", out.empty() ? L"" : L", ", mix,
                       c < 0 ? std::wstring(L"skipped") : std::format(L"option {} of {}", c + 1, parts[i].size()));
  }
  return out.empty() ? L"" : L"Last rep " + out;
}
constexpr int LIBRARY_ROWS = 10;
bool reset_due = false; // auto-reset: set after a frame, done at the start of the next tick (where K rebuilds too)

std::wstring folderLabel(int you, int opp) { return widen(charaFolder(you) + " vs " + charaFolder(opp)); }

bool loadFile(const fs::path &folder, Loaded &out, std::string &error) {
  std::ifstream f(folder / "situation.json", std::ios::binary);
  if (!f) {
    error = "situation.json missing";
    return false;
  }
  std::stringstream ss;
  ss << f.rdbuf();
  const std::string text = ss.str();
  jsonlite::Value root;
  if (!jsonlite::Parser(text).parse(root, error)) return false;
  const int schema = static_cast<int>(root["schema"].asInt(-1));
  if (schema < OLDEST_SCHEMA || schema > SCHEMA) {
    error = "schema " + std::to_string(schema) + " not supported (this build reads " + std::to_string(OLDEST_SCHEMA) + " to " +
            std::to_string(SCHEMA) + ")";
    return false;
  }
  out = Loaded{};
  out.folder = folder;
  out.id = root["id"].asString();
  out.name = root["name"].asString(folder.filename().string());
  out.created = root["created"].asString();
  out.you_chara = static_cast<int>(root["characters"]["you"].asInt(-1));
  out.opp_chara = static_cast<int>(root["characters"]["opponent"].asInt(-1));
  out.build_mismatch = root["game_build"].asString() != GAME_BUILD;
  const auto &start = root["start"];
  out.lead_in = static_cast<int>(start["frames_before_tag"].asInt(-1));
  out.length = static_cast<int>(root["length_frames"].asInt(-1));
  out.auto_reset = root["reset"]["mode"].asString("auto") == "auto";
  if (out.lead_in < 0 || out.length < 0) {
    error = "frames_before_tag / length_frames missing";
    return false;
  }

  auto &spec = out.spec;
  if (!parseSide(start["you"], out.you_chara, spec.side[0], error)) return false;
  if (!parseSide(start["opponent"], out.opp_chara, spec.side[1], error)) return false;
  // stored relative to the stage middle: the rebuild shifts from stage middle 0 onto the current stage
  const auto &cam = start["camera"];
  spec.camera.stage_recorded = true;
  spec.camera.stage_mid = 0;
  spec.camera.recorded = cam.isObject();
  spec.camera.center = static_cast<int>(cam["center"].asInt());
  spec.camera.left = static_cast<int>(cam["left"].asInt());
  spec.camera.right = static_cast<int>(cam["right"].asInt());
  spec.has_history = parseHistory(start["input_history"]["you"].asString(), spec.history[0]) &&
                     parseHistory(start["input_history"]["opponent"].asString(), spec.history[1]);

  // what the opponent does once their inputs run out: idle (no input), block / crouch_block (hold back / down-back,
  // facing-relative), or dummy (the training dummy's own behaviour from the training menu)
  const auto &opp_json = root["opponent"];
  const jsonlite::Value &then_holder = schema >= 3 ? opp_json : opp_json["options"].at(0);
  const std::string then = then_holder["then"].asString("idle");
  if (then == "idle") out.then_input = 0;
  else if (then == "block") out.then_input = BACK;
  else if (then == "crouch_block") out.then_input = DOWN | BACK;
  else if (then == "dummy") out.then_dummy = true;
  else {
    error = "opponent \"then\" must be idle, block, crouch_block or dummy (is \"" + then + "\")";
    return false;
  }

  std::error_code ec;
  out.mtime = fs::last_write_time(folder / "situation.json", ec);
  if (schema >= 3) {
    // Eddienput files next to situation.json
    auto readScript = [&](const std::string &file, eddie::Script &script) {
      const fs::path path = folder / file;
      std::ifstream f(path, std::ios::binary);
      if (file.empty() || !f) {
        error = "missing " + (file.empty() ? std::string("script file name") : file);
        return false;
      }
      std::stringstream ss;
      ss << f.rdbuf();
      std::string e;
      if (!eddie::parse(ss.str(), script, e)) {
        error = file + ": " + e;
        return false;
      }
      std::error_code ec2;
      out.mtime = std::max(out.mtime, fs::last_write_time(path, ec2));
      return true;
    };
    eddie::Script lead_script, reference_script;
    if (!readScript(opp_json["script"].asString(), out.opp_script)) return false;
    if (!readScript(root["you"]["lead_in"].asString(), lead_script)) return false;
    if (!readScript(root["you"]["reference"].asString(), reference_script)) return false;
    out.opp_scripted = true;
    out.option_name = opp_json["script"].asString();
    // an Eddienput part ends with one extra release frame: your lead-in is exactly frames_before_tag long
    out.lead = eddie::playFirst(lead_script);
    out.lead.resize(static_cast<size_t>(out.lead_in), 0);
    out.reference = eddie::playFirst(reference_script);
  } else {
    // schema 2: run-length lists inline in the JSON
    const auto &option = opp_json["options"].at(0);
    out.option_name = option["name"].asString("As played");
    if (!parseRle(option["inputs"], out.opp_fixed, error)) {
      error = "opponent option \"" + out.option_name + "\": " + error;
      return false;
    }
    if (!parseRle(root["you"]["lead_in"], out.lead, error)) return false;
    if (!parseRle(root["you"]["reference"], out.reference, error)) return false;
    if (static_cast<int>(out.lead.size()) != out.lead_in) {
      error = "you.lead_in has " + std::to_string(out.lead.size()) + " frames, expected " + std::to_string(out.lead_in);
      return false;
    }
  }
  // the original inputs, for finding where an edit starts (files without them count as unedited)
  const auto &recorded = root["as_recorded"];
  if (recorded.isObject()) {
    if (!parseRle(recorded["you"], out.rec_you, error) || !parseRle(recorded["opponent"], out.rec_opp, error)) {
      out.rec_you.clear();
      out.rec_opp.clear();
    }
    error.clear();
  }
  loadContext(folder / "context.csv", out.context);
  spec.inputs_relative = true;
  spec.label = widen(out.name);
  return true;
}

// Build this rep's inputs: your lead-in and reference, the opponent's script (a mixup option chosen per rep), then
// its "then" behaviour. Returns the first input frame that differs from the recording (INT_MAX if none).
int buildRepInputs(Loaded &sit, std::vector<int> &chosen) {
  static std::mt19937 rng(static_cast<unsigned>(std::chrono::steady_clock::now().time_since_epoch().count()));
  std::vector<uint16_t> opp = sit.opp_scripted ? eddie::play(sit.opp_script, rng, chosen) : sit.opp_fixed;
  if (!sit.opp_scripted) chosen.clear();
  const size_t opp_len = opp.size();
  const size_t total = static_cast<size_t>(sit.lead_in + sit.length);
  std::vector<uint16_t> you = sit.lead;
  you.insert(you.end(), sit.reference.begin(), sit.reference.end());
  you.resize(std::max(you.size(), total), 0);
  opp.resize(std::max(opp_len, total), sit.then_input);
  auto &spec = sit.spec;
  spec.inputs.resize(std::max(you.size(), opp.size()));
  for (size_t i = 0; i < spec.inputs.size(); ++i) {
    spec.inputs[i] = {i < you.size() ? you[i] : uint16_t{0}, i < opp.size() ? opp[i] : uint16_t{0}};
  }
  spec.live_from = {sit.lead_in, sit.then_dummy ? static_cast<int>(opp_len) : INT_MAX};

  int edit_from = INT_MAX;
  if (sit.rec_you.empty() && sit.rec_opp.empty()) return edit_from;
  for (size_t i = 0; i < static_cast<size_t>(sit.lead_in); ++i) {
    if (i >= sit.rec_you.size() || sit.lead[i] != sit.rec_you[i]) {
      edit_from = static_cast<int>(i);
      break;
    }
  }
  // the opponent is padded with "then" past the script: a script shorter than the recording counts as an edit there
  for (size_t i = 0; i < sit.rec_opp.size(); ++i) {
    if (i >= opp_len || opp[i] != sit.rec_opp[i]) {
      edit_from = std::min(edit_from, static_cast<int>(i));
      break;
    }
  }
  return edit_from;
}

// situation folders for one matchup, newest first (folder names start with the capture time)
std::vector<fs::path> listFolder(int you, int opp) {
  std::vector<fs::path> out;
  const fs::path dir = libraryDir() / "situations" / charaFolder(you) / charaFolder(opp);
  std::error_code ec;
  for (const auto &entry : fs::directory_iterator(dir, ec)) {
    if (entry.is_directory(ec) && fs::exists(entry.path() / "situation.json", ec)) out.push_back(entry.path());
  }
  std::sort(out.begin(), out.end(), [](const fs::path &a, const fs::path &b) { return a.filename() > b.filename(); });
  return out;
}

void logRep(const char *how) {
  const int frames = actionset::framesSinceRebuild();
  if (!session.active || frames <= 0) return;
  std::error_code ec;
  fs::create_directories(libraryDir(), ec);
  std::ofstream f(libraryDir() / "reps.jsonl", std::ios::app);
  if (!f) return;
  const fs::path rel = session.sit.folder.lexically_relative(libraryDir() / "situations");
  f << "{\"time\": " << jsonlite::quote(localTime("%Y-%m-%dT%H:%M:%S")) << ", \"situation\": " << jsonlite::quote(session.sit.id)
    << ", \"path\": " << jsonlite::quote(rel.generic_string()) << ", \"option\": " << jsonlite::quote(session.sit.option_name) << ", \"frames\": " << frames
    << ", \"live_frames\": " << std::max(0, frames - session.sit.lead_in) << ", \"end\": \"" << how << "\""
    << ", \"drift_frame\": " << (session.drift_frame >= 0 ? std::to_string(session.drift_frame) : std::string("null"));
  // which option each mixup in opponent.txt picked (1-based, -1 = skipped), for ratio stats later
  bool any_mix = false;
  for (int c : session.chosen) any_mix |= c != 0;
  if (session.chosen.size() > 1 || any_mix) {
    f << ", \"mixups\": [";
    for (size_t i = 0; i < session.chosen.size(); ++i) f << (i ? ", " : "") << (session.chosen[i] < 0 ? -1 : session.chosen[i] + 1);
    f << "]";
  }
  f << "}\n";
}

std::wstring startRep() {
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  auto &sit = session.sit;
  const int you = engine->players[you_side].entity->chara_id;
  const int opp = engine->players[1 - you_side].entity->chara_id;
  if (you != sit.you_chara || opp != sit.opp_chara) {
    session.active = false;
    return L"This situation is " + folderLabel(sit.you_chara, sit.opp_chara) + L", loaded is " + folderLabel(you, opp) +
           std::format(L" with you on P{} (Y switches)", you_side + 1);
  }
  sit.spec.map0 = you_side;
  session.edit_from = buildRepInputs(sit, session.chosen);
  const std::wstring error = actionset::rebuild(sit.spec);
  if (!error.empty()) {
    session.active = false;
    return error;
  }
  session.checking = !sit.context.empty();
  session.drift_frame = -1;
  session.drift_text.clear();
  ++session.reps;
  return L"";
}

// Drift check (13 Dec 2026). After each frame of a rep, compare both characters with the recording (state, frame in
// the state, stage-relative position). While both sides are playing recorded inputs (the lead-in) any difference is
// drift. After the handover your own different choices legitimately change things: your character differing first
// means you went off script and the check stops; the opponent differing while you still match is drift. The check also
// stops at the first edited input frame (the opponent is meant to differ from there).
void checkDrift(asw_engine *engine) {
  if (!session.checking) return;
  const int f = actionset::framesSinceRebuild(); // f frames simulated: compare with context offset f
  const auto &sit = session.sit;
  if (f < 1) return;
  if (f > session.edit_from || f >= static_cast<int>(sit.context.size())) {
    session.checking = false;
    return;
  }
  const int stage_mid = actionset::readCamera().stage_mid;
  std::array<Loaded::Pose, 2> live;
  for (int k = 0; k < 2; ++k) {
    const SideState x = actionset::readSide(engine, k == 0 ? you_side : 1 - you_side);
    live[k] = {x.state, x.action_time, x.pos_x - stage_mid * 1000, x.pos_y};
  }
  const auto &want = sit.context[f];
  const bool you_ok = live[0] == want[0], opp_ok = live[1] == want[1];
  if (you_ok && opp_ok) return;
  if (f > sit.lead_in && !you_ok) {
    session.checking = false; // you went off script: differences from here are yours
    return;
  }
  const int k = opp_ok ? 0 : 1;
  session.checking = false;
  session.drift_frame = f;
  session.drift_text = std::format(L"DRIFT frame {}: {} {}@{} x{} (recorded {}@{} x{})", f, k ? L"opponent" : L"you", widen(live[k].state),
                                   live[k].action_time, live[k].pos_x, widen(want[k].state), want[k].action_time, want[k].pos_x);
  send<LogLevel::Warning>(STR("[situation] {}: {}\n"), widen(sit.name), session.drift_text);
}

} // namespace

// ---- public ----

void situation::afterFrame(AREDGameState_Battle *) {
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return;
  capture(engine);

  if (tag.active) {
    if (buffer.empty() || buffer.back().frame < tag.frame) {
      tag.active = false;
      notice(L"Tag cancelled: the replay moved back before the tagged frame");
    } else if (buffer.back().frame - tag.frame >= MAX_TAG_FRAMES) {
      notice(finishTag());
    }
  }

  if (session.active && getGameMode() == GAME_MODE_TRAINING) checkDrift(engine);
  if (session.active && session.sit.auto_reset && getGameMode() == GAME_MODE_TRAINING) {
    const int frames = actionset::framesSinceRebuild();
    if (frames < 0) {
      session.active = false; // something else rebuilt or the battle restarted
    } else if (frames >= session.sit.lead_in + session.sit.length + RESET_GRACE) {
      reset_due = true;
    }
  }
}

void situation::beforeTick() {
  if (!reset_due) return;
  reset_due = false;
  if (!session.active) return;
  logRep("auto");
  const std::wstring last = reveal ? revealText() : L"";
  const std::wstring error = startRep();
  if (!error.empty()) notice(error);
  else if (!last.empty()) notice(last);
}

void situation::toggleTag() {
  if (tag.active) {
    notice(finishTag());
    return;
  }
  if (buffer.empty()) {
    notice(L"Nothing to tag yet (wait for the round to start)");
    return;
  }
  tag.active = true;
  tag.frame = buffer.back().frame;
  tag.takeover = -1;
  tag.replay = getGameMode() == GAME_MODE_REPLAY;
  const int you = buffer.back().side[you_side].chara;
  notice(std::format(L"Tag start at frame {}, practising as {} (P{}): T ends", tag.frame, widen(charaFolder(you)), you_side + 1));
}

void situation::markTakeover() {
  if (!tag.active || buffer.empty()) {
    notice(L"Press T first to start a tag, then I where you want to take over");
    return;
  }
  tag.takeover = buffer.back().frame;
  notice(std::format(L"You take over here: {} frames after the tag start", tag.takeover - tag.frame));
}

void situation::toggleYouSide() {
  you_side = 1 - you_side;
  std::wstring who;
  if (!buffer.empty()) who = L" (" + widen(charaFolder(buffer.back().side[you_side].chara)) + L")";
  notice(std::format(L"You are P{}{}", you_side + 1, who));
}

int situation::youSide() { return you_side; }

namespace {

std::wstring finishTag() {
  tag.active = false;
  if (buffer.empty()) return L"Tag lost: nothing captured";
  // find the tagged frame
  size_t tagged = buffer.size();
  for (size_t i = buffer.size(); i-- > 0;) {
    if (buffer[i].frame == tag.frame) {
      tagged = i;
      break;
    }
  }
  if (tagged == buffer.size()) return L"Tag lost: the tagged frame is no longer in memory";
  const size_t end = buffer.size() - 1;
  for (size_t i = tagged + 1; i <= end; ++i) {
    if (buffer[i].frame != buffer[i - 1].frame + 1 || buffer[i].round != buffer[tagged].round) {
      return L"Tag discarded: frames are missing in the span (seek or round end while tagging?)";
    }
  }

  // buttons newly pressed by `side` on the PRESS_WINDOW frames up to and including k (frames missing from memory count
  // as press-free)
  auto recentPresses = [&](size_t k, int side) -> uint16_t {
    uint16_t pressed = 0;
    for (size_t j = k + 1; j-- > 0 && k - j < static_cast<size_t>(PRESS_WINDOW);) {
      if (j == 0 || buffer[j - 1].frame != buffer[j].frame - 1) break;
      const uint16_t now = static_cast<uint16_t>(buffer[j].side[side].input) & BUTTON_BITS;
      const uint16_t before = static_cast<uint16_t>(buffer[j - 1].side[side].input) & BUTTON_BITS;
      pressed |= now & ~before;
    }
    return pressed;
  };
  // Round-start lock (replays): the clock hasn't started and nobody can act; a press made now comes out on the first
  // free frame. Training has no lock, so starting earlier would make it come out early instead: the start stays on the
  // last lock frame and the press is fed again on the next frame (below).
  // Detected as: replay, round timer still full (99 s) and not moving. The full-timer check keeps super-flash freezes
  // and the frozen training timer out of it.
  auto inLock = [&](size_t k) {
    return tag.replay && k > 0 && buffer[k].timer == ROUND_TIMER_FULL && buffer[k - 1].timer == ROUND_TIMER_FULL;
  };

  // A tag inside the round-start lock moves forward to the lock's last frame: training has no lock, so anything recorded
  // during it (held directions, buffered presses) would come out early (found 13 Dec 2026: a tag 26 frames before the
  // round began)
  size_t tag_moved = 0;
  while (inLock(tagged) && tagged < end && inLock(tagged + 1)) {
    ++tagged;
    ++tag_moved;
  }
  if (tag_moved) {
    send<LogLevel::Verbose>(STR("[situation] tag was inside the round-start lock: moved forward {} frames\n"), tag_moved);
  }

  // where you take over (I): default the tag start; never before it, and never inside the round-start lock
  size_t handover = tagged;
  if (tag.takeover >= 0) {
    for (size_t i = tagged; i <= end; ++i) {
      if (buffer[i].frame == tag.takeover) handover = i;
    }
  }
  while (inLock(handover) && handover < end && inLock(handover + 1)) ++handover;

  // no half actions and no buffered presses: move the start back to the latest frame where both characters are in
  // neutral or a reaction, with no button pressed just before
  size_t start = tagged;
  std::array<uint16_t, 2> repress{};
  while (true) {
    const Frame &f = buffer[start];
    if (actionset::rebuildable(f.side[0]) && actionset::rebuildable(f.side[1])) {
      const std::array<uint16_t, 2> presses = {recentPresses(start, 0), recentPresses(start, 1)};
      if (!presses[0] && !presses[1]) break;
      if (inLock(start)) {
        repress = presses;
        break;
      }
    }
    if (start == 0 || tagged - start >= static_cast<size_t>(actionset::MAX_MOVE_BACK) ||
        buffer[start - 1].frame != f.frame - 1 || buffer[start - 1].round != f.round) {
      return std::format(L"Not saved: no frame in the {} before the tag where both characters are grounded, in neutral or a "
                         L"reaction, and not holding a fresh button press",
                         tagged - start);
    }
    --start;
  }

  const Frame &s0 = buffer[start];
  const int you = you_side, opp = 1 - you_side;

  // A press held through the lock: make it a fresh press on the frame after the start. The history must show the button
  // up at the start (current and previous RECFLG, and the newest history entry), or the game sees it as still held.
  std::array<InputHistory, 2> history = s0.history;
  for (int s = 0; s < 2; ++s) {
    if (!repress[s]) continue;
    for (int member = 0; member < 3; ++member) {
      uint8_t *a = history[s].data() + member * 0x7E;
      auto clear = [&](size_t off) {
        uint16_t v;
        std::memcpy(&v, a + off, 2);
        v = static_cast<uint16_t>(v & ~repress[s]);
        std::memcpy(a + off, &v, 2);
      };
      clear(0x0); // m_PreRecFlg
      clear(0x2); // m_CurRecFlg
      uint16_t index;
      std::memcpy(&index, a + 0x7C, 2);
      if (index < 30) clear(0x4 + index * 2); // m_RecFlgList[m_CurIndex]
    }
    send<LogLevel::Verbose>(STR("[situation] P{} held 0x{:04X} through the round-start lock: pressed again on the first frame\n"), s + 1,
                            static_cast<unsigned>(repress[s]));
  }
  const int lead_in = static_cast<int>(handover - start);
  const int length = static_cast<int>(end - handover);
  const int stage_mid = s0.camera.stage_recorded ? s0.camera.stage_mid : 0;

  // facing-relative inputs: the input fed on frame j is read with the facing the character had after frame j - 1
  std::vector<uint16_t> you_inputs, opp_inputs;
  for (size_t j = start + 1; j <= end; ++j) {
    const Frame &prev = buffer[j - 1];
    const Frame &cur = buffer[j];
    for (int s : {you, opp}) {
      uint16_t flags = static_cast<uint16_t>(cur.side[s].input);
      if (j == start + 1) flags |= repress[s];
      if (prev.side[s].facing) flags = mirror(flags);
      (s == you ? you_inputs : opp_inputs).push_back(flags);
    }
  }
  const std::vector<uint16_t> lead(you_inputs.begin(), you_inputs.begin() + lead_in);
  const std::vector<uint16_t> reference(you_inputs.begin() + lead_in, you_inputs.end());

  const int you_chara = s0.side[you].chara, opp_chara = s0.side[opp].chara;
  const std::string id = randomId();
  const std::string stamp = localTime("%Y%m%d_%H%M%S");
  const std::string name = std::format("{} vs {} - {} (round {})", charaFolder(you_chara), charaFolder(opp_chara),
                                       buffer[handover].side[opp].state, buffer[handover].round);
  const fs::path folder = libraryDir() / "situations" / charaFolder(you_chara) / charaFolder(opp_chara) / (stamp + "_" + id);
  std::error_code ec;
  fs::create_directories(folder, ec);
  if (ec) return L"Not saved: could not create " + folder.wstring();

  {
    std::ofstream f(folder / "situation.json", std::ios::out | std::ios::trunc | std::ios::binary);
    if (!f) return L"Not saved: could not write situation.json";
    const auto &cam = s0.camera;
    f << "{\n"
      << "  \"schema\": " << SCHEMA << ",\n"
      << "  \"id\": " << jsonlite::quote(id) << ",\n"
      << "  \"name\": " << jsonlite::quote(name) << ",\n"
      << "  \"notes\": \"\",\n"
      << "  \"tags\": [],\n"
      << "  \"created\": " << jsonlite::quote(localTime("%Y-%m-%dT%H:%M:%S")) << ",\n"
      << "  \"game_build\": " << jsonlite::quote(GAME_BUILD) << ",\n"
      << "  \"characters\": { \"you\": " << you_chara << ", \"opponent\": " << opp_chara << " },\n"
      << "  \"captured_slot\": { \"you\": \"p" << (you + 1) << "\" },\n"
      << "  \"length_frames\": " << length << ",\n"
      << "  \"start\": {\n"
      << "    \"method\": \"semantic\",\n"
      << "    \"frames_before_tag\": " << lead_in << ",\n"
      << "    \"stage_relative\": true,\n"
      << "    \"camera\": { \"center\": " << (cam.center - stage_mid) << ", \"left\": " << (cam.left - stage_mid)
      << ", \"right\": " << (cam.right - stage_mid) << " },\n"
      << "    \"you\": " << sideJson(s0.side[you], stage_mid, "    ") << ",\n"
      << "    \"opponent\": " << sideJson(s0.side[opp], stage_mid, "    ") << ",\n"
      << "    \"input_history\": {\n"
      << "      \"you\": " << jsonlite::quote(historyHex(history[you])) << ",\n"
      << "      \"opponent\": " << jsonlite::quote(historyHex(history[opp])) << "\n"
      << "    },\n"
      << "    \"pressed_again\": { \"you\": \"" << hex(repress[you], 4) << "\", \"opponent\": \"" << hex(repress[opp], 4) << "\" }\n"
      << "  },\n"
      << "  \"source\": { \"kind\": \"" << (tag.replay ? "replay" : "training") << "\", \"round\": " << buffer[tagged].round
      << ", \"game_frame\": " << buffer[tagged].frame << ", \"stage_mid\": " << stage_mid << " },\n"
      << "  \"reset\": { \"mode\": \"auto\", \"after_frames\": " << length << " },\n"
      << "  \"opponent\": { \"script\": \"opponent.txt\", \"then\": \"idle\" },\n"
      << "  \"you\": { \"lead_in\": \"you_lead_in.txt\", \"reference\": \"you_reference.txt\" },\n"
      << "  \"as_recorded_note\": \"original inputs for the drift check; edit the .txt scripts, not this\",\n"
      << "  \"as_recorded\": {\n"
      << "    \"you\": " << rleJson(you_inputs) << ",\n"
      << "    \"opponent\": " << rleJson(opp_inputs) << "\n"
      << "  }\n"
      << "}\n";
  }

  // the editable scripts, as Eddienput playback files (eddie.h)
  {
    const std::string who = std::format("{} vs {}, round {}", charaFolder(you_chara), charaFolder(opp_chara), buffer[handover].round);
    const std::string facing = "Directions are relative to this character's facing (6 = forward), like Eddienput's P1 side.";
    struct Script {
      const char *file;
      const std::vector<uint16_t> &frames;
      std::vector<std::string> comments;
    } scripts[] = {
        {"opponent.txt", opp_inputs,
         {"Opponent (" + charaFolder(opp_chara) + "), " + who + ": from the situation's start frame, " +
              std::to_string(opp_inputs.size()) + " frames.",
          "You take over after " + std::to_string(lead_in) + " frames.", facing,
          "Edit freely (startmix / option <weight> / endmix for a random mixup per rep). When it runs out, \"then\" in",
          "situation.json decides what follows: idle, block, crouch_block or dummy."}},
        {"you_lead_in.txt", lead,
         {"You (" + charaFolder(you_chara) + "), " + who + ": your inputs from the start frame until you take over (" +
              std::to_string(lead_in) + " frames).",
          facing}},
        {"you_reference.txt", reference,
         {"You (" + charaFolder(you_chara) + "), " + who + ": what you did after the takeover in the original (" +
              std::to_string(reference.size()) + " frames). Not played; kept for comparison.",
          facing}},
    };
    for (const auto &sc : scripts) {
      std::ofstream f(folder / sc.file, std::ios::out | std::ios::trunc | std::ios::binary);
      if (!f) return L"Not saved: could not write " + widen(sc.file);
      f << eddie::write(sc.frames, sc.comments);
    }
  }

  // context.csv: per-frame state for checking playback later (offset 0 = start frame, tag at frames_before_tag)
  {
    std::ofstream f(folder / "context.csv", std::ios::out | std::ios::trunc);
    if (f) {
      f << "offset,game_frame,timer";
      for (const char *p : {"you", "opp"}) {
        f << ',' << p << "_state," << p << "_action_time," << p << "_pos_x," << p << "_pos_y," << p << "_vel_x," << p << "_hp,"
          << p << "_tension," << p << "_risc," << p << "_can_act," << p << "_in_hitstun," << p << "_in_blockstun," << p << "_input";
      }
      f << '\n';
      const size_t first = start >= static_cast<size_t>(CONTEXT_BEFORE) ? start - CONTEXT_BEFORE : 0;
      for (size_t i = first; i <= end; ++i) {
        const Frame &fr = buffer[i];
        if (fr.round != s0.round) continue;
        f << static_cast<long long>(i) - static_cast<long long>(start) << ',' << fr.frame << ',' << fr.timer;
        for (int s : {you, opp}) {
          const SideState &x = fr.side[s];
          f << ',' << x.state << ',' << x.action_time << ',' << (x.pos_x - stage_mid * 1000) << ',' << x.pos_y << ',' << x.vel_x << ','
            << x.hp << ',' << x.tension << ',' << x.risc << ',' << (x.can_act ? 1 : 0) << ',' << (x.in_hitstun ? 1 : 0) << ','
            << (x.in_blockstun ? 1 : 0) << ',' << hex(static_cast<unsigned>(x.input), 4);
        }
        f << '\n';
      }
    }
  }

  send<LogLevel::Verbose>(STR("[situation] saved {} ({} frames before the tag, {} after)\n"), folder.wstring(), lead_in, length);
  return std::format(L"Saved {} ({} frames, start moved back {}{})", widen(name), length, lead_in,
                     tag_moved ? std::format(L", tag moved {} frames to the end of the round-start lock", tag_moved) : std::wstring());
}

} // namespace

namespace {

std::wstring loadFolder(const fs::path &folder) {
  if (session.active) logRep("switched");
  Loaded loaded;
  std::string error;
  if (!loadFile(folder, loaded, error)) {
    session.active = false;
    return L"Could not load " + folder.filename().wstring() + L": " + widen(error);
  }
  session.sit = std::move(loaded);
  session.reps = 0;
  session.active = true;
  const std::wstring rep_error = startRep();
  if (!rep_error.empty()) return rep_error;
  return widen(session.sit.name) + (session.sit.build_mismatch ? L" (saved on another game version)" : L"");
}

std::string seconds(int frames) { return std::format("{:.1f} s", frames / 60.0); }

} // namespace

std::wstring situation::toggleLibrary() {
  if (library.open) {
    library.open = false;
    return L"";
  }
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  library = Library{};
  library.you = engine->players[you_side].entity->chara_id;
  library.opp = engine->players[1 - you_side].entity->chara_id;
  for (const auto &folder : listFolder(library.you, library.opp)) {
    Entry e;
    e.folder = folder;
    Loaded l;
    std::string error;
    if (loadFile(folder, l, error)) {
      e.name = l.name;
      e.created = l.created;
      e.lead_in = l.lead_in;
      e.length = l.length;
    } else {
      e.name = folder.filename().string();
      e.error = error;
    }
    library.all.push_back(std::move(e));
  }
  Library::View all{"All", {}};
  for (size_t i = 0; i < library.all.size(); ++i) all.items.push_back(i);
  library.views.push_back(std::move(all));
  loadDecks();
  // reopen on the deck last used, if it still has situations here
  int start_view = 0;
  for (size_t v = 0; v < library.views.size(); ++v) {
    if (library.views[v].name == last_view) start_view = static_cast<int>(v);
  }
  showView(start_view);
  library.open = true;
  return L"";
}

bool situation::libraryOpen() { return library.open; }

std::wstring situation::toggleReveal() {
  reveal = !reveal;
  return reveal ? L"Reveal on: after each rep, shows which mixup option came up" : L"Reveal off";
}

std::wstring situation::libraryKeys(bool up, bool down, bool left, bool right, bool select) {
  if (!library.open) return L"";
  const int views = static_cast<int>(library.views.size());
  if ((left || right) && views > 1) showView((library.view + (right ? 1 : views - 1)) % views);
  const int n = static_cast<int>(library.entries.size());
  if (n == 0) return L"";
  if (up) library.cursor = (library.cursor + n - 1) % n;
  if (down) library.cursor = (library.cursor + 1) % n;
  if (!select) return L"";
  const Entry &e = library.entries[library.cursor];
  if (!e.error.empty()) return L"Can't load " + widen(e.name) + L": " + widen(e.error);
  // the characters could have changed under the open list (character select is outside training, but be safe)
  auto *engine = asw_engine::get();
  if (!engine || !engine->players[0].entity || !engine->players[1].entity) return L"No battle";
  library.open = false;
  return loadFolder(e.folder);
}

situation::LibraryView situation::libraryView() {
  LibraryView view;
  if (!library.open) return view;
  const int n = static_cast<int>(library.entries.size());
  view.title = std::format(L"Library: {}   (you P{})", folderLabel(library.you, library.opp), you_side + 1);
  if (library.views.size() > 1) {
    view.title += std::format(L"   < {} >   ({} of {})", widen(library.views[library.view].name), library.view + 1, library.views.size());
  }
  if (n == 0) {
    view.rows.push_back({L"No situations for this matchup yet. Tag some with T (Y switches your side).", false, false});
    view.footer = L"[L close]";
    return view;
  }
  // scroll so the cursor stays in the window
  int first = std::clamp(library.cursor - LIBRARY_ROWS / 2, 0, std::max(0, n - LIBRARY_ROWS));
  for (int i = first; i < std::min(n, first + LIBRARY_ROWS); ++i) {
    const Entry &e = library.entries[i];
    LibraryRow row;
    row.loaded = session.active && e.folder == session.sit.folder;
    row.broken = !e.error.empty();
    std::string when = e.created.size() >= 16 ? e.created.substr(0, 10) + " " + e.created.substr(11, 5) : e.created;
    row.text = row.broken ? widen(std::format("{}   (can't load: {})", e.name, e.error))
                          : widen(std::format("{}{}   {} watch + {} play   {}", row.loaded ? "> " : "", e.name, seconds(e.lead_in),
                                              seconds(e.length), when));
    view.rows.push_back(std::move(row));
  }
  view.cursor = library.cursor - first;
  view.footer = std::format(L"{} / {}   [Up/Down choose   {}Enter load   L close]", library.cursor + 1, n,
                            library.views.size() > 1 ? L"Left/Right deck   " : L"");
  return view;
}

std::wstring situation::reset() {
  if (!session.active) return L"No situation loaded (L opens the library)";
  logRep("reset");
  // edited in a text editor since it was loaded: read it again (Phase 5 editing is done in the file)
  std::wstring reloaded;
  std::error_code ec;
  auto newest = fs::last_write_time(session.sit.folder / "situation.json", ec);
  for (const char *file : {"opponent.txt", "you_lead_in.txt", "you_reference.txt"}) {
    std::error_code ec2;
    const auto t = fs::last_write_time(session.sit.folder / file, ec2);
    if (!ec2) newest = std::max(newest, t);
  }
  if (newest != session.sit.mtime && !ec) {
    Loaded fresh;
    std::string error;
    if (!loadFile(session.sit.folder, fresh, error)) {
      reloaded = L"  (edit not loaded, playing the previous version: " + widen(error) + L")";
    } else {
      const int reps = session.reps;
      session.sit = std::move(fresh);
      session.reps = reps;
      reloaded = L"  (reloaded edits)";
    }
  }
  const std::wstring last = reveal ? revealText() : L"";
  const std::wstring error = startRep();
  if (!error.empty()) return error;
  return std::format(L"Rep {}{}{}", session.reps, reloaded, last.empty() ? L"" : L"   " + last);
}

std::wstring situation::close() {
  if (!session.active) return L"";
  logRep("closed");
  session.active = false;
  reset_due = false;
  actionset::stopPlayback();
  return L"Situation closed";
}

bool situation::active() { return session.active; }

void situation::stop() {
  library.open = false;
  tag.active = false;
  reset_due = false;
  session.active = false;
  buffer.clear();
}

std::wstring situation::pollNotice() {
  std::wstring out;
  out.swap(pending_notice);
  return out;
}

std::wstring situation::statusLine() {
  if (tag.active && !buffer.empty()) {
    const std::wstring takeover = tag.takeover < 0 ? L"takeover at start" : std::format(L"takeover at +{}", tag.takeover - tag.frame);
    return std::format(L"TAG  {} / {}  as P{}   {}   [I takeover here  T end]", buffer.back().frame - tag.frame, MAX_TAG_FRAMES,
                       you_side + 1, takeover);
  }
  if (session.active && getGameMode() == GAME_MODE_TRAINING) {
    const int f = actionset::framesSinceRebuild();
    const auto &sit = session.sit;
    std::wstring phase;
    if (f < 0) phase = L"";
    else if (f < sit.lead_in) phase = std::format(L"WATCH {}", sit.lead_in - f);
    else phase = std::format(L"GO {} / {}", f - sit.lead_in, sit.length);
    std::wstring line = std::format(L"{}   rep {}   {}   [F9 reset  L library  H close]", phase, session.reps, widen(sit.name));
    if (session.drift_frame >= 0) line = session.drift_text + L"   " + line;
    return line;
  }
  return L"";
}
