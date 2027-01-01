#pragma once

// What one raid takes from a station, worked out without the game. The size of a raid follows stfc.phd's raid cheat
// sheet; the split follows real raids, which the sheet's rule does not match.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <numeric>
#include <string>

// Parsteel, tritanium and dilithium, or their sigma versions, in this order.
using RaidAmounts = std::array<double, 3>;

inline double RaidSum(const RaidAmounts& amounts)
{ return std::accumulate(amounts.begin(), amounts.end(), 0.0); }

// How a raid splits between the resources. The Reaver's come from the game's
// data, before any officer adds to them. The Amalgam's are not in the data; they are worked out from a real raid.
constexpr RaidAmounts kAmalgamRatio{5, 3, 1};
constexpr RaidAmounts kReaverRatio{10000, 2000, 1000};

struct RaidShip {
  double ability = 0; // the share of the station's cargo the ship's ability takes
  double bonus   = 0; // the sum of the bonuses that multiply the ability, 0.5 for +50%
  double hold    = 0; // the cargo hold, which fills before the ability counts

  double Share() const
  { return ability * (1 + bonus); }
};

// The whole haul of one raid on a station holding `total` of the resources the ship raids.
inline double RaidHaul(const RaidShip& ship, double total)
{
  if (total <= ship.hold)
    return std::max(total, 0.0);
  return std::min(ship.hold + ship.Share() * (total - ship.hold), total);
}

// One raid's haul by resource. Each takes a part by its ratio times what the station holds, up to all of it; what is
// left over goes to the others by what they still hold.
inline RaidAmounts RaidLoot(const RaidShip& ship, const RaidAmounts& station, const RaidAmounts& ratio)
{
  const RaidAmounts weights{station[0] * ratio[0], station[1] * ratio[1], station[2] * ratio[2]};
  const auto        haul   = RaidHaul(ship, RaidSum(station));
  const auto        weight = RaidSum(weights);
  RaidAmounts       loot{};
  if (haul <= 0 || weight <= 0)
    return loot;
  for (size_t i = 0; i < loot.size(); ++i)
    loot[i] = std::min(haul * weights[i] / weight, station[i]);
  const auto left = RaidSum(station) - RaidSum(loot);
  const auto rest = std::min(haul - RaidSum(loot), left);
  if (rest > 0)
    for (size_t i = 0; i < loot.size(); ++i)
      loot[i] += rest * (station[i] - loot[i]) / left;
  return loot;
}

// A Reaver's haul by resource. It splits by the ratio alone while the station can cover every part. Once one runs too
// low, what the station holds counts too, and the largest pile takes nearly everything.
inline RaidAmounts ReaverLoot(const RaidShip& ship, const RaidAmounts& station, const RaidAmounts& ratio)
{
  const auto  haul = RaidHaul(ship, RaidSum(station));
  RaidAmounts loot{};
  for (size_t i = 0; i < loot.size(); ++i) {
    loot[i] = haul * ratio[i] / RaidSum(ratio);
    if (loot[i] > station[i])
      return RaidLoot(ship, station, ratio);
  }
  return loot;
}

// Three digits and a unit, such as "12.3M"; whole numbers below a thousand, rounded down as the game does.
inline std::string RaidAmountText(double amount)
{
  constexpr std::array kUnits{"", "K", "M", "B", "T", "Q"};
  size_t               unit = 0;
  // 999.5 would round to four digits, so it moves up a unit already.
  while (amount >= 999.5 && unit + 1 < kUnits.size()) {
    amount /= 1000;
    ++unit;
  }
  if (unit == 0)
    return std::format("{:.0f}", std::floor(amount));
  return std::format("{:.{}f}{}", amount, amount < 9.995 ? 2 : amount < 99.95 ? 1 : 0, kUnits[unit]);
}
