#pragma once
// Stand-in for event_log.cpp in the situation desk tests (the extractor itself is tested by events_test.cpp)
#include "event_log.h"
// situation.cpp grades reps: the real extractor and grading code, compiled into the same test
#include "../../StriveFrameData/src/events.cpp"
#include "../../StriveFrameData/src/grading.cpp"
namespace event_log {
inline void afterFrame() {}
inline void reset() {}
inline void beginRep(int, const std::string &) {}
inline std::string endRep(std::vector<events::Event> *out) {
  if (out) out->clear();
  return "";
}
inline void discardRep() {}
inline std::wstring toggleFeed() { return L""; }
inline bool feedOn() { return false; }
inline std::vector<std::wstring> feedLines() { return {}; }
} // namespace event_log
