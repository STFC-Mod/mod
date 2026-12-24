#pragma once

// The station's exterior view: its modules, the drydock platforms with the fleet each holds, and the level badge
// floating over each module.

#include "fleet.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>

#include <cstdint>

// One station module: its level and the building it is.
struct ModuleData : il2cpp::Object {
  using Class = il2cpp::Class<"Digit.Client.PrimeLib.Runtime", "Digit.PrimeServer.Models", "ModuleData">;

  int32_t ModuleID()
  { return Get<"ModuleID", int32_t>(); }
  int32_t CurrentLevel()
  { return Get<"CurrentLevel", int32_t>(); }
};

// The scene object of one module.
struct ModuleVisualData : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Starbase", "ModuleVisualData">;

  ::ModuleData* ModuleData()
  { return Get<"ModuleData", ::ModuleData*>(); }
};

// Puts a dock's ship on its drydock platform, so it links the platform's module to the dock's fleet.
struct DrydockFleetVisuals : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "", "DrydockFleetVisuals">;

  ModuleVisualData* moduleController()
  { return Field<"_moduleController", ModuleVisualData*>(); }
  FleetPlayerData* fleetData()
  { return Field<"_fleetData", FleetPlayerData*>(); }
};

// The level badge over a module in the exterior view. Pooled. Bound to a ModuleData, or to a planetary context in
// Haven.
struct StationFloatyDetailsWidget : Widget<il2cpp::Object> {
  using Class = il2cpp::Class<"Assembly-CSharp", "Prime.Starbase.Scripts.UI", "StationFloatyDetailsWidget">;

  TextLocalizer* levelLabel()
  { return Field<"_levelLabel", TextLocalizer*>(); }
};
