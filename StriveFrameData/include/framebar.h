#pragma once

#include "common.h"

class FrameBar {
  PIMPL

public:
  ~FrameBar();
  FrameBar();
  void addFrame();
  void reset();
  void draw();
};
// The frame bar's own per-frame "active" test, shared with the event extractor (event_log.cpp): whether each side's
// hitbox (or throw) is active, and whether a projectile it owns is active, from the current move or an earlier one.
// Filled once per simulated frame while a round is active; game_frame says which frame it describes.
namespace framebar {
struct ActiveSample {
  int game_frame = -1;
  bool hitbox[2] = {};
  bool projectile[2] = {};
  bool old_projectile[2] = {};
};
const ActiveSample &lastActive();
} // namespace framebar
