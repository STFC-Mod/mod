// [audio] alert_fleet_* and [ui] notify_fleet_* watch the player's own docks even when sync and the HUD are off.

#include "features/fleet_notifications.h"
#include "config.h"
#include "features/desktop_notifications_mac.h"
#include "features/features.h"
#include "features/fleet_opc_sample.h"
#include "features/notification_audio.h"
#include "mod.h"
#include "translations.h"

#include "game/fleet.h"

#include <array>
#include <chrono>
#include <optional>
#include <string>

namespace
{
using namespace std::chrono_literals;
using FleetAlertClock = std::chrono::steady_clock;

// Match the ten slots watched by fleet sync. Keep only values across frames.
std::array<fleet_alerts::Slot, 10> fleet_alert_slots;
FleetAlertClock::time_point        next_fleet_alert_poll;

fleet_alerts::CueQueue fleet_cues;

void ResetFleetNotifications()
{
  fleet_cues            = {};
  fleet_alert_slots     = {};
  next_fleet_alert_poll = {};
#if __APPLE__
  mac_banners::Invalidate();
#endif
}

fleet_alerts::Activity FleetActivity(FleetState state)
{
  using enum fleet_alerts::Activity;
  switch (state) {
    case FleetState::WarpCharging:
      return Charging;
    case FleetState::Warping:
      return Warping;
    case FleetState::Impulsing:
      return Impulsing;
    case FleetState::Mining:
      return Mining;
    case FleetState::Battling:
      return Battling;
    case FleetState::Docked:
      return Docked;
    case FleetState::Repairing:
      return Repairing;
    case FleetState::IdleInSpace:
    case FleetState::CanRecall:
    case FleetState::CanEngage:
    case FleetState::CanLocate:
    case FleetState::Deployed:
    case FleetState::Capturing:
      return Destination;
    default:
      return Other;
  }
}

void PublishFleetAlert(FleetPlayerData* fleet, int32_t slot, fleet_alerts::Selection events)
{
  if (events.sounds)
    fleet_cues.Push(events.sounds, FleetAlertClock::now());
#if _WIN32 || __APPLE__
  for (const auto& alert : fleet_alerts::kAlerts) {
    if (!(events.desktop & alert.event))
      continue;
    auto name = fleet->DisplayName();
    if (ModReloading() || !(Config::Get().ui.*alert.desktop))
      return;
    if (name.empty())
      name = Translate("Ship in slot {{slot}}", {{"slot", std::to_string(slot + 1)}});
    const auto body = Translate(alert.message, {{"ship", name}});
#if _WIN32
    ShowWindowsNotification(Translate("Fleet activity"), body);
#else
    EmitMacDesktopNotification(Translate("Fleet activity"), body);
#endif
  }
#endif
}

void FleetNotificationsFrame()
{
  using namespace fleet_alerts;
  const auto enabled = Selected(Config::Get());
  if (!enabled.Any()) {
    if (next_fleet_alert_poll != FleetAlertClock::time_point{}) {
      fleet_cues            = {};
      fleet_alert_slots     = {};
      next_fleet_alert_poll = {};
    }
    return;
  }
#if __APPLE__
  if (enabled.desktop)
    InitializeMacDesktopNotifications();
#endif
  for (auto& slot : fleet_alert_slots)
    slot.Retain(enabled);

  const auto now = FleetAlertClock::now();
  if (const auto* cue = fleet_cues.Take(enabled.sounds, now))
    PlayNotificationSound(Config::Get().audio.*cue->sound);
  if (now < next_fleet_alert_poll)
    return;
  next_fleet_alert_poll = now + 1s;
  auto* manager         = FleetsManager::Existing();
  if (!manager || !manager->HasFleetService()) {
    fleet_cues        = {};
    fleet_alert_slots = {};
    return;
  }

  for (int32_t slot = 0; slot < static_cast<int32_t>(fleet_alert_slots.size()); ++slot) {
    if (ModReloading())
      return;
    auto*      fleet = manager->GetFleetPlayerData(slot);
    auto&      known = fleet_alert_slots[slot];
    const auto id    = fleet && fleet->HasShip() ? fleet->Id() : 0;
    const auto state = id > 0 ? fleet->CurrentState() : FleetState::Unknown;
    if (state == FleetState::Unknown) {
      known = {};
      continue;
    }
    const auto activity = FleetActivity(state);
    // Poll briefly at a higher rate when a short transition matters to the selected alerts.
    const auto selected = enabled.Any();
    if (((activity == Activity::Charging || activity == Activity::Warping)
         && (selected & (kSystem | kDestination | kMining | kDocked)))
        || (activity == Activity::Impulsing && (selected & (kDestination | kMining | kDocked)))
        || (activity == Activity::Repairing && (selected & kRepaired))
        || ((activity == Activity::Battling || state == FleetState::Capturing) && (selected & (kMining | kDocked))))
      next_fleet_alert_poll = now + 250ms;

    const bool from_warp = (selected & kSystem) && activity == Activity::Impulsing
                           && known.previous == Activity::Charging && fleet->PreviousState() == FleetState::Warping;
    std::optional<bool> opc;
    if ((selected & kOpc) && activity == Activity::Mining) {
      if (known.NeedsFreshCargo(id, enabled))
        fleet_opc::Invalidate(slot);
      const auto cargo = fleet_opc::Read(fleet, slot, id, static_cast<int32_t>(state));
      if (cargo.known)
        opc = cargo.opc;
    }
    if (ModReloading())
      return;
    const auto events = known.Observe(id, activity, from_warp, opc, enabled);
    if (events.Any())
      PublishFleetAlert(fleet, slot, events);
  }
}
} // namespace

const Feature kFleetNotifications{"FleetNotifications", nullptr, nullptr, FleetNotificationsFrame,
                                  ResetFleetNotifications};
