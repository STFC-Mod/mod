#include "features/ship_tier_up_steps.h"

#include <iostream>

using namespace std::chrono_literals;
using namespace ship_tier_up;

namespace
{
using enum PressStep;

// Off the upgrade screen, the ship screen's Upgrade button; elsewhere nothing.
static_assert(NextPressStep({}) == kNone);
static_assert(NextPressStep({.ship_screen = true}) == kOpenUpgrade);
// On it, once every component is done, the game's tier-up popup and then its Tier Up button.
static_assert(NextPressStep({.upgrade_screen = true}) == kNone);
static_assert(NextPressStep({.upgrade_screen = true, .ready = true}) == kOpenTierUp);
static_assert(NextPressStep({.upgrade_screen = true, .ready = true, .tier_popup = true}) == kStartTierUp);
// A running tier-up comes first, on any screen.
static_assert(NextPressStep({.upgrade_screen = true, .ready = true, .job = true}) == kAskSpeedup);
static_assert(NextPressStep({.job = true}) == kAskSpeedup);
// Its speedup popup is spent once; after that, asking again takes the free finish, or shows a second popup that is
// left to the player.
static_assert(NextPressStep({.job = true, .speedup_popup = true}) == kSpendSpeedups);
static_assert(NextPressStep({.job = true, .spent = true}) == kAskSpeedup);
static_assert(NextPressStep({.job = true, .speedup_popup = true, .spent = true}) == kManual);

// A press the game has not answered yet is ignored, so no request is sent twice.
static_assert(PressWait(kStartTierUp, kStartTierUp) == 5000ms);
static_assert(PressWait(kAskSpeedup, kAskSpeedup) == 5000ms);
static_assert(PressWait(kSpendSpeedups, kSpendSpeedups) == 5000ms);
static_assert(PressWait(kStartTierUp, kOpenTierUp) == 5000ms);
static_assert(PressWait(kAskSpeedup, kOpenTierUp) == 5000ms);
static_assert(PressWait(kAskSpeedup, kOpenUpgrade) == 5000ms);
// The speedups are answered about when their popup closes.
static_assert(PressWait(kSpendSpeedups, kAskSpeedup) == 2000ms);
// Screens and popups reopen sooner; moving on needs no wait.
static_assert(PressWait(kOpenTierUp, kOpenTierUp) == 1500ms);
static_assert(PressWait(kOpenUpgrade, kOpenUpgrade) == 1500ms);
static_assert(PressWait(kOpenTierUp, kStartTierUp) == 0ms);
static_assert(PressWait(kStartTierUp, kAskSpeedup) == 0ms);
static_assert(PressWait(kAskSpeedup, kSpendSpeedups) == 0ms);
static_assert(PressWait(kNone, kAskSpeedup) == 0ms);
} // namespace

int main()
{ std::cout << "Ship tier-up press decisions passed\n"; }
