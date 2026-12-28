#pragma once

// The order of the pinned ships in the ship management list, the ships the Pinned ships editor offers, and the file the
// pins are kept in. Free of game types so tests can drive it.

#include "text.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <vector>

namespace pinned_ship_order
{
inline bool Contains(const std::vector<int64_t>& pins, int64_t id)
{ return std::ranges::contains(pins, id); }

// Moves the pin `id` by `delta` places, kept within the list. False when it is not pinned or cannot move.
inline bool Move(std::vector<int64_t>& pins, int64_t id, int delta)
{
  const auto found = std::ranges::find(pins, id);
  if (found == pins.end())
    return false;
  const auto from = found - pins.begin();
  const auto to   = std::clamp<std::ptrdiff_t>(from + delta, 0, std::ssize(pins) - 1);
  if (to == from)
    return false;
  if (to < from)
    std::rotate(pins.begin() + to, pins.begin() + from, pins.begin() + from + 1);
  else
    std::rotate(pins.begin() + from, pins.begin() + from + 1, pins.begin() + to + 1);
  return true;
}

// One place in the ship management list. Without a ship it is a tile such as Build Ship.
struct Slot {
  std::optional<int64_t> ship;
  // Which name pin claimed the ship, or -1.
  int32_t name = -1;
};

// The order to show `slots` in. Tiles without a ship stay first, then come the pinned ships: those pinned by ID in the
// order of `pins`, then those that names claimed in the order of the names. The rest keep the game's active sort order.
inline std::vector<size_t> SortedIndices(const std::vector<Slot>& slots, const std::vector<int64_t>& pins)
{
  std::vector<int64_t> ranks;
  for (const auto& slot : slots) {
    const auto pin = slot.ship ? std::ranges::find(pins, *slot.ship) : pins.end();
    ranks.push_back(!slot.ship          ? -1
                    : pin != pins.end() ? pin - pins.begin()
                    : slot.name >= 0    ? std::ssize(pins) + slot.name
                                        : std::numeric_limits<int64_t>::max());
  }
  std::vector<size_t> indices(slots.size());
  std::iota(indices.begin(), indices.end(), size_t{0});
  std::ranges::stable_sort(indices, {}, [&](size_t index) { return ranks[index]; });
  return indices;
}

// One of the player's ships, as the editor lists it.
struct ShipChoice {
  int64_t     id = 0;
  std::string name;
  int64_t     level = 0;
  int32_t     tier  = 0;
};

// The ships the editor offers for `query`: not in `taken`, by name, then highest level and tier first.
inline std::vector<ShipChoice> FilterShips(std::vector<ShipChoice> ships, const std::vector<int64_t>& taken,
                                           std::string_view query)
{
  std::erase_if(ships,
                [&](const ShipChoice& ship) { return Contains(taken, ship.id) || !SearchMatches(ship.name, query); });
  std::ranges::stable_sort(ships, [](const ShipChoice& left, const ShipChoice& right) {
    return std::tie(left.name, right.level, right.tier) < std::tie(right.name, left.level, left.tier);
  });
  return ships;
}

// --- The file ---

constexpr uint64_t kFileVersion = 1;

// Why a file's pins cannot be used. An unreadable file and one that a newer version wrote must be left as they are.
enum class FileProblem : uint8_t { None, Unreadable, Newer, Malformed };

inline std::string_view ProblemText(FileProblem problem)
{
  switch (problem) {
    case FileProblem::None:
      return "";
    case FileProblem::Unreadable:
      return "the file cannot be read";
    case FileProblem::Newer:
      return "the file was written by a newer version and is left as it is";
    case FileProblem::Malformed:
      return "the file is not in the expected format";
  }
  return "";
}

struct PinFile {
  std::vector<int64_t> ids;
  FileProblem          problem = FileProblem::None;
};

// The ship IDs in `file`, in pin order; empty for a missing file.
inline PinFile Load(const std::filesystem::path& file)
{
  std::error_code error;
  const bool      exists = std::filesystem::exists(file, error);
  if (error)
    return {.problem = FileProblem::Unreadable};
  if (!exists)
    return {};
  const auto        size = std::filesystem::file_size(file, error);
  std::ifstream     in(file, std::ios::binary);
  const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  // The stream does not say that reading failed half way, but the text is then too short.
  if (error || !in.is_open() || text.size() != size)
    return {.problem = FileProblem::Unreadable};
  const auto document = nlohmann::json::parse(text, nullptr, false);
  const auto version  = document.is_object() ? document.find("version") : document.end();
  if (!document.is_object() || version == document.end())
    return {.problem = FileProblem::Malformed};
  if (version->is_number_unsigned() && version->get<uint64_t>() > kFileVersion)
    return {.problem = FileProblem::Newer};
  if (*version != kFileVersion || !document.contains("ship_ids") || !document["ship_ids"].is_array())
    return {.problem = FileProblem::Malformed};
  PinFile pins;
  for (const auto& id : document["ship_ids"])
    if (id.is_number_integer() && id.get<int64_t>() > 0 && !Contains(pins.ids, id.get<int64_t>()))
      pins.ids.push_back(id.get<int64_t>());
  return pins;
}

// Moves a damaged `file` aside, to the same name with .bak added, so that saving does not lose what is in it.
inline bool BackUp(const std::filesystem::path& file)
{
  auto backup = file;
  backup += ".bak";
  std::error_code error;
  std::filesystem::rename(file, backup, error);
  return !error;
}

// Replaces `file` as a whole, so that a failed write leaves the old pins.
inline bool Save(const std::filesystem::path& file, const std::vector<int64_t>& pins)
{
  auto temporary = file;
  temporary += ".tmp";
  std::error_code error;
  {
    std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
    out << nlohmann::json{{"version", kFileVersion}, {"ship_ids", pins}}.dump(2) << '\n';
    out.close();
    if (!out) {
      std::filesystem::remove(temporary, error);
      return false;
    }
  }
  std::filesystem::rename(temporary, file, error);
  if (!error)
    return true;
  std::error_code ignored;
  std::filesystem::remove(temporary, ignored);
  return false;
}
} // namespace pinned_ship_order
