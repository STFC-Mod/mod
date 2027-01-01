#pragma once

// Rank the last connections into a system. The native pathfinder still decides
// whether a ship can reach each neighbor and take its direct final connection.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace smart_warp
{
// Keep close calls on the game's route, including time-sensitive armada joins.
inline constexpr double kMinimumSaving = 3.0;
inline constexpr size_t kMaxCandidates = 2;
inline constexpr auto   kSearchBudget  = std::chrono::milliseconds(200);

struct TravelTime {
  double warp{}, impulse{};

  double Total() const
  { return warp + impulse; }
  bool Valid() const
  { return warp > 0 && impulse >= 0 && std::isfinite(Total()); }
};

inline bool Faster(TravelTime normal, TravelTime alternative, int jump_after)
{
  if (!normal.Valid() || !alternative.Valid())
    return false;
  // With automatic jumps enabled, also guard the warp-only portion of a sub-threshold course.
  if (jump_after > 0 && normal.Total() < jump_after && alternative.warp > normal.warp)
    return false;
  return alternative.Total() + kMinimumSaving <= normal.Total();
}

// The ship emerges where a ray from the target toward the incoming system
// intersects the system border. Projection is along that unit direction.
inline double ImpulseDistance(double radius, double target_squared, double projection)
{ return std::sqrt(std::max(0.0, radius * radius - target_squared + projection * projection)) - projection; }

struct Galaxy {
  std::span<const int64_t> ids;
  std::span<const int32_t> x, z;
  std::span<const int64_t> sources, targets;
};

inline std::vector<int64_t> BetterApproaches(Galaxy map, int64_t start, int64_t destination, int64_t current,
                                             double target_x, double target_z, double radius, double impulse_speed)
{
  // Even opposite approaches save at most twice the target's distance
  // from the center. Skip the whole graph scan for near-center clicks.
  const double offset = std::hypot(target_x, target_z);
  if (map.ids.size() != map.x.size() || map.ids.size() != map.z.size() || map.sources.size() != map.targets.size()
      || !std::isfinite(offset) || !std::isfinite(radius) || !std::isfinite(impulse_speed) || impulse_speed <= 0
      || radius <= offset || 2 * offset < kMinimumSaving * impulse_speed)
    return {};
  const auto center = std::find(map.ids.begin(), map.ids.end(), destination);
  if (center == map.ids.end())
    return {};
  const auto d = center - map.ids.begin();

  // For a point inside the emergence circle, the shortest ray from the point
  // to the border is the one most aligned with the point's outward direction.
  // Normalize each connection so its galaxy length cannot bias the ranking.
  struct Approach {
    int64_t id;
    double  projection;
  };
  std::vector<Approach> options;
  for (size_t j = 0; j < map.targets.size(); ++j) {
    if (map.targets[j] != destination && map.sources[j] != destination)
      continue;
    const auto id = map.targets[j] == destination ? map.sources[j] : map.targets[j];
    if (std::ranges::find(options, id, &Approach::id) != options.end())
      continue;
    const auto pos = std::find(map.ids.begin(), map.ids.end(), id);
    if (pos == map.ids.end())
      continue;
    const auto   n = pos - map.ids.begin();
    const double x = double(map.x[n]) - map.x[d], z = double(map.z[n]) - map.z[d];
    const double length = std::hypot(x, z);
    if (length > 0)
      options.push_back({id, (target_x * x + target_z * z) / length});
  }

  auto normal = std::ranges::find(options, current, &Approach::id);
  if (normal == options.end())
    return {};
  const double squared  = offset * offset;
  const double baseline = ImpulseDistance(radius, squared, normal->projection);
  std::stable_sort(options.begin(), options.end(), [](auto a, auto b) { return a.projection > b.projection; });
  std::vector<int64_t> candidates;
  for (const auto& option : options) {
    // A small impulse improvement alone cannot justify another path search.
    const auto distance = ImpulseDistance(radius, squared, option.projection);
    if (option.id != start && option.id != destination && baseline - distance >= kMinimumSaving * impulse_speed)
      candidates.push_back(option.id);
    if (candidates.size() == kMaxCandidates)
      break;
  }
  return candidates;
}
} // namespace smart_warp
