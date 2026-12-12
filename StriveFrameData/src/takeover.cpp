#include "takeover.h"

#include "arcsys.h"
#include "sigscan.h"

#include <DynamicOutput/Output.hpp>
#include <UnrealDef.hpp>

#include <exception>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;

namespace {

constexpr uint8_t PAD_ID_MAX = 4; // 0..3 are real controllers, 4 is the CPU

using get_key_controler_t = void *(*)(void *system, int pad);   // AASystemRED key controller for a PAD_ID
using key_controler_vfunc_t = uint32_t (*)(void *controler);    // pure GAMEKEY_FLAG bits
using game_key_to_rec_flag_t = uint16_t (*)(int pad, uint32_t game_key, bool flag);

void **system_global = nullptr;      // AASystemRED*, as the game's replay code loads it
get_key_controler_t get_key_controler = nullptr;
int key_vfunc_offset = 0;             // vtable byte offset of the key getter (0x48 on the Dec 2026 patch)
game_key_to_rec_flag_t game_key_to_rec_flag = nullptr;
uint8_t *keymap_is_battle = nullptr; // the byte "GetNowKeyMappingBattle" returns

bool ready = false;
bool playback_allowed = false;
int controlled_side = -1;

} // namespace

bool takeover::init() {
  try {
    /*
      The game's own "pad -> RECFLG" sequence, inside the replay manager (RVA 0xBD8169, also at 0xBD82F7):
        mov rcx, [rip+X]        ; AASystemRED*
        mov edx, r12d           ; PAD_ID
        call GetKeyControler    ; returns system->m_BattleKey[pad] (+0x1F8) for pads 0..4
        mov rcx, rax
        mov rdx, [rax]
        call [rdx+48h]          ; pure key flags
        xor r8d, r8d
        mov ecx, r12d
        mov edx, eax
        call GameKeyToRecFlag
      Taking everything from one site keeps the four pieces consistent with each other.
    */
    const auto site = sigscan::get().scan(
        "\x48\x8B\x0D\x00\x00\x00\x00\x41\x8B\xD4\xE8\x00\x00\x00\x00\x48\x8B\xC8\x48\x8B\x10\xFF\x52\x48\x45\x33\xC0\x41\x8B\xCC\x8B\xD0\xE8",
        "xxx????xxxx????xxxxxxxx?xxxxxxxxx");
    system_global = static_cast<void **>(get_rip_relative(site + 3));
    get_key_controler = reinterpret_cast<get_key_controler_t>(get_rip_relative(site + 11));
    key_vfunc_offset = *reinterpret_cast<const uint8_t *>(site + 23);
    game_key_to_rec_flag = reinterpret_cast<game_key_to_rec_flag_t>(get_rip_relative(site + 33));

    /*
      In the key mapping lookup GameKeyToRecFlag uses (RVA 0xD41EE1):
        call GetNowKeyMappingBattle ; movzx eax, byte [rip+X] ; ret
        test al, al
        jne  <battle layout>
        call <other flag>
        ...
      In replay mode the flag is off, so pad buttons map to replay controls. It is forced on around our call.
    */
    const auto mapping = sigscan::get().scan(
        "\xE8\x00\x00\x00\x00\x84\xC0\x75\x00\xE8\x00\x00\x00\x00\x84\xC0\x75\x00\x48\x6B\xCD\x2C\x48\x03\x0D",
        "x????xxx?x????xxx?xxxxxxx");
    const auto getter = reinterpret_cast<uintptr_t>(get_rip_relative(mapping + 1));
    const auto *g = reinterpret_cast<const uint8_t *>(getter);
    if (g[0] != 0x0F || g[1] != 0xB6 || g[2] != 0x05 || g[7] != 0xC3) {
      send<LogLevel::Warning>(STR("[takeover] key mapping flag getter has an unexpected shape, takeover disabled\n"));
      return false;
    }
    keymap_is_battle = static_cast<uint8_t *>(get_rip_relative(getter + 3));
  } catch (const std::exception &) {
    send<LogLevel::Warning>(STR("[takeover] signature scan failed, takeover disabled\n"));
    return false;
  }

  if (key_vfunc_offset == 0 || (key_vfunc_offset & 7) != 0) {
    send<LogLevel::Warning>(STR("[takeover] unexpected key getter vtable offset {:#x}, takeover disabled\n"), key_vfunc_offset);
    return false;
  }

  ready = true;
  send<LogLevel::Verbose>(STR("[takeover] ready (key getter at vtable +{:#x})\n"), key_vfunc_offset);
  return true;
}

bool takeover::available() { return ready; }

void takeover::disable() {
  ready = false;
  controlled_side = -1;
}

int takeover::side() { return controlled_side; }

void takeover::setSide(int side) {
  controlled_side = (ready && (side == 0 || side == 1)) ? side : -1;
}

bool takeover::active() { return ready && playback_allowed && controlled_side >= 0; }

void takeover::setPlaybackAllowed(bool allowed) { playback_allowed = allowed; }

bool takeover::owns(const asw_inputs *analyzer) {
  if (!active() || !analyzer) return false;
  auto *engine = asw_engine::get();
  if (!engine) return false;
  // engine->inputs is asw_inputs[6] at +0x3868, index = side * 3 + team member
  const auto *first = reinterpret_cast<const asw_inputs *>(reinterpret_cast<const char *>(engine) + 0x3868) + controlled_side * 3;
  return analyzer >= first && analyzer < first + 3;
}

uint16_t takeover::liveRecFlag() {
  if (!ready || !system_global || !*system_global) return 0;

  uint8_t pad = 0;
  if (GWorld && *GWorld) {
    if (auto *common = (*GWorld)->OwningGameInstance) pad = common->MainQuadrant;
  }
  if (pad >= PAD_ID_MAX) pad = 0;

  void *controler = get_key_controler(*system_global, pad);
  if (!controler) return 0;
  auto *vtable = *reinterpret_cast<void ***>(controler);
  const auto get_key = reinterpret_cast<key_controler_vfunc_t>(vtable[key_vfunc_offset / sizeof(void *)]);
  const uint32_t key = get_key(controler);

  const uint8_t saved = *keymap_is_battle;
  *keymap_is_battle = 1;
  const uint16_t rec = game_key_to_rec_flag(pad, key, false);
  *keymap_is_battle = saved;
  return rec;
}
