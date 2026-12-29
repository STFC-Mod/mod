// [ui] officer_sort: brings back the "Below Deck Ability" sort option that client m93.1 removed from the officer
// roster and the officer assignment screen, by appending it to the sort menus after the game builds them.
// [ui] lower_decks: the scan screen, and the battle report summary built on it, show only each ship's captain
// and bridge officers, though they list the below decks officers' abilities; this adds a row of smaller tiles under
// them for every below decks seat the hull has, empty ones included, and a padlock with the unlock level on a seat
// the ship's level has yet to unlock; only a player's ship gets one. The ship screen gets the same row under its bridge
// officers, which move up and centre over the screen's buttons, with the tech slots set apart to their right; a click
// on the row opens the officer assignment screen, as a click on the bridge does. A battle report
// also leaves off each side's forbidden and chaos tech slots; this adds them back, with the tech found from the
// side's standing buffs and the battle log.
// [ui] officer_reset_buttons: Assign Officers gets a reset button under the info button that empties every seat,
// captain, bridge and below decks, as removing each officer by hand would, for the game's CONFIRM to save; and one
// beside the name filter, with CONFIRM moved right to make room, that clears the whole filter: the name and the
// funnel panel's options. With the setting off CONFIRM stays where the game puts it.
// [ui] officer_grey_unavailable: Assign Officers fades the officers in its list that sit on a ship out of the station
// or on an away team, the ones the game's availability filter calls deployed or on assignment. They can still be
// picked, with the game's own warning.

#include "config.h"
#include "embedded_reset_image.h"
#include "features/features.h"
#include "settings/native_boolean_callback.h"

#include "game/officers.h"
#include "game/scan.h"
#include "game/settings.h"

#include <il2cpp/hook.h>
#include <il2cpp/il2cpp.h>
#include <spdlog/spdlog.h>
#include <unity/core.h>
#include <unity/ui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace
{
constexpr char kRosterKey[]     = "below_deck_ability";
constexpr char kAssignmentKey[] = "_below_deck_ability";

// --- Comparers ---

// The native code of SortingPredicates' static comparers. The game's own delegates call them through the managed
// signature; the ones the mod adds jump straight to CompareOfficers below, which chains them.
using OfficerComparer = int (*)(void* a, void* b, void* method);

il2cpp::Method  below_deck_ascending_method, below_deck_descending_method;
OfficerComparer below_deck_ascending = nullptr, below_deck_descending = nullptr;
// Tiebreakers; either may be missing, which the binding layer has already reported.
OfficerComparer unlocked_first = nullptr, by_index = nullptr;
// Func<object, object, int>, taken from the game's own options: there is no binding for the inflated generic class.
Il2CppClass* officer_func_class = nullptr;

OfficerComparer NativeComparer(il2cpp::Method method)
{ return reinterpret_cast<OfficerComparer>(method.Pointer()); }

// SortComparer.Compare always calls the _ascending delegate and negates it for Descending; _descending is never
// called. So each delegate is a complete comparator: unlocked officers first, then below-deck ability in the given
// direction, then roster index (reversed for the roster, whose default direction is Ascending).
template <OfficerComparer* BelowDeck, int kIndexSign> int CompareOfficers(void* a, void* b, void* /*method*/)
{
  if (unlocked_first)
    if (const int order = unlocked_first(a, b, nullptr))
      return order;
  if (*BelowDeck)
    if (const int order = (*BelowDeck)(a, b, nullptr))
      return order;
  return by_index ? kIndexSign * by_index(a, b, nullptr) : 0;
}

bool ResolveComparers()
{
  below_deck_ascending_method  = SortingPredicates::Method("OfficerSortByBelowDeckAbilityAscending", 2);
  below_deck_descending_method = SortingPredicates::Method("OfficerSortByBelowDeckAbilityDescending", 2);
  if (!below_deck_ascending_method || !below_deck_descending_method)
    return false;
  below_deck_ascending  = NativeComparer(below_deck_ascending_method);
  below_deck_descending = NativeComparer(below_deck_descending_method);
  unlocked_first        = NativeComparer(SortingPredicates::Method("OfficerSortByUnlockedStateAscending", 2));
  by_index              = NativeComparer(SortingPredicates::Method("OfficerSortByIndexAscending", 2));
  // The sort function and option are allocated without a constructor, so both classes must exist.
  return SortFunction::Class::Raw() && ProcessingOption::Class::Raw();
}

// The roster's default direction is Ascending, so its _ascending comparer puts below-deck officers first. The
// assignment screen defaults to Descending, so its _ascending comparer puts them last and SortComparer's negation
// brings them first.
SortFunction* NewSortFunction(const char* key, bool roster)
{
  const auto native    = [](auto compare) { return reinterpret_cast<Il2CppMethodPointer>(compare); };
  auto*      ascending = il2cpp::NewDelegate(
      officer_func_class, below_deck_ascending_method,
      native(roster ? &CompareOfficers<&below_deck_descending, -1> : &CompareOfficers<&below_deck_ascending, 1>));
  auto* descending = il2cpp::NewDelegate(
      officer_func_class, below_deck_descending_method,
      native(roster ? &CompareOfficers<&below_deck_ascending, -1> : &CompareOfficers<&below_deck_descending, 1>));
  if (!ascending || !descending)
    return nullptr;

  // SortFunction's parameterless constructor has no generated code; every field Compare reads is set here.
  auto* sort = il2cpp::Allocate<SortFunction>();
  sort->SetDisplayKey(il2cpp::NewString(key));
  sort->SetAscending(ascending);
  sort->SetDescending(descending);
  return sort;
}

// --- Sort menus ---

bool HasBelowDeckOption(il2cpp::List<ProcessingOption*>* options)
{
  return std::ranges::any_of(*options, [](ProcessingOption* option) {
    const auto key = option ? il2cpp::ToUtf8(option->displayKey()) : std::string();
    return key == kRosterKey || key == kAssignmentKey;
  });
}

// Appends the option to `options`. The roster builds its SortComparer from `sorters` rather than from the options,
// so the sort function goes there too when given.
void AddBelowDeckOption(il2cpp::List<ProcessingOption*>* options, const char* key, bool roster,
                        il2cpp::List<SortFunction*>* sorters = nullptr)
{
  if (!options) {
    spdlog::warn("[OfficerSort] the screen has no sort options; not adding Below Deck Ability");
    return;
  }
  if (!officer_func_class) {
    auto* first        = il2cpp::At(options, 0);
    auto* sort         = first ? first->sortingOption() : nullptr;
    auto* ascending    = sort ? sort->ascending() : nullptr;
    officer_func_class = ascending ? ascending->klass : nullptr;
    if (!officer_func_class) {
      spdlog::warn("[OfficerSort] no existing option shows the Func<object, object, int> class; not adding Below "
                   "Deck Ability");
      return;
    }
  }
  if (HasBelowDeckOption(options))
    return;

  auto* sort = NewSortFunction(key, roster);
  if (!sort) {
    spdlog::warn("[OfficerSort] could not create the Below Deck Ability sort function");
    return;
  }
  if (sorters)
    sorters->Add(sort);

  auto* option = il2cpp::Allocate<ProcessingOption>();
  option->SetDisplayKey(il2cpp::NewString(key));
  option->SetSortingOption(sort);
  options->Add(option);
}

void OfficerSortGenerators_InitializeOfficerSorters_Hook(auto original, OfficerSortGenerators* _this)
{
  original(_this);
  if (Config::Get().ui.officer_sort)
    AddBelowDeckOption(_this->rosterOptions(), kRosterKey, true, _this->rosterSorters());
}

void OfficerSortGenerators_InitializeAssignmentSorters_Hook(auto original, OfficerSortGenerators* _this)
{
  original(_this);
  if (Config::Get().ui.officer_sort)
    AddBelowDeckOption(_this->assignmentOptions(), kAssignmentKey, false);
}

bool InstallOfficerSort()
{
  if (!ResolveComparers())
    return false;
  il2cpp::HookSet hooks("OfficerSort");
  IL2CPP_STAGE(hooks, OfficerSortGenerators::Class::Method("InitializeOfficerSorters", 0),
               OfficerSortGenerators_InitializeOfficerSorters_Hook);
  IL2CPP_STAGE(hooks, OfficerSortGenerators::Class::Method("InitializeAssignmentSorters", 0),
               OfficerSortGenerators_InitializeAssignmentSorters_Hook);
  return hooks.Commit();
}

// --- Below decks on the scan screen and battle reports ---

// TargetData.Officers is the crew by seat; below decks starts at this seat (FIRST_BELOW_DECK_OFFICER_INDEX).
constexpr int32_t kFirstBelowDeckSeat = 3;
constexpr int32_t kBelowDeckSeats     = 7;
// A below decks tile's size against a bridge tile's, and the space between tiles.
constexpr float kBelowDeckTileScale = 0.45f;
constexpr float kBelowDeckTileGap   = 4.0f;
// After a side is bound, frames until its layout has settled and the row is added, then until the new tiles have
// started and can be bound.
constexpr int32_t kBelowDeckSettleFrames = 5;
constexpr int32_t kBelowDeckStartFrames  = 2;

unity::RectTransform* BelowDeckRectOf(il2cpp::Object* component)
{
  auto* as_component = component->As<unity::Component>();
  auto* transform    = as_component ? as_component->transform() : nullptr;
  return transform ? transform->As<unity::RectTransform>() : nullptr;
}

// The side's own widgets in EntitySlot::kShipTechSlots order. A report leaves them off.
std::array<ForbiddenTechSlotWidget*, 2> BelowDeckSlotWidgets(TargetInfoWidget* side)
{
  return {side->techSlotWidget(), side->chaosTechSlotWidget()};
}

// The row that holds a side's bridge officer tiles.
unity::RectTransform* BelowDeckOfficersRow(TargetInfoWidget* side)
{
  auto* tile      = il2cpp::At(side->bridgeOfficersWidgets(), 0);
  auto* tile_rect = unity::Alive(tile) ? BelowDeckRectOf(tile) : nullptr;
  auto* parent    = tile_rect ? tile_rect->parent() : nullptr;
  return parent ? parent->As<unity::RectTransform>() : nullptr;
}

// The ship's level, from whichever fleet the side carries, else the level the screen shows by the ship's name.
int64_t BelowDeckShipLevel(TargetData* target)
{
  if (auto* fleet = target->PlayerFleetData())
    return fleet->Level();
  if (auto* fleet = target->FleetDeployedData())
    return fleet->Level();
  return target->TargetLevel();
}

// A copy of one of the game's tiles, whose widgets never subscribe to what they are bound to. A subscribed widget that
// is destroyed before it was ever active stays subscribed, and then throws in the game's server update every frame,
// which stops ships, stations and the rest from updating. The mod makes its rows again when what they show changes.
template <typename T> T* CopyBelowDeckTile(T* original, unity::Transform* parent)
{
  auto* copy = unity::Instantiate(original, parent);
  auto* rect = unity::Alive(copy) ? BelowDeckRectOf(copy) : nullptr;
  if (!rect)
    return nullptr;
  for (auto* widget : il2cpp::Items(rect->gameObject()->GetComponentsInChildren<AnyWidget>(true)))
    widget->SetIsReactive(false);
  return copy;
}

// One below decks seat of a ship: its officer, if any, and the ship level that unlocks it. The officer's level and
// rank are kept so that a seat differs after an upgrade.
struct BelowDeckSeat {
  Officer* officer      = nullptr;
  bool     locked       = false;
  int32_t  unlock_level = 0;
  int32_t  level        = 0;
  int32_t  rank         = 0;

  bool operator==(const BelowDeckSeat&) const = default;
};

// Every below decks seat the hull has, by seat, empty and locked ones included, from the whole crew by seat. An
// officer left in a seat the hull lacks or has yet to unlock, from a ship swap, is not shown: the game does not crew
// it. Without the hull, the seats with officers; without the level, none is locked.
std::vector<BelowDeckSeat> BelowDeckSeats(il2cpp::List<Officer*>* crew, HullSpec* hull, int64_t level)
{
  std::vector<int32_t> unlock(kBelowDeckSeats, -1);
  bool                 known = false;
  // A hull lists its below decks seats only, counted from 1.
  for (auto* slot : il2cpp::Items(hull ? hull->CrewSlots() : nullptr)) {
    const int32_t index = slot ? slot->Index() - 1 : -1;
    if (index >= 0 && index < kBelowDeckSeats) {
      unlock[index] = slot->UnlockLevel();
      known         = true;
    }
  }
  std::vector<BelowDeckSeat> seats;
  for (int32_t i = 0; i < kBelowDeckSeats; ++i) {
    const int32_t seat    = kFirstBelowDeckSeat + i;
    auto*         officer = crew && seat < crew->Count() ? (*crew)[seat] : nullptr;
    if (known ? unlock[i] < 0 : !officer)
      continue;
    const bool locked = unlock[i] >= 0 && level > 0 && unlock[i] > level;
    if (locked)
      officer = nullptr;
    seats.push_back(
        {officer, locked, unlock[i], officer ? officer->Level() : 0, officer ? officer->CurrentRank() : 0});
  }
  return seats;
}

// Battles between players, where the side that is not the player's is another player's ship. A battle that is not
// listed, a new kind included, is taken to be with a hostile: hostile hulls can list below decks seats too.
constexpr BattleType kBelowDeckPlayerBattles[] = {
    BattleType::Fleet,      BattleType::Base,           BattleType::DockingPoint,
    BattleType::ArmadaBase, BattleType::PvpCuttingBeam, BattleType::PvpChainShot,
};

// Whether a scan or report side is a player's ship: the player's own, a deployed player fleet, or the other side of
// a battle between players. Every other side gets no row.
bool BelowDeckPlayerShip(TargetData* target, BattleType battle)
{
  if (target->isPlayer())
    return true;
  // A scanned fleet says what it is; a report's side may carry none, or one with no type.
  auto*      fleet = target->FleetDeployedData();
  const auto type  = fleet ? fleet->FleetType() : DeployedFleetType::Nonexistent;
  if (type != DeployedFleetType::Nonexistent)
    return type == DeployedFleetType::Player;
  return std::ranges::contains(kBelowDeckPlayerBattles, battle);
}

// The below decks seats of a scan or report side; none unless it is a player's ship.
std::vector<BelowDeckSeat> BelowDeckOfficers(TargetInfoWidget* side)
{
  auto* context = side->Context();
  auto* target  = context ? context->targetData() : nullptr;
  if (!target)
    return {};
  auto*      report = target->battleResult();
  const auto battle = report ? report->Type() : context->battleType();
  if (!BelowDeckPlayerShip(target, battle))
    return {};
  return BelowDeckSeats(target->Officers(), target->Hull(), BelowDeckShipLevel(target));
}

// The row of tiles added under one side's bridge officers. It is the mod's own object beside the game's officer
// row, so the row's layout never moves it. On a battle report, copies of the side's tech slots go beside the game's
// own, which the report leaves off. The side is held weakly; the row, the tech slot copies and their
// contexts strongly, until the mod destroys them.
struct BelowDeckRow {
  il2cpp::GcHandle              side;
  il2cpp::GcHandle              holder;
  std::vector<il2cpp::GcHandle> tiles;
  std::vector<il2cpp::GcHandle> tech_slots;
  std::vector<il2cpp::GcHandle> tech_contexts;
  std::vector<bool>             tech_known;
  std::vector<size_t>           tech_index;
  int32_t                       settle_frames = 0;
  int32_t                       place_frames  = 0;
  int32_t                       start_frames  = 0;

  TargetInfoWidget* Side() const
  { return side.Get<TargetInfoWidget>(); }
  unity::GameObject* Holder() const
  {
    auto* object = holder.Get<unity::GameObject>();
    return unity::Alive(object) ? object : nullptr;
  }
  // The below decks officers only; the tech slots stay.
  void ClearOfficers()
  {
    unity::Destroy(Holder());
    holder.Reset();
    tiles.clear();
  }
  void Clear()
  {
    ClearOfficers();
    for (const auto& slot : tech_slots)
      if (auto* copy = slot.Get<il2cpp::Object>(); unity::Alive(copy))
        if (auto* rect = BelowDeckRectOf(copy))
          unity::Destroy(rect->gameObject());
    tech_slots.clear();
    tech_contexts.clear();
    tech_known.clear();
    tech_index.clear();
    settle_frames = place_frames = start_frames = 0;
  }
};
std::vector<BelowDeckRow> below_deck_rows;

// Which tech each buff comes from: every tech spec lists the buffs of each of its tiers. Built once the specs are in.
std::unordered_map<int64_t, int64_t> below_deck_tech_by_buff;

const std::unordered_map<int64_t, int64_t>& BelowDeckTechByBuff(SpecService* specs)
{
  if (!below_deck_tech_by_buff.empty() || !specs)
    return below_deck_tech_by_buff;
  for (auto* spec : il2cpp::Items(specs->GetForbiddenTechSpecs())) {
    if (!spec)
      continue;
    const auto tech_id = spec->Id();
    for (auto* tier : il2cpp::Items(spec->Tiers()))
      for (const auto buff_id : il2cpp::Items(tier ? tier->BuffEffectsIds() : nullptr))
        below_deck_tech_by_buff.emplace(buff_id, tech_id);
  }
  return below_deck_tech_by_buff;
}

// The tech a report's side used, from the battle log: each entry of a tech taking effect. In an armada the log holds
// every fleet's tech; when some entries name the fleet's own ships, only those count.
std::vector<int64_t> BelowDeckLogTech(TargetData* target, BattleResultData* battle)
{
  std::vector<std::pair<int64_t, int64_t>> used; // ship, tech
  const bool                               player = target->isPlayer();
  for (auto* item : il2cpp::Items(battle->BattleLogEntries())) {
    auto* entry = item ? item->As<BattleAction>() : nullptr;
    auto* data  = entry && entry->isPlayerAction() == player ? entry->actionData() : nullptr;
    if (auto* event = data ? data->As<ForbiddenTechEvent>() : nullptr)
      used.emplace_back(event->ShipId(), event->AbilityOwnerId());
  }
  auto*      fleet  = target->battleFleetData();
  const auto ships  = il2cpp::Items(fleet ? fleet->shipLayout() : nullptr);
  const auto own    = [&](const auto& each) { return std::ranges::contains(ships, each.first); };
  const bool by_own = std::ranges::any_of(used, own);
  std::vector<int64_t> techs;
  for (const auto& each : used)
    if ((!by_own || own(each)) && !std::ranges::contains(techs, each.second))
      techs.push_back(each.second);
  return techs;
}

// What a report tells of one of a side's tech slots.
struct BelowDeckTechSlot {
  ForbiddenTech* tech = nullptr;
  // The tech, or that the slot is empty, is known.
  bool known = false;
  // False when the player's own ship is known to have no such slot.
  bool present = true;
};

// For the player's own ship, the slots it has now and what is fitted in them. This is the ship as it is today, not as
// it fought, so it only fills in what the battle itself does not show. False for any other ship.
bool BelowDeckOwnTech(TargetData* target, ForbiddenTechManager* manager, std::vector<BelowDeckTechSlot>& slots)
{
  // The report's fleet names its ships in one of these, depending on the kind of battle.
  auto*                battle_fleet = target->battleFleetData();
  auto*                fleet        = target->FleetDeployedData();
  std::vector<int64_t> ship_ids;
  ship_ids.append_range(il2cpp::Items(battle_fleet ? battle_fleet->shipLayout() : nullptr));
  ship_ids.append_range(il2cpp::Items(fleet ? fleet->ShipLayout() : nullptr));
  for (const auto ship_id : ship_ids) {
    auto* own = manager->ActiveShipTechSlots(ship_id);
    if (!own)
      continue;
    const auto equipped = il2cpp::Items(own);
    for (size_t i = 0; i < slots.size(); ++i) {
      auto& slot = slots[i];
      if (slot.tech)
        continue;
      auto found = std::ranges::find_if(
          equipped, [&](EntitySlot* each) { return each && each->SlotSpecId() == EntitySlot::kShipTechSlots[i]; });
      if (found == equipped.end()) {
        slot.present = false;
        continue;
      }
      slot.tech  = manager->EquippedTech(*found);
      slot.known = true;
    }
    return true;
  }
  return false;
}

// The tech a report's side fought with, by slot. A battle report lists none. The player's side carries the buffs of
// its fitted tech among its standing buffs; for the other side, and for tech without a standing buff, the battle log
// names each tech that took effect. Such tech is shown at level and tier 1, which neither tells apart. For the
// player's own ship, its slots as they are now fill in the rest.
std::vector<BelowDeckTechSlot> BelowDeckReportTech(TargetData* target, BattleResultData* battle, bool& own_ship)
{
  std::vector<BelowDeckTechSlot> slots(EntitySlot::kShipTechSlots.size());
  auto*                          manager = ForbiddenTechManager::Instance();
  own_ship                               = false;
  if (!manager)
    return slots;
  std::vector<int64_t> techs;
  const auto&          index = BelowDeckTechByBuff(battle->specService());
  auto*                fleet = target->FleetDeployedData();
  for (auto* item : il2cpp::Items(fleet ? fleet->activeBuffs() : nullptr)) {
    auto* buff  = item ? item->As<BuffData>() : nullptr;
    auto  found = buff ? index.find(buff->Id()) : index.end();
    if (found != index.end() && !std::ranges::contains(techs, found->second))
      techs.push_back(found->second);
  }
  techs.append_range(BelowDeckLogTech(target, battle));
  for (const auto tech_id : techs) {
    auto* spec = manager->GetForbiddenTechSpecById(tech_id);
    if (!spec)
      continue;
    const auto wants = spec->RequiredSlotSpecId();
    for (size_t i = 0; i < slots.size(); ++i)
      if (EntitySlot::kShipTechSlots[i] == wants && !slots[i].tech)
        if ((slots[i].tech = manager->CreateSyntheticForbiddenTech(spec, 1, 1)))
          slots[i].known = true;
  }
  if (target->isPlayer())
    own_ship = BelowDeckOwnTech(target, manager, slots);
  return slots;
}

// On a battle report, adds a copy of each of the side's tech slot widgets beside the one the report leaves off, so
// the copies sit where the scan screen shows its slots. Only when the side had tech fitted or is the player's own
// ship. A station has no tech slots, and the battle log would lend it the tech of the ships that fought beside it.
// True when added: the officer row is laid out again before the below decks row is placed.
bool AddBelowDeckTech(BelowDeckRow& row, TargetInfoWidget* side)
{
  auto* context = side->Context();
  auto* target  = context ? context->targetData() : nullptr;
  auto* battle  = target ? target->battleResult() : nullptr;
  // The scan screen, and any report whose slots the game shows itself, need nothing.
  if (!battle || target->IsStarbase() || target->IsAllianceStarbase())
    return false;
  const auto widgets = BelowDeckSlotWidgets(side);
  const auto shown   = [](ForbiddenTechSlotWidget* slot) {
    auto* rect = unity::Alive(slot) ? BelowDeckRectOf(slot) : nullptr;
    return rect && rect->gameObject()->activeSelf();
  };
  if (std::ranges::any_of(widgets, shown))
    return false;
  bool       own_ship = false;
  const auto slots    = BelowDeckReportTech(target, battle, own_ship);
  if (!own_ship && std::ranges::none_of(slots, &BelowDeckTechSlot::tech))
    return false;
  for (size_t i = 0; i < slots.size(); ++i) {
    auto* original      = widgets[i];
    auto* original_rect = slots[i].present && unity::Alive(original) ? BelowDeckRectOf(original) : nullptr;
    auto* parent        = original_rect ? original_rect->parent() : nullptr;
    if (!parent)
      continue;
    // Its constructors read a ship or fleet the report does not have.
    auto* slot_context = il2cpp::Allocate<ForbiddenTechSlotContext>();
    auto* copy         = slot_context ? CopyBelowDeckTile(original, parent) : nullptr;
    auto* copy_rect    = unity::Alive(copy) ? BelowDeckRectOf(copy) : nullptr;
    if (!copy_rect)
      break;
    copy_rect->SetSiblingIndex(original_rect->GetSiblingIndex() + 1);
    slot_context->SetSlotSpecId(EntitySlot::kShipTechSlots[i]);
    // An empty slot is shown as one; a slot that may hold tech the report does not tell is marked once bound.
    auto* tech = slots[i].tech;
    slot_context->SetState(tech ? ForbiddenTechSlotState::Equipped : ForbiddenTechSlotState::Unlocked);
    if (tech)
      slot_context->SetForbiddenTech(tech);
    copy_rect->gameObject()->SetActive(true);
    row.tech_slots.push_back(il2cpp::GcHandle::Strong(copy));
    row.tech_contexts.push_back(il2cpp::GcHandle::Strong(slot_context));
    row.tech_known.push_back(slots[i].known);
    row.tech_index.push_back(i);
  }
  // The tokens' sprites load with the ship screen; a report may be opened before it.
  for (auto* database : DynamicSpriteDatabase::All())
    if (database->Name().contains("ForbiddenTechToken"))
      database->Load(false);
  return !row.tech_slots.empty();
}

// Whether a side is laid out mirrored, as the right-hand side of a scan or report is: its captain's tile, which
// leads the bridge row, sits right of the side's centre.
bool BelowDeckMirrored(TargetInfoWidget* side, unity::RectTransform* captain)
{
  auto* space = BelowDeckRectOf(side);
  if (!space)
    return false;
  const auto area = space->rect();
  const auto tile = captain->rect();
  const auto at   = space->InverseTransformPoint(
      captain->TransformPoint({tile.x + tile.width / 2, tile.y + tile.height / 2, 0}));
  return at.x > area.x + area.width / 2;
}

// Adds the row under the side's bridge officers, with a copy of the captain's tile for each below decks seat. The row
// starts under the captain and grows away from it, to the right, or to the left on a mirrored side. The copies are
// bound once they have started. Null when added or not needed, otherwise what failed.
const char* AddBelowDeckRow(BelowDeckRow& row, TargetInfoWidget* side)
{
  const auto officers = BelowDeckOfficers(side);
  if (officers.empty())
    return nullptr;
  auto* bridge = side->bridgeOfficersWidgets();
  auto* tile   = il2cpp::At(bridge, 0);
  if (!unity::Alive(tile))
    return "the screen has no bridge officer tiles";
  auto* tile_rect     = BelowDeckRectOf(tile);
  auto* officers_row  = BelowDeckOfficersRow(side);
  auto* holder_parent = officers_row ? officers_row->parent() : nullptr;
  if (!tile_rect || !holder_parent)
    return "the bridge officer tiles have no layout";

  auto size = tile_rect->sizeDelta();
  if (size.x <= 1 || size.y <= 1)
    size = {100, 100};
  // The outer edges of the bridge tiles shown.
  float first_tile_x = 1e9f, last_tile_x = -1e9f;
  for (auto* each : il2cpp::Items(bridge)) {
    auto* rect   = unity::Alive(each) ? BelowDeckRectOf(each) : nullptr;
    auto* object = rect ? rect->gameObject() : nullptr;
    if (!object || !object->activeSelf())
      continue;
    const float left = rect->anchoredPosition().x - rect->pivot().x * size.x;
    first_tile_x     = std::min(first_tile_x, left);
    last_tile_x      = std::max(last_tile_x, left + size.x);
  }
  if (first_tile_x == 1e9f)
    return nullptr;

  const bool  mirrored = BelowDeckMirrored(side, tile_rect);
  const float step     = size.x * kBelowDeckTileScale + kBelowDeckTileGap;
  const auto  row_pos  = officers_row->anchoredPosition();
  const auto  row_size = officers_row->sizeDelta();
  const auto  row_piv  = officers_row->pivot();
  // The corner the row and its tiles hang from: top left, or top right on a mirrored side.
  const unity::Vector2 corner = {mirrored ? 1.0f : 0.0f, 1};
  auto*                holder = unity::CreateUiObject("ModBelowDecks", holder_parent, row.holder);
  if (!holder)
    return "the below decks row could not be created";
  holder->Place(officers_row->anchorMin(), officers_row->anchorMax(), corner,
                {step * kBelowDeckSeats, size.y * kBelowDeckTileScale},
                {row_pos.x - row_piv.x * row_size.x + (mirrored ? last_tile_x : first_tile_x),
                 row_pos.y - row_size.y - kBelowDeckTileGap});
  holder->gameObject()->SetActive(true);
  for (size_t i = 0; i < officers.size(); ++i) {
    auto* copy = CopyBelowDeckTile(tile, holder);
    auto* spot = unity::Alive(copy) ? BelowDeckRectOf(copy) : nullptr;
    if (!spot)
      return "a below decks officer tile could not be created";
    const float x = static_cast<float>(i) * step;
    spot->Place(corner, corner, corner, size, {mirrored ? -x : x, 0});
    spot->SetLocalScale({kBelowDeckTileScale, kBelowDeckTileScale, 1.0f});
    spot->gameObject()->SetActive(true);
    row.tiles.push_back(il2cpp::GcHandle::Weak(copy));
  }
  return nullptr;
}

// Centres a label in a box of a tile, given by anchors, in the font of the screen's own text under `screen` and at
// `font` times the tile's height. The tile owns it once parented.
void AddBelowDeckLabel(unity::RectTransform* tile, il2cpp::Object* screen, const char* name, std::string_view text,
                       unity::Color color, unity::Vector2 anchor_min = {0, 0}, unity::Vector2 anchor_max = {1, 1},
                       float font = 0.5f)
{
  auto* screen_rect = BelowDeckRectOf(screen);
  auto* source = screen_rect ? screen_rect->gameObject()->GetComponentInChildren<unity::TextMeshProUGUI>() : nullptr;
  auto* font_asset = unity::Alive(source) ? source->font() : nullptr;
  if (!font_asset)
    return;
  il2cpp::GcHandle object;
  auto*            rect  = unity::CreateUiObject(name, tile, object);
  auto*            label = rect ? object.Get<unity::GameObject>()->AddComponent<unity::TextMeshProUGUI>() : nullptr;
  if (!label)
    return;
  rect->Place(anchor_min, anchor_max, {0.5f, 0.5f}, {0, 0}, {0, 0});
  label->SetFont(font_asset);
  label->SetFontSize(tile->sizeDelta().y * font);
  label->SetAlignment(unity::TMP_Text::Alignment::Center);
  label->SetColor(color);
  label->SetRaycastTarget(false);
  label->SetEnableWordWrapping(false);
  label->SetText(text);
  object.Get<unity::GameObject>()->SetActive(true);
}

// A slot whose tech the report does not tell: the "+" that would open the player's inventory is removed, and a "?"
// takes its place. The slot's animator shows the "+" of an empty slot, so hiding it would not last; the animator
// skips a removed object.
void MarkBelowDeckTechUnknown(ForbiddenTechSlotWidget* copy, TargetInfoWidget* side)
{
  if (auto* button = copy->redirectButton(); unity::Alive(button))
    button->gameObject()->SetActive(false);
  auto* copy_rect = BelowDeckRectOf(copy);
  if (!copy_rect)
    return;
  if (auto* plus = copy_rect->Find("PlusIcon"))
    unity::Destroy(plus->gameObject());
  AddBelowDeckLabel(copy_rect, side, "ModUnknownTech", "?", {0.85f, 0.85f, 0.85f, 1});
}

// The game's grey padlock, which a locked tech slot shows, looked up among every loaded sprite since no screen need
// show it. Kept once found; until then, null, and locked seats show their level alone.
constexpr std::string_view kBelowDeckLockName = "FT_PadlockGray_Locked";
il2cpp::GcHandle           below_deck_lock_sprite;

unity::Sprite* BelowDeckLockSprite()
{
  if (auto* kept = below_deck_lock_sprite.Get<unity::Sprite>(); unity::Alive(kept))
    return kept;
  for (auto* sprite : il2cpp::Items(unity::FindObjectsOfTypeAll<unity::Sprite>()))
    if (unity::Alive(sprite) && il2cpp::ToUtf8(sprite->Get<"name", Il2CppString*>()) == kBelowDeckLockName) {
      spdlog::info("[LowerDecks] locked seats show the game's '{}'", kBelowDeckLockName);
      below_deck_lock_sprite = il2cpp::GcHandle::Strong(sprite);
      return sprite;
    }
  static bool reported = false;
  if (!std::exchange(reported, true))
    spdlog::info("[LowerDecks] '{}' has not loaded yet; locked seats show their level", kBelowDeckLockName);
  return nullptr;
}

// A seat the ship's level has yet to unlock, as the game marks one: dimmed, with `lock`, the padlock, and the level
// that unlocks it. Without a padlock, the level alone.
void MarkBelowDeckSeatLocked(OfficerWidget* tile, il2cpp::Object* screen, unity::Sprite* lock, int32_t unlock_level)
{
  auto* tile_rect = BelowDeckRectOf(tile);
  if (!tile_rect || tile_rect->Find("ModLockedSeat"))
    return;
  il2cpp::GcHandle shade;
  auto*            shade_rect = unity::CreateUiObject("ModLockedSeat", tile_rect, shade);
  auto*            image = shade_rect ? shade.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!image)
    return;
  shade_rect->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {0, 0}, {0, 0});
  image->SetColor({0, 0, 0, 0.6f});
  image->SetRaycastTarget(false);
  shade.Get<unity::GameObject>()->SetActive(true);

  const auto           level = std::to_string(unlock_level);
  constexpr unity::Color kGrey{0.85f, 0.85f, 0.85f, 1};
  if (!lock) {
    AddBelowDeckLabel(tile_rect, screen, "ModLockedSeatLevel", level, kGrey);
    return;
  }
  il2cpp::GcHandle icon;
  auto*            icon_rect  = unity::CreateUiObject("ModLockedSeatIcon", tile_rect, icon);
  auto*            icon_image = icon_rect ? icon.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (icon_image) {
    icon_rect->Place({0.2f, 0.4f}, {0.8f, 0.95f}, {0.5f, 0.5f}, {0, 0}, {0, 0});
    icon_image->SetSprite(lock);
    icon_image->SetPreserveAspect(true);
    icon_image->SetColor(kGrey);
    icon_image->SetRaycastTarget(false);
    icon.Get<unity::GameObject>()->SetActive(true);
  }
  AddBelowDeckLabel(tile_rect, screen, "ModLockedSeatLevel", level, kGrey, {0, 0.02f}, {1, 0.42f}, 0.36f);
}

// Places the below decks row; the officer row has had its final layout by now. The new tiles are bound once they
// have started.
void PlaceBelowDeckRow(BelowDeckRow& row, TargetInfoWidget* side)
{
  if (const char* failure = AddBelowDeckRow(row, side)) {
    row.ClearOfficers();
    static bool warned = false;
    if (!std::exchange(warned, true))
      spdlog::warn("[LowerDecks] below decks officers not shown: {}", failure);
  }
  if (!row.tiles.empty() || !row.tech_slots.empty())
    row.start_frames = kBelowDeckStartFrames;
}

// Binds the row's tiles to the side's below decks officers, read again in case the side changed meanwhile.
void BindBelowDeckRow(BelowDeckRow& row, TargetInfoWidget* side)
{
  const auto officers = BelowDeckOfficers(side);
  auto*      bridge   = il2cpp::At(side->bridgeOfficersWidgets(), 0);
  auto*      provider = unity::Alive(bridge) ? bridge->DataProvider() : nullptr;
  auto*      lock     = std::ranges::any_of(officers, &BelowDeckSeat::locked) ? BelowDeckLockSprite() : nullptr;
  size_t     bound    = 0;
  for (size_t i = 0; i < row.tiles.size() && i < officers.size(); ++i) {
    auto* tile = row.tiles[i].Get<OfficerWidget>();
    if (!unity::Alive(tile))
      continue;
    tile->BindDataContext(provider, officers[i].officer);
    tile->RefreshAppearance();
    if (officers[i].locked)
      MarkBelowDeckSeatLocked(tile, side, lock, officers[i].unlock_level);
    bound += officers[i].officer != nullptr;
  }
  static bool reported = false;
  if (!row.tiles.empty() && !std::exchange(reported, true))
    spdlog::info("[LowerDecks] showing {} below decks seats, {} with officers", row.tiles.size(), bound);

  if (row.tech_slots.empty())
    return;
  const auto widgets = BelowDeckSlotWidgets(side);
  size_t     slots   = 0;
  for (size_t i = 0; i < row.tech_slots.size(); ++i) {
    auto* copy     = row.tech_slots[i].Get<ForbiddenTechSlotWidget>();
    auto* original = widgets[row.tech_index[i]];
    if (!unity::Alive(copy))
      continue;
    auto* slot_from    = unity::Alive(original) ? original->DataProvider() : nullptr;
    auto* slot_context = row.tech_contexts[i].Get<ForbiddenTechSlotContext>();
    copy->BindDataContext(slot_from, slot_context);
    copy->RefreshAppearance();
    if (!row.tech_known[i])
      MarkBelowDeckTechUnknown(copy, side);
    ++slots;
  }
  static bool reported_tech = false;
  if (slots && !std::exchange(reported_tech, true))
    spdlog::info("[LowerDecks] showing {} tech slots on a battle report", slots);
}

// --- Below decks on the ship screen ---

// The space between the bridge tiles and the tech slots, in bridge tiles, so the two read as separate groups.
constexpr float kFleetTechGap = 0.6f;
// The space between the bridge tiles and the below decks row, in bridge tiles; the captain's marker hangs into it.
constexpr float kFleetRowGap = 0.2f;
// The GameObject holding the ship screen's Assign Officers button.
constexpr std::string_view kFleetAssignButtonName = "AssignOfficerButton";

// The ship screen's bridge officer tiles are centred over its action buttons and moved up, with a row of every below
// decks seat in the space they leave; the tech slots move up too and sit apart to the right. The row is a child of
// the officers widget, so it moves, shows and hides with it. The widget is held weakly; the row strongly.
struct FleetBelowDeckRow {
  // What the mod moved, and where it was.
  struct Moved {
    il2cpp::GcHandle rect;
    unity::Vector2   position;
  };
  // One of the action bar's buttons, and whether it was shown when the screen was laid out.
  struct Action {
    il2cpp::GcHandle object;
    bool             shown;
  };

  il2cpp::GcHandle              widget;
  il2cpp::GcHandle              holder;
  std::vector<il2cpp::GcHandle> tiles;
  // The button over the tiles that takes their clicks.
  il2cpp::GcHandle              cover;
  std::vector<Moved>            moved;
  std::vector<Action>           actions;
  // The fleet and seats the row shows, held weakly, so a refresh that changes neither keeps it.
  il2cpp::GcHandle              fleet;
  std::vector<BelowDeckSeat>    seats;
  // Laid out for them, with or without a row: a hull with no below decks seats has none.
  bool                          placed        = false;
  int32_t                       settle_frames = 0;
  int32_t                       start_frames  = 0;

  FleetOfficersWidget* Widget() const
  { return widget.Get<FleetOfficersWidget>(); }
  // Shows `seats` of `fleet_data`, or is about to.
  bool Shows(FleetPlayerData* fleet_data, const std::vector<BelowDeckSeat>& now) const
  {
    const bool made = placed || settle_frames > 0 || start_frames > 0;
    return made && fleet_data && fleet.Get<FleetPlayerData>() == fleet_data && seats == now;
  }
  // The row only; what was moved stays, so a new crew does not make the screen jump.
  void ClearOfficers()
  {
    unity::Destroy(holder.Get<unity::GameObject>());
    holder.Reset();
    tiles.clear();
    cover.Reset();
    actions.clear();
    fleet.Reset();
    seats.clear();
    placed        = false;
    settle_frames = start_frames = 0;
  }
  // The action bar shows other buttons than it was laid out for: a docked, a warping and a mining ship each have their
  // own. With none shown, the bar or the whole screen is hidden, and the layout stays for when it is back.
  bool ActionsChanged() const
  {
    bool any = false, changed = false;
    for (const auto& action : actions) {
      auto* object = action.object.Get<unity::GameObject>();
      if (!unity::Alive(object))
        continue;
      const bool shown = object->activeInHierarchy();
      any |= shown;
      changed |= shown != action.shown;
    }
    return any && changed;
  }
  // Puts back what was moved.
  void Restore()
  {
    for (const auto& each : moved)
      if (auto* rect = each.rect.Get<unity::RectTransform>(); unity::Alive(rect))
        rect->SetAnchoredPosition(each.position);
    moved.clear();
  }
  void Clear()
  {
    ClearOfficers();
    Restore();
  }
};
std::vector<FleetBelowDeckRow> fleet_below_deck_rows;

// The fleet's below decks seats.
std::vector<BelowDeckSeat> FleetBelowDeckSeats(FleetOfficersWidget* widget)
{
  auto* fleet = widget->Context();
  return fleet ? BelowDeckSeats(fleet->FleetOfficersWithLockedCrew(), fleet->Hull(), fleet->Level())
               : std::vector<BelowDeckSeat>{};
}

// The ship screen that shows `widget`.
ShipManagementViewController* FleetBelowDeckScreen(FleetOfficersWidget* widget)
{
  for (auto* controller : unity::Instances<ShipManagementViewController>())
    if (controller->fleetOfficersWidget() == widget)
      return controller;
  return nullptr;
}

// A rect's corners in `space`: lower left and upper right.
std::pair<unity::Vector3, unity::Vector3> FleetBelowDeckCorners(unity::RectTransform* rect, unity::Transform* space)
{
  const auto area = rect->rect();
  return {space->InverseTransformPoint(rect->TransformPoint({area.x, area.y, 0})),
          space->InverseTransformPoint(rect->TransformPoint({area.x + area.width, area.y + area.height, 0}))};
}

bool FleetBelowDeckInside(unity::Transform* transform, unity::Transform* ancestor)
{
  for (; transform; transform = transform->parent())
    if (transform == ancestor)
      return true;
  return false;
}

// Moves a rect by `delta`, measured in `space`, and remembers where it was.
void FleetBelowDeckMove(FleetBelowDeckRow& row, unity::RectTransform* rect, unity::Transform* space,
                        unity::Vector2 delta)
{
  auto* parent = rect->parent();
  if (!parent)
    return;
  const auto from  = parent->InverseTransformPoint(space->TransformPoint({0, 0, 0}));
  const auto to    = parent->InverseTransformPoint(space->TransformPoint({delta.x, delta.y, 0}));
  const auto start = rect->anchoredPosition();
  row.moved.push_back({il2cpp::GcHandle::Weak(rect), start});
  rect->SetAnchoredPosition({start.x + to.x - from.x, start.y + to.y - from.y});
}

// An area in the officers widget's space.
struct FleetBelowDeckArea {
  using Corners = std::pair<unity::Vector3, unity::Vector3>;

  float left = 1e9f, bottom = 1e9f, right = -1e9f, top = -1e9f;

  void Add(const Corners& corners)
  {
    left   = std::min(left, corners.first.x);
    bottom = std::min(bottom, corners.first.y);
    right  = std::max(right, corners.second.x);
    top    = std::max(top, corners.second.y);
  }
  bool Empty() const
  { return right <= left; }
  bool Holds(const Corners& corners, float margin_x, float margin_y) const
  {
    return corners.first.x >= left - margin_x && corners.second.x <= right + margin_x
           && corners.first.y >= bottom - margin_y && corners.second.y <= top + margin_y;
  }
};

// Lays the screen out again and adds the row with a copy of a bridge officer's tile for each below decks seat.
// Everything is measured in the officers widget's own space, since the tiles may be scaled on the way to it. The
// copies are bound once they have started. Null when done or not needed, otherwise what failed.
const char* AddFleetBelowDeckRow(FleetBelowDeckRow& row, FleetOfficersWidget* widget)
{
  // Measured from where the game put things.
  row.Restore();
  // Other screens show the same widget, laid out their own way; only the ship screen's is changed.
  auto* screen = FleetBelowDeckScreen(widget);
  if (!screen)
    return nullptr;
  const auto seats = FleetBelowDeckSeats(widget);
  auto*      space = BelowDeckRectOf(widget);
  // A bridge officer's tile, not the captain's, whose frame marks the captain.
  auto* source = widget->leftOfficerTile();
  auto* root   = BelowDeckRectOf(screen);
  if (!space || !root || !unity::Alive(source))
    return "the ship screen has no bridge officer tiles";

  // The bridge tiles shown, and a tile's size.
  FleetBelowDeckArea bridge;
  float              width = 0, height = 0;
  unity::Vector2     source_size{};
  for (auto* tile : {widget->captainTile(), widget->leftOfficerTile(), widget->rightOfficerTile()}) {
    auto* rect = unity::Alive(tile) ? BelowDeckRectOf(tile) : nullptr;
    if (!rect || !rect->gameObject()->activeSelf())
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    bridge.Add(corners);
    if (tile == source) {
      width       = corners.second.x - corners.first.x;
      height      = corners.second.y - corners.first.y;
      source_size = {rect->rect().width, rect->rect().height};
    }
  }
  if (width <= 1 || height <= 1 || source_size.x <= 1)
    return nullptr;
  // The tech slots, whether or not they are shown, so every ship lines up alike.
  FleetBelowDeckArea tech;
  for (auto* slot : {screen->forbiddenTechSlot(), screen->chaosTechSlot()}) {
    auto* rect = unity::Alive(slot) ? BelowDeckRectOf(slot) : nullptr;
    if (!rect)
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    if (corners.second.x - corners.first.x > 1)
      tech.Add(corners);
  }

  // The action buttons, whatever they say: the row of buttons wider than a tile nearest under the bridge tiles. The
  // action bar's widget sits high in the screen, so most of the screen's buttons are under it.
  auto*                                       actions = screen->fleetActionHandler();
  auto*                                       bar     = unity::Alive(actions) ? BelowDeckRectOf(actions) : nullptr;
  std::vector<unity::RectTransform*>          buttons;
  std::vector<FleetBelowDeckArea::Corners>    button_corners;
  float                                       row_top = -1e9f;
  float                                       button_height = 0;
  row.actions.clear();
  for (auto* button : il2cpp::Items(bar ? bar->gameObject()->GetComponentsInChildren<unity::Button>(true) : nullptr)) {
    auto* rect = unity::Alive(button) ? BelowDeckRectOf(button) : nullptr;
    if (!rect)
      continue;
    const bool shown = rect->gameObject()->activeInHierarchy();
    row.actions.push_back({il2cpp::GcHandle::Weak(rect->gameObject()), shown});
    if (!shown)
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    if (corners.second.x - corners.first.x > width && corners.second.y <= bridge.bottom) {
      buttons.push_back(rect);
      button_corners.push_back(corners);
      if (corners.second.y > row_top) {
        row_top       = corners.second.y;
        button_height = corners.second.y - corners.first.y;
      }
    }
  }
  // Buttons side by side need not line up exactly: a mining ship's LOCATE sits slightly under its RECALL.
  FleetBelowDeckArea button_row;
  for (const auto& corners : button_corners)
    if (corners.second.y >= row_top - button_height / 2)
      button_row.Add(corners);
  static bool reported_buttons = false;
  if (button_row.Empty() && !std::exchange(reported_buttons, true))
    spdlog::warn("[LowerDecks] the ship screen's officers are not centred over its buttons: none found");

  // The bridge tiles centred over the buttons; the tech slots a gap to their right; both up by the row's height.
  const float row_gap    = height * kFleetRowGap;
  const float row_height = height * kBelowDeckTileScale + row_gap;
  const float up         = seats.empty() ? 0 : row_height;
  const float bridge_x =
      button_row.Empty() ? 0 : (button_row.left + button_row.right) / 2 - (bridge.left + bridge.right) / 2;
  const float tech_x = tech.Empty() ? 0 : bridge.right + bridge_x + width * kFleetTechGap - tech.left;

  // What moves: the officers widget, the tech slots, and whatever else the screen draws within the bridge's or the
  // tech's area and not under a button, such as the captain's marker under the captain's tile and the officers'
  // huge button. A background reaching past an area stays. Each moves once: not inside another that moves.
  std::vector<std::pair<unity::RectTransform*, unity::Vector2>> group{{space, {bridge_x, up}}};
  for (auto* slot : {screen->forbiddenTechSlot(), screen->chaosTechSlot()})
    if (auto* rect = unity::Alive(slot) ? BelowDeckRectOf(slot) : nullptr)
      group.push_back({rect, {tech_x, up}});
  const size_t named    = group.size();
  const float  margin_x = width * 0.1f, margin_y = height * 0.25f;
  for (auto* rect : il2cpp::Items(root->gameObject()->GetComponentsInChildren<unity::RectTransform>(false))) {
    if (!unity::Alive(rect) || rect == root)
      continue;
    const auto corners = FleetBelowDeckCorners(rect, space);
    if (corners.second.x - corners.first.x <= 1
        || std::ranges::any_of(buttons, [&](auto* button) { return FleetBelowDeckInside(rect, button); }))
      continue;
    if (bridge.Holds(corners, margin_x, margin_y))
      group.push_back({rect, {bridge_x, up}});
    else if (!tech.Empty() && tech.Holds(corners, margin_x, margin_y))
      group.push_back({rect, {tech_x, up}});
  }
  size_t extra = 0;
  for (size_t i = 0; i < group.size(); ++i) {
    auto* rect   = group[i].first;
    auto  within = [&](const auto& other) { return other.first != rect && FleetBelowDeckInside(rect, other.first); };
    auto  same   = [&](const auto& other) { return other.first == rect; };
    if (std::ranges::none_of(group, within) && std::none_of(group.begin(), group.begin() + i, same)) {
      FleetBelowDeckMove(row, rect, space, group[i].second);
      extra += i >= named;
    }
  }
  static bool reported_moved = false;
  if (!std::exchange(reported_moved, true))
    spdlog::info("[LowerDecks] the ship screen's officers and tech moved with {} other objects", extra);
  if (seats.empty())
    return nullptr;

  // The row, centred under the bridge tiles in the widget's own space, which moved with them. Anchored at the
  // widget's pivot, which InverseTransformPoint measures from.
  const float scale     = kBelowDeckTileScale * width / source_size.x;
  const float step      = width * kBelowDeckTileScale + kBelowDeckTileGap;
  const float row_width = step * static_cast<float>(seats.size()) - kBelowDeckTileGap;
  auto*       holder    = unity::CreateUiObject("ModBelowDecks", space, row.holder);
  if (!holder)
    return "the below decks row could not be created";
  const auto pivot = space->pivot();
  holder->Place(pivot, pivot, {0, 1}, {row_width, height * kBelowDeckTileScale},
                {(bridge.left + bridge.right - row_width) / 2, bridge.bottom - row_gap});
  holder->gameObject()->SetActive(true);
  for (size_t i = 0; i < seats.size(); ++i) {
    auto* copy = CopyBelowDeckTile(source, holder);
    auto* spot = unity::Alive(copy) ? BelowDeckRectOf(copy) : nullptr;
    if (!spot)
      return "a below decks officer tile could not be created";
    spot->Place({0, 0}, {0, 0}, {0, 0}, source_size, {static_cast<float>(i) * step, 0});
    spot->SetLocalScale({scale, scale, 1.0f});
    spot->gameObject()->SetActive(true);
    row.tiles.push_back(il2cpp::GcHandle::Weak(copy));
  }
  // A clear button over the copies takes their clicks, which would act on the bridge seat they were copied from;
  // Button_OnPointerClick_Hook opens the officer assignment screen instead.
  il2cpp::GcHandle cover;
  auto*            cover_rect = unity::CreateUiObject("ModBelowDecksCover", holder, cover);
  auto*            image = cover_rect ? cover.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (image) {
    cover_rect->Place({0, 0}, {1, 1}, {0.5f, 0.5f}, {0, 0}, {0, 0});
    image->SetColor({0, 0, 0, 0});
    row.cover = il2cpp::GcHandle::Weak(cover.Get<unity::GameObject>()->AddComponent<unity::Button>());
    cover.Get<unity::GameObject>()->SetActive(true);
  }
  return nullptr;
}

// Binds the row's tiles to the fleet's below decks seats, read again in case the fleet changed meanwhile. An empty
// seat's tile is bound to no officer, as the game's own empty seats are.
void BindFleetBelowDeckRow(FleetBelowDeckRow& row, FleetOfficersWidget* widget)
{
  const auto seats    = FleetBelowDeckSeats(widget);
  auto*      source   = widget->leftOfficerTile();
  auto*      provider = unity::Alive(source) ? source->DataProvider() : nullptr;
  auto*      screen   = FleetBelowDeckScreen(widget);
  const bool locked   = screen && std::ranges::any_of(seats, &BelowDeckSeat::locked);
  auto*      lock     = locked ? BelowDeckLockSprite() : nullptr;
  size_t     bound    = 0;
  for (size_t i = 0; i < row.tiles.size() && i < seats.size(); ++i) {
    auto* tile = row.tiles[i].Get<OfficerWidget>();
    if (!unity::Alive(tile))
      continue;
    tile->BindDataContext(provider, seats[i].officer);
    tile->RefreshAppearance();
    if (seats[i].locked && screen)
      MarkBelowDeckSeatLocked(tile, screen, lock, seats[i].unlock_level);
    bound += seats[i].officer != nullptr;
  }
  static bool reported = false;
  if (!row.tiles.empty() && !std::exchange(reported, true))
    spdlog::info("[LowerDecks] showing {} below decks seats, {} with officers, on the ship screen",
                 row.tiles.size(), bound);
}

void FleetBelowDecksFrame(bool enabled)
{
  for (auto& row : fleet_below_deck_rows)
    if (!enabled || !unity::Alive(row.Widget()))
      row.Clear();
  std::erase_if(fleet_below_deck_rows, [](const FleetBelowDeckRow& row) { return !unity::Alive(row.Widget()); });
  for (auto& row : fleet_below_deck_rows) {
    auto* widget = row.Widget();
    if (row.placed && row.ActionsChanged()) {
      auto* fleet = widget->Context();
      row.ClearOfficers();
      row.fleet         = il2cpp::GcHandle::Weak(fleet);
      row.seats         = FleetBelowDeckSeats(widget);
      row.settle_frames = kBelowDeckSettleFrames;
    }
    if (row.settle_frames > 0 && --row.settle_frames == 0) {
      if (const char* failure = AddFleetBelowDeckRow(row, widget)) {
        row.ClearOfficers();
        static bool warned = false;
        if (!std::exchange(warned, true))
          spdlog::warn("[LowerDecks] below decks officers not shown on the ship screen: {}", failure);
      } else {
        row.placed = true;
        if (!row.tiles.empty())
          row.start_frames = kBelowDeckStartFrames;
      }
    }
    if (row.start_frames > 0 && --row.start_frames == 0)
      BindFleetBelowDeckRow(row, widget);
  }
}

void FleetOfficersWidget_SetWidgetData_Hook(auto original, FleetOfficersWidget* _this)
{
  original(_this);
  auto row = std::ranges::find(fleet_below_deck_rows, _this, &FleetBelowDeckRow::Widget);
  if (row == fleet_below_deck_rows.end()) {
    fleet_below_deck_rows.push_back({.widget = il2cpp::GcHandle::Weak(_this)});
    row = std::prev(fleet_below_deck_rows.end());
  }
  // The screen binds the widget again for any change to the ship: each second of a repair's countdown, and every
  // frame for some repairs. The row stays unless the ship or its seats changed, since it takes frames to make again.
  auto*      fleet = _this->Context();
  const auto seats = FleetBelowDeckSeats(_this);
  if (!Config::Get().ui.lower_decks || !row->Shows(fleet, seats)) {
    row->ClearOfficers();
    if (Config::Get().ui.lower_decks) {
      row->fleet         = il2cpp::GcHandle::Weak(fleet);
      row->seats         = seats;
      row->settle_frames = kBelowDeckSettleFrames;
    }
  }
}

// The ship screen's Assign Officers button, which the screen names; the bridge tiles open the same screen.
unity::Button* FleetBelowDeckAssignButton(ShipManagementViewController* screen)
{
  auto* root    = BelowDeckRectOf(screen);
  auto* buttons = root ? root->gameObject()->GetComponentsInChildren<unity::Button>(false) : nullptr;
  for (auto* button : il2cpp::Items(buttons)) {
    auto* parent = unity::Alive(button) ? button->ParentObject() : nullptr;
    if (parent && parent->NameIs(kFleetAssignButtonName))
      return button;
  }
  return nullptr;
}

// A click on a ship screen row opens the officer assignment screen, as a click on the bridge does, through the
// screen's Assign Officers button. Every other button clicks as it would.
void Button_OnPointerClick_Hook(auto original, unity::Button* _this, unity::PointerEventData* data)
{
  if (data && data->button() == unity::PointerEventData::InputButton::Right && QueueOrbitRightClick(_this))
    return;
  const auto row = std::ranges::find_if(fleet_below_deck_rows, [&](const FleetBelowDeckRow& each) {
    return each.cover.Get<unity::Button>() == _this;
  });
  if (row == fleet_below_deck_rows.end())
    return original(_this, data);
  auto* widget = row->Widget();
  auto* screen = widget ? FleetBelowDeckScreen(widget) : nullptr;
  auto* assign = screen ? FleetBelowDeckAssignButton(screen) : nullptr;
  if (assign) {
    assign->Press();
    return;
  }
  static bool reported_assign = false;
  if (!std::exchange(reported_assign, true))
    spdlog::warn("[LowerDecks] the ship screen has no {}; below decks clicks do nothing", kFleetAssignButtonName);
}

void LowerDecksFrame()
{
  if (!fleet_below_deck_rows.empty())
    FleetBelowDecksFrame(Config::Get().ui.lower_decks);
  if (below_deck_rows.empty())
    return;
  for (auto& row : below_deck_rows)
    if (!unity::Alive(row.Side()))
      row.Clear();
  std::erase_if(below_deck_rows, [](const BelowDeckRow& row) { return !unity::Alive(row.Side()); });
  const bool enabled = Config::Get().ui.lower_decks;
  for (auto& row : below_deck_rows) {
    auto* side = row.Side();
    if (!enabled) {
      row.Clear();
      continue;
    }
    // Tech slots first: they can widen the officer row that the below decks row is placed under.
    if (row.settle_frames > 0 && --row.settle_frames == 0) {
      if (AddBelowDeckTech(row, side))
        row.place_frames = kBelowDeckStartFrames;
      else
        PlaceBelowDeckRow(row, side);
    }
    if (row.place_frames > 0 && --row.place_frames == 0)
      PlaceBelowDeckRow(row, side);
    if (row.start_frames > 0 && --row.start_frames == 0)
      BindBelowDeckRow(row, side);
    // The info view puts its stats where the officers are.
    if (auto* holder = row.Holder(); holder && holder->activeSelf() == side->showInfo())
      holder->SetActive(!side->showInfo());
  }
}

void TargetInfoWidget_OnDidBindContext_Hook(auto original, TargetInfoWidget* _this)
{
  original(_this);
  auto row = std::ranges::find(below_deck_rows, _this, &BelowDeckRow::Side);
  if (row == below_deck_rows.end()) {
    below_deck_rows.push_back({.side = il2cpp::GcHandle::Weak(_this)});
    row = std::prev(below_deck_rows.end());
  }
  // A new crew: the row is made again once the side has been laid out.
  row->Clear();
  if (Config::Get().ui.lower_decks)
    row->settle_frames = kBelowDeckSettleFrames;
}

bool InstallLowerDecks()
{
  auto bind = TargetInfoWidget::Class::Method<void()>("OnDidBindContext");
  // The lookup falls back to Widget`1's, which every widget shares.
  if (bind && bind.Info()->klass != TargetInfoWidget::Class::Raw()) {
    spdlog::warn("[LowerDecks] TargetInfoWidget no longer overrides OnDidBindContext");
    return false;
  }
  il2cpp::HookSet hooks("LowerDecks");
  IL2CPP_STAGE(hooks, bind, TargetInfoWidget_OnDidBindContext_Hook);
  IL2CPP_STAGE(hooks, FleetOfficersWidget::Class::Method("SetWidgetData", 0), FleetOfficersWidget_SetWidgetData_Hook);
  return InstallButtonPointerClick() && hooks.Commit();
}

// --- Reset buttons ---

// Frames from the screen showing until the buttons are placed, so its layout has settled.
constexpr int32_t kOfficerResetSettleFrames = 2;
constexpr char    kOfficerResetCrewName[]   = "CommunityMod_ResetCrew";
constexpr char    kOfficerResetFilterName[] = "CommunityMod_ResetFilter";

il2cpp::GcHandle                   officer_reset_screen;
int32_t                            officer_reset_place_frames = 0;
mod_settings::NativeCallback<void> officer_reset_crew_click;
mod_settings::NativeCallback<void> officer_reset_filter_click;
bool                               officer_reset_failure_logged        = false;
bool                               officer_reset_filter_failure_logged = false;

// Where the game put the CONFIRM button, kept while it is moved right to make room for the filter reset button.
struct OfficerConfirmSpot {
  il2cpp::GcHandle button;
  unity::Vector2   position{};
};
std::optional<OfficerConfirmSpot> officer_confirm_spot;

// A rectangle in the local space of another transform.
struct OfficerResetBox {
  float left, bottom, right, top;

  float Width() const
  { return right - left; }
  float Height() const
  { return top - bottom; }
  float CentreY() const
  { return (bottom + top) / 2.0f; }
};

OfficerResetBox OfficerResetBoxIn(unity::RectTransform* rect, unity::Transform* space)
{
  const auto area = rect->rect();
  const auto low  = space->InverseTransformPoint(rect->TransformPoint({area.x, area.y, 0.0f}));
  const auto high =
      space->InverseTransformPoint(rect->TransformPoint({area.x + area.width, area.y + area.height, 0.0f}));
  return {low.x, low.y, high.x, high.y};
}

unity::RectTransform* OfficerResetRectOf(il2cpp::Object* component)
{
  auto* as_component = component ? component->As<unity::Component>() : nullptr;
  auto* transform    = as_component ? as_component->transform() : nullptr;
  return transform ? transform->As<unity::RectTransform>() : nullptr;
}

unity::Sprite* OfficerResetSprite()
{
  // Never destroyed: its GC handles must not be released after the runtime has shut down.
  static auto& icon = *new unity::ImageAsset;
  return icon.Load(g_embeddedResetImage, g_embeddedResetImage_SIZE, true) ? icon.Sprite() : nullptr;
}

// The info button right of the Officer Presets button, which has no field of its own: the nearest image of the
// presets button's size on its row, to its right, in the local space of the presets button's parent.
std::optional<OfficerResetBox> OfficerInfoButtonBox(unity::RectTransform* presets, unity::Transform* space)
{
  const auto                     own = OfficerResetBoxIn(presets, space);
  std::optional<OfficerResetBox> best;
  auto*                          ancestor = space;
  for (int32_t depth = 0; ancestor && depth < 3 && !best; ++depth, ancestor = ancestor->parent()) {
    auto* object = ancestor->gameObject();
    for (auto* image : il2cpp::Items(object ? object->GetComponentsInChildren<unity::Image>(false) : nullptr)) {
      auto* rect = OfficerResetRectOf(image);
      if (!rect)
        continue;
      const auto box = OfficerResetBoxIn(rect, space);
      if (std::abs(box.Width() - own.Width()) > own.Width() / 4.0f
          || std::abs(box.Height() - own.Height()) > own.Height() / 4.0f
          || std::abs(box.CentreY() - own.CentreY()) > own.Height() / 2.0f || box.left < own.right - 1.0f
          || box.left - own.right > 2.0f * own.Width() || (best && box.left >= best->left))
        continue;
      best = box;
    }
  }
  return best;
}

// A square button under `parent`, out of any layout, that calls `click` on `receiver`: the reset icon over a frame
// drawn like `frame_source`, or over nothing when there is none. Inactive until placed.
unity::GameObject* NewOfficerResetButton(std::string_view name, unity::Transform* parent, unity::Image* frame_source,
                                         il2cpp::Object* receiver, il2cpp::Method click, unity::Color tint)
{
  auto*            sprite = OfficerResetSprite();
  const auto       action = il2cpp::GcHandle::Strong(sprite ? unity::UnityAction::New(receiver, click) : nullptr);
  il2cpp::GcHandle part, face;
  auto*            rect = action ? unity::CreateUiObject(name, parent, part) : nullptr;
  if (!rect)
    return nullptr;
  auto* object = part.Get<unity::GameObject>();
  auto* frame  = object->AddComponent<unity::Image>();
  auto* button = frame ? object->AddComponent<unity::Button>() : nullptr;
  auto* inner  = button ? unity::CreateUiObject("Icon", rect, face) : nullptr;
  auto* icon   = inner ? face.Get<unity::GameObject>()->AddComponent<unity::Image>() : nullptr;
  if (!icon || !button->AddListener(action.Get<unity::UnityAction>())) {
    unity::Destroy(object);
    return nullptr;
  }
  if (auto* layout = object->AddComponent<unity::LayoutElement>())
    layout->SetIgnoreLayout(true);
  if (frame_source) {
    frame->SetSprite(frame_source->sprite());
    frame->SetType(frame_source->type());
    frame->SetColor(frame_source->color());
    button->SetTargetGraphic(frame);
  } else {
    // Clear, but still catches the press.
    frame->SetColor({0.0f, 0.0f, 0.0f, 0.0f});
    button->SetTargetGraphic(icon);
  }
  const float inset = frame_source ? 0.2f : 0.1f;
  inner->Place({inset, inset}, {1.0f - inset, 1.0f - inset}, {0.5f, 0.5f}, {0.0f, 0.0f}, {0.0f, 0.0f});
  icon->SetSprite(sprite);
  icon->SetPreserveAspect(true);
  icon->SetColor(tint);
  icon->SetRaycastTarget(false);
  face.Get<unity::GameObject>()->SetActive(true);
  return object;
}

// Shows `name` under `parent` at `box`, given in the parent's local space, building it first if need be.
template <typename Build>
bool PlaceOfficerResetButton(std::string_view name, unity::Transform* parent, OfficerResetBox box, Build build)
{
  auto* parent_rect = parent->As<unity::RectTransform>();
  if (!parent_rect)
    return false;
  auto* found  = parent->Find(name);
  auto* object = found ? found->gameObject() : build();
  auto* rect   = object ? object->template GetComponent<unity::RectTransform>() : nullptr;
  if (!rect)
    return false;
  const auto area = parent_rect->rect();
  // Anchored at the parent's centre.
  rect->Place(
      {0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, 0.5f}, {box.Width(), box.Height()},
      {(box.left + box.right) / 2.0f - (area.x + area.width / 2.0f), box.CentreY() - (area.y + area.height / 2.0f)});
  object->SetActive(true);
  return true;
}

// Under the info button, a gap below it as wide as the one between it and the presets button.
bool PlaceResetCrewButton(OfficerAssignmentViewController* screen)
{
  auto* presets = screen->officerPresetsButton();
  auto* rect    = unity::Alive(presets) ? OfficerResetRectOf(presets) : nullptr;
  auto* parent  = rect ? rect->parent() : nullptr;
  if (!parent)
    return false;
  const auto  own  = OfficerResetBoxIn(rect, parent);
  const auto  info = OfficerInfoButtonBox(rect, parent);
  auto        box  = info.value_or(own);
  const float gap  = std::clamp(info ? info->left - own.right : own.Height() / 3.0f, 2.0f, own.Height() / 2.0f);
  box.top          = box.bottom - gap;
  box.bottom       = box.top - own.Height();
  auto* object     = rect->gameObject();
  auto* frame      = object ? object->GetComponent<unity::Image>() : nullptr;
  return PlaceOfficerResetButton(kOfficerResetCrewName, parent, box, [&] {
    return NewOfficerResetButton(kOfficerResetCrewName, parent, unity::Alive(frame) ? frame : nullptr, screen,
                                 il2cpp::Method(officer_reset_crew_click.method()), {1.0f, 1.0f, 1.0f, 1.0f});
  });
}

// The frame image of a game button, to draw a reset button's frame like it.
unity::Image* OfficerResetFrameOf(il2cpp::Object* button)
{
  auto* rect   = unity::Alive(button) ? OfficerResetRectOf(button) : nullptr;
  auto* object = rect ? rect->gameObject() : nullptr;
  auto* frame  = object ? object->GetComponent<unity::Image>() : nullptr;
  return unity::Alive(frame) ? frame : nullptr;
}

// Puts the CONFIRM button back where the game placed it.
void RestoreOfficerConfirm()
{
  if (!officer_confirm_spot)
    return;
  if (auto* rect = officer_confirm_spot->button.Get<unity::RectTransform>(); unity::Alive(rect))
    rect->SetAnchoredPosition(officer_confirm_spot->position);
  officer_confirm_spot.reset();
}

// The gap the row leaves between the name box and the widget before it, else the one after it.
std::optional<float> OfficerNameBoxGap(unity::RectTransform* box, unity::Transform* parent, OfficerResetBox own)
{
  std::optional<float> before, after;
  for (auto* child : parent->Children()) {
    auto* sibling = child ? child->As<unity::RectTransform>() : nullptr;
    auto* object  = sibling ? sibling->gameObject() : nullptr;
    if (!object || sibling == box || !object->activeSelf())
      continue;
    const auto other = OfficerResetBoxIn(sibling, parent);
    if (other.top < own.bottom || other.bottom > own.top)
      continue;
    if (other.right <= own.left + 1.0f && (!before || own.left - other.right < *before))
      before = own.left - other.right;
    if (other.left >= own.right - 1.0f && (!after || other.left - own.right < *after))
      after = other.left - own.right;
  }
  return before ? before : after;
}

// Logs once why the filter reset button is missing.
bool OfficerResetFilterFailed(std::string_view reason)
{
  if (!officer_reset_filter_failure_logged) {
    officer_reset_filter_failure_logged = true;
    spdlog::warn("[OfficerReset] could not add the filter reset button on Assign Officers: {}", reason);
  }
  return false;
}

// Right of the name box, as tall as it, a row's gap from it. In a layout group the button takes its place in the
// row after the box; otherwise it is placed by hand. CONFIRM then moves right as far as it needs to keep the gap.
bool PlaceResetFilterButton(OfficerAssignmentViewController* screen)
{
  auto* field  = screen->inputField();
  auto* rect   = unity::Alive(field) ? OfficerResetRectOf(field) : nullptr;
  auto* parent = rect ? rect->parent() : nullptr;
  auto* holder = parent ? parent->gameObject() : nullptr;
  auto* area   = parent ? parent->As<unity::RectTransform>() : nullptr;
  if (!holder || !area)
    return OfficerResetFilterFailed("the name filter is missing");
  auto* group = holder->GetComponent<unity::HorizontalLayoutGroup>();
  if (!unity::Alive(group) || !group->enabled())
    group = nullptr;
  RestoreOfficerConfirm();

  auto* frame = OfficerResetFrameOf(screen->filterButton());
  if (!frame)
    frame = OfficerResetFrameOf(screen->officerPresetsButton());
  auto* found = parent->Find(kOfficerResetFilterName);
  auto* object =
      found ? found->gameObject()
            : NewOfficerResetButton(kOfficerResetFilterName, parent, frame, screen,
                                    il2cpp::Method(officer_reset_filter_click.method()), {1.0f, 1.0f, 1.0f, 1.0f});
  auto* button = object ? object->GetComponent<unity::RectTransform>() : nullptr;
  auto* layout = object ? object->GetComponent<unity::LayoutElement>() : nullptr;
  if (!button || !layout)
    return OfficerResetFilterFailed("the button could not be built");
  // Out of the row while the box is measured.
  object->SetActive(false);
  if (group)
    unity::LayoutRebuilder::ForceRebuildLayoutImmediate(area);
  const auto  own  = OfficerResetBoxIn(rect, parent);
  const float side = own.Height();
  const float gap  = group ? group->spacing()
                           : std::clamp(OfficerNameBoxGap(rect, parent, own).value_or(side / 4.0f), 2.0f, side / 2.0f);

  layout->SetIgnoreLayout(!group);
  if (group) {
    layout->SetMinWidth(side);
    layout->SetPreferredWidth(side);
    if (group->childControlHeight()) {
      layout->SetMinHeight(side);
      layout->SetPreferredHeight(side);
    }
    button->SetSizeDelta({side, side});
    const int32_t index = rect->GetSiblingIndex();
    button->SetSiblingIndex(button->GetSiblingIndex() < index ? index : index + 1);
    object->SetActive(true);
    unity::LayoutRebuilder::ForceRebuildLayoutImmediate(area);
  } else if (!PlaceOfficerResetButton(kOfficerResetFilterName, parent,
                                      {own.right + gap, own.bottom, own.right + gap + side, own.top},
                                      [] { return nullptr; })) {
    return OfficerResetFilterFailed("the button could not be placed");
  }

  // CONFIRM moves along when the group pushes it; otherwise it is moved by hand.
  auto* carousel = screen->assignOfficerCarouselWidget();
  auto* confirm  = unity::Alive(carousel) ? OfficerResetRectOf(carousel->ConfirmButton()) : nullptr;
  auto* space    = confirm ? confirm->parent() : nullptr;
  if (!space)
    return OfficerResetFilterFailed("the CONFIRM button is missing, so it could not make room");
  const float need = OfficerResetBoxIn(button, parent).right + gap - OfficerResetBoxIn(confirm, parent).left;
  if (need > 0.5f) {
    // The distance in CONFIRM's own space.
    const auto from      = space->InverseTransformPoint(parent->TransformPoint({0.0f, 0.0f, 0.0f}));
    const auto to        = space->InverseTransformPoint(parent->TransformPoint({need, 0.0f, 0.0f}));
    const auto was       = confirm->anchoredPosition();
    officer_confirm_spot = OfficerConfirmSpot{il2cpp::GcHandle::Weak(confirm), was};
    confirm->SetAnchoredPosition({was.x + (to.x - from.x), was.y + (to.y - from.y)});
  }
  return true;
}

// Empties each filled seat through the game's own path, which presets also use to clear seats, so the officer
// list, stats, synergy and the CONFIRM button follow as they do for a hand removal. Nothing is saved here.
void OfficerResetCrewClick(Il2CppObject* receiver, const MethodInfo*)
{
  auto* screen = static_cast<OfficerAssignmentViewController*>(static_cast<il2cpp::Object*>(receiver));
  for (auto* tile : il2cpp::Items(screen->crewTileHandlers()))
    if (unity::Alive(tile) && tile->OfficerAssigned())
      screen->AssignOfficerToCrewTile(tile, nullptr);
  screen->UnselectAllButtonClicked();
}

// Clears the name and every funnel option, applies that, and redraws the funnel panel's toggles and badge without
// opening or closing the panel.
void OfficerResetFilterClick(Il2CppObject* receiver, const MethodInfo*)
{
  auto* screen = static_cast<OfficerAssignmentViewController*>(static_cast<il2cpp::Object*>(receiver));
  if (auto* filter = screen->FilterContext()) {
    // From the applied selection, so the reset reaches every option in use, then each option off.
    filter->CancelFilter();
    filter->ResetAbilityFilters();
    filter->ToggleDockedShips(false);
    filter->ToggleDeployedShips(false);
    filter->ToggleAwayTeamAssigment(false);
    filter->ToggleMatchAllAbilityFilters(false);
    filter->ApplyFilter();
    // The toggles show the applied selection; the panel rebuilds them each time it opens.
    screen->ResetAbilityFilters();
    auto* options = filter->AvailabilityOptions();
    if (auto* toggles = screen->filtersTogglesContainer(); options && unity::Alive(toggles))
      toggles->ClearAndGenerateContents(screen, options->Children());
    if (auto* badge = screen->filterAmountContainer(); unity::Alive(badge))
      badge->SetActive(filter->SelectedFiltersAmount() > 0);
  }
  if (auto* field = screen->inputField(); unity::Alive(field))
    field->Clear();
  // Clearing the box may not run the search, so the list is filtered again here.
  screen->TextSearchInputConfirmed(il2cpp::NewString(""));
}

void OfficerResetFrame()
{
  if (officer_reset_place_frames == 0 || --officer_reset_place_frames > 0)
    return;
  auto* screen = officer_reset_screen.Get<OfficerAssignmentViewController>();
  if (!unity::Alive(screen))
    return;
  // The filter button logs its own reason.
  PlaceResetFilterButton(screen);
  if (!PlaceResetCrewButton(screen) && !officer_reset_failure_logged) {
    officer_reset_failure_logged = true;
    spdlog::warn("[OfficerReset] could not add the crew reset button on Assign Officers");
  }
}

void OfficerAssignmentViewController_AboutToShow_Hook(auto original, OfficerAssignmentViewController* _this)
{
  original(_this);
  officer_reset_screen = il2cpp::GcHandle::Weak(_this);
  // Hidden until placed, or for good while the setting is off.
  const auto hide = [](il2cpp::Object* anchor, std::string_view name) {
    auto* rect   = unity::Alive(anchor) ? OfficerResetRectOf(anchor) : nullptr;
    auto* parent = rect ? rect->parent() : nullptr;
    auto* found  = parent ? parent->Find(name) : nullptr;
    if (auto* object = found ? found->gameObject() : nullptr)
      object->SetActive(false);
  };
  hide(_this->officerPresetsButton(), kOfficerResetCrewName);
  const bool on = Config::Get().ui.officer_reset_buttons;
  // The filter button and the moved CONFIRM stay until placed again, so the row does not jump.
  if (!on) {
    hide(_this->inputField(), kOfficerResetFilterName);
    RestoreOfficerConfirm();
  }
  officer_reset_place_frames = on ? kOfficerResetSettleFrames : 0;
}

bool InstallOfficerReset()
{
  const auto* click = InstanceMethodLike<OfficerAssignmentViewController>(IL2CPP_TYPE_VOID, {}).Info();
  if (!officer_reset_crew_click.Initialize(click, OfficerResetCrewClick)
      || !officer_reset_filter_click.Initialize(click, OfficerResetFilterClick)) {
    spdlog::warn("[OfficerReset] the Assign Officers screen no longer has the methods the reset buttons call");
    return false;
  }
  il2cpp::HookSet hooks("OfficerReset");
  IL2CPP_STAGE(hooks, OfficerAssignmentViewController::Class::Method<void()>("AboutToShow"),
               OfficerAssignmentViewController_AboutToShow_Hook);
  return hooks.Commit();
}

// --- Unavailable officers ---

constexpr float kOfficerUnavailableAlpha = 0.45f;

// Each canvas group the mod has faded, with the alpha it had before. The list's tiles are pooled, so this stays as
// small as the pool.
std::unordered_map<unity::CanvasGroup*, float> officer_unavailable_faded;
bool                                           officer_unavailable_logged = false;

// An officer the game warns about taking: on an away team, or on a ship other than this one that is out in space.
bool OfficerUnavailable(Officer* officer, FleetPlayerData* editing)
{
  if (officer->IsAssignedToAwayTeam())
    return true;
  auto* fleet = officer->AssignedFleet();
  if (!fleet || !fleet->IsDeployed())
    return false;
  return !editing || fleet->Id() != editing->Id();
}

// Whether a bound tile is in the screen's officer list, rather than a seat or another screen, with an officer the
// player cannot take as things stand.
bool OfficerTileUnavailable(OfficerAssignmentTileWidget* tile, unity::Transform* transform)
{
  auto* officer = tile->Context();
  if (!officer || transform->FindInParents<CrewTileHandler>())
    return false;
  auto* screen = transform->FindInParents<OfficerAssignmentViewController>();
  if (!screen)
    return false;
  auto* context = screen->context();
  return OfficerUnavailable(officer, context ? context->CurrentFleet() : nullptr);
}

void FadeOfficerTile(OfficerAssignmentTileWidget* tile)
{
  auto* transform = tile->transform();
  auto* object    = tile->gameObject();
  if (!transform || !object)
    return;
  const bool fade  = Config::Get().ui.officer_grey_unavailable && OfficerTileUnavailable(tile, transform);
  auto*      group = object->GetComponent<unity::CanvasGroup>();
  auto       faded = group ? officer_unavailable_faded.find(group) : officer_unavailable_faded.end();
  if (!fade) {
    // A pooled tile now showing someone available, or the setting turned off.
    if (faded != officer_unavailable_faded.end()) {
      group->SetAlpha(faded->second);
      officer_unavailable_faded.erase(faded);
    }
    return;
  }
  if (faded != officer_unavailable_faded.end())
    return;
  if (!group)
    group = object->AddComponent<unity::CanvasGroup>();
  if (!group)
    return;
  const float alpha = group->alpha();
  officer_unavailable_faded.emplace(group, alpha);
  group->SetAlpha(alpha * kOfficerUnavailableAlpha);
  if (!std::exchange(officer_unavailable_logged, true))
    spdlog::info("[OfficerUnavailable] fading the officers on deployed ships and away teams on Assign Officers");
}

void OfficerAssignmentTileWidget_SetWidgetData_Hook(auto original, OfficerAssignmentTileWidget* _this)
{
  original(_this);
  FadeOfficerTile(_this);
}

// The officer's ship left or came back to the station while the tile shows them.
void OfficerAssignmentTileWidget_HandleFleetStateChanged_Hook(auto original, OfficerAssignmentTileWidget* _this)
{
  original(_this);
  FadeOfficerTile(_this);
}

bool InstallOfficerUnavailable()
{
  il2cpp::HookSet hooks("OfficerUnavailable");
  IL2CPP_STAGE(hooks, OfficerAssignmentTileWidget::Class::Method("SetWidgetData", 0),
               OfficerAssignmentTileWidget_SetWidgetData_Hook);
  IL2CPP_STAGE(hooks, OfficerAssignmentTileWidget::Class::Method("HandleFleetStateChanged", 0),
               OfficerAssignmentTileWidget_HandleFleetStateChanged_Hook);
  return hooks.Commit();
}

void ResetOfficerUnavailable()
{ officer_unavailable_faded.clear(); }
} // namespace

bool InstallButtonPointerClick()
{
  static const bool installed = [] {
    il2cpp::HookSet hooks("ButtonPointerClick");
    IL2CPP_STAGE(hooks, unity::Button::Class::Method("OnPointerClick", 1), Button_OnPointerClick_Hook);
    return hooks.Commit();
  }();
  return installed;
}

const Feature kOfficerSort{"OfficerSort", &Config::Patches::officersorthooks, InstallOfficerSort};
const Feature kLowerDecks{"LowerDecks", &Config::Patches::lowerdeckshooks, InstallLowerDecks, LowerDecksFrame};
const Feature kOfficerReset{"OfficerReset", &Config::Patches::officerresethooks, InstallOfficerReset,
                            OfficerResetFrame};
const Feature kOfficerUnavailable{"OfficerUnavailable", &Config::Patches::officerunavailablehooks,
                                  InstallOfficerUnavailable, nullptr, ResetOfficerUnavailable};
