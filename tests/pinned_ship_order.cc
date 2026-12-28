// The order of the pinned ships, the ships their editor offers and the file they are kept in, which need no game.
#ifdef NDEBUG
#undef NDEBUG
#endif

#include "features/pinned_ship_order.h"

#include <cassert>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

using namespace pinned_ship_order;

namespace
{
void TestSorting()
{
  using Order = std::vector<size_t>;
  // The last tile is Build Ship.
  std::vector<Slot> slots{{.ship = 202}, {.ship = 900}, {.ship = 101}, {.ship = 303}, {.ship = 901}, {}};
  assert((SortedIndices(slots, {}) == Order{5, 0, 1, 2, 3, 4}));
  // Pinned ships lead in pin order; the rest keep the game's order. A pin whose ship is not listed changes nothing.
  assert((SortedIndices(slots, {303, 404, 101}) == Order{5, 3, 2, 0, 1, 4}));
  // Ships that names claimed follow, in the order of the names.
  slots[1].name = 1;
  slots[4].name = 0;
  assert((SortedIndices(slots, {303}) == Order{5, 3, 4, 1, 0, 2}));
  assert((SortedIndices(slots, {}) == Order{5, 4, 1, 0, 2, 3}));
  // An ID pin wins over a name that claimed the same ship.
  assert((SortedIndices(slots, {900}) == Order{5, 1, 4, 0, 2, 3}));
  assert(SortedIndices({}, {1}).empty());
}

void TestMoving()
{
  using Pins = std::vector<int64_t>;
  Pins pins{1, 2, 3, 4};
  assert(Move(pins, 3, -1) && (pins == Pins{1, 3, 2, 4}));
  assert(Move(pins, 1, 1) && (pins == Pins{3, 1, 2, 4}));
  assert(Move(pins, 3, 10) && (pins == Pins{1, 2, 4, 3}));
  assert(!Move(pins, 1, -1) && !Move(pins, 3, 1) && !Move(pins, 9, 1) && !Move(pins, 2, 0));
  assert((pins == Pins{1, 2, 4, 3}));
}

void TestFiltering()
{
  const std::vector<ShipChoice> owned{
      {.id = 1, .name = "Saladin", .level = 20, .tier = 3}, {.id = 2, .name = "Enterprise", .level = 40, .tier = 5},
      {.id = 3, .name = "Saladin", .level = 30, .tier = 4}, {.id = 4, .name = "Borg Cube", .level = 60, .tier = 8},
      {.id = 5, .name = "Saladin", .level = 30, .tier = 5},
  };
  const auto ids = [&](const std::vector<int64_t>& taken, std::string_view query) {
    std::vector<int64_t> result;
    for (const auto& ship : FilterShips(owned, taken, query))
      result.push_back(ship.id);
    return result;
  };
  assert((ids({}, "") == std::vector<int64_t>{4, 2, 5, 3, 1}));
  assert((ids({3, 4}, "") == std::vector<int64_t>{2, 5, 1}));
  assert((ids({}, "SAL") == std::vector<int64_t>{5, 3, 1}));
  assert(ids({}, "voyager").empty());
}

void TestFile()
{
  const auto dir = std::filesystem::temp_directory_path() / "stfc-pinned-ship-tests";
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  const auto file  = dir / "pins.json";
  const auto write = [&](std::string_view text) { std::ofstream(file, std::ios::binary) << text; };

  const auto problem = [&] { return Load(file).problem; };
  assert(Load(file).ids.empty() && problem() == FileProblem::None);
  const std::vector<int64_t> pins{1234567890123456789, 7, 42};
  assert(Save(file, pins) && Load(file).ids == pins && problem() == FileProblem::None);
  assert(!std::filesystem::exists(dir / "pins.json.tmp"));
  assert(Save(file, {}) && Load(file).ids.empty() && problem() == FileProblem::None);

  write(R"({"version": 1, "ship_ids": [5, "6", 5, 0, -1, 7]})");
  assert((Load(file).ids == std::vector<int64_t>{5, 7} && problem() == FileProblem::None));
  for (const auto text : {"", "[", "[]", "{}", R"({"version": "1", "ship_ids": [5]})", R"({"version": 1})"}) {
    write(text);
    assert(Load(file).ids.empty() && problem() == FileProblem::Malformed);
  }
  write(R"({"version": 2, "ship_ids": [5]})");
  assert(Load(file).ids.empty() && problem() == FileProblem::Newer);

  // A damaged file is still there after new pins are saved.
  write(R"({"version": 1, "ship_ids": [5,]})");
  assert(problem() == FileProblem::Malformed && BackUp(file) && !std::filesystem::exists(file) && Save(file, pins));
  assert(Load(file).ids == pins && Load(dir / "pins.json.bak").problem == FileProblem::Malformed);
  assert(!BackUp(dir / "missing.json"));
  // A folder of that name exists but cannot be read as a file.
  assert(Load(dir).ids.empty() && Load(dir).problem == FileProblem::Unreadable);
  assert(!Save(dir / "missing" / "pins.json", pins));
  std::filesystem::remove_all(dir);
}
} // namespace

int main()
{
  TestSorting();
  TestMoving();
  TestFiltering();
  TestFile();
}
