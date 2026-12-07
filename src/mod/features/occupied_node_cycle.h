#pragma once

#include <chrono>
#include <cstdint>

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
// The view cycles cargo, ship strength, then the node's own mining card, and back to cargo.
struct Cycle {
  using Clock = std::chrono::steady_clock;
  enum class Phase { kIdle, kAwaitLoot, kLoot, kStrength, kAwaitMining, kMining };
  Phase             phase = Phase::kIdle;
  Address           address;
  int64_t           node = 0, occupant = 0;
  Clock::time_point deadline{};

  bool Active() const
  { return phase != Phase::kIdle; }
  bool Pending() const
  { return phase == Phase::kAwaitLoot || phase == Phase::kAwaitMining; }
  void Clear()
  { *this = {}; }

  bool Begin(Address origin, int64_t node_id, int64_t fleet_id, Clock::time_point now)
  {
    Clear();
    if (origin.system <= 0 || node_id <= 0 || fleet_id <= 0 || node_id == fleet_id)
      return false;
    address  = origin;
    node     = node_id;
    occupant = fleet_id;
    Wait(Phase::kAwaitLoot, now);
    return true;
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
} // namespace occupied_node
