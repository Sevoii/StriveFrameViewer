#pragma once

#include "events.h"

#include <string>
#include <vector>

/*
  Event log: runs the event extractor (events.h) on the live game and writes what it finds.

  Every simulated frame in training mode and offline replays, the game is read into an events::EvFrame and fed to one
  extractor. Its events go to up to three places:
    - Situation reps: from the rebuild to the end of the rep, kept in memory and written when the rep ends to
        StriveFrameViewer_library/reps/<time>_<situation id>_<rep>.jsonl
      Sides are "you" / "opponent"; "f" counts frames from the rebuild (the lead-in starts at 1). reps.jsonl gets an
      "events" field with that file's path, relative to the library folder.
    - F10 recordings: events_<time>.jsonl next to dump_<time>.csv. Sides are "p1" / "p2"; "f" is the CSV row.
    - The on-screen event feed (N toggles, training and replays): the last few events, newest at the bottom.
  "gf" is always the engine's GameFrame. Events about a move's end (active_end, whiff) are written when the move ends,
  after events of later frames: sort by "f" when reading.

  The extractor is reset when the game frame goes backwards (replay seek or rewind, new match), when the round
  changes, and when a rep starts (the rebuild moves both characters at once).
*/
namespace event_log {

// after every simulated frame (training or offline replay), after the frame bar and the recorder have sampled
void afterFrame();
// drop everything in flight (mode change, match start)
void reset();

// situation reps (situation.cpp): beginRep right after a rebuild; endRep when the rep is logged. endRep writes the
// rep's events and returns the file's path relative to the library folder ("" if nothing was written); `out`, if
// given, gets the events (engine sides, "f" in rep frames, sorted by frame) for grading.
void beginRep(int you_side, const std::string &situation_id);
std::string endRep(std::vector<events::Event> *out = nullptr);
void discardRep();

// N: on-screen event feed on/off; returns the notice
std::wstring toggleFeed();
bool feedOn();
std::vector<std::wstring> feedLines();

} // namespace event_log
