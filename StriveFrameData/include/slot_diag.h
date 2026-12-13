#pragma once

class asw_rollback;

/*
  Slot diagnostic (Phase 1, step 2 of the Situation Library plan): can a rollback snapshot outlive its session?

  A snapshot slot is the game's SBackupData (asw_rollback::SLOT_SIZE bytes) plus buffers the rollback manager
  allocated in its constructor. Anything in it that is a raw address is only valid in the session that made it.
  This writes one slot's SBackupData to disk together with a census of every 8-byte value in it that points at
  readable memory, and what it points into:

    module   inside GGST-Win64-Shipping.exe (vtables, statics): fixable on load by RVA
    store    the rollback manager object or its own slot array
    engine / state / p1 / p2 / entity N   live battle objects
    heap     any other allocation (alloc base + offset, region size)

  Files, in <Win64>/StriveFrameViewer_dumps/:
    slotdiag_<time>_<label>_f<frame>.bin   the raw SBackupData bytes
    slotdiag_<time>_<label>_f<frame>.csv   one row per pointer-like value
    slotdiag_<time>_<label>_f<frame>.txt   addresses of the known objects and per-class counts

  The round-start slot is the same moment every time a replay's round 1 starts, so dumping it in two game sessions
  and diffing the .bin files separates session-specific addresses from real game state.
*/
namespace slotdiag {

// returns false if nothing could be written
bool dump(const asw_rollback *store, int slot, int game_frame, const char *label);

} // namespace slotdiag
