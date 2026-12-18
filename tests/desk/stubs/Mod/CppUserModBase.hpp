#pragma once
#include <DynamicOutput/Output.hpp>
using namespace RC;
struct CppUserModBase { const wchar_t *ModName, *ModVersion, *ModDescription, *ModAuthors; virtual ~CppUserModBase() = default; virtual void on_update() {} virtual void on_unreal_init() {} };
