#pragma once

// How the warp-or-jump prompt is answered. Free of game types so tests can drive it.

#include "config.h"

#include <cmath>
#include <cstdint>
#include <optional>

// The length of a warp as the game's timers show it, when it has one: an unreachable system has no usable time.
inline std::optional<float> WarpSeconds(float seconds)
{ return std::isfinite(seconds) && seconds > 0.0f ? std::optional(seconds) : std::nullopt; }

// `ship_rule` is what the ship lists say for the ship, and always wins. Otherwise a warp of at least `jump_after`
// seconds jumps, when that is above zero and the ship `can_jump`. Anything else gets the `fallback`.
inline InstantWarpConfirmation ChooseInstantWarp(std::optional<InstantWarpConfirmation> ship_rule,
                                                 std::optional<float> warp_seconds, int32_t jump_after, bool can_jump,
                                                 InstantWarpConfirmation fallback)
{
  if (ship_rule)
    return *ship_rule;
  if (jump_after > 0 && can_jump && warp_seconds && *warp_seconds >= static_cast<float>(jump_after))
    return InstantWarpConfirmation::kJump;
  return fallback;
}
