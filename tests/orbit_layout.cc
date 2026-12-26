#undef NDEBUG
#include "features/orbit_layout.h"

#include <cassert>

int main()
{
  assert(orbit::Arrange(0).spots.empty());
  for (int count = 1; count <= 20; ++count) {
    const auto layout = orbit::Arrange(count);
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
  // The five views share one ring; ten shortcuts need two.
  const auto views = orbit::Arrange(5);
  assert(std::abs(std::hypot(views.spots[0].x, views.spots[0].y) - std::hypot(views.spots[4].x, views.spots[4].y))
         < 0.1f);
  assert(orbit::Arrange(10).reach < 560.0f);
  // The label of the inner ring's last button but one ends above the button level with the corner.
  const auto nine = orbit::Arrange(9);
  assert(nine.spots[2].y - 88.0f / 2.0f - 40.0f >= nine.spots[3].y + 88.0f / 2.0f - 0.1f);
}
