#include "object_dump.h"

#include <DynamicOutput/Output.hpp>
#include <UE4SSProgram.hpp>
#include <Unreal/CoreUObject/UObject/Class.hpp>
#include <Unreal/CoreUObject/UObject/UnrealType.hpp>
#include <Unreal/UObject.hpp>
#include <Unreal/UObjectGlobals.hpp>

#include <algorithm>
#include <chrono>
#include <cwctype>
#include <filesystem>
#include <format>
#include <fstream>
#include <set>
#include <string>
#include <vector>

using RC::Output::send;
namespace LogLevel = RC::LogLevel;
using namespace RC::Unreal;

namespace {

std::wstring lower(std::wstring s) {
  std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
  return s;
}

std::string narrow(const std::wstring &s) {
  std::string out;
  out.reserve(s.size());
  for (wchar_t c : s) out += (c >= 32 && c < 127) ? static_cast<char>(c) : '?';
  return out;
}

std::string timestamp() {
  const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
  std::tm tm{};
  localtime_s(&tm, &now);
  char buf[32];
  std::strftime(buf, sizeof(buf), "%Y%m%d_%H%M%S", &tm);
  return buf;
}

// one property's value as Unreal exports it to text (the same call UE4SS's own object dumper uses)
std::wstring valueText(FProperty *property, UObject *object) {
  void *value = property->ContainerPtrToValuePtr<void>(object);
  FString text{};
  property->ExportTextItem(text, value, value, object, 0);
  return std::wstring(*text);
}

void writeProperties(std::ofstream &f, UObject *object) {
  std::set<std::wstring> seen; // a property can be reached from the class and from its supers
  auto write = [&](FProperty *property) {
    const std::wstring name = std::wstring(property->GetName());
    if (!seen.insert(name).second) return;
    f << "    " << narrow(name) << " = " << narrow(valueText(property, object)) << '\n';
  };
  for (FProperty *property : TFieldRange<FProperty>(object->GetClassPrivate(), EFieldIterationFlags::IncludeDeprecated)) write(property);
  for (UStruct *super_struct : TSuperStructRange(object->GetClassPrivate())) {
    for (FProperty *property : TFieldRange<FProperty>(super_struct, EFieldIterationFlags::IncludeDeprecated)) write(property);
  }
}

} // namespace

std::wstring objectdump::dumpTrainingObjects() {
  const std::filesystem::path dir = std::filesystem::path(RC::UE4SSProgram::get_program().get_working_directory()) / "StriveFrameViewer_dumps";
  std::error_code ec;
  std::filesystem::create_directories(dir, ec);
  const auto path = dir / ("objects_" + timestamp() + ".txt");
  std::ofstream f(path, std::ios::out | std::ios::trunc);
  if (!f) return L"Could not write " + path.filename().wstring();

  std::vector<UObject *> training;
  std::set<std::wstring> setting_classes;
  UObjectGlobals::ForEachUObject([&](UObject *object, int32, int32) {
    if (!object || object->IsA<UStruct>()) return LoopAction::Continue; // classes, structs and functions: no values
    UClass *cls = object->GetClassPrivate();
    if (!cls) return LoopAction::Continue;
    const std::wstring class_name = lower(std::wstring(cls->GetName()));
    const std::wstring object_name = lower(std::wstring(object->GetName()));
    if (class_name.find(L"training") != std::wstring::npos || object_name.find(L"training") != std::wstring::npos) {
      training.push_back(object);
    } else if (class_name.find(L"setting") != std::wstring::npos) {
      setting_classes.insert(std::wstring(cls->GetName()));
    }
    return LoopAction::Continue;
  });

  f << "# objects whose class or name contains \"Training\": " << training.size() << "\n";
  for (UObject *object : training) {
    const bool cdo = object->HasAnyFlags(RF_ClassDefaultObject);
    f << "\n" << narrow(std::wstring(object->GetFullName())) << (cdo ? "   [class default]" : "") << "\n";
    writeProperties(f, object);
  }
  f << "\n# classes containing \"Setting\" (names only): " << setting_classes.size() << "\n";
  for (const auto &name : setting_classes) f << narrow(name) << '\n';

  send<LogLevel::Verbose>(STR("[objectdump] {} training objects, {} setting classes -> {}\n"), training.size(), setting_classes.size(),
                          path.wstring());
  return std::format(L"Dumped {} training objects to {}", training.size(), path.filename().wstring());
}
