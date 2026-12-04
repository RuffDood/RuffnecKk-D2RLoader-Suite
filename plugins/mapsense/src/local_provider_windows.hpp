#pragma once
#include "game_sites.hpp"
#include "local_provider_compat.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
namespace RuffnecKk::LocalProviderCompat {
inline bool Read(std::uintptr_t at,void* output,std::size_t size) noexcept {
 if(!at || !size || at>UINTPTR_MAX-size)return false;
 for(auto cursor=at;cursor<at+size;){
  MEMORY_BASIC_INFORMATION info{};
  if(!VirtualQuery(reinterpret_cast<void*>(cursor),&info,sizeof(info)) || info.State!=MEM_COMMIT
   || (info.Protect&(PAGE_GUARD|PAGE_NOACCESS)) || !(info.Protect&(PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY|PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))return false;
  const auto end=reinterpret_cast<std::uintptr_t>(info.BaseAddress)+info.RegionSize;
  if(end<=cursor)return false;cursor=end;
 }
 std::memcpy(output,reinterpret_cast<void*>(at),size);return true;
}
// The seed initializer and the gold-move site are found by their bytes (game_sites.hpp); a site
// that was not found makes the check fail closed.
inline bool SeedSelector(std::uintptr_t game) noexcept {
 namespace Sites=RuffnecKk::MapSense::GameSites;
 std::array<std::uint8_t,SeedNative.size()> native{};
 if(!Sites::ExpectedBytes(Sites::Table::DrlgSeedInitializationWitness,0,SeedNative,native))return false;
 return Seed({Read},game+Sites::Rva(Sites::Table::DrlgSeedInitializationWitness),native,
  reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"d2rl-map-seed-selector.dll")));
}
inline bool GoldProvider(std::uintptr_t game,std::uintptr_t provider) noexcept {
 namespace Sites=RuffnecKk::MapSense::GameSites;
 std::array<std::uint8_t,MoveGoldNative.size()> native{};
 if(!Sites::Ready(Sites::Table::Feature_local_provider)
  || !Sites::ExpectedBytes(Sites::Table::MoveGoldWitness,0,MoveGoldNative,native))return false;
 return Gold({Read},game+Sites::Rva(Sites::Table::MoveGoldWitness),native,
  game+Sites::Rva(Sites::Table::MoveGoldOriginal),game,provider);
}
}
