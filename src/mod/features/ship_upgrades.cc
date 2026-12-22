// Upgrading ships on the ship upgrade screen:
// - Shift+click on a component upgrades it at once, without the game's component popup;
// - the tier_up_ship shortcut tiers the ship up with speedups, one step per press, as the repair key repairs.
//
// Neither spends Latinum. Shift+click only upgrades a component that can be paid from stock; any other opens the
// game's popup as a plain click does. The shortcut never presses the instant buttons: from the ship screen it opens the
// upgrades; once every component is done, the game's tier-up popup, then its Tier Up button, which starts the timed
// tier-up; then the speedup popup, then its one-click button, whose speedups stop at the free time; then the free
// finish. Speedups that do not reach the free time leave the rest to the player.

#include "config.h"
#include "features/features.h"
#include "features/ship_tier_up_steps.h"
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

#include <chrono>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace
{
using Clock = std::chrono::steady_clock;
using ship_tier_up::PressStep;

constexpr int32_t kScreenStateReadyToTierUp = 1;

// --- Shift+click on a component ---

// The semaphore of the game's component upgrade request: the pair seen on every real upgrade so far, until the
// game sends another.
int32_t upgrade_sem_category = -2004973561;
int32_t upgrade_sem_instance = -503705004;

void FleetsManager_RequestUpgrade_Hook(auto original, FleetsManager* _this, ShipModel* ship, int32_t slot_index,
                                       ComponentSpec* original_spec, int32_t semaphore_category,
                                       int32_t semaphore_instance, il2cpp::Object* callbacks)
{
  upgrade_sem_category = semaphore_category;
  upgrade_sem_instance = semaphore_instance;
  original(_this, ship, slot_index, original_spec, semaphore_category, semaphore_instance, callbacks);
}

// A component upgrade sent to the game: the ship, its slot and the component there, which changes once it is upgraded.
struct SentUpgrade {
  int64_t           ship = 0;
  int32_t           slot = 0;
  int64_t           spec = 0;
  Clock::time_point at{};
};
std::vector<SentUpgrade> sent_upgrades;

// The server takes about a second to answer. Until then the tile still shows the old component, and another click must
// not send its upgrade again.
constexpr auto kUpgradeAnswer = std::chrono::seconds(5);

// Upgrades the component without its popup. False when there is nothing to send, which leaves the click to the game.
bool UpgradeComponent(ComponentUpgradeContext* component)
{
  auto* fleets = FleetsManager::Instance();
  auto* ship   = component ? component->ship() : nullptr;
  auto* spec   = component ? component->Spec() : nullptr;
  if (!fleets || !ship || !spec)
    return false;
  const SentUpgrade upgrade{ship->Id(), component->SlotIndex(), spec->Id(), Clock::now()};
  std::erase_if(sent_upgrades, [&](const SentUpgrade& sent) { return upgrade.at - sent.at > kUpgradeAnswer; });
  for (const auto& sent : sent_upgrades)
    if (sent.ship == upgrade.ship && sent.slot == upgrade.slot && sent.spec == upgrade.spec)
      return true;
  sent_upgrades.push_back(upgrade);
  spdlog::info("[ShipUpgrades] upgrading component {} of ship {}", upgrade.slot, upgrade.ship);
  fleets->RequestUpgrade(ship, upgrade.slot, spec, upgrade_sem_category, upgrade_sem_instance);
  return true;
}

void ComponentButtonWidget_OnClick_Hook(auto original, ComponentButtonWidget* _this)
{
  unity::Key::Poll();
  const bool shift = unity::Key::Pressed(unity::KeyCode::LeftShift) || unity::Key::Pressed(unity::KeyCode::RightShift);
  if (shift && _this->state() == ComponentButtonWidget::kPayable && UpgradeComponent(_this->Context()))
    return;
  original(_this);
}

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

// --- The shortcut ---

// The tier-up popup, the jobs manager and the object tracker, which finds the screens, are there.
bool              tier_up_available = false;
PressStep         last_ship_press   = PressStep::kNone;
Clock::time_point last_ship_press_at{};
int32_t           speedups_spent_job = 0;
// The ship whose tier-up a press started, for the presses that follow off the upgrade screen.
int64_t tier_up_ship = 0;

void PressTierUpShip(Clock::time_point now)
{
  auto* screen = Shown<ShipManagementUpgradeViewController>();
  auto* ship   = UpgradeScreenShip(screen);
  // Off the upgrade screen, the tier-up's speedups are for the ship screen's ship, or the one whose tier-up started.
  auto*         ship_screen = ship ? nullptr : Shown<ShipManagementViewController>();
  auto*         context     = ship_screen ? ship_screen->Context() : nullptr;
  auto*         fleet       = context ? context->CurrentFleet() : nullptr;
  auto*         fleet_ship  = fleet ? fleet->Ship() : nullptr;
  const int64_t ship_id     = ship ? ship->Id() : fleet_ship ? fleet_ship->Id() : tier_up_ship;
  auto*         job         = ship_id != 0 ? TierUpJob(ship_id) : nullptr;

  auto*      tier_button = ship && job == nullptr ? TierUpButton() : nullptr;
  const auto popup       = job ? SpeedupPopupJob() : std::nullopt;
  const auto step        = ship_tier_up::NextPressStep({
      .upgrade_screen = ship != nullptr,
      .ship_screen    = fleet != nullptr,
      .ready          = ship && screen->GetScreenState() == kScreenStateReadyToTierUp,
      .job            = job != nullptr,
      .tier_popup     = tier_button != nullptr,
      .speedup_popup  = job && popup == job->Id(),
      .spent          = job && speedups_spent_job == job->Id(),
  });
  if (now - last_ship_press_at < ship_tier_up::PressWait(last_ship_press, step)) {
    spdlog::info("[ShipUpgrades] waiting for the game to answer the last step");
    return;
  }

  switch (step) {
    case PressStep::kNone:
      spdlog::info("[ShipUpgrades] no tier-up is ready here");
      return;
    case PressStep::kOpenUpgrade:
      if (auto* state = Shown<ShipManagementScreenStateViewController>())
        state->DoUpgradeShip();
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
  // Like the other shortcuts, left to the game when the mod's hotkeys are off or text is being typed.
  if (!tier_up_available || !control.hotkeys_enabled || control.use_scopely_hotkeys || unity::Key::IsInputFocused()
      || !Shortcut::IsDown(Action::kTierUpShip) || now - last_hotkey < std::chrono::seconds(1))
    return;
  last_hotkey = now;
  PressTierUpShip(now);
}

void ResetShipUpgrades()
{
  sent_upgrades.clear();
  last_ship_press    = PressStep::kNone;
  speedups_spent_job = 0;
  tier_up_ship       = 0;
}

// --- Install ---

bool InstallShipUpgrades()
{
  tier_up_available =
      Config::Get().patches.objecttracker
      && static_cast<bool>(ShipManagementUpgradeViewController::Class::Method("OnTierUpButtonPressed", 0))
      && static_cast<bool>(JobsManager::Class::Method("GetJobs", 2))
      && static_cast<bool>(InventoryManager::Class::Method("ShowSpeedupPopup", 3));
  if (!tier_up_available)
    spdlog::warn(
        "[ShipUpgrades] tier_up_ship is off: it needs object tracking, the tier-up popup and the jobs manager");

  il2cpp::HookSet hooks("ShipUpgrades");
  IL2CPP_STAGE(hooks, ComponentButtonWidget::Class::Method("OnClick", 0), ComponentButtonWidget_OnClick_Hook);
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
