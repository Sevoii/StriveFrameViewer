#pragma once

#include <string>

/*
  Debug key G (training mode): find the training-mode options by name (build plan Phase 3, 13 Dec 2026).

  The options (HP recovery, tension and burst refill, RISC level, counter hit) are not in the battle memory the
  recorder captures: an F10 capture with menu changes showed nothing that changed once at the menu boundaries. They
  live in an Unreal object, so this walks every live UObject through UE4SS and writes
    <Win64>/StriveFrameViewer_dumps/objects_<time>.txt
  with every object whose class or name contains "Training" and all of its property values (as Unreal exports them
  to text), followed by the class names of objects containing "Setting" (names only, to keep the file readable).
  Dump, change one option in the training menu, dump again: the difference names the field.
*/
namespace objectdump {

// returns a one-line result for the on-screen notice
std::wstring dumpTrainingObjects();

} // namespace objectdump
