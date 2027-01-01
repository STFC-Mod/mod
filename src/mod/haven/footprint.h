#pragma once

// Which of the Haven's scenery stands where something is built, without touching the game.

#include <algorithm>
#include <cmath>
#include <span>

// The ground that something covers, seen from above.
struct HavenFootprint {
  float x = 0.0f, z = 0.0f;           // its middle
  float half_x = 0.0f, half_z = 0.0f; // from there to its edges
};

// Whether a road or a building stands on a piece of scenery, rather than next to it. Branches and crystals reach
// further out than what they grow from, and may hang over the edge of a road, so only the inner part of the piece
// counts.
inline bool HavenBuiltOver(std::span<const HavenFootprint> built, const HavenFootprint& piece)
{
  constexpr float kInner = 0.6f;
  return std::ranges::any_of(built, [&](const HavenFootprint& one) {
    return std::abs(one.x - piece.x) <= one.half_x + kInner * piece.half_x
           && std::abs(one.z - piece.z) <= one.half_z + kInner * piece.half_z;
  });
}
