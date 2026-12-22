#pragma once

// What a press of tier_up_ship does next. Free of game types so tests can drive it; ship_upgrades.cc reads the game
// into a snapshot and carries out the step it gets back.

#include <chrono>
#include <cstdint>

namespace ship_tier_up
{
// Each press does the one step the ship is at, as the repair key does, and leaves the next for another press. The
// tier-up is the game's timed one, paid with speedups through the game's own popups; the instant buttons, which pay
// with Latinum, are never pressed.
enum class PressStep : uint8_t {
  kNone,
  kOpenUpgrade,   // Press the ship screen's Upgrade button.
  kOpenTierUp,    // Open the game's tier-up popup.
  kStartTierUp,   // Press its Tier Up button, which starts the timed job.
  kAskSpeedup,    // The speedup popup, or, within the free time, the free finish.
  kSpendSpeedups, // Press the speedup popup's one-click button, whose speedups stop at the free time.
  kManual,        // The speedups did not reach the free time: the rest is the player's.
};

struct PressView {
  bool upgrade_screen = false; // The ship upgrade screen is shown.
  bool ship_screen    = false; // The ship management screen is shown, with its Upgrade button.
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
  return ship.ready ? PressStep::kOpenTierUp : PressStep::kNone;
}

// How long after `last` a press that would do `next` is still waiting for the game, and is ignored. The server takes
// about two seconds to answer, and answers the same request again with an error window.
constexpr std::chrono::milliseconds PressWait(PressStep last, PressStep next)
{
  constexpr std::chrono::milliseconds kServer{5000};
  // Screens and popups open without the server, and can be opened again after the player closes them.
  constexpr std::chrono::milliseconds kScreen{1500};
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
} // namespace ship_tier_up
