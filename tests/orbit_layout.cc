#undef NDEBUG
#include "features/orbit_layout.h"

#include <cassert>

static float Radius(orbit::Spot spot)
{ return std::hypot(spot.x, spot.y); }

static void CheckLayout(int count, const orbit::Layout& layout)
{
  assert(layout.spots.size() == static_cast<size_t>(count));
  for (size_t i = 0; i < layout.spots.size(); ++i) {
    const auto a = layout.spots[i];
    // On screen, clear of the corner button, and inside the dark circle.
    assert(a.x > -0.1f && a.y > -0.1f);
    assert(std::hypot(a.x, a.y) >= 200.0f && std::hypot(a.x, a.y) < layout.reach);
    // Clear of the others; a straight line is a little shorter than the arc.
    for (size_t j = 0; j < i; ++j)
      assert(std::hypot(a.x - layout.spots[j].x, a.y - layout.spots[j].y) > 105.0f);
  }
}

int main()
{
  assert(orbit::Arrange(0).spots.empty());
  for (int count = 1; count <= 20; ++count)
    CheckLayout(count, orbit::Arrange(count));
  // Home alone below ops 51, and with Haven from there on, inside the ring of the other four views.
  for (int inner = 1; inner <= 2; ++inner) {
    const auto views = orbit::Arrange(inner + 4, inner);
    CheckLayout(inner + 4, views);
    for (int i = 0; i < inner + 4; ++i)
      assert(std::abs(Radius(views.spots[i]) - Radius(views.spots[i < inner ? 0 : inner])) < 0.1f);
    assert(Radius(views.spots[inner]) - Radius(views.spots[0]) > 128.0f);
  }
  // Five buttons share one ring; ten need two.
  const auto five = orbit::Arrange(5);
  assert(std::abs(Radius(five.spots[0]) - Radius(five.spots[4])) < 0.1f);
  assert(orbit::Arrange(10).reach < 560.0f);
  // The label of the inner ring's last button but one ends above the button level with the corner.
  const auto nine = orbit::Arrange(9);
  assert(nine.spots[2].y - 88.0f / 2.0f - 40.0f >= nine.spots[3].y + 88.0f / 2.0f - 0.1f);
  // With Claim All the left menu has ten, and its first four still share the inner ring.
  const auto ten = orbit::Arrange(10);
  assert(std::abs(Radius(ten.spots[0]) - Radius(ten.spots[3])) < 0.1f);
  assert(Radius(ten.spots[4]) - Radius(ten.spots[3]) > 128.0f);
}
