#pragma once

// Decisions for a shared Primary and Add to Queue press while the card has no ship hull.

#include <cstdint>
#include <optional>
#include <string>

struct StationCard {
  bool        valid;
  bool        foreign;
  bool        without_add;
  bool        selected;
  std::string owner;
  std::string selected_user;
};

struct FleetRetry {
  bool        primary;
  bool        queue;
  int64_t     target_id;
  int64_t     poi_id;
  std::string station_user;

  bool operator==(const FleetRetry&) const = default;
};

// A player station can remain hull-less and have no queueable POI ID. Commit to Engage only when the
// card and its buttons identify the selected player. Repeating this decision must give the same result.
inline std::optional<FleetRetry> ChooseFleetRetry(bool primary, bool queue, int64_t target_id, int64_t poi_id,
                                                  const std::optional<StationCard>& station)
{
  if (primary && queue && station) {
    if (target_id > 0 && station->valid && station->foreign && station->without_add && station->selected
        && !station->owner.empty() && station->owner == station->selected_user)
      return FleetRetry{true, false, target_id, poi_id, station->owner};
    primary = false;
  }
  if (queue && (poi_id == 0 || poi_id == -1))
    return {};
  primary = primary && target_id != 0 && target_id != -1;
  if (!primary && !queue)
    return {};
  return FleetRetry{primary, queue, target_id, poi_id, {}};
}
