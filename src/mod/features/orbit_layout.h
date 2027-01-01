#pragma once

// Where the buttons of an orbit menu sit round the button in the corner that opens it. Units are the HUD canvas's.

#include <algorithm>
#include <numbers>
#include <vector>

#include <cmath>

namespace orbit
{
struct Spot {
  float x, y;
};

struct Layout {
  // From the middle of the corner button, for a menu in the bottom left corner. A menu on the right mirrors x.
  std::vector<Spot> spots;
  // The radius of the dark circle behind them all.
  float reach = 0.0f;
};

// Neighbours on a ring are at least this far apart, which leaves room for a label under each button.
inline constexpr float kSpacing = 118.0f;

// Spreads `count` buttons over quarter circles, from straight up to level with the corner button. A few share one
// ring; more fill rings of 4, 7 and then up to 10. The inner of several is wider, so that the last label but one stays
// clear of the button level with the corner. With `inner`, the first that many have the inner ring to themselves.
inline Layout Arrange(int count, int inner = 0)
{
  constexpr float kFirstRadius = 215.0f, kInnerRadius = 256.0f, kRingGap = 155.0f, kMargin = 95.0f;
  constexpr float kQuarter = std::numbers::pi_v<float> / 2.0f;
  constexpr int   kOneRing = 5;
  constexpr int   kRings[] = {4, 7, 10};
  Layout          layout;
  const float     first  = inner == 0 && count > kOneRing ? kInnerRadius : kFirstRadius;
  float           radius = 0.0f;
  for (size_t ring = 0; count > 0; ++ring) {
    const int   room = ring == 0 && inner > 0           ? inner
                       : ring == 0 && count <= kOneRing ? kOneRing
                                                        : kRings[std::min(ring, std::size(kRings) - 1)];
    const int   here = std::min(count, room);
    const float gaps = static_cast<float>(here - 1);
    radius           = std::max(ring == 0 ? first : radius + kRingGap, gaps * kSpacing / kQuarter);
    for (int i = 0; i < here; ++i) {
      const float angle = here == 1 ? kQuarter / 2.0f : kQuarter * (1.0f - static_cast<float>(i) / gaps);
      layout.spots.push_back({radius * std::cos(angle), radius * std::sin(angle)});
    }
    count -= here;
    layout.reach = radius + kMargin;
  }
  return layout;
}
} // namespace orbit
