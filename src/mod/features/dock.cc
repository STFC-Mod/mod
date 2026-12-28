// The ship management dock:
// - pinned ships move to the front of the idle ship list after the game sorts it. The player pins ships by ID, with
//   Shift+click on a ship tile or in the Pinned ships editor of Mod Settings, which this file keeps in a file of their
//   own. [ui] pinned_ships pins ships by name, after those;
// - [ui] double_click_to_assign_ship presses Assign on a double click on a ship tile, or on Enter;
// - [ui] dock_syncmanagement selects the fleet bar slot of the ship open in ship management.
// Ship selection shortcuts open the corresponding dock's ship in management.
//
// Only ShipManagementViewContext.Sort is hooked, not ISortedFleetsContext, so the hailing frequencies inventory keeps
// the game's order.

#include "config.h"
#include "features/features.h"
#include "features/pinned_ship_order.h"
#include "features/toast_text.h"
#include "file.h"
#include "mod.h"
#include "text.h"

#include "game/app.h"
#include "game/fleet.h"
#include "game/ui.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/fmt/ranges.h>
#include <spdlog/spdlog.h>
#include <toml++/toml.h>
#include <unity/input.h>
#include <unity/tracker.h>

#include <algorithm>
#include <chrono>
#include <fstream>
#include <functional>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace
{
// The ship management screen when it is the one showing. The dock is hosted under more than one game section, so
// this follows the screen rather than SectionID.
ShipManagementViewController* VisibleShipManagement()
{
  for (auto* controller : unity::Instances<ShipManagementViewController>())
    if (CanvasController::OnScreen(controller))
      return controller;
  return nullptr;
}

std::string ShipNameText(const std::vector<std::string>& words)
{ return fmt::format("{}", fmt::join(words, " ")); }

// --- Pinned ships ---

using pinned_ship_order::Contains;

// Where a pin is changed. Clicks and drags in the dock are always saved. The Pinned ships editor and the default of the
// setting follow [control] save_settings, as all of Mod Settings does: without it they last for this session.
enum class PinChange : uint8_t { Dock, Settings };

// The pins by ship ID and the ships that [ui] pinned_ships claimed in the last sort.
struct PinnedIds {
  struct Claim {
    std::vector<std::string> name;
    int64_t                  ship = 0;
  };

  bool                           loaded = false;
  std::vector<int64_t>           ids;
  // As the file has them: without the changes that last for this session.
  std::vector<int64_t>           saved;
  pinned_ship_order::FileProblem problem = pinned_ship_order::FileProblem::None;
  std::vector<Claim>             claims;
};
PinnedIds pinned_ids;

// Unmatched entries are warned about once, not on every sort.
std::set<std::string> warned_patterns;

const std::vector<int64_t>& PinnedShipIds()
{
  using pinned_ship_order::FileProblem;
  // A file that could not be read, such as one another program has open, is tried again.
  if (!std::exchange(pinned_ids.loaded, true) || pinned_ids.problem == FileProblem::Unreadable) {
    const auto last = pinned_ids.problem;
    auto       file = pinned_ship_order::Load(File::Path(File::PinnedShips()));
    if (pinned_ids.ids == pinned_ids.saved)
      pinned_ids.ids = file.ids;
    pinned_ids.saved = std::move(file.ids);
    if (file.problem != last && file.problem != FileProblem::None)
      spdlog::warn("[PinnedShips] {} is not used: {}", File::PinnedShips(),
                   pinned_ship_order::ProblemText(file.problem));
    pinned_ids.problem = file.problem;
  }
  return pinned_ids.ids;
}

// For each [ui] pinned_ships entry, the ship it claimed in the last sort, or 0. Entries can have changed since.
std::vector<int64_t> NamedShipIds()
{
  auto                 claims = pinned_ids.claims;
  std::vector<int64_t> ships;
  for (const auto& name : Config::Get().ui.pinned_ships) {
    const auto claim = std::ranges::find(claims, name, &PinnedIds::Claim::name);
    ships.push_back(claim != claims.end() ? claim->ship : 0);
    if (claim != claims.end())
      claims.erase(claim);
  }
  return ships;
}

struct PinShip {
  FleetPlayerData* data = nullptr;
  // Empty for a tile without a ship, such as "build ship".
  std::optional<int64_t>   id;
  std::vector<std::string> words;
  int64_t                  level        = 0;
  int8_t                   tech_applied = -1;

  // Read lazily: only ties between ships of one name need it.
  bool TechApplied()
  {
    if (tech_applied < 0) {
      const auto art = ShipTechArt(id.value_or(0));
      tech_applied   = art[0] > 0 || art[1] > 0 ? 1 : 0;
    }
    return tech_applied == 1;
  }

  // Higher level first, then, within one name and level, the ship with tech applied.
  bool BetterThan(PinShip& other)
  {
    if (level != other.level)
      return level > other.level;
    return words == other.words && TechApplied() && !other.TechApplied();
  }
};

std::vector<PinShip> ReadPinShips(il2cpp::List<FleetPlayerData*>* list)
{
  const bool           names = !Config::Get().ui.pinned_ships.empty();
  std::vector<PinShip> ships;
  for (auto* ship : il2cpp::Items(list)) {
    PinShip entry{.data = ship, .id = ship ? ship->InstanceId() : std::nullopt};
    if (names && entry.id) {
      entry.words = ShipNameWords(ship->DisplayName());
      entry.level = ship->Level();
    }
    ships.push_back(std::move(entry));
  }
  return ships;
}

// For each [ui] pinned_ships entry, the index of the ship it pins, or -1: the best one it matches that an earlier
// entry has not taken. That can be a ship that is also pinned by ID, so that a name does not pin a second ship.
std::vector<int32_t> MatchPinnedNames(std::vector<PinShip>& ships)
{
  std::vector<bool>    taken(ships.size());
  std::vector<int32_t> matched;
  for (const auto& pattern : Config::Get().ui.pinned_ships) {
    int32_t best = -1;
    for (size_t i = 0; i < ships.size(); ++i)
      if (ships[i].id && !taken[i] && ShipNameMatches(ships[i].words, pattern)
          && (best < 0 || ships[i].BetterThan(ships[best])))
        best = static_cast<int32_t>(i);
    if (best >= 0)
      taken[best] = true;
    else if (const auto name = ShipNameText(pattern); warned_patterns.insert(name).second)
      spdlog::warn("[PinnedShips] '{}' matches no idle ship; entries match the end of the game's ship name", name);
    matched.push_back(best);
  }
  return matched;
}

void PinShips(il2cpp::List<FleetPlayerData*>* list)
{
  const auto& ids   = PinnedShipIds();
  const auto& names = Config::Get().ui.pinned_ships;
  if ((ids.empty() && names.empty()) || !list)
    return;

  auto                                 ships = ReadPinShips(list);
  std::vector<pinned_ship_order::Slot> slots;
  for (const auto& ship : ships)
    slots.push_back({.ship = ship.id});
  const auto matched = MatchPinnedNames(ships);
  pinned_ids.claims.clear();
  for (size_t name = 0; name < matched.size(); ++name)
    if (const auto index = matched[name]; index >= 0) {
      slots[index].name = static_cast<int32_t>(name);
      pinned_ids.claims.push_back({names[name], *ships[index].id});
    }

  // Only changed slots cross the managed boundary; the list keeps its count and needs no partition buffer or second
  // read of its items.
  const auto order = pinned_ship_order::SortedIndices(slots, ids);
  for (size_t index = 0; index < order.size(); ++index)
    if (ships[order[index]].data != ships[index].data)
      list->Set(static_cast<int32_t>(index), ships[order[index]].data);
}

void ShipManagementViewContext_Sort_Hook(auto original, ShipManagementViewContext* _this)
{
  original(_this);
  PinShips(_this->SortedIdleShips());
}

// --- Saving pins ---

// The settings file with only the pinned_ships line of [ui] replaced, or added, so the rest keeps its comments and
// layout. A layout this line edit cannot handle, such as an inline [ui] table or a multi-line value, is caught by
// SavePinnedShips checking the result.
std::string WithPinnedShipsLine(const std::string& settings, const std::string& line)
{
  std::vector<std::string> lines;
  std::istringstream       in(settings);
  for (std::string text; std::getline(in, text);)
    lines.push_back(text);
  const auto trimmed = [](std::string_view text) {
    text.remove_prefix(std::min(text.find_first_not_of(" \t"), text.size()));
    return text;
  };
  constexpr std::string_view kKey = "pinned_ships";
  // Where [ui] ends, and its pinned_ships line, if any.
  size_t ui_end = lines.size(), pinned = lines.size();
  bool   has_ui = false, in_ui = false;
  for (size_t i = 0; i < lines.size(); ++i) {
    const auto text = trimmed(lines[i]);
    if (text.starts_with('[')) {
      if (in_ui) {
        ui_end = i;
        break;
      }
      in_ui = has_ui = text.starts_with("[ui]");
    } else if (in_ui && text.starts_with(kKey) && trimmed(text.substr(kKey.size())).starts_with('=')) {
      pinned = i;
    }
  }
  if (pinned < lines.size())
    lines[pinned] = line;
  else if (has_ui)
    lines.insert(lines.begin() + ui_end, line);
  else
    lines.insert(lines.end(), {"", "[ui]", line});
  std::string result;
  for (const auto& text : lines)
    result += text + '\n';
  return result;
}

// The value of [ui] pinned_ships for `names`.
std::string PinnedShipsText(const std::vector<std::vector<std::string>>& names)
{
  std::string joined;
  for (const auto& words : names)
    joined += (joined.empty() ? "" : ", ") + ShipNameText(words);
  return joined;
}

// Saves the pins to [ui] pinned_ships so they survive a restart. The line edit is used when the result parses back
// to the same value; otherwise the whole file is rewritten from its parsed table, which keeps every setting but
// loses comments. A file that does not parse at all is left alone. The pins in use change only once they are saved.
// TODO(tashcan): route this through a settings writer once there is a second setting the mod saves.
bool SavePinnedShips(std::vector<std::vector<std::string>> names)
{
  const auto joined  = PinnedShipsText(names);
  const auto text_of = [](const auto& value) {
    std::ostringstream text;
    text << value;
    return text.str();
  };
  const auto saves = [&](const std::string& text) {
    try {
      return toml::parse(text)["ui"]["pinned_ships"].value<std::string>() == joined;
    } catch (const toml::parse_error&) {
      return false;
    }
  };

  const auto path     = File::Path(File::Config(), true);
  const auto settings = [&] {
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
  }();
  auto updated = WithPinnedShipsLine(settings, "pinned_ships = " + text_of(toml::value<std::string>(joined)));
  if (!saves(updated)) {
    try {
      auto table = toml::parse(settings);
      if (!table["ui"].is_table())
        table.insert_or_assign("ui", toml::table{});
      table["ui"].as_table()->insert_or_assign("pinned_ships", joined);
      updated = text_of(table);
    } catch (const toml::parse_error& error) {
      spdlog::warn("[PinnedShips] not saving pinned ships: {} does not parse: {}", File::Config(), error.description());
      return false;
    }
  }

  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << updated;
  out.close();
  if (!out) {
    spdlog::warn("[PinnedShips] could not save pinned ships to {}", File::Config());
    return false;
  }
  Config::Get().ui.pinned_ships = std::move(names);
  return true;
}

// Changes the names of [ui] pinned_ships. One made in Mod Settings is saved as the other settings there are, and one
// made in the dock always is, unless names that last for this session are in use. False when it could not be saved.
bool SetPinnedNames(PinChange from, std::vector<std::vector<std::string>> names)
{
  if (from == PinChange::Dock && !Config::KeptForSession("ui", "pinned_ships"))
    return SavePinnedShips(std::move(names));
  return Config::SetValue("ui", "pinned_ships", toml::value<std::string>(PinnedShipsText(names)),
                          [&names](Config& config) { config.ui.pinned_ships = names; });
}

// Sorts every ship management screen the game keeps again, and redraws the lists that show one.
void RefreshPinnedShips()
{
  for (auto* controller : unity::Instances<ShipManagementViewController>()) {
    auto* context = controller->Context();
    if (!context)
      continue;
    context->Sort();
    for (auto* widget : unity::Instances<AssignShipsWidget>())
      if (widget->isActiveAndEnabled() && widget->Context() == context)
        widget->HandleSortingChanged(0);
  }
}

bool SavePinnedIds(const std::vector<int64_t>& ids)
{
  using pinned_ship_order::FileProblem;
  const auto file = File::Path(File::PinnedShips(), true);
  // The pins in a file that cannot be read, or that a newer version of the mod wrote, are not known, so it is left as
  // it is. A damaged one is kept as a backup.
  const bool known  = pinned_ids.problem != FileProblem::Unreadable && pinned_ids.problem != FileProblem::Newer;
  const bool backup = known && pinned_ids.problem == FileProblem::Malformed;
  if (!known || (backup && !pinned_ship_order::BackUp(file)) || !pinned_ship_order::Save(file, ids)) {
    spdlog::warn("[PinnedShips] could not save the pins to {}", File::PinnedShips());
    return false;
  }
  if (backup)
    spdlog::info("[PinnedShips] kept the damaged {} as a .bak file", File::PinnedShips());
  pinned_ids.problem = FileProblem::None;
  pinned_ids.saved   = ids;
  return true;
}

// Makes `edit` to the pins by ID. One from the dock is made to the saved pins too, so that saving it does not save what
// was changed for this session. False, with nothing changed, when it could not be saved.
bool ChangePinnedIds(PinChange from, const std::function<void(std::vector<int64_t>&)>& edit)
{
  auto ids = PinnedShipIds();
  edit(ids);
  if (from == PinChange::Dock) {
    auto saved = pinned_ids.saved;
    edit(saved);
    if (!SavePinnedIds(saved))
      return false;
  } else if (Config::Get().control.save_settings && !SavePinnedIds(ids)) {
    return false;
  }
  pinned_ids.ids = std::move(ids);
  RefreshPinnedShips();
  return true;
}

void AddPin(std::vector<int64_t>& ids, int64_t id)
{
  if (!Contains(ids, id))
    ids.push_back(id);
}

// Unpins ship `id`, whose name has these words. Entries of [ui] pinned_ships that claimed it or match its name go too,
// since they would pin it, or another ship of its name, again on the next sort. A different ship that such an entry
// had claimed in the dock stays pinned, by its ID.
bool UnpinShip(PinChange from, int64_t id, const std::vector<std::string>& words)
{
  const auto                            names  = Config::Get().ui.pinned_ships;
  const auto                            claims = NamedShipIds();
  std::vector<std::vector<std::string>> kept;
  std::vector<int64_t>                  still_pinned;
  for (size_t name = 0; name < names.size(); ++name) {
    if (claims[name] != id && !ShipNameMatches(words, names[name]))
      kept.push_back(names[name]);
    else if (claims[name] > 0 && claims[name] != id)
      still_pinned.push_back(claims[name]);
  }
  if (!ChangePinnedIds(from, [&](std::vector<int64_t>& ids) {
        std::erase(ids, id);
        for (const auto ship : still_pinned)
          AddPin(ids, ship);
      }))
    return false;
  if (kept.size() == names.size())
    return true;
  if (!SetPinnedNames(from, std::move(kept)))
    return false;
  RefreshPinnedShips();
  return true;
}

// --- Shift+click pinning ---

// The tile click hook is shared with double-click assignment, so it runs even when this feature did not install.
bool pin_click_installed = false;

void TogglePinOnShiftClick(FleetPlayerData* ship)
{
  const bool shift = unity::Key::Pressed(unity::KeyCode::LeftShift) || unity::Key::Pressed(unity::KeyCode::RightShift);
  auto*      controller = pin_click_installed && shift ? VisibleShipManagement() : nullptr;
  auto*      context    = controller ? controller->Context() : nullptr;
  // Placeholder tiles, such as "build ship", have no ship.
  const auto id = context ? ship->InstanceId() : std::nullopt;
  if (!id)
    return;

  const bool pinned = Contains(PinnedShipIds(), *id) || Contains(NamedShipIds(), *id);
  if (pinned ? UnpinShip(PinChange::Dock, *id, ShipNameWords(ship->DisplayName()))
             : ChangePinnedIds(PinChange::Dock, [&](std::vector<int64_t>& ids) { AddPin(ids, *id); }))
    spdlog::info("[PinnedShipClick] {} ship {}", pinned ? "unpinned" : "pinned", *id);
}

// --- Double click and Enter to assign ---

constexpr auto kDoubleClickWindow = std::chrono::milliseconds(400);

// See pin_click_installed.
bool double_click_installed = false;
// Compared only, never dereferenced.
FleetPlayerData*                      last_clicked_ship = nullptr;
std::chrono::steady_clock::time_point last_click_time{};
int64_t                               dock_last_fleet_id = 0;

void ResetDock()
{
  last_clicked_ship  = nullptr;
  last_click_time    = {};
  dock_last_fleet_id = 0;
}

void PressAssignButton()
{
  for (auto* widget : unity::Instances<AssignShipsWidget>()) {
    if (!CanvasController::OnScreen(widget))
      continue;
    auto* wrapper = widget->assignButton();
    auto* inner   = wrapper ? wrapper->Widget() : nullptr;
    // Only the first shown dock is pressed, even when its button cannot be read.
    if (auto* button = inner ? inner->UnityButton() : nullptr)
      button->Press();
    return;
  }
}

void AssignOnDoubleClick(FleetPlayerData* ship)
{
  if (!double_click_installed || !Config::Get().ui.double_click_to_assign_ship)
    return;
  const auto now          = std::chrono::steady_clock::now();
  const bool double_click = ship == last_clicked_ship && now - last_click_time <= kDoubleClickWindow;
  last_clicked_ship       = ship;
  last_click_time         = now;
  if (!double_click)
    return;
  // Consumed, so a third click does not count as another double click.
  last_clicked_ship = nullptr;
  PressAssignButton();
}

void AssignOnEnterFrame()
{
  // Down, not Pressed: a held Enter must press Assign once, not every frame.
  if (Config::Get().ui.double_click_to_assign_ship
      && (unity::Key::Down(unity::KeyCode::Return) || unity::Key::Down(unity::KeyCode::KeypadEnter))
      && !unity::Key::IsInputFocused())
    PressAssignButton();
}

// --- Ship tile click ---

// Shift+click and double click share the tile's click handler: one detour, two features.
void ShipTileWidget_HandleOnClick_Hook(auto original, ShipTileWidget* _this)
{
  original(_this);
  if (ModReloading())
    return;
  // The click arrives through the UI event system, which can run before the frame tick has polled this frame.
  unity::Key::Poll();
  if (auto* ship = _this->Context()) {
    TogglePinOnShiftClick(ship);
    AssignOnDoubleClick(ship);
  }
}

// --- Dock selection ---

// The fleet open in ship management, when it holds a ship and has a dock slot.
FleetPlayerData* ManagedDockFleet()
{
  auto* sections = Hub::Sections();
  if (!Config::Get().ui.dock_syncmanagement || !sections
      || sections->CurrentSection() != SectionID::ShipManagement_Details)
    return nullptr;
  auto* controller = VisibleShipManagement();
  auto* context    = controller ? controller->Context() : nullptr;
  auto* fleet      = context ? context->CurrentFleet() : nullptr;
  auto* manager    = FleetsManager::Existing();
  if (!fleet || !fleet->HasShip() || !manager || !manager->HasFleetService())
    return nullptr;
  // Unassigned and synthetic fleets have no dock slot; the management list order is not the dock order.
  const auto index      = fleet->Index();
  auto*      dock_fleet = index >= 0 ? manager->GetFleetPlayerData(index) : nullptr;
  return dock_fleet && dock_fleet->Id() == fleet->Id() ? fleet : nullptr;
}

void DockSelectionFrame()
{
  // Ten times a second; selecting a slot is not urgent.
  static Throttle throttle(std::chrono::milliseconds(100));
  if (!throttle.Due())
    return;
  auto* fleet = ManagedDockFleet();
  if (!fleet) {
    dock_last_fleet_id = 0;
    return;
  }
  const auto id  = fleet->Id();
  auto*      bar = unity::Newest<FleetBarViewController>();
  if (id == dock_last_fleet_id || !bar)
    return;
  if (const auto index = fleet->Index(); !bar->IsIndexSelected(index)) {
    // The bar's own selection flow updates both the highlight and the fleet panel.
    bar->RequestSelect(index);
    // Blocked by the game: try again next time.
    if (!bar->IsIndexSelected(index))
      return;
    spdlog::debug("[DockSelection] selected dock slot {} for fleet {}", index + 1, id);
  }
  dock_last_fleet_id = id;
}

// --- Installation ---

bool InstallPinnedShips()
{
  il2cpp::HookSet hooks("PinnedShips");
  IL2CPP_STAGE(hooks, ShipManagementViewContext::Class::Method("Sort", 0), ShipManagementViewContext_Sort_Hook);
  return hooks.Commit();
}

// Shared by Shift+click pinning and double-click assignment, whichever of them install, so it is its own set,
// installed on the first call.
bool InstallShipTileClick()
{
  static const bool tile_click_installed = [] {
    il2cpp::HookSet hooks("ShipTileClick");
    IL2CPP_STAGE(hooks, ShipTileWidget::Class::Method("HandleOnClick", 0), ShipTileWidget_HandleOnClick_Hook);
    return hooks.Commit();
  }();
  return tile_click_installed;
}

bool InstallPinnedShipClick()
{
  pin_click_installed = InstallShipTileClick();
  return pin_click_installed;
}

bool InstallDoubleClickAssign()
{
  double_click_installed = InstallShipTileClick();
  return double_click_installed;
}
} // namespace

// --- For the Pinned ships editor ---

std::vector<pinned_ship_order::ShipChoice> OwnedShipsForPinning()
{
  std::vector<pinned_ship_order::ShipChoice> owned;
  auto*                                      manager = FleetsManager::Instance();
  for (auto* ship : il2cpp::Items(manager ? manager->GetAllPlayerShips() : nullptr)) {
    auto*      hull = ship ? ship->Hull() : nullptr;
    const auto id   = hull ? ship->Id() : 0;
    if (id <= 0)
      continue;
    // A hull without a translation shows its internal key, as battle toasts do.
    auto name = HullDisplayName(hull);
    if (auto* key = name.empty() ? hull->name() : nullptr)
      name = toast_text::HullKeyName(il2cpp::ToUtf8(key));
    if (!name.empty())
      owned.push_back({.id = id, .name = std::move(name), .level = ship->Level(), .tier = ship->Tier()});
  }
  return owned;
}

std::vector<PinnedShipEntry> PinnedShipEntries(const std::vector<pinned_ship_order::ShipChoice>& owned)
{
  std::vector<PinnedShipEntry> entries;
  for (const auto id : PinnedShipIds()) {
    const auto ship = std::ranges::find(owned, id, &pinned_ship_order::ShipChoice::id);
    entries.push_back(ship != owned.end() ? *ship : PinnedShipEntry{.id = id});
  }
  for (const auto& words : Config::Get().ui.pinned_ships)
    entries.push_back({.name = ShipNameText(words)});
  return entries;
}

std::vector<int64_t> ShipsTakenByPins()
{
  auto taken = PinnedShipIds();
  taken.append_range(NamedShipIds());
  return taken;
}

bool PinShipById(int64_t id)
{
  return id > 0 && !Contains(PinnedShipIds(), id)
         && ChangePinnedIds(PinChange::Settings, [id](std::vector<int64_t>& ids) { ids.push_back(id); });
}

bool UnpinShipEntry(const PinnedShipEntry& entry)
{
  if (entry.id > 0)
    return UnpinShip(PinChange::Settings, entry.id, ShipNameWords(entry.name));
  auto names = Config::Get().ui.pinned_ships;
  if (const auto name = std::ranges::find(names, entry.name, ShipNameText); name != names.end()) {
    names.erase(name);
    if (!SetPinnedNames(PinChange::Settings, std::move(names)))
      return false;
    RefreshPinnedShips();
  }
  return true;
}

bool MovePinnedShip(int64_t id, int delta)
{
  auto ids = PinnedShipIds();
  return !pinned_ship_order::Move(ids, id, delta)
         || ChangePinnedIds(PinChange::Settings, [&ids](std::vector<int64_t>& pins) { pins = ids; });
}

bool HasPinnedShips()
{ return !PinnedShipIds().empty() || !Config::Get().ui.pinned_ships.empty(); }

bool ClearPinnedShips()
{
  if (!Config::Get().ui.pinned_ships.empty() && !SetPinnedNames(PinChange::Settings, {}))
    return false;
  if (!PinnedShipIds().empty())
    return ChangePinnedIds(PinChange::Settings, [](std::vector<int64_t>& ids) { ids.clear(); });
  RefreshPinnedShips();
  return true;
}

bool SelectManagedDock(int32_t index)
{
  // Manage is hosted under several sections. Follow the visible controller, as the dock's other actions do.
  auto* controller = VisibleShipManagement();
  auto* context    = controller ? controller->Context() : nullptr;
  if (!context)
    return false;

  auto* bar         = unity::Newest<FleetBarViewController>();
  auto* bar_context = bar ? bar->CanvasContext() : nullptr;
  auto* fleets      = bar_context ? bar_context->FleetData() : nullptr;
  // Use the bar's positions, as normal ship shortcuts do: locked docks can leave gaps in FleetPlayerData::Index.
  auto* target = fleets && index >= 0 && std::cmp_less(index, fleets->size()) ? (*fleets)[index] : nullptr;
  auto* list   = context ? context->FleetList() : nullptr;
  // Empty or unavailable docks consume the key too, rather than selecting or locating behind management.
  if (!target || !target->HasShip() || !list)
    return true;

  // Management includes undocked ships and has its own order. Match the fleet rather than using the dock index.
  const auto id    = target->Id();
  const auto count = list->Count();
  for (int32_t position = 0; position < count; ++position) {
    auto* fleet = (*list)[position];
    if (!fleet || fleet->Id() != id)
      continue;
    const auto current = context->CurrentIndex();
    if (position != current) {
      context->SetLastMovementWasToIncrement(position > current);
      context->SetCurrentIndex(position);
    }
    return true;
  }
  return true;
}

const Feature kPinnedShips{"PinnedShips", &Config::Patches::pinnedshiphooks, InstallPinnedShips};
const Feature kPinnedShipClick{"PinnedShipClick", &Config::Patches::pinnedshipclicktoggle, InstallPinnedShipClick};
const Feature kDoubleClickAssign{"DoubleClickAssign", &Config::Patches::doubleclickassignshiphooks,
                                 InstallDoubleClickAssign, nullptr, ResetDock};
// Frame work only. Enter needs no hook, so it follows the setting alone.
const Feature kAssignOnEnter{"AssignOnEnter", nullptr, nullptr, AssignOnEnterFrame};
// Frame work only, installed with the hotkeys it was introduced with.
const Feature kDockSelection{"DockSelection", &Config::Patches::hotkeyhooks, nullptr, DockSelectionFrame, ResetDock};
