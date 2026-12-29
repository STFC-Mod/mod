#include "features/faction_order.h"

#include <cassert>
#include <string_view>

int main()
{
  using namespace faction_order;
  // The store's tabs run Federation to Maverick; the popup's own order is the one the entries are listed in here.
  std::vector<Entry> entries{
      {10, 9, true, "Terran"},     {kKlingon, 2, false, "Klingon"},
      {11, 7, true, "Ex-Borg"},    {12, 11, false, "Maverick"},
      {13, 10, true, "DTI"},       {14, 5, true, "Rogue"},
      {15, 4, true, "Augment"},    {kFederation, 1, true, "Federation"},
      {16, 6, false, "Bajoran"},   {kRomulan, 3, false, "Romulan"},
      {17, 8, true, "Section 31"},
  };
  Sort(entries);
  constexpr std::string_view kExpected[] = {"Federation", "Klingon", "Romulan", "Bajoran",    "Maverick", "Augment",
                                            "DTI",        "Ex-Borg", "Rogue",   "Section 31", "Terran"};
  assert(std::ranges::equal(entries, kExpected, {}, &Entry::name));

  // Without names, the complete factions stay in tab order.
  std::vector<Entry> unnamed{{3, 3, true}, {2, 2, true}, {1, 9, false}};
  Sort(unnamed);
  assert(unnamed[0].id == 1 && unnamed[1].id == 2 && unnamed[2].id == 3);
}
