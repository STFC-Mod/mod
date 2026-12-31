#pragma once

// The order of the faction store's reputation popup, apart from the game so the tests can run it.

#include <algorithm>
#include <cstdint>
#include <string>
#include <tuple>
#include <vector>

namespace faction_order
{
// FactionIDConsts in the client.
constexpr int64_t kFederation = 2064723306;
constexpr int64_t kKlingon    = 4153667145;
constexpr int64_t kRomulan    = 669838839;

struct Entry {
  int64_t id = 0;
  // The store's tabs are in ascending order of this.
  int32_t tab      = 0;
  bool    complete = false;
  // Only read for complete factions.
  std::string name;
  // Its place in the list the game passed.
  int32_t index = 0;
};

// Federation, Klingon and Romulan, then the incomplete factions in tab order, then the complete ones by name.
inline void Sort(std::vector<Entry>& entries)
{
  const auto key = [](const Entry& entry) {
    const int32_t main = entry.id == kFederation ? 0 : entry.id == kKlingon ? 1 : entry.id == kRomulan ? 2 : 3;
    const bool    last = main == 3 && entry.complete;
    return std::tuple(main, last, last ? entry.name : std::string(), entry.tab);
  };
  std::ranges::stable_sort(entries, {}, key);
}
} // namespace faction_order
