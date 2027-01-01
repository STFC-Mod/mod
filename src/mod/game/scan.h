#pragma once

// The full-screen scan (versus) screen and the battle report summary built on it: each side's target info, with its
// ship's officers and tech slots. Also the ship screen's officer tiles.

#include "battle.h"
#include "fleet.h"
#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

// An officer type's fixed data.
struct OfficerSpec : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "OfficerSpec">;

  int64_t Id()
  { return Get<"Id", int64_t>(); }
  // The id that names the officer's synergy group in the game's texts.
  int64_t SynergyLocaId()
  { return Get<"SynergyLocaId", int64_t>(); }
};

struct Officer : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "Officer">;

  // The officer's id, which its names are looked up by.
  int64_t Id()
  { return Get<"Id", int64_t>(); }
  OfficerSpec* Spec()
  { return Get<"Spec", OfficerSpec*>(); }

  int32_t Level()
  { return Get<"Level", int32_t>(); }
  int32_t CurrentRank()
  { return Get<"CurrentRank", int32_t>(); }
  // At the officer's highest rank and level.
  bool IsMaxed()
  { return Call<"IsMaxed", bool>(); }
  // The ship the officer sits on, or null. Named after the property, so the type needs `::` here.
  ::FleetPlayerData* AssignedFleet()
  { return Get<"AssignedFleet", ::FleetPlayerData*>(); }
  bool IsAssignedToAwayTeam()
  { return Get<"IsAssignedToAwayTeam", bool>(); }
};

// A scanned or own ship as the scan screen shows it.
struct TargetData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "TargetData">;

  // The whole crew by seat: the captain, the two bridge officers, then below decks
  // (FleetDeployedData.FIRST_BELOW_DECK_OFFICER_INDEX). An IList<Officer>; empty seats can be null.
  il2cpp::List<Officer*>* Officers()
  { return Get<"Officers", il2cpp::List<Officer*>*>(); }
  // Named after the properties, so the types need `::` here.
  ::FleetDeployedData* FleetDeployedData()
  { return Get<"FleetDeployedData", ::FleetDeployedData*>(); }
  ::FleetPlayerData* PlayerFleetData()
  { return Get<"PlayerFleetData", ::FleetPlayerData*>(); }
  HullSpec* Hull()
  { return Get<"Hull", HullSpec*>(); }
  // A player's or an alliance's station, rather than a ship.
  bool IsStarbase()
  { return Get<"IsStarbase", bool>(); }
  bool IsAllianceStarbase()
  { return Get<"IsAllianceStarbase", bool>(); }
  // The ship's level, shown by its name.
  int32_t TargetLevel()
  { return Get<"TargetLevel", int32_t>(); }
  // The player's side of the report, or the player's own ship on the scan screen.
  bool isPlayer()
  { return Field<"IsPlayer", bool>(); }
  // Null on the scan screen.
  BattleFleet* battleFleetData()
  { return Field<"BattleFleetData", BattleFleet*>(); }
  // The report this side is from; null on the scan screen.
  BattleResultData* battleResult()
  {
    auto* parent = Field<"ParentData", BattleTargetData*>();
    return parent ? parent->battleResultData() : nullptr;
  }
};

struct TargetDataContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "TargetDataContext">;

  TargetData* targetData()
  { return Field<"TargetData", TargetData*>(); }
  // The battle scanned for: a fight with hostiles or with players. A report reads its own.
  ::BattleType battleType()
  { return Field<"BattleType", ::BattleType>(); }
};

// One officer's portrait tile.
struct OfficerWidget : Widget<Officer> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Officers", "OfficerWidget">;

  // The IDataContextProvider the tile was bound by.
  il2cpp::Object* DataProvider()
  { return Get<"DataProvider", il2cpp::Object*>(); }
  // Widget.BindDataContext(IDataContextProvider, object), which Widget<T> overrides to set its context.
  void BindDataContext(il2cpp::Object* provider, Officer* officer)
  { Call<"BindDataContext", void(il2cpp::Object*, il2cpp::Object*)>(provider, officer); }
  void RefreshAppearance()
  { Call<"RefreshAppearance">(); }
};

// The ship screen's captain and bridge officer tiles, bound to the ship's fleet.
struct FleetOfficersWidget : Widget<FleetPlayerData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Ships", "FleetOfficersWidget">;

  OfficerWidget* captainTile()
  { return Field<"_captainTile", OfficerWidget*>(); }
  OfficerWidget* leftOfficerTile()
  { return Field<"_leftOfficerTile", OfficerWidget*>(); }
  OfficerWidget* rightOfficerTile()
  { return Field<"_rightOfficerTile", OfficerWidget*>(); }
};

enum class ForbiddenTechSlotState : int32_t {
  Locked        = 0,
  ReadyToUnlock = 1,
  Unlocked      = 2,
  Equipped      = 3,
  Hidden        = 4,
};

struct ForbiddenTechSlotContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechSlotContext">;

  // Its constructors read a ship or fleet; il2cpp::Allocate makes an empty one, which these setters fill in.
  void SetSlotSpecId(int64_t slot_spec_id)
  { Set<"SlotSpecId">(slot_spec_id); }
  void SetState(ForbiddenTechSlotState state)
  { Set<"State">(state); }
  void SetForbiddenTech(::ForbiddenTech* tech)
  { Set<"ForbiddenTech">(tech); }
  // Named after the property, so the type needs `::` here.
  ::ForbiddenTech* ForbiddenTech()
  { return Get<"ForbiddenTech", ::ForbiddenTech*>(); }
};

// One forbidden or chaos tech slot, with the tech's token.
struct ForbiddenTechSlotWidget : Widget<ForbiddenTechSlotContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ForbiddenTechs", "ForbiddenTechSlotWidget">;

  ImageSelector* tokenImage()
  { return Field<"_tokenImage", ImageSelector*>(); }
  il2cpp::Object* DataProvider()
  { return Get<"DataProvider", il2cpp::Object*>(); }
  void BindDataContext(il2cpp::Object* provider, ForbiddenTechSlotContext* context)
  { Call<"BindDataContext", void(il2cpp::Object*, il2cpp::Object*)>(provider, context); }
  void RefreshAppearance()
  { Call<"RefreshAppearance">(); }
  // The slot's button to the player's tech inventory. An empty slot's "+" is its PlusIcon child, which the slot's
  // animator shows.
  unity::Button* redirectButton()
  { return Field<"_redirectButton", unity::Button*>(); }
};

// A set of sprites that loads with its asset bundle, such as the tech tokens.
struct DynamicSpriteDatabase : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Client.UI", "DynamicSpriteDatabase">;

  // Dictionary<int, DynamicSpriteDatabase>.Entry as the runtime lays it out.
  struct Entry {
    int32_t                hash_code;
    int32_t                next;
    int32_t                key;
    DynamicSpriteDatabase* value;
  };

  // Every database the game has registered.
  static std::vector<DynamicSpriteDatabase*> All()
  {
    std::vector<DynamicSpriteDatabase*> all;
    auto* databases = Class::Field<"_staticDB", il2cpp::Object*>();
    auto* entries   = databases ? databases->Field<"_entries", il2cpp::Array<Entry>*>() : nullptr;
    const auto used = databases ? databases->Field<"_count", int32_t>() : 0;
    const auto items = il2cpp::Items(entries);
    for (const auto& entry : items.first(std::min(items.size(), static_cast<size_t>(std::max(used, 0)))))
      if (entry.hash_code >= 0 && entry.value)
        all.push_back(entry.value);
    return all;
  }

  std::string Name()
  { return il2cpp::ToUtf8(Get<"name", Il2CppString*>()); }
  void Load(bool clear)
  { Call<"Load">(clear); }

  // Loads the Forbidden and Chaos Tech tokens, which the game otherwise loads with the ship management screen.
  static void LoadTechTokens()
  {
    for (auto* database : All())
      if (database->Name().contains("ForbiddenTechToken"))
        database->Load(false);
  }
};

// One side of the scan screen, and of a battle report's summary, which is the same screen.
struct TargetInfoWidget : Widget<TargetDataContext> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Combat", "TargetInfoWidget">;

  // The "i" info view is up on this side: its stats take the place of the officers.
  bool showInfo()
  { return Field<"_showInfo", bool>(); }

  // The captain's and bridge officers' tiles.
  il2cpp::Array<OfficerWidget*>* bridgeOfficersWidgets()
  { return Field<"_bridgeOfficersWidgets", il2cpp::Array<OfficerWidget*>*>(); }
  // The forbidden and chaos tech slots, which a battle report leaves off even when the side had tech fitted.
  ForbiddenTechSlotWidget* techSlotWidget()
  { return Field<"_techSlotWidget", ForbiddenTechSlotWidget*>(); }
  ForbiddenTechSlotWidget* chaosTechSlotWidget()
  { return Field<"_chaosTechSlotWidget", ForbiddenTechSlotWidget*>(); }
};
