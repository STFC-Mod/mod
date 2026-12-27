#pragma once

#include "translations.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>

namespace occupied_node
{
struct Address {
  int64_t galaxy = 0, system = 0;
  int32_t instance                         = 0;
  bool    operator==(const Address&) const = default;
};

// Auto-open once per visible node selection, including when the setting is enabled while it is selected.
// A failed selection must not retry every frame, and hiding cargo must not immediately reopen it.
struct AutoOpen {
  using Clock = std::chrono::steady_clock;
  Address           address;
  int64_t           node = 0, occupant = 0;
  bool              requested = false;
  Clock::time_point ready_at{};

  bool Observe(Address current, int64_t selected, int64_t fleet, bool enabled, Clock::time_point now)
  {
    if (current != address || selected != node || fleet != occupant || !enabled) {
      requested = false;
      ready_at  = now + std::chrono::milliseconds(250);
    }
    address  = current;
    node     = selected;
    occupant = fleet;
    if (!enabled || selected <= 0 || fleet <= 0 || current.system <= 0 || requested || now < ready_at)
      return false;
    requested = true;
    return true;
  }
};

// Keep identities, never pooled viewers or managed contexts, between frames.
// Visit both occupant views in the chosen order, then return to the node's mining card.
struct Cycle {
  using Clock = std::chrono::steady_clock;
  enum class Phase { kIdle, kAwaitLoot, kAwaitStrength, kLoot, kStrength, kAwaitMining, kMining };
  Phase             phase = Phase::kIdle;
  Address           address;
  int64_t           node = 0, occupant = 0;
  bool              cargo_first = true;
  Clock::time_point deadline{};

  bool Active() const
  { return phase != Phase::kIdle; }
  bool AwaitingOccupant() const
  { return phase == Phase::kAwaitLoot || phase == Phase::kAwaitStrength; }
  bool Pending() const
  { return AwaitingOccupant() || phase == Phase::kAwaitMining; }
  void Clear()
  { *this = {}; }

  bool Begin(Address origin, int64_t node_id, int64_t fleet_id, Clock::time_point now, bool start_with_cargo)
  {
    Clear();
    if (origin.system <= 0 || node_id <= 0 || fleet_id <= 0 || node_id == fleet_id)
      return false;
    address     = origin;
    node        = node_id;
    occupant    = fleet_id;
    cargo_first = start_with_cargo;
    Wait(cargo_first ? Phase::kAwaitLoot : Phase::kAwaitStrength, now);
    return true;
  }

  Phase NextFromOccupant(bool cargo_shown) const
  {
    if (cargo_shown)
      return cargo_first ? Phase::kStrength : Phase::kAwaitMining;
    // Keep a manual cargo close on the first view from counting as a shortcut step.
    return cargo_first && phase == Phase::kStrength ? Phase::kAwaitMining : Phase::kAwaitLoot;
  }

  void Wait(Phase next, Clock::time_point now)
  {
    phase    = next;
    deadline = now + std::chrono::seconds(2);
  }

  bool Matches(Address current, int64_t selected, Clock::time_point now) const
  {
    if (!Active() || current != address || (Pending() && now >= deadline))
      return false;
    // The mining card belongs to the cycle only while it was asked for; dismissing it ends the cycle.
    if (phase == Phase::kMining)
      return selected == node;
    return selected == occupant || (Pending() && (selected == 0 || selected == node));
  }
};

// 1234567 as "1,234,567".
inline std::string GroupedNumber(uint64_t value)
{
  auto digits = std::to_string(value);
  for (auto i = static_cast<int64_t>(digits.size()) - 3; i > 0; i -= 3)
    digits.insert(static_cast<size_t>(i), ",");
  return digits;
}

// Seconds as "2d 4h", "3h 05m", "12m" or "<1m"; empty when not a positive, finite time.
inline std::string ShortDuration(double seconds)
{
  if (!std::isfinite(seconds) || seconds <= 0)
    return {};
  const auto minutes = static_cast<int64_t>(std::min(seconds, 1e12) / 60);
  if (minutes < 1)
    return "<1m";
  const auto days = minutes / 1440, hours = minutes / 60 % 24, mins = minutes % 60;
  if (days > 0)
    return std::to_string(days) + "d " + std::to_string(hours) + "h";
  if (hours > 0)
    return std::to_string(hours) + "h " + (mins < 10 ? "0" : "") + std::to_string(mins) + "m";
  return std::to_string(mins) + "m";
}

// The node's mining data as one line for the occupant's card: "Parsteel | 12,345 left | 1,200/h | 3h 05m".
// The rate and time are left out when unknown.
// `left` is how the amount left is written, for a translation.
inline std::string MiningLine(std::string_view resource, int64_t remaining, int64_t per_hour, double seconds_left,
                              std::string_view left = "{{amount}} left")
{
  std::string line(resource.empty() ? "Mining" : resource);
  line +=
      " | "
      + translations::Fill(left, {{"amount", GroupedNumber(static_cast<uint64_t>(std::max<int64_t>(remaining, 0)))}});
  if (per_hour > 0)
    line += " | " + GroupedNumber(static_cast<uint64_t>(per_hour)) + "/h";
  if (const auto time = ShortDuration(seconds_left); !time.empty())
    line += " | " + time;
  return line;
}
} // namespace occupied_node
