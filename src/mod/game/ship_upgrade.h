#pragma once

// The ship upgrade screen (Digit.Prime.ShipManagement): the component buttons and their contexts, the tier-up popup,
// and the jobs and inventory managers that speed a tier-up.

#include "fleet.h"
#include "server.h"
#include "ui.h"

#include <il2cpp/il2cpp.h>
#include <unity/core.h>

#include <cstdint>

// The upgrade of one component slot: what is fitted, what it upgrades to and what that costs.
struct ComponentUpgradeContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ShipManagement", "ComponentUpgradeContext">;

  // The ship is typed IShip, which any ship model implements.
  ShipModel* ship()
  { return Field<"_ship", ShipModel*>(); }
  int32_t SlotIndex()
  { return Field<"SlotIndex", int32_t>(); }
  ComponentSpec* Spec()
  { return Field<"Spec", ComponentSpec*>(); }
  ComponentSpec* UpgradeSpec()
  { return Field<"UpgradeSpec", ComponentSpec*>(); }
  // An IList of ResourceCostData, read on the list's runtime class. The entries are checked as they are used.
  il2cpp::List<il2cpp::Object*>* UpgradeCost()
  { return Field<"UpgradeCost", il2cpp::List<il2cpp::Object*>*>(); }
  bool IsUpgradeUnavailable()
  { return Get<"IsUpgradeUnavailable", bool>(); }
};

// The native button of one component slot. Its state is 0 when the upgrade is unavailable and 1 when it can be paid.
struct ComponentButtonWidget : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ShipManagement", "ComponentButtonWidget">;

  // Older clients lack the field; HasState tells that apart from state 0.
  static bool HasState()
  { return Class::HasField<"_state", int32_t>(); }
  int32_t state()
  { return Field<"_state", int32_t>(); }
};

struct ShipUpgradeContext : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ShipManagement", "ShipUpgradeContext">;

  ShipModel* CurrentShip()
  { return Get<"CurrentShip", ShipModel*>(); }
  // An IList of ComponentUpgradeContext, read on the list's runtime class. The entries are checked as they are used.
  il2cpp::List<il2cpp::Object*>* UpgradeableComponentList()
  { return Field<"UpgradeableComponentList", il2cpp::List<il2cpp::Object*>*>(); }
};

struct ShipManagementUpgradeViewController : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ShipManagement", "ShipManagementUpgradeViewController">;

  // m_context lives on the generic ViewController`1 base; field lookup walks the parents.
  ShipUpgradeContext* Context()
  { return Field<"m_context", ShipUpgradeContext*>(); }
  il2cpp::Array<ComponentButtonWidget*>* componentButtons()
  { return Field<"_componentButtons", il2cpp::Array<ComponentButtonWidget*>*>(); }

  // A component popup is open anywhere in the game.
  static bool ComponentPopupShowing()
  { return Class::Get<"ComponentPopupShowing", bool>(); }
  // 1 when every component of the tier is done and the ship can be tiered up.
  int32_t GetScreenState()
  { return Call<"GetScreenState", int32_t>(); }
  // Opens the native tier-up popup, as the screen's Tier Up button does.
  void OnTierUpButtonPressed()
  { Call<"OnTierUpButtonPressed">(); }
};

// One action's row of buttons, such as the tier-up popup's: the action itself, and its instant version, which pays
// with Latinum.
struct ActionElementWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Actions", "ActionElementWidget">;

  GenericButtonWidget* actionButton()
  { return Field<"_actionButton", GenericButtonWidget*>(); }
};

// The tier-up popup of the ship upgrade screen.
struct ShipTierUpWidget : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.ShipManagement", "ShipTierUpWidget">;

  ActionElementWidget* actionGroupElement()
  { return Field<"_actionGroupElement", ActionElementWidget*>(); }
  // Shows and hides the popup, which stays active while hidden.
  CanvasController* canvasController()
  { return Field<"_canvasController", CanvasController*>(); }
};

// The inventory screens and popups, among them the speedup popup for a timed job.
struct InventoryManager : il2cpp::Object {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Inventories", "InventoryManager">;

  // The one the game registered with its Hub; null before it has.
  static InventoryManager* Current()
  { return il2cpp::Class<"Assembly-CSharp", "Digit.Client.Core", "Hub">::Get<"InventoryManager", InventoryManager*>(); }

  // Opens the speedup popup for `job`, as the game's speedup buttons do; `type` is the action the job runs as.
  void ShowSpeedupPopup(il2cpp::Object* job, ::ActionType type)
  {
    Call<"ShowSpeedupPopup", void(il2cpp::Object*, ::ActionType, il2cpp::Object*)>(
        job, type, static_cast<il2cpp::Object*>(nullptr));
  }
};

// Digit.PrimeServer.Models.JobType values.
enum class JobType : int32_t {
  ShipTierUp = 11,
};

// Timed jobs such as a ship's tier-up: listing them, and their actions, such as a free finish.
struct JobsManager : unity::Behaviour {
  using Class = il2cpp::Class<"Assembly-CSharp", "Digit.Prime.Jobs", "JobsManager">;

  // The one the game registered with its Hub; null before it has.
  static JobsManager* Current()
  { return il2cpp::Class<"Assembly-CSharp", "Digit.Client.Core", "Hub">::Get<"JobsManager", JobsManager*>(); }

  // EntityType's default, which the game passes when it lists jobs of every entity.
  static constexpr int32_t kAnyEntity = 859804212;

  il2cpp::List<Job*>* GetJobs(JobType type)
  { return Call<"GetJobs", il2cpp::List<Job*>*(JobType, int32_t)>(type, kAnyEntity); }
  // `target` is the job. `callback` is an Action<bool, ActionBehaviour>, or null.
  bool RequestAction(il2cpp::Object* target, ::ActionType type, int64_t index, ActionBehaviour behaviourMask,
                     void* callback = nullptr)
  { return Call<"RequestAction", bool>(target, type, index, behaviourMask, callback); }
};
