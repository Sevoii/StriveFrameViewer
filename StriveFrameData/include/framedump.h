#pragma once

#include <string>

class AREDGameState_Battle;

/*
  Per-frame recorder (F10 toggles, training and replay).

  Each recording writes two files to <Win64>/StriveFrameViewer_dumps/:

    dump_<time>.csv   one row per simulated frame with every field the mod already knows how to read
                      (positions, action/state names, hitstun/blockstun, invuln, cancel flags, inputs, ...)

    raw_<time>.bin    a delta-encoded copy of both players' asw_player memory, asw_state, the first 0x10000 bytes of
                      asw_engine and the first 0x4000 of asw_scene, every frame.
                      Used offline to find fields nobody has mapped yet (health, tension, burst, RISC, combo
                      counter, timer) by correlating value changes with what happened on screen.

    events_<time>.jsonl  the events found while recording (event_log.h), with "f" = the CSV row.

  The last six CSV columns (14 Dec 2026) are the frame bar's active test per side: p1_hitbox_active,
  p1_projectile_active, p1_old_projectile_active, then the same for p2. They come last so older column positions hold.

  Raw format (little endian):
    "SFVRAW1\0"
    u32 region_count, then per region: u8 id, u32 size, char[32] name
    records until EOF:
      u32 magic 0x52465246 ('FRFR'), i32 game_frame, u32 csv_row
      per region: u8 id, u8 ok, u32 change_count, change_count x (u32 offset, u32 value)
    The first record of a file lists every non-zero dword; after that only changed dwords.
    ok = 0 means the region could not be read that frame (all its values unknown until the next full read).
*/
namespace framedump {

void toggle(AREDGameState_Battle *GameState);
bool recording();
int rowsWritten();

// call after every UpdateBattleSub; records one row when GameFrame moved (forward or back)
void afterUpdate(AREDGameState_Battle *GameState);

// stop and close files (mode change, match start)
void stop();

// the <time> part of the current recording's file names ("" when not recording)
std::string currentStamp();

} // namespace framedump
