#pragma once

#include "config.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <optional>
#include <vector>

namespace fleet_alerts
{
enum Event : uint32_t {
  kSystem      = 1 << 0,
  kDestination = 1 << 1,
  kMining      = 1 << 2,
  kDocked      = 1 << 3,
  kRepaired    = 1 << 4,
  kOpc         = 1 << 5,
};

struct Alert {
  Event             event;
  NotificationSound Config::Audio::* sound;
  bool Config::Ui::* desktop;
  const char*        message;
};

inline constexpr std::array kAlerts{
    Alert{kSystem, &Config::Audio::alert_fleet_arrived_in_system, &Config::Ui::notify_fleet_arrived_in_system,
          "{{ship}} entered the system."},
    Alert{kDestination, &Config::Audio::alert_fleet_arrived_at_destination,
          &Config::Ui::notify_fleet_arrived_at_destination, "{{ship}} reached its destination."},
    Alert{kMining, &Config::Audio::alert_fleet_started_mining, &Config::Ui::notify_fleet_started_mining,
          "{{ship}} started mining."},
    Alert{kDocked, &Config::Audio::alert_fleet_docked, &Config::Ui::notify_fleet_docked, "{{ship}} docked."},
    Alert{kRepaired, &Config::Audio::alert_fleet_repair_complete, &Config::Ui::notify_fleet_repair_complete,
          "{{ship}} finished repairs."},
    Alert{kOpc, &Config::Audio::alert_fleet_miner_opc, &Config::Ui::notify_fleet_miner_opc,
          "{{ship}} is over protected cargo."},
};

struct Selection {
  uint32_t sounds  = 0;
  uint32_t desktop = 0;
  uint32_t Any() const
  { return sounds | desktop; }
};

inline Selection Selected(const Config& config)
{
  Selection result;
  for (const auto& alert : kAlerts) {
    if (config.audio.*alert.sound != NotificationSound::kNone)
      result.sounds |= alert.event;
    if (config.ui.*alert.desktop)
      result.desktop |= alert.event;
  }
  return result;
}

// Both audio backends replace the playing cue. Allow one pending cue per event, in arrival order.
// Half a second covers even the longest built-in cue. Drop pending work after a long frame stall.
class CueQueue
{
public:
  using Clock = std::chrono::steady_clock;

  void Push(uint32_t events, Clock::time_point now)
  {
    DropAfterStall(now);
    for (const auto& alert : kAlerts)
      if ((events & alert.event) && !std::ranges::contains(pending_, &alert))
        pending_.push_back(&alert);
  }

  const Alert* Take(uint32_t enabled, Clock::time_point now)
  {
    DropAfterStall(now);
    std::erase_if(pending_, [&](const Alert* alert) { return !(enabled & alert->event); });
    if (pending_.empty() || now < next_)
      return nullptr;
    const auto* alert = pending_.front();
    pending_.erase(pending_.begin());
    next_ = now + std::chrono::milliseconds(500);
    return alert;
  }

private:
  void DropAfterStall(Clock::time_point now)
  {
    if (now - last_ >= std::chrono::seconds(3))
      pending_.clear();
    last_ = now;
  }

  std::vector<const Alert*> pending_;
  Clock::time_point         last_{};
  Clock::time_point         next_{};
};

// Only the distinctions needed for alert transitions. Unknown reads reset a slot instead.
enum class Activity { Other, Charging, Warping, Impulsing, Destination, Mining, Battling, Docked, Repairing };

struct Slot {
  int64_t             fleet    = 0;
  Activity            previous = Activity::Other;
  Selection           observed;
  std::optional<bool> opc;

  // Disable immediately, even between polls. Each newly enabled channel needs its own silent first sample.
  void Retain(Selection enabled)
  {
    observed.sounds &= enabled.sounds;
    observed.desktop &= enabled.desktop;
  }

  // A cached reading from before opt-in cannot establish the new channel's cargo baseline.
  bool NeedsFreshCargo(int64_t id, Selection enabled) const
  {
    return fleet != id || previous != Activity::Mining || (enabled.sounds & ~observed.sounds & kOpc)
           || (enabled.desktop & ~observed.desktop & kOpc);
  }

  Selection Observe(int64_t id, Activity state, bool from_warp, std::optional<bool> over_limit, Selection enabled)
  {
    if (fleet != id)
      *this = {.fleet = id};
    Retain(enabled);
    uint32_t event = 0;
    if (state == Activity::Impulsing
        && (previous == Activity::Warping || (previous == Activity::Charging && from_warp)))
      event = kSystem;
    else if (state == Activity::Destination && previous == Activity::Impulsing)
      event = kDestination;
    else if (state == Activity::Mining) {
      if (previous != Activity::Mining)
        event = kMining;
      else if (opc == false && over_limit == true)
        event = kOpc;
    } else if (state == Activity::Docked) {
      if (previous == Activity::Repairing)
        event = kRepaired;
      else if (previous != Activity::Docked && previous != Activity::Other)
        event = kDocked;
    }
    const Selection publish{event & observed.sounds, event & observed.desktop};
    previous = state;
    observed = enabled;
    opc      = over_limit;
    return publish;
  }
};
} // namespace fleet_alerts
