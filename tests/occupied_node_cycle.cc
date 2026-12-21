#include "features/occupied_node_cycle.h"

#include <cassert>
#include <cmath>

int main()
{
  using namespace occupied_node;
  using namespace std::chrono_literals;
  Cycle         cycle;
  const auto    start = Cycle::Clock::time_point{};
  const Address origin{4, 5'000'000'011LL, 1};
  const int64_t node = 9'000'000'011LL, fleet = 8'000'000'022LL;
  assert(!cycle.Begin(origin, node, node, start, true));
  assert(!cycle.Active());
  assert(!cycle.Begin({}, node, fleet, start, true));
  assert(cycle.Begin(origin, node, fleet, start, true));
  assert(cycle.AwaitingOccupant() && cycle.phase == Cycle::Phase::kAwaitLoot);
  assert(cycle.node == node && cycle.occupant == fleet);
  assert(cycle.Matches(origin, node, start));
  assert(cycle.Matches(origin, 0, start + 1s));
  assert(cycle.Matches(origin, fleet, start + 1s));
  assert(!cycle.Matches(origin, fleet + 1, start + 1s));
  assert(!cycle.Matches({4, origin.system + 1, 1}, fleet, start));
  assert(!cycle.Matches({4, origin.system, 2}, fleet, start));
  assert(!cycle.Matches({5, origin.system, 1}, fleet, start));
  assert(!cycle.Matches(origin, fleet, start + 2s));

  for (auto phase : {Cycle::Phase::kLoot, Cycle::Phase::kStrength}) {
    cycle.phase = phase;
    assert(cycle.Matches(origin, fleet, start + 100s));
    assert(!cycle.Matches(origin, node, start + 100s));
    assert(!cycle.Matches(origin, 0, start + 100s));
  }
  cycle.Wait(Cycle::Phase::kAwaitLoot, start + 100s);
  assert(cycle.Active() && cycle.Pending());
  assert(cycle.Matches(origin, node, start + 101s));
  assert(cycle.Matches(origin, 0, start + 101s));
  assert(cycle.Matches(origin, fleet, start + 101s));
  assert(!cycle.Matches(origin, node, start + 102s));
  // Reopening cargo keeps the same occupant, never restores the plain mining card.
  cycle.phase = Cycle::Phase::kLoot;
  assert(cycle.Matches(origin, fleet, start + 103s));
  assert(!cycle.Matches(origin, node, start + 103s));
  assert(cycle.NextFromOccupant(true) == Cycle::Phase::kStrength);
  assert(cycle.NextFromOccupant(false) == Cycle::Phase::kAwaitLoot); // Manually closed the first view.
  cycle.phase = Cycle::Phase::kStrength;
  assert(cycle.NextFromOccupant(false) == Cycle::Phase::kAwaitMining);
  // From ship strength the cycle returns to the node's mining card, which it then holds while it stays selected.
  cycle.Wait(Cycle::Phase::kAwaitMining, start + 104s);
  assert(cycle.Active() && cycle.Pending());
  assert(cycle.Matches(origin, fleet, start + 104s));
  assert(cycle.Matches(origin, 0, start + 104s));
  assert(cycle.Matches(origin, node, start + 105s));
  assert(!cycle.Matches(origin, node, start + 106s));
  cycle.phase = Cycle::Phase::kMining;
  assert(!cycle.Pending());
  assert(cycle.Matches(origin, node, start + 200s));
  assert(!cycle.Matches(origin, fleet, start + 200s));
  assert(!cycle.Matches(origin, 0, start + 200s));
  assert(!cycle.Matches({4, origin.system + 1, 1}, node, start + 200s));
  cycle.Clear();
  assert(!cycle.Active() && cycle.node == 0 && cycle.occupant == 0);

  // The mining line shown on the occupant's card.
  assert(GroupedNumber(0) == "0" && GroupedNumber(999) == "999" && GroupedNumber(1000) == "1,000");
  assert(GroupedNumber(1234567) == "1,234,567");
  assert(ShortDuration(0).empty() && ShortDuration(-5).empty() && ShortDuration(NAN).empty());
  assert(ShortDuration(INFINITY).empty() && ShortDuration(30) == "<1m" && ShortDuration(720) == "12m");
  assert(ShortDuration(11100) == "3h 05m" && ShortDuration(187200) == "2d 4h");
  assert(MiningLine("Parsteel", 12345, 1200, 11100) == "Parsteel | 12,345 left | 1,200/h | 3h 05m");
  assert(MiningLine("", -3, 0, NAN) == "Mining | 0 left");
  assert(cycle.Begin(origin, node, fleet + 1, start + 105s, false));
  assert(cycle.occupant == fleet + 1);
  assert(cycle.AwaitingOccupant() && cycle.phase == Cycle::Phase::kAwaitStrength);
  assert(cycle.Matches(origin, fleet + 1, start + 106s));
  assert(!cycle.Matches(origin, fleet, start + 106s)); // A stale occupant must not receive the new order.
  assert(!cycle.Matches(origin, fleet + 1, start + 107s));
  cycle.phase = Cycle::Phase::kStrength;
  assert(cycle.NextFromOccupant(false) == Cycle::Phase::kAwaitLoot);
  cycle.phase = Cycle::Phase::kLoot;
  assert(cycle.NextFromOccupant(true) == Cycle::Phase::kAwaitMining);
  AutoOpen auto_open;
  assert(!auto_open.Observe(origin, node, fleet, false, start));
  assert(!auto_open.Observe(origin, node, fleet, true, start));
  assert(!auto_open.Observe(origin, node, fleet, true, start + 249ms));
  assert(auto_open.Observe(origin, node, fleet, true, start + 250ms));
  assert(!auto_open.Observe(origin, node, fleet, true, start + 1s)); // no repeated selection
  assert(!auto_open.Observe({}, 0, 0, true, start + 2s));            // card loading/dismissed
  assert(!auto_open.Observe(origin, node, fleet, true, start + 3s));
  assert(auto_open.Observe(origin, node, fleet, true, start + 3250ms));
  // A rebound pooled card or a different instance must settle again.
  assert(!auto_open.Observe(origin, node, fleet + 1, true, start + 4s));
  assert(!auto_open.Observe(origin, node, fleet + 2, true, start + 4200ms));
  assert(!auto_open.Observe(origin, node, fleet + 2, true, start + 4300ms));
  assert(auto_open.Observe(origin, node, fleet + 2, true, start + 4450ms));
  assert(!auto_open.Observe({4, origin.system, 2}, node, fleet, true, start + 5s));
  assert(!auto_open.Observe(origin, node, fleet, false, start + 6s));
  assert(!auto_open.Observe(origin, node, fleet, true, start + 6s));
  assert(auto_open.Observe(origin, node, fleet, true, start + 6250ms));
}
