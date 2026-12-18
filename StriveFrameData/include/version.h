#pragma once

// Situation Library release version. Bump this for every release (tools/package_release.py reads it from here).
#define SITUATION_LIBRARY_VERSION "0.1.0"

// Wide copy for UE4SS strings. STR() pastes L onto its argument without expanding it, so it can't take the macro.
#define SITUATION_LIBRARY_WIDEN_(s) L##s
#define SITUATION_LIBRARY_WIDEN(s) SITUATION_LIBRARY_WIDEN_(s)
#define SITUATION_LIBRARY_VERSION_W SITUATION_LIBRARY_WIDEN(SITUATION_LIBRARY_VERSION)
