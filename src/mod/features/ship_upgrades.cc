// The upgrade_tier_components shortcut: upgrading a ship and tiering it up with speedups, one step per press, as the
// repair key repairs.
//
// Each press does the step the ship is at: from the ship screen, its Upgrade button; on the ship upgrade screen, one
// component that can be paid from stock; once all are done, the game's tier-up popup, then its Tier Up button, which
// starts the timed tier-up; then the speedup popup, then its one-click button, whose speedups stop at the free time;
// then the free finish. Speedups that do not reach the free time leave the rest to the player, and the instant
// buttons, which pay with Latinum, are never pressed.

#include "config.h"
#include "features/features.h"
#include "features/ship_upgrade_steps.h"
#include "shortcuts.h"

#include "game/fleet.h"
#include "game/ship_upgrade.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/input.h>
#include <unity/tracker.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <vector>

namespace
{
using Clock = std::chrono::steady_clock;
using ship_upgrades::PressStep;

constexpr int32_t kScreenStateReadyToTierUp = 1;

// The semaphore of the game's component upgrade request: the pair seen on every real upgrade so far, until the
// observer below sees the game send another.
std::atomic<int32_t> upgrade_sem_category{-2004973561};
std::atomic<int32_t> upgrade_sem_instance{-503705004};
bool                 upgrade_by_mod = false;

// --- Screens ---

// The newest instance of T that is on screen; null when none is. Closed screens and popups stay cached, so the newest
// instance can be a hidden one.
template <typename T> T* Shown()
{
  std::vector<T*> all;
  for (auto* each : unity::Instances<T>())
    all.push_back(each);
  for (auto it = all.rbegin(); it != all.rend(); ++it)
    if (auto* object = (*it)->gameObject(); object && object->activeInHierarchy())
      return *it;
  return nullptr;
}

// The ship the upgrade screen shows; null elsewhere.
ShipModel* UpgradeScreenShip(ShipManagementUpgradeViewController* screen)
{
  auto* context = screen ? screen->Context() : nullptr;
  auto* ship    = context ? context->CurrentShip() : nullptr;
  return ship && ship->Id() != 0 ? ship : nullptr;
}

// The fleet of `ship_id`, from the ship management screens' list of every fleet.
FleetPlayerData* FleetOfShip(int64_t ship_id)
{
  for (auto* screen : unity::Instances<ShipManagementViewController>()) {
    auto* context = screen->Context();
    for (auto* fleet : il2cpp::Items(context ? context->FleetList() : nullptr))
      if (auto* ship = fleet ? fleet->Ship() : nullptr; ship && ship->Id() == ship_id)
        return fleet;
  }
  return nullptr;
}

// --- Components ---

// Every cost can be paid from stock. A cost that cannot be read counts as unpayable.
bool CostsPayable(il2cpp::List<il2cpp::Object*>* costs)
{
  for (auto* entry : il2cpp::Items(costs)) {
    auto* cost = entry ? entry->As<ResourceCostData>() : nullptr;
    if (entry && (cost == nullptr || !cost->CanAfford()))
      return false;
  }
  return true;
}

// The first component of the screen that can be upgraded from stock; null when none can.
ComponentUpgradeContext* NextComponent(ShipManagementUpgradeViewController* screen)
{
  auto*         context = screen->Context();
  auto*         list    = context ? context->UpgradeableComponentList() : nullptr;
  auto*         tiles   = screen->componentButtons();
  const int32_t count   = list ? list->Count() : 0;
  const bool    by_tile = tiles && static_cast<int64_t>(tiles->size()) == count && ComponentButtonWidget::HasState();
  for (int32_t i = 0; i < count; ++i) {
    auto* slot = (*list)[i] ? (*list)[i]->As<ComponentUpgradeContext>() : nullptr;
    if (slot == nullptr || slot->ship() == nullptr)
      continue;
    ship_upgrades::SlotView view{.has_upgrade = slot->UpgradeSpec() != nullptr,
                                 .unavailable = slot->IsUpgradeUnavailable(),
                                 .has_spec    = slot->Spec() != nullptr};
    if (auto* tile = by_tile ? il2cpp::At(tiles, i) : nullptr; tile && tile->Is<ComponentButtonWidget>())
      view.tile_state = tile->state();
    if (ship_upgrades::NeedsCostCheck(view.tile_state))
      view.costs_payable = CostsPayable(slot->UpgradeCost());
    if (ship_upgrades::CanUpgradeSlot(view))
      return slot;
  }
  return nullptr;
}

int64_t ComponentSpecOf(ShipManagementUpgradeViewController* screen, int32_t slot_index)
{
  auto* context = screen->Context();
  for (auto* object : il2cpp::Items(context ? context->UpgradeableComponentList() : nullptr))
    if (auto* slot = object ? object->As<ComponentUpgradeContext>() : nullptr;
        slot && slot->ship() && slot->SlotIndex() == slot_index)
      return slot->Spec() ? slot->Spec()->Id() : 0;
  return 0;
}

// The component upgrade request that is out: its slot, which shows the next spec once the game has taken it.
struct PendingUpgrade {
  int32_t           slot = -1;
  int64_t           ship = 0, spec = 0;
  Clock::time_point sent{};
};
PendingUpgrade pending_upgrade;

bool UpgradeComponent(ComponentUpgradeContext* slot, Clock::time_point now)
{
  auto* fleets = FleetsManager::Instance();
  if (fleets == nullptr)
    return false;
  pending_upgrade = {slot->SlotIndex(), slot->ship()->Id(), slot->Spec()->Id(), now};
  upgrade_by_mod  = true;
  fleets->RequestUpgrade(slot->ship(), slot->SlotIndex(), slot->Spec(), upgrade_sem_category, upgrade_sem_instance);
  upgrade_by_mod = false;
  return true;
}

void WatchPendingUpgrade(Clock::time_point now)
{
  if (pending_upgrade.slot < 0)
    return;
  auto*      screen = Shown<ShipManagementUpgradeViewController>();
  auto*      ship   = UpgradeScreenShip(screen);
  const auto spec   = ship && ship->Id() == pending_upgrade.ship ? ComponentSpecOf(screen, pending_upgrade.slot) : 0;
  if (spec != 0 && spec != pending_upgrade.spec) {
    spdlog::info("[ShipUpgrades] upgraded a component of ship {}", pending_upgrade.ship);
    pending_upgrade = {};
  } else if (ship == nullptr || now - pending_upgrade.sent > ship_upgrades::kRequestTimeout) {
    spdlog::warn("[ShipUpgrades] the game did not take the component upgrade of ship {}", pending_upgrade.ship);
    pending_upgrade = {};
  }
}

// --- Tier-up ---

// The ship's tier-up job, or null.
Job* TierUpJob(int64_t ship_id)
{
  auto* jobs = JobsManager::Current();
  for (auto* job : il2cpp::Items(jobs ? jobs->GetJobs(JobType::ShipTierUp) : nullptr))
    if (job && job->TargetId() == ship_id)
      return job;
  return nullptr;
}

// The game's tier-up popup when it is shown, with the button that starts the timed tier-up.
GenericButtonWidget* TierUpButton()
{
  for (auto* popup : unity::Instances<ShipTierUpWidget>()) {
    auto* canvas = popup->canvasController();
    auto* actions =
        popup->isActiveAndEnabled() && (canvas == nullptr || canvas->Visible()) ? popup->actionGroupElement() : nullptr;
    auto* button = actions ? actions->actionButton() : nullptr;
    if (button && button->isActiveAndEnabled())
      return button;
  }
  return nullptr;
}

// Presses a button as a click would. False when it cannot be pressed, such as the Tier Up button without resources.
bool PressButton(GenericButtonWidget* button)
{
  auto* listener = button->semaphoreButtonListener();
  if (!button->Interactable() || !listener || !listener->isActiveAndEnabled())
    return false;
  listener->Press();
  return true;
}

// A tier-up runs as Promote. Within the free time, which the ship's fleet reports, it is finished as the game's speedup
// buttons ask; otherwise the speedup popup opens.
void AskTierUpSpeedup(Job* job, int64_t ship_id)
{
  constexpr auto kSpeedup = static_cast<ActionBehaviour>(std::to_underlying(ActionBehaviour::Speedup)
                                                         | std::to_underlying(ActionBehaviour::RequestConfirmation));
  const auto     promote  = ActionTypes::Field<"Promote", ActionType>();
  auto*          fleet    = FleetOfShip(ship_id);
  if (fleet && fleet->GetActionStatus(promote) == ActionStatus::InProgress_Free) {
    if (auto* jobs = JobsManager::Current())
      jobs->RequestAction(job, promote, 0, kSpeedup);
    spdlog::info("[ShipUpgrades] finishing the tier-up of ship {} for free", ship_id);
  } else if (auto* inventory = InventoryManager::Current()) {
    inventory->ShowSpeedupPopup(job, promote);
  }
}

// --- One press ---

bool              ship_tier_steps = false;
PressStep         last_ship_press = PressStep::kNone;
Clock::time_point last_ship_press_at{};
int32_t           speedups_spent_job = 0;
// The ship whose tier-up a press started, for the presses that follow off the upgrade screen.
int64_t tier_up_ship = 0;

void PressShipUpgrade(Clock::time_point now)
{
  auto* screen = Shown<ShipManagementUpgradeViewController>();
  auto* ship   = UpgradeScreenShip(screen);
  // Off the upgrade screen, the tier-up's speedups are for the ship screen's ship, or the one whose tier-up started.
  auto*         ship_screen = ship ? nullptr : Shown<ShipManagementViewController>();
  auto*         context     = ship_screen ? ship_screen->Context() : nullptr;
  auto*         fleet       = context ? context->CurrentFleet() : nullptr;
  auto*         fleet_ship  = fleet ? fleet->Ship() : nullptr;
  const int64_t ship_id     = ship ? ship->Id() : fleet_ship ? fleet_ship->Id() : tier_up_ship;
  auto*         job         = ship_tier_steps && ship_id != 0 ? TierUpJob(ship_id) : nullptr;
  if (ShipManagementUpgradeViewController::ComponentPopupShowing()) {
    spdlog::info("[ShipUpgrades] a component popup is open; close it first");
    return;
  }

  auto*      tier_button = ship && ship_tier_steps && job == nullptr ? TierUpButton() : nullptr;
  auto*      component   = ship ? NextComponent(screen) : nullptr;
  const auto popup       = job ? SpeedupPopupJob() : std::nullopt;
  const auto step        = ship_upgrades::NextPressStep({
      .upgrade_screen = ship != nullptr,
      .ship_screen    = fleet != nullptr,
      .component      = component != nullptr,
      .ready          = ship && ship_tier_steps && screen->GetScreenState() == kScreenStateReadyToTierUp,
      .job            = job != nullptr,
      .tier_popup     = tier_button != nullptr,
      .speedup_popup  = job && popup == job->Id(),
      .spent          = job && speedups_spent_job == job->Id(),
  });
  if (now - last_ship_press_at < ship_upgrades::PressWait(last_ship_press, step)) {
    spdlog::info("[ShipUpgrades] waiting for the game to answer the last step");
    return;
  }

  switch (step) {
    case PressStep::kNone:
      spdlog::info("[ShipUpgrades] nothing to upgrade or tier up here without Latinum");
      return;
    case PressStep::kOpenUpgrade:
      if (auto* state = Shown<ShipManagementScreenStateViewController>())
        state->DoUpgradeShip();
      break;
    case PressStep::kUpgradeComponent:
      if (!UpgradeComponent(component, now))
        return;
      break;
    case PressStep::kOpenTierUp:
      screen->OnTierUpButtonPressed();
      break;
    case PressStep::kStartTierUp:
      if (!PressButton(tier_button)) {
        spdlog::info("[ShipUpgrades] the Tier Up button cannot be pressed, such as without the resources");
        return;
      }
      tier_up_ship = ship_id;
      spdlog::info("[ShipUpgrades] started the tier-up of ship {}", ship_id);
      break;
    case PressStep::kAskSpeedup:
      AskTierUpSpeedup(job, ship_id);
      break;
    case PressStep::kSpendSpeedups:
      if (!PressOneClickSpeedup()) {
        spdlog::info("[ShipUpgrades] no speedups to spend on the tier-up; the rest is yours");
        return;
      }
      speedups_spent_job = job->Id();
      spdlog::info("[ShipUpgrades] spent speedups on the tier-up of ship {}", ship_id);
      break;
    case PressStep::kManual:
      spdlog::info("[ShipUpgrades] speedups did not reach the free time; the rest of the tier-up is yours");
      return;
  }
  last_ship_press    = step;
  last_ship_press_at = now;
}

void ShipUpgradesFrame()
{
  static Clock::time_point last_hotkey{};
  const auto               now     = Clock::now();
  const auto&              control = Config::Get().control;
  WatchPendingUpgrade(now);
  // Like the other shortcuts, left to the game when the mod's hotkeys are off or text is being typed.
  if (!control.hotkeys_enabled || control.use_scopely_hotkeys || unity::Key::IsInputFocused()
      || !Shortcut::IsDown(Action::kUpgradeTierComponents) || now - last_hotkey < std::chrono::seconds(1))
    return;
  last_hotkey = now;
  if (pending_upgrade.slot >= 0)
    spdlog::info("[ShipUpgrades] waiting for the game to answer the last step");
  else
    PressShipUpgrade(now);
}

void ResetShipUpgrades()
{
  pending_upgrade    = {};
  last_ship_press    = PressStep::kNone;
  speedups_spent_job = 0;
  tier_up_ship       = 0;
}

// --- Request observation ---

// Learns the semaphore of the game's own component upgrade requests, which a press's requests reuse.
void FleetsManager_RequestUpgrade_Hook(auto original, FleetsManager* _this, ShipModel* ship, int32_t slot_index,
                                       ComponentSpec* original_spec, int32_t semaphore_category,
                                       int32_t semaphore_instance, il2cpp::Object* callbacks)
{
  original(_this, ship, slot_index, original_spec, semaphore_category, semaphore_instance, callbacks);
  if (!upgrade_by_mod) {
    upgrade_sem_category = semaphore_category;
    upgrade_sem_instance = semaphore_instance;
  }
}

// --- Install ---

bool InstallShipUpgrades()
{
  if (!Config::Get().patches.objecttracker) {
    spdlog::warn("[ShipUpgrades] object tracking is off, so the upgrade screen cannot be found");
    return false;
  }
  ship_tier_steps = static_cast<bool>(ShipManagementUpgradeViewController::Class::Method("OnTierUpButtonPressed", 0))
                    && static_cast<bool>(JobsManager::Class::Method("GetJobs", 2))
                    && static_cast<bool>(InventoryManager::Class::Method("ShowSpeedupPopup", 3));
  if (!ship_tier_steps)
    spdlog::warn("[ShipUpgrades] the shortcut cannot tier up: the tier-up popup or the jobs manager is missing");

  il2cpp::HookSet hooks("ShipUpgrades");
  IL2CPP_STAGE(
      hooks,
      (FleetsManager::Class::Method<void(ShipModel*, int32_t, ComponentSpec*, int32_t, int32_t, il2cpp::Object*)>(
          "RequestUpgrade")),
      FleetsManager_RequestUpgrade_Hook);
  return hooks.Commit();
}
} // namespace

const Feature kShipUpgrades{"ShipUpgrades", &Config::Patches::shipupgradehooks, InstallShipUpgrades, ShipUpgradesFrame,
                            ResetShipUpgrades};
