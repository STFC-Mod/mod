#pragma once

// Rank the last connections into a system. The native pathfinder still decides
// whether a ship can reach each neighbor and take its direct final connection.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <span>
#include <vector>

namespace smart_warp
{
struct Galaxy {
  std::span<const int64_t> ids;
  std::span<const int32_t> x, z;
  std::span<const int64_t> sources, targets;
};

inline std::vector<int64_t> BetterApproaches(Galaxy map, int64_t start, int64_t destination, int64_t current,
                                             double target_x, double target_z)
{
  if (map.ids.size() != map.x.size() || map.ids.size() != map.z.size() || map.sources.size() != map.targets.size()
      || !std::isfinite(target_x) || !std::isfinite(target_z))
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
  const double baseline = normal->projection;
  std::stable_sort(options.begin(), options.end(), [](auto a, auto b) { return a.projection > b.projection; });
  std::vector<int64_t> candidates;
  for (const auto& option : options)
    if (option.id != start && option.projection > baseline + 0.001)
      candidates.push_back(option.id);
  return candidates;
}
} // namespace smart_warp
