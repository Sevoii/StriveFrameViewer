#include "slot_diag.h"

#include "arcsys.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <UnrealDef.hpp>

#include <Windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <vector>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;

namespace {

// no C++ objects in here: __try cannot share a function with destructors
bool safe_copy(void *dst, const void *src, size_t n) {
  if (!src) return false;
  __try {
    memcpy(dst, src, n);
    return true;
  } __except (EXCEPTION_EXECUTE_HANDLER) {
    return false;
  }
}

std::string timestamp() {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);
  return buf;
}

std::string hex(uint64_t v) {
  char buf[24];
  std::snprintf(buf, sizeof(buf), "0x%llX", static_cast<unsigned long long>(v));
  return buf;
}

struct Known {
  uintptr_t base;
  size_t size;
  std::string name;
  std::string cls;
};

// Sizes are generous upper bounds: anything inside is reported as "<name> +offset" for reading, not trusted.
std::vector<Known> knownObjects(const asw_rollback *store) {
  std::vector<Known> known;

  const auto module = reinterpret_cast<uintptr_t>(GetModuleHandleW(nullptr));
  if (module) {
    const auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(module);
    const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(module + dos->e_lfanew);
    known.push_back({module, nt->OptionalHeader.SizeOfImage, "exe", "module"});
  }

  known.push_back({reinterpret_cast<uintptr_t>(store), asw_rollback::OBJECT_SIZE, "rollback_manager", "store"});
  if (store->BackupData) {
    known.push_back({reinterpret_cast<uintptr_t>(store->BackupData),
                     static_cast<size_t>(store->MaxBackupFrame) * asw_rollback::SLOT_SIZE, "slot_array", "store"});
  }

  if (auto *engine = asw_engine::get()) {
    known.push_back({reinterpret_cast<uintptr_t>(engine), 0x8000, "engine", "engine"});
    for (int side = 0; side < 2; ++side) {
      if (auto *p = engine->players[side].entity) {
        known.push_back({reinterpret_cast<uintptr_t>(p), 0x12000, side == 0 ? "p1" : "p2", side == 0 ? "p1" : "p2"});
      }
    }
    int count = engine->entity_count;
    if (count < 0) count = 0;
    if (count > 107) count = 107;
    for (int i = 0; i < count; ++i) {
      auto *e = engine->entities[i];
      if (!e || e == engine->players[0].entity || e == engine->players[1].entity) continue;
      known.push_back({reinterpret_cast<uintptr_t>(e), 0x4000, "entity" + std::to_string(i), "entity"});
    }
  }
  if (auto *state = asw_state::get()) known.push_back({reinterpret_cast<uintptr_t>(state), 0x1000, "state", "state"});
  return known;
}

// the known object a value points into; the closest base wins when generous sizes overlap
const Known *findKnown(const std::vector<Known> &known, uintptr_t v) {
  const Known *best = nullptr;
  for (const auto &k : known) {
    if (v >= k.base && v < k.base + k.size && (!best || k.base > best->base)) best = &k;
  }
  return best;
}

bool readable(const MEMORY_BASIC_INFORMATION &mbi) {
  if (mbi.State != MEM_COMMIT) return false;
  if (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD)) return false;
  return (mbi.Protect & (PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE |
                         PAGE_EXECUTE_WRITECOPY)) != 0;
}

} // namespace

bool slotdiag::dump(const asw_rollback *store, int slot, int game_frame, const char *label) {
  if (!store || !store->BackupData || slot < 0 || slot >= store->MaxBackupFrame) {
    send<LogLevel::Warning>(STR("[slotdiag] no slot {} to dump\n"), slot);
    return false;
  }

  std::vector<uint8_t> bytes(asw_rollback::SLOT_SIZE);
  const char *src = store->BackupData + static_cast<size_t>(slot) * asw_rollback::SLOT_SIZE;
  if (!safe_copy(bytes.data(), src, bytes.size())) {
    send<LogLevel::Warning>(STR("[slotdiag] could not read slot {}\n"), slot);
    return false;
  }

  const std::filesystem::path dir = std::filesystem::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_dumps";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const std::string stem = "slotdiag_" + timestamp() + "_" + label + "_f" + std::to_string(game_frame);

  {
    std::ofstream bin(dir / (stem + ".bin"), std::ios::out | std::ios::trunc | std::ios::binary);
    bin.write(reinterpret_cast<const char *>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }

  const auto known = knownObjects(store);
  std::map<std::string, int> counts;
  std::map<uintptr_t, size_t> heap_regions; // allocation base -> region size, for the summary

  std::ofstream csv(dir / (stem + ".csv"), std::ios::out | std::ios::trunc);
  csv << "offset,value,class,detail,alloc_base,region_size,protect\n";

  // every 8-aligned qword in the slot; pointers inside game structs are 8-aligned
  for (size_t off = 0; off + 8 <= bytes.size(); off += 8) {
    uint64_t v;
    std::memcpy(&v, bytes.data() + off, 8);
    if (v < 0x10000 || v > 0x7FFFFFFFFFFFull) continue; // not a user-mode address

    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void *>(v), &mbi, sizeof(mbi)) || !readable(mbi)) continue;

    std::string cls = "heap";
    std::string detail;
    if (const Known *k = findKnown(known, static_cast<uintptr_t>(v))) {
      cls = k->cls;
      const uintptr_t rel = static_cast<uintptr_t>(v) - k->base;
      if (k->name == "slot_array") {
        detail = "slot " + std::to_string(rel / asw_rollback::SLOT_SIZE) + " +" + hex(rel % asw_rollback::SLOT_SIZE);
      } else {
        detail = k->name + " +" + hex(rel);
      }
    } else {
      const auto base = reinterpret_cast<uintptr_t>(mbi.AllocationBase);
      detail = "alloc +" + hex(static_cast<uintptr_t>(v) - base);
      heap_regions[base] = mbi.RegionSize;
    }
    ++counts[cls];

    csv << hex(off) << ',' << hex(v) << ',' << cls << ',' << detail << ','
        << hex(reinterpret_cast<uintptr_t>(mbi.AllocationBase)) << ',' << mbi.RegionSize << ',' << hex(mbi.Protect) << '\n';
  }
  csv.close();

  std::ofstream txt(dir / (stem + ".txt"), std::ios::out | std::ios::trunc);
  txt << "slot " << slot << " (" << label << ") game_frame " << game_frame << '\n';
  txt << "slot_size " << hex(asw_rollback::SLOT_SIZE) << " aux_size " << hex(asw_rollback::SLOT_AUX_SIZE)
      << " obj_vector_buffer " << store->ObjVectorBufferSize << " char_vector_buffer " << store->CharVectorBufferSize << '\n';
  txt << "\nknown objects:\n";
  for (const auto &k : known) txt << "  " << k.name << ' ' << hex(k.base) << " size<=" << hex(k.size) << '\n';
  txt << "\npointer-like values by class:\n";
  int total = 0;
  for (const auto &[cls, n] : counts) {
    txt << "  " << cls << ' ' << n << '\n';
    total += n;
  }
  txt << "  total " << total << " of " << bytes.size() / 8 << " qwords\n";
  txt << "\nheap allocations pointed at (base, region size):\n";
  for (const auto &[base, size] : heap_regions) txt << "  " << hex(base) << ' ' << size << '\n';
  txt.close();

  const std::string label_str(label);
  send<LogLevel::Verbose>(STR("[slotdiag] slot {} ({}) frame {}: {} pointer-like values -> {}\n"), slot,
                          std::wstring(label_str.begin(), label_str.end()), game_frame, total, (dir / stem).wstring());
  return true;
}
