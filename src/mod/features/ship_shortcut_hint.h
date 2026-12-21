#pragma once

// Selection shortcuts for fleet bar badges and the player's ship labels in System View.

#include "shortcuts.h"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

// RequestSelect takes a position in FleetBarContext::FleetData. The bar's badges know the native dock index,
// which can have gaps, and System View knows the fleet ID. Both follow the same eight selectable positions.
inline constexpr std::size_t kShipShortcutCount =
    static_cast<std::size_t>(Action::kSelectShip8) - static_cast<std::size_t>(Action::kSelectShip1) + 1;

template <typename FleetKeyAt> Action FleetBarShortcut(int64_t key, std::size_t fleet_count, FleetKeyAt key_at)
{
  for (std::size_t position = 0; position < fleet_count && position < kShipShortcutCount; ++position) {
    if (key_at(position) == key)
      return static_cast<Action>(static_cast<int>(Action::kSelectShip1) + position);
  }
  return Action::kCount;
}

template <typename FleetIndexAt>
Action ShipShortcutHintAction(Action native_action, std::size_t fleet_count, FleetIndexAt fleet_index_at)
{
  if (native_action < Action::kSelectShip1 || native_action > Action::kSelectShip8)
    return native_action;

  const auto fleet_index = static_cast<int>(native_action) - static_cast<int>(Action::kSelectShip1);
  return FleetBarShortcut(fleet_index, fleet_count, fleet_index_at);
}

inline std::string SystemFleetShortcut(int64_t id, std::span<const int64_t> ids)
{
  // Missing data and empty bar slots both read as zero.
  if (id <= 0)
    return {};
  const auto action = FleetBarShortcut(id, ids.size(), [ids](std::size_t i) { return ids[i]; });
  return action == Action::kCount ? std::string{} : Shortcut::Hint(action);
}
