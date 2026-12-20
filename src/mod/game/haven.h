#pragma once

// Haven (the planetary base): its help history, and the arc of actions shown round a selected building. Haven's
// camera uses the bindings in camera.h.

#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <cstdint>
#include <string>

struct PlanetaryHelpHistoryContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryHelpHistoryContext">;
};

// A Haven building's static definition.
struct PlanetaryBaseSpec : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "PlanetaryBaseSpec">;

  // The building's internal name, in English.
  std::string BuildingName()
  { return il2cpp::ToUtf8(Get<"BuildingName", Il2CppString*>()); }
};

// One Haven building, placed or in the inventory.
struct PlanetaryBaseBuildingData : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseBuildingData">;

  int64_t BuildingId()
  { return Get<"BuildingId", int64_t>(); }
  int64_t SpecId()
  { return Get<"SpecId", int64_t>(); }
  PlanetaryBaseSpec* Spec()
  { return Get<"Spec", PlanetaryBaseSpec*>(); }
};

// The texts Haven's screens share, such as the template of a building's name.
struct PlanetaryBaseLocaleSettings : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.PlanetaryBase", "PlanetaryBaseLocaleSettings">;

  LocaleTextContext* PlanetaryBaseModuleNameContext()
  { return Get<"PlanetaryBaseModuleNameContext", LocaleTextContext*>(); }
};

// What a Haven building's level badge (a StationFloatyDetailsWidget, in starbase.h) is bound to.
struct PlanetaryFloatyDetailsContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Prime.Starbase.Scripts.UI", "PlanetaryFloatyDetailsContext">;

  int64_t BuildingId()
  { return Get<"BuildingId", int64_t>(); }
};

// What the action arc offers: a selected building's actions, or Confirm and Cancel while one is being placed.
enum class PlanetaryActionMenuMode : int32_t {
  Selection             = 0,
  PlacementConfirmation = 1,
};

// The arc of buttons (Upgrade, Retrieve, Dismantle, Details) round a selected Haven building, or Confirm and Cancel
// while one is being placed. One instance, opened by ShowActionMenu and closed by HideActionMenu.
struct PlanetaryActionsWidget : Widget<PlanetaryBaseBuildingData> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Starbase", "PlanetaryActionsWidget">;

  unity::RectTransform* transformActionMenu()
  { return Field<"_transformActionMenu", unity::RectTransform*>(); }
  GenericButtonWidget* buttonDetail()
  { return Field<"_buttonDetail", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonUpgrade()
  { return Field<"_buttonUpgrade", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonRetrieve()
  { return Field<"_buttonRetrieve", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonDismantle()
  { return Field<"_buttonDismantle", GenericButtonWidget*>(); }
  GenericButtonWidget* buttonHelpHistory()
  { return Field<"_buttonHelpHistory", GenericButtonWidget*>(); }
  bool isShowing()
  { return Field<"_isShowing", bool>(); }
  PlanetaryBaseBuildingData* cachedBuildingData()
  { return Field<"_cachedBuildingData", PlanetaryBaseBuildingData*>(); }
};
