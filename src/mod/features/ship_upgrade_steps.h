#pragma once

// What a press of upgrade_tier_components does next, and whether a component slot can be upgraded. Free of game
// types so tests can drive it; ship_upgrades.cc reads the game into these snapshots and carries out the step it gets
// back.

#include <chrono>
#include <cstdint>

namespace ship_upgrades
{
using namespace std::chrono_literals;

// How long a component upgrade request may take to show on its slot.
inline constexpr std::chrono::milliseconds kRequestTimeout = 12s;

// --- One slot ---

// ComponentButtonWidget's state: 0 cannot be upgraded, 1 can be paid from stock. kTileUnknown when the tile could not
// be read, so the slot's costs decide instead.
inline constexpr int32_t kTileLocked  = 0;
inline constexpr int32_t kTilePayable = 1;
inline constexpr int32_t kTileUnknown = -2;

struct SlotView {
  bool    has_upgrade = false; // The slot has a next spec.
  bool    unavailable = false; // The game marks the upgrade unavailable.
  bool    has_spec    = false; // The slot has a current spec, which the press compares to see the upgrade land.
  int32_t tile_state  = kTileUnknown;
  // Whether every cost can be paid from stock. Only read when tile_state is kTileUnknown.
  bool costs_payable = false;
};

// Whether the slot's costs have to be read: only when its tile could not be.
constexpr bool NeedsCostCheck(int32_t tile_state)
{ return tile_state == kTileUnknown; }

// A slot is upgraded when it has an upgrade that can be paid from stock; one that would need premium resources is not.
constexpr bool CanUpgradeSlot(const SlotView& slot)
{
  if (!slot.has_upgrade || slot.unavailable || !slot.has_spec || slot.tile_state == kTileLocked)
    return false;
  return slot.tile_state == kTilePayable || (slot.tile_state == kTileUnknown && slot.costs_payable);
}

// --- One press ---

// Each press does the one step the ship is at, as the repair key does, and leaves the next for another press. The
// tier-up is the game's timed one, paid with speedups through the game's own popups; the instant buttons, which pay
// with Latinum, are never pressed.
enum class PressStep : uint8_t {
  kNone,
  kOpenUpgrade,      // Press the ship screen's Upgrade button.
  kUpgradeComponent, // Upgrade one component.
  kOpenTierUp,       // Open the game's tier-up popup.
  kStartTierUp,      // Press its Tier Up button, which starts the timed job.
  kAskSpeedup,       // The speedup popup, or, within the free time, the free finish.
  kSpendSpeedups,    // Press the speedup popup's one-click button, whose speedups stop at the free time.
  kManual,           // The speedups did not reach the free time: the rest is the player's.
};

struct PressView {
  bool upgrade_screen = false; // The ship upgrade screen is shown.
  bool ship_screen    = false; // The ship management screen is shown, with its Upgrade button.
  bool component      = false; // A component can be upgraded.
  bool ready          = false; // Every component is done and the screen offers the tier-up.
  bool job            = false; // The ship has a tier-up job.
  bool tier_popup     = false; // The game's tier-up popup is open with its Tier Up button.
  bool speedup_popup  = false; // The speedup popup is open for this ship's tier-up job.
  bool spent          = false; // The one-click speedups were already pressed for this job.
};

constexpr PressStep NextPressStep(const PressView& ship)
{
  if (ship.job) {
    if (ship.speedup_popup)
      // A second popup means the speedups did not reach the free time; what to spend next is the player's choice.
      return ship.spent ? PressStep::kManual : PressStep::kSpendSpeedups;
    return PressStep::kAskSpeedup;
  }
  if (!ship.upgrade_screen)
    return ship.ship_screen ? PressStep::kOpenUpgrade : PressStep::kNone;
  if (ship.tier_popup)
    return PressStep::kStartTierUp;
  if (ship.ready)
    return PressStep::kOpenTierUp;
  return ship.component ? PressStep::kUpgradeComponent : PressStep::kNone;
}

// How long after `last` a press that would do `next` is still waiting for the game, and is ignored. The server takes
// about two seconds to answer, and answers the same request again with an error window.
constexpr std::chrono::milliseconds PressWait(PressStep last, PressStep next)
{
  constexpr std::chrono::milliseconds kServer{5000};
  // Screens and popups open without the server, and can be opened again after the player closes them.
  constexpr std::chrono::milliseconds kScreen{1500};
  // A component's request is waited for on its slot, not here.
  if (last == PressStep::kNone || last == PressStep::kUpgradeComponent || next == PressStep::kUpgradeComponent)
    return std::chrono::milliseconds{0};
  if (last == next)
    return next == PressStep::kOpenTierUp || next == PressStep::kOpenUpgrade ? kScreen : kServer;
  // The speedups' answer arrives about when their popup closes.
  if (last == PressStep::kSpendSpeedups && next == PressStep::kAskSpeedup)
    return std::chrono::milliseconds{2000};
  // A started tier-up has no job until the server answers, and a finished one leaves the screens as they were until it
  // does.
  const bool unanswered =
      (last == PressStep::kStartTierUp && next == PressStep::kOpenTierUp)
      || (last == PressStep::kAskSpeedup && (next == PressStep::kOpenTierUp || next == PressStep::kOpenUpgrade));
  return unanswered ? kServer : std::chrono::milliseconds{0};
}
} // namespace ship_upgrades
